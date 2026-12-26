# SPDX-License-Identifier: BSD-3-Clause
"""Compile independent C++20 controls and the public constants on the current toolchain."""

import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[3]
MSVC = os.name == 'nt'


def test_repository_passes_portability_lint():
    linter = ROOT / 'tools/checks/cpp_portability.py'
    result = subprocess.run(
        [sys.executable, str(linter), '--root', str(ROOT)],
        cwd=ROOT,
        text=True,
        capture_output=True,
        check=False,
        timeout=15,
    )
    assert result.returncode == 0, (
        'The C++ inventory must be clear of violations caught by the enforcing lint: '
        + result.stdout
        + result.stderr
    )


# [expr.cond], [dcl.init.list], [array.overview] and [vector.overview].
# The deleted-copy diagnostic is also documented by Microsoft as C2280.
# https://learn.microsoft.com/en-us/cpp/error-messages/compiler-errors-1/compiler-error-c2280
COMPILER_PAIRS = (
    (
        'gnu-statement-expression',
        'int f() { return ({ 9; }); }',
        'int f() { return 9; }',
    ),
    (
        'iterator-is-an-object',
        """
#include <vector>
int f() { std::vector<int> v{9}; const auto* i = v.begin(); return *i; }
""",
        """
#include <vector>
int f() { std::vector<int> v{9}; const auto i = v.begin(); return *i; }
""",
    ),
    (
        'deleted-copy',
        """
struct Value { Value() = default; Value(const Value&) = delete; };
void f(bool choose) { Value a, b; [[maybe_unused]] Value c = choose ? a : b; }
""",
        """
struct Value { Value() = default; Value(const Value&) = delete; };
void f(bool choose) { Value a, b; [[maybe_unused]] const Value& c = choose ? a : b; }
""",
    ),
    (
        'conditional-escape',
        r"char f() { return '\e'; }",
        r"char f() { return '\x1b'; }",
    ),
    (
        'list-narrowing',
        'int f() { return int{2.25}; }',
        'int f() { return static_cast<int>(2.25); }',
    ),
)


@pytest.fixture(scope='module')
def compiler():
    command = shutil.which(os.environ.get('CXX', 'cl' if MSVC else 'c++'))
    assert command is not None, 'The portability compiler witnesses require the native C++ driver'
    return command


def compile_source(compiler, tmp_path, source, include=None):
    path = tmp_path / 'case.cpp'
    path.write_text(source + '\n', encoding='utf-8')
    if MSVC:
        options = ['/nologo', '/std:c++20', '/Zc:__cplusplus', '/permissive-', '/WX', '/Zs']
        if include is not None:
            options.append(f'/I{include}')
    else:
        options = ['-std=c++20', '-pedantic-errors', '-fsyntax-only']
        if include is not None:
            options += ['-I', str(include)]
    return subprocess.run(
        [compiler, *options, str(path)],
        cwd=tmp_path,
        text=True,
        capture_output=True,
        check=False,
        timeout=5,
    )


@pytest.mark.parametrize(
    ('kind', 'source', 'replacement'), COMPILER_PAIRS, ids=[pair[0] for pair in COMPILER_PAIRS]
)
def test_strict_cpp20_compiler_distinguishes_seed_from_standard_code(
    compiler, tmp_path, kind, source, replacement
):
    good = compile_source(compiler, tmp_path, replacement)
    assert good.returncode == 0, (
        f'C++20 must compile the standard control for {kind}: ' + good.stdout + good.stderr
    )
    bad = compile_source(compiler, tmp_path, source)
    assert bad.returncode != 0, (
        f'The strict compiler must diagnose {kind} in the seeded translation unit: '
        + bad.stdout
        + bad.stderr
    )
    assert 'case.cpp' in bad.stdout + bad.stderr, (
        f'The diagnostic for {kind} must identify the seeded translation unit'
    )


@pytest.mark.skipif(sys.platform != 'linux', reason='This control requires GNU C++ on Linux')
def test_gcc_accepts_the_statement_expression_in_gnu_mode(tmp_path):
    # https://gcc.gnu.org/onlinedocs/gcc/Statement-Exprs.html
    compiler = shutil.which('g++')
    assert compiler is not None, 'The GNU extension control requires GCC'
    seed = tmp_path / 'case.cpp'
    seed.write_text('int f() { return ({ 9; }); }\n', encoding='utf-8')
    result = subprocess.run(
        [compiler, '-std=gnu++20', '-fsyntax-only', str(seed)],
        cwd=tmp_path,
        text=True,
        capture_output=True,
        check=False,
        timeout=5,
    )
    assert result.returncode == 0, (
        'The GNU-mode GCC baseline must accept the seed that a strict toolchain rejects: '
        + result.stdout
        + result.stderr
    )


def test_microsoft_cpp20_uses_the_standard_pi_constant(compiler, tmp_path):
    control = compile_source(
        compiler,
        tmp_path,
        '#include <numbers>\nconstexpr auto circumference = 7.0 * std::numbers::pi;',
    )
    assert control.returncode == 0, (
        'The C++20 compiler must accept std::numbers through its real standard library: '
        + control.stdout
        + control.stderr
    )
    if MSVC:
        seed = compile_source(
            compiler,
            tmp_path,
            '#include <cmath>\nconstexpr auto circumference = 7.0 * M_PI;',
        )
        assert seed.returncode != 0, 'A default Microsoft C++20 compile must reject M_PI'
        assert 'M_PI' in seed.stdout + seed.stderr, (
            'The Microsoft compiler must diagnose the undeclared math macro'
        )


def test_root_build_requires_cpp20():
    cmake = (ROOT / 'CMakeLists.txt').read_text(encoding='utf-8')
    assert re.findall(r'(?im)^\s*set\(\s*CMAKE_CXX_STANDARD\s+(\d+)\b', cmake) == ['20'], (
        'Every platform must inherit one C++20 default from the top-level CMake project'
    )
    assert re.search(r'(?im)^\s*set\(\s*CMAKE_CXX_STANDARD_REQUIRED\s+ON\s*\)', cmake), (
        'CMake must refuse a toolchain that cannot provide the requested C++ standard'
    )


def test_public_constants_keep_the_standard_values(compiler, tmp_path):
    result = compile_source(
        compiler,
        tmp_path,
        """
#include <edi/constants.hpp>
#include <numbers>

static_assert(__cplusplus >= 202002L, "edi public headers use C++20");
static_assert(edi::kPi == std::numbers::pi, "Pi uses the C++ standard value");
static_assert(37.0 * edi::kRadiansPerDegree == 37.0 * (std::numbers::pi / 180.0),
              "A non-identity angle converts to radians");
static_assert(0.625 * edi::kDegreesPerRadian == 0.625 * (180.0 / std::numbers::pi),
              "A non-identity angle converts to degrees");
""",
        ROOT / 'core/include',
    )
    assert result.returncode == 0, (
        'edi public constants must match std::numbers and the degree/radian convention: '
        + result.stdout
        + result.stderr
    )
