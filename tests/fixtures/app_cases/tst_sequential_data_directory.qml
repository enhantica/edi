// SPDX-License-Identifier: BSD-3-Clause
import "../projects/ExampleRoots.js" as ExampleRoots
import QtQuick
import QtTest

import edi.app

// The Sequential fit group: the data directory with its browse button inside it and the file pattern share a row, Reverse
// order and Save patterns the one under it, all in equal halves and all editable. A typed path and a chosen folder are
// the same edit with the same Undo, and a path that is no folder, or a pattern that leaves the template out, is refused
// at the field.
Item {
    id: root

    width: 600
    height: 300

    readonly property url cosio: ExampleRoots.fixedUrl("pd-neut-cwl_cosio-d20_scan-3f/project")
    readonly property url other: ExampleRoots.fixedUrl("pd-xray-cwl_latp_scan-4f/project/experiments/bm01_scan")

    SequentialFitGroup {
        id: group
        width: root.width
        project: Session.project
        analysis: Session.project ? Session.project.analysis : null
    }

    TestCase {
        id: test

        name: "SequentialDataDirectory"
        when: windowShown

        readonly property string here: "experiments/d20_scan"
        property var field: null
        property var browse: null

        function init() {
            verify(Session.openProject(root.cosio), Session.lastError);
            field = findChild(group, "sequentialFit.dataDir");
            browse = findChild(group, "sequentialFit.dataDir.browse");
            tryCompare(field, "text", here);
            wait(300);
        }
        function cleanup() {
            Session.closeProject();
        }
        function type(text) {
            field.forceActiveFocus();
            field.selectAll();
            field.remove(0, field.length);
            field.insert(0, text);
            keyClick(Qt.Key_Return);
        }
        function local(url) {
            return decodeURIComponent(String(url).replace(/^file:\/\/(\/[A-Za-z]:)?/, "$1"));
        }

        function test_a_two_rows_of_equal_halves_with_the_button_inside() {
            const pattern = findChild(group, "sequentialFit.filePattern");
            const reverse = findChild(group, "sequentialFit.reverse");
            const save = findChild(group, "sequentialFit.savePatterns");
            compare(field.mapToItem(group, 0, 0).y, pattern.mapToItem(group, 0, 0).y);
            compare(field.width, pattern.width);
            compare(reverse.width, save.width);
            compare(reverse.width, field.width);
            compare(reverse.mapToItem(group, 0, 0).y, save.mapToItem(group, 0, 0).y);
            verify(reverse.mapToItem(group, 0, 0).y >= field.mapToItem(group, 0, field.height).y);
            compare(save.mapToItem(group, 0, 0).x, pattern.mapToItem(group, 0, 0).x);
            verify(browse.visible);
            const corner = browse.mapToItem(field, browse.width, browse.height);
            verify(corner.x <= field.width + 0.5 && corner.y <= field.height + 0.5);
            verify(field.rightPadding >= browse.width);
        }
        function test_b_a_typed_path_and_its_undo() {
            // The example is open as a copy, so the path is from where that copy is.
            const place = Session.project.path.replace(/\\/g, "/").split("/").filter(part => part !== "");
            const relative = "../".repeat(place.length) + local(root.other).replace(/^\//, "");
            type(relative);
            tryCompare(Session.project.analysis.sequentialFit, "dataDir", relative, 10000);
            compare(field.refusal, "");
            verify(Session.project.canUndo);
            tryVerify(() => {
                if (Session.project.analysis.sequentialFit.dataDir !== here)
                    Session.project.undo();
                return Session.project.analysis.sequentialFit.dataDir === here;
            }, 10000);
            tryCompare(field, "text", here);
        }
        function test_c_an_absolute_path_is_the_chosen_folder() {
            type(local(root.other));
            tryVerify(() => Session.project.analysis.sequentialFit.dataDir.endsWith("bm01_scan"), 10000, field.refusal);
            const typed = Session.project.analysis.sequentialFit.dataDir;
            tryVerify(() => {
                if (Session.project.analysis.sequentialFit.dataDir !== here)
                    Session.project.undo();
                return Session.project.analysis.sequentialFit.dataDir === here;
            }, 10000);
            wait(2000);  // the dataset before is read
            verify(Session.project.locateDataFolder(root.other), Session.project.lastError);
            compare(Session.project.analysis.sequentialFit.dataDir, typed);
        }
        function test_d_no_folder_is_refused_at_the_field() {
            type("experiments/nowhere");
            tryVerify(() => field.refusal.indexOf("is not a folder") >= 0, 5000, field.refusal);
            compare(Session.project.analysis.sequentialFit.dataDir, here);
            compare(field.text, here);
            verify(!Session.project.canUndo);
        }
        function undoTo(item, value) {
            tryVerify(() => {
                if (Session.project.analysis.sequentialFit[item] !== value)
                    Session.project.undo();
                return Session.project.analysis.sequentialFit[item] === value;
            }, 10000);
        }
        function test_e_the_file_pattern_and_its_undo() {
            const pattern = findChild(group, "sequentialFit.filePattern");
            const before = Session.project.analysis.sequentialFit.filePattern;
            verify(!pattern.readOnly);
            const type = text => {
                pattern.forceActiveFocus();
                pattern.selectAll();
                pattern.remove(0, pattern.length);
                pattern.insert(0, text);
                keyClick(Qt.Key_Return);
            };
            type("*.nothing");
            tryVerify(() => pattern.refusal !== "", 5000);
            compare(Session.project.analysis.sequentialFit.filePattern, before);
            type("*");
            tryCompare(Session.project.analysis.sequentialFit, "filePattern", "*", 10000);
            compare(pattern.refusal, "");
            undoTo("filePattern", before);
            tryCompare(pattern, "text", before);
        }
        function test_f_reverse_order_and_its_undo() {
            const box = findChild(group, "sequentialFit.reverse.box");
            const before = Session.project.analysis.sequentialFit.reverse;
            compare(box.checked, before);
            mouseClick(box);
            tryCompare(Session.project.analysis.sequentialFit, "reverse", !before, 10000);
            tryCompare(box, "checked", !before);
            undoTo("reverse", before);
            tryCompare(box, "checked", before);
        }
        function test_g_save_patterns_is_a_setting() {
            const box = findChild(group, "sequentialFit.savePatterns.box");
            compare(box.checked, false);
            mouseClick(box);
            tryCompare(Session.project.analysis.sequentialFit, "savePatterns", true);
            tryCompare(box, "checked", true);
            mouseClick(box);
            tryCompare(Session.project.analysis.sequentialFit, "savePatterns", false);
        }
    }
}
