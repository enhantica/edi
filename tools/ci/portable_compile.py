# SPDX-License-Identifier: BSD-3-Clause
"""Compile a change's C++ with a compiler other than GCC (ADR-0153).

    python tools/ci/portable_compile.py --project edi|crysta [--root DIR] --work DIR [--base SHA]
        [--record FILE]

The compiler is MSVC on Windows and Clang with libc++ elsewhere. The project is configured and
these sources compile, each in every target that has it: the ones that differ from SHA, those
that include a changed header, and those whose compile command a changed CMake file moved. In edi,
a new crysta pin compiles every source that reaches a crysta header. Without a base, with the
commit itself as base, or when the lock of the environment that compiles changed, every source
compiles. A changed header that no source includes compiles on its own.

A product file that did not compile here, by the compiler's own record of what it read, fails the
job, unless a target of a CMake file has it, or includes it through a source it has, for another
platform's build only, by the file's name or the branch around the include. The log names those
files and builds, and each of those builds checks that its built objects read them:

    python tools/ci/portable_compile.py --project edi|crysta [--root DIR] --built DIR --on S/P
        [--target T]...

fails when a file the pull request left to system S and processor P (mac/arm, web/wasm) is one no
object of the Ninja build in DIR read, counting only the valid records of the objects of the
targets named by --target (default all). DIR may instead hold the records a build saved, or be a
list of the files read. --record
writes `checked` when the change compiled, `nothing` when it had nothing to compile.

The same build then compiles standard C++20 and refuses code only GCC accepts, with the first
source's own flags, each refusal for its expected error. Nothing is linked, so another platform's
crysta SDK serves: only its headers are read (CRYSTA_SDK_DIR names an unpacked one).
"""

from __future__ import annotations

import argparse
import json
import os
import re
import subprocess
import sys
from collections import defaultdict
from pathlib import Path
from types import ModuleType

ROOT = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT / 'tools/checks'), str(ROOT / 'tools/ci')]
from cpp_portability import SUFFIXES, compiled_on, split  # noqa: E402 - the lint's own platforms
from crysta_sdk import RefusedError  # noqa: E402 - the SDK's own pin reader
from crysta_sdk import pinned as read_pin  # noqa: E402

WINDOWS = os.name == 'nt'
HERE = ('windows', 'msvc', 'x86') if WINDOWS else ('linux', 'clang', 'x86')
# Where another system's sources compile: the pull request's other job, or the release's builds.
BUILDS = {
    'linux': 'the Clang job',
    'windows': 'the MSVC job',
    'mac': 'the macOS build, which a release needs',
    'web': 'the WebAssembly build, which a release needs',
}
PRODUCT = {
    'edi': ('app/', 'assistant/', 'cli/', 'core/', 'lib/'),
    'crysta': ('include/', 'src/'),
}
HEADERS = {'.hpp', '.hh', '.hxx', '.h', '.inl', '.ipp'}
BUILD_FILE = re.compile(r'(?:.*/)?CMakeLists\.txt|.*\.cmake|tools/ci/portable_compile\.py')
INCLUDE = re.compile(r'^[ \t]*#[ \t]*include[ \t]*["<]([^">]+)[">]')

FIXED = """\
struct Fixed {
    explicit Fixed(double value) : value(value) {}
    Fixed(const Fixed&) = delete;
    Fixed& operator=(const Fixed&) = delete;
    double value;
    std::string name;
};
Fixed made(double value) { return Fixed(value); }
"""
STANDARD = (
    '#include <numbers>\n#include <string>\n'
    + FIXED
    + """\
double area(double r) { return std::numbers::pi * r * r; }
double chosen(bool wide) {
    const auto fixed = [&] {
        if (wide) {
            return made(2.0);
        }
        return made(1.0);
    }();
    return fixed.value;
}
"""
)
# What each compiler must refuse, and its error for it. Clang on Linux takes the first two, too.
REFUSED = (
    {
        'the M_PI macro': (
            '#include <cmath>\ndouble area(double r) { return M_PI * r * r; }\n',
            r"error C2065: 'M_PI'",
        ),
        'a choice between two objects that cannot move': (
            '#include <string>\n'
            + FIXED
            + 'double chosen(bool wide) {\n'
            + '    const auto fixed = wide ? made(2.0) : made(1.0);\n'
            + '    return fixed.value;\n}\n',
            r"error C2280: 'Fixed::Fixed\(const Fixed &\)'",
        ),
    }
    if WINDOWS
    else {
        "libstdc++'s own header": (
            '#include <bits/stdc++.h>\ndouble root(double x) { return std::sqrt(x); }\n',
            r"error: 'bits/stdc\+\+\.h' file not found",
        )
    }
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
    """The files that differ from the base, whichever of the two is the newer."""
    names = git(root, 'diff', '--name-only', '--diff-filter=d', '--no-renames', '-z', base, 'HEAD')
    return [name for name in names.split('\0') if name]


def run(command: list[str]) -> None:
    print('+', ' '.join(command), flush=True)
    subprocess.run(command, check=True)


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
            '-DEDI_WERROR=ON',  # as the macOS and browser builds, whose Clang warns alike
            # moc waits by default for every linked library to be built; compiling needs none.
            '-DCMAKE_AUTOGEN_ORIGIN_DEPENDS=OFF',
            f'-DPython_EXECUTABLE={sys.executable}',
            f'-DCMAKE_PREFIX_PATH={sdk.as_posix()};{qt.as_posix()}',
        ]
        if WINDOWS:
            # As the Windows app is compiled (tools/ci/app-windows-build.py).
            sys.path.insert(0, str(ROOT / 'tools/installer'))
            from build import WINDOWS_CXX_FLAGS  # noqa: PLC0415 - the installer's own environment

            options.append(f'-DCMAKE_CXX_FLAGS={WINDOWS_CXX_FLAGS}')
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


def database(root: Path, build: Path) -> dict[str, dict[str, str]]:
    """Each source the build compiles, with its object files and the command of each.

    A command names the folders of its checkout by their role, so two checkouts compare.
    """
    found: dict[str, dict[str, str]] = defaultdict(dict)
    for entry in json.loads((build / 'compile_commands.json').read_text(encoding='utf-8')):
        file = Path(entry['directory'], entry['file']).resolve()
        if file.is_relative_to(root) and not file.is_relative_to(build):
            output = Path(entry['output'])
            if output.is_absolute():
                output = output.relative_to(build)
            command = entry['command']
            for folder, name in ((build, '<build>'), (root, '<root>'), (ROOT, '<root>')):
                command = command.replace(str(folder), name).replace(folder.as_posix(), name)
            found[file.relative_to(root).as_posix()][output.as_posix()] = command
    return dict(found)


def moved(root: Path, base: str, project: str, build: Path, now: dict) -> set[str]:
    """The sources whose compile commands differ from the base's, or all without its commands."""
    earlier = build.with_name(build.name + '-base')
    git(root, 'worktree', 'add', '--detach', '--force', str(earlier), base)
    try:
        configure(project, earlier, earlier / 'build')
        before = database(earlier, earlier / 'build')
    except subprocess.CalledProcessError:
        print('portable-compile: the base does not configure; every source compiles')
        return set(now)
    finally:
        git(root, 'worktree', 'remove', '--force', str(earlier))
    return {name for name, commands in now.items() if commands != before.get(name)}


def tracked_files(root: Path) -> list[str]:
    """The files of a checkout, or of an exported tree, which has no git."""
    if (root / '.git').exists():
        return git(root, 'ls-files', '-z').split('\0')
    names = (path.relative_to(root) for path in root.rglob('*') if path.is_file())
    # Not the build trees or environments an export may hold.
    return sorted(
        name.as_posix()
        for name in names
        if name.parts[0] != 'build' and not any(part.startswith('.') for part in name.parts)
    )


class Tree:
    """The repository's C++ files, what each includes and the platforms that compile each."""

    def __init__(self, root: Path) -> None:
        tracked = tracked_files(root)
        names = [
            name for name in tracked if Path(name).suffix in SUFFIXES and (root / name).is_file()
        ]
        by_name: dict[str, list[str]] = defaultdict(list)
        for name in names:
            by_name[Path(name).name].append(name)
        self.users: dict[str, dict[str, frozenset]] = defaultdict(dict)
        self.own: dict[str, frozenset] = {}
        self.engine: set[str] = set()
        for name in names:
            text = (root / name).read_text(encoding='utf-8', errors='replace')
            lines = compiled_on(name, split(text)[0], text)
            self.own[name] = lines[-1]
            for line, platforms in zip(text.split('\n'), lines, strict=True):
                match = INCLUDE.match(line)
                spelled = match[1].replace('../', '') if match else ''
                if spelled.startswith('crysta/'):
                    self.engine.add(name)
                for target in by_name.get(Path(spelled).name, []) if match else []:
                    if f'/{target}'.endswith('/' + spelled) and target != name:
                        seen = self.users[target].get(name, frozenset())
                        self.users[target][name] = seen | platforms
        self.listed = members(root, tracked)

    def reaching(self, header: str, compiled: set[str]) -> set[str]:
        """The sources that name a header, and one for each header that names it."""
        direct = self.users[header].keys() & compiled
        chosen = set(direct)
        for parent in self.users[header].keys() - compiled:
            seen, waiting = {header, parent}, [parent]
            while waiting:
                found = self.users[waiting.pop(0)].keys() - seen
                if users := found & compiled:
                    chosen.add(min(users))
                    break
                seen |= found
                waiting += sorted(found)
        return chosen

    def reached_by(self, starts: set[str], compiled: set[str]) -> set[str]:
        """The compiled sources that are or include one of these files, directly or not."""
        seen, waiting = set(starts), list(starts)
        while waiting:
            for user in self.users[waiting.pop()].keys() - seen:
                seen.add(user)
                waiting.append(user)
        return seen & compiled

    def platforms(self, name: str) -> frozenset:
        """The platforms some build compiles a file on, by the CMake files' lists of sources.

        A source counts when a CMake file lists it, a header when a listed source includes it.
        """
        if Path(name).suffix not in HEADERS:
            return self.own[name] if name in self.listed else frozenset()
        reached: frozenset = frozenset()
        seen, waiting = {name}, [(name, self.own[name])]
        while waiting:
            header, allowed = waiting.pop()
            for user, platforms in self.users[header].items():
                here = allowed & platforms & self.own[user]
                if Path(user).suffix not in HEADERS:
                    reached |= here if user in self.listed else frozenset()
                elif user not in seen:
                    seen.add(user)
                    waiting.append((user, here))
        return reached


# The commands whose arguments are a target's sources.
TARGET_COMMANDS = {
    'add_library',
    'add_executable',
    'target_sources',
    'qt_add_library',
    'qt_add_executable',
    'qt_add_plugin',
    'qt_add_qml_module',
    'nanobind_add_module',
    'pybind11_add_module',
    'python_add_library',
}
CMAKE_COMMENT = re.compile(r'#\[(=*)\[.*?\]\1\]|"(?:\\.|[^"\\])*"|#[^\n]*', re.DOTALL)
CMAKE_COMMAND = re.compile(r'\b(\w+)\s*\(')
CMAKE_ARGUMENT = re.compile(r'"((?:\\.|[^"\\])*)"|([^\s()"]+)')
FOLDER_VARIABLE = re.compile(
    r'\$\{(?:CMAKE_CURRENT_SOURCE_DIR|CMAKE_CURRENT_LIST_DIR|PROJECT_SOURCE_DIR|CMAKE_SOURCE_DIR|'
    r'\w+_SOURCE_DIR)\}/?'
)


def commands(text: str) -> list[tuple[str, list[str]]]:
    """A CMake file's commands with their arguments, comments left out."""
    text = CMAKE_COMMENT.sub(lambda m: m.group() if m.group().startswith('"') else ' ', text)
    found = []
    for match in CMAKE_COMMAND.finditer(text):
        depth, end = 1, match.end()
        while depth and end < len(text):
            depth += {'(': 1, ')': -1}.get(text[end], 0)
            end += 1
        arguments = text[match.end() : end - 1]
        words = [a or b for a, b in CMAKE_ARGUMENT.findall(arguments)]
        found.append((match[1].lower(), words))
    return found


def members(root: Path, tracked: list[str]) -> set[str]:
    """The files some target lists as a source, in any configuration, by CMake's own commands.

    A source counts when it is an argument of a target command, directly or through a variable set
    or appended to; a comment, a source property or an unused variable is no membership.
    """
    files = [name for name in tracked if name.endswith(('CMakeLists.txt', '.cmake'))]
    parsed = [
        (name, commands((root / name).read_text(encoding='utf-8', errors='replace')))
        for name in files
    ]
    variables: dict[str, list[tuple[str, str]]] = defaultdict(list)
    for name, found in parsed:
        for command, words in found:
            if command == 'set' and words:
                variables[words[0]] += [(name, word) for word in words[1:]]
            elif command == 'list' and len(words) > 1 and words[0].upper() == 'APPEND':
                variables[words[1]] += [(name, word) for word in words[2:]]
    reference = re.compile(r'\$\{(\w+)\}')

    def expand(name: str, word: str, seen: frozenset = frozenset()) -> list[tuple[str, str]]:
        only = reference.fullmatch(word)
        if only and only[1] in variables and only[1] not in seen:
            return [
                item
                for where, value in variables[only[1]]
                for item in expand(where, value, seen | {only[1]})
            ]
        return [(name, word)]

    sources = set()
    for name, found in parsed:
        for command, words in found:
            if command not in TARGET_COMMANDS:
                continue
            for where, given in (item for word in words for item in expand(name, word)):
                path = FOLDER_VARIABLE.sub('', given)
                sources |= {
                    os.path.normpath(candidate).replace('\\', '/')
                    for candidate in (Path(where).parent / path, Path(path))
                }
    return sources & set(tracked)


def pinned(root: Path, commit: str) -> str:
    """The crysta commit edi pins at a commit, read as the SDK reads it; empty when none is."""
    shown = subprocess.run(
        ['git', '-C', str(root), 'show', f'{commit}:pixi.toml'],
        capture_output=True,
        text=True,
        check=False,
    )
    try:
        return read_pin(shown.stdout)
    except (RefusedError, ValueError):
        return ''


def locked(root: Path, commit: str) -> str:
    """The lock's packages for the environment this runs in, at a commit; empty outside pixi."""
    manifest, environment = (
        os.environ.get('PIXI_PROJECT_MANIFEST'),
        os.environ.get('PIXI_ENVIRONMENT_NAME'),
    )
    if not manifest or not environment or not Path(manifest).resolve().is_relative_to(root):
        return ''
    lock = Path(manifest).resolve().with_name('pixi.lock').relative_to(root).as_posix()
    text = subprocess.run(
        ['git', '-C', str(root), 'show', f'{commit}:{lock}'],
        capture_output=True,
        text=True,
        check=False,
    ).stdout
    found = re.search(rf'^  {re.escape(environment)}:\n((?:    .*\n|\s*\n)*)', text, re.MULTILINE)
    return found[1] if found else 'none'


class Alone:
    """Files compiled in the build's own way beside its targets, with a listed source's flags."""

    def __init__(self, build: Path) -> None:
        self.build = build
        self.lines = (build / 'build.ninja').read_text(encoding='utf-8').split('\n')
        self.count = 0

    def add(self, text: str, output: str) -> str:
        """Add a source with this text, compiled as the given object is, and return its object."""
        self.count += 1
        source = self.build / f'portable/{self.count}.cpp'
        source.parent.mkdir(exist_ok=True)
        source.write_text(text, encoding='utf-8', newline='\n')
        made = f'portable/{self.count}.obj'
        start = next(
            (
                number
                for number, line in enumerate(self.lines)
                if line.startswith('build ')
                and line.removeprefix('build ').split(': ')[0].replace('\\', '/').split(' ')[0]
                == output
            ),
            None,
        )
        if start is None:
            raise SystemExit(f'portable-compile: build.ninja has no {output}')
        rule, _, order = self.lines[start].split(': ', 1)[1].partition(' || ')
        block = [f'build {made}: {rule.split(" ")[0]} portable/{self.count}.cpp || {order}']
        for line in self.lines[start + 1 :]:
            if not line.startswith('  '):
                break
            if not line.startswith('  DEP_FILE'):
                block.append(line)
            else:
                block.append(f'  DEP_FILE = {made}.d')
        self.write(block)
        return made

    def write(self, block: list[str]) -> None:
        with (self.build / 'build.ninja').open('a', encoding='utf-8', newline='\n') as file:
            file.write('\n'.join(['', *block, '']))


def nearest(name: str, compiled: dict[str, dict[str, str]]) -> str:
    """An object of the source closest to a file, whose flags fit it best."""

    def apart(source: str) -> int:
        folders = zip(Path(name).parts, Path(source).parts, strict=False)
        return -next((n for n, (one, other) in enumerate(folders) if one != other), 0)

    return min(compiled[min(compiled, key=lambda source: (apart(source), source))])


def ninja(build: Path, *targets: str) -> list[str]:
    jobs = os.environ.get('CMAKE_BUILD_PARALLEL_LEVEL', '4')
    return ['ninja', '-C', str(build), '-j', jobs, '-k', '0', *targets]


def ninja_tool(build: Path, *args: str) -> str:
    return subprocess.check_output(
        ['ninja', '-C', str(build), '-t', *args], text=True, encoding='utf-8', errors='replace'
    )


def recorded(
    root: Path,
    build: Path,
    deps: str,
    inputs: str | None,
    source: Path | None = None,
    paths: ModuleType = os.path,
) -> set[str]:
    """The repository files that Ninja's valid dependency records name, as source-relative names.

    With `inputs` (`ninja -t inputs` of the built targets) only the records of those targets'
    objects count, never one an earlier build of another target left behind. `source` is the
    folder the build compiled, when that is not the root. `paths` reads the system's file names.

    On Windows Ninja lists the inputs with the backslashes of the build file and the records with
    slashes. Only that differs: a name in another case is another object, and elsewhere a backslash
    is part of the name.
    """
    wanted = None if inputs is None else {line.strip() for line in inputs.splitlines()}
    if wanted is not None and paths.sep == '\\':
        wanted = {name.replace('\\', '/') for name in wanted}
    folded = paths.normcase(paths.realpath(source or root))
    found, keep = set(), False
    known: dict[str, str | None] = {}
    for line in deps.splitlines():
        if not line.startswith(' '):
            output, _, state = line.partition(': #deps ')
            keep = state.rstrip().endswith('(VALID)') and (wanted is None or output in wanted)
            continue
        path = line.strip()
        if not keep or not path:
            continue
        if path not in known:
            full = paths.normcase(paths.realpath(paths.join(build, path)))
            inside = full.startswith(folded + paths.sep)
            known[path] = full[len(folded) + 1 :].replace('\\', '/') if inside else None
        if known[path]:
            found.add(known[path])
    return found


def read_files(root: Path, build: Path, targets: tuple[str, ...] = ()) -> set[str]:
    """The repository files the compiler read, by the record it left for each object."""
    inputs = ninja_tool(build, 'inputs', *targets) if targets else None
    return recorded(root, build, ninja_tool(build, 'deps'), inputs)


def controls(build: Path, alone: Alone, output: str) -> list[str]:
    """What is wrong with the compiler of the change: it takes standard C++20 and no more."""
    problems = []
    checked = {'standard C++20': (STANDARD, None), **REFUSED}
    objects = {what: alone.add(text, output) for what, (text, _) in checked.items()}
    for what, (_, expected) in checked.items():
        done = subprocess.run(
            ninja(build, objects[what]),
            capture_output=True,
            text=True,
            errors='replace',
            check=False,
        )
        printed = done.stdout + done.stderr
        if expected is None:
            good = done.returncode == 0
        else:
            good = done.returncode != 0 and re.search(expected, printed)
        if good:
            print(f'portable-compile: {what}: {"compiles" if expected is None else "refused"}')
        else:
            print(printed, flush=True)
            wanted = 'does not compile' if expected is None else f'is not refused with {expected}'
            problems.append(f'control: {what} {wanted}')
    return problems


def unread(files: list[str], read: set[str], tree: Tree, project: str) -> list[str]:
    """The product files of the change that no compiler of this change will have read."""
    problems = []
    for name in files:
        platforms = tree.platforms(name)
        others = sorted({BUILDS[system] for system, _, _ in platforms if system != HERE[0]})
        if os.path.normcase(name).replace('\\', '/') in read:
            if others and Path(name).suffix in HEADERS:
                print(
                    f'portable-compile: {name} compiled here, and also in {" and ".join(others)}'
                )
            continue
        if not name.startswith(PRODUCT[project]):
            print(f'portable-compile: not product code, and in no target here: {name}')
        elif platforms and HERE not in platforms:
            where = ' and '.join(others)
            print(
                f'portable-compile: {name} not compiled by this pull request: listed for {where}'
            )
        else:
            problems.append(
                f'{name} compiled nowhere: add it to a target, or name the file for its platform'
            )
    return problems


def select(files: list[str], compiled: set[str], tree: Tree) -> tuple[set[str], list[str]]:
    """The sources that compile the changed files, and the headers that must compile alone."""
    chosen, alone = {name for name in files if name in compiled}, []
    for name in files:
        if Path(name).suffix in HEADERS:
            users = tree.reaching(name, compiled)
            chosen |= users
            reach = tree.platforms(name) or tree.own[name]
            if not users and HERE in reach:
                alone.append(name)
    return chosen, alone


def compile_change(project: str, root: Path, base: str, build: Path) -> str:
    """Compile the change: `checked` when it compiled, `nothing` when there was nothing to."""
    everything = not base or git(root, 'rev-parse', base) == git(root, 'rev-parse', 'HEAD')
    altered = [] if everything else changed(root, base)
    files = [name for name in altered if Path(name).suffix in SUFFIXES]
    rebuilt = any(BUILD_FILE.fullmatch(name) for name in altered if not name.startswith('tests/'))
    engine = project == 'edi' and not everything and pinned(root, base) != pinned(root, 'HEAD')
    if not everything and locked(root, base) != locked(root, 'HEAD'):
        print('portable-compile: the compiling environment changed; every source compiles')
        everything = True
    if not everything and not files and not rebuilt and not engine:
        print('portable-compile: no C++, CMake file, crysta pin or compiler changed')
        return 'nothing'
    configure(project, root, build)
    without_links(build)
    compiled = database(root, build)
    if not compiled:
        raise SystemExit('portable-compile: the build compiles nothing')
    tree = Tree(root)
    chosen, single = select(files, set(compiled), tree)
    if everything:
        chosen = set(compiled)
    else:
        if rebuilt:
            chosen |= moved(root, base, project, build, compiled)
        if engine:
            print('portable-compile: the crysta pin moved; every source using crysta compiles')
            chosen |= tree.reached_by(tree.engine, set(compiled))
    alone = Alone(build)
    outputs = [output for name in sorted(chosen) for output in compiled[name]]
    outputs += [
        alone.add(f'#include "{(root / name).as_posix()}"\n', nearest(name, compiled))
        for name in single
        if name.startswith(PRODUCT[project])
    ]
    count = 'every source' if everything else f'{len(files)} changed C++ files'
    print(f'portable-compile: {count}, {len(outputs)} objects to compile', flush=True)
    problems = compile_objects(build, alone, outputs)
    problems += controls(build, alone, min(compiled[min(chosen or compiled)]))
    # Only the records of the objects this job compiled: a reused build folder keeps older ones.
    recorded_here = read_files(root, build, ('portable_changed',)) if outputs else set()
    read = recorded_here | {os.path.normcase(name).replace('\\', '/') for name in chosen}
    # A failed compile leaves no record of the files it read.
    if 'the changed C++ does not compile' not in problems:
        problems += unread(files, read, tree, project)
    if problems:
        raise SystemExit('\n'.join(f'portable-compile: {problem}' for problem in problems))
    print('portable-compile: every changed file compiles')
    return 'checked'


# What the pull request's two jobs compile; a source for none of these is a release build's.
PULL_REQUEST = {('linux', 'clang', 'x86'), ('windows', 'msvc', 'x86')}


def built_read(root: Path, built: Path, targets: tuple[str, ...] = ()) -> set[str]:
    """The files a release build's targets read.

    `built` is a Ninja build, a folder of the records a build saved before it was removed (its
    `ninja -t deps` and `-t inputs` of the targets, and the build and source folders), or a list
    of names.
    """
    if (built / 'build.ninja').is_file():
        return read_files(root, built, targets or ('all',))
    if (built / 'deps.txt').is_file():
        tree, source = (built / 'paths.txt').read_text(encoding='utf-8').splitlines()[:2]
        deps, inputs = (
            (built / name).read_text(encoding='utf-8') for name in ('deps.txt', 'inputs.txt')
        )
        return recorded(root, Path(tree), deps, inputs, Path(source))
    return set(built.read_text(encoding='utf-8').split())


def handed(project: str, root: Path, read: set[str], system: str, arch: str) -> list[str]:
    """The product files the pull request leaves to this platform that its build did not read.

    The pull request's jobs pass a file listed for other platforms only; the build of those
    platforms then shows, by what its built objects read, that it compiled the file.
    """
    tree = Tree(root)
    return [
        name
        for name in sorted(tree.own)
        if name.startswith(PRODUCT[project])
        and (platforms := tree.platforms(name))
        and not platforms & PULL_REQUEST
        and any(platform[0] == system and platform[2] == arch for platform in platforms)
        and name not in read
    ]


def compile_objects(build: Path, alone: Alone, outputs: list[str]) -> list[str]:
    """Compile the objects, every one of them after one fails, so one run lists every error."""
    if not outputs:
        return []
    # One target of the build file, as Windows limits a command line's length.
    alone.write([f'build portable_changed: phony {" ".join(outputs)}'])
    large = ROOT / 'tools/ci/compile_large.py'
    if large.is_file():  # this script's own test copies it alone into an empty project
        first = [sys.executable, str(large), str(build), 'portable_changed', '--keep-going']
        subprocess.run(first, check=True)
    if subprocess.run(ninja(build, 'portable_changed'), check=False).returncode:
        return ['the changed C++ does not compile']
    return []


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__.split('\n\n', 1)[0])
    parser.add_argument('--base', default='', help='the commit to compare with (default: none)')
    parser.add_argument('--root', type=Path, default=ROOT)
    parser.add_argument('--project', choices=('edi', 'crysta'), required=True)
    parser.add_argument('--work', type=Path, help='where the change compiles')
    parser.add_argument('--built', type=Path, help="a release's built Ninja tree, or what it read")
    parser.add_argument('--on', help="with --built: that build's system/processor, e.g. mac/arm")
    parser.add_argument(
        '--target', action='append', default=[], help='with --built: a target the build built'
    )
    parser.add_argument('--record', type=Path, help='where to write `checked` or `nothing`')
    args = parser.parse_args()
    root = args.root.resolve()
    if args.built:
        system, arch = args.on.split('/')
        read = built_read(root, args.built.resolve(), tuple(args.target))
        missing = handed(args.project, root, read, system, arch)
        for name in missing:
            print(f'portable-compile: {name} is left to this build, and it read no such file')
        if missing:
            raise SystemExit(1)
        print(f'portable-compile: this build read every file left to {args.on}')
        return
    if not args.work:
        parser.error('--work or --built is needed')
    done = compile_change(args.project, root, args.base, args.work.resolve())
    if args.record:
        args.record.write_text(f'{done}\n', encoding='utf-8')


if __name__ == '__main__':
    main()
