// SPDX-License-Identifier: BSD-3-Clause
// What is removed in the app takes its aliases and constraints along (ADR-0024 point 11): the question names them
// where one is asked, Messages names them where none is, and one Undo brings back what it can.
import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import "MeasuredLoad.js" as MeasuredLoad
import "UiInteraction.js" as Ui

TestCase {
    id: test
    name: "RemovedNames"
    when: windowShown
    property var appWindow
    readonly property var project: Session.project
    readonly property string single: "_fitting_mode.type single"
    Component {
        id: application
        Main {}
    }
    SignalSpy {
        id: refused
        target: test.project
        signalName: "refused"
    }
    // Opens a disposable copy of an example whose analysis file holds these aliases and constraints.
    function open(example, fitting, aliases, constraints, edit = null) {
        Session.closeProject();
        appWindow = application.createObject(null, {
            width: 1300,
            height: 720,
            visible: true
        });
        verify(appWindow !== null, "The production window opens");
        const folder = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/projects/" + example + "/project"));
        const text = ["_edi.schema_version 3", "", fitting, "", "_minimizer.type crysta", "", "loop_", "_alias.id", "_alias.parameter_unique_name", ...aliases, "", ...(constraints.length ? ["loop_", "_constraint.id", "_constraint.expression"] : []), ...constraints.map((one, at) => "constraint_" + (at + 1) + ' "' + one + '"'), ""];
        verify(SettingsProof.write(folder, "analysis/analysis.edi", text.join("\n")), "The relations are written");
        if (edit)
            edit(folder);
        verify(Session.openProject(folder), "The disposable copy opens: " + Session.lastError);
        ready();
        compare(names(), {
            aliases: aliases,
            constraints: constraints
        }, "The project opens with its relations");
        Session.loadWarnings.dismissAll();
    }
    function cleanup() {
        Session.closeProject();
        if (appWindow)
            appWindow.destroy();
        appWindow = null;
    }
    function ready() {
        tryVerify(() => !project.calculating, 15000, "The calculation settles");
    }
    function names() {
        return {
            aliases: Probe.rows(project.analysis.aliases).map(row => row.id + " " + row.parameter),
            constraints: Probe.rows(project.analysis.constraints).map(row => row.expression)
        };
    }
    // The messages listed that name `word`.
    function told(word) {
        return Probe.rows(Session.loadWarnings).map(row => row.message).filter(text => new RegExp("(^|\\W)" + word + "(\\W|$)").test(text));
    }

    function test_the_question_names_what_goes_and_messages_do_not_repeat_it() {
        open("pd-neut-xray-cwl_pbso4-d1a-lab", "_fitting_mode.type joint\n\nloop_\n_joint_fit.experiment_id\n_joint_fit.weight\nd1a 0.5\nlab 0.5", ["n_s_l d1a.instrument_profile.asym_bb_a0", "n_d_l d1a.instrument_profile.asym_bb_b0", "x_s_l lab.instrument_profile.asym_bb_a0", "x_d_l lab.instrument_profile.asym_bb_b0"], ["n_d_l = n_s_l", "x_d_l = x_s_l"]);
        const all = names();
        const at = Probe.rows(project.experiments).findIndex(row => row.name === "d1a");
        verify(at >= 0, "D1A is listed");

        project.removeExperiment(at);
        let question = Ui.experimentDialog(test, appWindow, "experiments.removeData");
        for (const name of ["n_s_l", "n_d_l"])
            verify(new RegExp("\\b" + name + "\\b").test(question.consequence), "The question names " + name + ": " + question.consequence);
        for (const name of ["x_s_l", "x_d_l"])
            verify(!question.consequence.includes(name), "The question does not name " + name + ", which stays: " + question.consequence);
        question.reject();
        ready();
        compare(names(), all, "Cancel leaves every alias and constraint");
        compare(project.experiments.count, 2, "Cancel leaves the experiment");

        project.removeExperiment(at);
        Ui.experimentDialog(test, appWindow, "experiments.removeData").accept();
        tryCompare(project.experiments, "count", 1, 5000, "The agreed removal takes D1A away");
        ready();
        compare(names(), {
            aliases: ["x_s_l lab.instrument_profile.asym_bb_a0", "x_d_l lab.instrument_profile.asym_bb_b0"],
            constraints: ["x_d_l = x_s_l"]
        }, "The names of D1A went with it and those of the other experiment stay");
        compare(told("n_s_l"), [], "Messages does not repeat what the question said");
        compare(project.lastError, "", "The project that is left calculates");
    }

    function test_a_removal_without_a_question_says_it_and_undo_brings_all_back_data() {
        return [
            {
                tag: "experiment",
                goes: "scale",
                stays: "edge"
            },
            {
                tag: "structure",
                goes: "edge",
                stays: "width"
            }
        ];
    }
    function test_a_removal_without_a_question_says_it_and_undo_brings_all_back(data) {
        const simulation = "hrpt";
        open("pd-neut-cwl_lbco_simulation", single, ["scale hrpt.linked_structure.lbco.scale", "edge lbco.cell.length_a", "width hrpt.instrument_profile.broad_gauss_w"], ["scale = 2*edge", "width = 0.125"]);
        verify(project.createExperiment(), "A second calculation stands beside the first");
        ready();
        const before = names();
        const at = Probe.rows(project.experiments).findIndex(row => row.name === simulation);
        // The structure takes its links along, so the scale of its link goes too.
        const left = data.tag === "experiment" ? {
            aliases: ["edge lbco.cell.length_a"],
            constraints: []
        } : {
            aliases: ["width " + simulation + ".instrument_profile.broad_gauss_w"],
            constraints: ["width = 0.125"]
        };

        if (data.tag === "experiment")
            project.removeExperiment(at);
        else
            project.removeStructure(0);
        ready();

        compare(names(), left, "Exactly the names of what was removed go");
        compare(told(data.goes).length, 1, "Messages says once which names went: " + told(data.goes));
        Session.loadWarnings.dismissAll();

        project.undo();
        ready();
        compare(names(), before, "One Undo brings back every row in its place");
        compare(project.experiments.count, 2, "and the experiments");
        compare(project.structures.count, 1, "and the structure");

        project.redo();
        ready();
        compare(names(), left, "Redo takes the same rows along");
        compare(told(data.goes).length, 1, "Messages says it once again: " + told(data.goes));
    }

    function test_a_phase_whose_strain_an_alias_reads_is_not_removed() {
        open("pd-neut-tof_lbco-si-mcstas", single, ["held mcstas.microstructure.si.strain_gauss"], [], folder => {
            const file = "experiments/mcstas.edi";
            const text = SettingsProof.text(folder, file);
            const broadened = text.replace('"si" none none 1 0 0 0 0 0', '"si" none isotropic 1 0 0 0.5 0 0');
            verify(broadened !== text && SettingsProof.write(folder, file, broadened), "Silicon gets a strain term");
        });
        const links = project.currentExperiment.linkedStructures;
        const before = names();
        const phases = Probe.rows(links).map(row => row.structureId);
        refused.clear();

        links.remove(phases.indexOf("si"));
        ready();

        compare(Probe.rows(links).map(row => row.structureId), phases, "The phase stays");
        compare(names(), before, "and so does the alias");
        verify(refused.count > 0 || project.lastError.includes("held"), "The refusal is said");
    }

    function test_data_of_another_name_keep_the_names_of_what_stays() {
        // Only a name the program gave gives way to the file's; a name the user chose stays.
        const simulation = "experiment1";
        open("pd-neut-cwl_lbco_simulation", single, ["width hrpt.instrument_profile.broad_gauss_w"], ["width = 0.125"]);
        project.currentExperiment.name = simulation;
        ready();
        compare(names().aliases, ["width experiment1.instrument_profile.broad_gauss_w"], "The alias follows the name the program would give");

        MeasuredLoad.run(test, appWindow, project, () => verify(project.loadDataInto(project.currentExperiment, Probe.repoUrl("tests/fixtures/background_estimate/meas-lbco-hrpt.xye")), "A data file is loaded into the simulation"), {
            uncheck: ["excludedRegions", "background"]
        });
        ready();

        verify(!project.currentExperiment.calculationOnly, "The experiment has measured data");
        compare(project.currentExperiment.name, "meas-lbco-hrpt", "and the name of its file");
        compare(names(), {
            aliases: ["width " + project.currentExperiment.name + ".instrument_profile.broad_gauss_w"],
            constraints: ["width = 0.125"]
        }, "The width stays, so its alias and constraint stay, under the new name");
    }
}
