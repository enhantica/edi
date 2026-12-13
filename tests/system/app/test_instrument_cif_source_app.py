"""The desktop instrument selector takes a complete CIF or refuses it atomically."""

from __future__ import annotations

import json
import os
import subprocess
from pathlib import Path

import pytest

from tests.fixtures import instrument_cif_source as witness

ROOT = Path(__file__).resolve().parents[3]
QML = """import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0

TestCase {
    name: "CifInstrumentSource"
    function test_instrument_file_data() {
        return JSON.parse(Probe.readReferenceFile("inputs.json"));
    }

    function test_instrument_file(row) {
        verify(Session.openProject(Probe.referenceUrl(row.tag + "/before")),
               "The unmodified native control opens");
        const project = Session.project;
        tryCompare(project, "calculating", false, 5000,
                   "The project finishes calculation before opening the source");
        const experiment = project.currentExperiment;
        const accepted = experiment.loadInstrumentFile(row.path, "");
        const error = experiment.lastError;
        const afterPath = Probe.referenceUrl(row.tag + "/after");
        const valid = !(accepted && row.mustRefuse);
        if (valid)
            tryCompare(project, "calculating", false, 5000,
                       "The admitted or unchanged project finishes calculation before save");
        const saved = valid && Session.saveAs(afterPath);
        Session.closeProject();
        verify(Probe.appendNotes(Probe.referenceUrl(row.tag + "/outcome.json"), JSON.stringify({
                   accepted, error, saved})),
               "The real application admission is recorded");
    }
}
"""


@pytest.fixture(scope='module')
def desktop_admissions(tmp_path_factory):
    root = tmp_path_factory.mktemp('cif-instrument-desktop')
    existing = {}
    inputs = []
    for case in witness.CASES:
        case_root = root / case.name
        witness.stage(case_root, case)
        source = case_root / 'source.cif'
        existing[case.name] = (
            witness.disk_snapshot(case_root / 'before'),
            witness.file_snapshot(source),
        )
        inputs.append({'tag': case.name, 'path': str(source), 'mustRefuse': bool(case.missing)})
        (case_root / 'outcome.json').touch()
    (root / 'inputs.json').write_text(json.dumps(inputs))
    script = root / 'tst_instrument_cif_source.qml'
    script.write_text(QML)
    binary = Path(os.environ.get('EDI_APP_TEST_RUNNER', ROOT / 'build/app/app/edi_app_tests'))
    assert binary.is_file(), 'The desktop gate runs the real application test host.'
    result = subprocess.run(
        [str(binary), '-input', str(script), '-o', '-,txt'],
        capture_output=True,
        text=True,
        timeout=30,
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
        'The desktop loader reaches every native control and records each terminal outcome.\n'
        + result.stdout
        + result.stderr
    )
    return root, existing


@pytest.mark.parametrize('case', witness.CASES, ids=lambda case: case.name)
def test_app_complete_instrument_source(desktop_admissions, case):
    root, existing = desktop_admissions
    case_root = root / case.name
    before, after = case_root / 'before', case_root / 'after'
    row = json.loads((case_root / 'outcome.json').read_text())
    assert (witness.disk_snapshot(before), witness.file_snapshot(case_root / 'source.cif')) == (
        existing[case.name]
    ), 'The desktop import must neither write the opened project nor change its source file.'
    if case.missing:
        witness.assert_refused(case, row['accepted'], row['error'], case_root)
        assert row['saved'] and witness.experiment_bytes(after) == witness.experiment_bytes(
            before
        ), 'A refused desktop import must keep the actual live experiment intact through Save As.'
    else:
        assert row['saved'] or not row['accepted'], 'An admitted CIF must reach the native save.'
        witness.assert_replaced(case, row['accepted'], row['error'], before, after)
