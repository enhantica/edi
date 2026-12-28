# SPDX-License-Identifier: BSD-3-Clause
"""A refused fit of the assistant on a scan never writes over a run made outside the app."""

import json
import shutil
import zipfile

import pytest

from tests.integration.app.test_assistant_candidate_boundaries import call, fit_record
from tests.integration.app.test_assistant_misfit_workflow import actor_in, replies, send
from tests.system.py import test_e11_t5_dev_native_integration as native
from tests.system.py.test_e11_t5_dev_native_integration import ROOT

ARCHIVE = ROOT / 'tests/fixtures/project_archive/pd-neut-cwl_cosio-d20_scan-3f.zip'


def scan_project(folder):
    shutil.rmtree(folder)
    folder.mkdir()
    with zipfile.ZipFile(ARCHIVE) as archive:
        archive.extractall(folder)


def write_run_outside(folder):
    (record,) = folder.rglob('analysis/scan-run.json')
    run = json.loads(record.read_text(encoding='utf-8'))
    run['seconds'] = 7
    outside = json.dumps(run).encode()
    record.write_bytes(outside)
    return record, outside


def choose_mode(actor, mode):
    actor.until(lambda _row: native.qml(actor, 'Session.project.readyForEdit()'))
    native.qml(
        actor, f"(function(){{Session.project.analysis.fittingMode = '{mode}';return true;}})()"
    )
    actor.until(lambda row: not row['ui']['project']['calculating'])
    assert native.qml(actor, 'Session.project.analysis.fittingMode') == mode, (
        'The user must be able to change how the files are fitted'
    )


@pytest.mark.parametrize('show_actions', [False, True], ids=['off', 'on'])
@pytest.mark.parametrize('nothing_free', [False, True], ids=['one-value', 'nothing-free'])
@pytest.mark.parametrize('saved', [False, True], ids=['not-saved', 'saved'])
def test_a_refused_scan_fit_keeps_a_run_record_written_outside(
    tmp_path, saved, nothing_free, show_actions
):
    # A single fit is accepted between two runs of the scan, so that there is a fit to go back to.
    actor = actor_in(tmp_path / 'actor', [[call('run_fit', 'first-scan')]], prepare=scan_project)
    try:
        send(actor, 1)
        assert replies(actor)['first-scan']['success'], 'The first scan must be accepted'
        choose_mode(actor, 'single')
        actor.append_turn([call('run_fit', 'accepted-fit')])
        send(actor, 2)
        accepted = replies(actor)['accepted-fit']
        assert accepted['success'], f'The single fit must be accepted: {json.dumps(accepted)}'
        choose_mode(actor, 'sequential')
        if saved:
            saved_now = actor.command('save')['reply']['saved']
            assert saved_now, 'The user must be able to save after the change to a scan'
            actor.until(lambda row: not row['ui']['project']['calculating'])
            actor.command('inspect')
        actor.command('inspect')
        rows = actor.last['ui']['project']['parameters']
        if nothing_free:
            flags = [{'path': row['path'], 'free': False} for row in rows if row['free']]
            edit = call('set_free', 'one-edit', flags=flags)
        else:
            length = next(row for row in rows if row['path'].endswith('cell.length_a'))
            values = [{'path': length['path'], 'value': length['value'] + 0.001}]
            edit = call('set_parameters', 'one-edit', values=values)
        actor.append_turn([edit])
        send(actor, 3)
        assert replies(actor)['one-edit']['success'], 'The assistant must change the project'
        changed = fit_record(actor)
        record, outside = write_run_outside(tmp_path / 'actor/project')
        actor.command('show_actions', enabled=show_actions)
        actor.append_turn([call('run_fit', 'refused-scan')])
        send(actor, 4)
        refused = replies(actor)['refused-scan']
        assert not refused['success'], f'The fit must be refused: {json.dumps(refused)}'
        assert record.read_bytes() == outside, (
            'The run record written outside the app must stay as it is, byte for byte'
        )
        assert 'changed on disk' in refused['value']['message'], (
            f'The answer must say that the run changed on disk: {json.dumps(refused)}'
        )
        assert 'accepted_restored' not in refused['value'], (
            'After a change on disk no fit is brought back, so the answer must not speak of one'
        )
        assert fit_record(actor) == changed, 'Nothing of the project may go back'
    finally:
        actor.close()
