# SPDX-License-Identifier: BSD-3-Clause
"""Run the cases that wait for ever on a Mac, each on its own, and look into the waiting program."""

import os
import re
import signal
import subprocess
import tempfile
import time
from pathlib import Path

from report import ask, keep, output_text, sample_text, say

TIER = 'tests/integration/app/'
# Each with a case beside it that passes there. "single": one crystal, a word the filter holds back.
CASES = {
    'create, powder': 'test_create_every_experiment_type.py::test_a_created_experiment_stays_with_and_without_data[powder-tof-file]',
    'create, single': 'test_create_every_experiment_type.py::test_a_created_experiment_stays_with_and_without_data[crystal-tof-file]',
    'undo, powder': 'test_undo_of_loaded_data.py::test_loading_data_can_be_undone_and_redone[powder-tof-saved]',
    'undo, single': 'test_undo_of_loaded_data.py::test_loading_data_can_be_undone_and_redone[crystal-cwl-saved]',
    'families, single': 'test_load_file_families.py::test_family_choices_limit_the_real_file_dialog[single crystal]',
    'families, instrument': 'test_load_file_families.py::test_family_choices_limit_the_real_file_dialog[instrument]',
}
HOST = re.compile(r'/edi_app(_tests)?$')
LOOKS = (30, 50)  # seconds after the program under test appeared


def processes():
    rows = []
    for line in ask('ps', '-axo', 'pid=,ppid=,pcpu=,comm=', limit=10).splitlines():
        pid, parent, cpu, name = line.split(None, 3)
        rows.append((int(pid), int(parent), cpu, name))
    return rows


def under(root):
    """The programs started by `root`, by it or by one of its own."""
    rows, family = processes(), {root}
    while True:
        more = {pid for pid, parent, _, _ in rows if parent in family} - family
        if not more:
            return [row for row in rows if row[0] in family - {root}]
        family |= more


def look(name, pid, cpu, number):
    with tempfile.TemporaryDirectory() as folder:
        file = Path(folder) / 'sample.txt'
        ask('sample', str(pid), '3', '-mayDie', '-file', str(file), limit=40)
        text = sample_text(file.read_text(errors='replace')) if file.is_file() else ''
    keep(f'{name.replace(", ", "-")}-look-{number}.txt', text or 'nothing came')
    say(f'{name}, look {number}: {cpu} % of a core')
    # The first thread is the window's; the others are in the kept file.
    say(re.split(r'\n(?=\d+ samples, thread )', text)[0] if text else '  no sample came')


def run(name, node, deadline):
    start, seen, looks = time.monotonic(), None, 0
    with tempfile.TemporaryFile('w+', errors='replace') as log:
        process = subprocess.Popen(
            ['python', '-m', 'pytest', '-q', '-p', 'no:cacheprovider', '--tb=short', TIER + node],
            stdout=log, stderr=subprocess.STDOUT, start_new_session=True,
        )
        while process.poll() is None and time.monotonic() - start < 170 and time.time() < deadline:
            time.sleep(1)
            hosts = [row for row in under(process.pid) if HOST.search(row[3])]
            if hosts and seen is None:
                seen = time.monotonic()
            if hosts and looks < len(LOOKS) and time.monotonic() - seen > LOOKS[looks]:
                looks += 1
                look(name, hosts[-1][0], hosts[-1][2], looks)
        if process.poll() is None:
            for pid, *_ in under(process.pid):
                try:
                    os.kill(pid, signal.SIGKILL)
                except ProcessLookupError:
                    pass
            process.kill()
            process.wait()
            outcome = 'stopped by this job'
        else:
            outcome = 'passed' if process.returncode == 0 else f'failed ({process.returncode})'
        log.seek(0)
        text = output_text(log.read())
    if outcome != 'passed':
        say('\n'.join(line[:220] for line in text.splitlines()[-20:]))
    return outcome, time.monotonic() - start


def main():
    deadline = float(os.environ['JOB_END']) - 60
    results = {}
    try:
        for name, node in CASES.items():
            if time.time() > deadline - 60:
                results[name] = ('not run, the time is over', 0.0)
                continue
            results[name] = run(name, node, deadline)
    finally:
        say('')
        say(f'{"case":<22} {"seconds":>8}  outcome')
        for name, (outcome, seconds) in results.items():
            say(f'{name:<22} {seconds:>8.1f}  {outcome}')


if __name__ == '__main__':
    main()
