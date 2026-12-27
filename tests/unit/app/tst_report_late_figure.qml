// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import "RenderedTable.js" as Render

// A PDF save whose figures are ready one after the other. Qt frees a picture that only a script holds when the
// outermost QML handler ends. A test function is such a handler itself, so the save runs before the case starts, from
// timers alone, as it does for a user.
Item {
    id: surface

    property var page: null
    property var group: null
    property var report: null
    property string location: ""
    property var order: []
    property int repeats: 0
    property string failure: ""
    property bool ended: false

    width: 1300
    height: 1000

    // Lets the first figure through and asks for each other one only after the answer before it.
    function serialise(print) {
        const jobs = Array.from(print.jobs);
        if (jobs.length < 2 || jobs[0].late !== undefined)
            return;
        print.jobs = jobs.map((job, index) => ({
                    name: job.name,
                    late: index > 0,
                    item: {
                        width: job.item.width,
                        height: job.item.height,
                        destroy: () => job.item.destroy(),
                        grabToImage: (answer, size) => {
                            const ask = () => job.item.grabToImage(result => {
                                    surface.order.push(job.name);
                                    answer(result);
                                }, size);
                            if (index === 0)
                                return ask();
                            next.waiting.push({
                                after: index,
                                ask: ask
                            });
                            return true;
                        }
                    }
                }));
    }

    Component {
        id: pageFactory
        ReportPage {
            anchors.fill: parent
            current: true
        }
    }
    Connections {
        target: surface.report
        function onSaveFailed(message) {
            surface.failure = message;
        }
    }
    // Two rounds after each answer: at least one other handler has ended by then.
    Timer {
        id: next
        property var waiting: []
        property int rounds: 0
        interval: 30
        repeat: true
        running: true
        onTriggered: {
            if (waiting.length === 0 || surface.order.length < waiting[0].after || ++rounds < 2)
                return;
            rounds = 0;
            waiting.shift().ask();
        }
    }
    // The steps of the save, each in a handler of its own.
    Timer {
        id: steps
        property int step: 0
        property int looks: 0
        property int rest: 0
        property int seen: -1
        interval: 50
        repeat: true
        running: surface.Window.window !== null && surface.Window.window.visible
        onTriggered: {
            if (++looks > 300) {
                surface.ended = true;
                stop();
            } else if (step === 0) {
                surface.location = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/report_evolution/project"));
                SettingsProof.write(surface.location, "reports/report.edi", "_edi.schema_version 3\n_report.html false\n_report.pdf true\n");
                Session.openProject(surface.location);
                step = 1;
            } else if (step === 1 && Session.project && !Session.project.calculating) {
                surface.report = Session.project.report;
                surface.page = pageFactory.createObject(surface);
                step = 2;
            } else if (step === 2) {
                const save = test.findChild(surface.page, "report.save");
                const print = Render.descendants(surface.page).find(item => item.grabAll !== undefined);
                // The save starts from a report that is whole and has stopped changing; a later one is refused.
                const revision = surface.report.complete ? surface.report.modelRevision : -1;
                rest = revision >= 0 && revision === seen ? rest + 1 : 0;
                seen = revision;
                if (!save || !save.enabled || !print || rest < 6)
                    return;
                surface.group = test.findChild(surface.page, "group.reportExport");
                print.jobsChanged.connect(() => surface.serialise(print));
                save.clicked();
                looks = 0;
                step = 3;
            } else if (step === 3 && !surface.group.saving) {
                // The app may ask once to save again after a project was opened; a second time fails the test.
                if (/changed while its figures were taken/.test(surface.failure) && surface.repeats < 1) {
                    ++surface.repeats;
                    test.findChild(surface.page, "report.saveError").close();
                    surface.failure = "";
                    surface.order = [];
                    looks = 0;
                    test.findChild(surface.page, "report.save").clicked();
                    return;
                }
                surface.ended = true;
                stop();
            } else if (step === 3 && surface.order.length === 9 && looks < 260) {
                // Every figure has answered: the save has two seconds left to end.
                looks = 260;
            }
        }
    }
    TestCase {
        id: test
        name: "ReportLateFigure"
        when: windowShown && surface.ended
        function cleanupTestCase() {
            if (surface.page)
                surface.page.destroy();
            surface.report = null;
            Session.closeProject();
        }
        function test_figures_ready_one_after_the_other_are_all_saved() {
            console.info("REPORT_SAVE_REPEATS " + surface.repeats);
            verify(surface.group !== null, "The page has offered its save");
            // The fixture has one structure, one experiment and seven evolution charts.
            compare(surface.order.length, 9, "Every figure has answered: " + surface.order.join(","));
            compare(surface.failure, "", "The save reports no failure");
            compare(surface.group.saving, false, "The save has ended");
            verify(findChild(surface.page, "report.save").enabled, "Save report can be used again");
            const facts = SettingsProof.pdfFacts(SettingsProof.childUrl(surface.location, "reports/" + Session.project.name + ".pdf"));
            verify(!facts.error, "The PDF is written and readable: " + facts.error);
            compare(facts.pages.reduce((sum, page) => sum + page.image_draws.length, 0), 9, "The PDF shows every figure, the first one too");
        }
    }
}
