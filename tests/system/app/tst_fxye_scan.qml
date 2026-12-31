// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import "../../unit/app/MeasuredLoad.js" as MeasuredLoad
import "../../unit/app/SaveOutcome.js" as SaveOutcome
import "../../unit/app/UiInteraction.js" as Ui

TestCase {
    id: test
    name: "FxyeScan"
    when: windowShown
    property var app
    Component { id: window; Main { width: 1440; height: 900; visible: true } }

    function cleanup() {
        Session.closeProject();
        if (app) {
            app.close();
            app.destroy();
        }
    }

    function test_folder_keeps_both_observed_patterns() {
        // ADR-0136 §§2, 10–11: convert centidegrees and copy a GSAS folder as a scan.
        const fixture = Probe.repoUrl("tests/fixtures/table_display");
        const source = SettingsProof.copyProject(fixture);
        const destination = SettingsProof.copyProject(fixture);
        const patterns = [
            [[12.5, 100, 4.25], [12.75, 81, 3.75], [13, 64, 2.25]],
            [[12.5, 200, 4.25], [12.75, 181, 3.75], [13, 164, 2.25]]
        ];
        for (let index = 0; index < patterns.length; ++index) {
            const rows = patterns[index].map(row => [Math.round(row[0] * 100), row[1], row[2]].join(" "));
            const body = "TEMP " + (300 + index) + "\nBANK 1 3 3 CONS 1250 25 0 0 FXYE\n"
                       + rows.join("\n") + "\n";
            verify(SettingsProof.write(source, "run-" + (index + 1) + ".fxye", body),
                   "Each physical scan contains its own three authored GSAS measurements");
        }
        verify(Session.openProject(destination), "The destination is a saved constant-wavelength project");
        app = window.createObject(null);
        tryVerify(() => app.pagesBuilt > 0 && app.pagesBuilt === app.pagesWanted
                         && Probe.datasetReady(Session.project), 10000, "The project is ready for measured files");
        Ui.click(test, Probe, app, "appBar.tab.experiment");
        Ui.waitForWorkflowPage(test, app);
        const project = Session.project;
        MeasuredLoad.run(test, null, project, () => {
            project.listDatasetFolder(project.currentExperiment, source);
            let choice;
            tryVerify(() => (choice = Probe.objectsNamed(app, "datasets.choice").find(popup => popup.opened)),
                      8000, "Both .fxye files are discovered and the folder offers a scan");
            const scan = findChild(choice.contentItem, "datasets.scan");
            verify(scan?.visible && scan.enabled, "A folder of GSAS FXYE files can be loaded as a scan");
            mouseClick(scan, scan.width / 2, scan.height / 2);
            verify(scan.checked, "Pointer input selects the scan");
            const ok = choice.standardButton(Dialog.Ok);
            verify(ok?.enabled, "The selected scan can be confirmed");
            mouseClick(ok, ok.width / 2, ok.height / 2);
            const replacement = findChild(app, "datasets.replaceData") ?? findChild(app, "datasets.replaceScan");
            MeasuredLoad.answerOneWay(test, replacement, true);
        });
        verify(project.scan, "The copied FXYE files form one scan");
        compare(project.experiments.count, 2, "Both physical measurements are retained once");
        SaveOutcome.verifySave(test, Session, () => Session.save(), "Save writes the copied scan");
        const analysis = SettingsProof.text(destination, "analysis/analysis.edi");
        const folder = /^_sequential_fit\.data_dir\s+["']?(scans\/[^\s"']+)/m.exec(analysis)?.[1];
        verify(folder, "The saved scan points at its own copied observations");
        for (let index = 0; index < patterns.length; ++index) {
            const leaf = "run-" + (index + 1) + ".xye";
            const text = SettingsProof.text(destination, folder + "/" + leaf);
            const rows = text.split(/\r?\n/).map(line => line.trim())
                             .filter(line => /^\d/.test(line))
                             .map(line => line.split(/\s+/).map(Number));
            compare(rows, patterns[index], leaf + " keeps each bin in degrees with the authored counts and s.u.");
        }
    }
}
