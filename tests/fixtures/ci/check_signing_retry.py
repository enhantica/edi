# SPDX-License-Identifier: BSD-3-Clause
"""Signing steps that use Apple's or DigiCert's service are tried again, and only those."""

import subprocess
import sys
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / 'tools' / 'installer'))
import package  # noqa: E402

SIGN = ['codesign', '--force', '--timestamp', '--sign', 'identity', 'edi.app']
STAPLE = ['xcrun', 'stapler', 'staple', 'edi.app']
WINDOWS = ['smctl', 'sign', '--simple', '--input', 'edi.exe']


@pytest.fixture
def attempts(tmp_path, monkeypatch):
    """Run a command whose stand-in fails the given number of times; count runs and pauses."""

    def run(command, failures):
        log = tmp_path / 'runs'
        tool = tmp_path / command[0]
        tool.write_text(
            f'#!/bin/sh\necho "$*" >> "{log}"\n[ "$(wc -l < "{log}")" -gt {failures} ]\n'
        )
        tool.chmod(0o755)
        monkeypatch.setenv('PATH', str(tmp_path), prepend=':')
        pauses, failed = [], False
        try:
            package.run(command, pause=pauses.append)
        except subprocess.CalledProcessError:
            failed = True
        lines = log.read_text().splitlines()
        assert set(lines) == {' '.join(command[1:])}
        return len(lines), pauses, failed

    return run


@pytest.mark.parametrize('command', [SIGN, STAPLE, WINDOWS], ids=['codesign', 'stapler', 'smctl'])
@pytest.mark.parametrize(
    ('failures', 'expected'),
    [
        (0, (1, [], False)),
        (1, (2, [30], False)),
        (2, (3, [30, 90], False)),
        (3, (3, [30, 90], True)),
    ],
)
def test_a_signing_service_gets_two_more_tries(attempts, command, failures, expected):
    assert attempts(command, failures) == expected


@pytest.mark.parametrize(
    'command',
    [
        ['codesign', '--force', '--sign', '-', 'edi.app'],
        ['codesign', '--verify', '--strict', 'edi.app'],
        ['xcrun', 'stapler', 'validate', 'edi.app'],
        ['spctl', '--assess', 'edi.app'],
    ],
    ids=' '.join,
)
def test_a_local_step_fails_at_once(attempts, command):
    assert attempts(command, 1) == (1, [], True)
