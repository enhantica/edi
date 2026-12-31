// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import "../../unit/app/ExampleProjects.js" as FixedExamples
import QtQuick.Controls
import QtTest

import edi.app
import edi.app.test
import EdiAcceptance 1.0
import ReportAcceptance 1.0

// A browser upload's copies go once nothing reads them: an answer whose page is gone, a declined or refused choice, a
// load that ended. Run with `edi_app_tests -input tests/fixtures/app_cases`.
Item {
    id: root

    width: 900
    height: 800

    readonly property url project: FixedExamples.fixtureSource("pd-neut-cwl_lbco-hrpt")
    readonly property var datasets: ["0.xy", "1.xy"].map(name => Qt.resolvedUrl("../excluded_display/cw-scan/experiments/scan/" + name))
    readonly property var imported: ["lab6.pcr", "lab6.dat"].map(name => Qt.resolvedUrl("../c13_t6_background/" + name))
    readonly property url badStructure: Qt.resolvedUrl("load_failure/bad.xye")

    Loader {
        id: page

        sourceComponent: Component {
            Column {
                property alias experiments: experimentsTable
                property alias structures: structuresTable

                ExperimentsGroup {
                    id: experimentsTable

                    width: 800
                    project: Session.project
                    collapsed: false
                    pageShown: true
                }
                StructuresGroup {
                    id: structuresTable

                    width: 800
                    project: Session.project
                    collapsed: false
                }
            }
        }
    }
    // As the window hands an import's files to the session.
    Connections {
        target: WebFiles
        function onFilesOpened(request, files) {
            Session.importUploaded(request, files);
        }
    }
    SignalSpy {
        id: failures

        target: Session
        signalName: "loadFailed"
    }
    SignalSpy {
        id: refusals

        target: Session.project
        signalName: "refused"
    }
    SignalSpy {
        id: settled

        target: Session.project
        signalName: "dataLoadSettled"
    }

    TestCase {
        id: test

        name: "WebUploads"
        when: windowShown

        property int request: 1000

        function init() {
            page.active = false;
            verify(Session.openProject(root.project), Session.lastError);
            tryVerify(() => !Session.project.calculating, 30000);
            page.active = true;
            refusals.clear();
            settled.clear();
            failures.clear();
        }
        // The Experiment page's data request, as Load data leaves it while the browser's chooser is open.
        function expectData(joining = false) {
            const group = page.item.experiments;
            group.webRequest = ++test.request;
            group.webRequestProject = Session.project;
            group.webDataExperiment = Session.project.currentExperiment;
            group.webDataRequest = true;
            if (group.webDataJoining !== undefined)
                group.webDataJoining = joining;
            else if (joining)
                Session.project.setDataJoin(Session.project.currentExperiment);
            return test.request;
        }
        function expect(group) {
            group.webRequest = ++test.request;
            group.webRequestProject = Session.project;
            return test.request;
        }
        function kept(folder) {
            verify(folder !== "");
            return TestFiles.fileCount(folder) >= 0;
        }
        function dialog(name) {
            let found = null;
            tryVerify(() => {
                found = findChild(root.Overlay.overlay, name);
                return found !== null && found.opened;
            }, 10000, name);
            return found;
        }

        function test_answer_after_the_page_is_gone_data() {
            return [
                {
                    tag: "files",
                    folder: false
                },
                {
                    tag: "folder",
                    folder: true
                }
            ];
        }
        function test_answer_after_the_page_is_gone(data) {
            const request = expectData();
            page.active = false;
            tryVerify(() => page.item === null);
            verify(!kept(TestUploads.deliver(request, root.datasets, data.folder)));
            page.active = true;
            verify(!kept(TestUploads.deliver(request, root.datasets, data.folder)), "the new page did not ask");
            compare(refusals.count, 0);
        }
        function test_answer_for_a_replaced_project() {
            const request = expectData();
            verify(Session.openProject(root.project), Session.lastError);
            verify(!kept(TestUploads.deliver(request, root.datasets)));
        }
        function test_declined_datasets() {
            for (let turn = 0; turn < 2; ++turn) {
                const folder = TestUploads.deliver(expectData(), root.datasets);
                verify(kept(folder), "checked by a worker");
                const choice = dialog("datasets.choice");
                // The old load policies became file-organization choices in the same upload flow.
                compare(["separate", "scan", "series"].map(key => findChild(choice.contentItem, "datasets." + key)?.text),
                        ["One experiment per file", "One experiment, the files as a scan",
                         "One experiment per file name pattern, each a scan"],
                        "Several uploaded files reach all three organization choices");
                compare(TestFiles.fileCount(folder), 2, "The dialog still needs both files");
                choice.reject();
                tryVerify(() => !test.kept(folder), 10000);
            }
        }
        function test_page_gone_while_the_dialog_asks() {
            const folder = TestUploads.deliver(expectData(), root.datasets);
            const asked = dialog("datasets.choice");
            page.active = false;
            tryVerify(() => !test.kept(folder), 10000);
            asked.destroy();  // its page is gone, and the next case looks for a window of its own
        }
        function test_accepted_datasets() {
            const folder = TestUploads.deliver(expectData(), root.datasets);
            const choice = dialog("datasets.choice");
            choice.asScan = true;
            choice.accept();
            finishLoad();
            tryVerify(() => !test.kept(folder), 10000);
            compare(refusals.count, 0);
            verify(Session.project.scan !== null);
        }
        // Through the load options, where the load asks for them.
        function finishLoad() {
            tryVerify(() => {
                if (Session.project.dataLoadQuestion.active)
                    Session.project.applyDataLoadDefaults(false);
                return settled.count > 0;
            }, 30000);
        }
        function test_one_file() {
            let folder = TestUploads.deliver(expectData(), [root.datasets[0]]);
            verify(kept(folder), "read by a worker");
            finishLoad();
            compare(settled.signalArguments[0][1], true);
            tryVerify(() => !test.kept(folder), 10000);
            settled.clear();
            folder = TestUploads.deliver(expectData(), [root.datasets[1]]);
            Session.project.cancelDataLoad();
            tryVerify(() => !test.kept(folder), 10000);
        }
        function test_folder() {
            let folder = TestUploads.deliver(expectData(), [root.datasets[0]], true);
            verify(kept(folder), "The chosen folder is listed by a worker");
            // A one-file folder formerly failed scan admission. It now loads without an organization question.
            finishLoad();
            verify(!findChild(root.Overlay.overlay, "datasets.choice")?.opened,
                   "A folder containing a single file needs no organization question");
            compare(settled.signalArguments[0][1], true, "The one measurement loads as ordinary data");
            tryVerify(() => !test.kept(folder), 10000, "The consumed upload is removed");
            settled.clear();

            folder = TestUploads.deliver(expectData(), root.datasets, true);
            verify(kept(folder), "The upload is retained while the multi-file folder is considered");
            // Several files formerly loaded straight into a scan. The folder now offers the shared choice.
            const choice = dialog("datasets.choice");
            const scan = findChild(choice.contentItem, "datasets.scan");
            verify(scan?.visible && scan.enabled, "The shared folder dialog offers a scan");
            compare(scan.text, "One experiment, the files as a scan", "The folder uses the standard scan label");
            scan.click();
            choice.accept();
            finishLoad();
            tryVerify(() => !test.kept(folder), 10000, "Completing the chosen folder load releases its upload");
            compare(refusals.count, 0, "Both valid folder inputs load without refusal");
            compare(Session.project.analysis.fittingMode, "single", "Loading a folder does not select a fitting mode");
        }
        function test_folder_counts_readable_measurements_data() {
            return [0, 1, 2].map(count => ({tag: String(count), count}));
        }
        function test_folder_counts_readable_measurements(data) {
            const project = Session.project;
            const count = project.experiments.count;
            const undo = project.canUndo;
            const target = project.currentExperiment;
            const observations = experiment => Probe.rows(experiment.pattern)
                .filter(row => Number.isFinite(row.intensityMeas))
                .map(row => [row.x, row.intensityMeas, row.intensityMeasSu]);
            const original = observations(target);
            verify(original.length > 0, "The initial experiment holds measured data");
            const missed = ["90-aborted.xye", "91-unreadable.dat"];
            const leaves = missed.concat(["01-powder.raw", "02-observed.xye"].slice(0, data.count));
            const chosen = leaves.map(name => Qt.resolvedUrl("measured_folder/" + name));
            const ask = () => Probe.objectsWithProperty(root.Overlay.overlay, "objectName").find(item =>
                item.objectName === "datasets.choice" && item.experiment === target && item.opened);
            const folder = TestUploads.deliver(expectData(), chosen, true);
            verify(kept(folder), "The browser uploads a folder, including its unreadable files");
            tryVerify(() => ask() || project.dataLoadQuestion.active ||
                            refusals.count > 0 || settled.count > 0, 12000,
                      "The upload presents an outcome based on readable measurements");
            const question = ask();
            const organized = !!question;
            if (data.count < 2 && organized) {
                question.reject();
                tryVerify(() => !kept(folder), 10000, "Dismissing an unexpected question releases its upload");
            }
            // Extension matches alone used to count as datasets. All sources now count readable observations.
            if (data.count === 0) {
                verify(!organized && !project.dataLoadQuestion.active && settled.count === 0,
                       "The empty measurement folder is refused before a load is started");
                compare(refusals.count, 1);
                verify(missed.every(name => String(refusals.signalArguments[0][0]).includes(name)),
                       String(refusals.signalArguments[0][0]));
                compare(project.experiments.count, count);
                compare(project.canUndo, undo);
                compare(observations(target), original);
                tryVerify(() => !kept(folder), 10000);
                return;
            }
            if (data.count === 1) {
                verify(!organized, "A single readable RAW file bypasses organization");
            } else {
                verify(organized, "The two readable files offer organization");
                compare(question.title, "Load 2 datasets as");
                const separate = findChild(question.contentItem, "datasets.separate");
                verify(separate.enabled);
                separate.click();
                const ok = question.standardButton(Dialog.Ok);
                tryCompare(ok, "enabled", true, 4000, "The browser folder can be admitted as separate experiments");
                mouseClick(ok, ok.width / 2, ok.height / 2);
            }
            finishLoad();
            compare(settled.count, 1);
            compare(settled.signalArguments[0][1], true);
            compare(refusals.count, 0);
            tryVerify(() => !project.calculating, 15000);
            compare(project.analysis.fittingMode, "single");
            const raw = [[12.5, 20, 2], [15, 48, 4], [17.5, 128, 8]];
            if (data.count === 1) {
                compare(project.experiments.count, count);
                tryVerify(() => JSON.stringify(observations(project.currentExperiment)) === JSON.stringify(raw), 8000,
                          "The RAW pattern is read with its exact uncertainties");
            } else {
                compare(project.experiments.count, count + 2);
                // Separate experiments identify the source file. The converted scan copy would have an XYE name.
                const expected = new Map([
                    ["01-powder.raw", raw],
                    ["02-observed.xye", [[20, 25, 5], [35, 36, 6], [50, 49, 7]]]
                ]);
                for (let index = count; index < count + 2; ++index) {
                    project.currentExperimentIndex = index;
                    const experiment = project.currentExperiment;
                    verify(expected.has(experiment.dataFile),
                           "The separate experiment keeps the input filename (" + experiment.dataFile + ")");
                    tryVerify(() => JSON.stringify(observations(experiment)) === JSON.stringify(expected.get(experiment.dataFile)),
                              8000, "Each experiment holds the original data of its own file");
                    expected.delete(experiment.dataFile);
                }
                compare(expected.size, 0);
            }
            tryVerify(() => Probe.rows(Session.loadWarnings).some(row => missed.every(name =>
                String(row.details ?? String(row.message).split("\n").slice(1).join("\n")).includes(name))),
                5000, "Details name both skipped files");
            tryVerify(() => !kept(folder), 10000);
        }

        function test_folder_keeps_add_intent_data() {
            return [{tag: "one", count: 1}, {tag: "many", count: 2}];
        }
        function test_folder_keeps_add_intent(data) {
            const project = Session.project;
            const target = project.currentExperiment;
            const group = page.item.experiments;
            const existing = Probe.rows(project.datasets).map(row => row.file);
            const count = project.experimentGroups.count;
            const request = expectData(true);
            let held;
            // Deliver the browser selection while the folder listing is held. Dismissing a new menu used to erase Add.
            SettingsProof.withBackgroundWorkHeld(() => {
                held = TestUploads.deliver(request, root.datasets.slice(0, data.count), true);
                verify(kept(held), "The selected upload is retained while it is being listed");
                group.openDataMenu(target, group.titleArea, true);
                const competing = findChild(group, "experiments.load.dataMenu");
                tryCompare(competing, "opened", true, 3000, "Another replacement menu opens before the folder answer");
                competing.close();
            });
            if (data.count > 1) {
                const choice = dialog("datasets.choice");
                const add = findChild(choice.contentItem, "datasets.separate");
                const label = add.text;
                if (label !== "One dataset of this experiment per file")
                    choice.reject();
                compare(label, "One dataset of this experiment per file",
                        "The browser folder retains its original Add organization");
                choice.accept();
            }
            finishLoad();
            compare(settled.signalArguments[0][1], true, "The browser folder publishes its requested data");
            compare(project.experimentGroups.count, count, "The upload adds no experiment groups");
            const observed = Probe.rows(project.datasets).map(row => row.file);
            compare(observed.length, existing.length + data.count, "The initiating experiment gains each uploaded dataset");
            verify(existing.every(file => observed.includes(file)), "The initiating experiment keeps all earlier datasets");
            tryVerify(() => !test.kept(held), 10000, "Only the published data survive upload cleanup");
        }
        function test_uploaded_separate_files_start_single() {
            const project = Session.project;
            verify(project.createExperiment(), "The file selection starts from a blank powder experiment");
            project.currentExperiment.instrument.parameterNamed("setup_wavelength").value = 1.54;
            project.askDataLoadOptions = false;
            const oldCount = project.experimentGroups.count;
            verify(kept(TestUploads.deliver(expectData(), root.datasets)), "The browser hands off both selected files");
            const choice = dialog("datasets.choice");
            const separate = findChild(choice.contentItem, "datasets.separate");
            compare(separate.text, "One experiment per file", "The uploaded files offer separate experiments");
            choice.asScan = false;
            choice.asSeries = false;
            choice.accept();
            tryVerify(() => settled.count > 0 || refusals.count > 0, 10000,
                      "The upload produces a terminal load decision");
            verify(settled.count > 0 && settled.signalArguments[0][1],
                   "The browser publishes both experiments: " + project.lastError);
            compare(project.experimentGroups.count, oldCount + root.datasets.length, "Each uploaded file becomes one experiment");
            compare(project.analysis.fittingMode, "single", "The browser's separate load no longer switches to Joint");
        }
        function test_structure_and_experiment_files() {
            verify(!kept(TestUploads.deliver(expect(page.item.structures), [root.badStructure])));
            compare(refusals.count, 1);
            verify(!kept(TestUploads.deliver(expect(page.item.experiments), [root.badStructure])));
            compare(refusals.count, 2);
        }
        function test_import() {
            const before = Session.project;
            Session.expectImport(++test.request, "FullProf");
            verify(!kept(TestUploads.deliver(test.request, [root.imported[1]])), "no project among them");
            compare(failures.count, 1);
            compare(Session.project, before);
            Session.expectImport(++test.request, "FullProf");
            verify(Session.openProject(root.project), Session.lastError);
            const newer = Session.project;
            verify(!kept(TestUploads.deliver(test.request, root.imported)), "for a replaced project");
            compare(Session.project, newer);
            Session.expectImport(++test.request, "FullProf");
            verify(!kept(TestUploads.deliver(test.request, root.imported)));
            verify(Session.project !== newer);
            compare(failures.count, 1);
            tryVerify(() => !Session.project.calculating, 30000);
        }
        // An Open still copying when an import's chooser opens, chosen or cancelled, or when another Open starts: its
        // late answer opens nothing and leaves nothing.
        function test_late_open_data() {
            return [
                {
                    tag: "folder, import",
                    archive: false,
                    recovery: false,
                    byImport: true
                },
                {
                    tag: "archive, import",
                    archive: true,
                    recovery: false,
                    byImport: true
                },
                {
                    tag: "recovery, import",
                    archive: false,
                    recovery: true,
                    byImport: true
                },
                {
                    tag: "folder, newer open",
                    archive: false,
                    recovery: false,
                    byImport: false
                }
            ];
        }
        function test_late_open(data) {
            const before = Session.project;
            const source = data.archive ? TestUploads.archiveOf(root.project) : root.project;
            const late = TestUploads.startOpen(data.recovery);
            const newer = data.byImport ? "" : TestUploads.startOpen();
            if (data.byImport)
                Session.expectImport(++test.request, "FullProf");
            verify(TestUploads.answerOpen(late, source));
            compare(Session.project, before);
            verify(!kept(late));
            if (newer !== "") {
                verify(TestUploads.answerOpen(newer, root.project));
                verify(Session.project !== before);
                verify(kept(newer), "the open project works there");
            }
            compare(failures.count, 0);
        }
        function test_open_ends() {
            const cancelled = TestUploads.startOpen();
            verify(TestUploads.answerOpen(cancelled, ""));
            verify(!kept(cancelled));
            const refused = TestUploads.startOpen();
            verify(TestUploads.answerOpen(refused, root.badStructure));
            compare(failures.count, 1);
            verify(!kept(refused));
            const replaced = TestUploads.startOpen();
            verify(Session.openProject(root.project), Session.lastError);
            verify(TestUploads.answerOpen(replaced, root.project));
            verify(!kept(replaced));
            const opened = TestUploads.startOpen();
            const before = Session.project;
            verify(TestUploads.answerOpen(opened, TestUploads.archiveOf(root.project)));
            verify(Session.project !== before);
            tryVerify(() => !Session.project.calculating, 30000);
            verify(Session.openProject(root.project), Session.lastError);
            tryVerify(() => !test.kept(opened), 10000);
            compare(failures.count, 1);
        }
        // The file a problem report names is read when the report is sent: it stays until another one is named.
        function test_reported_file_outlives_its_upload() {
            const taken = [];
            const take = message => taken.push(Session.project.takeRefusedFile(message));
            Session.project.refused.connect(take);
            const first = TestUploads.deliver(expect(page.item.structures), [root.badStructure, root.datasets[0]]);
            const second = TestUploads.deliver(expect(page.item.structures), [root.badStructure, root.datasets[0]]);
            Session.project.refused.disconnect(take);
            compare(taken.length, 2);
            verify(taken[1].startsWith(second), taken[1]);
            verify(!kept(first));
            compare(TestFiles.fileCount(second), 1);
            verify(TestFiles.readText(taken[1]) !== "");
        }
    }
}
