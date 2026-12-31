#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Compile the app with MSVC and edi's warnings as errors (ADR-0093): CI's `Windows` job.

    python tools/ci/app-windows-build.py --crysta-source DIR --work DIR

It takes Qt, the crysta SDK and the compiler settings from the installer's own build
(tools/installer/build.py), so the app compiles as the Windows installer compiles it, and stops
once edi_app, the CLI and edi_app_tests (the Qt Quick Test runner tools/ci/windows_app_cases.py
runs) are built and carry the UTF-8 code page (ADR-0113): nothing is staged.
"""

from __future__ import annotations

import argparse
import subprocess
import sys
from importlib import import_module
from pathlib import Path

import windows_app_artifact

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'installer'))
build = import_module('build')


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__.split('\n\n', 1)[0])
    parser.add_argument('--crysta-source', type=Path, required=True)
    parser.add_argument('--work', type=Path, required=True)
    parser.add_argument('--artifact', type=Path)
    parser.add_argument('--configure-only', action='store_true')
    args = parser.parse_args()
    if not (args.crysta_source / 'include/crysta/model.hpp').is_file():
        raise SystemExit('app-windows-build: the crysta source checkout is missing')
    qt = build.resolve_qt_prefix(None)
    prefix = build.acquire_sdk(args.crysta_source.resolve())
    app = args.work.resolve() / 'app'
    build.run([
        'cmake',
        '-S',
        build.ROOT,
        '-B',
        app,
        '-G',
        'Ninja',
        '-DCMAKE_BUILD_TYPE=Release',
        f'-DPython_EXECUTABLE={sys.executable}',
        '-DCMAKE_CXX_FLAGS=' + build.WINDOWS_CXX_FLAGS,
        '-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreadedDLL',
        '-DEDI_WERROR=ON',
        '-DEDI_BUILD_APP=ON',
        '-DEDI_BUILD_BINDINGS=OFF',
        f'-DCMAKE_PREFIX_PATH={prefix.as_posix()};{qt.as_posix()}',
        # CMake remembers where it found crysta; a kept work folder must follow a moved pin.
        f'-Dcrysta_DIR={prefix.as_posix()}/lib/cmake/crysta',
    ])
    if args.configure_only:
        return
    # Every file compiles even after one fails, so one run lists every warning made an error.
    targets = ['--target', 'edi_app', 'easydiffraction', 'edi_app_tests']
    large = Path(__file__).resolve().parent / 'compile_large.py'
    build.run([sys.executable, large, app, *targets[1:], '--keep-going'])
    build.run(['cmake', '--build', app, *targets, '--parallel', '4', '--', '-k', '0'])
    # The programs' own embedded manifests, and Python's, which must fail the same check.
    check = Path(__file__).resolve().parent / 'windows_manifest.py'
    # qt_standard_project_setup puts the programs of every directory added after it, the app's,
    # in the build's top folder on Windows; the CLI is added before it and keeps its own. The
    # test runner opens the same non-ASCII paths the app does, so it needs the same code page.
    programs = [app / 'edi_app.exe', app / 'cli/easydiffraction.exe', app / 'edi_app_tests.exe']
    subprocess.run([sys.executable, check, *programs], check=True)
    subprocess.run([sys.executable, check, '--refused', sys.executable], check=True)
    if args.artifact is not None:
        windows_app_artifact.pack(args.work, args.artifact, prefix)


if __name__ == '__main__':
    main()
