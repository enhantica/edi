"""Dispatch online-load cases to one production Qt host per test module."""

import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
from contextlib import contextmanager
from pathlib import Path
from queue import Empty, Queue
from threading import Thread
from time import monotonic, sleep

import pytest

ROOT = Path(__file__).resolve().parents[3]


def managed_x_display():
    """Only a window manager can return keyboard input after the chooser closes."""
    xprop = shutil.which('xprop')
    if not xprop or not os.environ.get('DISPLAY') or os.environ.get('QT_QPA_PLATFORM') != 'xcb':
        return False
    result = subprocess.run(
        [xprop, '-root', '-notype', '_NET_SUPPORTING_WM_CHECK'],
        check=False,
        capture_output=True,
        text=True,
        timeout=5,
    )
    match = re.search(r'window id # (0x[0-9a-f]+)', result.stdout)
    if result.returncode or not match or int(match[1], 16) == 0:
        return False
    owner = subprocess.run(
        [xprop, '-id', match[1], '-notype', '_NET_SUPPORTING_WM_CHECK'],
        check=False,
        capture_output=True,
        text=True,
        timeout=5,
    )
    return owner.returncode == 0 and f'window id # {match[1]}' in owner.stdout


@contextmanager
def window_manager():
    """A headless X display with Weston's window manager, on Linux; the caller's own if it has one.

    Gives the display's name, or None where there is none.
    """
    if managed_x_display():
        yield os.environ['DISPLAY']
        return
    weston = shutil.which('weston') or ROOT / '.pixi/envs/app/bin/weston'
    if sys.platform != 'linux' or not Path(weston).is_file():
        yield None
        return
    # A socket's path may have only 107 characters, so this folder is not the test's own.
    with tempfile.TemporaryDirectory(prefix='edi-wm-', dir='/tmp') as folder:
        log = Path(folder) / 'weston.log'
        with (
            log.open('w', encoding='utf-8') as output,
            subprocess.Popen(
                [
                    weston,
                    '--backend=headless',
                    '--renderer=pixman',
                    '--width=1600',
                    '--height=1000',
                    '--socket=edi-wm',
                    '--idle-time=0',
                    '--xwayland',
                ],
                env={**os.environ, 'XDG_RUNTIME_DIR': folder},
                stdout=output,
                stderr=subprocess.STDOUT,
            ) as server,
        ):
            try:
                end = monotonic() + 20
                while not (found := re.search(r'listening on display (:\d+)', log.read_text())):
                    assert server.poll() is None and monotonic() < end, (
                        f'The headless window manager must start: {log.read_text()}'
                    )
                    sleep(0.05)
                yield found[1]
                # The X server starts with its first window.
                assert 'created wm' in log.read_text(), (
                    f'The windows of the test must have a window manager: {log.read_text()}'
                )
            finally:
                server.terminate()
                server.wait(timeout=10)


class OnlineHost:
    def __init__(self, process, mailbox, request_timeout=30, output_log=None):
        self.process = process
        self.mailbox = mailbox
        self.lines = Queue()
        self.sequence = 0
        self.failed = False
        self.communication_failed = False
        self.request_timeout = request_timeout
        self.output_log = (
            Path(output_log).open('a', encoding='utf-8')  # noqa: SIM115 - the reader closes it in finally
            if output_log
            else None
        )
        self.reader = Thread(target=self._read_output, daemon=True)
        self.reader.start()

    def _read_output(self):
        try:
            for line in self.process.stdout:
                if self.output_log is not None:
                    self.output_log.write(line)
                    self.output_log.flush()
                self.lines.put(line.rstrip())
        finally:
            if self.output_log is not None:
                self.output_log.close()
            self.lines.put(None)

    def receive(self, marker, timeout=30):
        if self.communication_failed:
            pytest.fail('The Qt host is unavailable after an earlier transport failure')
        output = []
        deadline = monotonic() + timeout
        while (remaining := deadline - monotonic()) > 0:
            try:
                line = self.lines.get(timeout=remaining)
            except Empty:
                self.communication_failed = True
                pytest.fail(f'The Qt host timed out waiting for {marker}: {output}')
            if line is None:
                self.communication_failed = True
                pytest.fail(f'The Qt host exited before emitting {marker}: {output}')
            if f'qml: {marker}' in line:
                return line.split(f'qml: {marker}', 1)[1], '\n'.join(output)
            output.append(line)
        self.communication_failed = True
        pytest.fail(f'The Qt host timed out waiting for {marker}: {output}')

    def send(self, case, tag=''):
        if self.communication_failed or self.process.poll() is not None:
            self.communication_failed = True
            pytest.fail('The Qt host is unavailable; no further request can be dispatched')
        self.sequence += 1
        pending = self.mailbox / 'pending'
        pending.write_text(json.dumps({'id': self.sequence, 'case': case, 'tag': tag}))
        pending.replace(self.mailbox / 'request')

    def check(self, case, tag=''):
        self.send(case, tag)
        try:
            receipt, output = self.receive('ONLINE_RESULT ', self.request_timeout)
        except BaseException:
            self.failed = True
            self.communication_failed = True
            raise
        passed = json.loads(receipt) == {'id': self.sequence, 'passed': True}
        self.failed |= not passed
        assert passed, (
            f'The production Qt case {case}/{tag} must pass with its own receipt:\n{output}'
        )


@contextmanager
def run_online_host(  # noqa: PLR0913 - explicit selectors belong to the fixture transport setup
    mailbox,
    *,
    load_groups_only=False,
    offline_http=False,
    failure_entries=True,
    collection_root=None,
    collection_url=None,
    session_type='OnlineLoadSession',
    hover_enabled=None,
    request_timeout=30,
    output_log=None,
    managed_display=False,
    display=None,
):
    runner = Path(os.environ.get('EDI_APP_TEST_RUNNER', ROOT / 'build/app/app/edi_app_tests'))
    assert runner.is_file(), 'Online loading requires the built production Qt host'
    test_file = mailbox / 'tst_online_session.qml'
    mailbox.mkdir(parents=True, exist_ok=True)
    scratch = mailbox / 'tmp'
    scratch.mkdir(exist_ok=True)
    test_types = (ROOT / 'tests/unit/app').as_uri()
    managed_keyboard = managed_display and (display is not None or managed_x_display())
    keyboard_property = (
        f'    managedKeyboard: {json.dumps(managed_keyboard)}\n' if managed_display else ''
    )
    test_file.write_text(
        f'import "{test_types}" as Online\n'
        f'Online.{session_type} {{\n'
        '    mailbox: Qt.resolvedUrl(".")\n'
        f'    loadGroupsOnly: {json.dumps(load_groups_only)}\n'
        f'{keyboard_property}'
        '}\n'
    )
    fixtures = ROOT / 'tests/fixtures/online_sources'
    collection = (
        Path(collection_root) if collection_root is not None else fixtures / 'easydiffraction'
    )
    if load_groups_only and failure_entries:
        collection = mailbox / 'collection'
        shutil.copytree(fixtures / 'easydiffraction', collection)
        index = collection / 'index.json'
        values = json.loads(index.read_text())
        values['entries'].extend(json.loads((fixtures / 'failure_entries.json').read_text()))
        index.write_text(json.dumps(values))
        for name in ('corrupt.xye', 'three_points.xye'):
            shutil.copyfile(fixtures / name, collection / 'data' / name)
        shutil.copyfile(
            ROOT / 'tests/fixtures/single_crystal/fullprof/sc-neut-cwl_tbti_basic/tbti.int',
            collection / 'data/unsupported-probe.int',
        )
    cod = 'https://cod.invalid/cod' if offline_http else (mailbox / 'unreachable').as_uri()
    sources = ';'.join((
        f'cod={cod}',
        f'easydiffraction={collection_url or collection.as_uri()}',
    ))
    environment = {
        **os.environ,
        'TMPDIR': str(scratch),
        'TMP': str(scratch),
        'TEMP': str(scratch),
        'QT_QPA_PLATFORM': 'xcb' if managed_keyboard else 'offscreen',
        'QT_QUICK_BACKEND': 'software',
        'EDI_ONLINE_SOURCES': sources,
        'OMP_NUM_THREADS': '1',
    }
    if display is not None:
        environment['DISPLAY'] = display
    if hover_enabled is not None:
        environment['QT_QUICK_CONTROLS_HOVER_ENABLED'] = '1' if hover_enabled else '0'
    command = [str(runner), '-input', str(test_file), '-o', '-,txt', '-maxwarnings', '0']
    with subprocess.Popen(
        command,
        cwd=ROOT,
        env=environment,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
    ) as process:
        host = OnlineHost(process, mailbox, request_timeout, output_log)
        host.managed_keyboard = managed_keyboard
        try:
            host.receive('ONLINE_READY')
            yield host
            if process.poll() is None:
                if host.communication_failed:
                    process.terminate()
                else:
                    host.send('stop')
                process.wait(timeout=15 if managed_keyboard else 5)
            assert host.failed or process.returncode == 0, (
                'A passing shared Qt host must exit cleanly after its final case'
            )
        finally:
            if process.poll() is None:
                process.kill()
                process.wait(timeout=5)
            host.reader.join(timeout=5)
