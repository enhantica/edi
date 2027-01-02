"""Start joint fits in the desktop app again and again and say how each run of it ended."""

import argparse
import json
import os
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path

ap = argparse.ArgumentParser()
ap.add_argument('--app', required=True)
ap.add_argument('--cli', required=True, help='docs/user/cli')
ap.add_argument('--out', required=True)
ap.add_argument('--label', required=True)
ap.add_argument('--examples', nargs='+', required=True)
ap.add_argument('--kinds', nargs='+', default=['edit', 'stop', 'close', 'auto'])
ap.add_argument('--repeat', type=int, default=5)
ap.add_argument('--limit', type=int, default=240, help='seconds for one run of the app')
ap.add_argument('--prefix', nargs='*', default=[])
ap.add_argument('--env', nargs='*', default=[], help='NAME=VALUE for the app alone')
ap.add_argument('--cores', default='', help='cores for fitting; empty keeps Auto')
ap.add_argument('--until', type=float, default=0, help='start no run after this time')
a = ap.parse_args()

out = Path(a.out).resolve() / a.label
out.mkdir(parents=True, exist_ok=True)
FIT = 'statusBar.fit.button'
TABS = ['appBar.tab.analysis', 'sideBar.tab.basic']


def actions(kind, source, fixed):
    """The user's steps of one round, and how many fits they start."""
    start = ['open-project:' + str(fixed if kind == 'auto' else source), *TABS]
    if kind == 'edit':
        return [
            [*start, 'start-fit', 'wait-fit', 'key:Escape'],
            ['click-free-box', 'start-fit', 'wait-fit', 'key:Escape'],
        ], 2
    if kind == 'stop':
        return [
            [*start, 'start-fit', 'wait-iteration:1', FIT, 'wait-fit', 'key:Escape'],
            ['start-fit', 'wait-fit', 'key:Escape'],
        ], 2
    if kind == 'close':
        return [[*start, 'start-fit', 'wait-iteration:1', 'close-project']], 1
    auto = 'statusBar.fit.autoDialog.auto'
    return [[*start, FIT, 'wait:' + auto, auto, 'wait-fit', 'key:Escape']], 1


bad = 0
for example in a.examples:
    source = Path(a.cli).resolve() / example / 'project'
    fixed = out / 'fixed' / example
    if not fixed.exists():
        shutil.copytree(source, fixed)
        for file in [*fixed.glob('structures/*.edi'), *fixed.glob('experiments/*.edi')]:
            file.write_text(re.sub(r'(?<=\d)\(\)', '', file.read_text(encoding='utf-8')), encoding='utf-8')
    for kind in a.kinds:
        if a.until and time.time() > a.until:
            print(f'{a.label} {example} {kind}: not run, out of time', flush=True)
            continue
        steps, starts = [], 0
        for n in range(a.repeat):
            rounds, count = actions(kind, source, fixed)
            starts += count
            for part, todo in enumerate(rounds):
                steps.append({'id': f'r{n}-{part}', 'page': 'analysis', 'description': kind, 'actions': todo, 'capture': False})
        run = out / f'{example}-{kind}'
        shutil.rmtree(run, ignore_errors=True)
        (run / 'shots').mkdir(parents=True)
        cores = ['preference:engineThreads=' + a.cores] if a.cores else []
        steps[0]['actions'] = [*cores, 'home.start', *steps[0]['actions']]
        script = run / 'steps.js'
        script.write_text('(function () { return {schema: 2, build: function () { return ' + json.dumps(steps) + '; }}; })();\n')
        # A step the script could not take (exit 1) says nothing about the fit: the round is run once more.
        for attempt in (1, 2):
            began = time.time()
            with open(run / f'log-{attempt}.txt', 'w') as log:
                try:
                    code = subprocess.run([*a.prefix, a.app, '--demo', str(run / 'shots'), '--demo-script', str(script)],
                                          stdout=log, stderr=subprocess.STDOUT, timeout=a.limit, cwd=run,
                                          env=os.environ | dict(v.split('=', 1) for v in a.env)).returncode
                except subprocess.TimeoutExpired:
                    code = 'timeout'
            text = (run / f'log-{attempt}.txt').read_text(errors='replace')
            last = [line for line in text.splitlines() if 'step ' in line or 'rror' in line][-1:] or ['']
            # Only an app ended by a signal counts as closed by itself.
            bad += isinstance(code, int) and code < 0
            print(f'{a.label} {example} {kind}: exit {code}, {starts} starts asked, {time.time() - began:.0f} s'
                  f'{"" if code == 0 else " | " + last[0][:220]}', flush=True)
            if code != 1:
                break
sys.exit(1 if bad else 0)
