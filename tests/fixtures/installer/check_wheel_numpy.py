# SPDX-License-Identifier: BSD-3-Clause
"""A release build checks its wheel on one pinned NumPy, the nightly build on the newest."""

import sys
from pathlib import Path
from unittest.mock import patch

import pytest

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / 'tools/installer'))

import python_wheel  # noqa: E402


@pytest.mark.parametrize('newest', [False, True])
def test_only_the_nightly_build_asks_the_index_for_a_version(tmp_path, newest):
    with patch.object(python_wheel, 'run') as run:
        python_wheel.install_wheel(Path('python'), Path('edi.whl'), {}, tmp_path, newest=newest)
    commands = [call.args[0][5:] for call in run.call_args_list]
    pinned = [['--require-hashes', '-r', python_wheel.NUMPY], ['--no-index', Path('edi.whl')]]
    assert commands == ([[Path('edi.whl')]] if newest else pinned)


def test_the_pin_has_one_version_and_a_checksum_per_platform():
    first, *checksums = [
        line.strip(' \\')
        for line in python_wheel.NUMPY.read_text(encoding='utf-8').splitlines()
        if not line.startswith('#')
    ]
    assert first.startswith('numpy==')
    assert len(checksums) == len(set(checksums)) == len(python_wheel.TAGS)
    assert all(line.startswith('--hash=sha256:') and len(line) == 78 for line in checksums)
