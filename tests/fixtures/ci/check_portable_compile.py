# SPDX-License-Identifier: BSD-3-Clause
"""The portable compile job on a small project: what it compiles and what it refuses (ADR-0153)."""

from __future__ import annotations

import ntpath
import posixpath
import subprocess
import sys
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / 'tools/ci'))
import portable_compile  # noqa: E402 - the script under test

CMAKE = """\
cmake_minimum_required(VERSION 3.24)
project(small CXX)
set(CMAKE_CXX_STANDARD 20)
add_library(small OBJECT core/one.cpp core/two.cpp core/other.cpp core/engine.cpp)
if(APPLE)
    target_sources(small PRIVATE app/mac_listed.mm)
endif()
# target_sources(small PRIVATE app/mac_only.mm)
set_source_files_properties(app/mac_only.mm PROPERTIES COMPILE_DEFINITIONS A=1)
set(UNUSED app/mac_only.mm)
"""
FILES = {
    'CMakeLists.txt': CMAKE,
    'core/shared.hpp': '#pragma once\ninline int shared() { return 1; }\n',
    'core/inner.hpp': '#pragma once\ntemplate <class T> T inner(T v) { return v; }\n',
    'core/outer.hpp': '#pragma once\n#include "inner.hpp"\n',
    'core/unused.hpp': '#pragma once\ninline int unused() { return 1; }\n',
    'core/system.hpp': '#pragma once\ninline int system_name() { return 1; }\n',
    'core/one.cpp': '#include "shared.hpp"\nint one() { return shared(); }\n',
    'core/two.cpp': '#include "shared.hpp"\n#include "outer.hpp"\n'
    'int two() { return inner(shared()); }\n',
    'core/other.cpp': '#ifdef _WIN32\n#include "system.hpp"\n#endif\nint other() { return 3; }\n',
    'app/mac_only.mm': 'int mac() { return 1; }\n',
    'app/mac_listed.mm': 'int listed() { return 1; }\n',
    'core/engine.hpp': '#pragma once\n#if __has_include("crysta/engine.hpp")\n'
    '#include "crysta/engine.hpp"\n#endif\n',
    'core/engine.cpp': '#include "engine.hpp"\nint engine() { return ENGINE; }\n',
    'pixi.toml': "[activation.env]\n  CRYSTA_COMMIT = '" + 'a' * 40 + "'\n",
    'pixi.lock': 'environments:\n  app:\n    packages:\n    - conda: clang-1\n',
}
REFUSED = {'a missing name': ('int f() { return absent; }\n', "'absent' was not declared")}


def commit(root: Path, **files: str) -> str:
    for name, text in files.items():
        path = root / name.replace('__', '/').replace('_dot_', '.')
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding='utf-8')
    for command in (
        ['add', '--all'],
        ['-c', 'user.name=t', '-c', 'user.email=t@localhost', 'commit', '-qm', 'step'],
    ):
        subprocess.run(['git', '-C', str(root), *command], check=True)
    return subprocess.check_output(
        ['git', '-C', str(root), 'rev-parse', 'HEAD'], text=True
    ).strip()


@pytest.fixture
def project(tmp_path, monkeypatch):
    root = tmp_path / 'project'
    root.mkdir()
    subprocess.run(['git', 'init', '-q', str(root)], check=True)
    base = commit(root, **FILES, _dot_gitignore='build/\n')

    def configure(_project, where, build):
        subprocess.run(
            ['cmake', '-S', where, '-B', build, '-G', 'Ninja', '-DCMAKE_CXX_COMPILER=g++']
            + ['-DCMAKE_EXPORT_COMPILE_COMMANDS=ON', '-DCMAKE_CXX_FLAGS=-DENGINE=1'],
            check=True,
            stdout=subprocess.DEVNULL,
        )

    monkeypatch.setattr(portable_compile, 'configure', configure)
    monkeypatch.delenv('PIXI_PROJECT_MANIFEST', raising=False)
    monkeypatch.setattr(portable_compile, 'REFUSED', REFUSED)
    monkeypatch.setattr(portable_compile, 'ROOT', root)
    return root, base


def compiled(root: Path, base: str) -> set[str]:
    build = root / 'build'
    portable_compile.compile_change('edi', root, base, build)
    return {
        path.name.removesuffix('.o') for path in (build / 'CMakeFiles/small.dir').rglob('*.o')
    } | {
        text
        for path in build.glob('portable/*.cpp')
        if (text := path.read_text()).startswith('#include "/')
    }


def test_every_source_naming_a_changed_header_compiles(project):
    root, base = project
    commit(root, core__shared_dot_hpp='#pragma once\ninline int shared() { return 2; }\n')
    assert compiled(root, base) >= {'one.cpp', 'two.cpp'}
    assert not (root / 'build/CMakeFiles/small.dir/core/other.cpp.o').exists()


def test_a_header_is_reached_through_another(project):
    root, base = project
    commit(
        root, core__inner_dot_hpp='#pragma once\ntemplate <class T> T inner(T v) { return +v; }\n'
    )
    assert 'two.cpp' in compiled(root, base)


def test_a_push_of_several_commits_compiles_them_all(project):
    root, base = project
    commit(root, core__one_dot_cpp='int one() { return M_PI_ABSENT; }\n')
    commit(root, core__two_dot_cpp='int two() { return 2; }\n')
    with pytest.raises(SystemExit, match='does not compile'):
        compiled(root, base)


def test_a_header_no_source_includes_compiles_alone(project):
    root, base = project
    commit(root, core__unused_dot_hpp='#pragma once\ninline int unused() { return absent; }\n')
    with pytest.raises(SystemExit, match='does not compile'):
        compiled(root, base)


def test_a_changed_option_compiles_the_sources_it_reaches(project):
    root, base = project
    option = 'set_source_files_properties(core/other.cpp PROPERTIES COMPILE_DEFINITIONS A=1)\n'
    commit(root, CMakeLists_dot_txt=CMAKE + option)
    objects = {
        path.name
        for path in (compiled(root, base) and (root / 'build')).rglob(
            'CMakeFiles/small.dir/**/*.o'
        )
    }
    assert objects == {'other.cpp.o'}


def test_no_base_compiles_everything(project):
    root, base = project
    assert compiled(root, '') >= {'one.cpp', 'two.cpp', 'other.cpp'}
    assert compiled(root, base) >= {'one.cpp', 'two.cpp', 'other.cpp'}


def test_another_platforms_listed_files_name_their_build(project, capsys):
    root, base = project
    commit(
        root,
        app__mac_listed_dot_mm='int listed() { return 2; }\n',
        core__system_dot_hpp='#pragma once\n#include <windows.h>\n',
    )
    compiled(root, base)
    printed = capsys.readouterr().out
    assert (
        'app/mac_listed.mm not compiled by this pull request: listed for the macOS build'
        in printed
    )
    assert 'core/system.hpp not compiled by this pull request: listed for the MSVC job' in printed


def test_another_platforms_file_in_no_target_fails(project):
    root, base = project
    commit(root, app__mac_only_dot_mm='int mac() { return 2; }\n')
    with pytest.raises(SystemExit, match=r'app/mac_only\.mm compiled nowhere'):
        compiled(root, base)


def test_a_new_crysta_pin_compiles_what_uses_crysta(project, capsys):
    root, base = project
    commit(root, pixi_dot_toml="[activation.env]\n  CRYSTA_COMMIT = '" + 'b' * 40 + "'\n")
    assert compiled(root, base) == {'engine.cpp'}
    assert 'the crysta pin moved' in capsys.readouterr().out


def test_a_changed_compiler_lock_compiles_everything(project, monkeypatch):
    root, base = project
    monkeypatch.setenv('PIXI_PROJECT_MANIFEST', str(root / 'pixi.toml'))
    monkeypatch.setenv('PIXI_ENVIRONMENT_NAME', 'app')
    commit(root, pixi_dot_lock='environments:\n  app:\n    packages:\n    - conda: clang-2\n')
    assert compiled(root, base) >= {'one.cpp', 'two.cpp', 'other.cpp', 'engine.cpp'}


def test_nothing_to_compile_returns_early(project, capsys):
    root, base = project
    commit(root, README_dot_md='text\n')
    portable_compile.compile_change('edi', root, base, root / 'build')
    assert 'no C++, CMake file, crysta pin or compiler changed' in capsys.readouterr().out


def test_a_product_file_in_no_build_fails(project):
    root, base = project
    commit(root, core__forgotten_dot_cpp='int forgotten() { return 1; }\n')
    with pytest.raises(SystemExit, match=r'core/forgotten\.cpp compiled nowhere'):
        compiled(root, base)


@pytest.mark.parametrize(
    ('sample', 'expected'),
    [('int f() { return 1; }\n', 'absent'), ('int f( {\n', "'absent' was not declared")],
)
def test_a_control_needs_its_own_error(project, monkeypatch, sample, expected):
    root, base = project
    commit(root, core__one_dot_cpp='int one() { return 2; }\n')
    monkeypatch.setattr(portable_compile, 'REFUSED', {'the sample': (sample, expected)})
    with pytest.raises(SystemExit, match='control: the sample is not refused'):
        compiled(root, base)


WEB_CMAKE = """\
cmake_minimum_required(VERSION 3.24)
project(web CXX)
add_library(page OBJECT app/src/web_page.cpp)
add_library(tool OBJECT EXCLUDE_FROM_ALL app/src/web_tool.cpp)
"""
WEB_FILES = {
    'CMakeLists.txt': WEB_CMAKE,
    'app/src/web_only.hpp': '#pragma once\ninline int only() { return 1; }\n',
    'app/src/web_page.cpp': (
        '#ifdef WITH_ONLY\n#include "web_only.hpp"\n#endif\nint page() { return 1; }\n'
    ),
    'app/src/web_tool.cpp': 'int tool() { return 1; }\n',
}


@pytest.fixture
def web(tmp_path):
    """A browser-only project, built for its `page` target alone."""
    root = tmp_path / 'web'
    root.mkdir()
    subprocess.run(['git', 'init', '-q', str(root)], check=True)
    commit(root, **WEB_FILES, _dot_gitignore='build/\n')

    def build(*flags: str, target: str = 'page') -> set[str]:
        """Configure and build `target` in the same tree as before, and read what `page` read."""
        tree = root / 'build'
        subprocess.run(
            ['cmake', '-S', root, '-B', tree, '-G', 'Ninja', '-DCMAKE_CXX_COMPILER=g++', *flags],
            check=True,
            stdout=subprocess.DEVNULL,
        )
        subprocess.run(['ninja', '-C', tree, target], check=True, stdout=subprocess.DEVNULL)
        return portable_compile.built_read(root, tree, ('page',))

    return root, build


def test_a_source_of_a_target_the_build_leaves_unbuilt_is_named(web):
    root, build = web
    read = build('-DCMAKE_CXX_FLAGS=-DWITH_ONLY')
    assert portable_compile.handed('edi', root, read, 'web', 'wasm') == ['app/src/web_tool.cpp']


def test_a_header_the_build_did_not_read_is_named(web):
    # The include stands in the source, but this configuration leaves it out.
    root, build = web
    read = build()
    assert portable_compile.handed('edi', root, read, 'web', 'wasm') == [
        'app/src/web_only.hpp',
        'app/src/web_tool.cpp',
    ]
    assert portable_compile.handed('edi', root, read, 'mac', 'arm') == []


def test_a_list_of_read_files_serves_for_a_build(web, tmp_path):
    root, _ = web
    names = tmp_path / 'read.txt'
    names.write_text('app/src/web_page.cpp\napp/src/web_only.hpp\napp/src/web_tool.cpp\n')
    read = portable_compile.built_read(root, names)
    assert portable_compile.handed('edi', root, read, 'web', 'wasm') == []


def test_an_exported_tree_is_read_without_git(web, tmp_path):
    root, _ = web
    exported = tmp_path / 'exported'
    exported.mkdir()
    archive = subprocess.run(
        ['git', '-C', str(root), 'archive', 'HEAD'], capture_output=True, check=True
    )
    subprocess.run(['tar', '-x', '-C', str(exported)], input=archive.stdout, check=True)
    (exported / 'build').mkdir()
    (exported / 'build/web_stray.cpp').write_text('int stray();\n')
    read = {'app/src/web_page.cpp', 'app/src/web_only.hpp'}
    assert portable_compile.handed('edi', exported, read, 'web', 'wasm') == [
        'app/src/web_tool.cpp'
    ]


def test_records_an_earlier_build_left_count_for_nothing(web):
    # The same tree built `tool` and the header first; the app's build since read neither.
    root, build = web
    build('-DCMAKE_CXX_FLAGS=-DWITH_ONLY', target='all')
    build('-DCMAKE_CXX_FLAGS=-DWITH_ONLY', target='tool')
    read = build('-DCMAKE_CXX_FLAGS=')
    assert {'app/src/web_page.cpp', 'app/src/web_tool.cpp'} & read == {'app/src/web_page.cpp'}
    assert portable_compile.handed('edi', root, read, 'web', 'wasm') == [
        'app/src/web_only.hpp',
        'app/src/web_tool.cpp',
    ]


def test_the_records_a_removed_build_saved_are_read(web, tmp_path):
    # As crysta's SDK packer saves them before its build tree goes.
    root, build = web
    build('-DCMAKE_CXX_FLAGS=-DWITH_ONLY', target='tool')
    build('-DCMAKE_CXX_FLAGS=-DWITH_ONLY')
    tree, saved = root / 'build', tmp_path / 'saved'
    saved.mkdir()
    for name, args in (('deps.txt', ['deps']), ('inputs.txt', ['inputs', 'page'])):
        text = subprocess.check_output(['ninja', '-C', tree, '-t', *args], text=True)
        (saved / name).write_text(text)
    (saved / 'paths.txt').write_text(f'{tree}\n{root}\n')
    moved = tmp_path / 'checkout'
    root.rename(moved)
    read = portable_compile.built_read(moved, saved)
    assert read == {'app/src/web_page.cpp', 'app/src/web_only.hpp'}
    assert portable_compile.handed('edi', moved, read, 'web', 'wasm') == ['app/src/web_tool.cpp']


def test_the_job_reads_only_its_own_records_in_a_reused_folder(project):
    # An earlier build in the same folder compiled every source; this change compiles one.cpp.
    root, base = project
    build = root / 'build'
    portable_compile.configure('edi', root, build)
    subprocess.run(['ninja', '-C', build], check=True, stdout=subprocess.DEVNULL)
    one = '#include "shared.hpp"\nint one() { return shared() + 1; }\n'
    commit(root, core__one_dot_cpp=one)
    assert portable_compile.compile_change('edi', root, base, build) == 'checked'
    everything = portable_compile.read_files(root, build)
    own = portable_compile.read_files(root, build, ('portable_changed',))
    assert 'core/two.cpp' in everything
    assert own == {'core/one.cpp', 'core/shared.hpp'}


# What Ninja 1.13 prints on Windows: `-t inputs` keeps the build file's backslashes, `-t deps`
# writes slashes, and cl may name a header by another case or by its full path.
WINDOWS_INPUTS = r"""CMakeFiles\small.dir\core\one.cpp.obj
CMakeFiles\small.dir\core\stale.cpp.obj
D:\a\_temp\project\core\one.cpp
portable\0.obj
"""
WINDOWS_DEPS = """\
CMakeFiles/small.dir/core/one.cpp.obj: #deps 4, deps mtime 7981234567 (VALID)
    ../../core/one.cpp
    ../../core/shared.hpp
    d:/A/_Temp/Project/core/Inner.hpp
    C:/Program Files/Microsoft Visual Studio/include/yvals_core.h

portable/0.obj: #deps 1, deps mtime 7981234567 (VALID)
    D:/a/_temp/project/core/outer.hpp

CMakeFiles/small.dir/core/stale.cpp.obj: #deps 1, deps mtime 7981234567 (STALE)
    ../../core/unused.hpp

CMakeFiles/small.dir/core/two.cpp.obj: #deps 1, deps mtime 7981234567 (VALID)
    ../../core/unused.hpp

"""


def test_windows_records_name_the_headers_the_compiler_read(project):
    root, _ = project
    where = 'D:\\a\\_temp\\project'
    read = portable_compile.recorded(
        where, where + '\\build\\portable', WINDOWS_DEPS, WINDOWS_INPUTS, paths=ntpath
    )
    headers = {'core/shared.hpp', 'core/inner.hpp', 'core/outer.hpp'}
    assert read == {'core/one.cpp', *headers}
    # One header stands only in a stale record and in an object this job did not ask for.
    changed = sorted({*headers, 'core/unused.hpp'})
    problems = portable_compile.unread(changed, read, portable_compile.Tree(root), 'edi')
    assert [problem.split()[0] for problem in problems] == ['core/unused.hpp']


@pytest.mark.parametrize(
    ('paths', 'where', 'asked', 'other'),
    [
        (ntpath, 'D:\\project', 'small.dir\\one.cpp.obj', 'small.dir/One.cpp.obj'),
        (posixpath, '/project', 'small.dir/one.cpp.o', 'small.dir/One.cpp.o'),
        (posixpath, '/project', 'small.dir/one.cpp.o', 'small.dir\\one.cpp.o'),
        (posixpath, '/project', 'small.dir\\one.cpp.o', 'small.dir/one.cpp.o'),
    ],
)
def test_a_similar_object_name_never_counts_for_the_one_asked_for(paths, where, asked, other):
    # Ninja writes the asked name in its records with slashes on Windows, unchanged elsewhere.
    written = asked.replace('\\', '/') if paths is ntpath else asked
    deps = ''.join(
        f'{name}: #deps 1, deps mtime 7981234567 (VALID)\n    ../core/{header}\n\n'
        for name, header in ((written, 'shared.hpp'), (other, 'unused.hpp'))
    )
    build = paths.join(where, 'build')
    read = portable_compile.recorded(where, build, deps, f'{asked}\n', paths=paths)
    assert read == {'core/shared.hpp'}
