# SPDX-License-Identifier: BSD-3-Clause
"""The sync's locking and rollback, on a scratch checkout and a fake motif build (no network).

pixi run motif-sync-test
"""

from __future__ import annotations

import sys
import tempfile
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parent))
import sync

OLD = b'old'


@pytest.fixture
def checkout(tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> Path:
    """A checkout holding old copies, and a motif build with new ones."""
    monkeypatch.setattr(sync, 'ROOT', tmp_path)
    monkeypatch.setattr(sync, 'PIN', tmp_path / 'tools/motif/pin.json')
    monkeypatch.setattr(sync, 'REPORT', tmp_path / sync.FILES['dist/report-icons.js'])
    build = {}
    for source, target in sync.FILES.items():
        path = tmp_path / target
        path.parent.mkdir(parents=True, exist_ok=True)
        if source == 'dist/report-icons.js':
            path.write_text(f'a\n{sync.BEGIN}old\n{sync.END}b\n')
            build[source] = f'{sync.BEGIN}new\n{sync.END}'.encode()
        else:
            path.write_bytes(OLD)
            build[source] = b'new ' + source.encode()
    sync.PIN.parent.mkdir(parents=True)
    sync.PIN.write_bytes(OLD)
    monkeypatch.setattr(sync, 'motif', lambda _commit: build)
    return tmp_path


def snapshot(root: Path) -> dict[str, bytes]:
    # build/ holds only the lock file.
    files = (p for p in root.rglob('*') if p.is_file() and p.parts[len(root.parts)] != 'build')
    return {p.relative_to(root).as_posix(): p.read_bytes() for p in files}


def test_a_second_sync_refuses_while_one_holds_the_lock(checkout: Path) -> None:
    before = snapshot(checkout)
    with sync.locked(), pytest.raises(sync.RefusedError, match='another motif sync'):
        sync.sync('0' * 40)
    assert snapshot(checkout) == before  # noqa: S101 - a pytest test


def test_every_previous_file_is_read_before_anything_is_staged(
    checkout: Path, monkeypatch: pytest.MonkeyPatch
) -> None:
    events = []
    read, make = Path.read_bytes, tempfile.mkstemp

    def reading(self: Path) -> bytes:
        events.append(('read', self))
        return read(self)

    def making(*args: object, **kwargs: object) -> tuple[int, str]:
        events.append(('stage', None))
        return make(*args, **kwargs)

    monkeypatch.setattr(Path, 'read_bytes', reading)
    monkeypatch.setattr(tempfile, 'mkstemp', making)
    sync.sync('0' * 40)
    first = events.index(('stage', None))
    targets = {checkout / t for t in sync.FILES.values()} | {sync.PIN}
    assert targets <= {path for kind, path in events[:first] if kind == 'read'}  # noqa: S101 - a pytest test


def test_a_failed_publish_restores_every_file_it_can_and_names_the_rest(
    checkout: Path, monkeypatch: pytest.MonkeyPatch
) -> None:
    replace, write = Path.replace, Path.write_bytes
    calls = {'replace': 0}
    unrestorable = checkout / sync.FILES['dist/ed-solid.ttf']

    def failing_replace(self: Path, target: Path) -> Path:
        calls['replace'] += 1
        if calls['replace'] == 4:
            raise OSError('simulated rename failure')
        return replace(self, target)

    def failing_write(self: Path, data: bytes) -> int:
        if self == unrestorable:
            raise OSError('simulated restore failure')
        return write(self, data)

    before = snapshot(checkout)
    monkeypatch.setattr(Path, 'replace', failing_replace)
    monkeypatch.setattr(Path, 'write_bytes', failing_write)
    with pytest.raises(sync.RefusedError) as refused:
        sync.sync('0' * 40)
    assert 'NOT restored: ' + sync.FILES['dist/ed-solid.ttf'] in str(refused.value)  # noqa: S101 - a pytest test
    after = snapshot(checkout)
    # No staged file is left, and everything but the one failed restore is as it was.
    assert after.keys() == before.keys()  # noqa: S101 - a pytest test
    changed = [name for name in after if after[name] != before[name]]
    assert changed == [sync.FILES['dist/ed-solid.ttf']]  # noqa: S101 - a pytest test
