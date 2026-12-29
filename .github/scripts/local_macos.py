#!/usr/bin/env python3
###############################################################################
#  Copyright (c) 2014-2026 Joel de Guzman
#
#  Distributed under the MIT License (https://opensource.org/licenses/MIT)
###############################################################################
# Runs Q's macOS CI on a Mac, nightly: GitHub is too short of macOS runners.
# Builds and tests the tip of develop in temporary worktrees, each job as an
# Intel and as an ARM build, and records each result as a commit status,
# "local / <workflow> / <job> (<arch>)". A job that already has a result on
# that commit is not run again. It then reruns the Status job of build.yml's
# latest develop run, which redraws the badge and the build grid.
#
#   local_macos.py --dry-run     # list the jobs still to run
#   local_macos.py --no-report   # run them, and publish nothing
#   local_macos.py --arch ARM --only build.yml
#   local_macos.py --skip sanitize.yml     # every night but Monday's
#
# Only commits already on origin's develop are built, never a pull request's:
# those keep their macOS jobs on GitHub. The jobs mirror the workflows' own
# steps, where the workflow has a macOS job: change one, change the other. The
# AudioUnit tests are left out, as they replace installed components, and no
# plugin editor is opened. On an ARM Mac, the Intel builds run under Rosetta.
# Needs gh, signed in, and pkg-config.

import argparse
import fcntl
import json
import os
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path

REPO = 'cycfi/q'
ROOT = Path(__file__).resolve().parents[2]
NO_AU = r'\.au$'
NO_VALIDATORS = r'\.(clap|vst3|au)$'
NO_DEVICES = (r'^test_(midi_loopback|midi2_loopback'
              r'|midi2_endpoint_loopback|audio_stream)$')
STEP_TIMEOUT = 3 * 60 * 60

ARCHS = {'Intel': 'x86_64', 'ARM': 'arm64'}
PLUG = ['-DQ_BUILD_PLUG=ON']

# CoreMIDI packs its packets unaligned on Intel, by design.
SANITIZE_IGNORE = '''[alignment]
src:*/libremidi/backends/coremidi/*
src:*/CoreMIDI.framework/*
'''


def job(config='Release', args=(), **options):
    return {'config': config, 'args': list(args), **options}


def sanitizer(names, extra, exclude):
    flags = f'-fsanitize={names} {extra} -fno-omit-frame-pointer'
    env = {v: flags for v in ('CFLAGS', 'CXXFLAGS', 'OBJCXXFLAGS')}
    env |= {'LDFLAGS': f'-fsanitize={names}',
            'ASAN_OPTIONS': 'detect_leaks=0',
            'UBSAN_OPTIONS': 'print_stacktrace=1'}
    return job('RelWithDebInfo', PLUG, env=env, exclude=exclude)


# Workflow, then the job's name. The quickest come first.
JOBS = {
    'getting-started.yml': {
        'macOS (submodules=recursive)': job(
            None, generator=None, target='example_sin_osc'),
        'macOS (submodules=false)': job(
            None, generator=None, target='example_sin_osc',
            submodules=False),
    },
    'build.yml': {
        'macOS Latest Clang': job(),
    },
    'q_plug.yml': {
        'macOS Quartz2D (outside Q)': job('Debug', outside=True),
        'macOS Quartz2D': job(args=PLUG),
    },
    'q_plug-getting-started.yml': {
        'macOS': job('Debug', PLUG),
    },
    'q_plug-backends.yml': {
        'macOS Skia': job(args=PLUG + ['-DELEMENTS_SKIA=ON']),
        'macOS Cairo': job(args=PLUG + ['-DELEMENTS_CAIRO=ON']),
        'macOS Xcode': job(args=PLUG, generator='Xcode'),
    },
    'sanitize.yml': {
        'TSan macOS': sanitizer(
            'thread', '', f'{NO_VALIDATORS}|{NO_DEVICES}'),
        'ASan macOS': sanitizer(
            'address,undefined',
            '-fno-sanitize=vptr -fno-sanitize-recover=undefined'
            ' -fsanitize-ignorelist={ignorelist}',
            NO_VALIDATORS),
    },
}


def gh(path):
    out = subprocess.run(['gh', 'api', f'repos/{REPO}/{path}'], check=True,
                         capture_output=True, text=True).stdout
    return json.loads(out)


def git(*args):
    return subprocess.run(['git', '-C', str(ROOT), *args], check=True,
                          capture_output=True, text=True).stdout.strip()


def remaining_jobs(sha, archs):
    statuses = gh(f'commits/{sha}/status?per_page=100')['statuses']
    done = {s['context'] for s in statuses}
    for workflow, specs in JOBS.items():
        for name, spec in specs.items():
            for arch in archs:
                context = f'local / {workflow} / {name} ({arch})'
                if context not in done:
                    yield {'context': context, 'spec': spec, 'arch': arch}


def run(command, env, log):
    command = [str(c) for c in command]
    print('+', ' '.join(command), file=log, flush=True)
    try:
        return subprocess.run(command, env=env, stdout=log, stderr=log,
                              timeout=STEP_TIMEOUT).returncode == 0
    except subprocess.TimeoutExpired:
        print('timed out', file=log, flush=True)
        return False


# The validators are universal, and would otherwise run natively, and refuse
# a plugin built for the other architecture. CMake writes their paths into the
# tests, so they are given to it.
def validators_as(arch, temp):
    args = []
    cache = Path.home() / '.cache/cycfi/q_plug-validators'
    for variable, pattern in {
            'CLAP_VALIDATOR': 'clap-validator-*/binaries/clap-validator',
            'PLUGINVAL': 'pluginval-*/pluginval.app/Contents/MacOS/pluginval',
            }.items():
        found = sorted(cache.glob(pattern))
        if found:
            wrapper = temp / variable.lower()
            wrapper.write_text(
                f'#!/bin/sh\nexec arch -{arch} "{found[-1]}" "$@"\n')
            wrapper.chmod(0o755)
            args += [f'-D{variable}={wrapper}']
    return args


def build_and_test(spec, arch, source, tools, parallel, log):
    temp = source.parent
    ignorelist = temp / 'sanitize_ignore.txt'
    ignorelist.write_text(SANITIZE_IGNORE)
    env = os.environ | {'Q_PLUG_SKIP_GUI_TESTS': '1',
                        'CMAKE_OSX_ARCHITECTURES': arch}
    env |= {k: v.replace('{ignorelist}', str(ignorelist))
            for k, v in spec.get('env', {}).items()}

    build = source / 'build'
    args = spec['args']
    if spec.get('outside'):
        gain = temp / 'gain'
        shutil.copytree(source / 'example/q_plug/gain', gain)
        args = [f'-DQ_ROOT={source}']
        source, build = gain, gain / 'build'

    configure = [tools['cmake'], '-S', source, '-B', build, *args]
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

    if not run(configure, env, log) or not run(compile_, env, log):
        return False
    if spec.get('outside'):
        return all((build / 'products' / f'QPlug Gain.{ext}').exists()
                   for ext in ('app', 'clap', 'vst3'))
    if 'target' in spec:
        return any(p.is_file() for p in build.rglob(f'{spec["target"]}*'))
    if arch != os.uname().machine:
        if not run(configure + validators_as(arch, temp), env, log):
            return False
    return run([tools['ctest'], '--test-dir', build, *config,
                '--output-on-failure', '-E', spec.get('exclude', NO_AU)],
               env, log)


def run_job(item, sha, tools, parallel, log):
    temp = Path(tempfile.mkdtemp(prefix='q_local_macos_'))
    source = temp / 'q'
    try:
        git('worktree', 'add', '--quiet', '--detach', str(source), sha)
        if item['spec'].get('submodules', True):
            subprocess.run(['git', '-C', str(source), 'submodule', 'update',
                            '--quiet', '--init', '--recursive'], check=True)
        return build_and_test(item['spec'], ARCHS[item['arch']], source,
                              tools, parallel, log)
    finally:
        git('worktree', 'remove', '--force', str(source))
        shutil.rmtree(temp, ignore_errors=True)


def report(item, sha, passed):
    subprocess.run(
        ['gh', 'api', '--silent', f'repos/{REPO}/statuses/{sha}',
         '-f', f'state={"success" if passed else "failure"}',
         '-f', f'context={item["context"]}',
         '-f', 'description=Run on a local Mac'], check=True)


def redraw():
    runs = gh('actions/workflows/build.yml/runs'
              '?branch=develop&event=push&status=completed&per_page=1')
    for r in runs['workflow_runs']:
        for j in gh(f'actions/runs/{r["id"]}/jobs?per_page=100')['jobs']:
            if j['name'] == 'Status':
                subprocess.run(['gh', 'run', 'rerun', '--repo', REPO,
                                '--job', str(j['id'])], check=True)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--dry-run', action='store_true')
    ap.add_argument('--no-report', action='store_true')
    ap.add_argument('--only', default='', help='jobs whose name contains')
    ap.add_argument('--skip', help='all but the jobs whose name contains')
    ap.add_argument('--arch', choices=ARCHS, help='Intel or ARM alone')
    ap.add_argument('--logs', type=Path, help='keep each job\'s log here')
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

    lock = open(Path(tempfile.gettempdir()) / 'cycfi_local_macos.lock', 'w')
    try:
        fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
    except BlockingIOError:
        raise SystemExit('local_macos: already running')

    git('fetch', '--quiet', 'origin', 'develop')
    sha = git('rev-parse', 'origin/develop')
    archs = [args.arch] if args.arch else list(ARCHS)
    items = [i for i in remaining_jobs(sha, archs)
             if args.only in i['context']
             and not (args.skip and args.skip in i['context'])]
    if not items:
        print(f'Nothing to run: {sha[:8]} has every result asked for')
        return
    if args.dry_run:
        for i in items:
            print(f'to run: {i["context"]} at {sha[:8]}')
        return

    logs = args.logs or Path(tempfile.mkdtemp(prefix='q_local_macos_logs_'))
    logs.mkdir(parents=True, exist_ok=True)
    failed = False
    for i in items:
        name = i['context'].removeprefix('local / ').replace(' / ', '-')
        path = logs / (name.replace(' ', '_') + '.log')
        start = time.monotonic()
        with open(path, 'w') as log:
            passed = run_job(i, sha, tools, args.parallel, log)
        minutes = (time.monotonic() - start) / 60
        print(f'{"pass" if passed else "FAIL"}: {i["context"]}'
              f' ({minutes:.0f} min)' + ('' if passed else f', see {path}'),
              flush=True)
        failed |= not passed
        if passed and not args.logs:
            path.unlink()
        if not args.no_report:
            report(i, sha, passed)
    if not args.no_report:
        redraw()
    sys.exit(1 if failed else 0)


if __name__ == '__main__':
    main()
