// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import "../projects/ExampleRoots.js" as ExampleRoots
import QtQuick
import "../../unit/app/ExampleProjects.js" as FixedExamples
import QtTest

import edi.app

// While the slider under the parameter table is dragged, its tip and the table show the value of each step, and so do the
// values a constraint, a share or the symmetry moves with it. What else follows an edit waits for the release (ADR-0070).
Item {
    id: root

    width: 1000
    height: 900

    ParametersGroup {
        id: parameters

        width: 800
        tableViewportHeight: 700
        project: Session.project
    }
    SignalSpy {
        id: edited

        signalName: "edited"
    }

    TestCase {
        name: "SliderValueFollows"
        when: windowShown

        readonly property Item slider: findChild(parameters, "parameters.slider")
        readonly property var table: findChild(parameters, "parameters.list")

        function cleanup() {
            Session.closeProject();
        }
        function settled() {
            tryVerify(() => !Session.project.calculating && Session.project.readyForEdit(), 60000);
        }
        // The text the table shows for a parameter, "" when no row shows it.
        function shown(name) {
            const row = table.sourceModel.rowOf(Session.project.parameterNamed(name));
            const cell = row < 0 ? null : findChild(parameters, `parameters.value.${row}`);
            return cell === null ? "" : cell.text;
        }
        function test_the_drag_data() {
            return [
                {
                    tag: "alone",
                    example: "pd-neut-cwl_lbco-hrpt",
                    name: "lbco.atom_site.O.adp_iso",
                    tied: ""
                },
                {
                    tag: "constraint",
                    example: "pd-neut-cwl_lbco-hrpt",
                    name: "lbco.atom_site.La.adp_iso",
                    tied: "lbco.atom_site.Ba.adp_iso"
                },
                {
                    tag: "symmetry",
                    example: "pd-neut-cwl_lbco-hrpt",
                    name: "lbco.cell.length_a",
                    tied: "lbco.cell.length_b"
                },
                {
                    tag: "share",
                    example: "pd-neut-xray-cwl_pbso4-d1a-lab",
                    name: "d1a.instrument.calib_twotheta_offset",
                    tied: "lab.instrument.calib_twotheta_offset"
                }
            ];
        }
        function test_the_drag(row) {
            verify(Session.openProject(ExampleRoots.fixedUrl(`${row.example}/project`)), Session.lastError);
            settled();
            const project = Session.project;
            const item = project.parameterNamed(row.name);
            const tied = row.tied === "" ? null : project.parameterNamed(row.tied);
            const other = table.sourceModel.parameterAt(table.sourceModel.rowOf(item) === 0 ? 1 : 0);
            verify(item !== null && other !== null);
            if (row.tag === "share") {
                item.shared = true;
                settled();
                verify(tied.shared, item.shareReason);
            }
            const place = table.sourceModel.rowOf(item);
            verify(place >= 0);
            parameters.selected = item;
            table.positionViewAtIndex(place, ListView.Contain);
            tryVerify(() => parameters.selected === item);
            const before = item.value;
            const otherText = other.fileValue;
            edited.target = project;
            edited.clear();

            const y = slider.height / 2;
            const at = slider.leftPadding + slider.visualPosition * slider.availableWidth;
            mousePress(slider, at, y);
            verify(project.adjusting);
            let last = shown(row.name);
            let tip = slider.toolTipText;
            for (const step of [30, 60, 90]) {
                mouseMove(slider, at + step, y);
                verify(shown(row.name) !== last, `the row at step ${step}: ${last}`);
                verify(slider.toolTipText !== tip, `the tip at step ${step}: ${tip}`);
                last = shown(row.name);
                tip = slider.toolTipText;
                fuzzyCompare(Number(tip.replace("\u2212", "-")), slider.value, Math.abs(slider.value) * 1e-3);
                fuzzyCompare(Number(last.replace("\u2212", "-")), slider.value, Math.abs(slider.value) * 1e-2);
                if (tied !== null) {
                    compare(tied.value, item.value);
                    compare(tied.fileValue, item.fileValue);
                    if (shown(row.tied) !== "")
                        compare(shown(row.tied), last);
                }
                compare(other.fileValue, otherText);
                compare(edited.count, 0, "the project's own signal waits");
            }
            mouseRelease(slider, at + 90, y);
            verify(!project.adjusting);
            settled();
            verify(edited.count > 0);
            const after = item.value;
            verify(after !== before);
            project.undo();
            settled();
            compare(item.value, before, "one drag is one step of Undo");
            if (tied !== null && row.tag !== "share")
                compare(tied.value, item.value);
        }

        // Presses the slider with this parameter chosen.
        function held(name) {
            const item = Session.project.parameterNamed(name);
            parameters.selected = item;
            table.positionViewAtIndex(table.sourceModel.rowOf(item), ListView.Contain);
            tryVerify(() => parameters.selected === item);
            mousePress(slider, slider.leftPadding + slider.visualPosition * slider.availableWidth, slider.height / 2);
            verify(Session.project.adjusting);
            return item;
        }
        function openLbco() {
            verify(FixedExamples.fixture(Session, "pd-neut-cwl_lbco-hrpt"), Session.lastError);
            settled();
        }
        // La moves Ba, and Ba moves O: both follow each step.
        function test_a_chain_of_constraints() {
            openLbco();
            const relations = Session.project.analysis;
            relations.aliases.append();
            const alias = relations.aliases.count - 1;
            verify(relations.aliases.setText(alias, "id", "biso_O"));
            verify(relations.aliases.setText(alias, "parameter", "lbco.atom_site.O.adp_iso"));
            // O is not fitted here: it follows Ba.
            Session.project.parameterNamed("lbco.atom_site.O.adp_iso").free = false;
            settled();
            compare(relations.constraints.append(), "");
            verify(relations.constraints.setText(relations.constraints.count - 1, "expression", "biso_O = 2*biso_Ba"));
            settled();
            compare(relations.constraints.count, 2);
            const item = held("lbco.atom_site.La.adp_iso");
            const from = slider.leftPadding + slider.visualPosition * slider.availableWidth;
            let last = item.value;
            for (const step of [30, 60]) {
                mouseMove(slider, from + step, slider.height / 2);
                verify(item.value !== last);
                last = item.value;
                compare(Session.project.parameterNamed("lbco.atom_site.Ba.adp_iso").value, last);
                fuzzyCompare(Session.project.parameterNamed("lbco.atom_site.O.adp_iso").value, 2 * last, 1e-12);
            }
            mouseRelease(slider, from + 60, slider.height / 2);
            settled();
            compare(item.value, last);
        }
        // A step the project refuses leaves the last value it took, in the table and in the tip.
        function test_a_refused_step() {
            openLbco();
            const item = held("lbco.cell.length_a");
            const from = slider.leftPadding + slider.visualPosition * slider.availableWidth;
            mouseMove(slider, from + 30, slider.height / 2);
            const taken = item.value;
            const text = shown("lbco.cell.length_a");
            const tip = slider.toolTipText;
            item.value = -1;
            verify(item.lastError !== "");
            compare(item.value, taken);
            compare(shown("lbco.cell.length_a"), text);
            compare(slider.toolTipText, tip);
            mouseRelease(slider, from + 30, slider.height / 2);
            settled();
            compare(item.value, taken);
        }
        // A fit that starts during a drag ends it, from the value shown last.
        function test_a_fit_ends_the_drag() {
            openLbco();
            const item = held("lbco.atom_site.O.adp_iso");
            const from = slider.leftPadding + slider.visualPosition * slider.availableWidth;
            mouseMove(slider, from + 60, slider.height / 2);
            const taken = item.value;
            tryVerify(() => !Session.project.calculating, 60000);
            Session.project.fit.start();
            tryVerify(() => Session.project.fit.running);
            verify(!Session.project.adjusting);
            compare(item.value, taken);
            mouseMove(slider, from + 90, slider.height / 2);
            compare(item.value, taken);
            Session.project.fit.cancel();
            tryVerify(() => !Session.project.fit.running, 60000);
            mouseRelease(slider, from + 90, slider.height / 2);
            settled();
        }
    }
}
