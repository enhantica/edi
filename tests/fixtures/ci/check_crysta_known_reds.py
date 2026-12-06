# SPDX-License-Identifier: BSD-3-Clause
"""Prove the Crysta registry preserves pytest execution and new failures."""

import json
import os
import shutil
import subprocess
import sys
from pathlib import Path

import pytest

CI = Path(__file__).resolve().parents[3] / 'tools/ci'
KNOWN = 'tests/test_sample.py::test_known'
NEW = 'tests/test_sample.py::test_new'


def run_checks(
    tmp_path, source, target, *, platform='Linux', workflow='Tests', setup_error=None, node=KNOWN
):
    tests = tmp_path / 'tests'
    tests.mkdir()
    (tests / 'test_sample.py').write_text(source, encoding='utf-8')
    (tests / 'test-groups.json').write_text(
        json.dumps({'groups': {'nightly': {'whole_tiers': ['tests']}}}), encoding='utf-8'
    )
    plugins = tmp_path / 'plugins'
    plugins.mkdir()
    for name in ('crysta_pytest.py', 'known_reds.py'):
        shutil.copyfile(CI / name, plugins / name)
    (plugins / 'crysta-known-reds.toml').write_text(
        f'[[test]]\nnodeid="{node}"\nowner="slot B"\nreason="Earlier failure"\n'
        'expires=2099-12-13\nplatforms=["Linux"]\n'
        + (f'setup_error="{setup_error}"\n' if setup_error else ''),
        encoding='utf-8',
    )
    record = tmp_path / 'pytest.jsonl'
    command = [
        sys.executable,
        str(CI / 'crysta_findings.py'),
        'run',
        'pytest',
        str(record),
        '--',
        sys.executable,
        '-m',
        'coverage',
        'run',
        '-m',
        'pytest',
        '-q',
        '-c',
        os.devnull,
        '--noconftest',
        '--rootdir',
        str(tmp_path),
        '-p',
        'crysta_pytest',
        target,
    ]
    completed = subprocess.run(
        command,
        cwd=tmp_path,
        env={
            **os.environ,
            'PYTHONPATH': str(plugins),
            'PYTEST_DISABLE_PLUGIN_AUTOLOAD': '1',
            'PYTEST_PLUGINS': '',
            'RUNNER_OS': platform,
            'CRYSTA_PYTEST_GROUP': 'nightly',
            'GITHUB_WORKFLOW': workflow,
            'CRYSTA_PYTEST_RECORD': str(record),
            'COVERAGE_FILE': str(tmp_path / 'coverage.data'),
            'RUNNER_TEMP': str(tmp_path),
            'GITHUB_STEP_SUMMARY': str(tmp_path / 'summary'),
        },
        check=False,
        text=True,
        capture_output=True,
        timeout=15,
    )
    assert (tmp_path / 'coverage.data').is_file()
    rows = {
        (row['nodeid'], row['when']): row['outcome']
        for row in map(json.loads, record.read_text().splitlines())
    }
    return completed, rows


@pytest.mark.parametrize(
    ('platform', 'workflow', 'select', 'status', 'known'),
    [
        ('Linux', 'Tests', 'test_known', 0, True),
        ('Linux', 'Tests', '', 1, True),
        ('Linux', 'crysta diagnostic', 'test_known', 1, False),
        ('macOS', 'Tests', 'test_known', 1, False),
    ],
)
def test_crysta_records_known_calls_without_hiding_new_reds(
    tmp_path, platform, workflow, select, status, known
):
    target = f'tests/test_sample.py::{select}' if select else 'tests/test_sample.py'
    completed, rows = run_checks(
        tmp_path,
        'def test_known():\n    assert False\n\ndef test_new():\n    assert False\n',
        target,
        platform=platform,
        workflow=workflow,
    )
    assert completed.returncode == status, completed.stdout + completed.stderr
    assert rows[KNOWN, 'call'] == ('known-red' if known else 'failed')
    assert (f'pytest: KNOWN RED {KNOWN}' in completed.stdout) is known
    assert (f'FAILED {KNOWN}' in completed.stdout) is not known
    if not select:
        assert rows[NEW, 'call'] == 'failed'
        assert f'pytest: FAILED {NEW}' in completed.stdout


@pytest.mark.parametrize(
    ('phase', 'exception', 'other_body', 'status', 'known'),
    [
        ('setup', 'AssertionError', 'pass', 0, True),
        ('setup', 'AssertionError', 'assert False', 1, True),
        ('setup', 'AssertionError', None, 1, True),
        ('setup', 'ValueError', 'pass', 1, False),
        ('call', 'AssertionError', 'pass', 1, False),
        ('teardown', 'AssertionError', 'pass', 1, False),
    ],
)
def test_crysta_matches_known_setup_exception_only(
    tmp_path, phase, exception, other_body, status, known
):
    failure = f'raise {exception}'
    source = (
        'import pytest\n'
        '@pytest.fixture\n'
        'def dependency():\n'
        f'    {failure if phase == "setup" else "yield"}\n'
        f'    {failure if phase == "teardown" else "pass"}\n'
        'def test_known(dependency):\n'
        f'    {failure if phase == "call" else "pass"}\n'
    )
    if other_body:
        source += f'def test_new():\n    {other_body}\n'
    completed, rows = run_checks(
        tmp_path, source, 'tests/test_sample.py', setup_error='AssertionError'
    )
    assert completed.returncode == status, completed.stdout + completed.stderr
    assert rows[KNOWN, phase] == ('known-red' if known else 'failed')
    assert (f'pytest: KNOWN RED {KNOWN}' in completed.stdout) is known
    assert (f'pytest: FAILED {KNOWN}' in completed.stdout) is not known
    if phase == 'setup':
        assert (KNOWN, 'call') not in rows
    if known:
        assert '1 known-red in setup' in completed.stdout
    if other_body == 'assert False':
        assert rows[NEW, 'call'] == 'failed'
        assert f'pytest: FAILED {NEW}' in completed.stdout
        assert f'ERROR {KNOWN}' not in completed.stdout


def test_crysta_setup_registry_keeps_unlisted_parameters_red(tmp_path):
    source = (
        'import pytest\n'
        '@pytest.fixture(params=["registered", "new"])\n'
        'def dependency(request):\n'
        '    raise AssertionError\n'
        'def test_known(dependency):\n'
        '    pass\n'
        'def test_healthy():\n'
        '    pass\n'
    )
    registered = f'{KNOWN}[registered]'
    new = f'{KNOWN}[new]'
    completed, rows = run_checks(
        tmp_path, source, 'tests/test_sample.py', setup_error='AssertionError', node=registered
    )
    assert completed.returncode == 1, completed.stdout + completed.stderr
    assert rows[registered, 'setup'] == 'known-red'
    assert rows[new, 'setup'] == 'failed'
    assert f'pytest: FAILED {new}' in completed.stdout
