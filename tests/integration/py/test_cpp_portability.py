# SPDX-License-Identifier: BSD-3-Clause
"""Check the C++ portability policy through the command used by CI."""

import shutil
import subprocess
import sys
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[3]
LINTER = ROOT / 'tools/checks/cpp_portability.py'

# The banned macro family is documented by Microsoft; the replacements follow [math.constants].
# https://learn.microsoft.com/en-us/cpp/c-runtime-library/math-constants
# https://eel.is/c++draft/math.constants
# For GNU extensions and conditional escape sequences, see the GCC and Clang language manuals.
LINT_PAIRS = (
    (
        'pi-macro',
        'src/value.cpp',
        '#include <cmath>\ndouble f() { return M_PI; }',
        '#include <numbers>\ndouble f() { return std::numbers::pi; }',
    ),
    (
        'other-macros',
        'src/value.cpp',
        '#include <cmath>\ndouble f() { return M_E + M_SQRT2; }',
        '#include <numbers>\ndouble f() { return std::numbers::e + std::numbers::sqrt2; }',
    ),
    (
        'computed-acos',
        'src/value.hpp',
        '#include <cmath>\ninline double f() { return std::acos( -1.0 ); }',
        '#include <numbers>\ninline double f() { return std::numbers::pi; }',
    ),
    (
        'computed-atan',
        'src/value.hpp',
        '#include <cmath>\ninline double f() { return 4.0 * std::atan(1); }',
        '#include <numbers>\ninline double f() { return std::numbers::pi; }',
    ),
    (
        'gnu-builtin',
        'tests/unit/cpp/value.cpp',
        'int f(unsigned n) { return __builtin_popcount(n); }',
        '#include <bit>\nint f(unsigned n) { return std::popcount(n); }',
    ),
    (
        'gnu-extension',
        'tools/value.cc',
        '__extension__ int f() { return ({ 9; }); }',
        'int f() { return 9; }',
    ),
    (
        'conditional-escape',
        'tools/value.cpp',
        r"char f() { return '\e'; }",
        r"char f() { return '\x1b'; }",
    ),
    ('platform-header', 'src/value.cpp', '#include <unistd.h>', '#include <filesystem>'),
)


@pytest.fixture
def checkout(tmp_path):
    git = shutil.which('git')
    assert git is not None, 'The portability lint must be tested in a real Git checkout'
    subprocess.run(
        [git, 'init', '--quiet', str(tmp_path)], check=True, capture_output=True, timeout=5
    )
    return tmp_path


def stage_source(checkout, relative, source):
    git = shutil.which('git')
    assert git is not None, 'The portability lint scans files tracked by Git'
    path = checkout / relative
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(source + '\n', encoding='utf-8')
    subprocess.run(
        [git, '-C', str(checkout), 'add', '--', relative],
        check=True,
        capture_output=True,
        timeout=5,
    )


def lint(root):
    assert LINTER.is_file(), 'The enforcing C++ portability lint command must be available'
    return subprocess.run(
        [sys.executable, str(LINTER), '--root', str(root)],
        cwd=root,
        text=True,
        capture_output=True,
        check=False,
        timeout=5,
    )


@pytest.mark.parametrize(
    ('kind', 'relative', 'source', 'replacement'), LINT_PAIRS, ids=[pair[0] for pair in LINT_PAIRS]
)
def test_lint_rejects_seed_and_accepts_standard_spelling(
    checkout, kind, relative, source, replacement
):
    stage_source(checkout, relative, replacement)
    accepted = lint(checkout)
    assert accepted.returncode == 0, (
        f'C++ portability lint must accept the standard spelling for {kind}: '
        + accepted.stdout
        + accepted.stderr
    )

    stage_source(checkout, relative, source)
    rejected = lint(checkout)
    assert rejected.returncode == 1, (
        f'C++ portability lint must report the seeded {kind} as a policy violation: '
        + rejected.stdout
        + rejected.stderr
    )
    assert relative in (rejected.stdout + rejected.stderr).replace('\\', '/'), (
        f'C++ portability lint must identify the offending file for {kind}'
    )


def test_lint_distinguishes_source_from_comments_and_string_text(checkout):
    stage_source(
        checkout,
        'src/report.cpp',
        r"""
// M_PI or std::acos(-1.0) is an example of the retired spelling.
#include <numbers>
constexpr auto description = "M_PI, __builtin_popcount, and \\e";
constexpr auto example = R"(#include <unistd.h>)";
constexpr auto value = std::numbers::pi;
""",
    )
    result = lint(checkout)
    assert result.returncode == 0, (
        'C++ portability lint must inspect code without rejecting examples in prose and text: '
        + result.stdout
        + result.stderr
    )


def test_lint_allowlist_applies_to_one_reviewed_site(checkout):
    relative = 'src/existing.cpp'
    allowlist = 'tools/checks/cpp_portability_allowlist.txt'
    stage_source(checkout, relative, 'double f() { return M_PI; }')
    stage_source(checkout, allowlist, f'{relative}:1: platform-function: Native interface')
    mismatched = lint(checkout)
    assert mismatched.returncode == 1, (
        'The allowlist must leave a violation visible when the listed kind differs'
    )
    assert 'existing.cpp:1: math-macro:' in mismatched.stdout + mismatched.stderr, (
        'An entry for another rule must leave the original diagnostic visible'
    )
    stage_source(checkout, allowlist, f'{relative}:1: math-macro: System header compatibility')

    accepted = lint(checkout)
    assert accepted.returncode == 0, (
        'C++ portability lint must accept the specifically listed file and line: '
        + accepted.stdout
        + accepted.stderr
    )

    stage_source(checkout, relative, 'double f() { return M_PI; }\ndouble g() { return M_PI; }')
    rejected = lint(checkout)
    assert rejected.returncode == 1, (
        'An allowlist entry must leave a new violation in the same file visible: '
        + rejected.stdout
        + rejected.stderr
    )
    assert 'existing.cpp:2' in rejected.stdout + rejected.stderr, (
        'The reported source location must identify the newly added violation'
    )
