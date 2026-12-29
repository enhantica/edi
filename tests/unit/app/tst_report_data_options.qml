// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import "RenderedTable.js" as Render

Rectangle {
    width: 1200
    height: 900
    Component {
        id: pageFactory
        ReportPage {}
    }
    TestCase {
        name: "ReportDataOptions"
        when: windowShown
        function cleanup() {
            Session.closeProject();
        }
        function test_optional_groups_and_data_defaults_data() {
            return [
                {
                    tag: "absent",
                    empty: false
                },
                {
                    tag: "explicit-empty",
                    empty: true
                }
            ];
        }
        function test_optional_groups_and_data_defaults(data) {
            const url = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/loop_parameter_ids/line-segment"));
            if (data.empty)
                verify(SettingsProof.write(url, "reports/report.edi", "_edi.schema_version 3\n_report.excluded \"\"\n"), "The canonical double-quoted empty witness declares include-all independently of the absent default");
            verify(Session.openProject(url), "The Data option witness opens a real project through Session");
            tryCompare(Session.project, "calculating", false, 10000, "The Data option witness finishes loading its experiment");
            const page = createTemporaryObject(pageFactory, parent, {
                width: 1200,
                height: 900,
                current: true
            });
            verify(page !== null && waitForPolish(page), "The actual Report page lays out its optional groups");
            const group = findChild(page, "group.reportContents");
            verify(group !== null, "The actual Contents group exists in the Report sidebar");
            if (group.collapsed)
                mouseClick(group.titleArea, group.titleArea.width / 2, group.titleArea.height / 2);
            tryCompare(group, "collapsed", false, 1000, "Pointer input opens the Contents header before accessing its boxes");
            const expected = {charts: "Charts", correlations: "Correlations",
                              reflections: "Reflections", data: "Data"};
            const delegates = () => Render.descendants(group).filter(item =>
                typeof item.checked === "boolean" && item.objectName.startsWith("report.contents."));
            tryVerify(() => delegates().some(item => item.objectName === "report.contents.data"),
                      5000, "The active Report page publishes the Contents delegates before pointer input");
            verify(waitForPolish(group), "The Contents boxes are laid out before pointer input");
            const boxes = delegates();
            compare(boxes.map(item => item.objectName).sort(),
                    Object.keys(expected).map(key => "report.contents." + key).sort(),
                    "Single-project Contents is the flat list of four optional groups, including Data");
            for (const item of boxes)
                compare(item.text, expected[item.objectName.split(".").pop()], "Each optional group has its owner-approved caption");
            verify(!Render.texts(group).some(item => item.text === "Measured data"), "The old Measured data label is replaced by Data");
            const box = boxes.find(item => item.objectName === "report.contents.data");
            compare(box.checked, data.empty, "Data is omitted for an absent excluded item and included for an explicit empty item");
            for (const other of boxes.filter(item => item !== box))
                compare(other.checked, true, "Every other optional group stays included by default");
            // GroupBox animates its height and clips its content during expansion.
            // Polish alone does not prove the checkbox has cleared that clip.
            tryVerify(() => box.visible && box.enabled && box.mapToItem(group, 0, 0).y + box.height <= group.height, 2000, "The Data checkbox is fully inside the expanded Contents clip before actual pointer input");
            verify(waitForRendering(group), "The expanded Contents clip is rendered before clicking Data");
            mouseClick(box, box.width / 2, box.height / 2);
            tryCompare(box, "checked", !data.empty, 1000, "The Data group accepts actual pointer input");
            compare(Session.project.modified, true, "Changing Data is an undoable project-owned report edit");
            verify(Session.save(), "The actual project writer saves the new Data inclusion choice");
            const text = SettingsProof.text(url, "reports/report.edi");
            const match = text.match(/^_report\.excluded\s+([^\n]*)/m);
            verify(match !== null, "A user-edited Data choice is persisted as an explicit report exclusion item");
            const token = match[1].trim().replace(/^(['"])(.*)\1$/, "$2");
            compare(token, data.empty ? "data" : "", "The writer preserves the final data key or an explicit empty include-all value");
            if (!data.empty)
                compare(match[1].trim(), "\"\"", "An explicit empty exclusion is written in the accepted double-quoted record form");
            Session.project.undo();
            tryVerify(() => Render.descendants(findChild(page, "group.reportContents")).some(item => item.text === "Data" && item.checked === data.empty), 1000, "Undo restores the original Data checkbox state in the rebuilt Contents group and delegates");
            Session.closeProject();
            verify(Session.openProject(url), "The saved Data choice reopens through the real reader");
            const report = Session.project.report;
            report.active = true;
            tryVerify(() => report.model.contents && report.model.contents.length > 0, 5000,
                      "The reopened report publishes its actual Contents before inspection");
            const restored = Array.from(report.model.contents).find(item => item.key === "data");
            verify(restored !== undefined, "The reloaded report retains the Data optional group");
            compare(restored.included, !data.empty, "The saved Data choice restores identically in the preview model");
        }
    }
}
