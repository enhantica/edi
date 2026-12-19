import QtQuick
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import LoadArchiveTests 1.0
import "UiInteraction.js" as Ui
import "RenderedTable.js" as Render

TestCase {
    id: test
    name: "ProjectLoadMessages"
    when: windowShown
    LoadArchiveProof { id: archives }
    property var previousPaths
    property var previousLast
    property var appWindow
    Component { id: application; Main {} }
    function init() {
        previousPaths = RecentProjects.settings.recent.slice();
        previousLast = RecentProjects.settings.last;
        Session.examples.searchText = "";
        Session.examples.filterProperty = "purpose";
        Session.examples.filterValue = "";
        Session.closeProject();
        appWindow = application.createObject(null);
        verify(appWindow !== null, "Load refusal checks must use the actual production window");
        verify(waitForRendering(appWindow.contentItem), "The production load window must render");
        verify(Session.openProject(Probe.repoUrl("tests/fixtures/loop_parameter_ids/line-segment")), "The retained project must open before a refused replacement");
        Ui.click(test, Probe, appWindow, "appBar.tab.project");
    }
    function cleanup() {
        Session.closeProject();
        appWindow.destroy();
        RecentProjects.settings.recent = previousPaths;
        RecentProjects.settings.last = previousLast;
    }
    function test_all_routes_data() {
        return [ {tag: "open"}, {tag: "recent"}, {tag: "example"}, {tag: "zip"} ];
    }
    function request(route) {
        const bad = Probe.repoUrl("tests/fixtures/legacy_project_load/invalid");
        if (route.tag === "open") {
            Ui.expandGroup(test, Probe, appWindow, "group.getStarted");
            const dialogs = Probe.objectsWithProperty(appWindow, "selectedFolder").filter(item => item.title === "Open an edi project directory");
            compare(dialogs.length, 1, "The open route must use its actual production folder dialog");
            dialogs[0].selectedFolder = bad;
            dialogs[0].accepted();
        } else if (route.tag === "recent") {
            const path = String(bad).replace(/^file:\/\//, "");
            RecentProjects.remember(path);
            Ui.expandGroup(test, Probe, appWindow, "group.recentProjects");
            Ui.click(test, Probe, appWindow, "recentProjects.path.0");
        } else if (route.tag === "example") {
            Ui.expandGroup(test, Probe, appWindow, "group.examples");
            const id = Probe.rows(Session.examples)[0].exampleId;
            const row = Ui.control(Probe, appWindow, "examples.open." + id) || Ui.control(Probe, appWindow, "examples.open.no-such-example-load-witness");
            verify(row !== null, "The example route must use an actual mounted example row");
            row.exampleId = "no-such-example-load-witness";
            mouseClick(row);
        } else {
            Ui.expandGroup(test, Probe, appWindow, "group.getStarted");
            const group = Ui.control(Probe, appWindow, "group.getStarted");
            group.webRequest = 742;
            group.webRequestProject = Session.project;
            const extracted = archives.unpack("tests/fixtures/legacy_project_load/invalid");
            verify(String(extracted).length > 0, "The zip route must execute the production archive pack/unpack boundary");
            WebFiles.projectOpened(742, extracted);
        }
    }
    function test_all_routes(route) {
        const retained = Session.project;
        for (let attempt = 0; attempt < 2; ++attempt) {
            request(route);
            verify(Session.lastError.length > 0, "Each refused load must retain its actual reason");
            const dialogs = Probe.objectsWithProperty(appWindow, "message").filter(item => item.visible && item.message === Session.lastError);
            compare(dialogs.length, 1, "Each load path and repeated identical failure must show exactly one actual error dialog");
            compare(Session.project, retained, "A refused load must keep the previously opened project");
            dialogs[0].close();
        }
    }
    function test_failed_archive_decoder_shows_each_real_message() {
        const retained = Session.project;
        const reason = archives.malformedArchiveError();
        verify(reason.length > 0, "The actual archive decoder produces a reason for the minimal invalid archive");
        const introduction = "The selected archive could not be opened.";
        const message = introduction + "\n" + reason;
        for (let attempt = 0; attempt < 2; ++attempt) {
            WebFiles.failed(743, message);
            // Before: the dialog body was the decoder's raw text. After: a title and one sentence precede Details.
            let dialogs;
            tryVerify(() => {
                dialogs = Probe.objectsNamed(appWindow, "webFiles.error").filter(item => item.opened);
                return dialogs.length > 0;
            }, 3000, "The browser archive error reaches the window");
            compare(dialogs.length, 1, "Every identical browser archive failure opens one error dialog");
            const popup = dialogs[0];
            const shows = text => Render.texts(popup.contentItem).some(item =>
                Ui.exposed(item) && String(item.text).includes(text));
            const summary = findChild(popup.contentItem, "webFiles.error.message");
            verify(popup.title.length > 0 && !popup.title.includes("\n"), "The browser error has a one-line title");
            verify(summary !== null && Ui.exposed(summary), "The short summary is visibly rendered");
            compare(summary.text, introduction, "The browser error summary shows one sentence");
            verify(!shows(reason), "The raw decoder reason stays behind Details at first");
            const details = Render.descendants(popup.contentItem).concat(Render.descendants(popup.footer))
                .find(item => Ui.exposed(item) && /^Details(?:…)?$/.test(item.text ?? "") &&
                              typeof item.clicked === "function");
            verify(details !== undefined && details.enabled, "The error offers a Details action");
            mouseClick(details);
            tryVerify(() => shows(reason), 3000, "Details reveals the actual archive decoder reason");
            compare(Session.project, retained, "A failed archive retains the open project");
            popup.close();
        }
    }
    function test_older_save_refusal_data() {
        return [{tag: "line-segment"}, {tag: "polynomial"}, {tag: "chebyshev"}];
    }
    function test_older_save_refusal(row) {
        const retained = Session.project;
        const older = archives.olderProject("tests/fixtures/legacy_project_load/" + row.tag);
        verify(String(older).length > 0, "The Session refusal actor must supply an actual older saved-slot input");
        verify(!Session.openProject(older), "A positional saved slot must be refused by the production Session");
        verify(Session.lastError.includes("bank.background[0]"), "The failed-load message must name the older spelling it found");
        verify(Session.lastError.toLowerCase().includes("older version"), "The failed-load message must explain the version incompatibility");
        verify(Session.lastError.length <= 240, "The older-project diagnostic must be short enough for the load dialog");
        compare(Session.project, retained, "An older project refusal must retain the current project");
    }
}
