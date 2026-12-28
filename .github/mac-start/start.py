# SPDX-License-Identifier: BSD-3-Clause
"""Press Start again and again with QML's garbage collected in steps and in one go, and count the crashes."""

import os
import shutil
import subprocess
import sys
import tempfile
import time
from collections import Counter
from pathlib import Path

from report import keep, output_text, report_text, say

HERE = Path(__file__).parent
REPORTS = [Path.home() / 'Library/Logs/DiagnosticReports', Path('/Library/Logs/DiagnosticReports')]
CRASHES = (-11, -10, -6, -5, -4, 132, 133, 134, 138, 139)
ROUNDS = int(os.environ.get('ROUNDS', '400'))
WALK = 'short'
# Qt's own switch: the milliseconds of one step of a collection, 5 when it is not set; 0 ends each collection at once.
WAYS = {
    'as shipped': {},
    'at once': {'QV4_GC_TIMELIMIT': '0'},
    '1 ms steps': {'QV4_GC_TIMELIMIT': '1'},
}
# As many starts at once as in steps.
PLAN = ('as shipped', 'at once', '1 ms steps', 'at once')
# A proof starts the app only as it is, and a crash or too few starts fail it.
PROOF = os.environ.get('PROOF') == '1'
ENOUGH = int(os.environ.get('ENOUGH', '100'))
if PROOF:
    WAYS, PLAN, ROUNDS = {'as shipped': {}}, ('as shipped',), 4 * ROUNDS


def reports(program, since):
    found = [path for folder in REPORTS if folder.is_dir() for path in folder.glob(f'{program}*.ips')]
    return [path for path in found if path.stat().st_mtime >= since]


def crash_report(name, program, since):
    """Wait for the system's report, show it by public names and delete it."""
    end = time.monotonic() + 30
    while time.monotonic() < end:
        for path in reports(program, since):
            try:
                whole, short = report_text(path.read_text(errors='replace'))
            except (OSError, ValueError, IndexError, TypeError, AttributeError):
                continue  # still being written
            path.unlink(missing_ok=True)
            keep(f'{name}-crash.txt', whole)
            return short
        time.sleep(0.5)
    return f'{name}: no complete crash report came'


def press(name, app, way):
    """One launch. Returns its outcome, the time from the Start scene to the end, and the crash report."""
    stage = Path(tempfile.mkdtemp(prefix='edi-start-', dir='/tmp'))
    try:
        script = stage / 'walk.js'
        script.write_text((HERE / 'walk.js').read_text().replace('@VARIANT@', WALK))
        env = {key: value for key, value in os.environ.items() if key != 'QV4_GC_TIMELIMIT'}
        env |= {'TMPDIR': str(stage), **WAYS[way]}
        since, started, output = time.time(), None, []
        process = subprocess.Popen(
            [app, '--docs-capture', str(stage / 'out'), '--docs-script', str(script)],
            stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True, errors='replace', env=env,
        )
        killer = subprocess.Popen(['/bin/sh', '-c', f'sleep 60; kill -9 {process.pid}'])
        for line in process.stdout:
            output.append(line)
            if 'docs-capture: 02' in line:
                started = time.monotonic()
        code = process.wait()
        killer.kill()
        killer.wait()
        after = time.monotonic() - started if started else None
        if code in CRASHES:
            return 'crashed', after, crash_report(name, Path(app).name, since)
        if code == 0 and (stage / 'out/02-project-start.webp').is_file():
            return 'passed', after, ''
        return f'failed ({code})', after, output_text(''.join(output))
    finally:
        shutil.rmtree(stage, ignore_errors=True)


def table(counts, times):
    say('')
    say(f'{"collection":<12} {"starts":>6} {"passed":>7} {"crashed":>8} {"other":>6}  seconds from Start to the crash')
    for way, count in counts.items():
        total = sum(count.values())
        other = total - count['passed'] - count['crashed']
        shown = ' '.join(f'{one:.2f}' for one in times[way][:15])
        say(f'{way:<12} {total:>6} {count["passed"]:>7} {count["crashed"]:>8} {other:>6}  {shown}')
    say('')


def verdict(counts, unsound):
    if not PROOF:
        return int(unsound)
    count = counts['as shipped']
    proven = not unsound and not count['crashed'] and count['passed'] >= ENOUGH
    say(f'proof: {count["passed"]} good starts, {count["crashed"]} crashed: ' + ('passed' if proven else 'FAILED'))
    return int(not proven)


def main():
    app = sys.argv[1]
    deadline = float(os.environ['JOB_END']) - 90
    counts = {way: Counter() for way in WAYS}
    times = {way: [] for way in WAYS}
    seen, unsound = Counter(), False
    try:
        for number in range(1, ROUNDS + 1):
            for place, way in enumerate(PLAN):
                if time.time() > deadline:
                    say('the time for this job is over')
                    return verdict(counts, unsound)
                name = f'{way.replace(" ", "-")}-{number}-{place}'
                outcome, after, told = press(name, app, way)
                counts[way][outcome] += 1
                if outcome == 'passed':
                    continue
                say(f'{name}: {outcome}' + (f', {after:.2f} s after Start' if after is not None else ', before Start'))
                if outcome == 'crashed':
                    if after is not None:
                        times[way].append(after)
                    # The same threads and functions are printed once; every report is kept.
                    seen[told] += 1
                    say(told if seen[told] == 1 else '  the same report as an earlier one')
                else:
                    unsound = True
                    say(told)
            if number % 10 == 0:
                table(counts, times)
        return verdict(counts, unsound)
    finally:
        table(counts, times)
        say(f'different crash reports: {len(seen)}, each seen {sorted(seen.values(), reverse=True)} times')


if __name__ == '__main__':
    raise SystemExit(main())
