# SPDX-License-Identifier: BSD-3-Clause
"""The macOS tool's update and app recovery use the installed bundle boundary."""

import hashlib
import json
import os
import select
import shlex
import shutil
import subprocess
from pathlib import Path

import pytest

from tools.installer import package

if os.name == 'posix':
    import fcntl

ROOT = Path(__file__).resolve().parents[3]
FIXTURES = ROOT / 'tests/fixtures/maintenance_update'
BUNDLE = 'MaintenanceTool.app'
EXECUTABLE = Path('Contents/MacOS/MaintenanceTool')
OLD_BYTES = b'#!/bin/sh\nprintf released-tool\\\\n\n'
NEW_BYTES = b'#!/bin/sh\nprintf updated-tool\\\\n\n'

pytestmark = pytest.mark.skipif(os.name != 'posix', reason='The macOS swap uses POSIX tools')


def put_tool(folder, executable):
    path = folder / EXECUTABLE
    path.parent.mkdir(parents=True)
    path.write_bytes(executable)
    path.chmod(0o755)
    return path


@pytest.mark.parametrize('driver', ['2026.11.27', 'current'])
@pytest.mark.parametrize('access', ['writable', 'protected'])
def test_success_removes_maintenance_tool_update_debris(tmp_path, driver, access):
    node = shutil.which('node') or ROOT / '.pixi/envs/app/bin/node'
    controller = (
        ROOT / 'tools/installer/Installer.qs'
        if driver == 'current'
        else FIXTURES / 'installer-2026.11.27.qs'
    )
    if driver != 'current':
        digest = hashlib.sha256(controller.read_bytes()).hexdigest()
        assert digest == '308d1b5dd51051da6a2720a2be6005501af55b0da96d51628fa97aeaec36086b', (
            'The legacy run must load the controller shipped in 2026.11.27'
        )
    target = tmp_path / 'install with spaces'
    staging = target / 'maintenance-update'
    legacy_staging = target / 'maintenancetool'
    installed = put_tool(target / BUNDLE, OLD_BYTES)
    put_tool(legacy_staging / BUNDLE, OLD_BYTES)
    payload = tmp_path / 'incoming'
    put_tool(payload / BUNDLE, NEW_BYTES)
    (payload / '.DS_Store').write_bytes(b'Finder view metadata')
    meta = tmp_path / 'meta'
    meta.mkdir()
    package.write_maintenance_tool_metadata(meta, '26.18')
    result = subprocess.run(
        [
            str(node),
            str(FIXTURES / 'ifw_update.mjs'),
            str(target),
            str(controller),
            str(meta / 'maintenancescript.qs'),
            str(payload),
            access,
        ],
        capture_output=True,
        text=True,
        check=False,
        timeout=8,
    )
    assert result.returncode == 0, (
        'The update must complete through both the running controller and incoming component: '
        + result.stderr
    )
    assert json.loads(result.stdout) == {'kept': OLD_BYTES.decode(), 'marked': True}, (
        'The original installed tool remains recoverable with its ownership mark until success'
    )
    assert installed.read_bytes() == NEW_BYTES, (
        'A successful update retains the newly installed tool'
    )
    debris = [target / f'{BUNDLE}.old', target / f'{BUNDLE}.old-token', staging, legacy_staging]
    assert not any(path.exists() for path in debris), (
        'Success removes the kept tool, its mark and both staging layouts with either controller'
    )


@pytest.fixture(scope='module')
def maintenance_entry(tmp_path_factory):
    configured = os.environ.get('EDI_MAINTENANCE_QT_PREFIX')
    prefix = Path(configured) if configured else ROOT / '.pixi/envs/app'
    if not (prefix / 'lib/cmake/Qt6/Qt6Config.cmake').is_file():
        message = 'The native recovery probe needs the desktop Qt environment'
        if configured or os.environ.get('EDI_APP_TEST_RUNNER'):
            pytest.fail(message)
        pytest.skip(message)
    compiler = prefix / 'bin/c++'
    if not compiler.is_file():
        compiler = shutil.which('c++') or compiler
    build = tmp_path_factory.mktemp('maintenance-entry')
    cmake = str(prefix / 'bin/cmake')
    commands = [
        [
            cmake,
            '-S',
            str(FIXTURES),
            '-B',
            str(build),
            f'-DEDI_ROOT={ROOT}',
            f'-DCMAKE_PREFIX_PATH={prefix}',
            f'-DCMAKE_CXX_COMPILER={compiler}',
        ],
        [cmake, '--build', str(build), '--target', 'maintenance_entry', '--parallel', '2'],
        [cmake, '--build', str(build), '--target', 'maintenance_windows_entry', '--parallel', '2'],
    ]
    for command in commands:
        result = subprocess.run(command, capture_output=True, text=True, check=False, timeout=45)
        assert result.returncode == 0, (
            'The recovery probe must link and run the app update controller: '
            + result.stdout
            + result.stderr
        )
    return build / 'maintenance_entry'


def launch_tool(entry, installation):
    return subprocess.run(
        [str(entry), str(installation / BUNDLE / EXECUTABLE)],
        capture_output=True,
        text=True,
        check=False,
        timeout=4,
    )


@pytest.mark.parametrize(
    'case',
    [
        ('previous', None, (), True, 'previous', False, True),
        (None, 'new', (), True, 'new', True, False),
        ('previous', 'new', (), True, 'new', True, False),
        ('previous', 'unknown', (), True, 'previous', False, True),
        (None, None, ('previous', 'new', 'unknown'), True, 'new', True, False),
        (None, None, ('previous', 'unknown'), True, 'previous', True, True),
        (None, 'new', (), False, None, False, False),
        ('unknown', 'new', (), True, 'unknown', False, True),
    ],
    ids=[
        'final-write-failed',
        'second-rename-failed',
        'first-rename-failed',
        'incomplete-final-write',
        'recover-newest-release',
        'recover-previous-release',
        'no-recovery-record',
        'unrecorded-installed-tool',
    ],
)
def test_windows_recovery_uses_the_recorded_tool_digests(tmp_path, maintenance_entry, case):
    primary, written, aside, record, expected, restored, needs_repair = case
    payloads = {
        'new': b'signed new tool',
        'previous': b'signed previous tool',
        'unknown': b'other bytes',
    }
    tool = tmp_path / 'MaintenanceTool.exe'
    candidate = tmp_path / 'MaintenanceTool.exe.new'
    if record:
        (tmp_path / 'MaintenanceTool.expected').write_text(
            '\n'.join(hashlib.sha256(payloads[name]).hexdigest() for name in ('new', 'previous'))
            + '\n',
            encoding='ascii',
        )
    if primary:
        tool.write_bytes(payloads[primary])
        tool.chmod(0o755)
    if written:
        candidate.write_bytes(payloads[written])
        candidate.chmod(0o755)
    for index, name in enumerate(aside):
        saved = tmp_path / f'MaintenanceTool.exe.tmp.abc.{index}'
        saved.write_bytes(payloads[name])
        saved.chmod(0o755)
    result = subprocess.run(
        [
            str(maintenance_entry.with_name('maintenance_windows_entry')),
            '--recovery-state',
            str(tool),
        ],
        capture_output=True,
        text=True,
        check=False,
        timeout=4,
    )
    assert result.returncode == 0, 'The native update controller must reach the recovery state'
    flags, _, status = result.stdout.partition('\n')
    assert flags == f'{int(restored)} {int(needs_repair)}', (
        'Recovery reports the digest-qualified result and whether the installed tool needs repair'
    )
    assert (tool.read_bytes() if tool.exists() else None) == payloads.get(expected), (
        'Only a recorded recovery candidate can be installed'
    )
    if written and not restored:
        assert candidate.read_bytes() == payloads[written], (
            'Rejected recovery candidates remain untouched'
        )
    if primary == 'previous' and expected == 'new':
        assert [path.read_bytes() for path in tmp_path.glob('MaintenanceTool.exe.tmp.*')] == [
            payloads['previous']
        ], 'Recovery preserves the signed previous tool before publishing the new one'
    if needs_repair:
        assert 'Maintenance Tool was not updated' in status, (
            'The app explains how to repair a tool whose final write failed'
        )


@pytest.mark.skipif(
    os.name != 'posix', reason='The isolated elevation probe uses POSIX permissions'
)
@pytest.mark.parametrize(
    ('scenario', 'opened', 'status'),
    [
        ('restored', True, None),
        ('refused', False, 'Administrator rights are needed'),
        ('not-started', False, 'could not be asked'),
        ('not-restored', False, 'could not be put back in place'),
        ('timed-out', False, 'did not finish in time'),
    ],
)
def test_windows_protected_recovery_reports_the_elevation_outcome(
    tmp_path, maintenance_entry, scenario, opened, status
):
    if os.geteuid() == 0:
        pytest.skip('The isolated elevation probe requires an unprivileged test account')
    protected = tmp_path / 'protected install'
    protected.mkdir()
    tool = protected / 'MaintenanceTool.exe'
    candidate = protected / 'MaintenanceTool.exe.new'
    previous = b'#!/bin/sh\nexit 0\n# previous signed tool\n'
    incoming = b'#!/bin/sh\nexit 0\n# new signed tool\n'
    tool.write_bytes(previous)
    candidate.write_bytes(incoming)
    candidate.chmod(0o755)
    (protected / 'MaintenanceTool.expected').write_text(
        '\n'.join(hashlib.sha256(content).hexdigest() for content in (incoming, previous)) + '\n',
        encoding='ascii',
    )
    root = tmp_path / 'fixture SystemRoot'
    helper = Path(str(root) + r'\System32\WindowsPowerShell\v1.0\powershell.exe')
    scripts = {
        'restored': 'chmod u+w "$EDI_FIXTURE_PROTECTED" && '
        'exec "$EDI_RESTORE_APP" --recovery-state "$EDI_FIXTURE_TOOL"',
        'refused': 'exit 3',
        'not-restored': 'exit 1',
        'timed-out': 'exec sleep 3',
    }
    if scenario in scripts:
        helper.write_text('#!/bin/sh\n' + scripts[scenario] + '\n', encoding='utf-8')
        helper.chmod(0o755)
    probe = maintenance_entry.with_name('maintenance_windows_entry')
    environment = {
        **os.environ,
        'SystemRoot': str(root),
        'EDI_FIXTURE_PROTECTED': str(protected),
        'EDI_FIXTURE_TOOL': str(tool),
        'EDI_FIXTURE_ELEVATION_TIMEOUT': str(int(scenario == 'timed-out')),
    }
    protected.chmod(0o500)
    try:
        result = subprocess.run(
            [str(probe), '--launch-state', str(tool)],
            env=environment,
            capture_output=True,
            text=True,
            check=False,
            timeout=5,
        )
    finally:
        protected.chmod(0o700)
    assert result.returncode == 0, 'The native update controller must run its elevation callback'
    flags, _, message = result.stdout.partition('\n')
    assert flags == f'0 1 {int(opened)}', (
        'Protected recovery stays asynchronous and opens the tool only after restoration'
    )
    assert tool.read_bytes() == (incoming if opened else previous), (
        'The prior signed tool survives every unsuccessful elevation outcome'
    )
    if status:
        assert status in message, 'The app reports the specific elevation outcome'


def test_app_opens_the_kept_tool_after_a_stopped_swap(tmp_path, maintenance_entry):
    receipt = tmp_path / 'started'
    os.mkfifo(receipt)
    old = b'#!/bin/sh\nprintf launched > ' + shlex.quote(str(receipt)).encode() + b'\n'
    kept = put_tool(tmp_path / f'{BUNDLE}.old', old)
    pending = put_tool(tmp_path / f'{BUNDLE}.new', NEW_BYTES)
    mark = tmp_path / f'{BUNDLE}.old-token'
    mark.write_text('stopped-update\n', encoding='utf-8')
    with os.fdopen(os.open(receipt, os.O_RDONLY | os.O_NONBLOCK), 'rb') as stream:
        result = launch_tool(maintenance_entry, tmp_path)
        assert result.returncode == 0 and result.stdout.strip() == '1 1', (
            'The installed app recognizes the interrupted install and opens Maintenance normally: '
            + result.stderr
        )
        readable, _, _ = select.select([stream], [], [], 2)
        assert readable and stream.read() == b'launched', (
            'The restored executable itself runs when the user opens Maintenance'
        )
    assert (tmp_path / BUNDLE / EXECUTABLE).read_bytes() == old, (
        'The normal tool path must contain the kept release after an interruption'
    )
    assert not kept.exists() and not mark.exists() and pending.read_bytes() == NEW_BYTES, (
        'Recovery consumes the kept bundle and its mark and leaves the candidate for retry'
    )


def test_starting_app_during_live_swap_leaves_the_kept_bundle(tmp_path, maintenance_entry):
    kept = put_tool(tmp_path / f'{BUNDLE}.old', OLD_BYTES)
    pending = put_tool(tmp_path / f'{BUNDLE}.new', NEW_BYTES)
    mark = tmp_path / f'{BUNDLE}.old-token'
    driver = subprocess.run(
        ['/bin/sh', '-c', 'printf "%s " "$$"; TZ=UTC0 LC_ALL=C ps -o lstart= -p "$$"'],
        capture_output=True,
        text=True,
        check=True,
        timeout=3,
    )
    mark_text = 'interrupted-driver ' + driver.stdout
    mark.write_text(mark_text, encoding='utf-8')
    with (tmp_path / '.MaintenanceTool.lock').open('w') as swap:
        fcntl.flock(swap, fcntl.LOCK_EX | fcntl.LOCK_NB)
        result = launch_tool(maintenance_entry, tmp_path)
        assert result.returncode == 0 and result.stdout.strip() == '1 0', (
            'A live swap remains managed and the app defers its normal launch: ' + result.stderr
        )
        assert not (tmp_path / BUNDLE).exists() and kept.read_bytes() == OLD_BYTES, (
            'App startup must leave the kept bundle and empty destination to the current swap'
        )
        assert mark.read_text(encoding='utf-8') == mark_text, (
            'While the swap holds the lock, app startup must leave its ownership mark alone'
        )
        assert pending.read_bytes() == NEW_BYTES, 'The live swap keeps its pending replacement'
