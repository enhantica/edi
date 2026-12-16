# SPDX-License-Identifier: BSD-3-Clause
"""The core, whose version every report names, carries the version a release build is given."""

import subprocess
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[3]


@pytest.mark.parametrize(('given', 'named'), [('26.20', '26.20'), ('', '0.0.0-dev')])
def test_core_names_the_version_of_a_release_build(tmp_path, given, named):
    (tmp_path / 'main.cpp').write_text(
        '#include "edi/version.hpp"\n#include <iostream>\n'
        'int main() { std::cout << edi::core_version(); }\n',
        encoding='utf-8',
    )
    root = ROOT.as_posix()
    (tmp_path / 'CMakeLists.txt').write_text(
        'cmake_minimum_required(VERSION 3.26)\nproject(version LANGUAGES CXX)\n'
        f'include("{root}/cmake/edi_core_sources.cmake")\nedi_core_sources("{root}" sources)\n'
        'list(FILTER sources INCLUDE REGEX "/core/src/version[.]cpp$")\n'
        'add_executable(runner main.cpp ${sources})\n'
        'target_compile_features(runner PRIVATE cxx_std_20)\n'
        f'target_include_directories(runner PRIVATE "{root}/core/include")\n',
        encoding='utf-8',
    )
    build = tmp_path / 'build'
    subprocess.run(
        ['cmake', '-G', 'Ninja', '-S', tmp_path, '-B', build, f'-DEDI_RELEASE_VERSION={given}'],
        check=True,
        timeout=30,
    )
    subprocess.run(['cmake', '--build', build, '--target', 'runner'], check=True, timeout=30)
    runner = build / ('runner.exe' if (build / 'runner.exe').is_file() else 'runner')
    reported = subprocess.run([runner], capture_output=True, text=True, check=True, timeout=5)
    assert reported.stdout == named, 'The core names the version its build was given.'
