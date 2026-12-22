"""Durable-save and replacement-intent gates over the production Session callbacks."""

import base64
import copy
import hashlib
import io
import json
import math
import os
import re
import shutil
import struct
import subprocess
import zipfile
from fractions import Fraction
from operator import itemgetter
from pathlib import Path

import edi
import pytest

from tests.conftest import crysta_reference_prefix
from tests.fixtures.project_save.boundaries import (
    agreement,
    bank_angle,
    mixed_project,
    ordinary_position,
    special_position,
)
from tests.fixtures.project_save.reference import six_digits
from tests.fixtures.rank_deficiency.selected_points import (
    intensity_result_generation,
    scan_history,
    scan_pending_history,
    scan_projection,
)
from tests.fixtures.scan_app.build_probe import fingerprint
from tests.fixtures.scan_screen.harness import pinned_browser, prepare_browser_toolchain
from tests.integration.py.test_anisotropic_adps import loop_rows

ROOT = Path(__file__).resolve().parents[3]


@pytest.fixture(scope='module')
def observer(tmp_path_factory):
    receipt_path = os.environ.get('EDI_TRANSACTION_RECEIPT')
    if receipt_path:
        receipt = json.loads(Path(receipt_path).read_text(encoding='utf-8'))
    else:
        directory = tmp_path_factory.mktemp('transaction-build')
        subprocess.run(
            [
                'pixi',
                'run',
                '-e',
                'app',
                'python',
                '-m',
                'tests.fixtures.project_transactions.build',
                '--root',
                str(ROOT),
                '--output',
                str(directory),
                '--sdk',
                str(crysta_reference_prefix()),
            ],
            cwd=ROOT,
            check=True,
        )
        receipt = json.loads((directory / 'observer/receipt.json').read_text(encoding='utf-8'))
    assert receipt['production'] == fingerprint(ROOT), (
        'A transaction receipt must bind the actual production sources under test'
    )
    for name, expected in receipt['fixture'].items():
        path = ROOT / 'tests/fixtures/project_transactions' / name
        assert hashlib.sha256(path.read_bytes()).hexdigest() == expected, (
            'The observation binary must match the exact fixture sources being exercised'
        )
    binary = Path(receipt['binary'])
    assert hashlib.sha256(binary.read_bytes()).hexdigest() == receipt['binary_sha256'], (
        'A transaction gate must execute the source-qualified observation binary'
    )
    for name, expected in receipt['linked'].items():
        assert hashlib.sha256(Path(name).read_bytes()).hexdigest() == expected, (
            'The linked production and SDK artifacts must retain their qualified bytes'
        )
    for name, expected in receipt['sdk'].items():
        assert hashlib.sha256(Path(name).read_bytes()).hexdigest() == expected, (
            'The qualified SDK headers and manifest must retain their compiled input bytes'
        )
    for key in ('original_app_library', 'original_core_library'):
        original = receipt[key]
        assert (
            hashlib.sha256(Path(original['path']).read_bytes()).hexdigest() == original['sha256']
        ), 'Every wrapped archive retains the identity of its original compiled production library'
    original = receipt['original_app_library']
    assert hashlib.sha256(Path(original['path']).read_bytes()).hexdigest() == original['sha256'], (
        'The observation boundary must retain its original production app archive identity'
    )
    return receipt


def observe(observer, group, tmp_path, source=None):
    result = subprocess.run(
        [
            observer['binary'],
            str(source or ROOT / 'tests/fixtures/loop_parameter_ids/line-segment'),
            group,
        ],
        capture_output=True,
        text=True,
        timeout=45,
        check=False,
    )
    (tmp_path / (group.replace('/', '_') + '.log')).write_text(result.stdout + result.stderr)
    assert result.returncode == 0, (
        'Every transaction observation must reach the actual production boundary: ' + result.stderr
    )
    rows = json.loads(result.stdout.splitlines()[-1])
    assert rows, 'A completed transaction group must contain actual observations'
    return rows


def test_newest_open_recent_or_recovery_intent_wins_in_both_completion_orders(observer, tmp_path):
    rows = observe(observer, 'overlap', tmp_path)
    assert len(rows) == 18, (
        'All ordered pairs of Open, Recent and recovery run in both completion orders'
    )
    for row in rows:
        assert row['olderRootRemoved'], (
            'A discarded superseded read removes its own temporary copy'
        )
        assert not row['loadErrors'], 'Superseded reads must be discarded silently'
        expected = ['newer', 'newer'] if row['newerFirst'] else [row['initial'], 'newer']
        assert [state['name'] for state in row['after']] == expected, (
            'Only the newest intent may publish; obsolete reads never replace even briefly: '
            + str(row)
        )


def test_pending_reads_recheck_new_edits_and_refuse_a_different_replacement(observer, tmp_path):
    rows = observe(observer, 'read-edits', tmp_path)
    assert len(rows) == 12, (
        'Every read route covers edits and example, New and desktop replacements'
    )
    for row in rows:
        assert row['olderRootRemoved'], 'A refused late read removes its temporary copy'
        if row['edit']:
            assert len(row['loadErrors']) == 1, (
                'Edits during a read must explain why it was not opened'
            )
            assert 'changed' in row['loadErrors'][0] and 'read' in row['loadErrors'][0], (
                'A late read refusal must explain the live project changed while being read'
            )
        else:
            assert not row['loadErrors'], 'A read for a different project is silently discarded'
        expected = 'different-project' if row['replacement'] else 'edited-while-reading'
        assert row['after'][0]['name'] == expected, (
            'A delayed read must recheck unsaved edits and initiating-project ownership: '
            + str(row)
        )
        assert row['after'][0]['modified'], (
            'Discarding an obsolete read must retain the live project unsaved state'
        )


def test_browser_save_waits_for_durable_success_and_preserves_refused_state(observer, tmp_path):
    rows = observe(observer, 'browser-save', tmp_path)
    assert len(rows) == 10, (
        'Browser, folder and ZIP places cover Save and moving Save as, success and refusal'
    )
    for row in rows:
        assert row['writes'], 'Every available-storage save must reach a held real write callback'
        assert row['finished'] == [row['ok']], (
            'Each durable write acknowledges its outcome once to replacement continuations'
        )
        assert row['pending']['modified'], (
            'A held browser write must leave the live project unsaved until durable success: '
            + str(row)
        )
        assert row['pending']['success'] == 0, 'A pending write must not announce Save success'
        assert row['pending']['drops'] == 0, 'A pending write must not delete recovery'
        if row['moving']:
            assert row['pending']['location'] == row['before']['location'], (
                'Moving Save as must retain the original place while its destination write is held'
            )
        if row['ok']:
            assert not row['after']['modified'], (
                'A confirmed durable write adopts a clean saved state'
            )
            assert row['success'] == 1, 'Exactly one confirmed write announces Save success'
        else:
            assert row['after'] == row['before'], (
                'Refused browser writes retain the working location, origin and unsaved state'
            )
            assert row['success'] == 0, 'A refused write must never announce success'
            assert row['errors'] == 1, 'A refused write must produce one visible failure signal'


def test_old_save_cannot_remove_new_recovery_and_unavailable_storage_is_not_success(
    observer, tmp_path
):
    rows = observe(observer, 'newer-recovery', tmp_path)
    assert len(rows) == 6, 'Every browser place exercises newer edits and unavailable storage'
    for row in rows:
        if row['unavailable'] and row['kind'] == 'browser':
            assert not row['pending']['returned'], (
                'Unavailable storage must not report successful Save to a replacement continuation'
            )
            assert row['after']['modified'], 'Unavailable storage must retain unsaved changes'
        elif row['editedAgain']:
            assert row['newer']['modified'], (
                'The older write overlaps an actual newer unsaved edit'
            )
            assert row['after']['modified'], (
                'Older durable success must not clear a newer unsaved revision'
            )
            assert row['after']['name'] == 'newer-unsaved-edit', (
                'A write completion retains the newer live edit'
            )
            assert row['drops'] == 0, 'An older Save completion must not delete newer recovery'


def test_desktop_refusal_preserves_location_origin_and_unsaved_state_then_retries(
    observer, tmp_path
):
    rows = observe(observer, 'desktop-save', tmp_path)
    assert len(rows) == 9, (
        'Folder, ZIP, example and read-only origins cover both formats and ordinary ZIP Save'
    )
    for row in rows:
        assert not row['result'], 'The independently blocked destination must refuse publication'
        assert row['error'], 'A refused destination must provide an explanation'
        assert row['refused'] == row['before'], (
            'Failed Save retains working path, ZIP location, origin and unsaved state: ' + str(row)
        )
        assert row['retryOk'], (
            'A refused Save must leave the project usable for a successful retry'
        )
        assert not row['afterRetry']['modified'], 'A successful retry commits the saved state'
        assert row['reopened'], 'The successfully retried output must reopen'
        assert row['reopenedName'] == 'unsaved-refusal-edit', (
            'A successful retry retains the exact unsaved edit'
        )


def browser_executables():
    node = shutil.which('node')
    chrome = os.environ.get('CHROME_HEADLESS_SHELL')
    if not chrome:
        prepare_browser_toolchain(dict(os.environ))
        chrome = str(
            pinned_browser(
                Path(os.environ.get('EDI_WASM_TOOLCHAIN', str(Path.home() / '.cache/edi-wasm')))
            )
        )
    assert node and chrome, 'The storage population gate requires pinned Node and real Chromium'
    return node, chrome


def run_untitled_stage_control(scenario):
    node, chrome = browser_executables()
    result = subprocess.run(
        [
            node,
            str(ROOT / 'tests/fixtures/project_transactions/untitled_stage_controls.mjs'),
            str(ROOT),
            chrome,
            scenario,
        ],
        capture_output=True,
        text=True,
        timeout=30,
        check=False,
    )
    assert result.returncode == 0, (
        f'The two browser tabs complete the {scenario} publication control: {result.stderr}'
    )


def test_browser_untitled_stages_keep_independent_claims():
    run_untitled_stage_control('stages')


def test_browser_untitled_teardown_cleans_only_the_orphaned_stage():
    run_untitled_stage_control('teardown')


@pytest.mark.parametrize('mode', ['adopted', 'refused'])
def test_browser_untitled_publication_binds_outcome_to_bytes(mode):
    run_untitled_stage_control(mode)


@pytest.mark.parametrize(
    'scenario',
    [
        'together',
        'appearing',
        'unrecorded',
        'interrupted',
        'again',
        'stale-tab',
        'outside-replacement',
        'outside-removal',
        'carried-member',
        'stale-archive',
        'overlapping-saves',
        'same-file-metadata',
        'same-archive-metadata',
        'missing-member',
        'missing-archive',
        'recovered-removal',
        'added-structure',
        'added-experiment',
        'changed-linked-measurement',
        'changed-scan-measurement',
        'arrived-scan',
        'arrived-scan-beside',
        'arrived-scan-whole',
        'arrived-joint',
        'arrived-linked',
        'arrived-results',
        'arrived-report-settings',
        'arrived-scan-note',
        'arrived-like-scan',
        'arrived-unused-files',
        'arrived-history',
        'arrived-finder',
        'omitted-scan-added',
        'omitted-scan-edited',
        'omitted-scan-removed',
        'omitted-hidden-scan-added',
        'omitted-link-added',
        'omitted-link-edited',
        'omitted-link-removed',
        'omitted-notes-added',
        'omitted-neighbor-added',
        'omitted-neighbor-edited',
        'omitted-neighbor-removed',
        'omitted-git-config-edited',
        'omitted-git-index-added',
        'omitted-finder-added',
    ],
)
def test_browser_new_folder_publication(scenario):
    node, chrome = browser_executables()
    result = subprocess.run(
        [
            node,
            str(ROOT / 'tests/fixtures/project_transactions/new_folder_controls.mjs'),
            str(ROOT),
            chrome,
            scenario,
        ],
        capture_output=True,
        text=True,
        timeout=30,
        check=False,
    )
    assert result.returncode == 0, (
        f'The browser must preserve the correct project folder in the {scenario} case: '
        + result.stderr
    )


@pytest.mark.parametrize('mode', ['adopted', 'refused'])
def test_untitled_browser_guard_settles_once_for_ordinary_publication(observer, tmp_path, mode):
    (row,) = observe(observer, f'untitled-publication/{mode}', tmp_path)
    assert row['mode'] == mode and row['pending'] and row['ids'], (
        'The original naming request waits for its own storage answer before settling'
    )
    committed = mode == 'adopted'
    assert row['durable'] is committed and row['states'] == [
        'saved' if committed else 'refused'
    ], 'Exactly one settlement agrees with the independently observed storage result'
    assert row['title'] == ('Snapshot at the time of Save' if committed else ''), (
        'The saved outcome names the actual snapshot and refusal leaves no durable project'
    )
    assert row['visible'] is (not committed) and row['modified'] is (not committed), (
        'Only adopting the durable snapshot releases Quit and clears the unsaved state'
    )
    assert not row['reopened'], 'Settlement never reopens the original Quit prompt'


def browser_receipt(tmp_path, *, cleanup=None):
    node, chrome = browser_executables()
    source = ROOT / 'tests/fixtures/loop_parameter_ids/line-segment'
    expected = {
        path.relative_to(source).as_posix(): base64.b64encode(path.read_bytes()).decode()
        for path in source.rglob('*')
        if path.is_file()
    }
    inputs = tmp_path / 'input.json'
    inputs.write_text(json.dumps(expected), encoding='utf-8')
    output = tmp_path / 'output.json'
    result = subprocess.run(
        [
            node,
            str(ROOT / 'tests/fixtures/project_transactions/storage.mjs'),
            str(ROOT),
            str(inputs),
            str(output),
            chrome,
            cleanup or 'population',
        ],
        capture_output=True,
        text=True,
        timeout=30,
        check=False,
    )
    assert result.returncode == 0, (
        'Actual browser storage entry points must finish: ' + result.stderr
    )
    receipt = json.loads(output.read_text(encoding='utf-8'))
    return receipt, expected


def test_browser_save_replaces_old_entities_and_preserves_unrelated_destination_content(
    tmp_path,
):
    receipt, expected = browser_receipt(tmp_path)
    assert receipt['written']['ok'], 'The real browser must confirm destination write success'
    actual = receipt['actual']
    for name, value in expected.items():
        assert actual.get(name) == value, 'Every saved source member retains its complete bytes'
    assert 'structures/obsolete.edi' not in actual, (
        'Save must remove obsolete structure documents from the opened project'
    )
    assert 'experiments/obsolete.edi' not in actual, (
        'Save must remove obsolete experiment documents from the opened project'
    )
    unrelated = {
        'keep.txt': base64.b64encode(b'independent unrelated content').decode(),
        'photos/keep.txt': base64.b64encode(b'independent nested content').decode(),
    }
    assert actual == {**expected, **unrelated}, (
        'Replacing the project population must preserve every unrelated destination file'
    )
    reopened = tmp_path / 'reopened'
    for name, value in actual.items():
        path = reopened / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(base64.b64decode(value))
    original = edi.Project.load(ROOT / 'tests/fixtures/loop_parameter_ids/line-segment')
    loaded = edi.Project.load(reopened)
    assert loaded.name == original.name, (
        'The written destination must reopen with the source identity'
    )
    assert len(loaded.structures) == len(original.structures), (
        'Reopening must load exactly the source structures'
    )
    assert len(loaded.experiments) == len(original.experiments), (
        'Reopening must load exactly the source experiments'
    )


def test_save_choice_releases_replacement_or_quit_only_after_durable_success(observer, tmp_path):
    rows = observe(observer, 'continuation', tmp_path)
    assert len(rows) == 8, (
        'Replacement and quit cover delayed success, failure, newer edits and unavailable storage'
    )
    for row in rows:
        assert row['firstPick']['ok'] is (row['stage'] != 'list'), (
            'An unreadable listing refuses Open before Save, while write faults reach Save'
        )
        pending = row['pending']
        assert pending['name'] == 'continuation-unsaved', (
            'The real unsaved-changes Save action retains the project while its write is held'
        )
        assert pending['modified'], (
            'A Save choice must retain unsaved state before durable success'
        )
        assert pending['visible'], 'Quit must not close the window before durable success'
        assert not pending['quitting'], 'A pending or unavailable write must not authorize quit'
        after = row['after']
        if row['changed']:
            assert row['edited'], 'The held write must overlap an actual later edit'
            assert after['name'] == 'changed-after-Save-choice', (
                'A continuation must retain edits made after the user chose Save'
            )
            assert after['modified'], 'A continuation must retain the newer unsaved revision'
            assert after['question'], 'An edit made during Save must be asked about again'
        elif not row['ok'] or row['unavailable']:
            assert after['name'] == 'continuation-unsaved', (
                'Failed or unavailable storage must never release replacement or quit'
            )
            assert after['modified'], 'Refused Save retains unsaved state'
            assert after['visible'], 'Refused Save retains the open window'
            assert not after['quitting'], 'Refused Save cannot authorize quitting'
        elif row['quit']:
            assert after['quitting'], 'Confirmed durable success may release the requested quit'
            assert not after['visible'], 'Confirmed quit actually closes the real window'
        else:
            assert not after['name'], (
                'Confirmed durable success releases the requested replacement'
            )


def test_archive_links_keep_lexical_member_identity_or_refuse_with_an_explanation(
    observer, tmp_path
):
    rows = observe(observer, 'archive-links', tmp_path)
    assert len(rows) == 4, (
        'The shared archive writer exercises internal, external, folder and broken links'
    )
    for row in rows:
        if row['kind'] in {'directory', 'broken'}:
            assert not row['ok'], 'A folder or broken link must refuse the whole archive'
            assert row['error'], 'An unsupported link must provide an explanatory refusal'
            continue
        assert row['ok'], (
            'A regular file link must be carried under its lexical project member name'
        )
        with zipfile.ZipFile(io.BytesIO(base64.b64decode(row['archive']))) as archive:
            names = archive.namelist()
            assert len(names) == len(set(names)), 'Every archive output member must be unique'
            assert all(
                not Path(name).is_absolute() and '..' not in Path(name).parts for name in names
            ), 'Every output member must remain lexically contained in the project'
            assert 'reports/alias.html' in names, (
                'The link must retain its own name in the archive'
            )
            expected = (
                b'independent report bytes\n'
                if row['kind'] == 'internal'
                else b'independent external bytes\n'
            )
            assert archive.read('reports/alias.html') == expected, (
                'The linked file must retain its independently authored bytes'
            )


def test_discard_during_a_pending_recovery_write_cannot_resurrect_recovery(tmp_path):
    receipt, _ = browser_receipt(tmp_path)
    race = receipt['recoveryRace']
    assert not race['discardedBeforeWriteSettled'], (
        'Discard must order after an already-started recovery write for the same place'
    )
    assert not race['recoveryPresent'], (
        'A recovery write held across Discard must never resurrect the discarded recovery'
    )


@pytest.mark.parametrize(
    ('stage', 'category', 'error'),
    [
        (stage, category, error)
        for category in ('structures', 'experiments')
        for stage, errors in (
            (
                'remove',
                (
                    'NotAllowedError',
                    'NoModificationAllowedError',
                    'UnknownError',
                    'Error',
                    'NotFoundError',
                ),
            ),
            ('lookup', ('NotAllowedError', 'UnknownError')),
            ('list', ('NotAllowedError', 'UnknownError')),
        )
        for error in errors
    ],
)
def test_required_browser_cleanup_failures_retain_inventory_and_retry(
    tmp_path, stage, category, error
):
    receipt, expected = browser_receipt(tmp_path, cleanup=f'cleanup:{stage}:{category}:{error}')
    rows = receipt['cleanup']
    assert [(r['stage'], r['category'], r['error']) for r in rows] == [(stage, category, error)], (
        'Each cleanup fault reaches its independently selected real browser handle boundary'
    )
    for row in rows:
        missing = row['stage'] == 'remove' and row['error'] == 'NotFoundError'
        assert row['first']['ok'] is missing, (
            'Only a proven missing entry permits cleanup to acknowledge success: ' + str(row)
        )
        assert row['attemptsBeforeRetry'] > 0, (
            'Every cleanup fault reaches an actual browser handle operation'
        )
        if row['stage'] in {'lookup', 'remove'} and not missing:
            assert row['knownAfter'] == row['knownBefore'], (
                'A failed cleanup retains the old known population for retry'
            )
            assert row['revisionAfter'] == row['revisionBefore'], (
                'A failed cleanup leaves the opened project record at its prior saved revision'
            )
            assert row['attemptsAfterRetry'] > row['attemptsBeforeRetry'], (
                'Retry must attempt the previously refused removal again'
            )
        assert row['retry']['ok'], 'Removing the injected fault permits the next real write'
        assert row['members'] == sorted([*expected, 'keep.txt']), (
            'A successful retry removes obsolete entities and preserves unrelated content'
        )
        assert row['knownAfterRetry'] == sorted(expected), (
            'Only successful reconciliation replaces the known saved population'
        )


@pytest.mark.parametrize('kind', ['folder', 'zip'])
@pytest.mark.parametrize('second', ['save', 'move-folder', 'move-zip'])
@pytest.mark.parametrize('first_ok', [False, True])
@pytest.mark.parametrize('second_first', [False, True])
@pytest.mark.parametrize('second_ok', [False, True])
def test_pending_moving_save_refuses_every_competing_save_intent(
    observer, tmp_path, kind, second, first_ok, second_first, second_ok
):
    group = (
        f'save-conflict/{kind}/{second}/{int(first_ok)}/'
        f'{int(second_first)}/{int(second_ok)}/0/none'
    )
    row = observe(observer, group, tmp_path)[0]
    assert row['secondJobs'] == 0, (
        'A held moving save refuses both another destination picker and an ordinary write'
    )
    if second == 'save':
        assert not row['secondReturned'], 'A competing ordinary Save must explicitly refuse'
    assert row['afterSecond'] == row['pending'], (
        'A refused overlapping save changes no live scientific state or working place'
    )
    assert row['nextReturned'], 'Save authority is released after either first-write outcome'
    assert row['nextReached'], 'The next Save reaches a real write after settlement'
    assert not row['final']['modified'], 'The successfully retried next Save commits its revision'


@pytest.mark.parametrize('kind', ['folder', 'zip'])
@pytest.mark.parametrize('ok', [False, True])
def test_edit_during_moving_save_keeps_new_values_and_recovery(observer, tmp_path, kind, ok):
    row = observe(observer, f'save-conflict/{kind}/none/{int(ok)}/0/0/1/none', tmp_path)[0]
    assert row['edited']['modified'], 'The held write overlaps a genuinely newer unsaved edit'
    assert row['completed']['modified'], 'Older completion must retain the newer unsaved revision'
    assert row['completed']['parameters'] == row['edited']['parameters'], (
        'An older write cannot overwrite the new high-precision coordinate or uncertainty'
    )
    assert row['completed']['name'] == 'edited-during-moving-save', (
        'An older write cannot overwrite metadata edited while publication was held'
    )
    assert not row['drops'], 'The older completion cannot remove recovery for a newer revision'
    assert row['completed']['location'] == row['before']['location'], (
        'A local edit during publication keeps the original durable location'
    )
    assert row['completed']['path'] == row['before']['path'], (
        'A local edit during publication keeps the original working folder'
    )
    if ok:
        assert any('unsaved' in message.casefold() for message in row['messages']), (
            'A place written before a local refusal reports that the project stays unsaved'
        )
    assert row['nextReturned'], 'An edited held move releases save authority when it settles'
    assert row['nextReached'], 'The newer revision can actually be saved after settlement'
    assert not row['final']['modified'], 'The next durable success commits the newer revision'


@pytest.mark.parametrize('kind', ['folder', 'zip'])
@pytest.mark.parametrize('ok', [False, True])
@pytest.mark.parametrize('replacement', ['desktop', 'example', 'new'])
def test_late_moving_save_answer_cannot_change_a_replacement_project(
    observer, tmp_path, kind, ok, replacement
):
    row = observe(observer, f'save-conflict/{kind}/none/{int(ok)}/0/0/0/{replacement}', tmp_path)[
        0
    ]
    assert row['completed'] == row['replacementBefore'], (
        'An obsolete save answer changes no value, metadata, array, location or modified flag '
        'of a replacement project'
    )


@pytest.mark.parametrize('dirty', [False, True], ids=['clean', 'dirty'])
@pytest.mark.parametrize(
    ('route', 'kind'),
    [
        ('zip-as-missing', 'folder'),
        ('zip-as-blocked', 'folder'),
        ('zip-save', 'zip'),
        ('web-save', 'browser'),
        ('web-save', 'folder'),
        ('web-save', 'zip'),
        ('web-move', 'folder'),
        ('web-move', 'zip'),
    ],
)
def test_failed_publication_restores_the_complete_high_precision_live_snapshot(
    observer, tmp_path, route, kind, dirty
):
    group = f'rollback/{route}/{kind}/' + ('dirty' if dirty else 'clean')
    row = observe(observer, group, tmp_path)[0]
    assert row['before']['modified'] is dirty, (
        'Rollback covers both a genuinely clean origin and an already unsaved edit'
    )
    assert any(
        p['value'] == 1.23456789 and not p['free'] and not p['uncertainty']
        for p in row['before']['parameters']
    ), (
        'The pre-publication snapshot includes a no-su fixed value '
        'actually moved by six-digit rounding'
    )
    assert any(bank.get('calculated') for bank in row['before']['scientific']['banks']), (
        'Rollback starts with actual calculated arrays, not an uncalculated placeholder'
    )
    assert row['refused'] == row['before'], (
        'Failed publication restores exact live values, uncertainties, metadata, arrays, '
        'shown arrays, location and modified flag'
    )
    assert row['retry'], 'Removing the independent publication fault permits a real retry'
    assert not row['afterRetry']['modified'], 'The successful retry commits its durable snapshot'
    assert any(p['value'] == 1.23457 for p in row['afterRetry']['parameters']), (
        'Successful retry adopts the independently rounded six-digit witness'
    )


@pytest.mark.parametrize('kind', ['folder', 'zip'])
@pytest.mark.parametrize(
    'intents',
    [(first, second) for first in ('save', 'move', 'copy') for second in ('save', 'move', 'copy')],
)
@pytest.mark.parametrize('first_ok', [False, True])
@pytest.mark.parametrize('second_first', [False, True])
@pytest.mark.parametrize('second_ok', [False, True])
def test_all_save_intents_share_authority_even_when_the_picker_aliases_the_current_place(
    observer, tmp_path, kind, intents, first_ok, second_first, second_ok
):
    first, second = intents
    group = (
        f'save-alias-{first}/{kind}/{second}/{int(first_ok)}/'
        f'{int(second_first)}/{int(second_ok)}/0/none'
    )
    row = observe(observer, group, tmp_path)[0]
    assert row['secondJobs'] == 0, (
        'Save, moving Save as and Save a copy share one authority even with a new key '
        'for the current physical folder or ZIP'
    )
    assert row['afterSecond'] == row['edited'], (
        'Every refused competing intent leaves the newer live revision completely unchanged'
    )
    if second == 'save':
        assert not row['secondReturned'], 'A refused competing Save returns failure'
    assert row['thirdJobs'] == 0, (
        'Refusing an overlap retains the first write authority against another intent or format'
    )
    if row['third'] == 'save':
        assert not row['thirdReturned'], 'A refused third ordinary Save returns failure'
    assert row['afterThird'] == row['edited'], (
        'A second refusal changes no live values, arrays, metadata or working place'
    )
    if first_ok and first != 'copy':
        assert not row['completed']['modified'], (
            'A successful unchanged owned Save or moving Save as commits the first revision'
        )
    if not row['completed']['modified']:
        assert row['firstDurableParameters'] == row['completed']['parameters'], (
            'After settlement, a clean live project matches its actual durable place'
        )
    if not first_ok:
        assert row['completed'] == row['pending'], (
            'A refused first write preserves the exact live revision and working place'
        )
    assert row['nextReturned'], 'Either first-write outcome releases authority for another Save'
    assert row['nextReached'], 'The next Save reaches the actual write boundary'
    assert not row['final']['modified'], 'A completed next Save is clean'
    assert row['durableParameters'], 'The acknowledged place contains a real reopenable model'
    assert row['durableParameters'] == row['final']['parameters'], (
        'A clean project agrees with the last acknowledged immutable payload in its durable place'
    )


@pytest.mark.parametrize('kind', ['folder', 'zip'])
@pytest.mark.parametrize(
    'intents',
    [(first, second) for first in ('save', 'move', 'copy') for second in ('save', 'move', 'copy')],
)
@pytest.mark.parametrize('first_ok', [False, True])
@pytest.mark.parametrize('second_first', [False, True])
@pytest.mark.parametrize('second_ok', [False, True])
def test_write_authority_survives_replacement_even_with_distinct_keys_for_one_physical_place(
    observer, tmp_path, kind, intents, first_ok, second_first, second_ok
):
    first, second = intents
    group = (
        f'save-replaced-{first}/{kind}/{second}/{int(first_ok)}/'
        f'{int(second_first)}/{int(second_ok)}/0/Recent'
    )
    check_replacement_authority(observe(observer, group, tmp_path)[0])


@pytest.mark.parametrize('replacement', ['Open', 'recovery', 'desktop', 'example', 'new'])
@pytest.mark.parametrize('first', ['save', 'move', 'copy'])
def test_every_project_replacement_route_retains_the_owned_write_token(
    observer, tmp_path, replacement, first
):
    second = {'save': 'copy', 'move': 'save', 'copy': 'move'}[first]
    group = f'save-replaced-{first}/folder/{second}/1/1/1/0/{replacement}'
    check_replacement_authority(observe(observer, group, tmp_path)[0])


def check_replacement_authority(row):
    assert row['replacementBefore']['name'] == 'edited-replacement-revision', (
        'Every replacement route receives a real metadata edit while the old write is held'
    )
    assert row['replacementHasStructure'] is (row['replacement'] != 'new'), (
        'New remains an empty project while the other authored replacement routes retain a cell'
    )
    if row['replacementHasStructure']:
        assert any(
            p['path'].endswith('cell.length_a') and p['value'].hex() == (1.45678901).hex()
            for p in row['replacementBefore']['parameters']
        ), 'Every replacement with a structure receives the exact unrounded cell edit'
    assert row['secondJobs'] == 0, (
        'Replacing a project preserves the session-owned write token against Save, '
        'moving Save as and copy, even when a new key names the same physical place'
    )
    if row['second'] == 'save':
        assert not row['secondReturned'], (
            'A held write token refuses ordinary Save after replacement'
        )
    assert row['afterSecond'] == row['replacementBefore'], (
        'A refused write never changes the replacement project or its working place'
    )
    assert row['thirdJobs'] == 0, (
        'Refusing a competing write never releases the old token for another intent or format'
    )
    assert row['afterThird'] == row['replacementBefore'], (
        'A second refusal preserves all replacement values, arrays, metadata and modified state'
    )
    assert row['completed'] == row['replacementBefore'], (
        'Only the owned completion releases the old token; its late answer never adopts, '
        'moves, cleans or otherwise changes the replacement project'
    )
    assert row['nextReturned'], 'The owned completion releases the token after either outcome'
    assert row['nextReached'], 'A replacement can write after the earlier owned write has settled'
    assert not row['final']['modified'], (
        'A later acknowledged Save commits the replacement revision'
    )
    assert row['durableParameters'] == row['final']['parameters'], (
        'Ordered writes leave a clean replacement equal to the actual last durable payload'
    )
    assert [
        name.strip('"')
        for name in re.findall(r'(?m)^_metadata\.name[ \t]+(.+)$', row['durableRecord'])
    ] == [row['final']['name']], (
        'The last durable payload holds the replacement metadata even when New has no parameters'
    )
    if not row['replacementHasStructure']:
        assert not row['final']['parameters'], 'An empty New project gains no invented parameters'
        assert not any(
            name.startswith(('structures/', 'experiments/')) for name in row['durableMembers']
        ), 'The final empty New payload contains no stale structure or experiment files'


@pytest.mark.parametrize(
    'route',
    [
        'zip-save',
        'zip-as',
        'zip-copy',
        'folder-as',
        'folder-copy',
        'folder-copy-current',
        'zip-copy-current',
        'web-save-browser',
        'web-save-folder',
        'web-save-zip',
        'web-move-folder',
        'web-move-zip',
        'web-copy-folder',
        'web-copy-zip',
    ],
)
def test_a_running_fit_refuses_every_save_before_staging_or_publication(observer, tmp_path, route):
    row = observe(observer, f'fit-save/{route}/already', tmp_path)[0]
    assert row['runningReached'], 'The refusal is observed while a real fit is running'
    assert not row['returned'], 'A running fit refuses the requested save'
    assert row['after'] == row['before'], (
        'A refused save during fitting changes no values, arrays, metadata or working place'
    )
    assert row['jobs'] == 0, 'A running fit starts no picker, browser write or recovery write'
    assert row['publications'] == 0, 'A running fit publishes no archive'
    assert row['stages'] == 0, 'A running fit creates no staging folder'
    assert row['folderUnchanged'], 'Refusal leaves all existing working-folder bytes unchanged'
    assert row['archiveUnchanged'], 'Refusal leaves the existing ZIP bytes unchanged'
    assert not row['destinationCreated'], 'Refusal publishes no new Save as destination'


@pytest.mark.parametrize(
    'route',
    [
        'web-save-browser',
        'web-save-folder',
        'web-save-zip',
        'web-move-folder',
        'web-move-zip',
        'web-copy-folder',
        'web-copy-zip',
    ],
)
def test_a_fit_requested_during_a_held_browser_save_is_refused_before_start(
    observer, tmp_path, route
):
    row = observe(observer, f'fit-save/{route}/during', tmp_path)[0]
    assert not row['runningReached'] and row['fitRefusals'] > 0, (
        'A held Save fences the actual Fit entry with a visible refusal '
        'before any optimizer starts'
    )
    assert row['before'] == row['heldBefore'], (
        'The refused Fit cannot change parameters, scientific results, '
        'dirty state or save location'
    )
    if route.startswith('web-copy'):
        assert row['after'] == row['before'] and row['after']['modified'], (
            'A completed copy retains the dirty original model and its original working location'
        )
    else:
        assert not row['after']['modified'], (
            'Once its actual write acknowledges success, the original held Save completes cleanly'
        )
    assert row['after']['parameters'], (
        'Successful adoption retains the original saved scientific model after refusing Fit'
    )


@pytest.mark.parametrize('route', ['zip-save', 'zip-as'])
def test_successful_desktop_zip_publication_uses_exactly_one_staged_snapshot(
    observer, tmp_path, route
):
    row = observe(observer, f'fit-save/{route}/success', tmp_path)[0]
    assert row['returned'], 'The independent writable ZIP destination accepts Save'
    assert row['publications'] == 1, 'A desktop ZIP save publishes exactly one archive'
    assert len(row['sources']) == 1, 'The one archive delegates to the actual production writer'
    assert row['after']['path'] == row['sources'][0], (
        'The open project works in the same staged snapshot used for the archive'
    )
    assert row['after']['parameters'] == row['archivedParameters'], (
        'The adopted live values, uncertainties and free flags equal an independent archive reopen'
    )
    assert not row['after']['modified'], 'Successful publication commits the adopted snapshot'


@pytest.mark.parametrize('dirty', [False, True], ids=['clean', 'dirty'])
@pytest.mark.parametrize(
    ('route', 'kind'),
    [
        ('zip-save', 'zip'),
        ('zip-as', 'folder'),
        ('web-save', 'browser'),
        ('web-save', 'folder'),
        ('web-save', 'zip'),
        ('web-move', 'folder'),
        ('web-move', 'zip'),
    ],
)
def test_publication_is_followed_only_by_an_infallible_prepared_live_commit(
    observer, tmp_path, route, kind, dirty
):
    group = f'after-publication/{route}/{kind}/' + ('dirty' if dirty else 'clean')
    row = observe(observer, group, tmp_path)[0]
    check_publication_commit(row, dirty)


@pytest.mark.parametrize('dirty', [False, True], ids=['clean', 'dirty'])
@pytest.mark.parametrize(
    ('route', 'kind'), [('zip-as', 'folder'), ('web-save', 'folder'), ('web-move', 'folder')]
)
def test_scan_bookkeeping_finishes_before_publication_and_preserves_the_prepared_snapshot(
    observer, tmp_path, route, kind, dirty
):
    source = ROOT / 'tests/fixtures/scan_template/project'
    group = f'after-publication/{route}/{kind}/' + ('dirty' if dirty else 'clean')
    row = observe(observer, group, tmp_path, source)[0]
    check_publication_commit(row, dirty)


def check_publication_commit(row, dirty):
    assert row['before']['modified'] is dirty, (
        'Post-publication observations start with both clean and dirty exact-value projects'
    )
    assert row['published'], (
        'The injected refusal becomes active only after actual durable success'
    )
    assert not row['exception'], 'No fallible post-publication operation escapes the save caller'
    assert not row['calls'], (
        'All fallible load, write and file-based adoption work finishes before durable publication'
    )
    assert row['returned'], (
        'An acknowledged unchanged save commits its fully prepared live snapshot'
    )
    assert row['ownFolderExists'], 'The live project never points into a removed staging folder'
    assert row['ownFolderReadable'], 'The live working folder remains a valid reopenable project'
    assert not row['after']['modified'], 'The successfully published unchanged snapshot is clean'
    assert row['after']['parameters'] == row['publishedParameters'], (
        'The prepared live values and uncertainties equal the actual durable published snapshot'
    )

    assert row['snapshotMatches'], (
        'The live working folder retains exactly the files and scientific metadata '
        'of the immutable published snapshot, including scan bookkeeping'
    )


@pytest.mark.parametrize('kind', ['line-segment', 'polynomial', 'chebyshev'])
@pytest.mark.parametrize('web', [False, True], ids=['desktop', 'web'])
@pytest.mark.parametrize('empty', [False, True], ids=['points', 'empty'])
@pytest.mark.parametrize('provenance', ['stale', 'absent'])
def test_app_save_to_preserves_every_due_background_cell_and_publishes_only_current_arrays(
    observer, tmp_path, web, empty, provenance, kind
):

    source = mixed_project(tmp_path / 'input', empty=empty, provenance=provenance, kind=kind)
    row = observe(observer, 'mixed-web' if web else 'mixed-desktop', tmp_path, source)[0]
    assert not row['error'], 'The independently valid mixed-bank project accepts Save to'
    expected = copy.deepcopy(row['before'])

    def rounded_bits(value):
        number = struct.unpack('>d', int(value, 16).to_bytes(8, 'big'))[0]
        return format(struct.unpack('>Q', struct.pack('>d', six_digits(number)))[0], 'x')

    for point in expected['points']:
        point['value'] = rounded_bits(point['value'])
    for term in expected['terms']:
        term['value'] = rounded_bits(term['value'])
    expected.pop('pointsDigest')
    for stage in ('immediate', 'after', 'file'):
        actual = {key: value for key, value in row[stage].items() if key != 'pointsDigest'}
        assert actual == expected, (
            'Save rounds and adopts due ordinary values without estimating; row identities, '
            'free flags, settings, mode, absent constants and raw input provenance are retained'
        )
    assert row['livePointsCoherent'], 'The live due digest matches its rounded adopted rows'
    assert row['filePointsCoherent'], 'The reopened due digest matches its written rounded rows'
    assert row['after']['pointsDigest'] == row['file']['pointsDigest'], (
        'The file and adopted live due background share the same reconciled points digest'
    )

    _check_deferred_due_arrays(row, kind)
    assert row['shownBefore']['current']['calculated'], (
        'The app-array observation reaches a populated actual current-bank PatternModel'
    )
    assert row['inputs'] == ([1.23457, 1.23457] if kind == 'line-segment' else [1.23457]), (
        'The current bank adopts independently rounded six-digit background inputs'
    )
    assert row['liveCurrent'] == [1.23457] * 4, (
        'Zero scale and rounded constant background independently fix the live pattern'
    )
    file_current = [
        float(cell['_data.intensity_calc']) for cell in loop_rows(row['currentFile'], '_data')
    ]
    assert file_current == row['liveCurrent'], (
        'The actual saved file column and live current pattern agree'
    )
    assert row['freshCurrent'] == row['liveCurrent'], (
        'A fresh reopen and calculation agrees with the saved current pattern'
    )
    expected_bits = format(struct.unpack('>Q', struct.pack('>d', 1.23457))[0], 'x')
    assert row['shownAfter']['current']['calculated'] == [expected_bits] * 4, (
        'The actual app PatternModel publishes the rounded current-bank calculated columns'
    )
    records = loop_rows(row['analysis'], '_fit_result_bank')
    current = next((r for r in records if r['_fit_result_bank.experiment_id'] == 'current'), None)
    assert current is not None, 'The current bank retains its real persisted agreement record'
    live = next(bank for bank in row['scientificAfter']['banks'] if bank['name'] == 'current')
    stored = next(bank for bank in row['fileScience']['banks'] if bank['name'] == 'current')
    fresh = next(bank for bank in row['freshScience']['banks'] if bank['name'] == 'current')
    for name in ('rp', 'rwp', 'chi'):
        assert live[name] == stored[name], (
            'Live current-bank agreement factors equal the written ones'
        )
        fresh_value = struct.unpack('>d', int(fresh[name], 16).to_bytes(8, 'big'))[0]
        stored_value = struct.unpack('>d', int(stored[name], 16).to_bytes(8, 'big'))[0]
        assert float(format(fresh_value, '.6g')) == stored_value, (
            'Fresh current-bank factors agree at the independent six-digit saved precision'
        )
    for key, value in agreement(1.23457).items():
        assert float(current['_fit_result_bank.' + key]) == pytest.approx(
            float(format(value, '.6g')), rel=1e-12
        ), 'Saved current-bank factors match independent weighted residuals of the rounded pattern'


def _check_deferred_due_arrays(row, kind):
    # Closed forms from the independent FullProf background reference:
    # polynomial u=x/Bkpos-1; Chebyshev z=(2*x-lo-hi)/(hi-lo).
    # Structure scale is zero in the authored witness, so both columns are background.
    def number(value):
        return struct.unpack('>d', int(value, 16).to_bytes(8, 'big'))[0]

    def from_saved_points(x):
        bank = row['file']
        if kind == 'line-segment':
            if not bank['points']:
                return 0.0
            left, right = bank['points']
            fraction = (x - number(left['position'])) / (
                number(right['position']) - number(left['position'])
            )
            return number(left['value']) + fraction * (
                number(right['value']) - number(left['value'])
            )
        if not bank['terms']:
            return 0.0
        coordinate = (
            x / number(bank['origin']) - 1
            if kind == 'polynomial'
            else (2 * x - number(bank['minimum']) - number(bank['maximum']))
            / (number(bank['maximum']) - number(bank['minimum']))
        )
        assert all(term['order'] in {0, 1} for term in bank['terms']), (
            'The saved-points reference exercises the authored constant and linear basis'
        )
        return math.fsum(
            number(term['value']) * (1 if term['order'] == 0 else coordinate)
            for term in bank['terms']
        )

    links = loop_rows(row['dueFile'], '_linked_structure')
    assert links, 'The independent deferred witness retains its actual structure links'
    assert all(float(link['_linked_structure.scale']) == 0 for link in links), (
        'Zero saved structure scales make both due columns exactly their own background'
    )
    saved_due = loop_rows(row['dueFile'], '_data')
    assert len(saved_due) == 4, 'The due file writes every independently authored measured row'
    reference = [from_saved_points(float(cells['_data.two_theta'])) for cells in saved_due]
    live_due = next(bank for bank in row['scientificAfter']['banks'] if bank['name'] == 'due')
    fresh_due = next(bank for bank in row['freshDueScience']['banks'] if bank['name'] == 'due')
    for column, tag in [('calculated', 'intensity_calc'), ('background', 'intensity_bkg')]:
        published = row['shownAfter']['due'][column]
        assert len(published) == len(reference), (
            'A current deferred due calculation is published on every actual PatternModel row'
        )
        values = [number(value) for value in published]
        assert values == pytest.approx(
            reference, rel=32 * math.ulp(1.0), abs=32 * math.ulp(1.0)
        ), 'Published due arrays independently evaluate their own saved points without estimation'
        file_values = [float(cells['_data.' + tag]) for cells in saved_due]
        assert file_values == [six_digits(value) for value in reference], (
            'Written due columns independently round the saved-points calculation'
        )
        assert [six_digits(value) for value in values] == file_values, (
            'Published due arrays and saved columns agree at the declared written precision'
        )
        assert published == live_due[column], (
            'The actual PatternModel publishes the live current deferred due calculation'
        )
        assert published == fresh_due[column], (
            'A fresh explicitly deferred saved-input calculation reproduces published due arrays'
        )
    assert row['freshDueBackground'] == row['file'], (
        'A fresh deferred calculation keeps every due background cell and raw provenance exactly'
    )


@pytest.mark.parametrize('kind', ['special', 'ordinary', 'bank-normal', 'bank-exact'])
@pytest.mark.parametrize('surface', ['field', 'Text'])
def test_actual_app_fields_and_text_decode_to_exact_save_policy_values(
    observer, tmp_path, kind, surface
):

    if kind == 'special':
        source = special_position(tmp_path / 'input')
        names = ('fract_x', 'fract_y', 'fract_z')
        expected = [1 / 3, 2 / 3, 1 / 4]
    elif kind == 'ordinary':
        source = ordinary_position(tmp_path / 'input')
        names, expected = ('fract_x',), [0.123457]
    else:
        source = bank_angle(tmp_path / 'input', exact=kind == 'bank-exact')
        names = ('setup_twotheta_bank',)
        expected = [94.90931761529106 if kind == 'bank-exact' else 94.9093]
    row = observe(observer, 'exact-fields', tmp_path, source)[0]
    if surface == 'field':
        actual = []
        for name in names:
            fields = [
                item
                for item in row['fields']
                if item['name'] == name
                and (item['block'] == 'bank' if kind.startswith('bank') else item['row'] == 'A')
            ]
            assert len(fields) == 1, (
                'The native QML field binds exactly one independently named live item'
            )
            item = fields[0]
            assert item['text'], 'The actual ParameterField displays a nonempty native text value'
            assert not item['fileSu'], 'Fixed and symmetry-fixed fields invent no uncertainty'
            actual.append(float(Fraction(item['text'])))
            assert float(Fraction(item['editText'])).hex() == expected[len(actual) - 1].hex(), (
                'Focusing a field retains the exact same saved-policy value'
            )
    elif kind.startswith('bank'):
        match = re.search(r'(?m)^_instrument.setup_twotheta_bank\s+(\S+)', row['experimentText'])
        assert match is not None, 'The real Experiment Text tab exposes its bank-angle file token'
        actual = [float(match[1])]
    else:
        atoms = loop_rows(row['structureText'], '_atom_site')
        atom = next((a for a in atoms if a['_atom_site.id'] == 'A'), None)
        assert atom is not None, 'The real Structure Text tab retains the authored atom A'
        actual = [float(atom['_atom_site.' + name]) for name in names]
    assert [value.hex() for value in actual] == [value.hex() for value in expected], (
        'The actual app surface decodes to canonical thirds, six-digit ordinary values '
        'or the full-precision bank angle under the all-exact fallback'
    )


@pytest.mark.parametrize('route', ['save', 'move'])
@pytest.mark.parametrize('boundary', ['readback', 'second-write'])
@pytest.mark.parametrize('initial', ['clean', 'dirty'])
def test_late_folder_refusal_keeps_published_place_explicitly_unsaved_and_retryable(
    observer, tmp_path, route, boundary, initial
):
    row = observe(observer, f'late-folder/{route}/{boundary}/{initial}', tmp_path)[0]
    before, refused = row['before'], row['refused']
    assert row['filesExist'], 'The late refusal occurs after an actual first folder publication'
    assert row['writes'] == (1 if boundary == 'readback' else 2), (
        'The selected refusal reaches readback or the second delegated writer, not initial Save'
    )
    assert not row['returned'], 'A late scientific refusal cannot announce a successful Save'
    assert refused['modified'], (
        'A published folder with unfinished adoption remains explicitly unsaved'
    )
    assert refused['path'] == row['destination'], (
        'After the first publication the open project works in the written folder even on refusal'
    )
    assert row['firstWriteKept'], (
        'A refused later step keeps the complete first-published folder bytes'
    )
    assert refused['name'] == before['name'], (
        'A late refusal preserves the project identity and edits'
    )
    for field in ('banks', 'fit'):
        assert refused['scientific'][field] == before['scientific'][field], (
            'Late refusal preserves held results and complete agreement records: ' + field
        )
    expected = copy.deepcopy(before['parameters'])
    if boundary == 'second-write':
        for parameter in expected:
            # Only ordinary absent/zero-s.u. values are authored in this fixture.
            parameter['value'] = six_digits(parameter['value'])
    assert refused['parameters'] == expected, (
        'Readback keeps exact inputs; second-write refusal keeps the first-adopted values'
    )
    for key in ('title', 'description', 'authors', 'created'):
        assert refused['scientific']['metadata'][key] == before['scientific']['metadata'][key], (
            'Late scientific refusal preserves non-publication metadata: ' + key
        )
    assert row['retry'], 'Removing the one-shot refusal lets a real Save retry succeed'
    assert not row['afterRetry']['modified'], 'Only a successful retry clears the unsaved state'
    assert row['afterRetry']['path'] == row['destination'], (
        'The retry writes the project place that survived the late refusal'
    )
    rounded = copy.deepcopy(before['parameters'])
    for parameter in rounded:
        parameter['value'] = six_digits(parameter['value'])
    assert row['afterRetry']['parameters'] == rounded, (
        'The successful retry adopts exactly the independently rounded saved inputs'
    )
    live = row['afterRetry']['scientific']['banks'][0]
    fresh = row['retryFresh']['banks'][0]
    for key in ('calculated', 'background', 'residual', 'spacing'):
        assert live[key] == fresh[key], (
            'Retry arrays satisfy the saved-input fresh-calculation invariant: ' + key
        )
    values = loop_rows(row['retryExperiment'], '_data')
    assert len(values) == len(live['calculated']) > 0, (
        'A successful retry writes all actual computed rows before any lazy read'
    )
    predicted = []
    for cells, bits in zip(values, live['calculated'], strict=True):
        number = struct.unpack('>d', bytes.fromhex(bits.zfill(16)))[0]
        predicted.append(number)
        assert float(cells['_data.intensity_calc']) == six_digits(number), (
            'Retry durable calculated values equal independent decimal rounding of the live model'
        )
    measured = [float(cells['_data.intensity_meas']) for cells in values]
    sigma = [float(cells['_data.intensity_meas_su']) for cells in values]
    rp = sum(abs(y - c) for y, c in zip(measured, predicted, strict=True)) / sum(
        abs(y) for y in measured
    )
    chi = sum(((y - c) / s) ** 2 for y, c, s in zip(measured, predicted, sigma, strict=True))
    rwp = math.sqrt(chi / sum((y / s) ** 2 for y, s in zip(measured, sigma, strict=True)))
    record = loop_rows(row['retryAnalysis'], '_fit_result_bank')[0]
    for key, number in [('prof_r_factor', rp), ('prof_wr_factor', rwp), ('chi_square', chi)]:
        assert float(record['_fit_result_bank.' + key]) == six_digits(number), (
            'Retry agreement records follow independent residual sums from its saved model: ' + key
        )


@pytest.mark.parametrize(
    ('route', 'moment', 'order'),
    [
        ('desktop', 'before', 'write-first'),
        ('zip', 'before', 'write-first'),
        ('web', 'before', 'read-first'),
        ('web', 'before', 'write-first'),
        ('web', 'during', 'read-first'),
        ('web', 'during', 'write-first'),
    ],
)
def test_dataset_read_uses_the_template_generation_adopted_by_save(
    observer, tmp_path, route, moment, order
):
    source = ROOT / 'tests/fixtures/scan_template/project'
    row = observe(observer, f'dataset-save/{route}/{moment}/{order}', tmp_path, source)[0]
    assert row['requested'], 'The pending-dataset exercise reaches the actual Save route'
    assert row['selected'] == row['chosen'], (
        'The latest selected dataset survives both completion orders'
    )
    blocked_adoption = route == 'web' and order == 'read-first'
    value = 10.31234567 if blocked_adoption else six_digits(10.31234567)
    expected = struct.pack('>d', value).hex().lstrip('0') or '0'
    assert row['template'] == expected, (
        'Save adopts its rounded template; an earlier finished view retains the revision guard'
    )
    assert row['shown'] == row['template'], (
        'A late dataset read cannot put a pre-Save fixed value over the adopted scan template'
    )
    assert row['after']['modified'] == blocked_adoption, (
        'The completed view is clean only when the held Save actually adopted its generation'
    )
    assert row['after']['scientific']['banks'] == row['fresh']['banks'], (
        'Displayed results describe the final template and its own measured rows'
    )
    for name, shown in row['after']['shown'].items():
        bank = next(item for item in row['fresh']['banks'] if item['name'] == name)
        assert shown['calculated'] == bank['calculated'], (
            'The actual PatternModel shows the final selected dataset calculation'
        )
    edited = struct.pack('>d', 10.41234567).hex().lstrip('0') or '0'
    assert row['editedTemplate'] == edited, (
        'A subsequent real field edit targets the live scan template'
    )
    assert row['editedShown'] == edited, (
        'A subsequent real field edit targets the shown dataset too'
    )
    assert row['edited']['modified'], 'A subsequent edit stays unsaved after the read/save race'


@pytest.mark.parametrize('kind', ['folder', 'zip', 'h5'])
@pytest.mark.parametrize('action', ['move', 'copy'])
def test_save_as_preserves_a_file_created_at_publication(observer, tmp_path, kind, action):
    row = observe(observer, f'late-save-name/{kind}/{action}', tmp_path)[0]
    assert row['reached'], 'The external writer reaches the actual native publication boundary'
    assert row['bytes'] == 'An independent writer won this name.\n', (
        'A file created after the name check must retain the exact independent bytes'
    )
    assert not row['saved'] and row['keptSource'], (
        'A publication collision must leave the open project in its original place'
    )
    assert re.search(
        r'(already exists|not empty).*(choose|another|new name)', row['error'], re.IGNORECASE
    ), 'A late collision must explain the occupied name and ask for another one: ' + row['error']


@pytest.mark.parametrize('arrival', ['staging', 'rename'])
@pytest.mark.parametrize('action', ['move', 'copy'])
def test_save_as_preserves_an_empty_folder_created_during_publication(
    observer, tmp_path, action, arrival
):
    row = observe(observer, f'late-save-name/folder/{action}/{arrival}', tmp_path)[0]
    assert row['reached'], 'The external writer creates the folder at the selected native boundary'
    assert row['sameFolder'] and row['samePermissions'] and row['empty'], (
        'A late folder retains its original identity, permissions and empty contents'
    )
    assert not row['saved'] and row['keptSource'], (
        'The late folder refuses publication and leaves the source project open'
    )
    assert re.search(
        r'(choose|try|use).*(another|different|new) name', row['error'], re.IGNORECASE
    ), 'A late folder collision asks the user for another name: ' + row['error']


@pytest.mark.parametrize(
    'operation', ['undo', 'redo', 'reselect', 'reopen', 'trial', 'other-file', 'only-result']
)
def test_standalone_scan_fit_keeps_its_dataset_history(observer, tmp_path, operation):
    source = scan_history(tmp_path / 'project', started=operation != 'only-result')
    row = observe(observer, f'standalone-scan-history/{operation}', tmp_path, source=source)[0]
    accepted, prior, shown = row['accepted'], row['before'], row['shown']
    if operation != 'only-result':
        assert row['scanRowsRetained'], 'A standalone fit leaves earlier scan rows on disk'
    assert accepted['index'] == (0 if operation == 'other-file' else 1), (
        'The standalone fit is adopted for the actual chosen file'
    )
    seed = {'other-file': 13, 'only-result': 3.75}.get(operation, 17)
    assert (accepted['start'], row['owned']['start']) == pytest.approx((seed, seed)), (
        'The accepted standalone fit starts from the actual displayed coefficient'
    )
    assert accepted['value'] != pytest.approx(prior['value']), (
        'The newly fitted value distinguishes the standalone result from the prior view'
    )
    if operation == 'other-file':
        assert shown == {
            'index': 1,
            'value': 17.0,
            'start': 6.25,
            'su': 0.25,
            'undefined': False,
        }, 'Fitting the first file alone leaves the second file on its own saved scan result'
        return
    assert row['owned']['su'] == accepted['su'] == 'nan' and accepted['undefined'], (
        'The standalone fit of the near-collinear point owns an undetermined s.u. in Analysis'
    )
    for transition, cells in [
        (operation, shown),
        *([('save', row['saved'])] if 'saved' in row else []),
    ]:
        assert cells['value'] == pytest.approx(accepted['value'], rel=5e-5), (
            f'{transition} keeps the accepted standalone value to the precision of Save'
        )
        assert (cells['index'], cells['start'], cells['su'], cells['undefined']) == (
            1,
            accepted['start'],
            'nan',
            True,
        ), f'{transition} keeps the standalone Start and undetermined s.u. for this file'


@pytest.mark.parametrize('route', ['desktop', 'browser'])
def test_scan_recovery_writes_the_template_while_another_fit_is_shown(observer, tmp_path, route):
    source = scan_history(tmp_path / 'project', mode='sequential')
    row = observe(observer, f'recover-scan-template/{route}', tmp_path, source=source)[0]
    assert row['shown'] == {
        'index': 1,
        'value': 17.0,
        'start': 6.25,
        'su': 0.25,
        'undefined': False,
    }, 'Recovery writes while the non-template dataset shows its independently authored result'
    assert row['pending'] == 9.5 and row['title'] == 'Kept from the selected point', (
        'The real recovery write follows an unsaved project title and a pending point edit'
    )
    assert row['scanRowsRetained'], 'Recovery carries the separately recorded scan results intact'
    assert row['recovered'] == {'value': 3.75, 'start': 2.5, 'su': 0.12}, (
        'Recovery writes the template coefficient and its own fitted Start and uncertainty'
    )
    assert row['recoveredSecond'] == 1, (
        'A pending dataset edit stays out of the recovered template'
    )


@pytest.mark.parametrize('route', ['writer', 'reader'])
def test_restored_scan_reprojects_the_dataset_without_reselection(observer, tmp_path, route):
    source = scan_history(tmp_path / 'project', mode='sequential', held=True)
    row = observe(observer, f'returned-scan-history/{route}', tmp_path, source=source)[0]
    assert row['template'] == {'value': 3.75, 'start': 2.5, 'su': 0.12}, (
        'The stored template has independent values, Start and s.u.'
    )
    assert row['before'] == {
        'index': 1,
        'value': 3.75,
        'start': None,
        'su': 0.12,
        'undefined': False,
    }, 'While the other scan holds the results, the selected dataset shows template values'
    assert row['scanRowsRetained'] and row['reselections'] == 0, (
        'The original result file returns while the selection stays on the same dataset'
    )
    assert row['after'] == {
        'index': 1,
        'value': 17.0,
        'start': 6.25,
        'su': 0.0,
        'undefined': True,
    }, 'The same selection refreshes Value, Start and fitted-zero s.u. from the returned row'


# The row is an oracle for its own file. None is the absence of a fitted Start or s.u.
STORED_A = (17.0, 6.25, 0.25, False)
REPLACEMENT_A = (23.0, 11.0, 0.625, False)
PENDING = (29.0, None, None, False)


fit_cells = itemgetter('value', 'start', 'su', 'undefined')


@pytest.mark.parametrize(
    'event',
    [
        'partial-reverse',
        'continue-widened',
        'stopped-before-write',
        'legacy',
        'legacy-single-record',
        'unnamed-with-rows',
        'malformed',
        'external-run-record',
    ],
)
def test_scan_run_transitions_keep_the_right_fit_for_each_file(observer, tmp_path, event):
    source = scan_projection(tmp_path / 'project', event)
    observation = observe(observer, f'scan-run-projection/{event}', tmp_path, source=source)[0]
    accepted = observation['accepted']
    assert accepted['index'] == 1 and accepted['start'] is not None and accepted['undefined'], (
        'The actual non-template standalone fit has its own Start and rank warning'
    )
    if event == 'stopped-before-write':
        assert not observation['scanProcessed'] and observation['named'] == 1, (
            'Stopping before publication preserves the file identity without creating a scan row'
        )
        assert observation['shown'] == accepted, (
            'An unchanged generation retains the standalone Value, Start and s.u.'
        )
    elif event == 'external-run-record':
        assert observation['named'] == -1 and fit_cells(observation['shown']) == STORED_A, (
            'A new scan record written by another app replaces the previously named fit'
        )
    elif event in {'legacy', 'legacy-single-record', 'unnamed-with-rows', 'malformed'}:
        legacy = event in {'legacy', 'legacy-single-record'}
        expected = accepted['start'] if legacy else None
        assert observation['templateView']['start'] == expected, (
            'Only recognized legacy provenance permits an unnamed fit on the template file'
        )
        if legacy:
            assert observation['templateView']['value'] == pytest.approx(
                accepted['value'], rel=5e-5
            ), 'The legacy fallback uses the actual saved standalone value'
        expected_other = STORED_A[1] if event == 'unnamed-with-rows' else None
        assert observation['other']['start'] == expected_other, (
            'An unnamed record contributes no Start to the other file beyond its own scan row'
        )
    else:
        assert (observation['namedDuring'], observation['namedAfter']) == (-1, -1), (
            'Publication retires the standalone identity during reindex and at completion'
        )
        assert (
            fit_cells(observation['during']) == fit_cells(observation['after']) == REPLACEMENT_A
        ), 'The new row supplies the result during live publication and completion'
        assert observation['templateHasRow'] == (event == 'continue-widened'), (
            'Only the widened Continue keeps an earlier row for the template file'
        )
        if event == 'partial-reverse':
            fallback = observation['templateView']
            template = observation['template']
            assert fallback['index'] == 0 and fallback['value'] == pytest.approx(
                template['value']
            ), 'The unvisited file shows the current template value'
            fallback_su = None if template['su'] == 'nan' else template['su']
            assert (fallback['start'], fallback['su'], fallback['undefined']) == (
                None,
                fallback_su,
                False,
            ), 'The unvisited file shows no fitted Start or rank warning from the old fit'


@pytest.mark.parametrize('route', ['desktop', 'browser'])
def test_recovery_keeps_the_named_standalone_fit_before_any_scan_rows(observer, tmp_path, route):
    source = scan_projection(tmp_path / 'project', 'named-recovery')
    row = observe(observer, f'recover-named-fit/{route}', tmp_path, source=source)[0]
    assert row['shown']['start'] == row['recovered']['start'] == pytest.approx(3.75), (
        'The standalone fit of the second file and its recovered template hold the admitted Start'
    )
    assert row['recovered']['value'] == pytest.approx(row['shown']['value'], rel=5e-5), (
        'Recovery writes the adopted standalone value into its template snapshot'
    )
    assert row['run'].get('last') == 'single' and row['run'].get('single_file') == 'p1.xy', (
        'Recovery records the actual fitted file even with no scan row or explicit Save'
    )
    assert (
        not row['scanProcessed']
        and row['other']['start'] is None
        and not row['other']['undefined']
    ), 'The recovered template file does not impersonate the standalone fit of another file'
    assert row['reopened']['value'] == pytest.approx(row['shown']['value'], rel=5e-5), (
        'Reopening recovery gives the standalone value back to the file that was fitted'
    )
    assert fit_cells(row['reopened'])[1:] == (3.75, 'nan', True), (
        'The recovered named file keeps its Start and undetermined s.u.'
    )


@pytest.mark.parametrize('event', ['read-refused', 'live-error', 'bank-replaced', 'held-edit'])
def test_scan_projection_tracks_successfully_drawn_inputs(observer, tmp_path, event):
    source = scan_projection(tmp_path / 'project', event)
    row = observe(observer, f'scan-projection-refresh/{event}', tmp_path, source=source)[0]
    if event == 'bank-replaced':
        assert row['sameMain'] and fit_cells(row['after']) == fit_cells(row['before']), (
            'Replacing only the other bank leaves the main row and first bank cells alone'
        )
        assert fit_cells(row['bankBefore']) == (11.5, 9.5, 0.375, False), (
            'The selected point originally uses the separately authored second bank row'
        )
        assert fit_cells(row['bankAfter']) == (21.5, 9.5, 0.625, False), (
            'A changed second-bank record redraws the same point with its unchanged Start'
        )
        return
    assert row['before']['index'] == row['after']['index'] == 1, (
        'The event and retry keep the same selected file'
    )
    assert fit_cells(row['before']) == STORED_A, (
        'The fixture begins with the authored stored result'
    )
    if event == 'read-refused':
        assert fit_cells(row['interim']) == STORED_A, (
            'The failed measured-data read leaves the last successful projection on screen'
        )
        assert fit_cells(row['after']) == REPLACEMENT_A, (
            'The same available result generation redraws after the external read refusal clears'
        )
    elif event == 'live-error':
        assert row['sameMain'] and fit_cells(row['interim']) == (31.0, None, None, False), (
            'A provisional projection is visible before an error with unchanged saved rows'
        )
        assert fit_cells(row['after']) == STORED_A, (
            'The error returns the stored Value, Start and s.u. after the provisional view'
        )
    else:
        for phase in ('interim', 'refreshed', 'saved', 'after'):
            assert fit_cells(row[phase]) == PENDING, (
                f'{phase} keeps the held edit without a fitted Start or s.u.'
            )


@pytest.mark.parametrize('cell', ['pending', 'fixed', 'fallback'])
def test_scan_cells_do_not_inherit_the_rank_warning_of_another_file(observer, tmp_path, cell):
    source = scan_projection(tmp_path / 'project', cell)
    row = observe(observer, f'scan-projection-rank/{cell}', tmp_path, source=source)[0]
    owner, shown = row['owning'], row['shown']
    assert (
        owner['index'] == 1 and owner['su'] == 'nan' and owner['undefined'] and owner['rankAdvice']
    ), 'File A actually has an adopted rank-deficient standalone fit and its rank advice'
    assert shown['index'] == 0 and shown['start'] is None, (
        'The observed non-fitted cell belongs to file B and has no fitted Start'
    )
    if cell == 'pending':
        assert fit_cells(row['before']) == (13.0, 5.5, 0.375, False), (
            'The pending edit starts from the finite result authored for file B'
        )
        assert fit_cells(shown) == PENDING, (
            'The projected pending value retains its own display state'
        )
    elif cell == 'fixed':
        assert (shown['value'], shown['su']) == (19.5, None), (
            'The recorded fixed input distinguishes B from the live template and from A'
        )
    else:
        assert shown['value'] == pytest.approx(owner['value'], rel=5e-5), (
            'The rowless point borrows the template value while keeping its own absence of a fit'
        )
    assert not shown['undefined'] and not shown['rankAdvice'], (
        f'Rank advice from file A stays out of the {cell} cell of file B'
    )


@pytest.mark.parametrize('kind', ['named', 'shared'])
def test_scan_start_edit_drops_fit_cells_immediately_and_tracks_history(observer, tmp_path, kind):
    source = scan_pending_history(tmp_path / 'project', kind)
    row = observe(observer, f'scan-pending-history/{kind}', tmp_path, source=source)[0]
    original = row['before']
    if kind == 'named':
        assert fit_cells(original)[1:] == (17.0, 'nan', True) and original['rankAdvice'], (
            'The owning file shows its standalone Start and rank warning before the edit'
        )
    else:
        assert fit_cells(original) == (4.18, 4.125, 0.045, False), (
            'The shared cell starts from the authored finite scan fit'
        )
    for phase in ('immediate', 'settled', 'redo'):
        expected = 29.0 if kind == 'named' else 4.23
        assert (
            row[phase]['index'] == 1
            and fit_cells(row[phase]) == (expected, None, None, False)
            and not row[phase]['rankAdvice']
        ), f'{phase} shows the pending value without the previous fit cells or rank advice'
    assert row['undo'] == original, (
        'Undo of the point edit restores its fitted Value, Start, s.u. and warning'
    )
    if kind == 'shared':
        assert row['otherPoint']['index'] == 0 and fit_cells(row['otherPoint']) == (
            4.23,
            None,
            None,
            False,
        ), 'The shared pending start follows the series to a second stored point'


@pytest.mark.parametrize('route', ['save', 'fit'])
@pytest.mark.parametrize('detail', ['intensities', 'counts'])
@pytest.mark.parametrize('change', ['replaced', 'removed'])
def test_scan_preflight_detects_an_extraction_only_disk_change(
    observer, tmp_path, route, detail, change
):
    source = intensity_result_generation(tmp_path / 'project')
    row = observe(
        observer, f'scan-intensity-preflight/{route}/{detail}/{change}', tmp_path, source=source
    )[0]
    assert not row['admitted'] and f'analysis/{row["file"]} changed on disk' in row['refusal'], (
        'The ordinary preflight reads the changed extraction generation and refuses this operation'
    )
    assert row['bytesKept'], 'The refusal preserves the entire externally published generation'
    if detail == 'intensities' and change == 'replaced':
        assert (row['selected'], row['shown']) == (2, 800), (
            'The refused operation redraws the same selected point with the new extracted value'
        )


def test_another_apps_standalone_fit_cannot_relabel_the_open_template(observer, tmp_path):
    source = scan_projection(tmp_path / 'project', 'pending')
    row = observe(observer, 'standalone-fit-external-reader', tmp_path, source=source)[0]
    assert row['templateKept'] and row['scanRowsKept'], (
        'The separate app fits file B and preserves the saved template and scan rows of file A'
    )
    owner, writer = row['owner'], row['writer']
    assert (owner['index'], owner['start'], writer['index'], writer['start']) == (0, 13, 1, 17), (
        'Both processes actually fitted their own selected file from different Starts'
    )
    assert fit_cells(owner) != fit_cells(writer) and owner['value'] != writer['value'], (
        'The two fits provide distinguishable values and provenance'
    )
    if row['runChanged']:
        assert 'analysis/scan-run.json changed on disk' in row['refusal'], (
            'Save notices the run record published by the other app'
        )
    assert row['ownerAfter'] == owner, (
        'The open template keeps the fit paired with file A through the normal Save preflight'
    )
    assert row['otherAfter']['index'] == 1 and fit_cells(row['otherAfter']) == STORED_A, (
        'The first app shows file B from its stored row while the new template is unsaved'
    )
