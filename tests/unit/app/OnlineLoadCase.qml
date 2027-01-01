// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import EdiOnlineHttpFixture 1.0
import ReportAcceptance 1.0
import OnboardingAcceptance 1.0
import EasyApplication.Gui.Style as Style
import "RenderedTable.js" as Render
import "UiInteraction.js" as Ui
import "MeasuredLoad.js" as MeasuredLoad

TestCase {
    when: windowShown
    property var app
    property var onlineDialog
    property var renderedLoadMenu
    property bool loadGroupsOnly: false
    property bool managedKeyboard: false
    // The status bar asks before a change that cannot be undone, so a small window that needs the question has one.
    property bool asksInStatusBar: false

    Component { id: application; Main {} }

    Component {
        id: loadGroupsWindow
        ApplicationWindow {
            visible: true
            property bool showStructures: true
            readonly property Item activeGroup: showStructures ? structures : experiments
            footer: Loader {
                active: asksInStatusBar
                sourceComponent: StatusBar {}
            }
            DataLoadOptionsDialog {}
            StructuresGroup {
                id: structures
                width: Style.Sizes.sideBarContentWidth + leftPadding + rightPadding
                visible: showStructures
                project: Session.project
            }
            ExperimentsGroup {
                id: experiments
                width: Style.Sizes.sideBarContentWidth + leftPadding + rightPadding
                visible: !showStructures
                project: Session.project
            }
        }
    }

    function initTestCase() {
        Session.closeProject();
        OnboardingProbe.startClock();
        const factory = loadGroupsOnly ? loadGroupsWindow : application;
        app = factory.createObject(null, {width: 1300, height: 1000});
        verify(app !== null, "Online loading is exercised in the production window");
        app.requestActivate();
        resetProject();
        app.update();
        verify(waitForRendering(app.contentItem), "The production window renders before input");
    }

    function settle() {
        // The group-only window can keep resizing the headless Qt picker
        // inside the nested event pump. Resume pumping after the test answers
        // it. Full-window tests also drive an app question over an open chooser.
        if (loadGroupsOnly && (SettingsProof.projectFileDialogs(app, false).length ||
                              SettingsProof.projectFileDialogs(app, true).length))
            return;
        OnboardingProbe.incubate(app);
        OnboardingProbe.advanceClock(1000);
    }

    function localPath(url) {
        return decodeURIComponent(String(url).replace(Qt.platform.os === "windows" ? /^file:\/\/\// : /^file:\/\//, ""));
    }

    function resetProject(withControls = true) {
        Session.closeProject();
        verify(Session.createProject("load_menu", "", localPath(SettingsProof.childUrl(SettingsProof.emptyDirectory(), "load_menu"))),
               "The load menu starts from an isolated project");
        if (withControls) {
            verify(Session.project.createStructure(), "The structure page starts with a selected structure");
            verify(Session.project.createExperiment(), "The experiment page starts with a selected experiment");
            settle();
        }
    }

    function cleanup() { cleanupOnlineControls(); }

    function cleanupOnlineControls() {
        Session.onlineSources.remove("new-source");
        const page = pageItem();
        if (page) {
            for (const name of ["structures.load.menu", "experiments.load.menu", "experiments.load.dataMenu", "onlineLoad"]) {
                const popup = findChild(page, name);
                if (popup && popup.visible)
                    popup.close();
                if (popup && name === "onlineLoad")
                    popup.lastSource = {};
            }
        }
        const preferences = findChild(app, "preferences");
        if (preferences && preferences.visible)
            preferences.close();
        if (loadGroupsOnly)
            for (const chooser of Probe.objectsWithProperty(app, "selectedFile"))
                if (chooser.visible)
                    chooser.reject();
        onlineDialog = null;
        settle();
    }

    function cleanupTestCase() {
        OnboardingProbe.stopClock();
        if (app) {
            app.destroy();
            tryVerify(() => !app, 2000, "The shared window is destroyed before closing its project");
        }
        Session.closeProject();
    }

    function pageItem() {
        return loadGroupsOnly ? app.activeGroup : Ui.page(app);
    }

    function pageControl(name) {
        let control;
        tryVerify(() => {
            control = Ui.find(pageItem(), name, true);
            if (!control)
                settle();
            return !!control;
        }, 3000,
                  "The current page exposes its production control " + name);
        return control;
    }

    function click(item, beforeInput = null) {
        Ui.scrollIntoView(item);
        tryVerify(() => Ui.exposed(item) && item.enabled, 3000,
                  "The production control accepts pointer input: " + item.objectName);
        const point = Ui.clickPoint(item);
        let delay = 0;
        for (let parent = item.parent; parent; parent = parent.parent)
            if (typeof parent.pressDelay === "number")
                delay = Math.max(delay, parent.pressDelay + 1);
        beforeInput?.(item);
        mouseClick(item, point.x, point.y, Qt.LeftButton, Qt.NoModifier, delay);
        settle();
    }

    function openPage(data) {
        if (loadGroupsOnly) {
            app.showStructures = data.group === "structures";
            settle();
        } else {
            AppState.open(data.page);
            tryVerify(() => {
                const page = pageItem();
                if (app.appBarCentralTabs.currentIndex === data.page && page?.item &&
                    Math.abs(page.mapToItem(app.contentItem, 0, 0).x) < 1)
                    return true;
                OnboardingProbe.incubate(app);
                OnboardingProbe.advanceClock(100);
                return false;
            }, 5000, "The selected workflow page is built and in its visible viewport");
        }
        const group = pageControl("group." + data.group);
        if (group.collapsed)
            click(group.titleArea);
        verify(!group.collapsed, "The actual load group is expanded before interacting with it");
        return pageControl(data.group + ".load");
    }

    function onlineControl(name) {
        const find = () => Ui.find(onlineDialog.contentItem, "onlineLoad." + name);
        tryVerify(() => {
            if (find() !== null)
                return true;
            settle();
            return find() !== null;
        }, 3000, "The open dialog renders " + name);
        return find();
    }

    function bottomLoad() {
        const candidates = Probe.objectsWithProperty(onlineDialog, "text").concat(Render.descendants(onlineDialog));
        const button = candidates.find(item => item.text === "Load" && typeof item.clicked === "function");
        verify(button !== undefined, "The popup exposes its bottom Load action beside Close");
        return button;
    }
    function selectedLoad(row) {
        click(onlineControl("id." + row));
        const button = bottomLoad();
        verify(button.enabled, "Selecting an entry enables the bottom Load action");
        return button;
    }
    function loadResult(row) { click(onlineControl("id." + row)); }

    function measuredLoadButton(cell) {
        const button = Render.descendants(cell).find(item =>
            item !== cell && item.text === "Load" && typeof item.clicked === "function");
        verify(button && button.enabled, "The empty experiment cell provides its Load button");
        return button;
    }

    function loadMenu(data, beforeInput = null) {
        const load = openPage(data);
        const measured = data.action.startsWith("data");
        if (measured && data.adding) {
            const group = pageControl("group.datasets");
            if (group.collapsed)
                click(group.titleArea);
            click(pageControl("datasets.load"), beforeInput);
        } else if (measured) {
            const project = Session.project;
            const empty = !project.scan && project.currentExperiment.calculationOnly;
            const prefix = empty ? "experiments.loadData." : "experiments.datasets.";
            const cell = pageControl(prefix + project.currentExperimentGroup);
            click(empty ? measuredLoadButton(cell) : cell, beforeInput);
        } else {
            click(load, beforeInput);
        }
        const menuName = data.group + (measured ? ".load.dataMenu" : ".load.menu");
        let menu;
        tryVerify(() => {
            settle();
            menu = findChild(pageItem(), menuName);
            return menu?.opened;
        }, 3000, "The current workflow page opens its own Load menu: " + menuName);
        renderedLoadMenu = menu;
        return menu;
    }

    function check_first_load_while_later_pages_prepare(data) {
        const project = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/loop_parameter_ids/line-segment"));
        verify(Session.openProject(project), "The first Load click starts from a populated project's cold pages");
        const presses = [], actions = [];
        const onPress = () => {
            if (receiver.pressed)
                presses.push([app.pagesBuilt, app.pagesWanted]);
        };
        const onAction = () => actions.push([app.pagesBuilt, app.pagesWanted]);
        let receiver;
        try {
            const menu = loadMenu(data, item => {
                receiver = item;
                receiver.pressedChanged.connect(onPress);
                receiver.clicked.connect(onAction);
            });
            compare([presses.length, actions.length], [1, 1], "The receiving Load control reports one delivered press and one action");
            console.info("First Load events: " + JSON.stringify({route: data.tag, presses, actions}));
            verify([presses[0], actions[0]].every(([built, wanted]) => built < wanted),
                   "Both real Load events arrive while later workflow pages are still preparing");
            verify(menu.opened, "That first pointer click opens the selected control's own Load menu");
            menu.close();
        } finally {
            if (receiver) {
                receiver.pressedChanged.disconnect(onPress);
                receiver.clicked.disconnect(onAction);
            }
        }
    }

    function closeCompetingLoadMenu(experiment) {
        const project = Session.project;
        verify(project.currentExperiment !== experiment && experiment.calculationOnly,
               "An unrelated blank experiment owns the competing Load menu");
        const group = pageControl("group.experiments");
        const menu = findChild(pageItem(), "experiments.load.dataMenu");
        verify(menu !== null, "The competing experiment has the shared measured-data menu");
        group.openDataMenu(experiment, group.titleArea, true);
        settle();
        tryCompare(menu, "opened", true, 3000, "The unrelated measured-data menu opens while the first answer is held");
        compare(menu.target, experiment, "The competing menu belongs to the unrelated experiment");
        menu.close();
    }

    function menuAction(data) {
        const menu = loadMenu(data);
        const text = data.action === "dataFile" ? "From files on this computer…" :
            ["web", "experimentWeb"].includes(data.action) ? "From online database…" : null;
        const name = data.group + ".load." + data.action;
        const action = Array.from({length: menu.count}, (_, index) => menu.itemAt(index))
            .find(item => text ? item.text === text : item.objectName === name);
        verify(action !== undefined, "The chosen Load group offers its requested action");
        return action;
    }

    function openOnline(data) {
        app.requestActivate();
        click(menuAction(data));
        onlineDialog = findChild(pageItem(), "onlineLoad");
        verify(onlineDialog !== null, "The workflow page owns the online dialog");
        tryVerify(() => {
            settle();
            return onlineDialog.opened;
        }, 3000, "The online dialog opens before its controls receive input");
        return onlineControl("source");
    }

    function check_local_load_replaces_online_load() {
        resetProject();
        const project = Session.project;
        const onlineCredits = [];
        const settled = [];
        const credit = (kind, id) => onlineCredits.push([kind, id]);
        const settleLoad = (id, loaded) => settled.push([id, loaded]);
        AppState.onlineEntryLoaded.connect(credit);
        project.dataLoadSettled.connect(settleLoad);
        try {
            const entry = "lbco-hrpt-xye";
            // This cancellation exercise owns its index and payload. The public
            // collection can rename entries independently of the two load routes.
            Session.onlineSources.add();
            Session.onlineSources.setKinds("new-source", ["data"]);
            Session.onlineSources.setUrl("new-source", String(fixture({ file: "easydiffraction/" })));
            openOnline({ page: AppState.Page.Experiment, group: "experiments", action: "dataWeb" });
            Session.onlineSearch.sourceId = "new-source";
            searchFor(entry);
            result(entry, "Data");
            const dialog = onlineDialog;
            let remoteId = 0;
            let localId = 0;
            const replace = () => {
                remoteId = project.startedDataLoad();
                if (project.loadDataInto(project.currentExperiment, Probe.repoUrl("tests/fixtures/online_sources/three_points.xye")))
                    localId = project.startedDataLoad();
            };
            dialog.aboutToHide.connect(replace);
            try {
                loadResult(0);
                tryVerify(() => localId > 0, 10000, "Closing the admitted online load starts the local replacement");
                verify(remoteId > 0 && remoteId !== localId, "The two routes start distinct loads");
                MeasuredLoad.confirm(this, app);
                tryVerify(() => settled.length === 2, 15000, "Both started load numbers settle");
                compare(settled, [[remoteId, false], [localId, true]],
                        "Only the local request receives a successful settlement");
                compare(onlineCredits, [], "An unrelated local settlement never credits a discarded online entry");
                compare(project.currentExperiment.dataFile, "three_points.xye",
                        "The current experiment contains the local file instead of the online one");
            } finally {
                dialog.aboutToHide.disconnect(replace);
            }
        } finally {
            AppState.onlineEntryLoaded.disconnect(credit);
            project.dataLoadSettled.disconnect(settleLoad);
        }
    }

    function check_new_experiment_wavelength() {
        const experiment = Session.project.currentExperiment;
        const wavelength = Probe.rows(experiment.instrument).find(
            row => row.parameter && row.parameter.name === "setup_wavelength");
        verify(wavelength !== undefined, "The new constant-wavelength experiment has a wavelength");
        compare(wavelength.parameter.value, 1, "A newly created experiment starts at one angstrom");
    }

    function check_actions_and_formats_data() {
        return [
            {tag: "structure", page: AppState.Page.Structure, group: "structures",
             groups: [["Structure", ".cif .mcif .edi", "COD · EasyDiffraction"]]},
            {tag: "experiment", page: AppState.Page.Experiment, group: "experiments",
             groups: [["Full experiment", ".edi .cif", "EasyDiffraction"]]}
        ];
    }

    function check_actions_and_formats(data) {
        resetProject();
        openPage(data);
        const entity = data.group === "experiments" ? "experiment" : "structure";
        let items;
        tryVerify(() => {
            settle();
            items = ["create", "load", "duplicate"].map(action =>
                Ui.find(pageItem(), data.group + "." + action, true));
            if (!items.every(item => item && typeof item.mapToItem === "function"))
                return false;
            const [first, second, third] = items.map(item => item.mapToItem(app.contentItem, 0, item.height / 2));
            return first.x < second.x && second.x < third.x &&
                   Math.abs(second.y - first.y) < 1 && Math.abs(third.y - first.y) < 1;
        }, 3000, "Create, Load and Duplicate share one rendered row in that order");
        const [create, load, duplicate] = items;
        verify(["Create", "Create " + entity].includes(create.text), "The first action creates this entity");
        compare(load.text.replace(/\s*[▾▼]$/, ""), create.text.replace("Create", "Load"),
                "The Load and Create buttons use the same short or full entity label");
        compare(duplicate.text, create.text.replace("Create", "Duplicate"),
                "The third action duplicates this entity using the same label width");
        const carets = ["fa-solid:caret-down", "ed:caret-down"].map(icon => Style.Fonts.icon(icon));
        Ui.scrollIntoView(load);
        tryVerify(() => {
            settle();
            return /[▾▼]$/.test(load.text) || Render.texts(load).some(item => Ui.rendered(item) &&
                carets.some(caret => item.font.family === caret.family && item.text === caret.text));
        }, 3000, "The rendered Load button includes its downward menu caret");
        click(load);
        const menu = findChild(pageItem(), data.group + ".load.menu");
        verify(menu !== null, "The current page owns a Load menu");
        tryCompare(menu, "opened", true, 3000, "The Load menu opens over the current page");
        compare(menu.count, 4 * data.groups.length, "Only the declared headers and actions occupy the menu");
        for (const [index, group] of data.groups.entries()) {
            const header = menu.itemAt(4 * index);
            compare(header.text, group[0], "The menu names the kind of input it accepts");
            verify(typeof header.triggered !== "function" && typeof header.clicked !== "function",
                   "Group headings are inert labels without an item action");
            const heldIndex = menu.currentIndex;
            mouseMove(header, header.width / 2, header.height / 2);
            settle();
            verify(menu.currentIndex === heldIndex || menu.currentIndex === -1, "Hovering a section label does not select another menu action");
            mouseClick(header, header.width / 2, header.height / 2);
            settle();
            verify(menu.opened, "Clicking a section label leaves the Load menu open");
            verify(menu.currentIndex === heldIndex || menu.currentIndex === -1, "Clicking a section label does not select another menu action");
            const actions = [
                ["From file…", group[1]],
                ["From online database…", group[2]],
                ["From web address…", "Link to a file or folder"]
            ];
            for (const [offset, [labelText, hint]] of actions.entries()) {
                const action = menu.itemAt(4 * index + offset + 1);
                compare(action.text, labelText, "The group presents the file, database and address actions in order");
                const glyph = Style.Fonts.icon(action.fontIcon);
                const labels = Render.texts(action.contentItem).filter(
                    item => Ui.rendered(item) && !(item.font.family === glyph.family && item.text === glyph.text));
                compare(labels.map(item => item.text), [labelText, hint],
                        "The action displays only its name and its own formats or sources");
                compare(String(labels[1].color), String(Style.Colors.themeForegroundMinor),
                        "The format or source hint uses the secondary text colour");
            }
        }
        if (data.group === "experiments") {
            menu.close();
            tryVerify(() => {
                settle();
                return !menu.visible;
            }, 3000, "The full experiment menu releases the measured-data cell");
            const dataCell = pageControl("experiments.loadData.0");
            verify(dataCell.enabled && dataCell.caretVisible,
                   "The empty experiment exposes a measured-data menu in its table cell");
            click(measuredLoadButton(dataCell));
            const dataMenu = findChild(pageItem(), "experiments.load.dataMenu");
            tryCompare(dataMenu, "opened", true, 3000, "The empty dataset cell opens the separate measured-data menu");
            compare(dataMenu.target, Session.project.currentExperiment,
                    "The row's measured-data menu targets its own experiment");
            // Before: format hints and separate series actions. After: just the four data sources.
            const rows = Array.from({length: dataMenu.count}, (_, index) => dataMenu.itemAt(index))
                .filter(item => item && item.visible && typeof item.triggered === "function");
            compare(rows.map(item => item.text),
                    ["From files on this computer…", "From a folder on this computer…",
                     "From EasyDiffraction database…", "From web address…"],
                    "The measured-data menu lists the four sources in order");
            verify(rows.every(item => item.enabled && (item.hint ?? "") === ""),
                   "All measured-data source actions are enabled and carry no format or source hint");
            dataMenu.close();
            tryVerify(() => {
                settle();
                return !dataMenu.visible;
            }, 3000, "The dataset menu releases the experiment page");
        }
    }

    function check_from_web_opens_source_selector_data() {
        return [
            {tag: "structure", page: AppState.Page.Structure, group: "structures", action: "web",
             sources: ["Crystallography Open Database (COD)", "EasyDiffraction Database"], fields: ["ID", "Name", "Formula", "Elements", "Space group"]},
            {tag: "experiment", page: AppState.Page.Experiment, group: "experiments", action: "experimentWeb",
             sources: ["EasyDiffraction Database"], fields: ["ID", "Name", "Formula", "Elements", "Radiation", "Technique", "Instrument"]},
            {tag: "measured", page: AppState.Page.Experiment, group: "experiments", action: "dataWeb",
             sources: ["EasyDiffraction Database"], fields: ["ID", "Name", "Formula", "Elements", "Radiation", "Technique", "Instrument"]}
        ];
    }

    function check_from_web_opens_source_selector(data) {
        resetProject();
        const selector = openOnline(data);
        try {
            const sources = Array.from({length: selector.count}, (_, index) => selector.textAt(index));
            compare(sources, data.sources, "The database window lists only the enabled collections in order");
            compare(selector.currentText, data.sources[0], "The source selector shows the default database");
            const content = onlineDialog.contentItem;
            const fields = Render.descendants(content).filter(
                item => /^onlineLoad\.(field|choice)\./.test(item.objectName) && Ui.rendered(item));
            const position = field => field.parent.mapToItem(content, 0, 0);
            fields.sort((left, right) => {
                const a = position(left);
                const b = position(right);
                return a.y - b.y || a.x - b.x;
            });
            const labels = fields.map(field => {
                if (field.objectName.startsWith("onlineLoad.choice."))
                    return field.currentText.replace(/^Any ([a-z])/, (_, initial) => initial.toUpperCase());
                return field.placeholderText.split(", ", 1)[0];
            });
            compare(labels, data.fields, "The source renders its declared search fields in order with ID first");
            if (data.group === "structures")
                checkPreferences(onlineDialog);
        } finally {
            cleanupOnlineControls();
        }
    }

    function checkPreferences(dialog) {
        dialog.close();
        settle();
        tryCompare(dialog, "visible", false, 3000, "The search dialog closes before opening Preferences");
        const button = Ui.find(Ui.windowRoot(app), "appBar.button.preferences");
        verify(button !== null, "The production app bar exposes the Preferences action");
        click(button);
        const preferences = findChild(app, "preferences");
        verify(preferences !== null, "The application opens its production Preferences dialog");
        const projects = findChild(preferences, "preferences.tab.projects");
        verify(projects !== null, "Preferences has the Projects tab for online sources");
        click(projects);
        const table = findChild(preferences, "preferences.online.sources");
        tryVerify(() => table !== null && table.visible, 3000, "The Projects tab shows its online sources table");
        Ui.scrollIntoView(table);
        for (const [id, name, kinds] of [
            ["cod", "Crystallography Open Database (COD)", ["Structures"]],
            ["easydiffraction", "EasyDiffraction Database", ["Structures", "Experiments", "Measured data", "Projects"]]
        ]) {
            const row = "preferences.online.source.";
            const cell = () => Render.descendants(table).find(item => item.objectName === row + "name." + id);
            tryVerify(() => cell() !== undefined, 3000, "Preferences lists " + name + " as an online source");
            compare(cell().value, name, "The source has the same name in Preferences and the search selector");
            const tags = Render.descendants(table).find(item => item.objectName === row + "kinds." + id);
            tryVerify(() => tags !== undefined && tags.children.length > 0, 3000,
                      "Preferences renders entry type tags for the source");
            compare(Array.from(tags.children).filter(item => typeof item.label === "string" && Ui.rendered(item))
                    .map(item => item.label), kinds, "Preferences lists the entry types provided by this source");
        }
    }

    function fixture(data) {
        return Qt.resolvedUrl("../../fixtures/online_sources/" + data.file);
    }

    function snapshot(data) {
        const project = Session.project;
        const structure = data.kind === "Structure";
        const block = structure ? project.currentStructure : project.currentExperiment;
        return {
            structures: project.structures.count,
            experiments: project.experiments.count,
            inputs: block ? block.text.inputText : "",
            pattern: !structure && block && !block.calculationOnly ? Probe.rows(block.pattern).map(
                row => [row.x, row.intensityMeas, row.intensityMeasSu]) : []
        };
    }

    function loadFromDisk(data) {
        const project = Session.project;
        const file = fixture(data);
        if (data.kind === "Structure")
            return project.loadStructure(file);
        if (data.kind === "Experiment")
            return project.loadExperiments([file]);
        MeasuredLoad.run(this, app, project, () =>
            verify(project.loadDataInto(project.currentExperiment, file), "The local measured-data comparator starts its real file read"));
        return true;
    }

    function searchFor(id) {
        const field = onlineControl("field.id");
        // The menu that led here gives the focus back once it has closed, so it closes before the field is clicked.
        settle();
        tryVerify(() => onlineDialog.opened, 5000, "The dialog has opened before its search field is clicked");
        click(field);
        tryVerify(() => {
            settle();
            return field.activeFocus;
        }, 2000, "The open search field accepts keyboard input; the focus is at " + app.activeFocusItem);
        keyClick(Qt.Key_A, Qt.ControlModifier);
        keyClick(Qt.Key_Backspace);
        for (const character of id)
            keyClick(character);
        compare(field.text, id, "The search ID is entered through the dialog field");
        click(onlineControl("search"));
    }

    function result(id, kind) {
        compare(onlineControl("id.0").text, id, "The result displays the independent fixture ID");
        compare(Probe.rows(Session.onlineSearch.results).map(row => row.kind), [kind.toLowerCase()],
                "Each popup returns only its own entry kind without a Kind column");
        compare(Ui.find(onlineDialog.contentItem, "onlineLoad.row.1"), null,
                "The selected route returns only its requested fixture entry");
    }

    function check_disk_parity_data() {
        return [
            {tag: "structure", page: AppState.Page.Structure, group: "structures", action: "web",
             id: "lbco", kind: "Structure", file: "easydiffraction/structures/lbco.cif"},
            {tag: "experiment", page: AppState.Page.Experiment, group: "experiments", action: "experimentWeb",
             id: "lbco-hrpt", kind: "Experiment", file: "easydiffraction/experiments/lbco_hrpt.edi"},
            {tag: "measured", page: AppState.Page.Experiment, group: "experiments", action: "dataWeb",
             id: "lbco-hrpt-xye", kind: "Data", file: "easydiffraction/data/lbco_hrpt.xye"}
        ];
    }

    function prepare(data) {
        resetProject(false);
        if (data.kind === "Structure")
            verify(Session.project.createStructure(), "Structure loading starts with an existing structure");
        if (data.kind === "Experiment")
            verify(Session.project.loadStructure(fixture({file: "easydiffraction/structures/lbco.cif"})),
                   "The full experiment has its independently authored linked structure");
        if (data.kind === "Data") {
            verify(Session.project.createExperiment(), "The measured project has a separate first experiment");
            verify(Session.project.createExperiment(), "Measured loading targets a second experiment");
        }
    }

    function check_disk_parity(data) {
        prepare(data);
        const before = snapshot(data);
        verify(loadFromDisk(data), "The ordinary local loader opens the committed fixture: " + Session.project.lastError);
        const expected = snapshot(data);
        verify(expected.inputs !== before.inputs, "The fixture changes the selected structure or experiment");
        if (data.kind === "Data")
            verify(expected.pattern.length > 0 && expected.pattern[0][1] !== undefined,
                   "The disk reference exposes the measured intensities");
        Session.project.undo();
        compare(snapshot(data), before, "Undo restores the identical starting state for the web load");

        const selectedIndex = Session.project.currentExperimentIndex;
        const selector = openOnline(data);
        if (data.kind === "Structure")
            selectSource(selector, "EasyDiffraction Database", Qt.Key_Down);
        searchFor(data.id);
        result(data.id, data.kind);
        if (data.kind === "Data")
            MeasuredLoad.run(this, app, Session.project, () => loadResult(0));
        else
            loadResult(0);
        tryVerify(() => {
            settle();
            return !onlineDialog.visible;
        }, 3000, "A successful load closes the real dialog");
        const actual = snapshot(data);
        compare(actual.structures, expected.structures, "The two routes create the same number of structures");
        compare(actual.experiments, expected.experiments, "The two routes create the same number of experiments");
        compare(actual.inputs, expected.inputs, "The selected block has the same input values as its disk counterpart");
        compare(actual.pattern, expected.pattern, "Every measured coordinate, intensity and uncertainty matches disk");

        if (data.kind === "Data") {
            compare(Session.project.currentExperimentIndex, selectedIndex,
                    "Measurements go into the selected experiment");
            const first = Probe.rows(Session.project.experiments)[0].experiment;
            verify(first !== null && first.calculationOnly,
                   "Loading into the second experiment leaves the first without observations");
        }
    }

    function check_new_target_import_data() {
        return [
            {tag: "local-cancel", local: true, cancel: true},
            {tag: "local-corrupt", local: true, cancel: false},
            {tag: "local-valid", local: true, success: true},
            {tag: "web-valid", id: "valid-data", success: true},
            {tag: "web-corrupt", id: "corrupt-data"},
            {tag: "web-refused-probe", id: "unsupported-probe"}
        ];
    }

    function check_new_target_import(data) {
        resetProject(false);
        const project = Session.project;
        compare(project.experiments.count, 0, "The selected-target fixture begins before explicit creation");
        openPage({page:AppState.Page.Experiment, group:"experiments"});
        click(pageControl("experiments.create"));
        const create = Ui.experimentDialog(this, app, "experiments.createDialog");
        compare(project.experiments.count, 0, "Opening the type dialog leaves the project empty");
        click(Ui.dialogButton(create, "experiments.createDialog.create"));
        tryVerify(() => { settle(); return !create.visible; }, 5000, "Accepting Create releases the experiment page");
        compare(project.experiments.count, 1, "The learner explicitly creates the experiment before importing data");
        verify(project.currentExperiment.calculationOnly && project.canUndo, "The created empty experiment has its own Undo entry");
        const route = {page: AppState.Page.Experiment, group: "experiments",
                       action: data.local ? "dataFile" : "dataWeb"};
        if (data.local) {
            click(menuAction(route));
            let chooser;
            tryVerify(() => {
                chooser = Probe.objectsWithProperty(app, "selectedFile").find(
                    item => item.visible && /measured data/i.test(item.title));
                return chooser !== undefined;
            }, 3000, "From file opens the real measured-data chooser");
            if (data.cancel)
                chooser.reject();
            else {
                const file = fixture({file: data.success ? "three_points.xye" : "corrupt.xye"});
                chooser.reject();
                tryCompare(chooser, "visible", false, 3000, "The initial chooser closes before its starting file is set");
                chooser.currentFolder = fixture({file: ""});
                chooser.selectedFile = file;
                app.requestActivate();
                click(menuAction(route));
                tryCompare(chooser, "visible", true, 3000, "The real menu reopens the chooser with its initial selection");
                settle();
                compare(String(chooser.selectedFile), String(file), "The actual local chooser holds the requested fixture file");
                let acceptedFile;
                const observed = () => { acceptedFile = String(chooser.selectedFile); };
                chooser.accepted.connect(observed);
                try {
                    if (data.success)
                        MeasuredLoad.run(this, app, project, () => chooser.accept());
                    else
                        chooser.accept();
                } finally {
                    chooser.accepted.disconnect(observed);
                }
                compare(acceptedFile, String(file), "The actual accepted signal carries the chosen local fixture");

            }
            tryCompare(chooser, "visible", false, 3000, "The local chooser settles after its answer");
        } else {
            openOnline(route);
            searchFor(data.id);
            result(data.id, "Data");
            if (data.success)
                MeasuredLoad.run(this, app, project, () => loadResult(0));
            else {
                const outcomes = [];
                const record = (id, loaded) => outcomes.push([id, loaded]);
                project.dataLoadSettled.connect(record);
                try {
                    loadResult(0);
                    tryVerify(() => outcomes.length === 1, 10000,
                              "A refused web import reports one terminal outcome");
                    compare(outcomes, [[project.startedDataLoad(), false]],
                            "The downloaded data is refused before publication");
                    verify(project.lastError !== "", "A refused web import explains what failed");
                } finally {
                    project.dataLoadSettled.disconnect(record);
                }
            }
            tryCompare(onlineDialog.search, "busy", false, 3000, "The downloaded file reaches the import boundary");
            tryCompare(onlineDialog, "visible", false, 3000,
                       "The online popup hands off the download before the data read settles");
        }
        if (data.success) {
            compare(project.experiments.count, 1, "Import fills the explicitly created experiment without adding another");
            const rows = Probe.rows(project.currentExperiment.pattern).map(
                row => [row.x, row.intensityMeas, row.intensityMeasSu]);
            compare(rows, [[21.5, 17.25, 0.75], [22.75, 31.75, 1.25], [25.125, 23.5, 1.5]],
                    "The new experiment contains every coordinate, count and uncertainty from the fixture");
            verify(project.canUndo, "The completed import can be undone");
            project.undo();
        }
        compare(project.experiments.count, 1, "Refusal or Undo preserves the explicitly created experiment");
        verify(project.currentExperiment !== null && project.currentExperiment.calculationOnly,
               "Refusal or Undo leaves the selected experiment empty");
        verify(project.canUndo, "The learner can still undo the preceding explicit creation");
        project.undo();
        compare(project.experiments.count, 0, "The next Undo removes creation rather than a hidden failed-import edit");
        compare(project.currentExperiment, null, "Undo creation restores the original empty selection");
        verify(!project.canUndo, "Refusal and completed import Undo add no hidden history entries");
        if (data.local && data.cancel) {
            verify(typeof project.setNewExperimentType === "function",
                   "A new-target type selection has a validation boundary before creation");
            verify(project.setNewExperimentType("sampleForm", "single crystal"),
                   "Single-crystal neutron data is a supported new-target selection");
            verify(!project.setNewExperimentType("radiationProbe", "xray"),
                   "The unsupported single-crystal X-ray probe change is refused");
            compare(project.newExperimentRadiationProbeToken, "neutron",
                    "A refused probe change retains the supported pending type");
            compare(project.experiments.count, 0, "A refused pending type change creates no experiment");
            verify(!project.canUndo, "A refused pending type change creates no Undo entry");
        }
    }

    function check_late_delivery_data() {
        return check_disk_parity_data().map(row => Object.assign({}, row, {remove: false}))
            .concat([Object.assign({}, check_disk_parity_data()[2], {tag: "removed-target", remove: true})]);
    }

    function check_late_delivery(data) {
        prepare(data);
        const selector = openOnline(data);
        if (data.kind === "Structure")
            selectSource(selector, "EasyDiffraction Database", Qt.Key_Down);
        searchFor(data.id);
        result(data.id, data.kind);
        const project = Session.project;
        onlineControl("results").selectWithModifiers(0, Qt.NoModifier);
        // Keep the ownership change in this frame, before the transport callback.
        onlineDialog.loadSelected();
        verify(onlineDialog.search.busy, "The selected file has an outstanding delivery");
        if (data.remove) {
            const target = project.currentExperiment;
            project.removeExperiment(project.currentExperimentIndex);
            verify(OnlineHttpFixture.finishRemoval(target),
                   "The removed target is actually destroyed before the queued file is delivered");
            compare(project.experiments.count, 1, "Only the other experiment survives the removal");
        } else {
            Session.closeProject();
            verify(Session.createProject("successor", "", String(SettingsProof.emptyDirectory())),
                   "A distinct project replaces the originating project before delivery");
            if (data.kind === "Experiment")
                verify(Session.project.loadStructure(fixture({file: "easydiffraction/structures/lbco.cif"})),
                       "The replacement project could accept the full experiment if delivery escaped");
        }
        const active = Session.project;
        const before = snapshot(data);
        tryCompare(onlineDialog.search, "busy", false, 3000, "The outstanding download settles");
        app.update();
        verify(waitForRendering(app.contentItem), "The replacement or surviving page processes the deferred file reply");
        compare(Session.project, active, "Late delivery cannot change the active project");
        compare(snapshot(data), before, "Late delivery changes neither the new project nor the surviving target");
    }

    function check_disabled_source_data() {
        return [{tag: "button", dispatch: false}, {tag: "stale-dispatch", dispatch: true}];
    }

    function check_disabled_source(data) {
        const route = {page: AppState.Page.Experiment, group: "experiments", action: "experimentWeb"};
        openOnline(route);
        const search = onlineDialog.search;
        const sources = Session.onlineSources;
        const disabled = Array.from({length: search.sources.count}, (_, index) => search.sources.keyAt(index))
            .filter(id => id !== "web");
        verify(disabled.includes("easydiffraction"), "The previously selected fixture source is initially enabled");
        onlineDialog.close();
        settle();
        try {
            for (const id of disabled)
                sources.setEnabled(id, false);
            const selector = openOnline(route);
            compare(selector.count, 0, "Disabling collections leaves the database window without a source");
            if (data.dispatch) {
                search.sourceId = "easydiffraction";
                search.setField("id", "lbco-hrpt");
                search.search();
                verify(!search.busy, "Dispatch refuses a stale disabled id before starting work");
                compare(search.results.count, 0, "A disabled source cannot return its known matching entry");
            } else {
                verify(!Render.descendants(onlineDialog.contentItem).some(item =>
                           item.visible && item.objectName === "onlineLoad.field.address"),
                       "Disabling all collections never exposes an address field in the database dialog");
            }
        } finally {
            for (const id of disabled)
                sources.setEnabled(id, true);
        }
    }

    function check_cod_http_data() {
        return [
            {tag: "spacegroup", elements: "Ag Al Ba C Co H La O Zn", checkUrl: true},
            {tag: "extra-elements", elements: "Ag Al Ba C Co H La O Zn", checkUrl: false},
            {tag: "comma", elements: "Ag,Al,Ba,C,Co,H,La,O,Zn", checkUrl: false},
            {tag: "semicolon", elements: "Ag;Al;Ba;C;Co;H;La;O;Zn", checkUrl: false}
        ];
    }

    function check_cod_http(data) {
        resetProject(false);
        const search = Session.onlineSearch;
        verify(OnlineHttpFixture.attach(search), "The real search receives a socket-free COD transport");
        OnlineHttpFixture.clear();
        const body = SettingsProof.fileObservation(fixture({file: ""}), "cod_response.json");
        verify(body.exists, "The independent COD-shaped response is present");
        OnlineHttpFixture.enqueue(200, String(JSON.parse(body.text).length));
        OnlineHttpFixture.enqueue(200, body.text);
        openOnline({page: AppState.Page.Structure, group: "structures", action: "web"});
        search.setField("space_group", "P 21/c");
        search.setField("elements", data.elements);
        search.search();
        tryCompare(search, "busy", false, 3000, "The injected COD answer settles in the production search");
        const requests = OnlineHttpFixture.requests();
        compare(requests.length, 2, "The entered element list reaches count and details requests once each");
        if (data.checkUrl) {
            const query = OnlineHttpFixture.query(requests[0]);
            compare(query.spacegroup, "P 21/c", "COD requests its documented spacegroup parameter");
            compare(query.sg, undefined, "COD's response field spelling is absent from the request");
        }
        result("9001003", "Structure");
    }

    function check_outage_class_data() {
        const rows = [];
        for (const route of ["search", "download", "index"]) {
            for (let status = 500; status <= 599; ++status)
                rows.push({tag: route + "-" + status, route: route, status: status, error: 0});
            for (const error of [401, 499, 102, 199])
                rows.push({tag: route + "-error-" + error, route: route, status: 0, error: error});
        }
        return rows;
    }

    function check_outage_class(data) {
        resetProject(false);
        const search = Session.onlineSearch;
        verify(OnlineHttpFixture.attach(search), "The outage gate replaces only the HTTP transport");
        OnlineHttpFixture.clear();
        const selector = openOnline({page: AppState.Page.Structure, group: "structures", action: "web"});
        if (data.route === "index") {
            addIndexSource();
        }
        if (data.route === "download") {
            const body = SettingsProof.fileObservation(fixture({file: ""}), "cod_response.json");
            const hit = JSON.parse(body.text).filter(row => String(row.file) === "9001003");
            OnlineHttpFixture.enqueue(200, String(hit.length));
            OnlineHttpFixture.enqueue(200, JSON.stringify(hit));
            searchFor("9001003");
        }
        OnlineHttpFixture.enqueueError(data.status, data.error);
        if (data.route === "download") {
            onlineControl("results").selectWithModifiers(0, Qt.NoModifier);
            onlineDialog.loadSelected();
        }
        else searchFor("");
        tryCompare(search, "busy", false, 3000, "The outage reaches the shipped callback");
        verify(search.unreachable, "Every server or proxy outage is classified as unavailable");
        verify(search.alternativeId !== "", "Every server or proxy outage offers an alternate source");
        verify(onlineControl("alternative").visible, "The alternate source is offered in the popup");
        if (data.route !== "index") {
            const field = onlineControl("field.id");
            field.forceActiveFocus();
            keyClick(Qt.Key_A, Qt.ControlModifier);
            keyClick(Qt.Key_Backspace);
            clickAlternative(onlineControl("alternative"));
            tryCompare(selector, "currentText", "EasyDiffraction Database", 3000, "The alternate source remains usable");
            result("lbco", "Structure");
        }
    }

    function addIndexSource() {
        Session.onlineSources.add();
        Session.onlineSources.setKinds("new-source", ["structure"]);
        Session.onlineSources.setUrl("new-source", "https://collection.invalid");
        Session.onlineSearch.sourceId = "new-source";
    }

    function check_malformed_index_data() {
        return ["bytes:1e30", "bytes:1e100", "bytes:9223372036854775808", "bytes:9007199254740994",
                "bytes:-1", "bytes:12.5", "schema", "kind", "duplicate", "absolute", "parent", "cell-short", "cell-type", "no-files"]
            .map(value => ({tag: value}));
    }

    function check_malformed_index(data) {
        resetProject();
        const search = Session.onlineSearch;
        verify(OnlineHttpFixture.attach(search), "Malformed indexes enter the shipped HTTP callback");
        OnlineHttpFixture.clear();
        const selector = openOnline({page: AppState.Page.Structure, group: "structures", action: "web"});
        addIndexSource();
        const body = SettingsProof.fileObservation(fixture({file: "easydiffraction/"}), "index.json");
        verify(body.exists, "Malformed documents start from the independent collection fixture");
        const doc = JSON.parse(body.text);
        const entry = doc.entries[0];
        const tag = data.tag;
        if (tag.startsWith("bytes:")) entry.files[0].bytes = Number(tag.substring(6));
        else if (tag === "schema") doc.schema = "edi-data-index/999";
        else if (tag === "kind") entry.kind = "unknown";
        else if (tag === "duplicate") doc.entries.push(entry);
        else if (tag === "absolute") entry.files[0].path = "/escaped.cif";
        else if (tag === "parent") entry.files[0].path = "../escaped.cif";
        else if (tag === "cell-short") entry.cell = [1, 2, 3];
        else if (tag === "cell-type") entry.cell = [1, 2, 3, 90, 90, "bad"];
        else if (tag === "no-files") entry.files = [];
        OnlineHttpFixture.enqueue(200, JSON.stringify(doc));
        searchFor("");
        tryCompare(search, "busy", false, 3000, "Malformed remote indexes finish without crashing");
        compare(search.results.count, 0, "A malformed index publishes no partial entries");
        verify(search.message !== "" && !search.unreachable, "A malformed index reports a parse failure, distinct from an outage");
    }

    function check_collection_entry_data() {
        return [{tag: "lbco", kind: "structure", name: "La0.5Ba0.5CoO3"},
                {tag: "lbco-hrpt", kind: "experiment", name: "La0.5Ba0.5CoO3 at HRPT"},
                {tag: "lbco-hrpt-xye", kind: "data", name: "La0.5Ba0.5CoO3 pattern from HRPT"}];
    }

    function check_collection_entry(data) {
        resetProject();
        const shape = {page: data.kind === "structure" ? AppState.Page.Structure : AppState.Page.Experiment,
                       group: data.kind === "structure" ? "structures" : "experiments",
                       action: data.kind === "structure" ? "web" : data.kind === "experiment" ? "experimentWeb" : "dataWeb"};
        const selector = openOnline(shape);
        if (data.kind === "structure") selectSource(selector, "EasyDiffraction Database", Qt.Key_Down);
        searchFor(data.tag);
        result(data.tag, data.kind === "structure" ? "Structure" : data.kind === "experiment" ? "Experiment" : "Data");
    }

    function check_collection_examples() {
        // The Examples are the app's own catalogue; a collection serves the files of an example the catalogue lists
        // (edi ADR-0068). A project that only a collection has is neither listed nor opened as an example.
        const model = Session.examples;
        model.filterProperty = "";
        model.filterValue = "";
        model.searchText = "";
        verify(model.count > 0, "The Examples list shows the app's own catalogue");
        for (let i = 0; i < model.count; ++i)
            verify(model.text(i, "exampleId") !== "lbco-hrpt-project", "An entry of a collection adds no row to the Examples list");
        const before = Session.project;
        verify(!Session.openExample("lbco-hrpt-project"), "A project the catalogue does not list is not opened as an example");
        verify(Session.lastError.includes("lbco-hrpt-project"), "The refusal names the project that was asked for: " + Session.lastError);
        verify(!Session.openingExample && Session.project === before, "A refused example leaves the open project alone");
    }

    function check_unavailable_http_data() {
        return [
            {tag: "service-503", status: 503},
            {tag: "download-503", status: 503, download: true},
            {tag: "absent-file", status: 404, download: true},
            {tag: "missing-entry", status: 200}
        ];
    }

    function check_unavailable_http(data) {
        resetProject(false);
        const search = Session.onlineSearch;
        verify(OnlineHttpFixture.attach(search), "HTTP status comes from the socket-free fixture transport");
        OnlineHttpFixture.clear();
        const selector = openOnline({page: AppState.Page.Structure, group: "structures", action: "web"});
        click(onlineControl("clear"));
        if (data.download) {
            const body = SettingsProof.fileObservation(fixture({file: ""}), "cod_response.json");
            verify(body.exists, "The downloaded-file case starts from a known COD entry");
            const hit = JSON.parse(body.text).filter(row => String(row.file) === "9001003");
            OnlineHttpFixture.enqueue(200, String(hit.length));
            OnlineHttpFixture.enqueue(200, JSON.stringify(hit));
            searchFor("9001003");
            compare(onlineControl("id.0").text, "9001003", "The known entry can be selected before its file fails");
            OnlineHttpFixture.enqueue(data.status, "");
            onlineControl("results").selectWithModifiers(0, Qt.NoModifier);
            onlineDialog.loadSelected();
        } else {
            OnlineHttpFixture.enqueue(data.status, data.status === 200 ? "0" : "");
            if (data.status === 200) OnlineHttpFixture.enqueue(200, "[]");
            searchFor(data.status === 200 ? "9999999" : "");
        }
        tryCompare(search, "busy", false, 3000, "The controlled reply reaches the rendered result state");
        if (data.status === 503) {
            const alternative = onlineControl("alternative");
            verify(/COD.*cannot be reached.*EasyDiffraction/i.test(alternative.text),
                   "The fallback action identifies the unavailable COD service and names the alternative");
            verify(search.detail.includes("503"), "The error detail retains the actual status code");
            if (data.download) {
                const field = onlineControl("field.id");
                field.forceActiveFocus();
                keyClick(Qt.Key_A, Qt.ControlModifier);
                keyClick(Qt.Key_Backspace);
                compare(field.text, "", "The alternate database search starts without the COD-specific id");
            }
            clickAlternative(alternative);
            tryCompare(selector, "currentText", "EasyDiffraction Database", 3000, "The alternative selects EasyDiffraction");
            tryVerify(() => !search.busy && search.results.count === 1, 3000,
                      "The automatic fallback search returns its fixture entry: " + search.message + " " + search.detail);
            result("lbco", "Structure");
        } else {
            const message = onlineControl("message");
            verify(!search.unreachable && search.alternativeId === "",
                   "An absent file or entry does not report a COD service outage");
            if (data.status === 404)
                verify(message.text.includes("404"), "An absent file reports its response code");
            else
                compare(message.text, "Nothing found", "A missing entry reports an empty search result");
        }
    }

    function selectSource(selector, name, direction) {
        if (selector.currentText !== name) {
            click(selector);
            verify(SettingsProof.key(selector, direction), "The real source selector receives a navigation key");
            verify(SettingsProof.key(selector, Qt.Key_Return), "The real source selector commits the selected row");
            settle();
        }
        tryCompare(selector, "currentText", name, 2000, "The real search uses the requested database");
    }

    function clickAlternative(alternative) {
        verify(waitForPolish(onlineDialog.contentItem), "The newly offered fallback action completes layout");
        app.update();
        verify(waitForRendering(onlineDialog.contentItem), "The fallback action is rendered before clicking it");
        click(alternative);
    }

    function check_cod_fallback() {
        const selector = openOnline({page: AppState.Page.Structure, group: "structures", action: "web"});
        selectSource(selector, "Crystallography Open Database (COD)", Qt.Key_Up);
        click(onlineControl("search"));
        const alternative = onlineControl("alternative");
        compare(alternative.text, "Crystallography Open Database (COD) cannot be reached: search EasyDiffraction Database",
                "The fallback action reports the COD outage and names the alternate database");
        clickAlternative(alternative);
        tryCompare(selector, "currentText", "EasyDiffraction Database", 2000, "The search uses the selected fallback source");
        result("lbco", "Structure");
        onlineControl("field.name");
        const id = onlineControl("field.id");
        const formula = onlineControl("field.formula");
        verify(id.mapToItem(formula, 0, 0).y < 0, "ID stays first after switching to EasyDiffraction");
        compare(Ui.find(onlineDialog.contentItem, "onlineLoad.message"), null,
                "A successful fallback clears the unreachable message");
        compare(Ui.find(onlineDialog.contentItem, "onlineLoad.alternative"), null,
                "A successful fallback clears the outage action");
    }
}
