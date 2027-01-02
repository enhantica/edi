#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""What an #if declares for one system is used only where that system compiles it (ADR-0153).

A build on Linux says nothing about the Mac or Windows: a function that stands under
`#if defined(Q_OS_LINUX)` and a call to it outside compile here and stop the other two. So each
C++ file is read as Linux, macOS and Windows compile it, its own headers included. A name that one
of them declares and another only uses is refused.

It reads text. A name declared twice, a member called on an object, a condition it cannot answer,
and the functions of the systems themselves are left to the compilers.
"""

import re
import subprocess
import sys
from functools import cache
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import web_calls

ROOT = Path(__file__).resolve().parents[2]
UNIX = ('Q_OS_UNIX', '__unix__')
OWN = {
    'Linux': ('Q_OS_LINUX', '__linux__', *UNIX),
    'macOS': ('Q_OS_MACOS', 'Q_OS_DARWIN', '__APPLE__', *UNIX),
    'Windows': ('Q_OS_WIN', '_WIN32', '_WIN64', '_MSC_VER'),
}
ALL = {name for names in OWN.values() for name in names}
SYSTEMS = {
    system: dict.fromkeys(ALL, False)
    | dict.fromkeys(names, True)
    | {'__EMSCRIPTEN__': False, 'Q_OS_WASM': False}
    for system, names in OWN.items()
}
WORD = re.compile(r'(?<![\w.])(?<!->)(?<!::)[A-Za-z_]\w*')
# `type name(`, `type name =`, `type name;`, `class name`, `#define name`, `using name =`.
DECLARED = re.compile(
    r'(?:^|[;{}(,:>]|\b(?:static|inline|const|constexpr)\b)\s*'
    r'(?:\[\[\w+\]\]\s*)?[A-Za-z_][\w:]*(?:<[^;{}()]*>)?(?:\s*\bconst\b)?(?:\s*[&*]+\s*|\s+)([A-Za-z_]\w*)\s*(?=[({=;,)\[:])'
    r'|\b(?:class|struct|enum|union|namespace)\s+(?:class\s+)?([A-Za-z_]\w*)'
    r'|^\s*#\s*define\s+([A-Za-z_]\w*)',
    re.MULTILINE,
)
# The second name of `int a, b;`. An argument before another looks the same: it only hides a find.
FURTHER = re.compile(r',\s*[&*]*\s*([A-Za-z_]\w*)\s*(?=[=;,{])')
NOT_TYPES = re.compile(
    r'\b(?:return|else|new|delete|throw|case|goto|co_return|typename)\s+\w+\s*$'
)
DIVIDED = re.compile(r'^\s*#\s*(?:el)?if.*\b(?:' + '|'.join(sorted(ALL)) + r')\b', re.MULTILINE)
DEFINE = re.compile(r'^\s*#\s*define\s+([A-Za-z_]\w*)', re.MULTILINE)
INCLUDE = re.compile(r'^\s*#\s*include\s*"([^"]+)"', re.MULTILINE)


def declared(text: str) -> set[str]:
    return {
        m[1] or m[2] or m[3]
        for m in DECLARED.finditer(text)
        if not (m[1] and NOT_TYPES.search(text[m.start() : m.end(1)]))
    } - {'class', 'const', 'enum', 'struct', 'union'}


def outside_functions(text: str) -> str:
    """What the file, its namespaces and its classes hold, without the bodies of functions."""
    kept, closed, start, at = [], 0, 0, 0
    open_braces = []  # whether each holds declarations
    for m in re.finditer(r'[{}]', text):
        if m[0] == '{':
            head = re.split(r'[;{}]', text[at : m.start()])[-1]
            holds = bool(
                re.search(r'\b(?:namespace|class|struct|union|extern)\b', head)
            ) and not re.search(r'[(=]', head)
            if not closed:
                kept.append(text[start : m.end()])
            open_braces.append(holds)
            closed += not holds
        elif open_braces:
            closed -= not open_braces.pop()
            if not closed:
                start = m.start()
        at = m.end()
    return ''.join(kept) + ('' if closed else text[start:])


def problems(files: dict[str, str]) -> list[str]:
    """Each use, on one system, of a name of `files` that only another system declares."""
    headers = {Path(name).name: name for name in files if not name.endswith(('.cpp', '.mm'))}
    divided = {name for name, text in files.items() if DIVIDED.search(text)}

    direct = {
        name: {headers[h] for i in INCLUDE.findall(text) if (h := Path(i).name) in headers}
        for name, text in files.items()
    }

    @cache
    def included(name: str) -> set[str]:
        """The file and every header of `files` it reads, also through another."""
        read, todo = set(), {name}
        while todo:
            read.add(now := todo.pop())
            todo |= direct[now] - read
        return read

    @cache
    def switches(name: str) -> dict[str, dict[str, bool]]:
        """A file may name its own switch: one system's #if defines it, each use asks."""
        if name not in divided:
            return {system: {} for system in SYSTEMS}
        sets = {
            system: set(DEFINE.findall(web_calls.web_text(files[name], defined, {})))
            for system, defined in SYSTEMS.items()
        }
        some = set().union(*sets.values()) - set.intersection(*sets.values())
        return {system: {switch: switch in own for switch in some} for system, own in sets.items()}

    @cache
    def seen(name: str, system: str) -> str:
        return web_calls.web_text(files[name], SYSTEMS[system] | switches(name)[system], {})

    @cache
    def names(name: str, system: str) -> set[str]:
        text = seen(name, system)
        return declared(text) | set(FURTHER.findall(text))

    @cache
    def offered(name: str, system: str) -> set[str]:
        return declared(outside_functions(seen(name, system)))

    found = []
    for name in files:
        parts = included(name) & divided
        for system in SYSTEMS if parts else ():
            absent = set()
            for part in parts:
                absent |= set().union(*(offered(part, s) for s in SYSTEMS))
            for part in sorted(included(name), key=lambda p: p not in divided):
                absent = absent and absent - names(part, system)
            if not absent:
                continue
            text = seen(name, system)
            for m in WORD.finditer(text):
                if m[0] in absent:
                    where = [s for s in SYSTEMS if any(m[0] in offered(p, s) for p in parts)]
                    found.append(
                        f'{name}:{text.count(chr(10), 0, m.start()) + 1}: {system} uses {m[0]}, '
                        f'which is declared for {" and ".join(where)} only'
                    )
    return found


def tree() -> dict[str, str]:
    names = subprocess.run(
        ['git', 'ls-files', '*.cpp', '*.hpp', '*.h', '*.mm'],
        cwd=ROOT,
        capture_output=True,
        text=True,
        check=True,
    ).stdout.split()
    return {n: (ROOT / n).read_text(encoding='utf-8') for n in names if 'third_party' not in n}


START = """#include "shared.hpp"
namespace {
#if defined(Q_OS_LINUX)
bool end_peer() { return true; }
#endif
#ifdef Q_OS_WIN
int drive = 0;
#else
int drive() { return 1; }
#endif
}
class Cases {
#ifndef _WIN32
    int link() { return 2; }
#endif
"""
REFUSED = {
    'a call outside the condition': 'void f() { end_peer(); }\n};\n',
    'a call the Mac makes too': '#if defined(Q_OS_LINUX) || defined(Q_OS_MACOS)\n'
    'void f() { end_peer(); }\n#endif\n};\n',
    'a call in the other branch': '#ifdef Q_OS_LINUX\n#else\n'
    'void f() { end_peer(); }\n#endif\n};\n',
    'a member of the class': 'int f() { return link(); }\n};\n',
    'a name of a header': 'int f() { return only_windows; }\n};\n',
    'a switch that another system has': '#ifdef Q_OS_MACOS\n#define ENDS\n#endif\n'
    '#ifdef ENDS\nvoid f() { end_peer(); }\n#endif\n};\n',
    'a macro': '#ifdef __APPLE__\n#define ONE 1\n#endif\nint f() { return ONE; }\n};\n',
}
ALLOWED = {
    'a call in the same condition': '#ifdef __linux__\nvoid f() { end_peer(); }\n#endif\n};\n',
    'a condition with brackets': '#if defined(OWN) && (defined(Q_OS_LINUX) || defined(NEVER))\n'
    '#if defined(Q_OS_LINUX) && !(defined(Q_OS_MACOS) || defined(Q_OS_WIN))\n'
    'void f() { end_peer(); }\n#endif\n#endif\n};\n',
    'a switch of its own': '#ifdef Q_OS_LINUX\n#define ENDS\n#endif\n'
    '#if defined(ENDS)\nvoid f() { end_peer(); }\n#endif\n};\n',
    'a narrower condition': '#if defined(__linux__) && defined(__x86_64__)\n'
    'void f() { end_peer(); }\n#endif\n};\n',
    'a name of both branches': 'void f() { use(drive); }\n};\n',
    'a local variable of that name': 'void f() { bool end_peer = false; use(end_peer); }\n};\n',
    'a second variable of that name': 'void f() { bool a, end_peer; use(end_peer); }\n};\n',
    'a member of another object': 'void f(Other& o) { o.end_peer(); }\n};\n',
    'a comment and a text': '// end_peer()\nconst char* t = "end_peer()";\n};\n',
    'a local variable under a condition': 'void f() {\n#ifdef Q_OS_LINUX\n    int n = 1;\n'
    '#endif\n}\nvoid g(Other n) { use(n); }\n};\n',
}


def self_test() -> int:
    def planted(text: str) -> list[str]:
        header = '#ifdef Q_OS_WIN\ninline int only_windows = 1;\n#endif\n'
        return problems({'app/src/shared.hpp': header, 'app/src/a.cpp': START + text})

    wrong = [kind for kind, text in REFUSED.items() if not planted(text)]
    wrong += [kind for kind, text in ALLOWED.items() if planted(text)]
    if wrong:
        print(f'one_platform self-test: wrong about {wrong}', file=sys.stderr)
        return 1
    print('one_platform self-test: every planted use is refused, and nothing else')
    return 0


def main() -> int:
    if '--self-test' in sys.argv[1:]:
        return self_test()
    files = tree()
    if len(files) < 300:
        print(f'one_platform: read only {len(files)} C++ files', file=sys.stderr)
        return 1
    found = problems(files)
    for line in found:
        print(line, file=sys.stderr)
    return 1 if found else 0


if __name__ == '__main__':
    sys.exit(main())
