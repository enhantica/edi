// SPDX-License-Identifier: BSD-3-Clause
import QtCore
import QtQuick
import QtTest

import edi.app

TestCase {
    id: test
    name: "ScanAdpUncertainty"
    when: windowShown

    property var tensor: null
    property var atStop: null
    property var atCompletion: null

    Connections {
        target: Session.project ? Session.project.fit : null

        function onRunningChanged() {
            if (!Session.project.fit.running && test.tensor)
                test.atStop = test.tensor.hasUncertainty;
        }
        function onScanFinished() {
            if (test.tensor)
                test.atCompletion = test.tensor.hasUncertainty;
        }
    }

    function cleanup() {
        tensor = null;
        atStop = null;
        atCompletion = null;
        Session.closeProject();
    }

    function test_fixed_tensor_is_settled_at_scan_end_data() {
        return [{tag: "sequential"}, {tag: "independent"}];
    }
    function test_fixed_tensor_is_settled_at_scan_end(row) {
        const source = Qt.resolvedUrl("../correlations/scan-sequential");
        verify(Session.openProject(source), Session.lastError);
        tryVerify(() => !Session.project.calculating, 10000);
        const folder = StandardPaths.writableLocation(StandardPaths.TempLocation) + `/edi-adp-scan-${row.tag}-${Date.now()}`;
        verify(Session.saveAs(folder), Session.lastError);
        const project = Session.project;
        const structure = project.currentStructure.text;
        const phase = structure.text.replace(/^(A\s+La.*)\bBiso\b/m, "$1Bani");
        verify(phase !== structure.text);
        const tensorLoop = "\nloop_\n_atom_site_aniso.id\n_atom_site_aniso.adp_11\n_atom_site_aniso.adp_22\n_atom_site_aniso.adp_33\n_atom_site_aniso.adp_12\n_atom_site_aniso.adp_13\n_atom_site_aniso.adp_23\nA 0.3(4) 0.3 0.3 0 0 0\n";
        compare(project.applyText(structure.file, phase + tensorLoop), "");
        project.analysis.fittingMode = row.tag;
        tryVerify(() => !project.calculating && project.fit.available, 10000, project.fit.unavailableReason);
        tensor = project.currentStructure.atomSiteAdps.item(0, "ani11");
        verify(tensor !== null);
        tensor.free = false;
        compare(tensor.free, false);
        verify(tensor.hasUncertainty);
        compare(tensor.uncertainty, 0.4);
        tryVerify(() => !project.calculating && project.fit.available, 10000, project.fit.unavailableReason);

        project.fit.start();
        tryVerify(() => atCompletion !== null, 15000);
        compare(project.fit.scanFitted, 2);
        compare(atStop, false, "The fixed tensor's old uncertainty has cleared when the fit stops running");
        compare(atCompletion, false, "The scan completion announces the projected fit result");
    }
}
