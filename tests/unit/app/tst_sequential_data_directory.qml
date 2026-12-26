// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import "RenderedTable.js" as Render
import "UiInteraction.js" as Ui

TestCase {
    id: test
    name: "SequentialDataDirectory"
    when: windowShown
    property var app
    Component { id: windowFactory; Main {} }

    function init() {
        app = windowFactory.createObject(null);
        verify(app !== null, "Changing the fit directory needs the actual Analysis page");
        app.requestActivate();
        tryCompare(app, "active", true, 2000, "The Analysis window receives real directory input");
    }

    function cleanup() {
        Session.closeProject();
        app.destroy();
    }

    function test_sequential_settings_follow_the_two_rows_and_persist() {
        const root = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/scan_template/project"));
        const oldPath = "experiments/d20_scan";
        const newPath = "experiments/alternate_scan";
        const dataset = "/all594687.dat";
        verify(SettingsProof.write(root, newPath + dataset, SettingsProof.text(root, oldPath + dataset)),
               "The directory edit has a second real directory inside the private project");
        verify(Session.openProject(root), "The scan template opens for the directory edit");
        Ui.click(test, Probe, app, "appBar.tab.analysis");
        Ui.click(test, Probe, app, "sideBar.tab.extras");
        Ui.expandGroup(test, Probe, app, "group.sequential_fit");
        const scope = Ui.control(Probe, app, "group.sequential_fit");
        const field = findChild(scope, "sequentialFit.dataDir");
        const pattern = findChild(scope, "sequentialFit.filePattern");
        verify(field !== null && pattern !== null, "Analysis shows the directory and the filename pattern");
        verify(field.enabled && !field.readOnly, "The sequential fit data directory must be editable");
        verify(pattern.enabled && !pattern.readOnly, "Files is an editable text field");
        const reverse = findChild(scope, "sequentialFit.reverse");
        const save = findChild(scope, "sequentialFit.savePatterns");
        verify(reverse !== null && save !== null, "Both sequential fit flags are visible in the group");
        const fields = [field, pattern, reverse, save];
        const positions = fields.map(item => item.mapToItem(scope.contentItem, 0, 0));
        compare(positions[0].y, positions[1].y, "Directory and Files share the first row");
        compare(positions[2].y, positions[3].y, "Reverse order and Save patterns share the second row");
        verify(positions[0].y < positions[2].y, "The two flags sit below the text fields");
        compare(positions[0].x, positions[2].x, "The left edges of both rows align");
        compare(positions[1].x, positions[3].x, "The right-hand fields align");
        verify(positions[0].x < positions[1].x, "Directory and Reverse order occupy the left half");
        for (const item of fields) {
            compare(item.width, field.width, "Each field occupies the same half-width");
        }
        compare(reverse.height, field.height - field.topInset, "Reverse order uses the editor box height");
        compare(save.height, reverse.height, "Both check boxes use equal-height boxes");
        compare(pattern.horizontalAlignment, TextInput.AlignLeft, "The Files value is left-aligned");
        checkBoxLabels(reverse, "Reverse order", "· last file first");
        checkBoxLabels(save, "Save patterns", "· CSV in analysis/patterns");
        const scan = Session.project.analysis.sequentialFit;
        verify(!scan.savePatterns, "Writing CSVs during a fit is off by default");
        const browse = Render.descendants(scope.contentItem).find(item => item.visible && item.enabled
            && typeof item.clicked === "function"
            && /browse|choose.*folder|select.*directory/i.test([item.objectName, item.text, item.toolTip].join(" ")));
        verify(browse !== undefined, "The data directory row includes an enabled browse control");
        const browsePoint = browse.mapToItem(field, 0, browse.height / 2);
        verify(browsePoint.y >= 0 && browsePoint.y <= field.height,
               "The browse control sits inside the data directory row");
        Ui.scrollIntoView(field);
        const point = Ui.clickPoint(field);
        verify(point !== null, "The data directory field is in the visible Analysis sidebar");
        Ui.click(test, Probe, app, "sequentialFit.dataDir");
        tryCompare(field, "activeFocus", true, 1000, "Clicking the directory field gives it keyboard focus");
        verify(SettingsProof.type(field, newPath) && SettingsProof.key(field, Qt.Key_Return),
               "The app accepts the typed directory through the field's normal editor");
        tryCompare(Session.project.analysis.sequentialFit, "dataDir", newPath, 2000,
                   "The declaration adopts the typed project-relative path");
        Ui.click(test, Probe, app, "sequentialFit.filePattern");
        tryCompare(pattern, "activeFocus", true, 1000, "Files accepts keyboard focus");
        verify(SettingsProof.type(pattern, "all*.dat") && SettingsProof.key(pattern, Qt.Key_Return),
               "The user can change Files through the editor");
        tryCompare(scan, "filePattern", "all*.dat", 2000, "The scan adopts the edited filename pattern");

        const wasReversed = scan.reverse;
        Ui.click(test, Probe, app, "sequentialFit.reverse.box");
        tryCompare(scan, "reverse", !wasReversed, 2000, "Reverse order updates the actual scan");
        Ui.click(test, Probe, app, "sequentialFit.savePatterns.box");
        tryCompare(scan, "savePatterns", true, 2000, "Save patterns updates the actual scan");
        Ui.saveProject(this, Session, "Saving the scan persists the four edited settings");
        Session.closeProject();
        verify(Session.openProject(root), "Reopening the scan loads the saved directory");
        const restored = Session.project.analysis.sequentialFit;
        compare(restored.dataDir, newPath, "The new directory survives reopening");
        compare(restored.filePattern, "all*.dat", "The edited Files value survives reopening");
        compare(restored.reverse, !wasReversed, "The changed Reverse order survives reopening");
        verify(restored.savePatterns, "The changed Save patterns setting survives reopening");
    }

    function test_large_scan_warns_before_fit_starts() {
        const root = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/scan_template/project"));
        const folder = "experiments/d20_scan";
        const data = SettingsProof.text(root, folder + "/all594687.dat");
        const selectedFiles = 501;
        const analysisPath = "analysis/analysis.edi";
        const analysis = SettingsProof.text(root, analysisPath);
        verify(SettingsProof.write(root, analysisPath,
                     analysis.replace("_sequential_fit.file_pattern *.dat", "_sequential_fit.file_pattern extra-*.dat")),
               "The fixture selects exactly the generated dataset cohort");
        verify(data.length > 0, "The large scan reuses a readable measured pattern");
        for (let i = 0; i < selectedFiles; i++) {
            verify(SettingsProof.write(root, folder + "/extra-" + i + ".dat", data),
                   "Each counted dataset exists in the private scan directory");
        }
        verify(Session.openProject(root), "The enlarged scan opens on the normal fit route");
        Ui.click(test, Probe, app, "appBar.tab.analysis");
        Session.project.analysis.fittingMode = "sequential";
        Session.project.analysis.sequentialFit.savePatterns = true;
        const fit = Session.project.fit;
        tryCompare(fit, "available", true, 10000, "The scan is ready to fit");
        Ui.click(test, Probe, app, "statusBar.fit.button");
        const statusBar = findChild(app.contentItem, "statusBar");
        verify(statusBar !== null, "Analysis exposes its actual status bar");
        const warning = findChild(statusBar, "statusBar.fit.patternsDialog");
        verify(warning !== null, "The real Fit button has the large-output question");
        tryCompare(warning, "opened", true, 4000, "A fit that would write more than 500 files asks first");
        const description = findChild(warning, "statusBar.fit.patternsDialog.text");
        verify(description !== null && description.text.includes("501 CSV files")
               && /[0-9]+(?:[.,][0-9]+)? [KMG]B/.test(description.text),
               "The warning names the selected file count and an estimated size");
        verify(!fit.running, "The scan waits for a decision before starting any fit");
        compare(warning.standardButton(Dialog.Yes).text, "Continue", "The first action fits and writes CSVs");
        compare(warning.standardButton(Dialog.No).text, "Fit without saving", "The second action fits without CSVs");
        compare(warning.standardButton(Dialog.Cancel).text, "Cancel", "The last action leaves the scan alone");
        mouseClick(warning.standardButton(Dialog.Cancel));
        tryCompare(warning, "opened", false, 3000, "Cancel closes the large-output warning");
        verify(!fit.running, "Cancelling starts no fit");
        verify(Session.project.analysis.sequentialFit.savePatterns, "Cancelling keeps the saved preference");
    }

    function checkBoxLabels(field, text, hint) {
        const checkbox = findChild(field, field.objectName + ".box");
        const explanation = findChild(field, field.objectName + ".hint");
        verify(checkbox !== null && checkbox.enabled, "Both flag controls are editable app check boxes");
        compare(checkbox.text, text, "The flag has the approved label");
        compare(checkbox.rightPadding, 0, "No extra padding separates the label from its hint");
        verify(explanation !== null && explanation.visible, "The explanation is visible beside its flag");
        compare(explanation.text, hint, "The gray hint explains the flag beside a middle dot");
    }
}
