// SPDX-License-Identifier: BSD-3-Clause
import "../projects/ExampleRoots.js" as ExampleRoots
import QtQuick
import QtTest

import edi.app
import edi.app.test

// Edi's own instrument file ends in .edi (edi ADR-0129): saved and loaded under that ending, with each bank of another
// project's experiment as a source, and a file without an instrument refused with a sentence.
TestCase {
    id: test

    name: "InstrumentOwnFile"
    when: windowShown

    readonly property string examples: "../../../" + ExampleRoots.fixed("")

    SignalSpy {
        id: told
        target: Session.project
        signalName: "information"
    }

    function local(path) {
        return ApplicationInfo.localPath(Qt.resolvedUrl(examples + path));
    }
    function open(project) {
        verify(Session.openProject(Qt.resolvedUrl(examples + project + "/project")), Session.lastError);
        tryVerify(() => !Session.project.calculating, 60000);
    }
    function cleanup() {
        Session.closeProject();
    }

    function test_save_and_load() {
        open("pd-neut-cwl_lbco-hrpt");
        const experiment = Session.project.currentExperiment;
        told.clear();
        compare(experiment.instrumentExportFilters, ["FullProf (*.irf)", "GSAS-II (*.instprm)", "Edi (*.edi)"]);
        const folder = TestFiles.copyFolder(local("pd-neut-cwl_lbco-hrpt/project/structures"));
        verify(folder !== "");
        const file = folder + "/mine.edi";
        verify(experiment.exportInstrument(file), experiment.lastError);
        verify(TestFiles.readText(file).startsWith("data_instrument"));
        verify(!experiment.exportInstrument(folder + "/mine.cif"));
        verify(experiment.lastError.includes("save as .irf, .instprm or .edi"), experiment.lastError);
        verify(experiment.loadInstrumentFile(file, ""), experiment.lastError);
        compare(told.count, 0, "an instrument file of its own needs no word");
        verify(!experiment.loadInstrumentFile(folder + "/lbco.edi", ""));
        verify(experiment.lastError.includes("has no instrument to load"), experiment.lastError);
        // Combined widths of another project's experiment bring its sample's broadening along, and the load says so.
        const other = local("pd-neut-cwl_cosio-d20/project/experiments/d20.edi");
        const block = Session.project.currentExperimentIndex;
        const plan = Session.project.planInstrumentLoad(other, [block]);
        verify(!plan.error, plan.error);
        verify(Session.project.loadInstrumentBanks(other, [block], [plan.sources[0].bank]), Session.project.lastError);
        compare(told.count, 1);
        verify(told.signalArguments[0][0].startsWith("The widths in d20.edi may include its sample's broadening"));
    }
    Component {
        id: experiments

        ExperimentsGroup {}
    }
    // The file dialog of `title` among everything `holder` declares.
    function dialog(holder, title) {
        for (const each of [...(holder.data ?? holder.contentData ?? [])]) {
            const found = each.title === title && each.currentFolder !== undefined ? each : dialog(each, title);
            if (found)
                return found;
        }
        return null;
    }
    // A save beside another project's experiments would add one to it, so it does not open where the last load was.
    function test_a_save_does_not_follow_a_load() {
        open("pd-neut-cwl_lbco-hrpt");
        const loaded = Qt.resolvedUrl(examples + "pd-neut-cwl_cosio-d20/project/experiments/d20.edi");
        DialogFolders.remember("loadInstrument", loaded);
        const group = createTemporaryObject(experiments, test);
        const folder = ApplicationInfo.folderOf(loaded).toString();
        const load = dialog(group, "Load an instrument file");
        const save = dialog(group, "Save the instrument resolution");
        verify(load !== null && save !== null);
        compare(load.currentFolder.toString(), folder);
        verify(save.currentFolder.toString() !== folder, save.currentFolder.toString());
    }
    // The first save of all opens in the open project's own folder, and a project not saved yet names none.
    function test_the_first_save_opens_in_the_project() {
        const before = DialogFolders.store.value("saveInstrument", "");
        DialogFolders.store.setValue("saveInstrument", "");
        const folder = TestFiles.copyFolder(local("pd-neut-cwl_lbco-hrpt/project"));
        verify(folder !== "");
        verify(Session.openProject(TestFiles.url(folder)), Session.lastError);
        tryVerify(() => !Session.project.calculating, 60000);
        const group = createTemporaryObject(experiments, test);
        const own = DialogFolders.projectFolder().toString();
        const opened = dialog(group, "Save the instrument resolution").currentFolder.toString();
        verify(Session.createProject("unplaced", ""), Session.lastError);
        verify(Session.needsSaveAs);
        const unnamed = DialogFolders.projectFolder().toString();
        DialogFolders.store.setValue("saveInstrument", before);
        compare(own, TestFiles.url(folder).toString());
        compare(opened, own);
        compare(unnamed, "");
    }
    // The word about combined widths goes on with the experiment that took them.
    function test_the_note_goes_on() {
        const note = file => `The widths in ${file} may include its sample's broadening, which makes the size and strain broadening ` +
              "fitted with this instrument too small.";
        const folder = TestFiles.copyFolder(local("pd-neut-cwl_lbco-hrpt/project"));
        verify(folder !== "");
        verify(Session.openProject(TestFiles.url(folder)), Session.lastError);
        tryVerify(() => !Session.project.calculating, 60000);
        const load = file => {
            const block = Session.project.currentExperimentIndex;
            const plan = Session.project.planInstrumentLoad(file, [block]);
            verify(!plan.error, plan.error);
            told.clear();
            verify(Session.project.loadInstrumentBanks(file, [block], [plan.sources[0].bank]), Session.project.lastError);
            compare(told.count, 1);
            return told.signalArguments[0][0];
        };
        compare(load(local("pd-neut-cwl_cosio-d20/project/experiments/d20.edi")), note("d20.edi"));
        tryVerify(() => Session.save(), 30000, Session.lastError);
        open("pd-neut-cwl_lbco-hrpt");
        compare(load(folder + "/experiments/hrpt.edi"), note("d20.edi"));
        // Set back to combined widths it adds its own word, but not the same one twice when the files have one name.
        verify(Session.openProject(TestFiles.url(folder)), Session.lastError);
        tryVerify(() => !Session.project.calculating, 60000);
        Session.project.currentExperiment.widthModel = "combined";
        compare(Session.project.currentExperiment.widthModel, "combined", Session.project.lastError);
        tryVerify(() => Session.save(), 30000, Session.lastError);
        const other = TestFiles.copyFolder(folder + "/experiments");
        verify(other !== "");
        const combined = TestFiles.readText(folder + "/experiments/hrpt.edi");
        for (const [name, wanted] of [["hrpt.edi", note("d20.edi") + " " + note("hrpt.edi")], ["d20.edi", note("d20.edi")]]) {
            verify(TestFiles.writeText(other + "/" + name, combined));
            open("pd-neut-cwl_lbco-hrpt");
            compare(load(other + "/" + name), wanted);
        }
    }
    function test_banks_of_another_project() {
        open("pd-neut-tof_ncaf-wish");
        const blocks = Session.project.instrumentBlocks(Session.project.currentExperimentGroup);
        const plan = Session.project.planInstrumentLoad(local("pd-neut-tof_ncaf-wish-5bank_start-5/project/experiments/wish.edi"), blocks);
        verify(!plan.error, plan.error);
        compare(plan.banks.length, 5);
        verify(plan.banks.every(bank => bank.source >= 0 && !bank.unclear));
        const names = blocks.map(block => plan.sources[plan.banks.find(bank => bank.block === block).source].bank);
        compare(new Set(names).size, 5);
        verify(Session.project.loadInstrumentBanks(local("pd-neut-tof_ncaf-wish-5bank_start-5/project/experiments/wish.edi"), blocks, names),
               Session.project.lastError);
    }
}
