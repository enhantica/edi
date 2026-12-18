# SPDX-License-Identifier: BSD-3-Clause
"""Prove the Crysta registry preserves pytest execution and new failures."""

import json
import os
import shutil
import subprocess
import sys
from pathlib import Path

import pytest
from coverage import CoverageData

CI = Path(__file__).resolve().parents[3] / 'tools/ci'
KNOWN = 'tests/test_sample.py::test_known'
NEW = 'tests/test_sample.py::test_new'


def run_checks(
    tmp_path,
    source,
    *pytest_args,
    runner=('Linux', 'Tests'),
    setup_error=None,
    node=KNOWN,
    expires='2099-12-13',
):
    platform, workflow = runner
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
        f'expires={expires}\nplatforms=["Linux"]\n'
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
        *pytest_args,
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
            'GITHUB_REPOSITORY_OWNER': 'fixture-owner',
            'CRYSTA_SOURCE': 'fixture-source',
        },
        check=False,
        text=True,
        capture_output=True,
        timeout=15,
    )
    lines = record.read_text().splitlines() if record.exists() else []
    rows = {
        (row['nodeid'], row['when']): row['outcome']
        for row in map(json.loads, lines)
        if 'when' in row
    }
    if completed.returncode == 0:
        assert (tmp_path / 'coverage.data').is_file()
        if 'known-red' in rows.values():
            assert (
                'pytest: completed with only registered failures (command exit 1)'
                in completed.stdout
            )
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
        runner=(platform, workflow),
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


def test_crysta_known_only_partial_run_keeps_exit_one(tmp_path):
    completed, rows = run_checks(
        tmp_path,
        'def test_known():\n    assert False\n\ndef test_new():\n    pass\n',
        '-x',
        'tests/test_sample.py',
    )
    assert completed.returncode == 1, completed.stdout + completed.stderr
    assert rows == {(KNOWN, 'call'): 'known-red'}
    assert 'pytest: 0 finding(s)' in completed.stdout
    assert 'pytest: exit 1' in completed.stdout


def test_crysta_expired_entry_fails_before_running(tmp_path):
    completed, rows = run_checks(
        tmp_path,
        'def test_known():\n    assert False\n',
        'tests/test_sample.py',
        expires='2000-01-01',
    )
    assert completed.returncode == 4, completed.stdout + completed.stderr
    assert not rows
    assert 'expiry' in completed.stdout
    assert 'pytest: exit 4' in completed.stdout


@pytest.mark.skipif(sys.platform != 'linux', reason='CI coverage process uses POSIX signal exits')
@pytest.mark.parametrize('when', ['call', 'teardown'])
def test_crysta_known_red_does_not_hide_signal_before_summary(tmp_path, when):
    completed, rows = run_checks(
        tmp_path,
        'import os, resource, signal\n'
        'def crash():\n'
        '    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))\n'
        '    os.kill(os.getpid(), signal.SIGSEGV)\n'
        'def test_known():\n    assert False\n'
        'def test_new(request):\n'
        f'    {"crash()" if when == "call" else "request.addfinalizer(crash)"}\n',
        'tests/test_sample.py',
    )
    assert completed.returncode != 0, completed.stdout + completed.stderr
    assert rows[KNOWN, 'call'] == 'known-red'
    assert rows.get((NEW, 'call')) == ('passed' if when == 'teardown' else None)
    assert 'pytest: 0 finding(s)' in completed.stdout
    assert 'pytest: exit -11' in completed.stdout


@pytest.mark.skipif(sys.platform != 'linux', reason='CI coverage process uses POSIX signal exits')
@pytest.mark.parametrize(
    ('workflow', 'body', 'expected_exit', 'shutdown_called'),
    [
        ('Tests', 'pass', 0, False),
        ('Tests', 'assert False', 1, False),
        ('crysta diagnostic', 'pass', -11, True),
    ],
)
def test_crysta_saves_coverage_before_interpreter_shutdown(
    tmp_path, workflow, body, expected_exit, shutdown_called
):
    source = (
        'import atexit, os, resource, signal\n'
        'from pathlib import Path\n'
        'def crash_at_shutdown():\n'
        '    Path("shutdown-called").touch()\n'
        '    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))\n'
        '    os.kill(os.getpid(), signal.SIGSEGV)\n'
        'class Cleanup:\n'
        '    def pytest_unconfigure(self):\n'
        '        Path("pytest-cleaned-up").touch()\n'
        'def test_new(pytestconfig):\n'
        '    pytestconfig.pluginmanager.register(Cleanup())\n'
        '    os.environ.pop("COVERAGE_RUN", None)\n'
        '    atexit.register(crash_at_shutdown)\n'
        f'    {body}\n'
    )
    completed, rows = run_checks(
        tmp_path, source, 'tests/test_sample.py', runner=('Linux', workflow)
    )
    assert f'pytest: exit {expected_exit}' in completed.stdout, completed.stdout + completed.stderr
    assert (completed.returncode == 0) is (expected_exit == 0)
    assert rows[NEW, 'call'] == ('failed' if body == 'assert False' else 'passed')
    assert (tmp_path / 'pytest-cleaned-up').is_file()
    assert (tmp_path / 'shutdown-called').exists() is shutdown_called
    measured = CoverageData(basename=str(tmp_path / 'coverage.data'))
    measured.read()
    executed_line = source.splitlines().index('    atexit.register(crash_at_shutdown)') + 1
    assert executed_line in measured.lines(str(tmp_path / 'tests/test_sample.py'))


@pytest.mark.skipif(sys.platform != 'linux', reason='CI coverage process uses POSIX signal exits')
@pytest.mark.parametrize(
    ('failed_test', 'delete_data', 'status'),
    [(None, False, 0), ('test_known', False, 0), ('test_new', False, 1), (None, True, -11)],
)
def test_crysta_preserves_pytest_verdict_if_unconfigure_segfaults(
    tmp_path, failed_test, delete_data, status
):
    source = (
        'import os, resource, signal\n'
        'class Cleanup:\n'
        '    def pytest_unconfigure(self):\n'
        + ('        os.unlink(os.environ["COVERAGE_FILE"])\n' if delete_data else '')
        + '        resource.setrlimit(resource.RLIMIT_CORE, (0, 0))\n'
        '        os.kill(os.getpid(), signal.SIGSEGV)\n'
        'def test_known():\n'
        f'    {"assert False" if failed_test == "test_known" else "pass"}\n'
        'def test_new(pytestconfig):\n'
        '    pytestconfig.pluginmanager.register(Cleanup())\n'
        f'    {"assert False" if failed_test == "test_new" else "pass"}\n'
    )
    completed, rows = run_checks(tmp_path, source, 'tests/test_sample.py')
    if status < 0:
        assert completed.returncode != 0
        assert 'pytest: exit -11' in completed.stdout
        assert 'SIGSEGV after saving coverage' not in completed.stdout
        return
    assert completed.returncode == status, completed.stdout + completed.stderr
    pytest_status = int(failed_test is not None)
    assert (
        f'pytest: SIGSEGV after saving coverage; using completed pytest exit {pytest_status}'
        in completed.stdout
    )
    assert rows[KNOWN, 'call'] == ('known-red' if failed_test == 'test_known' else 'passed')
    assert rows[NEW, 'call'] == ('failed' if failed_test == 'test_new' else 'passed')
    measured = CoverageData(basename=str(tmp_path / 'coverage.data'))
    measured.read()
    executed_line = (
        source.splitlines().index('    pytestconfig.pluginmanager.register(Cleanup())') + 1
    )
    assert executed_line in measured.lines(str(tmp_path / 'tests/test_sample.py'))
