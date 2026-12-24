#!/usr/bin/env python3
###############################################################################
#  Copyright (c) 2014-2026 Joel de Guzman
#
#  Distributed under the MIT License (https://opensource.org/licenses/MIT)
###############################################################################
# Draws a workflow run's overall result as a badge, an SVG: "passing" when
# every job succeeded, "failing" when any failed. The jobs come as JSON lines
# of {"name": ..., "conclusion": ...}, as for status_grid.py. When a job has
# no result, cancelled for want of a runner, say, and none failed, nothing is
# written, so that the published badge stays as it was.
#
#   status_badge.py --label Build --exclude Status --out badge.svg jobs.jsonl

import argparse
import html
import json
import re

FONT = 'Verdana,DejaVu Sans,Geneva,sans-serif'
FAILED = {'failure', 'timed_out', 'startup_failure', 'action_required'}
HEIGHT = 20


def load(path, exclude):
    with open(path) as f:
        jobs = [json.loads(line) for line in f if line.strip()]
    return [j['conclusion'] for j in jobs
            if not (exclude and re.search(exclude, j['name']))]


def render(label, passed):
    value = 'passing' if passed else 'failing'
    colour = '#4c1' if passed else '#e05d44'
    label_w = int(len(label) * 7) + 12
    value_w = int(len(value) * 7) + 12
    width = label_w + value_w
    title = html.escape(f'{label}: {value}')
    return '\n'.join([
        f'<svg xmlns="http://www.w3.org/2000/svg" width="{width}" '
        f'height="{HEIGHT}" role="img" aria-label="{title}">',
        f'<title>{title}</title>',
        f'<clipPath id="r"><rect width="{width}" height="{HEIGHT}" rx="3"/>'
        '</clipPath>',
        '<g clip-path="url(#r)">',
        f'<rect width="{label_w}" height="{HEIGHT}" fill="#555"/>',
        f'<rect x="{label_w}" width="{value_w}" height="{HEIGHT}" '
        f'fill="{colour}"/>',
        '</g>',
        f'<g fill="#fff" font-family="{FONT}" font-size="11" '
        'text-anchor="middle">',
        f'<text x="{label_w / 2}" y="14">{html.escape(label)}</text>',
        f'<text x="{label_w + value_w / 2}" y="14">{value}</text>',
        '</g>',
        '</svg>']) + '\n'


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--label', required=True)
    ap.add_argument('--exclude', help='leave out jobs whose name matches')
    ap.add_argument('--out', required=True)
    ap.add_argument('jobs', help='JSON lines of {name, conclusion}')
    args = ap.parse_args()

    results = [c for c in load(args.jobs, args.exclude) if c != 'skipped']
    failed = any(c in FAILED for c in results)
    if not failed and (not results or any(c != 'success' for c in results)):
        print('status_badge: a job has no result; the badge is unchanged')
        return
    with open(args.out, 'w') as f:
        f.write(render(args.label, not failed))


if __name__ == '__main__':
    main()
