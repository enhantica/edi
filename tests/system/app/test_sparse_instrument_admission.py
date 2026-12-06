"""The desktop instrument loader admits only coherent merged values."""

from __future__ import annotations

import json
import os
import subprocess
from pathlib import Path

import pytest

from tests.fixtures import sparse_instrument as witness

ROOT = Path(__file__).resolve().parents[3]
QML = """import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0

TestCase {
    name: "SparseInstrument"
    function popupSource(project, row) {
        project.askDataLoadOptions = true;
        verify(project.loadDataInto(project.currentExperiment, Probe.referenceUrl(row.data)),
               "The measured file reaches the actual data-load options");
        tryVerify(() => project.dataLoadQuestion.active, 2000,
                  "The data-load options expose the effective calibration");
        const field = project.dataLoadQuestion.essentials.find(entry => entry.item === row.item);
        const source = field === undefined ? "" : field.source;
        project.cancelDataLoad();
        return source;
    }

    function test_sparse_file() {
        const row = JSON.parse(Probe.readReferenceFile("input.json"));
        verify(Session.openProject(Probe.referenceUrl("before")),
               "The unmodified native control opens");
        const project = Session.project;
        const experiment = project.currentExperiment;
        const originalSource = row.item ? popupSource(project, row) : "";
        const accepted = experiment.loadInstrumentFile(row.path, "");
        const error = experiment.lastError;
        const afterPath = Probe.referenceUrl("after");
        const saved = !(accepted && row.mustRefuse) && Session.saveAs(afterPath);
        const liveSource = row.item && saved ? popupSource(project, row) : "";
        Session.closeProject();
        const reopened = saved && Session.openProject(afterPath);
        const reopenedSource = row.item && reopened ? popupSource(Session.project, row) : "";
        Session.closeProject();
        verify(Probe.appendNotes(Probe.referenceUrl("outcome.json"), JSON.stringify({
                   accepted, error, saved, reopened, originalSource, liveSource, reopenedSource})),
               "The real application admission is recorded");
    }
}
"""


@pytest.mark.parametrize('case', witness.CASES, ids=lambda case: case.name)
def test_app_sparse_instrument_admission(tmp_path, case):
    witness.stage(tmp_path, case)
    item = ''
    if case.source:
        # The options are opened for independent measured columns, then cancelled.
        tag = witness.DIFC if case.source == 'tof' else witness.WAVELENGTH
        item = tag.lstrip('_')
        (tmp_path / 'measured.xye').write_text(
            '1800 11 1\n1802 12 1\n1804 13 1\n'
            if case.source == 'tof'
            else '59 11 1\n60 12 1\n61 13 1\n'
        )
    (tmp_path / 'input.json').write_text(
        json.dumps({
            'path': str(tmp_path / 'update.cif'),
            'item': item,
            'data': 'measured.xye',
            'mustRefuse': bool(case.refusal),
        })
    )
    (tmp_path / 'outcome.json').touch()
    script = tmp_path / 'tst_sparse_instrument.qml'
    script.write_text(QML)
    binary = Path(os.environ.get('EDI_APP_TEST_RUNNER', ROOT / 'build/app/app/edi_app_tests'))
    assert binary.is_file(), 'The desktop gate runs the real application test host.'
    result = subprocess.run(
        [str(binary), '-input', str(script), '-o', '-,txt'],
        capture_output=True,
        text=True,
        timeout=15,
        check=False,
        env={
            **os.environ,
            'EDI_ACCEPTANCE_REFERENCE': str(tmp_path),
            'QT_QPA_PLATFORM': 'offscreen',
            'QT_QUICK_BACKEND': 'software',
            'OMP_NUM_THREADS': '1',
        },
    )
    assert result.returncode == 0, (
        'The desktop loader reaches the native control and records its terminal outcome.\n'
        + result.stdout
        + result.stderr
    )
    row = json.loads((tmp_path / 'outcome.json').read_text())
    assert not (row['accepted'] and case.refusal), (
        f'{case.name} must refuse the invalid effective calibration at the desktop apply boundary.'
    )
    assert row['saved'] and row['reopened'], (
        f'{case.name} must leave a calculable native project after admission or refusal.'
    )
    if case.source:
        original = 'original.par' if case.source == 'maud' else 'original.cif'
        assert all(
            original in row[key] for key in ('originalSource', 'liveSource', 'reopenedSource')
        ), (
            f'{case.name} must credit the retained calibration to {original} '
            f'in the data-load options before and after reopening: {row}'
        )
    witness.assert_outcome(tmp_path, case, row['accepted'], row['error'], tmp_path / 'after')
