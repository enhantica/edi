# SPDX-License-Identifier: BSD-3-Clause
"""Prove the local plan tracks workflow commands and reaches selected failures."""

import sys
from pathlib import Path

import pytest
import yaml

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / 'tools' / 'ci'))
import pr_preflight
from pr_syntax import clang

JOBS = yaml.safe_load(pr_preflight.WORKFLOW.read_text(encoding='utf-8'))['jobs']


def test_app_checks_track_workflow_commands():
    checks = pr_preflight.app_checks(JOBS, 4)
    assert sum(check.name.startswith('clang-tidy') for check in checks) == 4
    assert sum(check.name.startswith('cppcheck') for check in checks) == 4
    assert any(check.name == pr_preflight.REPLAY for check in checks)
    assert any(check.name == 'qmlformat changes nothing' for check in checks)
    assert any('bundled fonts' in check.name for check in checks)
    with pytest.raises(ValueError, match='no unambiguous shell command'):
        pr_preflight.from_ci(JOBS, 'test-linux', 'required step renamed by mistake')


def test_failed_check_keeps_independent_checks_running(tmp_path):
    caught = tmp_path / 'ran'
    check = pr_preflight.Check
    groups = {
        'offline': [
            check('planted failure', 'exit 1'),
            check('independent check', 'printf reached > "$MARKER"', {'MARKER': str(caught)}),
        ],
        'native build': [check('planted build failure', 'exit 2')],
        'native checks': [
            check('blocked check', 'printf unexpected > "$MARKER"', {'MARKER': str(caught)})
        ],
    }
    assert pr_preflight.execute(groups, 'base') == 1
    assert caught.read_text(encoding='utf-8') == 'reached'


def test_clang_preserves_defines_and_removes_compiler_outputs():
    assert clang(
        'ccache c++ -DVALUE=2 -I"includes folder" -MD -MF obj.d -o obj.o -c unit.cpp',
        '/env/bin/clang-22',
        cxx=True,
    ) == [
        '/env/bin/clang-22',
        '--driver-mode=g++',
        '-fsyntax-only',
        '-Wno-unknown-warning-option',
        '-DVALUE=2',
        '-Iincludes folder',
        'unit.cpp',
    ]
