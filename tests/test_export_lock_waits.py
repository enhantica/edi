# SPDX-License-Identifier: BSD-3-Clause
"""export_zip waits for a held lock without holding the interpreter.

Another Python thread may hold the destination's lock or the project folder's lock and need the
interpreter to let it go. The pair runs in a child interpreter with a time limit, so a stop fails
the test, not the suite.
"""

import shutil
import subprocess
import sys
import textwrap
import zipfile
from pathlib import Path

import pytest

_ROOT = Path(__file__).resolve().parents[1]
_PROJECT = _ROOT / 'docs' / 'user' / 'cli' / 'pd-xray-cwl_pbso4-lab' / 'project'

_PAIR = textwrap.dedent(
    """
    import sys, threading
    import edi
    from edi import _edi as native
    from edi import _project_output

    root, target, held_lock = sys.argv[1], sys.argv[2], sys.argv[3]
    project = edi.Project.load(root)
    held, entering = threading.Event(), threading.Event()
    errors = []

    def wait_for_the_other():
        held.set()
        entering.wait(30)
        # The other thread is now in export_zip and waits for the lock this one holds.
        threading.Event().wait(0.5)

    def hold():
        try:
            if held_lock == 'destination':
                with native._ProjectLock(target, settle=False):
                    wait_for_the_other()
            else:
                _project_output.write_project_files(
                    root, [(root + '/notes.txt', 'held')], check=wait_for_the_other
                )
        except Exception as error:
            errors.append(repr(error))

    def export():
        try:
            entering.set()
            project.export_zip(target)
        except Exception as error:
            errors.append(repr(error))

    holder = threading.Thread(target=hold)
    holder.start()
    held.wait(30)
    exporter = threading.Thread(target=export)
    exporter.start()
    holder.join()
    exporter.join()
    print('errors', errors)
    sys.exit(1 if errors else 0)
    """
)


@pytest.mark.parametrize('held_lock', ['destination', 'source'])
def test_export_waiting_for_a_lock_lets_the_holder_finish(tmp_path, held_lock):
    root = tmp_path / 'project'
    shutil.copytree(_PROJECT, root)
    target = tmp_path / 'exported.zip'
    done = subprocess.run(
        [sys.executable, '-c', _PAIR, str(root), str(target), held_lock],
        capture_output=True,
        text=True,
        timeout=120,
        check=False,
    )
    output = f'{done.stdout[-2000:]} {done.stderr[-2000:]}'
    assert done.returncode == 0, f'Both threads finish without error ({held_lock}): {output}'
    with zipfile.ZipFile(target) as archive:
        assert 'project.edi' in [Path(name).name for name in archive.namelist()]
    if held_lock == 'source':
        assert (root / 'notes.txt').read_text(encoding='utf-8') == 'held'
