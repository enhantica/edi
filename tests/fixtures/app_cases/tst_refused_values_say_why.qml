// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import "../projects/ExampleRoots.js" as ExampleRoots
import QtQuick
import QtTest

import edi.app
import edi.app.test

// A value or a choice that is not taken says why: a bond distance, a moment scale, an opacity, a ruled-out option, Manual without a d to start from,
// and marking peaks when the pattern's own axis cannot be shown.
Item {
    id: root

    width: 1400
    height: 900

    readonly property string examples: "../../../" + ExampleRoots.fixed("")
    readonly property ProjectViewModel project: Session.project
    readonly property StructureViewOptions options: project ? project.structureViewOptions : null
    readonly property ExperimentViewModel experiment: project ? project.currentExperiment : null

    GeomGroup {
        id: geometry
        structure: root.project ? root.project.currentStructure : null
    }
    ExtinctionGroup {
        id: extinction
        y: 500
        experiment: root.experiment
    }
    MagneticReflectionsGroup {
        id: reflections
        x: 700
        experiment: root.experiment
    }

    AppearanceGroup {
        id: appearance
        y: 200
        options: root.options
        structure: root.project ? root.project.currentStructure : null
    }
    PolyhedraGroup {
        id: polyhedra
        y: 350
        options: root.options
    }

    SignalSpy {
        id: refusals
        target: Session
        signalName: "refused"
    }

    TestCase {
        id: test
        name: "RefusedValuesSayWhy"
        when: windowShown

        function open(path) {
            const url = path.startsWith("/") ? TestFiles.url(path) : Qt.resolvedUrl(root.examples + path + "/project");
            verify(Session.openProject(url), Session.lastError);
            tryVerify(() => !root.project.calculating, 60000);
            refusals.clear();
        }
        function part(group, name) {
            let found = null;
            tryVerify(() => (found = findChild(group, name)) !== null, 10000, name);
            return found;
        }
        function leaveAnOlderReason() {
            // A refused project name, whose reason nothing shows here.
            root.project.name = "a/b";
            verify(root.project.lastError !== "");
        }

        function test_a_bond_distance_data() {
            const rows = [];
            for (const field of ["geom.min_bond_distance_cutoff", "geom.bond_distance_inc"])
                for (const typed of ["-1", "abc", ""])
                    rows.push({
                        tag: `${field} "${typed}"`,
                        field: field,
                        typed: typed
                    });
            return rows;
        }
        function test_a_bond_distance(data) {
            open("pd-neut-cwl_lbco-hrpt");
            const field = part(geometry, data.field);
            const held = field.text;
            field.forceActiveFocus();
            field.text = data.typed;
            keyClick(Qt.Key_Return);
            compare(refusals.count, 1, "said once");
            compare(refusals.signalArguments[0][0], "A bond distance must be a number, zero or larger");
            compare(field.text, held);
            // The held value again, and a new one, say nothing.
            field.forceActiveFocus();
            keyClick(Qt.Key_Return);
            field.forceActiveFocus();
            field.text = "0.5";
            keyClick(Qt.Key_Return);
            compare(Number(field.text), 0.5);
            compare(refusals.count, 1);
        }

        function test_a_display_setting_data() {
            const rows = [];
            for (const typed of ["0", "-1", "abc", ""])
                rows.push({
                    tag: `moment scale "${typed}"`,
                    group: appearance,
                    field: "structure.appearance.momentScale",
                    typed: typed,
                    reason: "A moment scale must be a number above zero",
                    taken: "2"
                });
            for (const typed of ["0", "1.5", "abc", ""])
                rows.push({
                    tag: `atom scale "${typed}"`,
                    group: appearance,
                    field: "structure.appearance.atomScale",
                    typed: typed,
                    reason: "An atom scale must be a number above 0, at most 1",
                    taken: "0.5"
                });
            for (const typed of ["0", "1", "abc", ""])
                rows.push({
                    tag: `probability "${typed}"`,
                    group: appearance,
                    field: "structure.appearance.adpProbability",
                    typed: typed,
                    reason: "A probability must be a number between 0 and 1",
                    taken: "0.5"
                });
            for (const typed of ["abc", "", " "])
                rows.push({
                    tag: `opacity "${typed}"`,
                    group: polyhedra,
                    field: "structure.polyhedra.opacity",
                    typed: typed,
                    reason: "An opacity must be a number from 0 to 1",
                    taken: "0"
                });
            return rows;
        }
        function test_a_display_setting(data) {
            open("pd-neut-cwl_nio-d20_synthetic");
            root.options.polyhedra = true;
            root.options.polyhedraOpacity = 0.5;
            // The probability takes the atom scale's place in the ADP view.
            root.options.atomView = data.field.endsWith("adpProbability") ? "adp" : "covalent";
            const field = part(data.group, data.field);
            const held = Number(field.text);
            verify(held > 0);
            field.forceActiveFocus();
            field.text = data.typed;
            keyClick(Qt.Key_Return);
            compare(refusals.count, 1, "said once");
            compare(refusals.signalArguments[0][0], data.reason);
            compare(Number(field.text), held);
            field.forceActiveFocus();
            field.text = data.taken;
            keyClick(Qt.Key_Return);
            compare(Number(field.text), Number(data.taken));
            compare(refusals.count, 1);
        }

        function test_a_ruled_out_option() {
            open("sc-neut-cwl_tb2ti2o7-heidi");
            const selector = part(extinction, "extinction.type");
            const token = selector.token;
            let merge = "";
            for (let i = 0; i < root.experiment.reflnsMergeOptions.count; ++i)
                if (root.experiment.reflnsMergeOptions.tokenAt(i) !== "none")
                    merge = root.experiment.reflnsMergeOptions.tokenAt(i);
            root.experiment.reflnsMerge = merge;
            tryVerify(() => !selector.options.isEnabled("larson-anisotropic"));
            // The option before or after it in the list, then one key press onto it.
            const ruledOut = selector.options.indexOf("larson-anisotropic");
            const beside = ruledOut > 0 ? ruledOut - 1 : ruledOut + 1;
            root.experiment.extinctionType = selector.options.tokenAt(beside);
            tryCompare(selector, "currentIndex", beside);
            tryVerify(() => !root.project.calculating, 60000);
            selector.forceActiveFocus();
            keyClick(ruledOut > beside ? Qt.Key_Down : Qt.Key_Up);
            compare(selector.currentIndex, beside, "the option is not taken");
            compare(selector.toolTipWarning, "Needs the reflections as measured: set Merge to None");
            root.experiment.reflnsMerge = "none";
            tryCompare(selector, "toolTipWarning", "", 5000, "the reason goes when the option can be picked");
            keyClick(ruledOut > beside ? Qt.Key_Down : Qt.Key_Up);
            tryCompare(root.experiment, "extinctionType", "larson-anisotropic");
            compare(selector.toolTipWarning, "");
        }

        function test_manual_without_a_measured_d() {
            const folder = TestFiles.copyFolder(String(Qt.resolvedUrl(root.examples + "pd-neut-cwl_nio-d20_synthetic/project")).replace("file://", ""));
            verify(folder !== "");
            const file = folder + "/experiments/d20.edi";
            const text = TestFiles.readText(file);
            verify(TestFiles.writeText(file, text.slice(0, text.indexOf("loop_\n_data."))));
            open(folder);
            const mode = part(reflections, "magneticReflections.mode.0");
            leaveAnOlderReason();
            mode.activated(1);
            tryCompare(refusals, "count", 1);
            compare(refusals.signalArguments[0][0], "Manual needs a smallest measured d to start from, and this experiment gives none. Load measured data, or correct the experiment's settings, then choose Manual");
            compare(root.experiment.magneticReflections.text(0, "mode"), "auto");
            tryCompare(mode, "currentIndex", 0);
        }

        function test_marking_waits_for_the_own_axis() {
            const component = Qt.createComponent("qrc:/qt/qml/edi/app/qml/Main.qml");
            verify(component.status === Component.Ready, component.errorString());
            const window = createTemporaryObject(component, null, {
                width: 1440,
                height: 900,
                visible: true
            });
            verify(window);
            open("pd-neut-cwl_lbco-hrpt");
            AppState.open(AppState.Page.Experiment);
            tryVerify(() => AppState.mainView?.pageKey === "experiment" && AppState.kChart?.shown, 20000);
            const sidebar = findChild(window, "workflow.experiment.manualSidebar");
            findChild(sidebar, "sideBar.tab.tools").click();
            const button = part(sidebar, "kSearch.mark");
            root.project.patternXAxis = "d_spacing";
            compare(root.project.patternXAxis, "d_spacing");
            tryVerify(() => !root.project.calculating, 60000);
            tryVerify(() => root.project.fit.available, 30000);
            refusals.clear();
            root.project.fit.start();
            verify(root.project.fit.running);
            button.click();
            compare(root.project.patternXAxis, "d_spacing");
            verify(!AppState.kChart.peakMode, "marking does not start on the d axis");
            verify(!button.checked, "the button stays up");
            compare(refusals.count, 1);
            verify(refusals.signalArguments[0][0].indexOf("fit is running") >= 0, refusals.signalArguments[0][0]);
            tryVerify(() => !root.project.fit.running, 120000);
            tryVerify(() => !root.project.calculating, 60000);
            button.click();
            tryVerify(() => AppState.kChart.peakMode);
            compare(root.project.patternXAxis, "native");
            verify(button.checked);
            button.click();
            tryVerify(() => !AppState.kChart.peakMode && !button.checked);
            compare(refusals.count, 1);
            Session.closeProject();
        }
    }
}
