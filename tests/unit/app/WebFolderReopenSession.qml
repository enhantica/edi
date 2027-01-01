// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import EdiOnlineHttpFixture 1.0
import ReportAcceptance 1.0
import "MeasuredLoad.js" as MeasuredLoad
import "SaveOutcome.js" as SaveOutcome
import "RenderedTable.js" as Render
import "UiInteraction.js" as Ui

OnlineLoadRefusalSession {
    readonly property var powderFiles: ["run01.xye", "run02.xye"]
    readonly property real editedScanCell: 6.125
    readonly property real movedScanCell: 6.625
    property real scanCellBeforeEdit
    property string scanSaveLocation
    property string scanWorkingFolder
    property var stagedDownload: null
    readonly property var nexusPatterns: [
        [[20, 9, 3], [30, 16, 4], [40, 25, 5], [50, 36, 6]],
        [[20, 49, 7], [30, 64, 8], [40, 81, 9], [50, 100, 10]],
        [[20, 121, 11], [30, 144, 12], [40, 169, 13], [50, 196, 14]]
    ]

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

    function prepareTextScan() {
        prepareMeasured();
        const wavelength = Session.project.currentExperiment.instrument.parameterNamed("setup_wavelength");
        verify(wavelength !== null, "The text scan template exposes its required wavelength");
        wavelength.value = 1.54;
        compare(wavelength.value, 1.54, "The text scan template supplies the wavelength missing from its files");
    }

    function saveLinkedScan(project, question) {
        chooseOrganization(question, "scan", false);
        // The options are asked for after the files are read (ADR-0126 point 2).
        MeasuredLoad.confirm(this, app, {uncheck: ["excludedRegions", "background", "scale"]});
        tryVerify(() => project.scan && !project.loadingData, 6000,
                  "The two downloaded files become an ordinary linked scan");
        checkLoadedFolder(project, 0, powderFiles, true);
        Session.setNextSaveData("linked");
        SaveOutcome.verifySave(this, Session, () => Session.saveProjectAs(savedProject(), false, true),
                               "The loaded web folder saves as a linked project");
    }

    function check_save_web_scan_data() {
        return [{tag: "mixed"}, {tag: "indexed"}];
    }

    function check_save_web_scan(data) {
        prepareTextScan();
        const project = Session.project;
        submitFolder(origin() + "/" + data.tag + "/", false);
        saveLinkedScan(project, openChoice("datasets.choice", "Load 2 datasets as"));
    }

    function check_reopen_web_scan_data() {
        return [{tag: "mixed-text", files: ["run01.xye", "run02.dat"]}];
    }

    function check_reopen_web_scan(data) {
        const files = data?.files ?? powderFiles;
        Session.closeProject();
        verify(Session.openProject(savedProject()), "The saved web link opens in this fresh app process");
        const project = Session.project;
        tryVerify(() => {
            settle();
            return project.scan && project.experiments.count === files.length;
        }, 12000, "Cold opening reconstructs the scan listing from the original web source");
        checkLoadedFolder(project, 0, files, true);
    }

    function check_save_linked_scan_as_copy_data() {
        return ["nexus", "web", "database", "local"].map(tag => ({tag}));
    }

    function loadScanForCopy(tag) {
        if (tag === "local") {
            Session.closeProject();
            verify(Session.openProject(savedProject()), "The authored project opens with its relative scan link");
            return;
        }
        if (tag === "nexus")
            prepareMeasured();
        else
            prepareTextScan();
        const project = Session.project;
        if (tag === "nexus") {
            submitFolder(origin() + "/series_two_theta.h5", false);
            const patterns = openChoice("datasets.fileSeries", "Load 3 patterns as");
            click(findChild(patterns.contentItem, "datasets.fileSeries.all"));
            click(patterns.standardButton(Dialog.Ok));
        } else {
            if (tag === "web") {
                submitFolder(origin() + "/mixed/", false);
            } else {
                const selector = openOnline(route("data"));
                selectSource(selector, "EasyDiffraction Database", Qt.Key_Down);
                searchFor("undo-scan");
                result("undo-scan", "Data");
                loadResult(0);
            }
            const question = openChoice("datasets.choice", "Load 2 datasets as");
            // Before: these sources offered fit policies. After: both offer the same organization choices.
            verifyDatasetChoices(question);
            chooseOrganization(question, "scan", false);
        }
        const options = findChild(app, "dataLoad.options");
        tryVerify(() => {
            settle();
            return options.opened || (project.scan && project.readyForEdit());
        }, 10000, "The linked load reaches its options or publishes its scan");
        if (options.opened)
            MeasuredLoad.confirm(this, app, {uncheck: ["excludedRegions", "background", "scale"]});
    }

    function check_database_separate() {
        prepareTextScan();
        const project = Session.project;
        const before = project.experimentGroups.count;
        const selector = openOnline(route("data"));
        selectSource(selector, "EasyDiffraction Database", Qt.Key_Down);
        searchFor("undo-scan");
        result("undo-scan", "Data");
        loadResult(0);
        const question = openChoice("datasets.choice", "Load 2 datasets as");
        verifyDatasetChoices(question);
        MeasuredLoad.run(this, app, project, () => chooseOrganization(question, "separate"),
                         {uncheck: ["excludedRegions", "background", "scale"]});
        compare(project.experimentGroups.count, before + powderFiles.length,
                "The collection entry contributes one experiment per authored file");
        compare(project.analysis.fittingMode, "single",
                "Separate collection data formerly switched to Joint and now start in Single");
    }

    function check_online_add_intent_data() {
        return ["database-one", "database-many", "address-one", "address-many"].map(tag => ({tag}));
    }

    function check_online_add_intent(data) {
        app.height = 1500;
        prepareTextScan();
        const project = Session.project;
        const location = Session.projectDirectoryUrl(project.path);
        const seeds = ["original-point.xye", "second-point.xye"];
        for (const [index, seed] of seeds.entries()) {
            verify(SettingsProof.write(location, seed, "20 16 1\n35 25 1\n50 36 1\n"),
                   "The original experiment has independently authored observations");
            if (index > 0)
                project.setDataJoin(project.currentExperiment);
            MeasuredLoad.run(this, app, project, () => {
                verify(project.loadDataInto(project.currentExperiment, SettingsProof.childUrl(location, seed)),
                       "Open the original measured dataset");
            });
        }
        verify(project.createExperiment(), "An unrelated empty experiment supplies the competing menu");
        const other = project.currentExperiment;
        const otherGroup = project.currentExperimentGroup;
        project.currentExperimentGroup = 0;
        const before = project.experimentGroups.count;
        const count = data.tag.endsWith("many") ? 2 : 1;
        const database = data.tag.startsWith("database");
        let answer;
        if (database) {
            const selector = openOnline(Object.assign(route("data"), {adding: true}));
            selectSource(selector, "EasyDiffraction Database", Qt.Key_Down);
            const entry = count === 1 ? "undo-one" : "undo-scan";
            searchFor(entry);
            result(entry, "Data");
            answer = () => loadResult(0);
        } else {
            const dialog = openAddress("data", true);
            const url = origin() + (count === 1 ? "/mixed/run01.xye" : "/mixed/");
            answer = () => submitAddress(dialog, url);
        }
        // Opening and dismissing another experiment's Load must leave the pending Add intact.
        MeasuredLoad.run(this, app, project, () => {
            SettingsProof.withBackgroundWorkHeld(() => {
                answer();
                closeCompetingLoadMenu(other);
            });
            if (count > 1) {
                const question = openChoice("datasets.choice", "Load 2 datasets as");
                compare(findChild(question.contentItem, "datasets.separate").text,
                        "One dataset of this experiment per file",
                        "The pending remote answer keeps its original Add organization");
                chooseOrganization(question, "separate");
            }
        });
        compare(project.experimentGroups.count, before, "Adding remote measurements creates no experiment groups");
        project.currentExperimentGroup = otherGroup;
        verify(project.currentExperiment.calculationOnly, "The unrelated experiment still has no data");
        project.currentExperimentGroup = 0;
        const files = Probe.rows(project.datasets).map(row => row.file);
        compare(files.slice().sort(), seeds.concat(powderFiles.slice(0, count)).sort(),
                "The initiating experiment retains its original file and owns each delivered measurement");
    }

    function scanSaveRequest() {
        const request = SettingsProof.fileObservation(mailbox, "scan-save-locations.json");
        return request.exists ? JSON.parse(request.text) : {};
    }

    function rememberScanDestination(url) {
        verify(SettingsProof.sameExistingPath(Session.projectLocation, SettingsProof.localPath(url)),
                "The moving save adopts the chosen persistent location");
        scanSaveLocation = Session.projectLocation;
        scanWorkingFolder = Session.project.path;
    }

    function checkScanDestination() {
        compare(Session.projectLocation, scanSaveLocation, "Undo preserves the last chosen save destination");
        compare(Session.project.path, scanWorkingFolder, "Undo keeps the last save's working folder");
    }

    function check_save_linked_scan_as_copy(data) {
        loadScanForCopy(data.tag);
        const project = Session.project;
        const request = scanSaveRequest();
        tryVerify(() => project.scan && project.hasLinkedData() && project.readyForEdit(), 8000,
                  "The chosen scan is linked and ready for an ordinary edit");
        if (data.tag !== "local") {
            Session.setNextSaveData("linked");
            SaveOutcome.verifySave(this, Session, () => Session.saveProjectAs(savedProject(), false, false),
                                   "Saving the original link records its complete declaration");
        }
        tryVerify(() => project.readyForEdit(), 8000, "The saved template can be edited");

        const cell = project.currentStructure.cell.lengthA;
        scanCellBeforeEdit = cell.value;
        verify(SettingsProof.write(mailbox, "before-copy-cell.txt", String(scanCellBeforeEdit)),
               "The cold reopen can compare to the cell before the first edit");
        verify(scanCellBeforeEdit !== editedScanCell, "The independent cell edit changes the original value");
        cell.value = editedScanCell;
        tryCompare(cell, "value", editedScanCell, 5000, "The single edit sets the authored cell length");
        tryVerify(() => project.readyForEdit(), 8000, "The cell edit has settled before Save As");
        const destination = SettingsProof.fileObservation(mailbox, "copied-project-url").text.trim();
        Session.setNextSaveData("copy");
        SaveOutcome.verifySave(this, Session, () => request.inPlace ? Session.save() :
            Session.saveProjectAs(destination, Boolean(request.archive), false),
            "Saving with Copy includes the scan in the open project");
        tryVerify(() => project.scan && !project.hasLinkedData() && project.readyForEdit(), 8000,
                  "The open project now reads the included scan");
        rememberScanDestination(destination);
    }

    function check_move_copied_scan() {
        const request = scanSaveRequest();
        const project = Session.project;
        const cell = project.currentStructure.cell.lengthA;
        cell.value = movedScanCell;
        tryCompare(cell, "value", movedScanCell, 5000, "The second edit distinguishes the two saves");
        tryVerify(() => project.readyForEdit(), 8000, "The later edit settles before the project moves");
        Session.setNextSaveData("linked");
        SaveOutcome.verifySave(this, Session, () => Session.saveProjectAs(request.next, Boolean(request.archive), false),
                               "The second moving Save As carries the local scan");
        rememberScanDestination(request.next);
        tryVerify(() => project.scan && !project.hasLinkedData() && project.readyForEdit(), 8000,
                  "The second Save As retains the local copy at the new location");
    }

    function check_undo_linked_scan_copy() {
        const project = Session.project;
        if (scanSaveRequest().next) {
            verify(project.canUndo, "The edit between saves is available to Undo");
            project.undo();
            tryCompare(project.currentStructure.cell.lengthA, "value", editedScanCell, 8000,
                       "The first Undo removes only the edit between saves");
            checkScanDestination();
            tryVerify(() => project.scan && !project.hasLinkedData() && project.readyForEdit(), 8000,
                      "Undoing the newer edit leaves the scan copied");
        }
        // ADR-0149 §6: the copying Save makes no step and earlier steps follow the copied data.
        verify(project.canUndo, "The original cell edit is still available to Undo");
        project.undo();
        tryCompare(project.currentStructure.cell.lengthA, "value", scanCellBeforeEdit, 8000,
                   "The next Undo goes back to the original cell length");
        tryVerify(() => project.scan && !project.hasLinkedData() && project.readyForEdit(), 8000,
                  "Undo of the cell edit leaves the scan reading the copied data");
        checkScanDestination();
        SaveOutcome.verifySave(this, Session, () => Session.save(),
                               "Saving again records the undone cell edit and copied scan");
        compare(Session.projectLocation, scanSaveLocation,
                "Ordinary Save writes the undone cell to the last persistent destination");
        tryVerify(() => project.scan && !project.hasLinkedData() && project.readyForEdit(), 8000,
                  "The saved scan still reads the included files");
    }

    function check_reopen_scan_after_copy_undo_data() {
        return check_save_linked_scan_as_copy_data();
    }

    function check_reopen_scan_after_copy_undo(data) {
        Session.closeProject();
        verify(Session.openProject(savedProject()), "The saved scan opens in a fresh app");
        tryVerify(() => Session.project?.currentStructure?.cell, 8000,
                  "The reopened template exposes its cell without needing the measured data");
        const project = Session.project;
        const witness = JSON.parse(SettingsProof.fileObservation(mailbox, "reopen-scan.json").text);
        compare(project.currentStructure.cell.lengthA.value, witness.cell,
                "The reopened project keeps the cell value from its own save");
        compare(project.hasLinkedData(), !witness.local, "The reopened scan keeps its authored storage policy");
        if (data.tag !== "nexus") {
            tryVerify(() => {
                settle();
                return project.scan && project.experiments.count === powderFiles.length;
            }, 12000, "The reopened text scan has both authored patterns");
            checkLoadedFolder(project, 0, powderFiles, true);
            return;
        }
        if (project.hasLinkedData()) {
            click(pendingDownload().button);
        }
        checkNexusPatterns(project, "After Undo and reopen");
    }

    function check_save_block_linked_nexus() {
        loadScanForCopy("nexus");
        const project = Session.project;
        tryVerify(() => project.scan && project.hasLinkedData() && project.readyForEdit(), 8000,
                  "The original web NeXus scan publishes a linked template");
        checkNexusPatterns(project, "Before saving the web link");
        project.currentExperimentIndex = 0;
        tryVerify(() => project.currentDatasetIndex === 0 && project.readyForEdit(), 8000,
                  "The linked project saves with its first pattern selected");
        Session.setNextSaveData("linked");
        SaveOutcome.verifySave(this, Session, () => Session.saveProjectAs(savedProject(), false, false),
                               "The project saves the original block-verified link");
    }

    function pendingDownload() {
        openPage({page: AppState.Page.Experiment, group: "experiments"});
        let chart, button;
        tryVerify(() => {
            settle();
            chart = AppState.mainView;
            button = chart && Render.descendants(chart).find(item =>
                Ui.exposed(item) && typeof item.clicked === "function" && item.text === "Download");
            return Boolean(button) && Render.texts(chart).some(item =>
                Ui.exposed(item) && item.text === "Data not downloaded yet");
        }, 5000, "The chart presents the standard empty-state title and Download action");
        return {chart, button};
    }

    function check_download_block_linked_nexus() {
        Session.closeProject();
        verify(Session.openProject(savedProject()), "The block-linked NeXus project opens with an empty cache");
        const project = Session.project;
        verify(project.hasLinkedData(), "The cold project still links to its web NeXus source");
        const directory = SettingsProof.fileObservation(mailbox, "downloaded-file-directory").text.trim();
        const leaf = "series_two_theta.h5";
        const address = origin() + "/" + leaf;
        verify(!SettingsProof.fileObservation(directory, leaf).exists,
               "The cold cache has no whole-file copy before Download");
        // Before: Download was in a status row. After: the empty chart owns it, with the address on the cell.
        const {chart, button} = pendingDownload();
        const sidebar = pageControl("group.experiments");
        verify(!Render.texts(sidebar).some(item => Ui.exposed(item) &&
               /not downloaded yet|downloaded when a fit starts/i.test(item.text)),
               "The sidebar contains no download status sentence");
        const cell = pageControl("experiments.datasets.0");
        verify(Render.descendants(cell).concat([cell]).some(item => Ui.exposed(item) &&
               String(item.toolTip ?? item.ToolTip.text ?? "").includes(address)),
               "The visible Datasets mark gives the original address on hover");
        verify(!Probe.rows(Session.loadWarnings).some(row =>
               /not downloaded|downloaded when a fit starts/i.test(row.message ?? "") ||
               String(row.message ?? "").includes(address)),
               "The pending download adds nothing to Messages");
        click(button);
        tryVerify(() => SettingsProof.fileObservation(directory, leaf).exists, 10000,
                  "Download publishes the verified whole NeXus file");
        checkNexusPatterns(project, "After Download");
        tryVerify(() => !Render.texts(chart).some(item => Ui.exposed(item) &&
                       item.text === "Data not downloaded yet"), 5000,
                  "Publishing the measured patterns clears the chart's pending-data state");
    }

    function checkNexusPatterns(project, stage) {
        tryVerify(() => {
            settle();
            return project.scan && project.experiments.count === nexusPatterns.length;
        }, 12000, stage + ": the NeXus scan lists all three authored patterns");
        for (let index = 0; index < nexusPatterns.length; ++index) {
            project.currentExperimentIndex = index;
            const expected = JSON.stringify(nexusPatterns[index]);
            tryVerify(() => {
                settle();
                return project.currentDatasetIndex === index && Probe.datasetReady(project) &&
                       JSON.stringify(measured()) === expected;
            }, 8000, stage + ": NeXus pattern " + (index + 1) + " reads its own authored rows " + expected);
        }
    }

    function check_refuse_changed_legacy_scan_data() {
        return [{tag: "checksum", reason: /checksum|digest|no longer match/i},
                {tag: "unreadable", reason: /0[01]-missing\.h5[^\n]*(?:404|not found|no file)/i}];
    }

    function check_refuse_changed_legacy_scan(data) {
        Session.closeProject();
        verify(Session.openProject(savedProject()), "The saved project remains openable with its declared link");
        const project = Session.project;
        tryVerify(() => {
            settle();
            return data.reason.test(project.lastError);
        }, 12000, "With no matching candidate, cold reopening reports the saved-link failure: " + project.lastError);
        compare(measured(), [], "A refused legacy link publishes no replacement observations");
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
        prepareTextScan();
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

    function check_existing_structure_data() {
        return ["address", "database"].map(route => ["same", "different"].map(content => ({
            tag: route + "-" + content, route, different: content === "different"
        }))).reduce((all, part) => all.concat(part), []);
    }

    function check_existing_structure(data) {
        resetProject(false);
        const project = Session.project;
        verify(project.loadStructure(SettingsProof.childUrl(mailbox, "held-structure.cif")),
               "The project already contains the structure named in the online experiment");
        const held = project.currentStructure;
        const expected = 3.88;
        tryVerify(() => held.cell.lengthA.value === expected, 3000,
                  "The local structure holds the independently chosen lattice length");
        const before = held.text.inputText;
        const messages = [];
        const record = text => messages.push(text);
        const namesBoth = text => /\blbco\b/i.test(text) && /\b(?:hrpt|lbco[_-]hrpt)\b/i.test(text);
        const explainsReuse = text => namesBoth(text) &&
            /different|differs|instead|already/i.test(text) && /use|keep|kept|retain/i.test(text);
        project.message.connect(record);
        project.information.connect(record);
        try {
            if (data.route === "address") {
                const address = openAddress("experiment");
                submitAddress(address, origin() + "/experiment-index/");
                tryCompare(address, "opened", false, 8000, "The indexed experiment imports successfully");
            } else {
                openOnline({page: AppState.Page.Experiment, group: "experiments", action: "experimentWeb"});
                searchFor("lbco-hrpt");
                result("lbco-hrpt", "Experiment");
                loadResult(0);
                tryCompare(onlineDialog, "opened", false, 8000, "The database experiment imports successfully");
            }
            tryCompare(project.experiments, "count", 1, 5000, "The requested experiment was added");
            compare(project.structures.count, 1, "The import retains the project's structure exactly once");
            compare(project.currentStructure.text.inputText, before, "The import cannot overwrite the held structure");
            verify(project.currentStructure.cell.lengthA.value === expected,
                   "The local lattice length survives the online import");
            const links = Probe.rows(project.currentExperiment.linkedStructures);
            verify(links.length === 1 && links[0].structureId === "lbco" && links[0].enabled,
                   "The imported experiment actively uses the existing project structure");
            if (data.different)
                tryVerify(() => messages.some(explainsReuse), 3000,
                          "The user is told which experiment uses the different existing structure");
            else
                verify(!messages.some(namesBoth), "Identical structure contents trigger no reuse notice");
        } finally {
            project.information.disconnect(record);
            project.message.disconnect(record);
        }
    }

    function check_observe_staged_download_data() {
        return ["file", "folder"].map(shape => ["finished", "refused", "cancelled"].map(outcome => ({
            tag: shape + "-" + outcome, folder: shape === "folder", outcome
        }))).reduce((all, part) => all.concat(part), []);
    }

    function check_observe_staged_download(data) {
        resetProject(false);
        const root = SettingsProof.childUrl(mailbox, "tmp");
        const baseline = Array.from(OnlineHttpFixture.stagingDirectories(root));
        const address = openAddress("structure");
        const url = origin() + (data.folder ? "/cleanup/" : "/cleanup/02-last.cif");
        const staged = () => Array.from(OnlineHttpFixture.stagingDirectories(root)).filter(name => !baseline.includes(name));
        submitAddress(address, url);
        tryVerify(() => Session.onlineSearch.busy && staged().length > 0, 6000,
                  "The real download creates a staging directory while the response is held");
        verify(SettingsProof.write(mailbox, "download-dirs.json", JSON.stringify(staged())),
               "The outer test records the actual staging directories observed during the request");
        stagedDownload = {address, url, staged, outcome: data.outcome, count: data.folder ? 2 : 1};
    }

    function check_cancel_staged_download() {
        const address = stagedDownload.address;
        verify(address.opened && Session.onlineSearch.busy, "The address still has a cancellable download");
        const cancel = findChild(address.footer, "webAddress.cancel");
        click(cancel);
        tryCompare(Session.onlineSearch, "busy", false, 3000,
                   "Cancel stops the real request before the response is released");
        verify(address.opened, "Cancelling a download keeps the address window open for correction");
        compare(addressField(address).text, stagedDownload.url, "Cancelling keeps the entered address");
        click(cancel);
        tryCompare(address, "opened", false, 3000, "Cancel closes the address when no download is active");
    }

    function check_finish_staged_download() {
        const state = stagedDownload;
        if (state.outcome === "refused") {
            addressRefusal(state.address, state.url, text => /404|not found|no file/i.test(text));
        } else {
            tryCompare(state.address, "opened", false, 8000, "The address closes after success or cancellation");
        }
        tryCompare(Session.project.structures, "count", state.outcome === "finished" ? state.count : 0, 5000,
                   "Only a finished download publishes the expected structures");
        // A successful delivery can still own its files until the loader or session is finished.
        // The outer test verifies their removal after the normal process exit.
        if (state.outcome !== "finished")
            tryVerify(() => state.staged().length === 0, 8000,
                      "Refusing or cancelling removes the observed staging folders in the live app");
        if (state.address.opened)
            state.address.reject();
        stagedDownload = null;
    }
}
