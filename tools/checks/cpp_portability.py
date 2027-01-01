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
- platform-function: a POSIX function under the same condition;
- windows-name: after a Windows header the file itself includes, a name that header defines as a
  macro: small, near, far or interface, and outside a branch for Windows also IN, OUT, ERROR,
  DELETE and the like. Min and max are not among them: edi's Windows build defines NOMINMAX;
- process-locale: in library code, a call that reads or writes a number or a date the way the host
  program's locale says: std::stod, strtod and scanf, printf of a real number, strftime of a name,
  and a string stream written to, or a date read from, without the classic locale. A
  std::to_string of a real number is the same mistake, but a pattern cannot see its type.

A platform file names its platform in its own name or its folder's (`..._windows.cpp`,
`web_...cpp`, `..._avx2.cpp`, any `.mm`). A branch is a preprocessor condition on a predefined
platform or compiler macro. Each condition is worked out for every platform in PLATFORMS, `#elif`
and `#else` included, and platform code stands only where every platform that can compile the line
has it: a POSIX header in the Windows branch is refused. An `#error` takes the platforms of its
branch out of the rest of the file. Comments and the text of strings are not
code here.

    python tools/checks/cpp_portability.py [--root DIR] [--allowlist FILE] [FILE ...]

With no FILE the tracked C++ sources are read, third-party code apart. The allowlist
(tools/checks/cpp_portability_allowlist.txt) holds one reviewed site a line,
`path:line: kind: reason`; an entry that matches nothing is refused.
"""

from __future__ import annotations

import argparse
import math
import operator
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
    'windows-name': 'use another name, Windows headers define this one as a macro',
    'process-locale': 'read and write numbers with the locale-free helpers, std::to_chars or'
    ' std::format, and imbue a stream with std::locale::classic()',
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

# The platforms a line can be compiled on: system, compiler and processor.
Platform = tuple[str, str, str]
PLATFORMS: frozenset[Platform] = frozenset({
    ('linux', 'gcc', 'x86'),
    ('linux', 'gcc', 'arm'),
    ('linux', 'clang', 'x86'),
    ('linux', 'clang', 'arm'),
    ('mac', 'clang', 'x86'),
    ('mac', 'clang', 'arm'),
    ('windows', 'msvc', 'x86'),
    ('windows', 'msvc', 'arm'),
    ('windows', 'clang-cl', 'x86'),
    ('windows', 'gcc', 'x86'),
    ('web', 'clang', 'wasm'),
})


def on(*names: str) -> frozenset[Platform]:
    """Return the platforms with any of these systems, compilers or processors."""
    return frozenset(platform for platform in PLATFORMS if set(names) & set(platform))


POSIX = PLATFORMS - on('windows')
GNU = PLATFORMS - on('msvc')
PLATFORM_FILE = re.compile(
    r'(?:^|[/_-])(avx2|avx512|neon|sse2|win|win32|windows|mac|macos|darwin|linux|posix|unix|wasm|wasmfs|web)'
    r'(?=[/_.-])'
)
FILE_PLATFORMS = {
    **dict.fromkeys(('avx2', 'avx512', 'sse2'), on('x86')),
    'neon': on('arm'),
    **dict.fromkeys(('win', 'win32', 'windows'), on('windows')),
    **dict.fromkeys(('mac', 'macos', 'darwin'), on('mac')),
    'linux': on('linux'),
    **dict.fromkeys(('posix', 'unix'), POSIX),
    **dict.fromkeys(('wasm', 'wasmfs', 'web'), on('web')),
}
# Where each predefined macro is defined; on those marked below, not always.
MACROS = {
    **dict.fromkeys(('_WIN32', '_WIN64', 'Q_OS_WIN', 'Q_OS_WIN32', 'Q_OS_WIN64'), on('windows')),
    **dict.fromkeys(('_MSC_VER', 'Q_CC_MSVC'), on('msvc', 'clang-cl')),
    **dict.fromkeys(('__MINGW32__', '__MINGW64__', 'Q_CC_MINGW'), on('windows') & on('gcc')),
    **dict.fromkeys(
        ('__APPLE__', '__MACH__', 'Q_OS_MACOS', 'Q_OS_DARWIN', 'Q_OS_APPLE'), on('mac')
    ),
    **dict.fromkeys(('__linux__', 'Q_OS_LINUX', '__GLIBC__'), on('linux')),
    **dict.fromkeys(('__unix__', '__unix'), on('linux', 'web')),
    'Q_OS_UNIX': POSIX,
    **dict.fromkeys(('__EMSCRIPTEN__', '__wasm__', '__wasm32__', 'Q_OS_WASM'), on('web')),
    '__GNUC__': on('gcc', 'clang'),
    **dict.fromkeys(('__clang__', 'Q_CC_CLANG'), on('clang', 'clang-cl')),
    'Q_CC_GNU': on('gcc', 'clang'),
    **dict.fromkeys(('__x86_64__', '__i386__'), on('x86') - on('msvc', 'clang-cl')),
    **dict.fromkeys(('_M_X64', '_M_AMD64', '_M_IX86'), on('x86') & on('msvc', 'clang-cl')),
    '__aarch64__': on('arm') - on('msvc'),
    '_M_ARM64': on('arm') & on('msvc'),
    '__ARM_NEON': on('arm'),
    '__SIZEOF_FLOAT128__': on('x86') & on('linux'),
    '__SIZEOF_INT128__': GNU,
}
SOMETIMES = {
    '_WIN64',
    'Q_OS_WIN64',
    '__i386__',
    '_M_IX86',
    '__MINGW64__',
    '__ARM_NEON',
    '__GLIBC__',
    '__SIZEOF_INT128__',
}
# Macros that are never always there, by their beginning.
FAMILIES = (
    ('__AVX', on('x86')),
    ('__SSE', on('x86', 'wasm')),
    ('__FMA__', on('x86')),
    ('__wasm_', on('web')),
    ('__EMSCRIPTEN_', on('web')),
    ('__GLIBCXX__', on('gcc', 'clang')),
    ('_GLIBCXX', on('gcc', 'clang')),
    ('_LIBCPP', on('clang')),
    ('_POSIX', POSIX),
)
CONDITION = re.compile(r'[ \t]*#[ \t]*(ifdef|ifndef|if|elif|elifdef|elifndef|else|endif)\b(.*)')
ERROR = re.compile(r'[ \t]*#[ \t]*error\b')
INCLUDE = re.compile(r'#[ \t]*(?:include|import)[ \t]*[<"]([^>"]+)[>"]')

HEADER_PLATFORMS = (
    (re.compile(r'(?:sys/(?:stat|types|timeb|locking)|signal|fcntl|malloc)\.h'), PLATFORMS),
    (
        re.compile(
            r'(?:mach|mach-o|objc|libkern|AppKit|Foundation|Cocoa|CoreFoundation|CoreServices|Security)/.*'
        ),
        on('mac'),
    ),
    (re.compile(r'(?:libproc|crt_externs|TargetConditionals)\.h'), on('mac')),
    (re.compile(r'(?:linux|asm)/.*|(?:features|link)\.h'), on('linux')),
    (re.compile(r'emscripten(?:/.*|\.h)'), on('web')),
    (re.compile(r'cxxabi\.h'), on('gcc', 'clang')),
    (re.compile(r'quadmath\.h'), on('gcc')),
    (re.compile(r'cpuid\.h'), on('x86') & GNU),
    (re.compile(r'intrin\.h'), on('windows')),
    (re.compile(r'arm_neon\.h'), on('arm')),
    (re.compile(r'[a-z]{1,3}mmintrin\.h'), on('x86', 'wasm')),
    (
        re.compile(
            r'(?:windows|Windows|winsock2?|ws2tcpip|io|process|direct|conio|share|shellapi|ShlObj|shlobj|psapi'
            r'|tlhelp32|dbghelp|bcrypt|wincrypt|winternl|crtdbg)\.h'
        ),
        on('windows'),
    ),
)
PLATFORM_HEADER = re.compile(
    r'(?:sys|arpa|net|netinet|mach|mach-o|linux|asm|emscripten|objc|libkern|AppKit|Foundation|Cocoa'
    r'|CoreFoundation|CoreServices|Security)/.*'
    r'|(?:unistd|dlfcn|fcntl|pthread|signal|spawn|poll|execinfo|dirent|glob|pwd|grp|termios|strings|regex'
    r'|langinfo|xlocale|cxxabi|alloca|malloc|sched|semaphore|syslog|netdb|ucontext|link|features|libproc|crt_externs'
    r'|TargetConditionals|emscripten|windows|Windows|winsock2?|ws2tcpip|io|process|direct|conio|share|shellapi'
    r'|ShlObj|shlobj|psapi|tlhelp32|dbghelp|intrin|bcrypt|wincrypt|winternl|crtdbg|quadmath|arm_neon|cpuid'
    r'|[a-z]{1,3}mmintrin)\.h'
)
# The Windows headers a source includes, windows_sdk.hpp among them.
WINDOWS_HEADER = re.compile(
    r'(?:.*/)?windows_sdk\.hpp'
    r'|(?:windows|qt_windows|winsock2?|ws2tcpip|shellapi|shlobj|shobjidl(?:_core)?|psapi|tlhelp32'
    r'|dbghelp|aclapi|objbase|ole2|dwmapi)\.h',
    re.IGNORECASE,
)
# Names <windows.h> defines as macros. Those in capitals are also what Windows code itself writes.
WINDOWS_NAME = re.compile(
    r'\b(?:(?P<plain>small|near|far|interface|hyper|pascal|cdecl)|NEAR|FAR|IN|OUT|OPTIONAL|CONST|VOID'
    r'|PASCAL|CDECL|ERROR|DELETE|IGNORE|INFINITE|ABSOLUTE|RELATIVE|OPAQUE|TRANSPARENT|ALTERNATE'
    r'|WINDING|DIFFERENCE|PURE|THIS|STRICT)\b'
)
UNDEFINED = re.compile(r'[ \t]*#[ \t]*undef[ \t]+(\w+)')
MATH_MACRO = re.compile(
    r'\bM_(?:E|LOG2E|LOG10E|LN2|LN10|PI|PI_2|PI_4|1_PI|2_PI|2_SQRTPI|SQRT2|SQRT1_2)(?:[flq]|f\d+x?)?\b'
    r'|\b_USE_MATH_DEFINES\b'
)
# The argument first, then the function before it: the fastest order over the whole tree.
ARGUMENT = re.compile(
    r"\(\s*(?:(?P<zero>[+]?0[0-9'.]*(?:[eE][+-]?\d+)?)[fFlL]?\s*,\s*)?(?P<minus>-\s*)?"
    r"(?P<number>(?:\d[\d']*\.?[\d']*|\.\d[\d']*)(?:[eE][+-]?\d+)?)[fFlL]?\s*\)"
)
ARGUMENTS = {-1.0: 'minus', 1.0: 'one', 2.0: 'two', 3.0: 'three', 10.0: 'ten'}
COMPUTED = {
    'minus': re.compile(r'\bacos[fl]?\s*$'),
    'one': re.compile(r'\b(?:atan|asin)[fl]?\s*$|(?:(?<![\w.>:])|\bstd\s*::\s*)exp[fl]?\s*$'),
    'two': re.compile(r'(?:(?<![\w.>:])|\bstd\s*::\s*)(?:sqrt|log)[fl]?\s*$'),
    'three': re.compile(r'(?:(?<![\w.>:])|\bstd\s*::\s*)sqrt[fl]?\s*$'),
    'ten': re.compile(r'(?:(?<![\w.>:])|\bstd\s*::\s*)log[fl]?\s*$'),
    'pair': re.compile(r'\batan2[fl]?\s*$'),
}
# The constants of <numbers>, and 2 pi, pi/2, pi/180 and 180/pi, by their digits
# wherever the point and the exponent stand; six digits, cut or rounded, are enough to know one.
CONSTANTS = (
    math.pi,
    2 * math.pi,
    math.pi / 2,
    math.pi / 180,
    180 / math.pi,
    math.e,
    math.sqrt(2),
    math.log(2),
    math.log(10),
    0.5772156649015329,
    math.sqrt(3),
    1 / math.sqrt(3),
    1 / math.pi,
    1 / math.sqrt(math.pi),
    math.log2(math.e),
    math.log10(math.e),
    (1 + math.sqrt(5)) / 2,
)
SHORTEST = 6
HEADS = (
    '314159',
    '628318',
    '15707',
    '174532',
    '572957',
    '271828',
    '141421',
    '693147',
    '230258',
    '577215',
    '173205',
    '577350',
    '318309',
    '564189',
    '144269',
    '434294',
    '161803',
)
DIGITS = re.compile(
    r"(?<![\w.])(?=[0.']*(?:" + '|'.join(r"[.']?".join(head) for head in HEADS) + r'))'
    r"(?P<mantissa>[\d.']+)(?P<exponent>[eE][+-]?\d+)?[fFlLqQ]?\b"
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

# Library code runs inside programs that choose their own locale; crysta's command line is not one.
LIBRARY = re.compile(r'(?:src(?!/cli/)|include|core|lib)/')
LOCALE_CALL = re.compile(
    r'\b(?:stof|stod|stold|strtof|strtod|strtold|atof|v?[fs]?w?scanf|localeconv)\s*\('
)
PRINTF = re.compile(r'\b(?:v?(?:f|s|sn)?printf|CRYSTA_LOG|log_format)\s*\(')
REAL_CONVERSION = re.compile(r'%[-+ #0]*(?:\d+|\*)?(?:\.(?:\d+|\*)?)?[lL]?[aAeEfFgG]')
STRFTIME = re.compile(r'\b(?:std\s*::\s*)?strftime\s*\(')
NAME_CONVERSION = re.compile(r'%[EO]?[aAbBhcxXpr]')
DATE_READ = re.compile(r'\b(\w+)\s*>>\s*std\s*::\s*get_time\b')
WRITTEN_STREAM = re.compile(r'\bstd\s*::\s*(?:o|w|wo)?stringstream\s+(\w+)\s*;')

# Text one of which a source must hold before a pattern is tried on it.
PATTERNS = (
    (MATH_MACRO, 'math-macro', ('M_', '_USE_MATH')),
    (BUILTIN, 'compiler-builtin', ('__',)),
    (EXTENSION, 'compiler-extension', ('__', 'typeof', '_Float', 'asm')),
    (OMITTED_OPERAND, 'compiler-extension', ('?',)),
    (CASE_RANGE, 'compiler-extension', ('...',)),
    (FUNCTION, 'platform-function', (*FUNCTIONS, 'ssize_t')),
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


CONDITION_TOKEN = re.compile(
    r"\s*(?:(\d[\w']*)|([A-Za-z_]\w*)|(&&|\|\||[=!<>]=|<<|>>|[-+*/%<>!()&|^~?:,.])|(.))", re.DOTALL
)
COMPARE = {
    '==': operator.eq,
    '!=': operator.ne,
    '<': operator.lt,
    '>': operator.gt,
    '<=': operator.le,
    '>=': operator.ge,
}


def defined(name: str, platform: Platform) -> bool | None:
    """Tell whether the platform predefines a macro, None when it can but need not."""
    if name in MACROS:
        if platform not in MACROS[name]:
            return False
        return None if name in SOMETIMES else True
    for beginning, platforms in FAMILIES:
        if name.startswith(beginning):
            return None if platform in platforms else False
    return None


class Condition:
    """A preprocessor condition worked out for one platform; None is a value it cannot know."""

    def __init__(self, text: str, platform: Platform) -> None:
        self.tokens = [match.group().strip() for match in CONDITION_TOKEN.finditer(text)]
        self.tokens = [token for token in self.tokens if token]
        self.platform = platform
        self.at = 0

    def peek(self) -> str:
        """Return the next token, empty at the end."""
        return self.tokens[self.at] if self.at < len(self.tokens) else ''

    def take(self) -> str:
        """Return the next token and step over it."""
        token = self.peek()
        self.at += 1
        return token

    def truth(self) -> bool | None:
        """Return the whole condition; one this cannot read to its end is unknown."""
        value = self.either()
        return None if value is None or self.peek() else bool(value)

    def either(self) -> int | None:
        """Read `a || b`."""
        value = self.both()
        while self.peek() == '||':
            self.take()
            other = self.both()
            known = value or other
            value = 1 if known else (None if value is None or other is None else 0)
        return value

    def both(self) -> int | None:
        """Read `a && b`."""
        value = self.compared()
        while self.peek() == '&&':
            self.take()
            other = self.compared()
            if value == 0 or other == 0:
                value = 0
            else:
                value = None if value is None or other is None else 1
        return value

    def compared(self) -> int | None:
        """Read `a < b` and the like."""
        value = self.one()
        while self.peek() in COMPARE:
            compare = COMPARE[self.take()]
            other = self.one()
            value = None if value is None or other is None else int(compare(value, other))
        return value

    def one(self) -> int | None:
        """Read one operand."""
        word = self.take()
        if word == '!':
            value = self.one()
            value = None if value is None else int(not value)
        elif word == '(':
            value = self.either()
            if self.take() != ')':
                self.tokens.append('unread')
                self.at = len(self.tokens) - 1
        elif word[:1].isdigit():
            digits = re.fullmatch(r"(0[xX][\da-fA-F']+|0|[1-9][\d']*)[uUlL]*", word)
            value = int(digits[1].replace("'", ''), 0) if digits else None
        elif word == 'defined':
            value = self.is_defined()
        elif self.peek() == '(':
            value = self.call(word)
        else:
            # A macro nobody defined counts as 0; the value of one that is defined is not known.
            value = 0 if defined(word, self.platform) is False else None
        return value

    def is_defined(self) -> int | None:
        """Read `NAME` or `(NAME)` after `defined`."""
        name = self.take()
        if name == '(':
            name = self.take()
            self.take()
        value = defined(name, self.platform)
        return None if value is None else int(value)

    def call(self, name: str) -> int | None:
        """Read `__has_include(<header>)` and other calls."""
        depth, argument = 0, ''
        while self.peek():
            part = self.take()
            depth += (part == '(') - (part == ')')
            if not depth:
                break
            argument += part
        if name in {'__has_builtin', '__has_attribute'} and self.platform not in GNU:
            return 0
        header = argument.removeprefix('(').strip('<>"')
        if name == '__has_include' and PLATFORM_HEADER.fullmatch(header):
            return None if self.platform in header_platforms(header) else 0
        return None


def header_platforms(header: str) -> frozenset[Platform]:
    """Return the platforms that have a platform header."""
    for pattern, platforms in HEADER_PLATFORMS:
        if pattern.fullmatch(header):
            return platforms
    return POSIX


class Branch:
    """An open condition: the platforms outside it, and what each of its branches took of them."""

    def __init__(self, outside: frozenset[Platform], left: frozenset[Platform]) -> None:
        self.outside = outside
        self.left = left
        self.sure: frozenset[Platform] = frozenset()
        self.refused: frozenset[Platform] = frozenset()

    def enter(self, condition: str) -> frozenset[Platform]:
        """Return the platforms that can take the next branch."""
        held = {platform: Condition(condition, platform).truth() for platform in self.left}
        self.sure = frozenset(platform for platform in self.left if held[platform])
        here = frozenset(platform for platform in self.left if held[platform] is not False)
        self.left -= self.sure
        return here


def without_comments(line: str) -> str:
    """Return a line with its comments blanked and its literals kept."""
    return TOKEN.sub(
        lambda m: m.group() if m.group().startswith(('"', "'")) or m['raw'] else blank(m.group()),
        line,
    )


def condition(word: str, text: str, following: list[str]) -> str:
    """Return a directive's condition as `#if` would spell it, its continued lines joined."""
    if word == 'else':
        return '1'
    if word.endswith('def'):
        return f'{"!" if "n" in word else ""}defined({[*text.split(), ""][0]})'
    for line in following:
        if not text.rstrip().endswith('\\'):
            break
        text = text.rstrip()[:-1] + ' ' + line
    return text


def compiled_on(path: str, code: str, source: str = '') -> list[frozenset[Platform]]:
    """For each line, the platforms that can compile it, by the file's name and its branches.

    The source, when given, supplies the header names that the code has blanked.
    """
    here = PLATFORMS
    if path.endswith('.mm'):
        here = on('mac')
    elif names := PLATFORM_FILE.findall(path):
        here = FILE_PLATFORMS[names[-1]]
    stack: list[Branch] = []
    result: list[frozenset[Platform]] = []
    lines = code.split('\n')
    written = source.split('\n') if source else lines
    for number, line in enumerate(lines):
        match = CONDITION.match(line)
        if match and '__has_include' in line:
            match = CONDITION.match(without_comments(written[number]))
        if match:
            word = match[1]
            if word.startswith('if'):
                stack.append(Branch(here, here))
            if word == 'endif':
                here = stack[-1].outside - stack.pop().refused if stack else here
            elif stack:
                here = stack[-1].enter(condition(word, match[2], lines[number + 1 :]))
        elif stack and ERROR.match(line):
            stack[-1].refused |= stack[-1].sure
        result.append(here)
    return result


# Offset, kind, construct, and the platforms that have it (None: no branch allows it).
Finding = tuple[int, str, str, frozenset[Platform] | None]


def construct_platforms(kind: str, construct: str) -> frozenset[Platform] | None:
    """Return the platforms that have a construct, None when no branch allows it."""
    if kind in {'math-macro', 'computed-constant'}:
        return None
    if kind == 'platform-function':
        return on('linux', 'web') if re.match(r'\W*(?:sincos|exp10)\b', construct) else POSIX
    if re.match(r'__declspec|__forceinline|__fastcall|__int64', construct):
        return on('windows')
    if re.match(r'__float128|_Float', construct):
        return on('linux')
    if re.match(r'__asm\b|__inline\b|__restrict\b', construct):
        return PLATFORMS
    return GNU


def is_constant(match: re.Match[str]) -> bool:
    """Tell whether a number's digits are those of a standard constant, cut or rounded."""
    mantissa = match['mantissa'].replace("'", '')
    if mantissa.count('.') > 1:
        return False
    exponent = int((match['exponent'] or 'e0')[1:])
    value = float(mantissa) * 10.0**exponent
    digits = mantissa.replace('.', '').lstrip('0')
    places = len(mantissa.partition('.')[2])
    unit = max(10.0 ** (exponent - places), 4e-16 * value)
    return len(digits) >= SHORTEST and any(abs(value - constant) < unit for constant in CONSTANTS)


def constant_findings(code: str) -> Iterator[Finding]:
    """Yield the standard constants typed as digits or computed."""
    for match in DIGITS.finditer(code):
        if is_constant(match):
            yield match.start(), 'computed-constant', match.group(), None
    for match in ARGUMENT.finditer(code):
        value = float(match['number'].replace("'", '')) * (-1 if match['minus'] else 1)
        name = ARGUMENTS.get(value)
        if match['zero'] is not None:
            name = 'pair' if value < 0 and not float(match['zero'].replace("'", '')) else None
        if name is None:
            continue
        before = COMPUTED[name].search(code[max(0, match.start() - 40) : match.start()])
        if before:
            yield match.start(), 'computed-constant', before.group() + match.group(), None


def code_findings(code: str) -> Iterator[Finding]:
    """Yield the code's own findings."""
    for pattern, kind, needles in PATTERNS:
        if any(needle in code for needle in needles):
            for match in pattern.finditer(code):
                yield match.start(), kind, match.group(), construct_platforms(kind, match.group())
    for match in BRACED.finditer(code):
        text = code[max(0, match.start() - 200) : match.start()].rstrip()
        if not CALL_BEFORE.search(text) or KEYWORD_BEFORE.search(text):
            yield match.start(), 'compiler-extension', match.group(), GNU


def block_from(code: str, start: int) -> str:
    """Return the code from an offset to the end of the block it stands in."""
    depth = 0
    for match in re.finditer(r'[{}]', code[start:]):
        depth += 1 if match.group() == '{' else -1
        if depth < 0:
            return code[start : start + match.start()]
    return code[start:]


def locale_findings(path: str, source: str, code: str) -> Iterator[Finding]:
    """Yield the library calls whose text follows the host program's locale."""
    if not LIBRARY.match(path):
        return
    for match in LOCALE_CALL.finditer(code):
        yield match.start(), 'process-locale', match.group(), None
    for call, conversion in ((PRINTF, REAL_CONVERSION), (STRFTIME, NAME_CONVERSION)):
        for match in call.finditer(code):
            end = code.find(';', match.end())
            text = source[match.end() : end if end >= 0 else len(source)].replace('%%', '')
            if conversion.search(text):
                yield match.start(), 'process-locale', match.group(), None
    for match in DATE_READ.finditer(code):
        if not re.search(rf'\b{match[1]}\s*\.\s*imbue\s*\(', code[: match.start()]):
            yield match.start(), 'process-locale', match.group(), None
    for match in WRITTEN_STREAM.finditer(code):
        name = match[1]
        # A member is imbued where the class is made; a stream that only takes a file's bytes
        # needs none.
        reach = code if name.endswith('_') else block_from(code, match.end())
        if not re.search(rf'\b{name}\s*(?:\.\s*imbue\s*\(|<<\s*\w+\.rdbuf\s*\()', reach):
            yield match.start(), 'process-locale', match.group(), None


def header_findings(source: str, code: str) -> Iterator[Finding]:
    """Yield the platform headers included, leaving out those in a comment or a raw string."""
    for match in INCLUDE.finditer(source):
        header = match.group(1)
        if code[match.start()] != '#':
            continue
        if header.startswith(('bits/', 'ext/')):
            yield match.start(), 'platform-header', header, None
        elif PLATFORM_HEADER.fullmatch(header):
            yield match.start(), 'platform-header', header, header_platforms(header)


def windows_name_findings(
    source: str, code: str, compiled: list[frozenset[Platform]]
) -> Iterator[Finding]:
    """Yield the names a Windows header replaces where they stand.

    The includes, the #undefs and the uses are followed in the order of the file, for each Windows
    compiler by itself, so one in a branch a compiler skips does not count for it.
    """
    headers = {
        match.start(): match[1]
        for match in INCLUDE.finditer(source)
        if code[match.start()] == '#' and WINDOWS_HEADER.fullmatch(match[1])
    }
    if not headers:
        return
    # What each compiler has taken from the names since the header; none before it.
    taken: dict[Platform, set[str]] = {}
    offset = 0
    for line, platforms in zip(code.split('\n'), compiled, strict=True):
        here = platforms & on('windows')
        start = offset + len(line) - len(line.lstrip())
        if header := headers.get(start):
            for platform in here:
                names = taken.setdefault(platform, set())
                if header.endswith('windows_sdk.hpp'):
                    names.add('ERROR')  # that header takes it away again
        elif undefined := UNDEFINED.match(line):
            for platform in here & taken.keys():
                taken[platform].add(undefined[1])
        elif not line.lstrip().startswith('#'):
            for match in WINDOWS_NAME.finditer(line):
                if any(match.group() not in taken[platform] for platform in here & taken.keys()):
                    allowed = None if match['plain'] else on('windows')
                    yield offset + match.start(), 'windows-name', match.group(), allowed
        offset += len(line) + 1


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
                yield offset + match.start(), 'string-escape', match.group(), None


def scan(path: str, source: str) -> list[tuple[int, str, str]]:
    """Return one file's findings: line number, kind and the construct found."""
    code, literals = split(source)
    compiled = compiled_on(path, code, source)
    found: set[tuple[int, str, str]] = set()
    for findings in (
        code_findings(code),
        constant_findings(code),
        header_findings(source, code),
        locale_findings(path, source, code),
        windows_name_findings(source, code, compiled),
        escape_findings(source, literals),
    ):
        for offset, kind, construct, platforms in findings:
            line = source.count('\n', 0, offset) + 1
            here = compiled[line - 1]
            if platforms is None or here == PLATFORMS or not here <= platforms:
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
