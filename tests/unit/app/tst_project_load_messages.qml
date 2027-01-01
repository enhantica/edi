import QtQuick
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import LoadArchiveTests 1.0
import ReportAcceptance 1.0
import "UiInteraction.js" as Ui
import "RenderedTable.js" as Render

TestCase {
    id: test
    name: "ProjectLoadMessages"
    when: windowShown
    LoadArchiveProof { id: archives }
    SignalSpy {
        id: loadFailures
        target: Session
        signalName: "loadFailed"
    }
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
        // The old schema-only fixture is a valid empty project. Use a project with an unsupported version.
        const bad = SettingsProof.emptyDirectory();
        verify(SettingsProof.write(bad, "project.edi", "data_project\n_edi.schema_version 99999\n"),
               "The project folder contains an authored unsupported schema");
        if (route.tag === "open" || route.tag === "zip") {
            // The folder was addressed by its old title and ZIP by removed browser request fields.
            // Both now open the real window chooser and submit an independently invalid input.
            const folder = route.tag === "open";
            const input = folder ? bad : Probe.repoUrl("tests/fixtures/c06_t8/later-schema9.zip");
            AppState.openProjectRequested(!folder);
            let chooser;
            tryVerify(() => {
                chooser = SettingsProof.projectFileDialogs(appWindow, folder)[0];
                return chooser !== undefined;
            }, 4000, "The selected project source opens its actual chooser");
            verify(SettingsProof.chooseProjectLocation(chooser, input, folder),
                   "The live chooser submits the malformed folder or unsupported archive");
        } else if (route.tag === "recent") {
            const path = SettingsProof.localPath(bad);
            // This folder is a temporary one, which the app itself keeps out of the list.
            RecentProjects.settings.recent = [path].concat(RecentProjects.settings.recent);
            RecentProjects.refresh();
            Ui.expandGroup(test, Probe, appWindow, "group.recentProjects");
            const table = Ui.control(Probe, appWindow, "recentProjects.list");
            verify(table !== null, "The Recent projects table is visible");
            const local = Probe.rows(table.sourceModel).findIndex(row => row.path === path);
            verify(local >= 0, "The recent model includes the intended malformed project");
            Ui.click(test, Probe, appWindow, "recentProjects.path." + local);
        } else if (route.tag === "example") {
            Ui.expandGroup(test, Probe, appWindow, "group.examples");
            const id = Probe.rows(Session.examples)[0].exampleId;
            const row = Ui.control(Probe, appWindow, "examples.open." + id) ||
                        Ui.control(Probe, appWindow, "examples.open.no-such-example-load-witness");
            verify(row !== null, "The example route has an actual mounted row");
            row.exampleId = "no-such-example-load-witness";
            mouseClick(row);
        }
    }

    function waitUntilClosed(popup) {
        popup.close();
        tryCompare(popup, "visible", false, 3000, "The first attempt's dialog fully closes before retrying");
    }

    function test_all_routes(route) {
        const retained = Session.project;
        loadFailures.clear();
        for (let attempt = 0; attempt < 2; ++attempt) {
            request(route);
            // The old immediate error read raced the deferred open. Wait for this attempt's own event.
            tryCompare(loadFailures, "count", attempt + 1, 6000, "Each attempt reports exactly one project-load refusal");
            const reason = loadFailures.signalArguments[attempt][0];
            verify(reason.length > 0, "The failed attempt carries its reason");
            let dialogs;
            tryVerify(() => {
                dialogs = Probe.objectsWithProperty(appWindow, "message").filter(
                    item => item.opened && (item.details === reason || item.message === reason));
                return dialogs.length > 0;
            }, 3000, "The real error dialog displays the reason belonging to this attempt");
            compare(dialogs.length, 1, "Each route shows one error dialog, including on an identical retry");
            compare(Session.project, retained, "A refused load retains the previously opened project");
            waitUntilClosed(dialogs[0]);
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
            verify(/^[^.!?]+[.!?]$/.test(summary.text) && !summary.text.includes(reason),
                   "The browser error renders a short sentence before its reader reason");
            verify(!shows(reason), "The raw decoder reason stays behind Details at first");
            const details = Render.descendants(popup.contentItem).concat(Render.descendants(popup.footer))
                .find(item => Ui.exposed(item) && /^Details(?:…)?$/.test(item.text ?? "") &&
                              typeof item.clicked === "function");
            verify(details !== undefined && details.enabled, "The error offers a Details action");
            mouseClick(details);
            tryVerify(() => shows(reason), 3000, "Details reveals the actual archive decoder reason");
            compare(Session.project, retained, "A failed archive retains the open project");
            // A second browser refusal starts with its details collapsed after the first closes.
            waitUntilClosed(popup);
        }
    }
    function test_capitalized_reader_reason_stays_in_details() {
        // A filename that looks like a sentence is still a reader diagnostic.
        const reason = "Bad sample.edi: line 3: invalid project data";
        WebFiles.failed(744, reason);
        let popup;
        tryVerify(() => {
            popup = Probe.objectsNamed(appWindow, "webFiles.error").find(item => item.opened);
            return popup !== undefined;
        }, 4000, "The browser surfaces the filename-led reader refusal");
        const summary = findChild(popup.contentItem, "webFiles.error.message");
        verify(summary !== null && Ui.exposed(summary) && !summary.text.includes("Bad sample.edi"),
               "The visible summary is the short user-facing explanation");
        const details = findChild(popup.footer, "webFiles.error.details");
        verify(details?.visible && details.enabled, "The filename-led reader reason has a Details action");
        mouseClick(details);
        tryVerify(() => Render.texts(popup.contentItem).some(item => Ui.exposed(item) && item.text.includes(reason)),
                  3000, "Details reveals the complete original reader reason");
        // A second error can arrive while the first Details view is still open.
        const second = "Second project.edi: line 5: missing project metadata";
        WebFiles.failed(745, second);
        tryVerify(() => popup.details === second, 3000, "The same open dialog receives the second reader reason");
        verify(!popup.detailed, "A new refusal starts with its own Details collapsed");
        verify(!Render.texts(popup.contentItem).some(item => Ui.exposed(item) && item.text.includes(second)),
               "The second reason remains hidden until the user asks for its details");
        mouseClick(details);
        tryVerify(() => popup.detailed, 3000, "The second refusal is expanded before it repeats");
        // The changed-text check above exercised a property change. The same text is a new presentation too.
        WebFiles.failed(746, second);
        tryVerify(() => popup.opened && !popup.detailed, 3000,
                  "An identical repeat presents the refusal with Details closed");
        verify(!Render.texts(popup.contentItem).some(item => Ui.exposed(item) && item.text.includes(second)),
               "The repeated reason stays hidden until Details is opened again");
        waitUntilClosed(popup);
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
