// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest

import edi.app

// A series of joint fits picks each experiment's files by that experiment's own pattern, so the Sequential fit group
// shows one Files field per experiment, editing that pattern, and hides the scan's own, which such a series never
// reads. An edit is one Undo. A pattern that selects files another experiment already reads, equal or overlapping, is
// refused: each measured file belongs to one bank.
Item {
    id: root

    width: 600
    height: 400

    SequentialFitGroup {
        id: group
        width: root.width
        project: Session.project
        analysis: Session.project ? Session.project.analysis : null
    }

    TestCase {
        id: test

        name: "SeriesBankFiles"
        when: windowShown

        readonly property var fit: Session.project ? Session.project.analysis.sequentialFit : null

        function init() {
            verify(Session.openProject(Qt.resolvedUrl("evolution_joint")), Session.lastError);
            tryCompare(fit, "bankExperiments", ["wish_1_10", "wish_2_9"], 10000);
        }
        function cleanup() {
            Session.closeProject();
        }
        function bankField(experiment) {
            return findChild(group, "sequentialFit.bankPattern." + experiment);
        }

        function test_a_one_field_per_experiment() {
            verify(!findChild(group, "sequentialFit.filePattern").visible, "the scan's own pattern is not read");
            compare(fit.bankPatterns, ["*_wish_1_10.xye", "*_wish_2_9.xye"]);
            const second = bankField("wish_2_9");
            verify(second !== null);
            tryCompare(second, "text", "*_wish_2_9.xye");
        }
        function test_b_an_edit_reads_other_files_and_undoes() {
            verify(Session.project.setScanBankPattern("wish_2_9", "*_wish_3_8.xye"), Session.project.lastError);
            compare(fit.bankPatterns, ["*_wish_1_10.xye", "*_wish_3_8.xye"]);
            tryCompare(bankField("wish_2_9"), "text", "*_wish_3_8.xye");
            Session.project.undo();
            compare(fit.bankPatterns, ["*_wish_1_10.xye", "*_wish_2_9.xye"]);
        }
        function test_c_files_of_another_bank_are_refused_data() {
            return [
                {
                    tag: "equal",
                    pattern: "*_wish_1_10.xye",
                    named: "experiments 'wish_1_10' and 'wish_2_9'"
                },
                {
                    tag: "overlapping",
                    pattern: "*_1_10.xye",
                    named: "belongs to experiment 'wish_1_10'"
                }
            ];
        }
        function test_c_files_of_another_bank_are_refused(row) {
            verify(!Session.project.setScanBankPattern("wish_2_9", row.pattern));
            verify(Session.project.lastError.indexOf(row.named) >= 0, Session.project.lastError);
            compare(fit.bankPatterns, ["*_wish_1_10.xye", "*_wish_2_9.xye"]);
        }
    }
}
