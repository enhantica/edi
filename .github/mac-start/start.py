# SPDX-License-Identifier: BSD-3-Clause
"""Press Start again and again in the current app and in the released 26.20, and count the crashes."""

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
ROUNDS = int(os.environ.get('ROUNDS', '40'))
VARIANTS = {
    'pictures': 'as the documentation capture: Start 2.5 s after Home shows, an image every 100 ms',
    'quiet': 'the same wait, no image until 4 s after Start, as for a user',
    'atonce': 'Start as the first thing after the launch, no image until 4 s after it',
}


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


def press(name, app, variant):
    """One launch. Returns its outcome, the time from the Start scene to the end, and the crash report."""
    stage = Path(tempfile.mkdtemp(prefix='edi-start-', dir='/tmp'))
    try:
        script = stage / 'walk.js'
        script.write_text((HERE / 'walk.js').read_text().replace('@VARIANT@', variant))
        env = {**os.environ, 'TMPDIR': str(stage)}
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
    say(f'{"app":<8} {"way":<10} {"starts":>6} {"passed":>7} {"crashed":>8} {"other":>6}  seconds from Start to the crash')
    for key, count in counts.items():
        total = sum(count.values())
        other = total - count['passed'] - count['crashed']
        shown = ' '.join(f'{one:.2f}' for one in times[key][:15])
        say(f'{key[0]:<8} {key[1]:<10} {total:>6} {count["passed"]:>7} {count["crashed"]:>8} {other:>6}  {shown}')
    say('')


def main():
    apps = {'current': sys.argv[1], '26.20': sys.argv[2]}
    deadline = float(os.environ['JOB_END']) - 90
    for name, words in VARIANTS.items():
        say(f'{name}: {words}')
    # The question first: 40 rounds of these three, then the other two for as long as the job lasts.
    first = [('current', 'pictures'), ('26.20', 'pictures'), ('current', 'quiet')]
    second = [('current', 'atonce'), ('26.20', 'quiet')]
    counts = {key: Counter() for key in first + second}
    times = {key: [] for key in first + second}
    seen, unsound = Counter(), False
    try:
        for plan in (first, second):
            for number in range(1, ROUNDS + 1):
                for key in plan:
                    if time.time() > deadline:
                        say('the time for this job is over')
                        return int(unsound)
                    name = f'{key[0]}-{key[1]}-{number}'
                    outcome, after, told = press(name, apps[key[0]], key[1])
                    counts[key][outcome] += 1
                    if outcome == 'passed':
                        continue
                    say(f'{name}: {outcome}' + (f', {after:.2f} s after Start' if after is not None else ', before Start'))
                    if outcome == 'crashed':
                        if after is not None:
                            times[key].append(after)
                        # The same threads and functions are printed once; every report is kept.
                        seen[told] += 1
                        if seen[told] == 1:
                            say(told)
                        else:
                            say('  the same report as an earlier one')
                    else:
                        unsound = True
                        say(told)
                if number % 10 == 0:
                    table(counts, times)
        return int(unsound)
    finally:
        table(counts, times)
        say(f'different crash reports: {len(seen)}, each seen {sorted(seen.values(), reverse=True)} times')


if __name__ == '__main__':
    raise SystemExit(main())
