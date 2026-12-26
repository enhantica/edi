"""Untitled autosave and recovery through the real Session storage boundaries."""

import os
import subprocess
import sys
from pathlib import Path
from queue import Empty, Queue
from threading import Thread
from time import monotonic

import pytest

from tests.fixtures.project_save.reference import six_digits
from tests.system.app.test_visible_staged_fit import fitted_project
from tests.system.py import test_project_transactions as transactions

source_qualified_observer = transactions.observer


@pytest.fixture(scope='module')
def recovery(source_qualified_observer, tmp_path_factory):
    return transactions.observe(
        source_qualified_observer,
        'untitled-recovery',
        tmp_path_factory.mktemp('untitled-recovery'),
    )[0]


def test_untitled_edits_reach_autosave(recovery):
    assert recovery['untitled'] and recovery['needsSaveAs'], (
        'Opening Structure begins with genuine untitled work before autosave'
    )
    assert recovery['before']['structures'] == 1 and recovery['before']['cells'][0][0] == 7.125, (
        'Autosave starts from the actual nontrivial cell edit in the untitled structure'
    )
    assert recovery.get('writesRecovery') and recovery.get('snapshotExists'), (
        'The normal edit timer writes a complete snapshot before the first named Save'
    )
    assert recovery.get('key'), 'Untitled recovery has a nonempty independently addressable key'


def test_untitled_recovery_restores_science_and_save_state(recovery):
    assert recovery['untitled'] and recovery.get('readsRecovery'), (
        'Untitled work is loadable through the actual recovery entrance'
    )
    assert recovery['after'] == recovery['before'], (
        'Recovery preserves the authored cell values and structure/experiment inventory'
    )
    assert recovery['title'] == 'Unsaved neutron work', 'Recovery keeps the unsaved project title'
    assert recovery['modified'] and recovery['stillUntitled'], (
        'Recovering untitled work keeps dirty state and still asks for its first named Save'
    )


def desktop_child(observer, mode, root):
    return subprocess.Popen(
        [observer['binary'], str(root), f'desktop-recovery/{mode}'],
        env={
            **os.environ,
            # This gate measures recovery and lock ownership across processes.
            'EDI_HOME_INTRO': '0',
            'XDG_CONFIG_HOME': str(root / 'config'),
            'XDG_DATA_HOME': str(root / 'data'),
            'XDG_CACHE_HOME': str(root / 'cache'),
        },
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
    )


def desktop_exit(observer, mode, root):
    with desktop_child(observer, mode, root) as process:
        try:
            output, _ = process.communicate(timeout=10)
        finally:
            if process.poll() is None:
                process.kill()
                process.communicate()
    assert process.returncode == 0, f'The desktop recovery action {mode} must finish:\n{output}'
    return output


@pytest.mark.skipif(sys.platform != 'linux', reason='Uses isolated XDG desktop storage')
@pytest.mark.parametrize('startup_action', ['open', 'discard', 'save'])
def test_desktop_offer_requires_the_lock_and_recovers_after_a_kill(
    source_qualified_observer, tmp_path, startup_action
):
    observer = source_qualified_observer
    with desktop_child(observer, 'write', tmp_path) as writer:
        output = Queue()

        def capture():
            for line in writer.stdout:
                output.put(line)
            output.put(None)

        reader = Thread(target=capture, daemon=True)
        reader.start()
        deadline = monotonic() + 10
        receipt = None
        lines = []
        try:
            while not receipt and (remaining := deadline - monotonic()) > 0:
                try:
                    line = output.get(timeout=remaining)
                except Empty:
                    break
                if line is None:
                    break
                lines.append(line)
                if line.startswith('DESKTOP_RECOVERY '):
                    receipt = Path(line.removeprefix('DESKTOP_RECOVERY ').strip())
            assert receipt and (receipt / 'project.edi').is_file(), (
                'The live desktop app must publish a complete recovery project '
                f'(writer exit status {writer.poll()}):\n' + ''.join(lines)
            )
            assert writer.poll() is None, 'The process that wrote the copy still owns its lock'
            assert receipt.parent.with_suffix('.lock').is_file(), (
                'The published project has a lock file beside its entry'
            )
            if startup_action == 'open':
                assert 'DESKTOP_OFFER no' in desktop_exit(observer, 'locked', tmp_path), (
                    'A simultaneous app sharing the data directory cannot offer the held copy'
                )
        finally:
            if writer.poll() is None:
                writer.kill()
            writer.wait(timeout=5)
            reader.join(timeout=5)
    assert 'DESKTOP_OFFER yes' in desktop_exit(observer, startup_action, tmp_path), (
        'A new process must offer the whole project after the first process was killed'
    )
    if startup_action in {'discard', 'save'}:
        assert not receipt.exists(), 'Discard or named Save removes the desktop entry'
        assert not receipt.parent.with_suffix('.lock').exists(), (
            'Closing the entry releases its lock file as well as removing the recovered project'
        )


@pytest.mark.parametrize('storage', ['desktop', 'browser'])
def test_recovery_waits_through_the_pause_in_a_shown_fit(
    source_qualified_observer, tmp_path, monkeypatch, storage
):
    monkeypatch.setenv('XDG_CONFIG_HOME', str(tmp_path / 'config'))
    monkeypatch.setenv('XDG_DATA_HOME', str(tmp_path / 'data'))
    monkeypatch.setenv('XDG_CACHE_HOME', str(tmp_path / 'cache'))
    (result,) = transactions.observe(
        source_qualified_observer,
        f'shown-fit-recovery/{storage}',
        tmp_path,
        source=fitted_project(tmp_path),
    )
    assert [result['beforePress'], result['duringPress'], result['betweenPresses']] == [0, 0, 0], (
        f'{storage} recovery must write nothing before, during or between shown Fit presses'
    )
    assert result['afterStop'] == 1 and result['recoveredTitle'] == result['finalTitle'], (
        f'{storage} recovery must publish the settled project when the shown fit has ended'
    )
    recovered = {
        path: (free, six_digits(value)) for path, free, value in result['recoveredParameters']
    }
    expected = {path: (free, six_digits(value)) for path, free, value in result['finalParameters']}
    assert recovered and recovered == expected, (
        f'{storage} recovery must preserve settled fit values and Free flags at file precision'
    )


@pytest.mark.parametrize('storage', ['desktop', 'browser'])
def test_recovery_omits_the_cancelled_create_experiment(
    source_qualified_observer, tmp_path, monkeypatch, storage
):
    monkeypatch.setenv('XDG_CONFIG_HOME', str(tmp_path / 'config'))
    monkeypatch.setenv('XDG_DATA_HOME', str(tmp_path / 'data'))
    monkeypatch.setenv('XDG_CACHE_HOME', str(tmp_path / 'cache'))
    (result,) = transactions.observe(
        source_qualified_observer, f'draft-recovery/{storage}', tmp_path
    )
    expected = {'names': ['bank'], 'title': 'Work before Create'}
    assert result['before'] == result['dialog'] == result['loaded'] == expected, (
        f'{storage} recovery during Create keeps the edit, nothing the dialog collected'
    )
    # Browser storage has no Save As; its recovery write above is its save.
    saved = {} if storage == 'browser' else {'names': ['bank'], 'title': 'Work after Cancel'}
    assert result['saved'] == saved, (
        'Save As works while Create experiment is open and holds nothing the dialog collected'
    )
    assert result['cancelled'] == {'names': ['bank'], 'title': 'Work after Cancel'}, (
        'After Cancel, recovery reopens the original experiment with the later edit'
    )


@pytest.mark.parametrize('storage', ['desktop', 'browser'])
@pytest.mark.parametrize('checkpoint', ['first', 'older'])
def test_recovery_keeps_an_edit_made_immediately_before_create(
    source_qualified_observer, tmp_path, monkeypatch, checkpoint, storage
):
    monkeypatch.setenv('XDG_CONFIG_HOME', str(tmp_path / 'config'))
    monkeypatch.setenv('XDG_DATA_HOME', str(tmp_path / 'data'))
    monkeypatch.setenv('XDG_CACHE_HOME', str(tmp_path / 'cache'))
    (result,) = transactions.observe(
        source_qualified_observer, f'draft-pending-recovery/{checkpoint}/{storage}', tmp_path
    )
    names = ['bank'] if storage == 'browser' else []
    older = {'names': names, 'title': 'Older accepted title'} if checkpoint == 'older' else {}
    assert result['older'] == older, 'The fixture starts with the intended recovery history'
    assert result['during'] == {'names': names, 'title': 'Last edit before Create'}, (
        f'{storage} recovery must keep the last edit and nothing the open dialog collected'
    )
