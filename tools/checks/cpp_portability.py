#!/usr/bin/env python3
r"""Refuse C++ that only some of GCC, Clang and MSVC accept, and constants spelled a second way.

Refused, by kind:

- math-macro: M_PI and the other math macros of <math.h>, which MSVC does not define;
- computed-constant: a standard constant computed (acos(-1), 4 * atan(1), sqrt(2), log(2)) or typed
  as digits, in place of <numbers>;
- compiler-builtin: __builtin_*, __sync_* and __atomic_* outside a branch for that compiler;
- compiler-extension: __attribute__, __declspec, typeof, a statement expression, `a ?: b`, a case
  range, __int128 and the like, outside a branch for that compiler;
- string-escape: \e and other escapes the standard does not define, and a \x escape of more than
  two digits in a narrow string;
- platform-header: a header of one operating system, processor or compiler outside a platform file
  and outside a branch for that platform;
- platform-function: a POSIX function under the same condition.

A platform file names its platform in its own name or its folder's (`..._windows.cpp`,
`web_...cpp`, `..._avx2.cpp`, any `.mm`). A branch is a preprocessor condition on a predefined
platform or compiler macro, or __has_include. Comments and the text of strings are not code here.

    python tools/checks/cpp_portability.py [--root DIR] [--allowlist FILE] [FILE ...]

With no FILE the tracked C++ sources are read, third-party code apart. The allowlist
(tools/checks/cpp_portability_allowlist.txt) holds one reviewed site a line,
`path:line: kind: reason`; an entry that matches nothing is refused.
"""

from __future__ import annotations

import argparse
import re
import subprocess
import sys
from pathlib import Path
from typing import TYPE_CHECKING

if TYPE_CHECKING:
    from collections.abc import Iterator

ROOT = Path(__file__).resolve().parents[2]
ALLOWLIST = 'tools/checks/cpp_portability_allowlist.txt'
SUFFIXES = {'.cpp', '.cc', '.cxx', '.hpp', '.hh', '.hxx', '.h', '.inl', '.ipp', '.mm'}
ENTRY = re.compile(r'(?P<path>.+?):(?P<line>\d+): *(?P<kind>[a-z-]+): *(?P<reason>\S.*)')
THIRD_PARTY = {'third_party', '.pixi', 'build'}

ADVICE = {
    'math-macro': 'use std::numbers',
    'computed-constant': 'use std::numbers',
    'compiler-builtin': 'use the standard library, or a branch for that compiler',
    'compiler-extension': 'use standard C++20, or a branch for that compiler',
    'string-escape': 'write \\033 for escape, and end a \\x escape by closing the string',
    'platform-header': 'move it to a platform file or a branch for that platform',
    'platform-function': 'move it to a platform file or a branch for that platform',
}

# Tokens the scan needs: comments and literals first, so their text is never read as code.
TOKEN = re.compile(
    r'//(?:\\\n|[^\n])*'
    r'|/\*.*?\*/'
    r'|(?P<raw>"(?<=R")(?P<delim>[^()\\\s"]*)\(.*?\)(?P=delim)")'
    r'|(?P<text>"(?:\\.|[^"\\\n])*")'
    r"|(?P<char>'(?:(?<!\w')|(?<=[uUL]')|(?<=u8'))(?:\\.|[^'\\\n])+')",
    re.DOTALL,
)
ESCAPE = re.compile(r'\\(?:x(?P<hex>[0-9a-fA-F]*)|(?P<other>.))', re.DOTALL)
STANDARD_ESCAPES = set('\'"?\\abfnrtv01234567uUN\n')

PLATFORM_FILE = re.compile(
    r'(?:^|[/_-])(?:avx2|avx512|neon|sse2|win|win32|windows|mac|macos|darwin|linux|posix|unix|wasm|wasmfs|web)'
    r'(?=[/_.-])'
)
GUARD = re.compile(
    r'\b(?:_WIN32|_WIN64|_MSC_VER|__APPLE__|__MACH__|__linux__|__unix__|__EMSCRIPTEN__|__wasm\w*'
    r'|__GNUC__|__GLIBCXX__|__clang__|__MINGW\w*|__x86_64__|__aarch64__|__ARM_NEON|__AVX\w*'
    r'|_POSIX\w*|Q_OS_\w+|Q_CC_\w+|__has_include|__has_builtin|__has_attribute|__SIZEOF_\w+)\b'
)
CONDITION = re.compile(r'[ \t]*#[ \t]*(ifdef|ifndef|if|elif|elifdef|elifndef|else|endif)\b(.*)')
INCLUDE = re.compile(r'#[ \t]*(?:include|import)[ \t]*[<"]([^>"]+)[>"]')

PLATFORM_HEADER = re.compile(
    r'(?:sys|arpa|net|netinet|mach|mach-o|linux|asm|emscripten|objc|libkern|AppKit|Foundation|Cocoa'
    r'|CoreFoundation|CoreServices|Security)/.*'
    r'|(?:unistd|dlfcn|fcntl|pthread|signal|spawn|poll|execinfo|dirent|glob|pwd|grp|termios|strings|regex'
    r'|langinfo|xlocale|cxxabi|alloca|malloc|sched|semaphore|syslog|netdb|ucontext|link|features|libproc|crt_externs'
    r'|TargetConditionals|emscripten|windows|Windows|winsock2?|ws2tcpip|io|process|direct|conio|share|shellapi'
    r'|ShlObj|shlobj|psapi|tlhelp32|dbghelp|intrin|bcrypt|wincrypt|winternl|crtdbg|quadmath|arm_neon|cpuid'
    r'|[a-z]{1,3}mmintrin)\.h'
)
MATH_MACRO = re.compile(
    r'\bM_(?:E|LOG2E|LOG10E|LN2|LN10|PI|PI_2|PI_4|1_PI|2_PI|2_SQRTPI|SQRT2|SQRT1_2)(?:[flq]|f\d+x?)?\b'
    r'|\b_USE_MATH_DEFINES\b'
)
# The argument first, then the function before it: the fastest order over the whole tree.
_REAL = r'(?:\.0*)?[fFlL]?\s*'
ARGUMENT = re.compile(
    rf'\(\s*(?:(?P<minus>-\s*1{_REAL})|(?P<one>1{_REAL})|(?P<two>2{_REAL})|(?P<pair>0{_REAL},\s*-\s*1{_REAL}))\)'
)
COMPUTED = {
    'minus': re.compile(r'\bacos[fl]?\s*$'),
    'one': re.compile(r'\b(?:atan|asin)[fl]?\s*$|(?:(?<![\w.>:])|\bstd\s*::\s*)exp[fl]?\s*$'),
    'two': re.compile(r'(?:(?<![\w.>:])|\bstd\s*::\s*)(?:sqrt|log)[fl]?\s*$'),
    'pair': re.compile(r'\batan2[fl]?\s*$'),
}
# pi, 2 pi, pi/2, pi/180, 180/pi, e, sqrt 2, ln 2 and ln 10, from the sixth digit on.
DIGITS = re.compile(
    r'(?<![\w.])(?:3\.14159\d*|6\.28318\d*|1\.57079\d*|0?\.0174532925\d*|57\.29577\d*|2\.71828\d*|1\.41421\d*'
    r'|0?\.693147\d*|2\.30258\d*)[fFlLqQ]?\b'
)
BUILTIN = re.compile(r'\b(?:__builtin_|__sync_|__atomic_)\w+')
EXTENSION = re.compile(
    r'\b(?:__attribute__|__attribute|__extension__|__typeof__|__typeof|typeof|__int128(?:_t)?|__uint128_t'
    r'|__float128|_Float\d+x?|__PRETTY_FUNCTION__|__restrict(?:__)?|__asm(?:__)?|__declspec|__forceinline|__inline(?:__)?'
    r'|__thread|__fastcall|__int64)\b'
    r'|\basm\s*(?:volatile\s*)?\('
)
OMITTED_OPERAND = re.compile(r'\?\s*:(?!:)')
CASE_RANGE = re.compile(r'\bcase\b[^:;{}\n]*\.\.\.')
# `({ ... })` that is not the braced argument of a call.
BRACED = re.compile(r'\(\s*\{')
CALL_BEFORE = re.compile(r'[\w>\])}]$')
KEYWORD_BEFORE = re.compile(r'\b(?:return|case|co_return|co_yield|throw|sizeof)$')
FUNCTIONS = (
    'gmtime_r',
    'localtime_r',
    'timegm',
    'setenv',
    'unsetenv',
    'isatty',
    'fileno',
    'getpid',
    'mkstemp',
    'mkdtemp',
    'strcasecmp',
    'strncasecmp',
    'strdup',
    'popen',
    'pclose',
    'usleep',
    'sincos',
    'exp10',
    'dlsym',
    'dlopen',
    'readlink',
    'fsync',
    'ioctl',
)
FUNCTION = re.compile(r'(?<![\w.>:])(?:::\s*)?(?:' + '|'.join(FUNCTIONS) + r')\s*\(|\bssize_t\b')

# Text one of which a source must hold before a pattern is tried on it.
PATTERNS = (
    (MATH_MACRO, 'math-macro', False, ('M_', '_USE_MATH')),
    (
        DIGITS,
        'computed-constant',
        False,
        (
            '3.14159',
            '6.28318',
            '1.57079',
            '.01745329',
            '57.2957',
            '2.71828',
            '1.41421',
            '.693147',
            '2.30258',
        ),
    ),
    (BUILTIN, 'compiler-builtin', True, ('__',)),
    (EXTENSION, 'compiler-extension', True, ('__', 'typeof', '_Float', 'asm')),
    (OMITTED_OPERAND, 'compiler-extension', True, ('?',)),
    (CASE_RANGE, 'compiler-extension', True, ('...',)),
    (FUNCTION, 'platform-function', True, (*FUNCTIONS, 'ssize_t')),
)


def blank(text: str) -> str:
    """Return the text as spaces, its line ends kept."""
    return '\n'.join([' ' * len(line) for line in text.split('\n')])


def split(source: str) -> tuple[str, list[tuple[int, str]]]:
    """Return the source with comments and literals blanked, and each literal holding an escape."""
    literals: list[tuple[int, str]] = []

    def replace(match: re.Match[str]) -> str:
        token = match.group()
        if match.group('raw'):
            return '""' + blank(token[2:])
        if match.group('text') or match.group('char'):
            if '\\' in token:
                literals.append((match.start(), token))
            return '""' + blank(token[2:])
        return blank(token)

    # A header name in quotes is a literal to the scan; the includes are read from the source.
    return TOKEN.sub(replace, source), literals


def guarded_lines(code: str) -> list[bool]:
    """For each line, whether a condition on a platform or compiler encloses it."""
    stack: list[bool] = []
    result: list[bool] = []
    for line in code.split('\n'):
        match = CONDITION.match(line)
        if match:
            word, condition = match.groups()
            if word in {'if', 'ifdef', 'ifndef'}:
                stack.append(bool(GUARD.search(condition)))
            elif word == 'endif':
                if stack:
                    stack.pop()
            elif word != 'else' and stack:
                stack[-1] = stack[-1] or bool(GUARD.search(condition))
        result.append(any(stack))
    return result


Finding = tuple[int, str, str, bool]


def code_findings(code: str) -> Iterator[Finding]:
    """Yield the code's own findings: offset, kind, construct, whether a branch allows it."""
    for pattern, kind, branch_allows, needles in PATTERNS:
        if any(needle in code for needle in needles):
            for match in pattern.finditer(code):
                yield match.start(), kind, match.group(), branch_allows
    for match in ARGUMENT.finditer(code):
        before = COMPUTED[str(match.lastgroup)].search(
            code[max(0, match.start() - 40) : match.start()]
        )
        if before:
            yield match.start(), 'computed-constant', before.group() + match.group(), False
    for match in BRACED.finditer(code):
        text = code[max(0, match.start() - 200) : match.start()].rstrip()
        if not CALL_BEFORE.search(text) or KEYWORD_BEFORE.search(text):
            yield match.start(), 'compiler-extension', match.group(), True


def header_findings(source: str, code: str) -> Iterator[Finding]:
    """Yield the platform headers included, leaving out those in a comment or a raw string."""
    for match in INCLUDE.finditer(source):
        header = match.group(1)
        if code[match.start()] != '#':
            continue
        if header.startswith(('bits/', 'ext/')):
            yield match.start(), 'platform-header', header, False
        elif PLATFORM_HEADER.fullmatch(header):
            yield match.start(), 'platform-header', header, True


def escape_findings(source: str, literals: list[tuple[int, str]]) -> Iterator[Finding]:
    """Yield the escapes the standard does not define, and those a narrow character cannot hold."""
    for offset, token in literals:
        digits_held = 8 if source[offset - 1 : offset] in {'u', 'U', 'L'} else 2
        for match in ESCAPE.finditer(token):
            digits, other = match.group('hex'), match.group('other')
            if other is None:
                bad = not digits or len(digits.lstrip('0')) > digits_held
            else:
                bad = other not in STANDARD_ESCAPES
            if bad:
                yield offset + match.start(), 'string-escape', match.group(), False


def scan(path: str, source: str) -> list[tuple[int, str, str]]:
    """Return one file's findings: line number, kind and the construct found."""
    code, literals = split(source)
    guarded = guarded_lines(code)
    platform_file = path.endswith('.mm') or bool(PLATFORM_FILE.search(path))
    found: set[tuple[int, str, str]] = set()
    for findings in (
        code_findings(code),
        header_findings(source, code),
        escape_findings(source, literals),
    ):
        for offset, kind, construct, branch_allows in findings:
            line = source.count('\n', 0, offset) + 1
            if not (branch_allows and (platform_file or guarded[line - 1])):
                found.add((line, kind, ' '.join(construct.split())))
    return sorted(found)


def tracked(root: Path) -> list[str]:
    """Return the C++ sources git tracks under the root, third-party code apart."""
    listed = subprocess.run(
        ['git', '-C', str(root), 'ls-files', '-z'],
        check=True,
        capture_output=True,
        text=True,
    ).stdout
    return [
        name
        for name in listed.split('\0')
        if Path(name).suffix in SUFFIXES and not THIRD_PARTY & set(Path(name).parts)
    ]


def read_allowlist(path: Path) -> tuple[dict[tuple[str, int, str], int], list[str]]:
    """Return the allowed sites with their line in the file, and the entries that do not parse."""
    entries: dict[tuple[str, int, str], int] = {}
    problems: list[str] = []
    if not path.is_file():
        return entries, problems
    for number, line in enumerate(path.read_text(encoding='utf-8').splitlines(), 1):
        if not line.strip() or line.lstrip().startswith('#'):
            continue
        entry = ENTRY.fullmatch(line.strip())
        if entry is None or entry['kind'] not in ADVICE:
            problems.append(f'{path}:{number}: write `path:line: kind: reason`')
            continue
        entries[entry['path'], int(entry['line']), entry['kind']] = number
    return entries, problems


def main() -> int:
    """Print the refused sites and return 1 when there are any."""
    parser = argparse.ArgumentParser(description=(__doc__ or '').splitlines()[0])
    parser.add_argument('--root', type=Path, default=ROOT)
    parser.add_argument('--allowlist', type=Path)
    parser.add_argument('files', nargs='*', help='sources to read (default: every tracked one)')
    args = parser.parse_args()
    root = args.root.resolve()
    allowlist = args.allowlist or root / ALLOWLIST
    allowed, problems = read_allowlist(allowlist)
    names = args.files or tracked(root)
    used: set[tuple[str, int, str]] = set()
    for name in names:
        path = Path(name) if Path(name).is_absolute() else root / name
        shown = path.relative_to(root).as_posix() if path.is_relative_to(root) else str(path)
        source = path.read_text(encoding='utf-8', errors='replace')
        for number, kind, construct in scan(shown, source):
            key = (shown, number, kind)
            if key in allowed:
                used.add(key)
                continue
            problems.append(f'{shown}:{number}: {kind}: {construct}: {ADVICE[kind]}')
    if not args.files:
        problems += [
            f'{allowlist}:{number}: no source has this site now; remove the entry'
            for key, number in allowed.items()
            if key not in used
        ]
    for problem in problems:
        print(problem, file=sys.stderr)
    if problems:
        print(f'cpp_portability: {len(problems)} finding(s)', file=sys.stderr)
        return 1
    print(f'cpp_portability: {len(names)} files, none refused')
    return 0


if __name__ == '__main__':
    sys.exit(main())
