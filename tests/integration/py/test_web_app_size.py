# SPDX-License-Identifier: BSD-3-Clause
"""The packed web app is checked against the largest file GitHub takes into a repository."""

import subprocess
import sys
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[3]
# GitHub documents that it blocks files larger than 100 MiB, so a file of exactly that size passes.
LARGEST = 100 * 1024 * 1024


@pytest.mark.parametrize(('size', 'taken'), [(LARGEST, True), (LARGEST + 1, False)])
def test_the_main_file_of_the_web_app_may_be_as_large_as_github_takes(tmp_path, size, taken):
    main = tmp_path / 'web' / 'edi_app.wasm'
    main.parent.mkdir()
    with main.open('wb') as file:
        file.truncate(size)
    result = subprocess.run(
        [sys.executable, str(ROOT / 'tools/ci/web_size.py'), str(tmp_path)],
        capture_output=True,
        text=True,
        timeout=30,
        check=False,
    )
    assert (result.returncode == 0) == taken, (
        f'A main file of {size} bytes is {"taken" if taken else "refused"}: {result.stderr}'
    )
    if not taken:
        assert f'edi_app.wasm takes {size} bytes' in result.stderr, (
            'The refusal names the file and its size'
        )
