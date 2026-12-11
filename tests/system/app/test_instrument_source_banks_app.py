"""The actual desktop bank list and selector must agree about the instrument applied."""

from __future__ import annotations

import json
import os
import subprocess
from pathlib import Path

import pytest

from tests.fixtures import instrument_cif_source as native
from tests.fixtures import instrument_decode_boundary as decode
from tests.fixtures import instrument_source_banks as witness

ROOT = Path(__file__).resolve().parents[3]
QML = """import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0

TestCase {
    name: "InstrumentBankAdmission"
    function test_admission_data() {
        return JSON.parse(Probe.readReferenceFile("cases.json"));
    }

    function test_admission(row) {
        if (row.nativeProject) {
            const accepted = Session.openProject(Probe.referenceUrl(row.tag + "/candidate"));
            const error = Session.lastError;
            const published = Session.hasProject;
            if (published)
                Session.closeProject();
            verify(Probe.appendNotes(Probe.referenceUrl(row.tag + "/actual.json"), JSON.stringify({
                       accepted, error, published})), "The native table admission is recorded");
            return;
        }
        verify(Session.openProject(Probe.referenceUrl(row.tag + "/before")),
               "The receiver opens in the real session");
        const project = Session.project;
        tryCompare(project, "calculating", false, 5000, "The original calculation settles");
        const blocks = project.instrumentBlocks(project.currentExperimentGroup);
        compare(blocks.length, 1, "The receiver owns one detector bank");
        let plan = project.planInstrumentLoad(row.path, blocks);
        const offered = Array.from(plan.sources ?? [], source => source.bank);
        const notes = Array.from(plan.notes ?? []);
        let rejectedSibling = null;
        if (!plan.error && row.refusedSibling) {
            const applied = project.loadInstrumentBanks(row.path, blocks, [row.refusedSibling]);
            rejectedSibling = {applied, error: project.lastError, canUndo: project.canUndo};
            plan = project.planInstrumentLoad(row.path, blocks);
        }
        const accepted = !plan.error && project.loadInstrumentBanks(row.path, blocks, [row.bank]);
        const error = plan.error ?? project.lastError;
        const valid = !(accepted && row.mustRefuse);
        if (valid)
            tryCompare(project, "calculating", false, 5000, "The instrument calculation settles");
        const saved = valid && Session.saveAs(Probe.referenceUrl(row.tag + "/after"));
        Session.closeProject();
        verify(Probe.appendNotes(Probe.referenceUrl(row.tag + "/actual.json"), JSON.stringify({
                   offered, notes, rejectedSibling, accepted, error, saved})),
               "Record the Banks import");
    }
}
"""


def run_desktop_sources(tmp_path_factory, cases, tables=()):
    root = tmp_path_factory.mktemp('instrument-banks')
    disk = {}
    rows = []
    for case in cases:
        case_root = root / case.name
        witness.stage(case_root, case)
        file = witness.source_path(case_root, case)
        disk[case.name] = native.disk_snapshot(case_root / 'before'), native.file_snapshot(file)
        rows.append({
            'tag': case.name,
            'path': str(file),
            'bank': case.bank,
            'mustRefuse': bool(case.diagnostic),
        })
        if not case.diagnostic and (preview := partial_preview(case)) is not None:
            rows[-1]['refusedSibling'] = preview[1].removeprefix('Bank ')
        (case_root / 'actual.json').touch()
    for table in tables:
        case_root = root / table.name
        decode.stage_native_table(case_root / 'candidate', table)
        disk[table.name] = native.disk_snapshot(case_root / 'candidate')
        rows.append({'tag': table.name, 'nativeProject': True})
        (case_root / 'actual.json').touch()
    # Share a Qt host within each bounded batch. Keep a distinct result for each case.
    for start in range(0, len(rows), 48):
        batch = rows[start : start + 48]
        (root / 'cases.json').write_text(json.dumps(batch))
        script = root / 'tst_instrument_banks.qml'
        script.write_text(QML)
        binary = Path(os.environ.get('EDI_APP_TEST_RUNNER', ROOT / 'build/app/app/edi_app_tests'))
        assert binary.is_file(), 'Bank discovery must use the real desktop host.'
        result = subprocess.run(
            [str(binary), '-input', str(script), '-o', '-,txt'],
            capture_output=True,
            text=True,
            timeout=55,
            check=False,
            env={
                **os.environ,
                'EDI_ACCEPTANCE_REFERENCE': str(root),
                'QT_QPA_PLATFORM': 'offscreen',
                'QT_QUICK_BACKEND': 'software',
                'OMP_NUM_THREADS': '1',
            },
        )
        assert result.returncode == 0, (
            'The desktop must record each selection.\n' + result.stdout + result.stderr
        )
    return root, disk


@pytest.fixture(scope='module')
def desktop_sources(tmp_path_factory):
    cases = (*witness.CASES, *decode.CASES)
    return run_desktop_sources(tmp_path_factory, cases, decode.NATIVE_TABLES)


@pytest.mark.parametrize('case', witness.CASES, ids=lambda case: case.name)
def test_desktop_chosen_instrument_source(desktop_sources, case):
    assert_admission(desktop_sources, case)


@pytest.mark.parametrize('case', decode.CASES, ids=lambda case: case.name)
def test_desktop_decodes_instrument_source(desktop_sources, case):
    assert_admission(desktop_sources, case)


# These corruptions are explicit in the authored source cases. An invalid bank has
# a note in the preview and cannot be selected in place of a usable sibling.
PARTIAL_PREVIEWS = (
    (
        (
            'cif-select-invalid-number',
            'cif-valid-sibling-after-invalid-number',
            'cif-valid-sibling-after-invalid-calibration',
        ),
        ('second',),
        'first',
    ),
    (('decode-cif-duplicate-bank',), ('first',), 'second'),
    (
        (
            'gsas.prm-invalid-bank',
            'gsas.prm-valid-sibling-after-invalid-bank',
            'decode-prm-required-width-',
        ),
        ('2', '3'),
        'Bank 1',
    ),
    (
        (
            'gsas.iparm-invalid-bank',
            'gsas.iparm-valid-sibling-after-invalid-bank',
            'decode-iparm-required-width-',
        ),
        ('1', '3'),
        'Bank 2',
    ),
    (
        (
            'irf-valid-sibling-after-invalid-bank',
            'instprm-valid-sibling-after-invalid-bank',
            'decode-instprm-sibling-',
            'decode-irf-sibling-',
            'decode-maud-par-changed-sibling',
            'decode-maud-mdb-changed-sibling',
            'decode-maud-cif-changed-sibling',
        ),
        ('2',),
        'Bank 1',
    ),
    (
        (
            'instprm-invalid-bank',
            'decode-instprm-duplicate-bank',
            'decode-instprm-required-width-',
            'decode-instprm-optional-zero-',
            *(
                f'maud.{suffix}-{case}'
                for suffix in ('par', 'mdb', 'cif')
                for case in ('invalid-device', 'valid-sibling-after-invalid-bank')
            ),
            *(
                f'decode-maud-{suffix}-{case}'
                for suffix in ('par', 'mdb', 'cif')
                for case in (
                    'required-width-unknown',
                    'required-width-inapplicable',
                    'required-width-quoted',
                    'optional-zero-quoted-null',
                )
            ),
        ),
        ('1',),
        'Bank 2',
    ),
)


def partial_preview(case):
    for names, usable, refused in PARTIAL_PREVIEWS:
        if case.name.startswith(names):
            return usable, refused
    return None


def assert_admission(desktop_sources, case):
    root, disk = desktop_sources
    case_root = root / case.name
    file = witness.source_path(case_root, case)
    saved = case_root / 'after'
    result = json.loads((case_root / 'actual.json').read_text())
    assert (native.disk_snapshot(case_root / 'before'), native.file_snapshot(file)) == disk[
        case.name
    ], 'The desktop operation must preserve the original disk project and source.'
    if case.name.endswith('duplicate-bank'):
        assert len(result['offered']) == len(set(result['offered'])), (
            'The desktop cannot present duplicate labels as distinct selectable banks.'
        )
    preview = partial_preview(case)
    if preview is not None:
        usable, refused = preview
        assert tuple(result['offered']) == usable, (
            f'{case.name} must offer every usable sibling and exclude the refused {refused}.'
        )
        assert any(note.startswith(refused + ' cannot be read: ') for note in result['notes']), (
            f'{case.name} must name the refused {refused} in the Banks preview.'
        )
        if not case.diagnostic:
            sibling = result['rejectedSibling']
            assert not sibling['applied'] and sibling['error'] and not sibling['canUndo'], (
                f'{case.name} must refuse the bad sibling before loading the usable bank.'
            )
    elif not case.diagnostic or 'ambiguous' in case.name or case.name.endswith('bank-unknown'):
        offered = tuple(result['offered'])
        assert offered == case.banks, (
            f'{case.name} must offer only the real banks, found {offered!r}.'
        )
    if case.diagnostic:
        witness.assert_refused(case, case_root, result['accepted'], result['error'])
        assert result['saved'], 'A refusal must leave the receiver available for Save As.'
        witness.assert_refused(case, case_root, result['accepted'], result['error'], saved)
    else:
        assert result['saved'] or not result['accepted'], 'An admitted bank must be saveable.'
        witness.assert_replaced(case, case_root, result['accepted'], result['error'], saved)


@pytest.mark.parametrize('table', decode.NATIVE_TABLES, ids=lambda table: table.name)
def test_desktop_native_table_requires_all_columns(desktop_sources, table):
    root, disk = desktop_sources
    case = root / table.name
    result = json.loads((case / 'actual.json').read_text())
    assert native.disk_snapshot(case / 'candidate') == disk[table.name], (
        'Desktop project admission must leave the malformed native source untouched.'
    )
    assert not result['published'], 'The app must not publish the malformed table as a project.'
    decode.assert_native_refusal(table, result['accepted'], result['error'], case / 'candidate')
