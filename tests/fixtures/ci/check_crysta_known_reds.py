# SPDX-License-Identifier: BSD-3-Clause
"""Prove the Crysta registry preserves pytest execution and new failures."""

import json
import os
import shutil
import signal
import subprocess
import sys
from datetime import UTC, datetime, timedelta
from pathlib import Path

import pytest
from coverage import CoverageData

from tests.fixtures.native_process import environment_bash

CI = Path(__file__).resolve().parents[3] / 'tools/ci'
KNOWN = 'tests/test_sample.py::test_known'
NEW = 'tests/test_sample.py::test_new'


def fixture_expiry():
    return (datetime.now(UTC).date() + timedelta(days=7)).isoformat()


def run_checks(
    tmp_path,
    source,
    *pytest_args,
    runner=('Linux', 'Crysta pin'),
    setup_error=None,
    error='AssertionError tests/test_sample.py:2',
    node=KNOWN,
    expires=None,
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
    identity = f'setup_error="{setup_error}"' if setup_error else f'error="{error}"'
    (plugins / 'crysta-known-reds.toml').write_text(
        f'[[test]]\nnodeid="{node}"\nowner="slot B"\nreason="Earlier failure"\n'
        f'expires={expires or fixture_expiry()}\nplatforms=["Linux"]\n'
        f'issue="pending-fixture"\n{identity}\n',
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
        ('Linux', 'Crysta pin', 'test_known', 0, True),
        ('Linux', 'Crysta pin', '', 1, True),
        ('Linux', 'crysta diagnostic', 'test_known', 1, False),
        ('macOS', 'Crysta pin', 'test_known', 1, False),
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
        tmp_path,
        source,
        'tests/test_sample.py',
        setup_error='AssertionError tests/test_sample.py:4',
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
        tmp_path,
        source,
        'tests/test_sample.py',
        setup_error='AssertionError tests/test_sample.py:4',
        node=registered,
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


def test_crysta_expired_entry_excuses_nothing(tmp_path):
    completed, rows = run_checks(
        tmp_path,
        'def test_known():\n    assert False\n',
        'tests/test_sample.py',
        expires='2000-01-01',
    )
    assert completed.returncode == 1, completed.stdout + completed.stderr
    assert rows[KNOWN, 'call'] == 'failed'
    assert 'KNOWN RED' not in completed.stdout
    assert 'pytest: exit 1' in completed.stdout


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
        error='AssertionError tests/test_sample.py:6',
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
        ('Crysta pin', 'pass', 0, False),
        ('Crysta pin', 'assert False', 1, False),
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
    ('failed_test', 'delete_data'),
    [
        pytest.param(None, False, id='passed'),
        pytest.param('test_known', False, id='known-red'),
        pytest.param('test_new', False, id='unlisted-red'),
        pytest.param(None, True, id='coverage-removed'),
    ],
)
def test_crysta_unconfigure_segfault_stays_red_after_summary(tmp_path, failed_test, delete_data):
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
    completed, rows = run_checks(
        tmp_path, source, 'tests/test_sample.py', error='AssertionError tests/test_sample.py:7'
    )
    status = -signal.SIGSEGV
    assert completed.returncode == status % 256 and f'pytest: exit {status}' in completed.stdout, (
        'The wrapper keeps the SIGSEGV exit after the completed pytest summary'
    )
    assert rows[KNOWN, 'call'] == ('known-red' if failed_test == 'test_known' else 'passed'), (
        'The crash preserves the recorded outcome for the known case'
    )
    assert rows[NEW, 'call'] == ('failed' if failed_test == 'test_new' else 'passed'), (
        'The crash preserves the recorded outcome for the unlisted case'
    )
    record = (tmp_path / 'pytest.jsonl').read_text(encoding='utf-8')
    saved = next(
        (
            row
            for row in map(json.loads, record.splitlines())
            if row.get('session') == 'coverage-saved'
        ),
        None,
    )
    assert saved is not None and saved['status'] == int(failed_test is not None), (
        'The pre-crash receipt retains the completed pytest status even when the command crashes'
    )
    data_file = tmp_path / 'coverage.data'
    assert data_file.is_file() is (not delete_data), (
        'The crash control retains saved coverage unless teardown explicitly removes it'
    )
    if delete_data:
        return
    measured = CoverageData(basename=str(data_file))
    measured.read()
    executed_line = (
        source.splitlines().index('    pytestconfig.pluginmanager.register(Cleanup())') + 1
    )
    assert executed_line in measured.lines(str(tmp_path / 'tests/test_sample.py')), (
        'The reported crash leaves coverage for the completed test intact'
    )


@pytest.mark.parametrize(
    ('listed', 'status'),
    [
        ('AssertionError tests/test_sample.py:3', 0),
        ('ValueError tests/test_sample.py:3', 1),
        ('AssertionError tests/test_other.py:3', 1),
        ('AssertionError tests/test_sample.py:2', 1),
    ],
)
def test_crysta_records_and_matches_the_failure_location(tmp_path, listed, status):
    source = (
        'def test_known():\n'
        '    note = "unpublished fixture text"\n'
        '    raise AssertionError(note)\n'
    )
    completed, rows = run_checks(tmp_path, source, 'tests/test_sample.py', error=listed)
    assert completed.returncode == status, (
        'Only the recorded exception class, file and line can qualify the listed test'
    )
    assert rows[KNOWN, 'call'] == ('known-red' if status == 0 else 'failed'), (
        'A different failure of the same selected test must remain unlisted'
    )
    record = (tmp_path / 'pytest.jsonl').read_text(encoding='utf-8')
    call = next(row for row in map(json.loads, record.splitlines()) if row.get('when') == 'call')
    assert call['error'] == 'AssertionError tests/test_sample.py:3', (
        'The receipt identifies the actual failing line rather than the test declaration'
    )
    assert 'unpublished fixture text' not in record, (
        'The failure receipt leaves out the exception text and source'
    )


CPPCHECK_LINE = 'sample.cpp:17: warning: synthetic finding [sampleCheck]'
CPPCHECK_IDENTITY = 'sample.cpp:17 sampleCheck'
SIMD_MESSAGE = 'The sample vector directions agree'
SIMD_IDENTITY = f'enabled: {SIMD_MESSAGE}'
LINUX_ONLY = pytest.mark.skipif(sys.platform != 'linux', reason='CI crash yields a Linux signal')
EXIT_WITH_OUTPUT = """\
import os
import signal
import sys

status, *lines = sys.argv[1:]
for line in lines:
    print(line, flush=True)
if status == 'crash':
    import resource

    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
    os.kill(os.getpid(), signal.SIGSEGV)
raise SystemExit(int(status))
"""


def finding_entry(check, error):
    return (
        f'[[check]]\ncheck="{check}"\nerror={json.dumps(error)}\n'
        f'owner="Fixture"\nreason="Earlier finding"\nexpires={fixture_expiry()}\n'
        'platforms=["Linux"]\nissue="pending-fixture"\n'
    )


@pytest.mark.parametrize(
    ('check', 'identity'), [('cppcheck', CPPCHECK_IDENTITY), ('browser-simd', SIMD_IDENTITY)]
)
def test_crysta_finding_requires_an_owning_issue(tmp_path, check, identity):
    registry = tmp_path / 'known-reds.toml'
    registry.write_text(
        finding_entry(check, identity).replace('issue="pending-fixture"\n', ''),
        encoding='utf-8',
    )
    checked = subprocess.run(
        [sys.executable, str(CI / 'known_reds.py'), 'finding', str(registry), check, identity],
        env={**os.environ, 'RUNNER_OS': 'Linux'},
        capture_output=True,
        text=True,
        timeout=5,
        check=False,
    )
    assert checked.returncode == 1 and 'needs' in checked.stderr and 'issue' in checked.stderr, (
        'Even a matching check and finding cannot be listed without an owning issue'
    )


@pytest.mark.parametrize(
    ('status', 'lines', 'green'),
    [
        pytest.param('1', (CPPCHECK_LINE,), True, id='listed'),
        pytest.param(
            '1', (CPPCHECK_LINE, CPPCHECK_LINE.replace(':17:', ':18:')), False, id='unlisted'
        ),
        pytest.param('1', (), False, id='no-finding'),
        pytest.param('124', (CPPCHECK_LINE,), False, id='timeout'),
        pytest.param('crash', (CPPCHECK_LINE,), False, id='crash', marks=LINUX_ONLY),
    ],
)
def test_cppcheck_passes_only_for_listed_findings(tmp_path, status, lines, green):
    for name in ('crysta_findings.py', 'known_reds.py'):
        shutil.copyfile(CI / name, tmp_path / name)
    (tmp_path / 'crysta-known-reds.toml').write_text(
        finding_entry('cppcheck', CPPCHECK_IDENTITY), encoding='utf-8'
    )
    checked = subprocess.run(
        [
            sys.executable,
            str(tmp_path / 'crysta_findings.py'),
            'run',
            'cppcheck',
            str(tmp_path / 'cppcheck.log'),
            '--',
            sys.executable,
            '-c',
            EXIT_WITH_OUTPUT,
            status,
            *lines,
        ],
        cwd=tmp_path,
        env={**os.environ, 'RUNNER_OS': 'Linux', 'RUNNER_TEMP': str(tmp_path)},
        capture_output=True,
        text=True,
        timeout=5,
        check=False,
    )
    assert (checked.returncode == 0) is green, (
        'Only an ordinary cppcheck failure containing solely listed findings may pass: '
        + checked.stdout
        + checked.stderr
    )
    if green:
        assert f'KNOWN RED {CPPCHECK_IDENTITY}' in checked.stdout, (
            'Normalizing the cppcheck exit still reports the listed finding'
        )


@LINUX_ONLY
@pytest.mark.parametrize(
    ('status', 'messages', 'green'),
    [
        pytest.param('1', (SIMD_MESSAGE,), True, id='listed'),
        pytest.param('1', ('A different assertion',), False, id='unlisted'),
        pytest.param('1', (SIMD_MESSAGE, 'A different assertion'), False, id='mixed'),
        pytest.param('1', (), False, id='no-finding'),
        pytest.param('124', (SIMD_MESSAGE,), False, id='timeout'),
        pytest.param('crash', (SIMD_MESSAGE,), False, id='crash'),
    ],
)
def test_browser_simd_passes_only_for_a_listed_assertion(tmp_path, status, messages, green):
    tools = tmp_path / 'tools' / 'ci'
    tools.mkdir(parents=True)
    for name in ('crysta-browser-observers.sh', 'known_reds.py', 'wasm-env.sh'):
        shutil.copyfile(CI / name, tools / name)
    (tools / 'crysta-known-reds.toml').write_text(
        finding_entry('browser-simd', SIMD_IDENTITY), encoding='utf-8'
    )
    source = tmp_path / 'engine'
    build = source / 'tests' / 'fixtures' / 'web_simd' / 'build.py'
    build.parent.mkdir(parents=True)
    (source / 'tests' / '__init__.py').touch()
    build.touch()
    pins = (tools / 'wasm-env.sh').read_text(encoding='utf-8')
    chrome_version = next(
        line.split('=', 1)[1] for line in pins.splitlines() if line.startswith('EDI_WASM_CHROME=')
    )
    toolchain = tmp_path / 'toolchain'
    chrome = (
        toolchain
        / f'chrome-{chrome_version}'
        / 'chrome-headless-shell'
        / f'linux-{chrome_version}'
        / 'chrome-headless-shell-linux64'
        / 'chrome-headless-shell'
    )
    chrome.parent.mkdir(parents=True)
    chrome.touch()
    bindir = tmp_path / 'bin'
    bindir.mkdir()
    node = bindir / 'node'
    lines = [f'AssertionError [ERR_ASSERTION]: {message}' for message in messages]
    node.write_text(
        f'#!{sys.executable}\n'
        'import sys\n'
        'if sys.argv[1] == "-p":\n'
        '    print("22")\n'
        '    sys.exit(0)\n'
        'if sys.argv[5] != "enabled":\n'
        '    sys.exit(0)\n'
        f'sys.argv = [sys.argv[0], {status!r}, *{lines!r}]\n' + EXIT_WITH_OUTPUT,
        encoding='utf-8',
    )
    node.chmod(0o755)
    result = subprocess.run(
        [
            environment_bash(),
            str(tools / 'crysta-browser-observers.sh'),
            'simd',
            str(tmp_path / 'out'),
        ],
        cwd=tmp_path,
        env={
            **os.environ,
            'CRYSTA_SRC': str(source),
            'EDI_WASM_TOOLCHAIN': str(toolchain),
            'PATH': os.pathsep.join((str(bindir), str(Path(sys.executable).parent), os.defpath)),
            'PYTHONPATH': '',
            'RUNNER_OS': 'Linux',
        },
        capture_output=True,
        text=True,
        timeout=10,
        check=False,
    )
    assert (result.returncode == 0) is green, (
        'Only an ordinary browser assertion with exactly one listed finding may pass: '
        + result.stdout
        + result.stderr
    )
    if green:
        assert f'KNOWN RED: browser-simd: {SIMD_IDENTITY}' in result.stdout, (
            'Normalizing the browser assertion still reports the listed finding'
        )
