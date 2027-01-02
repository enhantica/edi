# SPDX-License-Identifier: BSD-3-Clause
"""A kept build folder links the crysta it is given, not the one of an earlier run.

CMake stores where it found a package in the build folder. The real scripts run here on a small
CMake project that asks for crysta as edi does and writes down which one it got; nothing is
compiled.
"""

import os
import runpy
import subprocess
import sys
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[3]

PROJECT = """cmake_minimum_required(VERSION 3.20)
project(small LANGUAGES NONE)
find_package(crysta CONFIG REQUIRED GLOBAL)
file(WRITE ${CMAKE_BINARY_DIR}/linked.txt "${CRYSTA_NAME}")
add_custom_target(_edi)
"""

# As tools/dev/build-local-crysta.sh leaves a checkout: an installed crysta and its commit.
BUILD_LOCAL = """set -eu
prefix="$2/build/edi-local/prefix"
mkdir -p "$prefix/lib/cmake/crysta"
echo "set(CRYSTA_NAME $(basename "$2"))" > "$prefix/lib/cmake/crysta/crystaConfig.cmake"
basename "$2" > "$prefix/.crysta-sha"
"""

RUN_NOTEBOOKS = """import os, pathlib
build = pathlib.Path(os.environ['EDI_EXTENSION_DIR']).parents[1]
print('tutorials ran with', (build / 'linked.txt').read_text())
"""

# As tools/ci/crysta_sdk.py: a folder of its own for each pinned commit.
CRYSTA_SDK = """import os, pathlib, sys
sha = os.environ['PIN']
if sys.argv[1] == 'pins':
    print(sha)
else:
    home = pathlib.Path('build/crysta-sdk').resolve() / sha
    (home / 'lib/cmake/crysta').mkdir(parents=True, exist_ok=True)
    (home / 'lib/cmake/crysta/crystaConfig.cmake').write_text(f'set(CRYSTA_NAME {sha})')
    print('provenance')
    print(home)
"""

# As tools/ci/crysta_archives.py: at a desk it brings the pinned commit's archive first.
CRYSTA_ARCHIVES = """import os, pathlib, sys
pathlib.Path('asked.txt').write_text(' '.join([*sys.argv[1:], os.environ['PIN']]))
"""

# The two programs the thread check runs: the control must report a race, the probe must not.
TSAN_PROJECT = (
    PROJECT
    + """file(WRITE ${CMAKE_BINARY_DIR}/tsan_control "#!/bin/sh
echo 'WARNING: ThreadSanitizer: data race'
exit 66
")
file(WRITE ${CMAKE_BINARY_DIR}/e04_t9_tsan_probe "#!/bin/sh
echo probe ran with ${CRYSTA_NAME}
")
execute_process(COMMAND chmod +x tsan_control e04_t9_tsan_probe
                WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
"""
)


def _write(path: Path, text: str) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding='utf-8')


def _run(tree: Path, *command: str, **extra: str) -> str:
    env = {
        name: value for name, value in os.environ.items() if name not in {'CI', 'CRYSTA_SDK_DIR'}
    }
    env['PATH'] = f'{tree / "bin"}{os.pathsep}{env["PATH"]}'
    done = subprocess.run(
        command, cwd=tree, env=env | extra, capture_output=True, text=True, check=False
    )
    print(done.stdout, done.stderr)
    assert done.returncode == 0, 'the script itself runs to its end'
    return done.stdout


@pytest.fixture
def tree(tmp_path: Path) -> Path:
    """An empty edi checkout whose `python` is this one."""
    tree = tmp_path / 'edi'
    (tree / 'bin').mkdir(parents=True)
    (tree / 'bin/python').symlink_to(sys.executable)
    return tree


def _large_files_first(tree: Path) -> None:
    """The real step that compiles the large files first, and the files it names."""
    script = 'tools/ci/compile_large.py'
    _write(tree / script, (ROOT / script).read_text(encoding='utf-8'))
    for name in runpy.run_path(str(ROOT / script))['LARGE']:
        _write(tree / name, '')


@pytest.mark.skipif(sys.platform == 'win32', reason='a shell script for Linux and macOS')
def test_tutorials_run_with_the_checkout_named(tree: Path, tmp_path: Path) -> None:
    script = 'tools/dev/notebooks-with-crysta.sh'
    _write(tree / script, (ROOT / script).read_text(encoding='utf-8'))
    _large_files_first(tree)
    _write(tree / 'tools/dev/build-local-crysta.sh', BUILD_LOCAL)
    _write(tree / 'tools/data/build_collection.py', '')
    _write(tree / 'website/run_notebooks.py', RUN_NOTEBOOKS)
    _write(tree / 'CMakeLists.txt', PROJECT)
    for name in ('main', 'fix'):
        (tmp_path / name).mkdir()
        out = _run(tree, 'bash', script, str(tmp_path / name))
        recorded = (tree / 'build/local-crysta/.crysta-linked-sha').read_text(encoding='utf-8')
        assert recorded.strip() == name, 'the build folder records the checkout given'
        assert out.splitlines()[-1] == f'tutorials ran with {name}', (
            'the tutorials run with the checkout given'
        )


@pytest.mark.skipif(not sys.platform.startswith('linux'), reason='the thread check is Linux only')
def test_thread_check_follows_a_moved_pin(tree: Path) -> None:
    script = 'tools/ci/tsan-worker.sh'
    _write(tree / script, (ROOT / script).read_text(encoding='utf-8'))
    _large_files_first(tree)
    _write(tree / 'tools/ci/crysta_sdk.py', CRYSTA_SDK)
    _write(tree / 'tools/ci/crysta_archives.py', CRYSTA_ARCHIVES)
    _write(tree / 'tools/ci/crysta-compile.sh', 'echo key')
    _write(tree / 'tests/unit/cpp/e04_t9_tsan_probe.cpp', '')
    _write(tree / 'tools/ci/tsan/CMakeLists.txt', TSAN_PROJECT)
    for pin in ('pin1', 'pin2'):
        out = _run(tree, 'bash', script, PIN=pin)
        assert (tree / 'asked.txt').read_text(encoding='utf-8') == f'desk linux-64-tsan {pin}', (
            'the thread check asks for the public archive of the pinned commit first'
        )
        assert f'(crysta {pin} and' in out, 'the check prints the pinned commit'
        assert f'probe ran with {pin}' in out, 'the check runs with the pinned commit'


WINDOWS_ROUTE = """import importlib.util, pathlib, sys
tools, tree, prefix = map(pathlib.Path, sys.argv[1:4])
sys.path.insert(0, str(tools / 'ci'))
script = tools / 'ci/app-windows-build.py'
spec = importlib.util.spec_from_file_location('app_windows_build', script)
route = importlib.util.module_from_spec(spec)
spec.loader.exec_module(route)
route.build.ROOT = tree
route.build.resolve_qt_prefix = lambda given: tree / 'qt'
route.build.acquire_sdk = lambda source: prefix
sys.argv = [str(script), '--crysta-source', str(tree), '--work', str(tree / 'work')]
sys.argv.append('--configure-only')
route.main()
"""


@pytest.mark.skipif(sys.platform == 'win32', reason='the stand-in python is a symbolic link')
def test_windows_app_build_follows_a_moved_pin(tree: Path) -> None:
    _write(tree / 'CMakeLists.txt', PROJECT)
    _write(tree / 'include/crysta/model.hpp', '')
    for pin in ('pin1', 'pin2'):
        prefix = tree / 'sdk' / pin
        _write(prefix / 'lib/cmake/crysta/crystaConfig.cmake', f'set(CRYSTA_NAME {pin})')
        _run(
            tree, sys.executable, '-c', WINDOWS_ROUTE, str(ROOT / 'tools'), str(tree), str(prefix)
        )
        assert (tree / 'work/app/linked.txt').read_text(encoding='utf-8') == pin, (
            'the app links the pinned commit'
        )
