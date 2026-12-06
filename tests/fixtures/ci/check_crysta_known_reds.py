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
    tests = tmp_path / 'tests'
    tests.mkdir()
    (tests / 'test_sample.py').write_text(
        'def test_known():\n    assert False\n\ndef test_new():\n    assert False\n',
        encoding='utf-8',
    )
    (tests / 'test-groups.json').write_text(
        json.dumps({'groups': {'nightly': {'whole_tiers': ['tests']}}}), encoding='utf-8'
    )
    plugins = tmp_path / 'plugins'
    plugins.mkdir()
    for name in ('crysta_pytest.py', 'known_reds.py'):
        shutil.copyfile(CI / name, plugins / name)
    (plugins / 'crysta-known-reds.toml').write_text(
        f'[[test]]\nnodeid="{KNOWN}"\nowner="slot B"\nreason="Earlier failure"\n'
        'expires=2099-12-13\nplatforms=["Linux"]\n',
        encoding='utf-8',
    )
    record = tmp_path / 'pytest.jsonl'
    target = f'tests/test_sample.py::{select}' if select else 'tests/test_sample.py'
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
    assert completed.returncode == status, completed.stdout + completed.stderr
    rows = {
        row['nodeid']: row['outcome'] for row in map(json.loads, record.read_text().splitlines())
    }
    assert rows[KNOWN] == ('known-red' if known else 'failed')
    assert (f'pytest: KNOWN RED {KNOWN}' in completed.stdout) is known
    assert (f'FAILED {KNOWN}' in completed.stdout) is not known
    if not select:
        assert rows[NEW] == 'failed'
        assert f'pytest: FAILED {NEW}' in completed.stdout
