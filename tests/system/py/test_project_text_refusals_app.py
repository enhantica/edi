"""An edited project text and a folder of mixed data files are refused, and the project is kept."""

import json
import os
import subprocess
from pathlib import Path

import pytest

from tests.fixtures import structure_cif_refusal as case

ROOT = Path(__file__).resolve().parents[3]
QML = """import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0
TestCase {
    name: "ProjectTextRefusals"
    when: true
    function test_refusal() {
        verify(Session.openProject(Probe.referenceUrl("project")), Session.lastError);
        const project = Session.project;
        tryVerify(() => project.readyForEdit(), 10000, "The opened project settles first");
        const block = project.currentExperiment.text;
        const held = block.text;
        const edited = held.replace(PATTERN, REPLACEMENT);
        verify(edited !== held, "The edit changes the experiment's text");
        compare(project.applyText(block.file, edited), REFUSAL);
        compare(project.currentExperiment.text.text, held, "The refused text changes nothing");
        compare(project.canUndo, false, "The refused text makes no Undo step");
        Session.closeProject();
    }
}
"""

FOLDER_QML = """import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0
TestCase {
    name: "MixedFolderRefusal"
    when: true
    SignalSpy { id: listed; target: Session.project; signalName: "datasetFolderListed" }
    function test_refusal() {
        verify(Session.openProject(Probe.referenceUrl("project")), Session.lastError);
        const project = Session.project;
        tryVerify(() => project.readyForEdit(), 10000, "The opened project settles first");
        verify(project.createExperiment(), "An experiment without data takes the files");
        tryVerify(() => project.readyForEdit(), 10000, "The new experiment settles first");
        const experiment = project.currentExperiment;
        project.listDatasetFolder(experiment, Probe.referenceUrl("data"));
        tryCompare(listed, "count", 1, 10000);
        const files = listed.signalArguments[0][1];
        compare(files.length, 3, "The folder lists its three data files");
        verify(!project.loadDatasets(experiment, files, true, false), "The scan is refused");
        verify(project.lastError.startsWith("c.dat is not a .xye file like the others"),
               project.lastError);
        verify(!project.loadingData, "No file is read after the refusal");
        compare(project.experiments.count, 2, "The refused scan adds no experiment");
        Session.closeProject();
    }
}
"""


def run_app(folder, qml):
    script = folder / 'tst_refusal.qml'
    script.write_text(qml)
    binary = Path(os.environ.get('EDI_APP_TEST_RUNNER', ROOT / 'build/app/app/edi_app_tests'))
    assert binary.is_file(), 'The refusal is checked in the real application test host'
    result = subprocess.run(
        [str(binary), '-input', str(script), '-o', '-,txt'],
        capture_output=True,
        text=True,
        timeout=30,
        check=False,
        env={
            **os.environ,
            'EDI_ACCEPTANCE_REFERENCE': str(folder),
            'QT_QPA_PLATFORM': 'offscreen',
            'QT_QUICK_BACKEND': 'software',
            'OMP_NUM_THREADS': '1',
        },
    )
    assert result.returncode == 0, result.stdout + result.stderr


# The project has one experiment, bank, with one wavelength line. Writing that line again gives
# one item twice, another name after data_ renames the block. The words are a pin of today's text.
@pytest.mark.parametrize(
    ('pattern', 'replacement', 'refusal'),
    [
        pytest.param(
            r'/^(_instrument\.setup_wavelength\s.*)$/m',
            '$1\n$1',
            'An item given more than once: _instrument.setup_wavelength',
            id='item-given-twice',
        ),
        pytest.param(
            '/^data_bank$/m',
            'data_renamed',
            "A block's name is changed on its page, not in the text",
            id='block-renamed',
        ),
    ],
)
def test_text_edit_is_refused_and_changes_nothing(tmp_path, pattern, replacement, refusal):
    case.project(tmp_path)
    run_app(
        tmp_path,
        QML
        .replace('PATTERN', pattern)
        .replace('REPLACEMENT', json.dumps(replacement))
        .replace('REFUSAL', json.dumps(refusal)),
    )


# A scan reads one kind of file: two .xye files and one .dat file in a folder are no scan, and the
# file that differs is named.
def test_scan_of_a_folder_with_another_kind_of_file_is_refused(tmp_path):
    case.project(tmp_path)
    (tmp_path / 'data').mkdir()
    for name in ('a.xye', 'b.xye', 'c.dat'):
        (tmp_path / 'data' / name).write_text('20 10 1\n30 12 1\n40 11 1\n')
    run_app(tmp_path, FOLDER_QML)
