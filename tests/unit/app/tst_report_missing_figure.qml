// SPDX-License-Identifier: BSD-3-Clause
import "../../fixtures/projects/ExampleRoots.js" as ExampleRoots
import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import "RenderedTable.js" as Render
import "UiInteraction.js" as Ui

// Save report when a figure of the PDF does not come: no file, a message that names the figure, and a button that can be
// used again.
Item {
    id: surface
    width: 1300
    height: 1000
    Component {
        id: pageFactory
        ReportPage {
            anchors.fill: parent
            current: true
        }
    }
    TestCase {
        id: test
        name: "ReportMissingFigure"
        when: windowShown
        property var page: null
        property string location: ""
        SignalSpy {
            id: saved
            signalName: "saved"
        }
        SignalSpy {
            id: failed
            signalName: "saveFailed"
        }
        function cleanup() {
            const dialog = page ? findChild(page, "report.saveError") : null;
            if (dialog && dialog.visible) {
                dialog.close();
                tryCompare(dialog, "visible", false, 2000, "The message closes with its case");
            }
            saved.target = null;
            failed.target = null;
            if (page)
                page.destroy();
            page = null;
            Session.closeProject();
        }
        function open(pdf, project = "tests/fixtures/report_evolution/project") {
            location = SettingsProof.copyProject(Probe.repoUrl(project));
            verify(SettingsProof.write(location, "reports/report.edi", "_edi.schema_version 3\n_report.html true\n_report.pdf " + pdf + "\n_report.html_offline false\n"), "The copy states which formats are written");
            verify(Session.openProject(location), "The copy opens: " + Session.lastError);
            tryCompare(Session.project, "calculating", false, 15000, "The first calculation finishes");
            page = pageFactory.createObject(surface);
            verify(page !== null && waitForPolish(page) && waitForRendering(page), "The Report page is drawn");
            settle();
            saved.target = Session.project.report;
            failed.target = Session.project.report;
            saved.clear();
            failed.clear();
        }
        // A save is refused while the report still changes, so it starts from one that is whole and at rest.
        function settle() {
            const report = Session.project.report;
            let seen = -1, rest = 0;
            tryVerify(() => {
                const revision = report.complete && !report.calculating ? report.modelRevision : -1;
                rest = revision >= 0 && revision === seen ? rest + 1 : 0;
                seen = revision;
                return rest >= 6;
            }, 10000, "The report is whole and at rest");
        }
        // The copies hang on the window's content, not in the preview, which a small window can hide.
        function printFigures() {
            return Render.descendants(page.Window.window.contentItem).find(item => item.grabAll !== undefined);
        }
        function written(format) {
            return SettingsProof.fileFacts(location, "reports/" + Session.project.name + "." + format).exists;
        }
        // Presses Save report. The figure `name` answers as `grab` does, which may `ask` for it as usual; every other one
        // answers as usual. `answered` lists the usual answers.
        function save(name, grab, answered) {
            const print = printFigures();
            verify(print !== undefined, "The preview has the figures for the PDF");
            let replaced = false;
            const replace = () => {
                if (replaced || print.jobs.length === 0)
                    return;
                replaced = true;
                print.jobs = Array.from(print.jobs, job => ({
                            name: job.name,
                            item: {
                                width: job.item.width,
                                height: job.item.height,
                                destroy: () => job.item.destroy(),
                                grabToImage: (answer, size) => {
                                    const ask = () => job.item.grabToImage(result => {
                                            answered.push(job.name);
                                            answer(result);
                                        }, size);
                                    return job.name === name ? grab(answer, ask) : ask();
                                }
                            }
                        }));
            };
            print.jobsChanged.connect(replace);
            const button = findChild(page, "report.save");
            verify(button !== null && button.enabled, "Save report can be used");
            button.clicked();
            tryVerify(() => replaced, 5000, "The figures for the PDF are made");
            print.jobsChanged.disconnect(replace);
            return print;
        }
        // What the user sees after a save that lacks the figure of `shown`.
        function refused(shown) {
            const dialog = findChild(page, "report.saveError");
            tryCompare(dialog, "opened", true, 3000, "A message says that the report was not saved");
            verify(dialog.message.includes(shown), "The message names the figure of " + shown + ": " + dialog.message);
            verify(/no file was saved/.test(dialog.message) && /untick PDF/.test(dialog.message), "The message says what happened and what the user can do: " + dialog.message);
            compare(failed.count, 1, "The failure is announced once");
            compare(saved.count, 0, "Nothing is announced as saved");
            verify(!written("html") && !written("pdf"), "No file is written");
            compare(Session.project.report.savedReports.length, 0, "No file has a row");
            verify(findChild(page, "report.save").enabled, "Save report can be used again");
            dialog.close();
            tryCompare(dialog, "visible", false, 2000, "The message closes");
        }
        // A save with every figure. Allow a retry only for the ordinary single-crystal project.
        function saveWhole(attempts = 1) {
            for (let attempt = 0; attempt < attempts && saved.count === 0; ++attempt) {
                const failures = failed.count;
                findChild(page, "report.save").clicked();
                tryVerify(() => saved.count > 0 || failed.count > failures, 10000, "The save ends");
                if (failed.count > failures) {
                    const message = String(failed.signalArguments[failures][0]);
                    verify(attempt + 1 < attempts, "The save with every figure succeeds: " + message);
                    verify(/changed while its figures were taken/.test(message), "The save has every figure: " + message);
                    findChild(page, "report.saveError").close();
                    settle();
                }
            }
            compare(saved.count, 1, "The save succeeds");
        }
        function test_a_figure_without_a_picture_ends_the_save_data() {
            // The names of the fixture: one structure `phase` and one experiment `bank`.
            const refuse = () => false;
            const empty = answer => {
                Qt.callLater(() => answer({
                        image: undefined
                    }));
                return true;
            };
            return [
                {
                    tag: "structure-empty",
                    name: "structure-0",
                    shown: "phase",
                    grab: empty
                },
                {
                    tag: "experiment-empty",
                    name: "pattern-0",
                    shown: "bank",
                    grab: empty
                },
                {
                    tag: "evolution-empty",
                    name: "evolution-0",
                    shown: JSON.parse(SettingsProof.repoText("tests/fixtures/report_evolution/reference.json")).names[0],
                    grab: empty
                },
                {
                    tag: "experiment-refused",
                    name: "pattern-0",
                    shown: "bank",
                    grab: refuse
                }
            ];
        }
        function test_a_figure_without_a_picture_ends_the_save(data) {
            open(true);
            save(data.name, data.grab, []);
            refused(data.shown);
            // The next save, with every figure, is a whole one.
            settle();
            saveWhole();
            verify(written("html") && written("pdf"), "The next save writes both files");
        }
        function test_a_figure_that_never_answers_ends_the_save() {
            open(true);
            let late = null;
            const answered = [];
            const print = save("pattern-0", answer => {
                late = answer;
                return true;
            }, answered);
            tryCompare(answered, "length", 8, 5000, "Every other figure answers");
            verify(findChild(page, "report.save").enabled === false, "The save still waits for the last figure");
            // `quiet` counts the seconds without progress, and ten of them end the save. Nine are given here.
            if (print.quiet !== undefined) {
                verify(print.quiet < 9, "An answer has started the count again: " + print.quiet);
                print.quiet = 9;
            }
            refused("bank");
            // An answer after the end changes nothing.
            late({
                image: undefined
            });
            wait(50);
            compare(failed.count, 1, "The late answer brings no second message");
            compare(saved.count, 0, "The late answer writes nothing");
        }
        function test_an_answer_to_an_ended_save_is_not_taken_for_the_next() {
            open(true);
            let old = null, ask = null;
            const answered = [];
            const print = save("pattern-0", answer => {
                old = answer;
                return true;
            }, answered);
            tryCompare(answered, "length", 8, 5000, "Every other figure answers");
            verify(print.quiet !== undefined, "The save counts the seconds without progress");
            print.quiet = 9;
            refused("bank");
            settle();
            answered.length = 0;
            save("pattern-0", (answer, usual) => {
                ask = usual;
                return true;
            }, answered);
            tryCompare(answered, "length", 8, 5000, "Every other figure of the next save answers");
            const button = findChild(page, "report.save");
            old({
                image: undefined
            });
            wait(100);
            verify(!button.enabled, "The next save still waits for its own figure");
            compare(failed.count, 1, "The old answer does not end the next save");
            compare(saved.count, 0, "The old answer does not write the next save");
            ask();
            tryCompare(saved, "count", 1, 10000, "The next save ends with its own figure");
            compare(failed.count, 1, "The next save has no failure");
            compare(Session.project.report.lastSavedFigures.length, 9, "The next save has every figure");
        }
        function test_an_evolution_chart_without_a_size_is_named() {
            open(true);
            const chart = Render.descendants(page).find(item => item.objectName !== "report.evolution" && item.reportSeries !== undefined && item.reportSeries !== null);
            verify(chart !== undefined, "The report has an evolution chart");
            const name = chart.reportSeries.name;
            chart.width = 0;
            findChild(page, "report.save").clicked();
            refused(name);
        }
        function test_a_single_crystal_figure_is_saved() {
            open(true, ExampleRoots.fixed("sc-neut-cwl_tb2ti2o7-heidi/project"));
            const experiment = Session.project.currentExperiment.name;
            save("pattern-0", () => false, []);
            refused(experiment);
            settle();
            saveWhole(2);
            compare(Session.project.report.lastSavedFigures.join(","), "pattern-0,structure-0", "The PDF has the single crystal's chart");
        }
        function click(item) {
            Ui.scrollIntoView(item);
            settle();
            tryVerify(() => Ui.clickPoint(item) !== null, 2000, "The control can be clicked");
            const point = Ui.clickPoint(item);
            mouseClick(item, point.x, point.y);
            settle();
        }
        function test_the_other_files_are_saved_after_pdf_is_unticked() {
            open(true);
            save("pattern-0", () => false, []);
            refused("bank");
            settle();
            const box = findChild(page, "report.writesPdf");
            verify(box.checked, "PDF is ticked");
            const group = findChild(page, "group.reportExport");
            if (group.collapsed)
                click(group.titleArea);
            click(Ui.target(box));
            tryVerify(() => !Session.project.report.writesPdf, 2000, "The click unticks PDF");
            settle();
            findChild(page, "report.save").clicked();
            tryCompare(saved, "count", 1, 10000, "The other files are saved");
            compare(failed.count, 1, "The save has no further failure");
            verify(written("html") && !written("pdf"), "Every ticked file but the PDF is written");
        }
        function test_a_save_without_a_pdf_takes_no_figures() {
            open(false);
            const print = printFigures();
            let made = 0;
            const count = () => ++made;
            print.jobsChanged.connect(count);
            findChild(page, "report.save").clicked();
            tryCompare(saved, "count", 1, 10000, "The save succeeds");
            print.jobsChanged.disconnect(count);
            compare(failed.count, 0, "The save has no failure");
            compare(made, 0, "No figure is taken");
            verify(written("html") && !written("pdf"), "Only the ticked format is written");
        }
    }
}
