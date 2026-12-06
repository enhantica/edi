"""The actual desktop bank list and selector must agree about the instrument applied."""

from __future__ import annotations

import json
import os
import subprocess
from pathlib import Path

import pytest

from tests.fixtures import instrument_cif_source as native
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
        verify(Session.openProject(Probe.referenceUrl(row.tag + "/before")),
               "The receiver opens in the real session");
        const project = Session.project;
        tryCompare(project, "calculating", false, 5000, "The original calculation settles");
        const experiment = project.currentExperiment;
        const offered = Array.from(experiment.instrumentFileBanks(row.path));
        const accepted = experiment.loadInstrumentFile(row.path, row.bank);
        const error = experiment.lastError;
        const valid = !(accepted && row.mustRefuse);
        if (valid)
            tryCompare(project, "calculating", false, 5000, "The instrument calculation settles");
        const saved = valid && Session.saveAs(Probe.referenceUrl(row.tag + "/after"));
        Session.closeProject();
        verify(Probe.appendNotes(Probe.referenceUrl(row.tag + "/actual.json"), JSON.stringify({
                   offered, accepted, error, saved})), "The actual menu and import are recorded");
    }
}
"""


@pytest.fixture(scope='module')
def desktop_sources(tmp_path_factory):
    root = tmp_path_factory.mktemp('instrument-banks')
    disk = {}
    rows = []
    for case in witness.CASES:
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
        (case_root / 'actual.json').touch()
    (root / 'cases.json').write_text(json.dumps(rows))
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


@pytest.mark.parametrize('case', witness.CASES, ids=lambda case: case.name)
def test_desktop_chosen_instrument_source(desktop_sources, case):
    root, disk = desktop_sources
    case_root = root / case.name
    file = witness.source_path(case_root, case)
    saved = case_root / 'after'
    result = json.loads((case_root / 'actual.json').read_text())
    assert (native.disk_snapshot(case_root / 'before'), native.file_snapshot(file)) == disk[
        case.name
    ], 'The desktop operation must preserve the original disk project and source.'
    if not case.diagnostic or 'ambiguous' in case.name or case.name.endswith('bank-unknown'):
        offered = tuple(result['offered'])
        permissible = {case.banks}
        if case.format == 'cif' and case.banks == ('',):
            permissible.add(('bank',))
        assert offered in permissible, (
            f'{case.name} must offer only the real banks, found {offered!r}.'
        )
    if case.diagnostic:
        witness.assert_refused(case, case_root, result['accepted'], result['error'])
        assert result['saved'], 'A refusal must leave the receiver available for Save As.'
        witness.assert_refused(case, case_root, result['accepted'], result['error'], saved)
    else:
        assert result['saved'] or not result['accepted'], 'An admitted bank must be saveable.'
        witness.assert_replaced(case, case_root, result['accepted'], result['error'], saved)
