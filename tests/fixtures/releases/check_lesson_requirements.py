# SPDX-License-Identifier: BSD-3-Clause
"""The packages the lesson notebooks run with are pinned by their checksums."""

import os
import re
import sys
from pathlib import Path
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[3]
sys.path[:0] = [str(ROOT / 'website'), str(ROOT / 'tools/release')]

import notebook_wheel  # noqa: E402

LOCK = ROOT / 'website/lesson-requirements.txt'


def test_every_package_has_one_version_and_its_checksums():
    entries = re.split(r'\n(?=[a-z])', LOCK.read_text(encoding='utf-8'))[1:]
    pinned = {entry.split('==')[0] for entry in entries}
    for entry in entries:
        first, *checksums = entry.rstrip().split('\\\n')
        assert re.fullmatch(r'[a-z0-9-]+==[\w.]+( ; .+)? ', first), first
        assert checksums, first
        assert all(re.fullmatch(r' +--hash=sha256:[0-9a-f]{64} ?', c) for c in checksums), first
    asked = LOCK.with_suffix('.in').read_text(encoding='utf-8').splitlines()
    assert {line for line in asked if not line.startswith('#')} <= pinned


def test_pip_takes_the_pinned_packages_and_then_the_wheel_without_an_index(tmp_path):
    with patch.object(notebook_wheel.subprocess, 'run') as run:
        notebook_wheel.install(Path('python'), tmp_path / 'edi.whl', dict(os.environ), tmp_path)
    first, second = (call.args[0] for call in run.call_args_list)
    assert first[-3:] == ['--require-hashes', '-r', LOCK]
    assert second[-2:] == ['--no-index', tmp_path / 'edi.whl']
    assert all(call.kwargs['check'] for call in run.call_args_list)
