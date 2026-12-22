# SPDX-License-Identifier: BSD-3-Clause
"""The files clang-tidy and cppcheck take from a compile database, and those they ran (ADR-0093).

cpp-tidy.sh and cpp-cppcheck.sh choose the files; this reads the databases and the analyzers' own
output for them. A unit is one line per database entry of a file:

    <tool> <call> <database> <file> <sha256>

<file> is relative to the repository root, and <sha256> is the SHA-256 of the entry's `command`
with every occurrence of the root's absolute path replaced by `.`. A call's arguments other than
its files are one line, made relative the same way:

    args <tool> <call> <database> <argument> ...

    static_checks.py select <root> <database> clang-tidy <regex>...
        the files run-clang-tidy takes: a regex found in the file's absolute path
    static_checks.py select <root> <database> cppcheck <argument>...
        the files cppcheck takes: a --file-filter glob, whose * and ? match / too
    static_checks.py part <k>/<n> <offset>
        the stdin lines whose index plus <offset> is k-1 modulo n
    static_checks.py part <k>/<n> <root> <earlier-file>
        the stdin files part k takes when each file, the earlier file's first, goes to the part
        with the least clang-tidy time so far by static-costs.tsv
    static_checks.py regexes
        each stdin file as a regex that matches only it
    static_checks.py units <root> <tool> <call> <database>
        the units of the stdin files
    static_checks.py processed <root> <tool> <call> <database> <log> [<argument>...]
        the args line and the units of every file the analyzer's output names as processed:
        run-clang-tidy's line per file, which holds clang-tidy's arguments, or cppcheck's
        `Checking <file> ...`, whose arguments are given
    static_checks.py tidy-warnings <root> <log>
        refuse Windows clang-tidy warnings except known findings in dependency headers
"""

from __future__ import annotations

import hashlib
import json
import os
import re
import sys
from pathlib import Path

TOOLS = ('clang-tidy', 'cppcheck')
OBJECTIVE_C = {'.m', '.mm'}
# run-clang-tidy prints `[i/n][seconds] <clang-tidy invocation> <file>` after each file it ran.
TIDY_RAN = re.compile(r'\[\s*\d+/\d+\]\[\d+(?:\.\d+)?s\] (\S.*)')
# cppcheck prints `Checking <file> ...` as it starts a database entry; its configurations follow
# as `Checking <file>: <defines>...`.
CPPCHECK_RAN = re.compile(r'Checking (\S+[^:\s]) \.\.\.')
ANSI = re.compile(r'\x1b\[[0-9;]*m')
PART = re.compile(r'([1-9][0-9]*)/([1-9][0-9]*)')
TIDY_WARNING = re.compile(r'^(.+):\d+:\d+: warning: (.+) \[([^\]]+)\]$')
MSVC_FILESYSTEM = re.compile(
    r'[a-z]:/program files(?: \(x86\))?/microsoft visual studio/.+'
    r'/vc/tools/msvc/[^/]+/include/xfilesystem_abi\.h'
)


class RefusedError(Exception):
    """A database, a list or an analyzer's output that cannot be read as units."""


def relative(root: str, text: str) -> str:
    """``text`` with the repository root's absolute path made relative."""
    return text.replace(root, '.').replace(root.replace('/', '\\'), '.')


def database_entries(root: str, database: str) -> dict[str, list[str]]:
    """Each absolute file of a compile database, with the hash of each of its entries' commands."""
    path = Path(root, database, 'compile_commands.json')
    try:
        loaded = json.loads(path.read_text(encoding='utf-8'))
    except (OSError, ValueError) as error:
        raise RefusedError(f'{path}: {error}') from error
    found: dict[str, list[str]] = {}
    for entry in loaded if isinstance(loaded, list) else [None]:
        fields = entry if isinstance(entry, dict) else {}
        command, folder, name = (fields.get(key) for key in ('command', 'directory', 'file'))
        if not all(isinstance(value, str) for value in (command, folder, name)):
            raise RefusedError(f'{path}: an entry without a command, directory and file')
        digest = hashlib.sha256(relative(root, command).encode()).hexdigest()
        file = Path(os.path.normpath(Path(folder, name))).as_posix()
        found.setdefault(file, []).append(digest)
    return found


def glob(pattern: str) -> re.Pattern[str]:
    """A cppcheck file-filter glob as a regex."""
    parts = ('.*' if c == '*' else '.' if c == '?' else re.escape(c) for c in pattern)
    return re.compile(''.join(parts))


def select(root: str, database: str, tool: str, patterns: list[str]) -> list[str]:
    """The files of a database the analyzer takes, sorted."""
    files = database_entries(root, database)
    if tool == 'clang-tidy':
        found = re.compile('|'.join(patterns))
        return sorted(name for name in files if found.search(name))
    filters = [
        glob(p.removeprefix('--file-filter=')) for p in patterns if p.startswith('--file-filter=')
    ]
    # cppcheck's project import leaves Objective-C out (app/mac_titlebar.mm on macOS).
    return sorted(
        name
        for name in files
        if Path(name).suffix not in OBJECTIVE_C
        and (not filters or any(f.fullmatch(name) for f in filters))
    )


def part(spec: str, offset: int, lines: list[str]) -> list[str]:
    """The lines part k of n takes: every n-th, counted from ``offset``."""
    match = PART.fullmatch(spec)
    if match is None or not 1 <= int(match[1]) <= int(match[2]):
        raise RefusedError(f'{spec!r} is not a part k/n with 1 <= k <= n')
    k, n = int(match[1]), int(match[2])
    return [line for i, line in enumerate(lines) if (i + offset) % n == k - 1]


def costs() -> tuple[dict[str, float], float, float]:
    """Each file's clang-tidy seconds, an unlisted file's cost and cppcheck's wall seconds."""
    table: dict[str, float] = {}
    for line in (
        Path(__file__).with_name('static-costs.tsv').read_text(encoding='utf-8').splitlines()
    ):
        if line and not line.startswith('#'):
            name, seconds = line.split('\t')
            table[name] = float(seconds)
    cppcheck = table.pop('cppcheck', 0.0)
    known = sorted(table.values())
    return table, known[len(known) // 2] if known else 1.0, cppcheck


def balance(spec: str, root: str, earlier: list[str], lines: list[str]) -> list[str]:
    """The lines part k of n takes when each file goes to the part with the least work so far.

    The earlier calls' files are placed first, the same way in every part, so the parts agree.
    Within a call the costliest files go first. A call runs its files on several threads and the
    calls run one after the other, so a part's time is, per call, its slowest file or its files'
    seconds shared by the threads, whichever is longer. Part 1 starts with cppcheck's time.
    """
    part(spec, 0, [])
    k, n = (int(x) for x in spec.split('/'))
    table, unknown, cppcheck = costs()
    threads = int(os.environ.get('EDI_TIDY_JOBS') or 4)
    done = [cppcheck] + [0.0] * (n - 1)

    def cost(name: str) -> float:
        return table.get(name.removeprefix(root.rstrip('/') + '/'), unknown)

    taken: set[str] = set()
    for batch, mine in ((earlier, False), (lines, True)):
        total, longest = [0.0] * n, [0.0] * n
        for name in sorted(batch, key=lambda x: (-cost(x), x)):
            seconds = cost(name)
            after = [
                done[i] + max(longest[i], seconds, (total[i] + seconds) / threads)
                for i in range(n)
            ]
            index = after.index(min(after))
            total[index] += seconds
            longest[index] = max(longest[index], seconds)
            if mine and index == k - 1:
                taken.add(name)
        done = [done[i] + max(longest[i], total[i] / threads) for i in range(n)]
    return [line for line in lines if line in taken]


def units(root: str, tool: str, call: str, database: str, files: list[str]) -> list[str]:
    """One unit line per database entry of each file."""
    entries = database_entries(root, database)
    lines = []
    for name in files:
        if name not in entries:
            raise RefusedError(f'{name} is not a file of {database}/compile_commands.json')
        if Path(os.path.commonpath([root, name])).as_posix() != root:
            raise RefusedError(f'{name} is outside the repository')
        file = Path(os.path.relpath(name, root)).as_posix()
        lines += [f'{tool} {call} {database} {file} {digest}' for digest in entries[name]]
    return lines


def log_lines(log: str) -> list[str]:
    """Read an analyzer log without terminal escape codes."""
    try:
        text = Path(log).read_text(encoding='utf-8', errors='replace')
    except OSError as error:
        raise RefusedError(f'{log}: {error}') from error
    return ANSI.sub('', text).splitlines()


def tidy_warnings(root: str, log: str) -> list[str]:
    """Fail on Windows analyzer warnings outside the known dependency reports."""
    root = root.replace('\\', '/').lower().rstrip('/') + '/'
    # The analyzer loses track of Qt's atomic weak-reference count and picojson's moved string.
    qt_headers = 'tools/installer/.pixi/envs/default/library/include/qt6'
    picojson = 'third_party/jwt-cpp/include/picojson/picojson.h'
    new_delete = {
        f'{qt_headers}/qtcore/qbasicatomic.h': 'Use of memory after it is released',
        picojson: 'Attempt to release already released memory',
    }
    for line in log_lines(log):
        if not (line.startswith('warning:') or ': warning:' in line):
            continue
        match = TIDY_WARNING.fullmatch(line)
        if match:
            path, message, check = match.groups()
            path = path.replace('\\', '/').lower()
            # MSVC combines filesystem flags that the analyzer treats as enumerators.
            if (
                check == 'clang-analyzer-optin.core.EnumCastOutOfRange'
                and MSVC_FILESYSTEM.fullmatch(path)
            ):
                continue
            if (
                check == 'clang-analyzer-cplusplus.NewDelete'
                and path.startswith(root)
                and new_delete.get(path.removeprefix(root)) == message
            ):
                continue
        raise RefusedError(f'{log}: {line}')
    return []


def processed(
    root: str, tool: str, call: str, database: str, log: str, given: list[str]
) -> list[str]:
    """The args line and the units of the files the analyzer's own output names as processed."""
    files, arguments = set(), set()
    for line in log_lines(log):
        if tool == 'clang-tidy' and (match := TIDY_RAN.fullmatch(line)):
            *outer, name = match[1].split(' ')
            arguments.add(' '.join(outer))
        elif tool == 'cppcheck' and (match := CPPCHECK_RAN.fullmatch(line)):
            name = match[1]
        else:
            continue
        files.add(Path(os.path.normpath(Path(root, name))).as_posix())
    if tool == 'cppcheck':
        arguments = {' '.join(given)}
    if len(arguments) > 1:
        raise RefusedError(
            f'{log}: run-clang-tidy ran its files with {len(arguments)} argument lists'
        )
    head = [f'args {tool} {call} {database} {relative(root, a)}' for a in arguments]
    return head + units(root, tool, call, database, sorted(files))


def stdin_lines() -> list[str]:
    """The non-empty lines of standard input."""
    return [line for line in sys.stdin.read().splitlines() if line]


def read_lines(path: str) -> list[str]:
    """The non-empty lines of a file."""
    return [line for line in Path(path).read_text(encoding='utf-8').splitlines() if line]


def run(args: list[str]) -> list[str]:
    """The output lines of one command."""
    match args:
        case ['select', root, database, tool, *patterns] if tool in TOOLS:
            lines = select(root, database, tool, patterns)
        case ['part', spec, offset] if offset.isdigit():
            lines = part(spec, int(offset), stdin_lines())
        case ['part', spec, root, earlier]:
            lines = balance(spec, root, read_lines(earlier), stdin_lines())
        case ['regexes']:
            lines = [f'^{re.escape(name)}$' for name in stdin_lines()]
        case ['units', root, tool, call, database] if tool in TOOLS:
            lines = units(root, tool, call, database, stdin_lines())
        case ['processed', root, tool, call, database, log, *given] if tool in TOOLS:
            lines = processed(root, tool, call, database, log, given)
        case ['tidy-warnings', root, log]:
            lines = tidy_warnings(root, log)
        case _:
            raise RefusedError(f'usage: see {Path(__file__).name}; got {" ".join(args)!r}')
    return lines


def main() -> int:
    """Print one command's lines; exit 1 with the reason if they cannot be read."""
    sys.stdout.reconfigure(newline='\n')
    try:
        lines = run(sys.argv[1:])
    except RefusedError as error:
        print(f'static-checks: {error}', file=sys.stderr)
        return 1
    for line in lines:
        print(line)
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
