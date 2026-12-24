# SPDX-License-Identifier: BSD-3-Clause
"""A build tree used again with another crysta links that one, not the first it found.

The scripts run as they are, with the real CMake, on a small project that asks for crysta as edi
does and writes down which one it got. Building crysta and running the tutorials are stand-ins.
"""

from __future__ import annotations

import os
import shutil
import subprocess
import sys
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[3]
pytestmark = pytest.mark.skipif(
    sys.platform == 'win32', reason='the scripts are for Linux and macOS'
)
PROJECT = """\
cmake_minimum_required(VERSION 3.20)
project(small NONE)
find_package(crysta CONFIG REQUIRED)
file(WRITE "${CMAKE_BINARY_DIR}/linked" "${CRYSTA_NAME}")
add_custom_target(_edi)
"""


def _write(path: Path, text: str) -> Path:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding='utf-8')
    path.chmod(0o755)
    return path


def _crysta(prefix: Path, name: str) -> Path:
    """An installed crysta that says its name; the commit beside it is the name too."""
    _write(prefix / 'lib/cmake/crysta/crystaConfig.cmake', f'set(CRYSTA_NAME {name})\n')
    _write(prefix / '.crysta-sha', f'{name}\n')
    return prefix


def _run(root: Path, script: str, *arguments: str, **more: str) -> str:
    env = {k: v for k, v in os.environ.items() if k not in {'CI', 'crysta_DIR', 'CRYSTA_SDK_DIR'}}
    env['PATH'] = f'{root / "bin"}{os.pathsep}{env["PATH"]}'
    done = subprocess.run(
        ['bash', str(root / script), *arguments],
        env=env | more,
        capture_output=True,
        text=True,
        check=False,
    )
    assert done.returncode == 0, f'the script ends well: {done.stdout}{done.stderr}'
    return done.stdout


@pytest.fixture
def root(tmp_path: Path) -> Path:
    tree = tmp_path / 'edi'
    for script in ('tools/dev/notebooks-with-crysta.sh', 'tools/ci/tsan-worker.sh'):
        (tree / script).parent.mkdir(parents=True)
        shutil.copy(ROOT / script, tree / script)
    return tree


def test_tutorials_run_with_the_checkout_they_name(root: Path) -> None:
    _write(root / 'CMakeLists.txt', PROJECT)
    _write(root / 'tools/dev/build-local-crysta.sh', 'exit 0\n')
    _write(root / 'bin/python', '#!/bin/sh\nexit 0\n')
    (root / 'website').mkdir()
    for name in ('main', 'fix'):
        checkout = root.parent / name
        _crysta(checkout / 'build/edi-local/prefix', name)
        _run(root, 'tools/dev/notebooks-with-crysta.sh', str(checkout))
        build = root / 'build/local-crysta'
        assert (build / '.crysta-linked-sha').read_text().strip() == name, (
            'the record names the checkout asked for'
        )
        assert (build / 'linked').read_text() == name, 'the package links the checkout asked for'


@pytest.mark.skipif(sys.platform != 'linux', reason='the sanitizer check runs on Linux only')
def test_the_thread_check_follows_the_pin(root: Path) -> None:
    # The two programs the script starts afterwards: one reports a race, the other nothing.
    control = '#!/bin/sh\\necho WARNING: ThreadSanitizer: data race\\nexit 66\\n'
    _write(
        root / 'tools/ci/tsan/CMakeLists.txt',
        PROJECT
        + f'file(WRITE "${{CMAKE_BINARY_DIR}}/tsan_control" "{control}")\n'
        + 'file(WRITE "${CMAKE_BINARY_DIR}/e04_t9_tsan_probe" "#!/bin/sh\\n")\n'
        + 'file(CHMOD "${CMAKE_BINARY_DIR}/tsan_control" "${CMAKE_BINARY_DIR}/e04_t9_tsan_probe"\n'
        + '     PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)\n',
    )
    _write(root / 'tests/unit/cpp/e04_t9_tsan_probe.cpp', '')
    _write(root / 'tools/ci/crysta-compile.sh', 'echo key\n')
    _write(root / 'bin/python', '#!/bin/sh\necho "the archive"\necho "$SMALL_SDK"\n')
    for name in ('earlier-pin', 'later-pin'):
        sdk = _crysta(root / 'build/crysta-sdk' / name, name)
        _run(root, 'tools/ci/tsan-worker.sh', SMALL_SDK=str(sdk))
        assert (root / 'build/tsan/edi/linked').read_text() == name, (
            'the thread check links the pinned crysta'
        )
