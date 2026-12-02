// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Window
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import "UiInteraction.js" as Ui

TestCase {
    id: test
    name: "SavedStopRules"
    when: windowShown

    Window {
        id: host
        width: 640
        height: 480
        visible: true
    }

    Component {
        id: minimizer
        MinimizerGroup {}
    }

    function cleanup() {
        Session.closeProject();
    }

    function test_project_load_data() {
        return [
            {tag: "chi-square", rules: "chi_square_change", expected: "chi_square_change"},
            {tag: "shift", rules: "shift_su", expected: "shift_su"},
            {tag: "both", rules: "chi_square_change shift_su", expected: "chi_square_change shift_su"},
            {tag: "default", rules: null, expected: "chi_square_change shift_su"}
        ];
    }

    function test_project_load(data) {
        failOnWarning(/\b_minimizer\.stop_rules\b/);
        const project = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/loop_parameter_ids/line-segment"));
        verify(project.toString() !== "", "Each saved stop rule needs a disposable project");
        if (data.rules !== null) {
            const path = "analysis/analysis.edi";
            const original = SettingsProof.text(project, path);
            verify(SettingsProof.write(project, path, original + '\n_minimizer.stop_rules "' + data.rules + '"\n'),
                   "The saved analysis declares the selected stop rule");
        }
        verify(Session.openProject(project), "The project opens with the saved stop rule: " + Session.lastError);
        compare(Session.project.analysis.stopRule, data.expected, "The opened analysis uses the saved or default stop rule");
        const group = createTemporaryObject(minimizer, host.contentItem, {analysis: Session.project.analysis});
        verify(group !== null, "The opened analysis supplies the production minimizer controls");
        const selector = Ui.find(group, "minimizer.stopRule");
        verify(selector !== null, "The minimizer controls expose the stop-rule selector");
        compare(selector.token, data.expected, "The real selector receives the complete stop-rule value");
        verify(waitForRendering(group), "The stop-rule selector renders with the opened project's value");
    }
}
