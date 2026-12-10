// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import "RenderedTable.js" as Render

WebAddressSession {
    function check_folder_refusal_data() {
        return [{tag: "linked", copy: false}, {tag: "copied", copy: true},
                {tag: "nexus-linked", copy: false, nexus: true},
                {tag: "nexus-copied", copy: true, nexus: true}];
    }

    function check_folder_refusal(data) {
        prepareMeasured();
        const project = Session.project;
        const state = () => [project.experiments.count, project.currentExperiment.text.inputText,
                             project.scan, project.canUndo, project.modified];
        const before = state();
        let refusal = "";
        const record = message => refusal = message;
        project.refused.connect(record);
        const relevant = text => data.nexus ? /(?:NeXus|HDF5)/i.test(text) &&
                            /separate experiments/i.test(text) : /\bGSAS\b/i.test(text);
        try {
            const address = openAddress("data");
            const storage = storageControls(address)[0];
            if (storage.checked !== data.copy)
                click(storage);
            compare(storage.checked, data.copy, "The downloaded folder uses the selected storage policy");
            submitAddress(address, origin() + (data.nexus ? "/nexus-folder/" : "/folder/"));
            const inlineReason = () => (address.opened ? Render.texts(address.contentItem).find(
                item => relevant(item.text))?.text : "") ?? "";
            let question;
            tryVerify(() => {
                settle();
                question = Probe.objectsWithProperty(app, "objectName").find(
                    item => item.objectName === "datasets.choice" && item.opened);
                return refusal !== "" || Boolean(question) || (address.opened && inlineReason() !== "");
            }, 10000, "The downloaded folder either offers the ordinary load question or refuses early");
            if (question) {
                const scan = findChild(question.contentItem, "datasets.scan");
                verify(scan?.visible && scan.enabled, "The folder offers the real Sequential choice");
                click(scan);
                const repeated = storageControls(question)[0];
                if (repeated && repeated.checked !== data.copy)
                    click(repeated);
                const ok = question.standardButton(Dialog.Ok);
                if (ok.enabled)
                    click(ok);
            }
            tryVerify(() => {
                settle();
                return refusal !== "" || (address.opened && inlineReason() !== "") ||
                       (question && Render.texts(question.contentItem).some(item => relevant(item.text)));
            }, 8000, "The downloaded scan is refused before publication");
            const reason = refusal || inlineReason() || Render.texts(question.contentItem).map(item => item.text).join(" ");
            if (data.nexus) {
                verify(relevant(reason) && /\b(?:one|single)\b[^.\n]*\bseries\b/i.test(reason),
                       "The NeXus refusal names both supported alternatives. " + reason);
            } else {
                verify(relevant(reason) && reason.includes("02-gsas.dat"),
                       "The refusal names the later GSAS file. " + reason);
            }
            compare(state(), before, "Refusing a downloaded folder leaves the original experiment and Undo intact");
            if (question?.opened)
                question.reject();
            if (address.opened)
                address.reject();
        } finally {
            project.refused.disconnect(record);
        }
    }

    function measured() {
        return Probe.rows(Session.project.currentExperiment.pattern)
                    .filter(row => Number.isFinite(row.intensityMeas))
                    .map(row => [row.x, row.intensityMeas, row.intensityMeasSu]);
    }

    function check_partial_recovery() {
        const input = JSON.parse(SettingsProof.fileObservation(mailbox, "legacy-links.json").text);
        Session.closeProject();
        verify(Session.openProject(input.project), "The saved project remains openable with its legacy online links");
        const project = Session.project;
        compare(project.experiments.count, 2, "Both linked experiments remain in the opened project");
        compare(project.currentExperiment.name, input.refused, "The unsupported link is the first experiment to resolve");
        project.downloadCollectionData();
        tryVerify(() => {
            settle();
            return Probe.rows(Session.loadWarnings).some(row => row.severity === "warning" &&
                /wavelength|calibration/i.test(row.message) && /copy/i.test(row.message));
        }, 12000, "Resolving the bad link warns about its missing calibration and copying the data");
        compare(measured(), [], "The refused online link never publishes recalculated measurements");
        project.currentExperimentIndex = 1;
        tryCompare(project.currentExperiment, "name", input.usable, 3000,
                   "The usable linked experiment remains selectable");
        tryVerify(() => {
            settle();
            return JSON.stringify(measured()) === JSON.stringify([[20, 25, 5], [35, 36, 6], [50, 49, 7]]);
        }, 10000, "The same open project still reads the usable link and its exact authored columns");
        compare(Session.project, project, "Recovering the usable link keeps the opened project");
    }
}
