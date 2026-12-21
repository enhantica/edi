# SPDX-License-Identifier: BSD-3-Clause
"""Compile a change's C++ with a compiler other than GCC (ADR-0150).

    python tools/ci/portable_compile.py control --work DIR
    python tools/ci/portable_compile.py compile BASE --project edi|crysta [--root DIR] --work DIR

The compiler is MSVC on Windows and Clang with libc++ elsewhere. `compile` configures the
project and compiles the sources that differ from BASE, and for each changed header one source that
includes it. Nothing is linked, so another platform's crysta SDK
serves: only its headers are read (CRYSTA_SDK_DIR names an unpacked one). `control` first compiles
standard C++20 and then code that only GCC accepts, which must fail, so a compile that would pass
anything is seen.
"""

from __future__ import annotations

import argparse
import json
import os
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
WINDOWS = os.name == 'nt'
SOURCES = {'.cpp', '.cc', '.cxx'}
HEADERS = {'.hpp', '.h', '.hh'}
INCLUDE = re.compile(r'^[ \t]*#[ \t]*include[ \t]*["<]([^">]+)[">]', re.MULTILINE)

STANDARD = """\
#include <numbers>
struct Fixed {
    explicit Fixed(double value) : value(value) {}
    Fixed(const Fixed&) = delete;
    Fixed& operator=(const Fixed&) = delete;
    double value;
};
double area(double r) { return std::numbers::pi * r * r; }
double chosen(bool wide) {
    if (wide) {
        const Fixed fixed(2.0);
        return fixed.value;
    }
    const Fixed fixed(1.0);
    return fixed.value;
}
"""
MATH_MACRO = """\
#include <cmath>
double area(double r) { return M_PI * r * r; }
"""
CONDITIONAL = STANDARD.split('double area', maxsplit=1)[0] + (
    'double chosen(bool wide) {\n'
    '    const Fixed fixed = wide ? Fixed(2.0) : Fixed(1.0);\n'
    '    return fixed.value;\n'
    '}\n'
)
LIBSTDCXX = '#include <bits/stdc++.h>\ndouble root(double x) { return std::sqrt(x); }\n'
# What each compiler must refuse. Clang on Linux accepts the first two, as GCC does.
REFUSED = (
    {'the M_PI macro': MATH_MACRO, 'a copy of a type that cannot move': CONDITIONAL}
    if WINDOWS
    else {"libstdc++'s own header": LIBSTDCXX}
)


def git(root: Path, *args: str) -> str:
    run = subprocess.run(
        ['git', '-C', str(root), *args],
        capture_output=True,
        text=True,
        encoding='utf-8',
        check=False,
    )
    if run.returncode:
        raise SystemExit(f'portable-compile: git {args[0]} failed: {run.stderr.strip()}')
    return run.stdout


def changed(root: Path, base: str) -> list[str]:
    """The C++ files this commit adds or changes since it left BASE."""
    names = git(
        root, 'diff', '--name-only', '--diff-filter=d', '--no-renames', '-z', f'{base}...HEAD'
    )
    return [name for name in names.split('\0') if Path(name).suffix in SOURCES | HEADERS]


def run(command: list[str]) -> None:
    print('+', ' '.join(command), flush=True)
    subprocess.run(command, check=True)


def compiler() -> list[str]:
    if WINDOWS:
        return ['cl', '/nologo', '/std:c++20', '/EHsc', '/utf-8', '/Zc:ternary', '/c']
    return ['clang++', '-std=c++20', '-stdlib=libc++', '-c']


def control(work: Path) -> None:
    """The compiler takes standard C++20 and refuses what only GCC takes."""
    work.mkdir(parents=True, exist_ok=True)

    def accepts(name: str, text: str) -> bool:
        source, output = work / f'{name}.cpp', work / f'{name}.o'
        source.write_text(text, encoding='utf-8')
        out = [f'/Fo{output}'] if WINDOWS else ['-o', str(output)]
        done = subprocess.run(
            [*compiler(), str(source), *out], capture_output=True, text=True, check=False
        )
        print(f'--- {name}: exit {done.returncode}\n{done.stdout}{done.stderr}', flush=True)
        return done.returncode == 0

    if not accepts('standard', STANDARD):
        raise SystemExit('portable-compile: the compiler refuses standard C++20')
    taken = [
        what for i, (what, text) in enumerate(REFUSED.items()) if accepts(f'refused{i}', text)
    ]
    if taken:
        raise SystemExit(f'portable-compile: the compiler accepts {", ".join(taken)}')
    print('portable-compile: standard C++20 compiles and the GCC-only code is refused')


def unpacked_sdk() -> Path:
    """The Linux SDK, on Windows too: its headers are the same on every platform."""
    if given := os.environ.get('CRYSTA_SDK_DIR'):
        return Path(given).resolve()
    script, lock = ROOT / 'tools/ci/crysta_sdk.py', ROOT / 'pixi.lock'
    command = [sys.executable, str(script), 'fetch', '--platform', 'linux-64']
    out = subprocess.check_output(
        [*command, '--lockfile', str(lock), '--environment', 'default'], text=True
    )
    print(out, end='', flush=True)
    return Path(out.splitlines()[-1])


def configure(project: str, root: Path, build: Path) -> None:
    options = ['-DCMAKE_BUILD_TYPE=Release', '-DCMAKE_EXPORT_COMPILE_COMMANDS=ON']
    if WINDOWS:
        options.append('-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreadedDLL')
    else:
        options += [
            '-DCMAKE_C_COMPILER=clang',
            '-DCMAKE_CXX_COMPILER=clang++',
            '-DCMAKE_CXX_FLAGS=-stdlib=libc++',
        ]
    if project == 'crysta':
        options.append('-DCRYSTA_CXX_PACKAGE=ON')
    else:
        prefix = Path(os.environ['CONDA_PREFIX'])
        qt = prefix / 'Library' if WINDOWS else prefix
        sdk = unpacked_sdk()
        options += [
            '-DEDI_BUILD_APP=ON',
            '-DEDI_BUILD_BINDINGS=ON',
            # moc waits by default for every linked library to be built; compiling needs none.
            '-DCMAKE_AUTOGEN_ORIGIN_DEPENDS=OFF',
            f'-DPython_EXECUTABLE={sys.executable}',
            f'-DCMAKE_PREFIX_PATH={sdk.as_posix()};{qt.as_posix()}',
        ]
        if WINDOWS:
            # As the Windows app is compiled (tools/ci/app-windows-build.py), warnings included.
            sys.path.insert(0, str(ROOT / 'tools/installer'))
            from build import WINDOWS_CXX_FLAGS  # noqa: PLC0415 - the installer's own environment

            options += [f'-DCMAKE_CXX_FLAGS={WINDOWS_CXX_FLAGS}', '-DEDI_WERROR=ON']
    run(['cmake', '-S', str(root), '-B', str(build), '-G', 'Ninja', *options])


def without_links(build: Path) -> None:
    """Drop from the build's order-only inputs every library and program it would link.

    CMake runs a target's custom commands, such as Qt's resource steps, after everything the target
    links or depends on is built. A command that needs a program names it as an input, which stays.
    """
    file = build / 'build.ninja'
    lines = file.read_text(encoding='utf-8').split('\n')
    linked = set()
    for line in lines:
        if line.startswith('build ') and '_LINKER__' in line:
            outputs, rule = line.removeprefix('build ').split(': ', 1)
            if '_LINKER__' in rule.split(' ', 1)[0]:
                linked.update(outputs.split())
    for i, line in enumerate(lines):
        if line.startswith('build ') and ' || ' in line:
            inputs, order = line.split(' || ', 1)
            kept = [name for name in order.split(' ') if name not in linked]
            lines[i] = f'{inputs} || {" ".join(kept)}'
    file.write_text('\n'.join(lines), encoding='utf-8', newline='\n')


def database(root: Path, build: Path) -> dict[str, str]:
    """Each source the build compiles, by its path in the repository, and its first object file."""
    found: dict[str, str] = {}
    for entry in json.loads((build / 'compile_commands.json').read_text(encoding='utf-8')):
        file = Path(entry['directory'], entry['file']).resolve()
        if file.is_relative_to(root) and not file.is_relative_to(build):
            output = Path(entry['output'])
            if output.is_absolute():
                output = output.relative_to(build)
            found.setdefault(file.relative_to(root).as_posix(), output.as_posix())
    return found


def includes(root: Path, names: list[str]) -> dict[str, set[str]]:
    """The repository files each file includes, matched by the end of the included path."""
    by_name: dict[str, list[str]] = {}
    for name in names:
        by_name.setdefault(Path(name).name, []).append(name)
    found = {}
    for name in names:
        text = (root / name).read_text(encoding='utf-8', errors='replace')
        found[name] = {
            target
            for spelled in INCLUDE.findall(text)
            for target in by_name.get(Path(spelled).name, [])
            if f'/{target}'.endswith('/' + spelled.replace('../', ''))
        }
    return found


def reached(source: str, graph: dict[str, set[str]]) -> set[str]:
    """Every repository file a source includes, directly or not."""
    seen: set[str] = set()
    waiting = [source]
    while waiting:
        for target in graph.get(waiting.pop(), set()) - seen:
            seen.add(target)
            waiting.append(target)
    return seen


def select(files: list[str], compiled: set[str], graph: dict[str, set[str]]) -> tuple[list, list]:
    """The sources to compile for these files, and the files no compiled source reaches."""
    chosen = [name for name in files if name in compiled]
    covered = set(chosen).union(*(reached(name, graph) for name in chosen))
    outside = [name for name in files if name not in covered and Path(name).suffix in SOURCES]
    headers = [name for name in files if name not in covered and Path(name).suffix in HEADERS]
    reach = {name: reached(name, graph) for name in sorted(compiled)} if headers else {}
    for header in headers:
        if header in covered:
            continue
        users = [name for name, seen in reach.items() if header in seen]
        if not users:
            outside.append(header)
            continue
        # A source that names the header itself, else the one that includes the least.
        source = min(users, key=lambda name: (header not in graph[name], len(reach[name]), name))
        chosen.append(source)
        covered |= {source, *reach[source]}
    return chosen, outside


def compile_changed(project: str, root: Path, base: str, work: Path) -> None:
    files = changed(root, base)
    if not files:
        print('portable-compile: no C++ changed')
        return
    build = work.resolve()
    configure(project, root, build)
    without_links(build)
    compiled = database(root, build)
    tracked = [
        name
        for name in git(root, 'ls-files', '-z').split('\0')
        if Path(name).suffix in SOURCES | HEADERS and (root / name).is_file()
    ]
    chosen, outside = select(files, set(compiled), includes(root, tracked))
    for name in outside:
        print(f'portable-compile: not part of this build: {name}')
    print(f'portable-compile: {len(files)} changed files, {len(chosen)} sources to compile')
    if chosen:
        # Every file compiles even after one fails, so one run lists every error.
        # They are one target of the build file, as Windows limits a command line's length.
        outputs = ' '.join(compiled[name] for name in chosen)
        with (build / 'build.ninja').open('a', encoding='utf-8', newline='\n') as file:
            file.write(f'\nbuild portable_changed: phony {outputs}\n')
        jobs = os.environ.get('CMAKE_BUILD_PARALLEL_LEVEL', '4')
        run(['ninja', '-C', str(build), '-j', jobs, '-k', '0', 'portable_changed'])


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__.split('\n\n', 1)[0])
    commands = parser.add_subparsers(dest='command', required=True)
    checked = commands.add_parser('control')
    building = commands.add_parser('compile')
    building.add_argument('base')
    building.add_argument('--root', type=Path, default=ROOT)
    building.add_argument('--project', choices=('edi', 'crysta'), required=True)
    for command in (checked, building):
        command.add_argument('--work', type=Path, required=True)
    args = parser.parse_args()
    if args.command == 'control':
        control(args.work)
    else:
        compile_changed(args.project, args.root.resolve(), args.base, args.work)


if __name__ == '__main__':
    main()
