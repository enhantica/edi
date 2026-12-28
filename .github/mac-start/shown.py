# SPDX-License-Identifier: BSD-3-Clause
"""Open a fitted series, show its Report and scroll it to its end, again and again, and count the crashes."""

import os
import re
import shutil
import subprocess
import sys
import tempfile
import time
from collections import Counter
from pathlib import Path

from report import output_text, say
from start import CRASHES, HERE, crash_report

ROUNDS = int(os.environ.get('ROUNDS', '30'))
SERIES = Path('docs/user/cli/pd-neut-cwl_cosio-d20_scan-3f/project')
LONGEST = 120  # seconds for one walk, which takes about 40


def walk(name, app, stage, script, images, **places):
    """One walk of the app. Returns its outcome and what may be told about it."""
    text = (HERE / script).read_text()
    for key, place in places.items():
        text = text.replace(f'@{key}@', str(place))
    (stage / script).write_text(text)
    env, since = {**os.environ, 'TMPDIR': str(stage)}, time.time()
    process = subprocess.Popen(
        [app, '--demo', str(stage / 'out'), '--demo-script', str(stage / script)],
        stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors='replace', env=env,
    )
    try:
        text = process.communicate(timeout=LONGEST)[0]
    except subprocess.TimeoutExpired:
        process.kill()
        return 'too long', output_text(process.communicate()[0])
    if process.returncode in CRASHES:
        scene = 'scrolling' if (stage / 'out' / images[0]).is_file() and len(images) > 1 else 'opening'
        return 'crashed', f'while {scene}\n' + crash_report(name, Path(app).name, since)
    if process.returncode or not all((stage / 'out' / image).is_file() for image in images):
        return f'failed ({process.returncode})', output_text(text)
    scrolled = re.search(r'scroll-frames: down .*travel (\d+) px', text)
    if len(images) > 1 and (not scrolled or int(scrolled[1]) < 5000):
        return 'not scrolled', output_text(text)
    return 'passed', ''


def main():
    app, deadline = sys.argv[1], float(os.environ['JOB_END'])
    counts, seen, longest = Counter(), Counter(), 0.0
    with tempfile.TemporaryDirectory(prefix='edi-report-', dir='/tmp') as folder:
        home = Path(folder)
        shutil.copytree(SERIES, home / 'series')
        # The Evolution charts are in the Report of a fitted series only: fitted and saved once, then opened each time.
        outcome, told = walk('fit', app, home, 'fit.js', ['01-fitted.png'],
                             PROJECT=home / 'series', SAVED=home / 'fitted')
        if outcome != 'passed' or not (home / 'fitted').is_dir():
            say(f'the series was not fitted: {outcome}\n{told}')
            return 1
        for number in range(1, ROUNDS + 1):
            if time.time() + longest + 40 > deadline:
                say('the time for this job is over')
                break
            stage, began = home / f'run-{number}', time.time()
            stage.mkdir()
            shutil.copytree(home / 'fitted', stage / 'project')
            outcome, told = walk(f'report-{number}', app, stage, 'shown.js', ['01-report.png', '02-end.png'],
                                 PROJECT=stage / 'project')
            shutil.rmtree(stage, ignore_errors=True)
            longest = max(longest, time.time() - began)
            counts[outcome] += 1
            say(f'report {number}: {outcome}, {time.time() - began:.0f} s')
            if told:
                seen[told] += 1
                say(told if seen[told] == 1 else '  the same as an earlier one')
    say(', '.join(f'{outcome} {count}' for outcome, count in counts.items()) + f', asked for {ROUNDS}')
    proven = counts['passed'] == ROUNDS
    say('Report proof: ' + ('passed' if proven else 'FAILED'))
    return int(not proven)


if __name__ == '__main__':
    raise SystemExit(main())
