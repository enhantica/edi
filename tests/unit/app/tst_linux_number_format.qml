// SPDX-License-Identifier: BSD-3-Clause
import "../../fixtures/projects/ExampleRoots.js" as ExampleRoots
import QtQuick
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import OnboardingAcceptance 1.0
import "RenderedTable.js" as Render

TestCase {
    id: test
    name: "LinuxNumberFormat"
    when: windowShown
    readonly property string source: ExampleRoots.fixed("pd-neut-cwl_nio-d20_synthetic/project")
    property var window

    Component {
        id: application
        Main { width: 1400; height: 1000; visible: true }
    }

    Component {
        id: analysisTable
        ApplicationWindow {
            width: 900
            height: 900
            visible: true
            ParametersGroup {
                width: parent.width
                project: Session.project
            }
        }
    }

    function cleanup() {
        Session.closeProject();
        if (window)
            window.destroy();
        window = null;
        OnboardingProbe.stopClock();
    }

    function decemberFixture() {
        const root = SettingsProof.copyProject(Probe.repoUrl(source));
        verify(String(root).startsWith("file:"), "The authored NiO fixture has a private writable copy");
        const metadata = SettingsProof.text(root, "project.edi");
        // A stored future date keeps the next one-second update in December on any runner date.
        const dates = '\n_metadata.created "08 Dec 2099 12:34:56"\n_metadata.last_modified "08 Dec 2099 12:34:56"\n';
        verify(SettingsProof.write(root, "project.edi", metadata + dates), "The local fixture contains authored English STAR timestamps");
        return root;
    }

    function openNiO() {
        const root = decemberFixture();
        verify(Session.openProject(root), "The app opens the authored NiO project: " + Session.lastError);
        tryCompare(Session.project, "calculating", false, 15000, "The NiO calculation settles");
        return root;
    }

    function showPage(page) {
        OnboardingProbe.startClock();
        window = application.createObject(null);
        verify(window !== null, "The native app window opens");
        AppState.open(page);
        tryVerify(() => {
            OnboardingProbe.incubate(window);
            OnboardingProbe.advanceClock(1000);
            return window.pagesBuilt > 0 && window.pagesBuilt === window.pagesWanted;
        }, 5000, "The requested workflow page finishes incubating");
        window.update();
        verify(waitForRendering(window.contentItem), "The requested page renders in the native window");
    }

    function test_december_save_reopens() {
        const root = openNiO();
        Session.project.title = "December locale round trip";
        verify(Session.save(), "Ordinary Save writes the edited December project: " + Session.lastError);
        const disk = SettingsProof.text(root, "project.edi");
        Session.closeProject();
        const reopened = Session.openProject(root);
        verify(reopened, "The app reopens the bytes it wrote in December: " + Session.lastError + "\n" + disk);
        verify(/_metadata\.last_modified\s+['"]08 Dec 2099 12:34:57['"]/.test(disk), "The saved timestamp uses English December and advances one second: " + disk);
        compare(Session.project.title, "December locale round trip", "Reopen recovers the actual edited title");
    }

    function test_nio_magnetic_bragg_peak() {
        openNiO();
        const pattern = Session.project.currentExperiment.pattern;
        verify(pattern.calculationError === "", "The NiO magnetic pattern calculates: " + pattern.calculationError);
        // (111) in the doubled NiO cell is the parent half-order magnetic reflection.
        const firstMagnetic = 360 / Math.PI * Math.asin(1.87 * Math.sqrt(3) / (2 * 8.35));
        const calculated = Probe.rows(pattern).filter(row => Math.abs(row.x - firstMagnetic) <= 0.1);
        verify(calculated.some(row => row.intensityCalc - row.intensityBkg > 100),
               "The plotted NiO calculation contains a magnetic peak above background at the authored angle " + firstMagnetic);
        showPage(AppState.Page.Analysis);
        tryVerify(() => {
            const series = Render.series(window.contentItem);
            return series.filter(line => /^chart\.series\.bragg\./.test(line.objectName)).some(line => {
                for (let i = 0; i < line.count; ++i)
                    if (Math.abs(line.at(i).x - firstMagnetic) < 0.02)
                        return true;
                return false;
            });
        }, 8000, "The calculated NiO Bragg ticks include the magnetic half-order peak at " + firstMagnetic + " degrees");
    }

    function test_report_and_table_use_decimal_point() {
        const root = openNiO();
        window = analysisTable.createObject(null);
        verify(window && waitForRendering(window.contentItem), "The production Analysis parameter table renders");
        let table, index;
        tryVerify(() => {
            table = findChild(window.contentItem, "parameters.list");
            index = table ? Probe.rows(table.sourceModel).findIndex(row => row.path.endsWith("cell.length_a")) : -1;
            return table && table.visible && index >= 0;
        }, 5000, "The Analysis parameter model supplies the authored cell length a");
        table.positionViewAtIndex(index, ListView.Contain);
        let cell;
        tryVerify(() => {
            const row = table.itemAtIndex(index);
            cell = row ? findChild(row, "parameters.value." + index) : null;
            return cell && cell.visible;
        }, 5000, "The table renders the NiO cell length a in its own row");
        const shown = cell.text;
        const report = Session.project.report;
        report.writesHtml = true;
        report.writesPdf = false;
        report.saveReport("PT Sans");
        const filename = "reports/" + Session.project.name + ".html";
        tryVerify(() => SettingsProof.fileFacts(root, filename).bytes > 0, 10000,
                  "The actual report writer emits an HTML report");
        const html = SettingsProof.text(root, filename);
        verify(/\b8\.350*\b/.test(Probe.plainText(html)), "The exported report renders the authored 8.35 Å NiO cell with a decimal point");
        verify(/^8\.350*$/.test(shown), "The Analysis table renders the authored 8.35 Å NiO cell with a decimal point: " + shown);
    }
}
