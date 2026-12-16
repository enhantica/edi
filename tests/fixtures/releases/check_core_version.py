# SPDX-License-Identifier: BSD-3-Clause
"""The core, whose version every report names, carries the version a release build is given."""

import subprocess
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[3]


@pytest.mark.parametrize(('given', 'named'), [('26.20', '26.20'), ('', '0.0.0-dev')])
def test_core_names_the_version_of_a_release_build(tmp_path, given, named):
    assert printed(tmp_path, 'edi::core_version()', given) == named, (
        'The core names the version its build was given.'
    )


def test_web_build_names_the_release_of_its_own_commit_or_the_commit(tmp_path):
    build, web = 'edi::build_commit()', 'edi::web_version'
    commit, *named = printed(
        tmp_path,
        f'{build} << \' \' << {web}("26.20", {build}) << \' \' << {web}("26.20", "other")'
        f" << ' ' << {web}(\"\", {build}) << ' ' << {web}(nullptr, nullptr)",
    ).split()
    assert named == ['26.20', *['dev+' + commit[:7]] * 3], (
        'A web build names a release only for its own commit, else its commit.'
    )


def printed(folder, expression, release=''):
    """What a program built from the core's version source prints for `expression`."""
    (folder / 'main.cpp').write_text(
        '#include "edi/version.hpp"\n#include <iostream>\n'
        f'int main() {{ std::cout << {expression}; }}\n',
        encoding='utf-8',
    )
    root = ROOT.as_posix()
    (folder / 'CMakeLists.txt').write_text(
        'cmake_minimum_required(VERSION 3.26)\nproject(version LANGUAGES CXX)\n'
        f'include("{root}/cmake/edi_core_sources.cmake")\nedi_core_sources("{root}" sources)\n'
        'list(FILTER sources INCLUDE REGEX "/(core/src/version|edi_core_build_commit)[.]cpp$")\n'
        'add_executable(runner main.cpp ${sources})\n'
        'add_dependencies(runner edi_core_build_commit)\n'
        'target_compile_features(runner PRIVATE cxx_std_20)\n'
        f'target_include_directories(runner PRIVATE "{root}/core/include")\n',
        encoding='utf-8',
    )
    build = folder / 'build'
    subprocess.run(
        ['cmake', '-G', 'Ninja', '-S', folder, '-B', build, f'-DEDI_RELEASE_VERSION={release}'],
        check=True,
        timeout=30,
    )
    subprocess.run(['cmake', '--build', build, '--target', 'runner'], check=True, timeout=30)
    runner = build / ('runner.exe' if (build / 'runner.exe').is_file() else 'runner')
    result = subprocess.run([runner], capture_output=True, text=True, check=True, timeout=5)
    return result.stdout
