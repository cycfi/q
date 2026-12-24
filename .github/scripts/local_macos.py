#!/usr/bin/env python3
###############################################################################
#  Copyright (c) 2014-2026 Joel de Guzman
#
#  Distributed under the MIT License (https://opensource.org/licenses/MIT)
###############################################################################
# Runs on a Mac the macOS jobs that GitHub cancelled for want of a runner.
# For each workflow below, it takes the latest develop run, once completed,
# builds and tests that run's commit in a temporary worktree, and records the
# result as a commit status, "local / <workflow> / <job>". It then reruns the
# run's Status job, if it has one, which redraws the badge and the build grid.
#
#   local_macos.py --dry-run     # list the missed jobs
#   local_macos.py --no-report   # run them, and publish nothing
#   local_macos.py
#
# Only commits already on origin's develop are built, never a pull request's.
# The jobs mirror the workflows' own steps: change one, change the other. The
# AudioUnit tests are left out, as they replace installed components, and no
# plugin editor is opened. Needs gh, signed in, and pkg-config.

import argparse
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

REPO = 'cycfi/q'
ROOT = Path(__file__).resolve().parents[2]
NO_RUNNER = 'not acquired by Runner'
NO_AU = r'\.au$'
NO_VALIDATORS = r'\.(clap|vst3|au)$'
NO_DEVICES = (r'^test_(midi_loopback|midi2_loopback'
              r'|midi2_endpoint_loopback|audio_stream)$')

PLUG = ['-DQ_BUILD_PLUG=ON']


def job(config='Release', args=(), **options):
    return {'config': config, 'args': list(args), **options}


def sanitizer(names, extra, exclude):
    flags = f'-fsanitize={names} {extra} -fno-omit-frame-pointer'
    env = {v: flags for v in ('CFLAGS', 'CXXFLAGS', 'OBJCXXFLAGS')}
    env |= {'LDFLAGS': f'-fsanitize={names}',
            'ASAN_OPTIONS': 'detect_leaks=0',
            'UBSAN_OPTIONS': 'print_stacktrace=1'}
    return job('RelWithDebInfo', PLUG, env=env, exclude=exclude)


# Workflow, then a pattern for the job's name.
JOBS = {
    'build.yml': {
        r'macOS Latest Clang': job(),
    },
    'q_plug.yml': {
        r'macOS Quartz2D': job(args=PLUG),
        r'macOS Quartz2D \(outside Q\)': job('Debug', outside=True),
    },
    'q_plug-backends.yml': {
        r'macOS Skia': job(args=PLUG + ['-DELEMENTS_SKIA=ON']),
        r'macOS Cairo': job(args=PLUG + ['-DELEMENTS_CAIRO=ON']),
        r'macOS Xcode': job(args=PLUG, generator='Xcode'),
    },
    'sanitize.yml': {
        r'ASan macOS': sanitizer(
            'address,undefined',
            '-fno-sanitize=vptr -fno-sanitize-recover=undefined',
            NO_VALIDATORS),
        r'TSan macOS': sanitizer(
            'thread', '', f'{NO_VALIDATORS}|{NO_DEVICES}'),
    },
    'getting-started.yml': {
        r'macos-.* \(submodules=recursive\)': job(
            None, generator=None, target='example_sin_osc'),
        r'macos-.* \(submodules=false\)': job(
            None, generator=None, target='example_sin_osc',
            submodules=False),
    },
    'q_plug-getting-started.yml': {
        r'macos-.*': job('Debug', PLUG),
    },
}


def gh(path):
    out = subprocess.run(['gh', 'api', f'repos/{REPO}/{path}'], check=True,
                         capture_output=True, text=True).stdout
    return json.loads(out)


def git(*args):
    subprocess.run(['git', '-C', str(ROOT), *args], check=True)


def on_develop(sha):
    return subprocess.run(
        ['git', '-C', str(ROOT), 'merge-base', '--is-ancestor', sha,
         'origin/develop'], capture_output=True).returncode == 0


def latest_run(workflow):
    runs = gh(f'actions/workflows/{workflow}/runs'
              '?branch=develop&per_page=20')
    for run in runs['workflow_runs']:
        # A fork's branch may be called develop too.
        if (run['event'] != 'pull_request'
                and run['head_repository']['full_name'] == REPO
                and on_develop(run['head_sha'])):
            return run if run['status'] == 'completed' else None
    return None


def had_no_runner(j):
    if j['conclusion'] != 'cancelled' or j['steps']:
        return False
    notes = gh(f'check-runs/{j["id"]}/annotations')
    return any(NO_RUNNER in n['message'] for n in notes)


def missed_jobs():
    for workflow, specs in JOBS.items():
        run = latest_run(workflow)
        if not run:
            continue
        sha = run['head_sha']
        statuses = gh(f'commits/{sha}/status?per_page=100')['statuses']
        done = {s['context'] for s in statuses}
        jobs = gh(f'actions/runs/{run["id"]}/jobs?per_page=100')['jobs']
        for j in jobs:
            context = f'local / {workflow} / {j["name"]}'
            spec = next((s for pattern, s in specs.items()
                         if re.fullmatch(pattern, j['name'])), None)
            if spec and context not in done and had_no_runner(j):
                yield {'run': run['id'], 'sha': sha, 'context': context,
                       'spec': spec, 'jobs': jobs}


def build_and_test(spec, source, tools, parallel):
    build = source / 'build'
    env = os.environ | {'Q_PLUG_SKIP_GUI_TESTS': '1'} | spec.get('env', {})
    if spec.get('outside'):
        gain = source.parent / 'gain'
        shutil.copytree(source / 'example/q_plug/gain', gain)
        spec = spec | {'args': [f'-DQ_ROOT={source}']}
        source, build = gain, gain / 'build'

    configure = [tools['cmake'], '-S', source, '-B', build, *spec['args']]
    generator = spec.get('generator', 'Ninja')
    if generator:
        configure += ['-G', generator]
    if generator == 'Ninja':
        configure += [f'-DCMAKE_MAKE_PROGRAM={tools["ninja"]}']
    if spec['config']:
        configure += [f'-DCMAKE_BUILD_TYPE={spec["config"]}']

    compile_ = [tools['cmake'], '--build', build, '--parallel', parallel]
    config = ['-C', spec['config']] if spec['config'] else []
    if spec['config']:
        compile_ += ['--config', spec['config']]
    if 'target' in spec:
        compile_ += ['--target', spec['target']]

    steps = [configure, compile_]
    if 'target' not in spec and not spec.get('outside'):
        steps.append([tools['ctest'], '--test-dir', build, *config,
                      '--output-on-failure', '-E',
                      spec.get('exclude', NO_AU)])
    for step in steps:
        step = [str(s) for s in step]
        print('+', ' '.join(step), flush=True)
        if subprocess.run(step, env=env).returncode != 0:
            return False
    if spec.get('outside'):
        return all((build / 'products' / f'QPlug Gain.{ext}').exists()
                   for ext in ('app', 'clap', 'vst3'))
    return True


def run_job(missed, tools, parallel):
    temp = Path(tempfile.mkdtemp(prefix='q_local_macos_'))
    source = temp / 'q'
    try:
        git('worktree', 'add', '--quiet', '--detach', str(source),
            missed['sha'])
        if missed['spec'].get('submodules', True):
            subprocess.run(['git', '-C', str(source), 'submodule', 'update',
                            '--quiet', '--init', '--recursive'], check=True)
        return build_and_test(missed['spec'], source, tools, parallel)
    finally:
        git('worktree', 'remove', '--force', str(source))
        shutil.rmtree(temp, ignore_errors=True)


def report(missed, passed):
    subprocess.run(
        ['gh', 'api', '--silent', f'repos/{REPO}/statuses/{missed["sha"]}',
         '-f', f'state={"success" if passed else "failure"}',
         '-f', f'context={missed["context"]}',
         '-f', 'description=Run on a local Mac: GitHub had no runner'],
        check=True)


def redraw(missed):
    for j in missed['jobs']:
        if j['name'] == 'Status':
            subprocess.run(['gh', 'run', 'rerun', '--repo', REPO,
                            '--job', str(j['id'])], check=True)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--dry-run', action='store_true')
    ap.add_argument('--no-report', action='store_true')
    ap.add_argument('--only', default='', help='jobs whose name contains')
    ap.add_argument('--cmake', default='cmake')
    ap.add_argument('--ninja', default='ninja')
    ap.add_argument('--parallel', default=max(1, os.cpu_count() // 2))
    args = ap.parse_args()

    cmake = shutil.which(args.cmake)
    ninja = shutil.which(args.ninja)
    if not cmake or not ninja:
        raise SystemExit('local_macos: cmake or ninja not found')
    tools = {'cmake': cmake, 'ninja': ninja,
             'ctest': str(Path(cmake).with_name('ctest'))}
    os.nice(10)

    git('fetch', '--quiet', 'origin', 'develop')
    missed = [m for m in missed_jobs() if args.only in m['context']]
    results, runs = [], {}
    for m in missed:
        if args.dry_run:
            print(f'missed: {m["context"]} at {m["sha"][:8]}')
            continue
        passed = run_job(m, tools, args.parallel)
        results.append((m['context'], passed))
        if not args.no_report:
            report(m, passed)
            runs[m['run']] = m
    for m in runs.values():
        redraw(m)

    if not missed:
        print('No macOS job was missed')
    for context, passed in results:
        print(f'{"pass" if passed else "FAIL"}: {context}')
    sys.exit(0 if all(passed for _, passed in results) else 1)


if __name__ == '__main__':
    main()
