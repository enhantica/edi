# SPDX-License-Identifier: BSD-3-Clause
"""A Python thread loading or saving a project never holds the interpreter while it waits.

A write set holds the project's lock while it runs its Python check (ADR-0137). Another thread
that calls Project.load or save_as on the same folder meanwhile waits for that lock; if it kept
the interpreter while waiting, the check could never run again and both threads would stop. The
pair runs in a child interpreter with a time limit, so a stop fails the test, not the suite.
"""

import shutil
import subprocess
import sys
import textwrap
from pathlib import Path

import pytest

_ROOT = Path(__file__).resolve().parents[1]
_PROJECT = _ROOT / 'docs' / 'user' / 'cli' / 'pd-xray-cwl_pbso4-lab' / 'project'

_PAIR = textwrap.dedent(
    """
    import sys, threading
    import edi
    from edi import _project_output

    root, call = sys.argv[1], sys.argv[2]
    held, entering = threading.Event(), threading.Event()
    errors = []

    def check():
        held.set()
        entering.wait(30)
        # The other thread is now in its call and waits for the lock this one holds.
        threading.Event().wait(0.5)

    def write():
        try:
            _project_output.write_project_files(root, [(root + '/notes.txt', 'held')], check=check)
        except Exception as error:
            errors.append(repr(error))

    def other():
        try:
            entering.set()
            if call == 'load':
                edi.Project.load(root)
            else:
                edi.Project.load(root + '-copy').save_as(root)
        except Exception as error:
            errors.append(repr(error))

    writer = threading.Thread(target=write)
    writer.start()
    held.wait(30)
    second = threading.Thread(target=other)
    second.start()
    writer.join()
    second.join()
    print('errors', errors)
    sys.exit(1 if errors else 0)
    """
)


@pytest.mark.parametrize('call', ['load', 'save_as'])
def test_a_thread_waiting_for_a_held_project_lets_the_holder_finish(tmp_path, call):
    root = tmp_path / 'project'
    shutil.copytree(_PROJECT, root)
    shutil.copytree(_PROJECT, tmp_path / 'project-copy')
    done = subprocess.run(
        [sys.executable, '-c', _PAIR, str(root), call],
        capture_output=True,
        text=True,
        timeout=120,
        check=False,
    )
    output = f'{done.stdout[-2000:]} {done.stderr[-2000:]}'
    assert done.returncode == 0, f'Both threads finish without error ({call}): {output}'
    if call == 'load':
        written = (root / 'notes.txt').read_text(encoding='utf-8')
        assert written == 'held', 'The held write set completed'
    else:
        # The save waited for the write set and then replaced the folder, which drops the file it
        # does not write; a save before the write set would have left it.
        assert not (root / 'notes.txt').exists(), 'The save ran after the held write set'
        assert (root / 'project.edi').is_file(), 'The save wrote the project'
