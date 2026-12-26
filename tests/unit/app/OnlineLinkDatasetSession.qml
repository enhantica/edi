// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import EdiOnlineHttpFixture 1.0
import ReportAcceptance 1.0
import EasyApplication.Gui.Style as Style
import "RenderedTable.js" as Render
import "UiInteraction.js" as Ui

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
        verifyNoDownloadAction();
        verify(Session.save(),
               "The app can save a cold linked scan without downloading its data: " + Session.lastError);
        verifyNoDownloadAction();
    }

    function verifyNoDownloadAction() {
        const page = pageItem();
        verify(!Ui.find(page, "experiments.collectionDataPending", true) &&
               !Render.texts(page).some(item => /Not downloaded yet/i.test(item.text)),
               "The Experiment page has no Not downloaded yet row");
        verify(!Ui.find(page, "experiments.downloadData", true) &&
               !Render.texts(page).some(item => item.text === "Download"),
               "Linked data has no bulk Download action");
    }

    function checkStopOwnership(project, fitButton, progress) {
        const path = Probe.repoUrl("tests/fixtures/online_sources/three_points.xye");
        const assistant = ApplicationInfo.assistantBuilt ? Session.assistant : null;
        const status = Ui.find(Ui.windowRoot(app), "statusBar", true);
        let selection = "";
        const settlements = [];
        const record = (id, loaded) => settlements.push([id, loaded]);
        project.dataLoadSettled.connect(record);
        try {
            if (assistant) {
                selection = assistant.beginFileSelection(false);
                verify(selection !== "" && assistant.canCancel,
                       "An independent assistant file action is pending before the data operations overlap");
                status.assistantManualTakeover = true;
            }
            SettingsProof.withBackgroundWorkHeld(() => {
                const startRead = () => {
                    // The file replaces the scan, so the project asks first (ADR-0149). It is agreed to without the
                    // pointer, which holds the fit's action.
                    project.loadDatasets(project.currentExperiment, [path], false, false, []);
                    const questions = () => Probe.objectsNamed(app, "datasets.replaceScan").filter(item => item.visible);
                    tryVerify(() => questions().length === 1, 3000, "Reading a file into a scan asks once before it replaces the scan");
                    questions()[0].exit = null;  // no fade-out over the action the next click presses
                    questions()[0].accept();
                    tryVerify(() => questions().length === 0, 3000, "The answered question closes");
                    const id = project.startedDataLoad();
                    verify(id > 0 && project.loadingData,
                           "A local measured-data read starts alongside the held collection download: " + project.lastError);
                    tryVerify(() => project.readingData.includes("three_points.xye"), 3000,
                              "The local read has passed its display delay as all operations overlap");
                    return id;
                };
                const press = () => {
                    const x = fitButton.width - fitButton.height / 2;
                    const y = fitButton.height / 2;
                    const point = fitButton.mapToItem(app.contentItem, x, y);
                    mousePress(fitButton, x, y, Qt.LeftButton, Qt.NoModifier, 0);
                    return point;
                };
                const release = point => {
                    const local = fitButton.mapFromItem(app.contentItem, point.x, point.y);
                    verify(fitButton.contains(local) && Ui.rendered(fitButton),
                           "The same physical point remains inside the shared action at release");
                    mouseRelease(fitButton, local.x, local.y, Qt.LeftButton, Qt.NoModifier, 0);
                };

                project.fit.start();
                tryCompare(project.fit, "waitingForData", true, 3000,
                           "A separate fit request waits on the blocked collection transport");
                tryVerify(() => fitButton.Accessible.name === "Downloading… Stop", 3000,
                           "Before a load appears the shared action owns the queued fit");
                const fitPress = press();
                const load = startRead();
                verify(project.downloadTotal > project.downloadLocal && !project.fit.running,
                       "The transport is still downloading and the queued fit has not started running");
                if (assistant)
                    verify(assistant.canCancel && Ui.find(status, "assistant.stopVisibleAction", true),
                           "The independent assistant action retains a separate visible Stop");

                const visibleProgress = progress();
                verify(visibleProgress && Ui.rendered(visibleProgress) &&
                       visibleProgress.Accessible.role === Accessible.ProgressBar,
                       "One accessible progress bar is visible while the four operations overlap");
                compare(visibleProgress.Accessible.name, project.readingData,
                        "The named local read takes priority over both download counters and the queued fit");
                compare(fitButton.Accessible.name, "Stop",
                        "The shared status action names the higher-priority read");
                release(fitPress);
                verify(project.loadingData && project.fit.waitingForData && settlements.length === 0,
                       "A press owned by the queued fit cannot stop either operation after the read takes over");

                const readPress = press();
                project.cancelDataLoad();
                tryVerify(() => fitButton.Accessible.name === "Downloading… Stop", 3000,
                           "Cancelling the read returns ownership to the queued fit");
                release(readPress);
                compare(settlements, [[load, false]], "The first read publishes exactly its own cancelled request");
                verify(project.fit.waitingForData, "A press owned by the read cannot stop the fit after the read settles");

                const nextLoad = startRead();
                verify(nextLoad !== load, "The second read has an independent request identity");
                click(fitButton);
                compare(settlements, [[load, false], [nextLoad, false]], "A fresh shared Stop cancels only the named local read");
                verify(project.fit.waitingForData, "Stopping the named read leaves the independent fit queued");
                verify(project.downloadTotal > project.downloadLocal,
                       "The unrelated collection download remains pending after the shared Stop");
                if (assistant) {
                    verify(assistant.canCancel, "The shared Stop leaves the independent assistant action pending");
                    click(Ui.find(status, "assistant.stopVisibleAction", true));
                    tryCompare(assistant, "canCancel", false, 3000, "Assistant Stop retires only the assistant action");
                    compare(project.fit.waitingForData, true, "Assistant Stop preserves the independent queued-fit state");
                    compare(project.loadingData, false, "Assistant Stop preserves the independent local-read state");
                }
            });
        } finally {
            if (project.loadingData)
                project.cancelDataLoad();
            if (project.fit.waitingForData)
                project.fit.cancel();
            if (assistant && selection !== "") {
                assistant.cancelFileSelection(selection);
                status.assistantManualTakeover = false;
            }
            project.dataLoadSettled.disconnect(record);
        }
    }

    function check_linked_read_ahead() {
        const input = JSON.parse(SettingsProof.fileObservation(mailbox, "online-link.json").text);
        const index = JSON.stringify(input.index);
        const id = input.index.entries[0].id;
        Session.closeProject();
        verify(OnlineHttpFixture.attachExamples(Session), "The production collection uses the existing socket-free transport");
        OnlineHttpFixture.clearExamples();
        OnlineHttpFixture.exampleText(200, index);
        OnlineHttpFixture.exampleLocations(Session, fixture({file: "easydiffraction/"}));
        tryVerify(() => OnlineHttpFixture.exampleKnown(Session, id), 5000,
                  "The production collection accepts the complete independently hashed listing");
        if (input.archive) {
            OnlineHttpFixture.exampleText(200, index);
            verify(OnlineHttpFixture.exampleFile(200, input.archive), "The linked project archive can be served as an example");
        }
        OnlineHttpFixture.exampleText(200, index);
        const pointWidth = input.banks.length || 1;
        const window = 5 * pointWidth;
        for (let request = 0; request < 3 * window + 1; ++request) {
            verify(OnlineHttpFixture.exampleFile(200, input.pattern, true), "The transport holds each measured body until released");
            if (input.progress && request === 0)
                OnlineHttpFixture.exampleText(200, index, true); // Fit rechecks the listing.
        }

        if (input.archive)
            verify(Session.openExample(input.exampleId),
                   "The linked example opens through its published Examples entry: " + Session.lastError);
        else
            verify(Session.openProject(input.project), "The linked scan opens through the ordinary Project entry point");
        if (input.archive) {
            tryVerify(() => {
                settle();
                return Array.from(OnlineHttpFixture.exampleRequests()).some(url => url.endsWith("/projects/scan.zip"));
            }, 5000, "Examples requests this fixture's archive from the collection");
        }
        const requests = () => Array.from(OnlineHttpFixture.exampleRequests())
            .filter(url => url.includes("/data/")).map(url => decodeURIComponent(url.split("/").pop()));
        tryVerify(() => {
            settle();
            return Session.project !== null && requests().length > 0;
        }, 5000, "Opening starts measured-member read-ahead before any view or fit requests it");
        verify(input.first.includes(requests()[0]), "The background read begins at the scan's first point");
        verify(requests().length <= window, "Opening keeps at most the current point and four points ahead in flight");
        const project = Session.project;
        tryVerify(() => {
            settle();
            return app.pagesWanted > 0 && app.pagesBuilt === app.pagesWanted;
        }, 5000, "The linked project's real pages finish opening with transport held");
        openPage({page: AppState.Page.Experiment, group: "experiments"});
        verifyNoDownloadAction();
        AppState.open(AppState.Page.Analysis);
        settle();
        const fitButton = Ui.find(Ui.windowRoot(app), "statusBar.fit.button", true);
        verify(fitButton && fitButton.clickable && project.fit.available,
               "Fit is enabled before any measured file has arrived");
        if (pointWidth === 1) {
            const progress = () => Ui.find(Ui.windowRoot(app), "statusBar.fit.progress", true);
            const icon = Style.Fonts.icon("ed:download").text;
            const words = bar => [bar.text || "", ...Render.texts(bar).map(item => item.text)].join(" ");
            tryVerify(() => {
                settle();
                const bar = progress();
                return bar && bar.fontFamily === Style.Fonts.ptMono.name &&
                    words(bar).indexOf(icon) >= 0 && words(bar).indexOf("0/" + input.count) > words(bar).indexOf(icon);
            }, 2000, "The idle status bar shows its download icon and zero verified members");
            if (input.progress) {
                fitButton.pressAccessibleAction();
                const minimizer = Style.Fonts.icon("ed:minimizer").text;
                const showsCounts = (bar, fitted, downloaded) => {
                    const label = words(bar);
                    const start = label.indexOf(minimizer);
                    const count = label.indexOf(fitted + "/" + input.count, start);
                    const percent = label.indexOf(Math.round(100 * fitted / input.count) + "%", count);
                    const download = label.indexOf(icon, percent);
                    return start >= 0 && count > start && percent > count && download > percent &&
                        label.indexOf(downloaded + "/" + input.count, download) > download && !/\.xye\b/.test(label);
                };
                tryVerify(() => {
                    settle();
                    const bar = progress();
                    return bar && project.fit.waitingForData && !project.fit.running &&
                        fitButton.Accessible.name === "Downloading… Stop" &&
                        showsCounts(bar, 0, 0);
                }, 3000, "A fit queued behind the held download offers Downloading… Stop and shows both zero counters");
                verify(OnlineHttpFixture.releaseExample(0), "The first held scan member reaches the app");
                tryVerify(() => {
                    settle();
                    return OnlineHttpFixture.releaseExample(1);
                }, 5000, "The queued fit receives its checked collection listing");
                tryVerify(() => {
                    settle();
                    return requests().length >= 2 && OnlineHttpFixture.releaseExample(2);
                }, 5000, "The fit and read-ahead share the held transport for the next member");
                tryVerify(() => {
                    settle();
                    const bar = progress();
                    return bar && project.fit.running && !project.fit.waitingForData &&
                        fitButton.Accessible.name === "Stop" &&
                        project.fit.scanProcessed >= 2 && project.fit.scanFitted === 2 &&
                        project.downloadLocal === 2 && showsCounts(bar, 2, 2);
                }, 10000, "Two released files start the fit and advance its displayed percentage and verified download count");
                fitButton.pressAccessibleAction();
                return;
            }
            if (input.stopOwnership) {
                verify(OnlineHttpFixture.releaseExample(0),
                       "The transport publishes the currently selected member for editing");
                tryVerify(() => {
                    settle();
                    return Probe.datasetReady(project) && !project.calculating;
                }, 10000, "The selected member settles while the rest of the collection is still held");
                checkStopOwnership(project, fitButton, progress);
                return;
            }
        }

        const before = requests().length;
        const focusIndex = Math.floor(input.count / 2);
        openPage({page: AppState.Page.Experiment, group: "experiments"});
        project.currentExperimentIndex = focusIndex;
        let released = 0;
        tryVerify(() => {
            settle();
            if (requests().length > before) return true;
            if (released < before && OnlineHttpFixture.releaseExample(released)) released++;
            return false;
        }, 5000, "A view request is dispatched even while an earlier read-ahead window is held");
        verify(input.focus.includes(requests()[before]), "The requested point takes priority over unstarted read-ahead");
        tryVerify(() => {
            settle();
            const observed = requests();
            if (input.focus.every(name => observed.includes(name))) return true;
            if (released < observed.length && OnlineHttpFixture.releaseExample(released)) released++;
            return false;
        }, 5000, "Every bank at the requested point is fetched together");
        const ordered = requests().slice(before);
        compare(ordered.slice(0, pointWidth).sort(), input.focus.slice().sort(),
                "A point's banks are requested before any new read-ahead point");
        verify(ordered.length <= window, "A view requests a bounded number of points at either listing size");
        const wanted = requests().indexOf(input.focus[0]);
        if (wanted >= released)
            verify(OnlineHttpFixture.releaseExample(wanted), "The requested member's bytes enter the real download callback");
        tryVerify(() => SettingsProof.fileObservation(input.cache, input.focus[0]).exists, 5000,
                  "The authenticated requested member is published by name to the cache");
        if (input.bad) {
            project.currentExperimentIndex = input.count - 1;
            let bad = -1;
            tryVerify(() => {
                settle();
                const observed = requests();
                bad = observed.indexOf(input.bad);
                if (bad >= 0) return true;
                if (released < observed.length && OnlineHttpFixture.releaseExample(released)) released++;
                return false;
            }, 5000, "A later out-of-window member also reaches the transport");
            verify(OnlineHttpFixture.releaseExample(bad), "The wrong equal-length body is delivered for its recorded digest");
            try {
                tryVerify(() => {
                    settle();
                    const error = project.lastError + " " + Session.lastError;
                    return error.includes(input.bad) && /digest|checksum|SHA/i.test(error);
                }, 5000, "The app identifies the member refused for its wrong SHA-256");
            } finally {
                verify(!SettingsProof.fileObservation(input.cache, input.bad).exists,
                       "A rejected member is never published in the verified cache");
            }
        }
    }

    function check_embed_scan() {
        const fixture = JSON.parse(SettingsProof.fileObservation(mailbox, "online-link.json").text);
        Session.closeProject();
        verify(Session.openProject(fixture.project), "The recorded linked scan opens before its members are fetched");
        const project = Session.project;
        tryVerify(() => {
            settle();
            return Probe.datasetReady(project) && project.templateIndex === 1;
        }, 5000, "Automatic read-ahead restores the saved second template before embedding");
        Session.setNextSaveData("copy");
        verify(Session.saveProjectAs(fixture.target, fixture.zip, true),
               "The ordinary Save as operation includes the verified scan inputs: " + Session.lastError);
    }
}
