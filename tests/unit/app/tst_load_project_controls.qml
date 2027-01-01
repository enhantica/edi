import QtQuick
import QtTest
import edi.app
import EasyApplication.Gui.Style as Style
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import "UiInteraction.js" as Ui
import "RenderedTable.js" as Render

TestCase {
    id: test
    name: "LoadProjectControls"
    when: windowShown
    property var app: null
    Component {
        id: application
        Main {}
    }

    FontMetrics {
        id: projectLabelInk
        font.family: Style.Fonts.fontFamily
        font.pixelSize: Style.Sizes.fontPixelSize
    }

    function normalized(text) {
        return text.replace(/(?:…|\.\.\.)$/, "");
    }

    function init() {
        failOnWarning(Probe.softwareOffscreenWithoutGl() ? /\A(?!(?:QRhiGles2: Failed to create (?:temporary context|context)|window doesn\x27t exist\.)\z)[\s\S]*\z/ : /.*/);
        Session.closeProject();
        app = Ui.createTestWindow(application, 1280, 800);
        verify(app !== null, "The project entry controls run in the production Main window");
        app.requestActivate();
        tryVerify(() => app.active && app.geometryRestored, 2000,
                  "Real input belongs to the active production window after its geometry restore");
        Ui.click(test, Probe, app, "appBar.tab.home", true);
        Ui.click(test, Probe, app, "home.start", true);
        const loader = app.contentArea[AppState.Page.Project];
        tryVerify(() => AppState.projectPageEnabled && Ui.page(app) === loader && !app.pagesSlide &&
                  loader.status === Loader.Ready && Ui.find(loader, "group.getStarted", true) !== null,
                  10000, "Home Start brings the loaded Project sidebar into the active viewport");
        Ui.click(test, Probe, app, "appBar.tab.project", true);
    }

    function cleanup() {
        Probe.clearWatches();
        Session.closeProject();
        if (app) {
            app.close();
            app.destroy();
        }
        app = null;
    }

    function group() {
        const groups = Render.descendants(Ui.page(app)).filter(item => item.objectName === "group.getStarted");
        compare(groups.length, 1, "The actual Project page owns one Project group");
        const owner = groups[0];
        const destination = Ui.find(Ui.windowRoot(app), "appBar.tab.project", true);
        verify(destination !== null, "The application bar exposes the real Project tab");
        compare(owner.title, "Project", "The sidebar group uses the owner's Project title");
        compare(owner.icon, "ed:project", "The sidebar group uses the Project glyph");
        compare(owner.icon, destination.fontIcon, "The sidebar group and application bar use the same Project glyph");
        return owner;
    }

    function projectButtons(timeLeft = ms => ms) {
        Ui.expandGroup(test, Probe, app, "group.getStarted", true, timeLeft);
        return Render.descendants(group()).filter(item => String(item).includes("SideBarButton") && typeof item.text === "string" && item.visible);
    }

    function states() {
        return [
            {
                tag: "empty",
                loaded: false
            },
            {
                tag: "loaded",
                loaded: true
            }
        ];
    }

    function menuFrame(name) {
        const menu = findChild(app, name);
        verify(menu !== null, "The project popup exists before its geometry is read");
        tryCompare(menu, "opened", true, 2000, "The project popup finishes opening before its rows are ordered");
        verify(waitForPolish(menu.contentItem), "Registry-created menu rows finish layout before their positions are compared");
        app.update();
        verify(waitForRendering(app.contentItem), "The menu order is observed after an actual application frame");
        return menu;
    }

    function saveControls() {
        const menu = menuFrame("project.saveAs.menu");
        const controls = [];
        for (let index = 0; index < menu.count; ++index) {
            const item = menu.itemAt(index);
            if (item && typeof item.clicked === "function" && typeof item.text === "string")
                controls.push(item);
        }
        verify(controls.every(Ui.rendered), "Every selectable Save row is visible in the production popup");
        return controls.sort((left, right) => left.mapToItem(null, 0, 0).y - right.mapToItem(null, 0, 0).y);
    }

    function prepareState(data) {
        if (data.loaded) {
            verify(Session.openProject(SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/loop_parameter_ids/line-segment"))), "The loaded-state check starts from an ordinary open project");
            Ui.click(test, Probe, app, "appBar.tab.project", true);
        }
    }

    function test_three_project_buttons_data() {
        return states();
    }

    function test_three_project_buttons(data) {
        prepareState(data);
        const timeLeft = Ui.readinessDeadline(test, 4000, "the restored Project window and its three buttons");
        tryCompare(app, "geometryRestored", true, timeLeft(2000), "The Project window completes its startup restore");
        tryVerify(() => app.width === 1280 && app.height === 800, timeLeft(2000),
                  "The Project buttons use the authored 1280 × 800 window");
        Ui.waitForWorkflowPage(test, app, null, timeLeft);
        const buttons = projectButtons(timeLeft);
        compare(buttons.map(item => item.objectName), ["project.create", "project.load", "project.saveAs"],
                "Project renders exactly three actions in the requested order");
        const full = projectLabelInk.advanceWidth("Create a new project") + 4 * Style.Sizes.fontPixelSize <= buttons[0].width;
        compare(buttons.map(item => normalized(item.text)),
                [full ? "Create a new project" : "Create", full ? "Load project" : "Load", "Save project as"],
                "Measured title room selects the exact full or compact captions of the same three actions");
        verify(buttons.every(button => Math.abs(button.width - buttons[0].width) < 1),
               "The three project actions share the same visible row width");
        for (const button of buttons) {
            tryVerify(() => {
                Ui.scrollIntoView(button);
                return !Ui.moving(Ui.page(app)) && Ui.rendered(button);
            }, timeLeft(2000), "The sidebar scroll settles with " + button.objectName + " in view");
            verify(waitForPolish(Ui.page(app), timeLeft(2000)), "The sidebar lays out " + button.objectName);
            app.update();
            verify(waitForRendering(app.contentItem, timeLeft(2000)), "The sidebar draws " + button.objectName);
            timeLeft();
            verify(Ui.rendered(button), "The Project action is visible in its real sidebar: " + button.objectName);
        }
    }

    function test_load_project_opens_the_ordered_choices_data() {
        return states();
    }

    function test_load_project_opens_the_ordered_choices(data) {
        prepareState(data);
        const load = projectButtons().filter(item => item.objectName === "project.load");
        compare(load.length, 1, "Project has one actual Load project button");
        Ui.scrollIntoView(load[0]);
        verify(Ui.rendered(load[0]) && load[0].enabled, "Load project accepts real input before a project exists");
        const point = Ui.clickPoint(load[0]);
        mouseClick(load[0], point.x, point.y);
        const expected = ["Open project folder", "Open project zip", "Open project from URL", "Import cryspy", "Import FullProf", "Import GSAS-II"];
        function choices() {
            return Render.descendants(Ui.windowRoot(app)).filter(item => typeof item.text === "string" && typeof item.clicked === "function" && expected.includes(normalized(item.text)) && Ui.rendered(item));
        }
        tryVerify(() => choices().length === 6, 2000, "Clicking Load project exposes all six real project and program choices");
        menuFrame("project.load.menu");
        const ordered = choices().sort((left, right) => left.mapToItem(null, 0, 0).y - right.mapToItem(null, 0, 0).y);
        compare(JSON.stringify(ordered.map(item => normalized(item.text))), JSON.stringify(expected), "The rendered popup lists folder, zip, URL, cryspy, FullProf and GSAS-II in order");
        keyClick(Qt.Key_Escape);
    }

    function test_save_copy_belongs_to_native_choices() {
        verify(Session.openProject(SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/loop_parameter_ids/line-segment"))), "The copy-checkbox check starts from an ordinary open native project");
        Ui.click(test, Probe, app, "appBar.tab.project");
        Ui.expandGroup(test, Probe, app, "group.getStarted");
        Ui.click(test, Probe, app, "project.saveAs");
        const ordered = saveControls();
        const nativeIds = ["project.saveAs.folder", "project.saveAs.zip", "project.saveAs.h5", "project.saveAs.copy"];
        compare(ordered.slice(0, nativeIds.length).map(item => item.objectName), nativeIds, "Stay in this project belongs under the three EasyDiffraction destinations and above the export section");
        const copy = ordered[nativeIds.length - 1];
        compare(copy.text, "Stay in this project", "The native checkbox says where the open project stays");
        const hint = findChild(copy, "project.saveAs.copy.hint");
        verify(Ui.rendered(hint), "The Save menu renders the copy hint next to its checkbox");
        compare(hint.text, "save a copy", "The rendered hint explains what the checkbox writes");
        compare(hint.color, Style.Colors.textSecondary, "The copy hint uses the menu's secondary text colour");
        verify(typeof copy.toggled === "function", "The native copy option is an actual checkbox");
        const before = copy.checked;
        const point = Ui.clickPoint(copy);
        mouseClick(copy, point.x, point.y);
        tryCompare(copy, "checked", !before, 1000, "The actual native copy checkbox responds to pointer input");
        keyClick(Qt.Key_Escape);
    }

    function test_save_project_as_opens_the_ordered_choices() {
        verify(Session.openProject(SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/loop_parameter_ids/line-segment"))), "Save project as starts with an ordinary open native project");
        Ui.click(test, Probe, app, "appBar.tab.project");
        Ui.expandGroup(test, Probe, app, "group.getStarted");
        Ui.click(test, Probe, app, "project.saveAs");
        const expected = ["As project folder", "As project zip", "As NeXus file", "As cryspy", "As FullProf", "As GSAS-II", "As MAUD", "As Jana2020", "As TOPAS"];
        const destinations = saveControls().filter(item => item.objectName !== "project.saveAs.copy");
        compare(destinations.map(item => normalized(item.text)), expected, "The rendered Save popup lists every native and program destination in order");
        const expectedKinds = [".rcif", ".pcr .dat .irf .int .hkl", ".gpx", ".par", ".m40 .m41 .m50 .m90", ".inp .xye"];
        compare(destinations.slice(3).map(item => item.hint), expectedKinds, "Every rendered program choice lists all of its target file kinds");
        keyClick(Qt.Key_Escape);
    }
}
