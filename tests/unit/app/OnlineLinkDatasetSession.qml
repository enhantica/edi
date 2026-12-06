// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import "RenderedTable.js" as Render

DatasetLoadSession {
    function check_online_copy_default() {
        const project = prepareDatasets();
        const expected = JSON.parse(SettingsProof.fileObservation(mailbox, "online-link.json").text);
        openPage({page: AppState.Page.Experiment, group: "experiments"});
        pageControl("group.experiments").askDatasets(project.currentExperiment,
                                                     datasetInputs.files, expected.origins);
        const dialog = choice();
        const controls = Render.descendants(dialog.contentItem).filter(
            item => item.visible && typeof item.clicked === "function" && item.text === "Copy data into the project");
        compare(controls.length, 1, "An online measured scan has exactly one copy choice");
        const storage = controls[0];
        compare(dialog.copy, expected.copy, "The online default uses file count and actual bytes before any forced copy");
        verify(storage.enabled, "Files from one online entry can be linked");
        compare(storage.checked, expected.copy, "The online copy default uses file count and actual bytes");
        // Keyboard activation exercises the ordinary control and its checked-state binding.
        storage.forceActiveFocus();
        keyClick(Qt.Key_Space);
        compare(storage.checked, !expected.copy, "An explicit choice overrides the online default");
        compare(dialog.copy, !expected.copy, "The load dialog carries the operator's copy choice");
        dialog.reject();
    }

    function check_cold_online_reopen() {
        const expected = JSON.parse(SettingsProof.fileObservation(mailbox, "online-link.json").text);
        Session.closeProject();
        verify(Session.openProject(expected.project),
               "The app opens an unavailable linked scan with a saved nondefault template");
        openPage({page: AppState.Page.Experiment, group: "experiments"});
        verifyDownloadPending(expected.collectionId);
        verify(Session.save(),
               "The app can save a cold linked scan without downloading its data: " + Session.lastError);
        verifyDownloadPending(expected.collectionId);
    }

    function verifyDownloadPending(collectionId) {
        const status = pageControl("experiments.collectionDataPending");
        const labels = Render.descendants(status).filter(item => item.visible && typeof item.text === "string");
        verify(labels.some(item => item.text.includes(collectionId) && /Data not found|Not downloaded yet/.test(item.text)),
               "The Experiment page names the linked scan whose measured data is unavailable");
        const download = pageControl("experiments.downloadData");
        verify(download.enabled && download.text === "Download", "The missing online data is available through Download");
    }

    function check_embed_scan() {
        const fixture = JSON.parse(SettingsProof.fileObservation(mailbox, "online-link.json").text);
        Session.closeProject();
        verify(Session.openProject(fixture.project), "The recorded linked scan opens before its members are fetched");
        const project = Session.project;
        project.downloadCollectionData();
        tryVerify(() => {
            settle();
            return project.pendingCollectionData === "" && project.templateIndex === 1;
        }, 5000, "Downloading the verified scan restores its saved second template");
        Session.setNextSaveData("copy");
        verify(Session.saveProjectAs(fixture.target, fixture.zip, true),
               "The ordinary Save as operation includes the verified scan inputs: " + Session.lastError);
    }
}
