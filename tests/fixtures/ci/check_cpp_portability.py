# SPDX-License-Identifier: BSD-3-Clause
"""The C++ portability lint on seeded code: platform branches, constants and header probes."""

from __future__ import annotations

import sys
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / 'tools/checks'))
from cpp_portability import scan  # noqa: E402 - the lint under test

REFUSED = {
    'POSIX header in the Windows branch': '#ifdef _WIN32\n#include <unistd.h>\n#else\n#endif\n',
    'POSIX header in an elif for Windows': (
        '#if defined(__linux__)\n#elif defined(_WIN32)\n#include <unistd.h>\n#endif\n'
    ),
    'unknown macro after a platform': (
        '#if defined(__linux__)\n#elif defined(FOO)\n#include <unistd.h>\n#endif\n'
    ),
    'GCC builtin in the else of Apple': (
        '#ifdef __APPLE__\n#else\nint a = __builtin_popcount(3);\n#endif\n'
    ),
    'unrelated condition': '#ifdef FOO\n#include <unistd.h>\n#endif\n',
    'continued condition': (
        '#if defined(_WIN32) || \\\n  defined(_MSC_VER)\n#include <unistd.h>\n#endif\n'
    ),
    'Euler constant': 'double a = 0.5772156649;\n',
    'pi with an exponent': 'double a = 314159.265e-5;\n',
    'degree factor': 'double a = 1.74532925e-2;\n',
    'acos of -1': 'double a = std::acos(-1e0);\n',
    'atan2 of 0, -1': 'double a = atan2(0., -1e0);\n',
    'pi with separators': "double a = 3.141'592'65;\n",
    'square root of 3': 'double a = std::sqrt(3.0);\n',
    'digits of the square root of 3': 'double a = 1.7320508;\n',
    'golden ratio': 'double a = 1.6180339887;\n',
    'builtin under a quoted Windows probe': (
        '#if __has_include("windows.h")\nint a = __builtin_popcount(3);\n#endif\n'
    ),
    'variable a Windows header replaces': (
        '#ifdef _WIN32\n#include "../core/src/windows_sdk.hpp"\n#endif\n'
        'for (int small : {1, 2}) use(small);\n'
    ),
    'the name taken away only after its use': (
        '#ifdef _WIN32\n#include <windows.h>\n#endif\nint small = 1;\n#undef small\n'
    ),
    'the name taken away in the other branch': (
        '#ifdef _WIN32\n#include <windows.h>\n#else\n#undef small\n#endif\nint small = 1;\n'
    ),
    'ERROR before the header that takes it away': (
        '#ifdef _WIN32\n#include <windows.h>\n#endif\nenum class Fit { ERROR };\n'
        '#include "windows_sdk.hpp"\n'
    ),
    'capital name a Windows header replaces': (
        '#ifdef _WIN32\n#include <windows.h>\n#endif\nenum class Change { DELETE };\n'
    ),
}
ACCEPTED = {
    'the name without a Windows header': 'double near = 1.0; bool small = near < 2.0;\n',
    'the name before the header': (
        'int small = 1;\n#ifdef _WIN32\n#include <windows.h>\n#endif\n'
    ),
    'the name after a header that is switched off': (
        '#if 0\n#include <windows.h>\n#endif\nint near = 0;\n'
    ),
    'a test of the name': (
        '#ifdef _WIN32\n#include <windows.h>\n#ifdef near\n#undef near\n#endif\n#endif\n'
        'int near = 0;\n'
    ),
    'ERROR after the header that takes it away': (
        '#include "windows_sdk.hpp"\nenum class Fit { ERROR };\n'
    ),
    'the name in a branch without Windows': (
        '#ifdef _WIN32\n#include <windows.h>\n#else\nint small = 1;\n#endif\n'
    ),
    'the name taken away after the header': (
        '#ifdef _WIN32\n#include <windows.h>\n#undef small\n#endif\nint small = 1;\n'
    ),
    'access right in the Windows branch': (
        '#ifdef _WIN32\n#include <windows.h>\nDWORD right = DELETE;\n#endif\n'
    ),
    'the name in a comment or a text': (
        '#ifdef _WIN32\n#include <windows.h>\n#endif\nauto a = "small";  // a small one\n'
    ),
    'POSIX header in the else of Windows': (
        '#ifdef _WIN32\n#include <windows.h>\n#else\n#include <unistd.h>\n#endif\n'
    ),
    'POSIX header in Linux and Apple branches': (
        '#if defined(__linux__)\n#include <unistd.h>\n#elif defined(__APPLE__)\n'
        '#include <unistd.h>\n#endif\n'
    ),
    'builtin outside MSVC': (
        '#if defined(_MSC_VER) && !defined(__clang__)\n#else\nint a = __builtin_popcount(3);\n'
        '#endif\n'
    ),
    'numbers near a constant': 'double a = 3.15, b = 0.5773, c = 1e10, d = std::log(3.0);\n',
    'angle probe': '#if __has_include(<unistd.h>)\n#include <unistd.h>\n#endif\n',
    'quoted probe': '#if __has_include("unistd.h")\n#include <unistd.h>\n#endif\n',
    'quoted probe and a comment': (
        '#if __has_include("unistd.h")  // the probe\n#include <unistd.h>\n#endif\n'
    ),
    'angle probe and a comment': (
        '#if __has_include(<unistd.h>) /* the probe */\n#include <unistd.h>\n#endif\n'
    ),
    'GCC version test': '#if __GNUC__ >= 14\n__attribute__((cold)) void f();\n#endif\n',
}


@pytest.mark.parametrize('source', REFUSED.values(), ids=REFUSED)
def test_refused(source):
    assert scan('src/a.cpp', source)


@pytest.mark.parametrize('source', ACCEPTED.values(), ids=ACCEPTED)
def test_accepted(source):
    assert scan('src/a.cpp', source) == []


def test_platform_file_names_and_error():
    assert scan('src/x_windows.cpp', '#include <unistd.h>\n')
    assert scan('src/x_posix.cpp', '#include <unistd.h>\n') == []
    assert scan('src/x_avx2.cpp', '__attribute__((cold)) void f();\n')
    refused = '#if defined(_MSC_VER)\n#error "no"\n#endif\n__attribute__((cold)) void f();\n'
    assert scan('src/x_avx2.cpp', refused) == []
