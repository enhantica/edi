// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import "UiInteraction.js" as Ui

Rectangle {
    width: 1200
    height: 900
    Component {
        id: application
        Main {
            width: 1200
            height: 900
        }
    }
    TestCase {
        name: "ReportDAxis"
        when: windowShown
        property var savedMeasuredStyle
        property var app
        function init() {
            savedMeasuredStyle = typeof Preferences.patternMeasuredStyle === "string" ? Preferences.patternMeasuredStyle : null;
            if (savedMeasuredStyle !== null)
                Preferences.patternMeasuredStyle = "linePoints";
        }
        function cleanup() {
            if (savedMeasuredStyle !== null)
                Preferences.patternMeasuredStyle = savedMeasuredStyle;
            if (app)
                app.close();
            app = null;
            Session.closeProject();
        }
        function test_real_pattern_selectors_use_the_nontrivial_d_conversion_data() {
            return [
                {
                    tag: "experiment",
                    analysis: false
                },
                {
                    tag: "analysis",
                    analysis: true
                }
            ];
        }
        function test_real_pattern_selectors_use_the_nontrivial_d_conversion(data) {
            const url = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/excluded_display/cw"));
            const experiment = "experiments/pattern.edi";
            const original = SettingsProof.text(url, experiment);
            verify(original.includes("_instrument.setup_wavelength 1.54") && /^30 110\.612947116 3$/m.test(original), "The saved powder reference owns the original wavelength and the exact 30-degree measurement");
            const calibrated = original.replace("_instrument.setup_wavelength 1.54", "_instrument.setup_wavelength 1.87");
            verify(SettingsProof.write(url, experiment, calibrated), "The d-axis witness changes only the wavelength to 1.87 Å");
            verify(Session.openProject(url), "The actual app opens the nontrivial d-axis input");
            tryCompare(Session.project, "calculating", false, 10000, "The d-axis witness is loaded before reading its chart layer");
            app = createTemporaryObject(application, null);
            verify(app !== null, "The test opens the actual workflow window");
            app.requestActivate();
            tryCompare(app, "active", true, 2000, "The workflow window receives real pointer input");
            Ui.click(this, Probe, app, "appBar.tab." + (data.analysis ? "analysis" : "experiment"));
            // The page slides in for about a third of a second, and a click meanwhile misses the box it was meant for.
            Ui.waitForWorkflowPage(this, app);
            Ui.click(this, Probe, app, "mainArea.tab.pattern");
            let measured;
            tryVerify(() => {
                measured = Ui.find(Ui.page(app), "chart.measured");
                return measured !== null && measured.width > 0 && measured.height > 0;
            }, 4000, "The selected Pattern tab reaches the actual visible measured layer");
            const page = Ui.page(app);
            tryVerify(() => SettingsProof.points(measured).some(point => Math.abs(point.x - 30) < 1e-9), 2000, "The native chart really contains the independent 30-degree witness");
            let selector;
            tryVerify(() => {
                selector = Ui.find(page, "chart.toolbar.xaxis");
                return selector !== null && selector.enabled;
            }, 10000, "The calculated powder chart enables the actual x-axis selector");
            let index = -1;
            for (let i = 0; i < selector.count; ++i)
                if (/^(?:x: )?d(?: |$|[ -])/.test(selector.textAt(i)))
                    index = i;
            verify(index >= 0, "The real x-axis selector offers d spacing");
            mouseClick(selector, selector.width / 2, selector.height / 2);
            tryVerify(() => selector.popup.opened, 1000, "Actual pointer input opens the x-axis selector");
            const list = selector.popup.contentItem;
            list.positionViewAtIndex(index, ListView.Contain);
            list.forceLayout();
            const entry = list.itemAtIndex(index);
            verify(entry !== null, "The d-spacing option has a real popup delegate");
            mouseClick(entry, entry.width / 2, entry.height / 2);
            tryCompare(selector, "currentIndex", index, 1000, "Actual pointer input selects d spacing");
            tryVerify(() => SettingsProof.points(measured).some(point => Math.abs(point.x - 3.6126) < 0.00005), 2000, "The actual measured layer uses d = wavelength / (2 sin(theta)) at 1.87 A and 30 degrees");
            compare(Session.project.modified, true, "Every Pattern selector edits the one project-owned x axis followed by the report");
            compare(Session.project.patternDSpacing, true, "The project report follows the nontrivial d-spacing choice from either page");
        }
    }
}
