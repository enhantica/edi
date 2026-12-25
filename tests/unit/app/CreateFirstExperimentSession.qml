// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import "MeasuredLoad.js" as MeasuredLoad
import "UiInteraction.js" as Ui

LoadFileMenuSession {
    id: test
    name: "CreateFirstExperimentSession"

    readonly property var sources: ({
        files: {kind: "data", item: 0, property: "selectedFile", title: "Load measured data"},
        folder: {kind: "data", item: 1, property: "selectedFolder", title: "Choose a folder of data files"},
        database: {kind: "data", item: 2, name: "onlineLoad", cancel: "onlineLoad.close"},
        address: {kind: "data", item: 3, name: "webAddress", cancel: "webAddress.cancel"},
        instrument: {kind: "instrument", item: 0, property: "selectedFile", title: "Load an instrument file"}
    })

    function check_first_experiment_chooser_data() {
        const cases = [];
        for (const size of ["small", "large"])
            for (const route of Object.keys(sources))
                cases.push({tag: size + "-" + route, size, route});
        return cases;
    }

    function firstProject(size) {
        resetProject(false);
        const project = Session.project;
        verify(project.loadStructure(SettingsProof.childUrl(mailbox, size + ".cif")),
               "The ordinary structure reader opens the authored structure-only project");
        compare(project.structures.count, 1, "The project holds the one authored structure");
        compare(project.experiments.count, 0, "Opening the first Create dialog begins with no experiment");
        tryCompare(project, "calculating", false, 5000, "The structure-only input settles before Create");
        openPage(experimentPage);
        return project;
    }

    function draftControls(dialog) {
        return ["type.sampleForm", "type.beamMode", "type.radiationProbe", "type.scatteringType",
                "type.dimensionality", "type.polarisation", "loadData", "loadResolution"].map(suffix =>
            findChild(dialog.contentItem, "experiments.createDialog." + suffix))
            .concat([dialog.standardButton(Dialog.Ok)]);
    }

    function chooserFor(route) {
        const owner = pageControl("group.experiments");
        const choices = route.name ? Probe.objectsNamed(owner, route.name) :
            Probe.objectsWithProperty(owner, route.property).filter(item => {
                const facts = SettingsProof.projectDialogFacts(item);
                return item.title === route.title &&
                    (route.property === "selectedFile" ? facts.systemFile : facts.systemFolder);
            });
        const closed = choices.filter(item => !item.visible);
        compare(closed.length, 1, "The Experiment page owns one closed chooser for the requested source");
        return closed[0];
    }

    function activateSource(entry) {
        verify(waitForPolish(entry), "The menu delegate is laid out before choosing its source");
        const point = Ui.clickPoint(entry);
        verify(point, "The actual menu entry has an exposed pointer coordinate");
        const at = entry.mapToItem(app.contentItem, point.x, point.y);
        verify(at.x >= 0 && at.x < app.width && at.y >= 0 && at.y < app.height,
               "The source can be pressed through the window at its drawn position");
        mouseClick(app.contentItem, at.x, at.y, Qt.LeftButton);
    }

    // Submit only at the choice boundary. Empty or malformed local inputs cannot
    // fix the experiment type, and browser sources stay local to this test host.
    function refuseSelection(chooser, route) {
        if (route.property) {
            const leaf = route.kind === "instrument" ? "bad.prm" :
                route.property === "selectedFolder" ? "empty-folder" : "bad.xye";
            verify(SettingsProof.chooseProjectLocation(chooser, SettingsProof.childUrl(mailbox, leaf),
                                                       route.property === "selectedFolder"),
                   "The actual chooser returns the authored inadmissible selection");
            return;
        }
        if (route.name === "webAddress") {
            const field = findChild(chooser.contentItem, "webAddress.address");
            verify(field && field.enabled, "The web chooser exposes its live address input");
            field.text = "not a web address";
            click(findChild(chooser, "webAddress.ok"));
            tryVerify(() => chooser.error !== "", 5000,
                      "The web address chooser refuses the authored malformed address");
        } else {
            onlineDialog = chooser;
            tryVerify(() => {
                settle();
                return chooser.opened && !renderedLoadMenu?.visible;
            }, 5000, "The database chooser is open and its menu closed before anything is typed");
            searchFor("corrupt-data");
            result("corrupt-data", "Data");
            loadResult(0);
            waitedFor(() => { settle(); return shownReasons(createDialogOf()).length > 0 && !Session.project.loadingData; }, 10000,
                      "The database chooser delivers the local corrupt entry, which is refused with a reason");
        }
        if (chooser.visible)
            click(findChild(chooser, route.cancel));
    }

    function createDialogOf() { return findChild(app, "experiments.createDialog"); }

    function checkSource(project, dialog, route, outcome) {
        const before = draftControls(dialog).map(item => item.enabled);
        const menu = openMenu("create-" + route.kind);
        const chooser = chooserFor(route);
        const entry = sourceRows(menu, route.kind, true)[route.item];
        const events = [];
        const onCalculation = () => events.push(project.calculating ? "started" : "finished");
        const onVisibility = () => {
            events.push(chooser.visible ? "asked" : "closed");
            if (chooser.visible && outcome === "immediate")
                // Decline in the same delivery as the request, without waiting
                // for a rendered picker or depending on platform animation.
                Qt.callLater(() => { if (chooser.visible) dismiss(chooser, route); });
        };
        chooser.visibleChanged.connect(onVisibility);
        project.calculatingChanged.connect(onCalculation);
        try {
            activateSource(entry);
            try {
            tryVerify(() => { settle(); return events.includes("asked"); }, 8000,
                          "One pointer press reaches the actual chooser whatever the project has to calculate");
            } catch (missing) {
                tryVerify(() => {
                    settle();
                    return !menu.visible && !project.calculating && draftControls(dialog).every((item, index) =>
                        item?.visible && item.enabled === before[index]);
                }, 5000, "Even if the chooser never appears, finished calculation returns the Create controls");
                throw missing;
            }
            verify(dialog.visible, "The chooser keeps Create alive underneath");
            if (outcome === "choose")
                refuseSelection(chooser, route);
            else if (outcome !== "immediate") {
                for (let turn = 0; turn < 5; ++turn) {
                    wait(60);
                    settle();
                }
                verify(chooser.visible, "The one requested chooser stays while nothing is chosen");
                dismiss(chooser, route);
            }
            tryVerify(() => {
                settle();
                return !chooser.visible && !menu.visible;
            }, 5000, "The one source choice and its originating menu finish closing");
            if (outcome === "choose") {
                tryVerify(() => {
                    settle();
                    return !project.loadingData && !project.listingDatasetFolder;
                }, 10000, "The chosen inadmissible input has finished reading");
                if (route.kind === "instrument")
                    verify(refusedWithReason(dialog, "the invalid instrument file").some(text => text.includes("bad.prm")),
                           "The instrument refusal names the actual invalid file");
                else if (shownReasons(dialog).length > 0)
                    refusedWithReason(dialog, "the inadmissible choice");
            }
            try {
                tryVerify(() => {
                    settle();
                    return !project.calculating && dialog.opened &&
                        draftControls(dialog).every((item, index) => item?.visible && item.enabled === before[index]);
                }, 8000, "Create restores the available type selectors, both Load buttons and Create after the choice");
            } catch (failure) {
                console.info("CREATE_PICKER_STATE " + JSON.stringify({
                    outcome, events, waiting: dialog.waiting,
                    calculating: project.calculating, opened: dialog.opened,
                    visible: draftControls(dialog).map(item => item?.visible),
                    enabled: draftControls(dialog).map(item => item?.enabled)
                }));
                throw failure;
            }
            settle();
            compare(events.filter(event => event === "asked"), ["asked"],
                    "One click makes exactly one request, whatever the chooser answers");
            console.info("CREATE_PICKER_RECOVERED " + JSON.stringify({
                outcome, events, waiting: dialog.waiting,
                enabled: draftControls(dialog).map(item => item?.enabled)
            }));
            compare(draftField(dialog, "data").text, "", "The dismissed or refused choice did not publish data");
            compare(draftField(dialog, "instrument").text, "", "The dismissed or refused choice did not publish an instrument");
            return events;
        } finally {
            chooser.visibleChanged.disconnect(onVisibility);
            project.calculatingChanged.disconnect(onCalculation);
        }
    }

    function dismiss(chooser, route) {
        if (route.property)
            chooser.reject();
        else
            chooser.close();
    }

    function check_first_experiment_chooser(data) {
        const route = sources[data.route];
        const outcomes = ["immediate", "cancel", "choose"];
        for (const outcome of outcomes) {
            const project = firstProject(data.size);
            const modified = project.modified;
            const canUndo = project.canUndo;
            const dialog = createDialog();
            const controls = draftControls(dialog);
            verify(controls.every(Boolean), "Create materializes all six selectors and its three action controls");
            const baseline = controls.map(item => item.enabled);
            verify(baseline[0] && baseline[1] && baseline[2] && baseline.slice(6).every(Boolean),
                   "The default powder experiment offers its alternative types and all three actions");
            compare(project.experiments.count, 0, "Create has made no experiment before the source is chosen");
            const events = checkSource(project, dialog, route, outcome);
            const untouched = when => {
                compare(project.experiments.count, 0, when + " makes no experiment");
                compare(project.structures.count, 1, when + " leaves the original structure");
                compare(project.modified, modified, when + " leaves the modified state");
                compare(project.canUndo, canUndo, when + " leaves the Undo state");
            };
            verify(!events.includes("started"), "Choosing a source sets off no calculation: " + JSON.stringify(events));
            untouched("A chooser that gave nothing");
            // The same entry works again after the first answer, without a second request.
            const again = checkSource(project, dialog, route, "cancel");
            verify(!again.includes("started"), "Opening the source again sets off no calculation either");
            untouched("The same source opened again");
            click(dialog.standardButton(Dialog.Cancel));
            tryVerify(() => { settle(); return !dialog.visible; }, 5000,
                      "One pointer click on Create's Cancel closes the dialog");
            untouched("Cancel");
        }
    }

    // An entry of the database that can be read is collected like a file.
    function check_database_entry() {
        const project = firstProject("small");
        const canUndo = project.canUndo;
        const dialog = createDialog();
        const chooser = chooserFor(sources.database);
        activateSource(sourceRows(openMenu("create-data"), "data", true)[sources.database.item]);
        onlineDialog = chooser;
        tryVerify(() => { settle(); return chooser.opened && !renderedLoadMenu?.visible; }, 8000, "The database chooser opens over Create");
        takeKeyboard();
        searchFor("lbco-hrpt-xye");
        result("lbco-hrpt-xye", "Data");
        loadResult(0);
        MeasuredLoad.confirm(this, app);
        tryVerify(() => { settle(); return !chooser.visible && draftField(dialog, "data").text !== ""; }, 14000,
                  "The chosen entry stands in Create experiment");
        compare([project.experiments.count, project.canUndo], [0, canUndo], "The chosen entry is not in the project before Create");
        pressCreateAndWait(project, dialog);
        compare(project.experiments.count, 1, "Create makes the one experiment");
        verify(!project.currentExperiment.calculationOnly, "The experiment holds the entry's data");
        project.undo();
        decided(project);
        compare(project.experiments.count, 0, "One Undo takes it away");
    }
}
