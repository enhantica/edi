// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0
import EdiOnlineHttpFixture 1.0
import ReportAcceptance 1.0

OnlineLoadRefusalSession {
    readonly property var powderFiles: ["run01.xye", "run02.xye"]

    function savedProject() {
        return SettingsProof.fileObservation(mailbox, "saved-project-url").text.trim();
    }

    function check_repeated_folder_fetch() {
        const expired = OnlineHttpFixture.expiredWebCallbacks();
        const expected = {
            "run01.xye": "20 25 5\n35 36 6\n50 49 7\n",
            "run02.xye": "25 9 3\n40 16 4\n55 25 5\n"
        };
        let count = OnlineHttpFixture.webFolderResults().length;
        for (let round = 0; round < 3; ++round) {
            for (const accept of [true, false]) {
                const url = origin() + (accept ? "/repeat/" : "/missing/");
                OnlineHttpFixture.fetchWebFolder(Session, url);
                tryVerify(() => OnlineHttpFixture.webFolderResults().length === count + 1 ||
                                OnlineHttpFixture.expiredWebCallbacks() !== expired,
                          4000, "The production fetch calls its completion exactly once per listing");
                compare(OnlineHttpFixture.expiredWebCallbacks(), expired,
                        "A fetch completion only calls a callback object whose lifetime is still active");
                const outcome = OnlineHttpFixture.webFolderResults()[count++];
                compare(outcome.address, url, "The callback keeps the address for the request it completes");
                compare(outcome.files, accept ? expected : {},
                        "Only the successful callback publishes both independent pattern bodies");
                if (accept)
                    compare(outcome.error, "", "A valid folder completes without a refusal");
                else
                    verify(/404|not found|no file|listing/i.test(outcome.error),
                           "A missing folder completes with its own refusal reason");
            }
        }
        compare(OnlineHttpFixture.webFolderResults().length, count,
                "Alternating success and refusal leaves no duplicate completion");
    }

    function saveLinkedScan(project, question) {
        chooseOrganization(question, "scan", false);
        tryVerify(() => project.scan && !project.loadingData, 6000,
                  "The two downloaded files become an ordinary linked scan");
        checkLoadedFolder(project, 0, powderFiles, true);
        Session.setNextSaveData("linked");
        verify(Session.saveProjectAs(savedProject(), false, true),
               "The loaded web folder saves as a linked project");
    }

    function check_save_web_scan_data() {
        return [{tag: "mixed"}, {tag: "indexed"}];
    }

    function check_save_web_scan(data) {
        prepareMeasured();
        const project = Session.project;
        submitFolder(origin() + "/" + data.tag + "/", false);
        saveLinkedScan(project, openChoice("datasets.choice", "Load 2 datasets as"));
    }

    function check_reopen_web_scan() {
        Session.closeProject();
        verify(Session.openProject(savedProject()), "The saved web link opens in this fresh app process");
        const project = Session.project;
        tryVerify(() => {
            settle();
            return project.scan && project.experiments.count === powderFiles.length;
        }, 12000, "Cold opening reconstructs the scan listing from the original web source");
        checkLoadedFolder(project, 0, powderFiles, true);
    }

    function searchFolder(kind, url) {
        const search = Session.onlineSearch;
        search.kind = kind;
        search.sourceId = "web";
        search.setField("address", url);
        search.search();
        tryVerify(() => {
            settle();
            return search.searched && !search.busy && search.results.count > 0;
        }, 8000, "The web search stores a result for the addressed folder");
        compare(search.field("address"), url, "The completed search belongs to the submitted address");
    }

    function check_recall_web_scan() {
        prepareMeasured();
        const project = Session.project;
        const first = origin() + "/mixed/";
        searchFolder("data", first);
        searchFolder("structure", origin() + "/other/");
        const address = openAddress("data");
        const storage = storageControls(address)[0];
        if (storage.checked)
            click(storage);
        const search = Session.onlineSearch;
        search.kind = "data";
        search.sourceId = "web";
        verify(search.recall(), "The search recalls the first measured folder after the second search");
        compare(search.field("address"), first, "The recalled search has the first address");
        const row = Probe.rows(search.results).findIndex(result => result.name.includes("2 files"));
        verify(row >= 0, "The recalled results contain the first folder's two-file row");
        search.load(row, project, project.currentExperiment);
        saveLinkedScan(project, openChoice("datasets.choice", "Load 2 datasets as"));
    }

    function check_indexed_experiment() {
        resetProject(false);
        const project = Session.project;
        compare(project.structures.count, 0, "The indexed experiment starts without a companion structure");
        const address = openAddress("experiment");
        submitAddress(address, origin() + "/experiment-index/");
        tryVerify(() => {
            settle();
            return project.experiments.count === 1 && project.structures.count === 1;
        }, 8000, "The experiment's index entry supplies its listed companion structure");
        compare(project.currentStructure.cell.lengthA.value, 3.88,
                "The companion is the independently recorded CIF structure");
        compare(project.currentExperiment.instrument.parameterNamed("setup_wavelength").value, 1.494,
                "The indexed experiment keeps its independently recorded instrument");
        verify(/^lbco\s+/m.test(project.currentExperiment.text.inputText),
               "The imported experiment keeps its link to the companion structure");
    }
}
