// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtTest

import edi.app

// Create experiment's value fields: which ones a type has and what they start with, a refused value, and what the new
// experiment holds.
Item {
    id: root

    width: 900
    height: 900

    ExperimentTypeDialog {
        id: dialog
        parent: Overlay.overlay
        project: Session.project
    }

    TestCase {
        id: test

        name: "CreateExperimentValues"
        when: windowShown

        readonly property string prefix: "experiments.createDialog.value.instrument."

        function init() {
            verify(Session.createProject("values", ""), Session.lastError);
            Session.project.setNewExperimentType("sampleForm", "powder");
            Session.project.setNewExperimentType("radiationProbe", "neutron");
            Session.project.setNewExperimentType("beamMode", "constant wavelength");
            dialog.openCreate();
            tryVerify(() => dialog.opened);
        }
        function cleanup() {
            dialog.close();
            tryVerify(() => !dialog.visible);
            Session.closeProject();
        }
        function field(name) {
            return findChild(dialog.contentItem, prefix + name);
        }
        // By keys, as a value set from here would end the field's binding.
        function type(name, text) {
            const own = field(name);
            own.forceActiveFocus();
            own.selectAll();
            for (const key of text)
                keyClick(key);
            compare(own.text, text);
        }
        function create() {
            return findChild(dialog.footer, "experiments.createDialog.create");
        }
        function test_fields_and_start_values_data() {
            return [
                {
                    tag: "neutron",
                    axis: "",
                    token: "",
                    values: {
                        "setup_wavelength": "1"
                    }
                },
                {
                    tag: "x-ray",
                    axis: "radiationProbe",
                    token: "xray",
                    values: {
                        "setup_wavelength": "1",
                        "setup_wavelength_2": "",
                        "setup_wavelength_2_to_1_ratio": ""
                    }
                },
                {
                    tag: "time of flight",
                    axis: "beamMode",
                    token: "time-of-flight",
                    values: {
                        "calib_d_to_tof_offset": "0",
                        "calib_d_to_tof_linear": "7000",
                        "calib_d_to_tof_quadratic": "0"
                    }
                }
            ];
        }
        function test_fields_and_start_values(row) {
            if (row.axis !== "")
                verify(Session.project.setNewExperimentType(row.axis, row.token));
            const all = ["setup_wavelength", "setup_wavelength_2", "setup_wavelength_2_to_1_ratio", "calib_d_to_tof_offset", "calib_d_to_tof_linear", "calib_d_to_tof_quadratic"];
            for (const name of all) {
                tryVerify(() => (field(name) !== null) === (name in row.values), 5000, name);
                if (name in row.values)
                    compare(field(name).text, row.values[name], name);
            }
            verify(create().enabled);
        }
        // The first wavelength has a number where a second one is asked beside it.
        function test_the_wavelengths_are_numbered() {
            const title = name => field(name).parameter.shortPrettyName;
            compare(title("setup_wavelength"), "Wavelength");
            verify(Session.project.setNewExperimentType("radiationProbe", "xray"));
            tryVerify(() => field("setup_wavelength_2") !== null, 5000);
            compare(title("setup_wavelength"), "Wavelength 1");
            compare(title("setup_wavelength_2"), "Wavelength 2");
        }
        function test_a_refused_value_holds_create() {
            const reason = findChild(dialog.contentItem, "experiments.createDialog.valueRefusal");
            verify(!reason.visible);
            type("setup_wavelength", "0");
            verify(!create().enabled);
            verify(reason.visible);
            compare(reason.text, "The wavelength must be above 0");
            type("setup_wavelength", "1.494");
            verify(create().enabled);
            verify(!reason.visible);
        }
        // An instrument file replaces a typed value; data and a value typed later do not lose to it. Nothing is in the
        // project before Create, and one Undo takes all of it back.
        function test_files_are_collected_until_create() {
            const project = Session.project;
            type("setup_wavelength", "1.9");
            const instrument = String(Qt.resolvedUrl("../instrument_resolution/hb2a-low-axial.instprm")).replace("file://", "");
            const plan = project.planInstrumentLoad(instrument, project.newExperimentBlocks());
            compare(plan.error, "");
            verify(plan.direct);
            verify(project.loadInstrumentBanks(instrument, project.newExperimentBlocks(), [plan.sources[0].bank]));
            compare(project.newExperimentInstrumentFile, instrument);
            const filled = field("setup_wavelength").text;
            verify(filled !== "1.9");
            type("setup_wavelength", "1.494");
            verify(project.loadDataInto(project.newExperimentTarget, Qt.resolvedUrl("../excluded_display/cw-scan/experiments/scan/0.xy")));
            tryVerify(() => !project.loadingData || project.dataLoadQuestion.active, 20000);
            if (project.dataLoadQuestion.active)
                verify(project.applyDataLoadDefaults());
            compare(project.newExperimentDataRefusal, "");
            compare(project.newExperimentDataCount, 1);
            compare(field("setup_wavelength").text, "1.494");
            compare(project.experiments.count, 0);
            verify(!project.canUndo);
            mouseClick(create());
            tryCompare(project.experiments, "count", 1, 20000);
            tryVerify(() => project.newExperimentTarget === null && !dialog.visible, 20000);
            compare(project.currentExperiment.instrument.parameterNamed("setup_wavelength").value, 1.494);
            project.undo();
            tryCompare(project.experiments, "count", 0);
            verify(!project.canUndo);
        }
        // A file refused as it is chosen is named with its reason, and Create waits for another.
        function test_a_refused_file_holds_create() {
            const project = Session.project;
            const reason = findChild(dialog.contentItem, "experiments.createDialog.dataRefusal");
            verify(!reason.visible);
            project.loadDataInto(project.newExperimentTarget, Qt.resolvedUrl("tst_create_experiment_values.qml"));
            tryVerify(() => reason.visible, 20000);
            verify(project.newExperimentDataFile.endsWith("tst_create_experiment_values.qml"));
            verify(!create().enabled);
            verify(!project.newExperimentHoldsFiles);
            verify(project.loadDataInto(project.newExperimentTarget, Qt.resolvedUrl("../excluded_display/cw-scan/experiments/scan/0.xy")));
            tryVerify(() => !project.loadingData || project.dataLoadQuestion.active, 20000);
            if (project.dataLoadQuestion.active)
                verify(project.applyDataLoadDefaults());
            verify(!reason.visible);
            verify(create().enabled);
        }
        // Create does not close the dialog, so nothing in it moves before the experiment is made or refused.
        function test_create_keeps_the_dialog_until_the_answer() {
            let closed = 0;
            const count = () => ++closed;
            dialog.closed.connect(count);
            Session.project.newExperimentClosed.connect(count);
            create().clicked();
            tryVerify(() => !dialog.visible, 20000);
            dialog.closed.disconnect(count);
            compare(closed, 2, "made, then closed, once each");
            compare(Session.project.experiments.count, 1);
        }
        // The next dialog's type selectors do not show the reason of a file refused in the last one.
        function test_a_refused_file_is_forgotten_by_the_next_choice() {
            const project = Session.project;
            project.loadDataInto(project.newExperimentTarget, Qt.resolvedUrl("tst_create_experiment_values.qml"));
            tryVerify(() => project.newExperimentDataRefusal !== "", 20000);
            verify(project.lastError !== "");
            project.cancelNewExperiment();
            project.openNewExperiment();
            verify(project.setNewExperimentType("radiationProbe", "xray"));
            compare(project.lastError, "");
        }
        function test_the_typed_value_is_the_experiments() {
            type("setup_wavelength", "1.494");
            compare(Session.project.experiments.count, 0);
            mouseClick(create());
            tryCompare(Session.project.experiments, "count", 1);
            tryVerify(() => Session.project.newExperimentTarget === null && !dialog.visible, 20000);
            compare(Session.project.currentExperiment.instrument.parameterNamed("setup_wavelength").value, 1.494);
            Session.project.undo();
            tryCompare(Session.project.experiments, "count", 0);
        }
    }
}
