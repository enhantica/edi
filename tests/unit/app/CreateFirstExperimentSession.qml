// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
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

    // The computed powder types are Bragg only, with one dimensionality and
    // polarisation. The undrafted template also lists types the engine cannot run.
    readonly property var draftAvailability: [true, true, true, false, false, false, true, true, true]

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
            const project = Session.project;
            const outcomes = [];
            const record = (load, loaded) => outcomes.push([load, loaded]);
            project.dataLoadSettled.connect(record);
            try {
                loadResult(0);
                tryVerify(() => outcomes.length === 1, 10000,
                          "The database chooser delivers the local corrupt entry for one refusal");
                compare(outcomes, [[project.startedDataLoad(), false]],
                        "The database selection is refused before measurements are published");
            } finally {
                project.dataLoadSettled.disconnect(record);
            }
        }
        if (chooser.visible)
            click(findChild(chooser, route.cancel));
    }

    function checkSource(project, dialog, route, outcome) {
        const before = draftControls(dialog).map(item => item.enabled);
        const menu = openMenu("create-" + route.kind);
        const chooser = chooserFor(route);
        const first = project.draftExperiment === null;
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
                          "One pointer press reaches the actual chooser even during the first calculation");
            } catch (missing) {
                tryVerify(() => {
                    settle();
                    const available = project.draftExperiment ? draftAvailability : before;
                    return !menu.visible && !project.calculating && draftControls(dialog).every((item, index) =>
                        item?.visible && item.enabled === available[index]);
                }, 5000, "Even if the chooser never appears, finished calculation returns the Create controls");
                throw missing;
            }
            verify(dialog.visible, "The chooser keeps Create alive underneath");
            if (outcome === "choose")
                refuseSelection(chooser, route);
            else if (outcome !== "immediate") {
                tryVerify(() => { settle(); return !project.calculating; }, 12000,
                          "The first calculation can finish while the chooser is still open");
                verify(chooser.visible, "Calculation completion leaves the one requested chooser present");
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
                const instrument = route.kind === "instrument";
                const refusal = findChild(app, instrument ? "change.error" : "refusal.dialog");
                if (instrument || refusal?.visible) {
                    tryVerify(() => { settle(); return !!refusal?.opened; }, 5000,
                              "A refused choice that shows an error lets the user acknowledge it");
                    if (instrument)
                        verify(refusal.message.includes("bad.prm"), "The instrument refusal names the actual invalid file");
                    click(refusal.standardButton(Dialog.Ok));
                    tryVerify(() => { settle(); return !refusal.visible; }, 5000,
                              "Acknowledging the refused choice closes the error");
                }
            }
            try {
                tryVerify(() => {
                    settle();
                    return (!first || events.includes("finished")) && !project.calculating &&
                        !project.draftWaiting && dialog.opened &&
                        draftControls(dialog).every((item, index) => item?.visible && item.enabled === draftAvailability[index]);
                }, 8000, "Create restores the available type selectors, both Load buttons and Create after the choice");
            } catch (failure) {
                console.info("CREATE_PICKER_STATE " + JSON.stringify({
                    outcome, events, waiting: dialog.waiting, draftWaiting: project.draftWaiting,
                    calculating: project.calculating, opened: dialog.opened,
                    visible: draftControls(dialog).map(item => item?.visible),
                    enabled: draftControls(dialog).map(item => item?.enabled)
                }));
                throw failure;
            }
            settle();
            compare(events.filter(event => event === "asked"), ["asked"],
                    "The first calculation and chooser result cause exactly one request from this click");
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
            verify(events.includes("started") && events.includes("finished"),
                   "The chosen source actually overlaps the first experiment's calculation lifecycle: " + JSON.stringify(events));
            if (data.size === "large" && outcome !== "choose") {
                const end = events.indexOf("finished");
                const asked = events.indexOf("asked");
                const closed = events.indexOf("closed");
                verify(outcome === "immediate" ? asked < closed && closed < end : asked < end && end < closed,
                       "The large structure witnesses completion " +
                       (outcome === "immediate" ? "after the picker declines" : "while the picker is open") +
                       ": " + JSON.stringify(events));
            }
            // The same real entry must work again when the first calculation
            // finished before the request, with no new draft or duplicate ask.
            const draft = project.draftExperiment;
            verify(draft && project.experiments.count === 1,
                   "The first successful handoff owns just one temporary experiment");
            const again = checkSource(project, dialog, route, "cancel");
            verify(!again.includes("started"), "The settled re-open needs no new first calculation");
            compare(project.draftExperiment, draft, "The settled re-open belongs to the same draft");
            let dropped = 0;
            const onDrop = () => ++dropped;
            project.experimentDraftDropped.connect(onDrop);
            try {
                click(dialog.standardButton(Dialog.Cancel));
                tryVerify(() => { settle(); return !dialog.visible; }, 5000,
                          "One pointer click on Create's Cancel closes the dialog");
                tryCompare(project.experiments, "count", 0, 5000, "That same Cancel removes the temporary experiment in one step");
                compare(dropped, 1, "Cancel publishes exactly one draft rollback");
                compare(project.structures.count, 1, "Cancel leaves the original structure");
                compare(project.modified, modified, "Cancel restores the pre-draft modified state");
                compare(project.canUndo, canUndo, "Cancel leaves the pre-draft Undo state");
            } finally {
                project.experimentDraftDropped.disconnect(onDrop);
            }
        }
    }
}
