// live_examples: This case checks the checkout and packaged collection locations.
// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import "../../unit/app/ExampleProjects.js" as Examples
import "../../unit/app/MeasuredLoad.js" as MeasuredLoad

TestCase {
    id: test
    name: "SeriesNamesAndExamples"
    when: windowShown

    function cleanup() {
        Session.closeProject();
    }

    function exampleLocations() {
        const source = Probe.rows(Session.onlineSources).find(row => row.id === "easydiffraction");
        verify(source !== undefined && source.builtin && source.enabled,
               "The ordinary built-in EasyDiffraction source is available");
        return source.url.split(", ");
    }

    function test_local_examples() {
        const collection = JSON.parse(Probe.readReferenceFile("collection.json"));
        compare(exampleLocations(), [collection],
                "A checkout build serves its own Examples without an online replacement");
        verify(Examples.openPublished(test, Session, "pd-neut-tof_ncaf-wish"), "The default Examples path opens WISH");
        tryVerify(() => Session.project !== null && Session.project.experiments.count > 0,
                  15000, "The local WISH archive finishes opening: " + Session.lastError);
        const project = Session.project;
        compare(project.experimentGroups.count, 1, "The local WISH example has one experiment");
        compare(project.datasets.count, 1, "The local WISH experiment has one banked dataset");
        compare(Array.from(project.bankLabels),
                ["wish_5_6", "wish_4_7", "wish_3_8", "wish_2_9", "wish_1_10"],
                "The default local example exposes all five WISH banks from highest to lowest angle");
    }

    function test_released_examples() {
        compare(exampleLocations().slice(0, 2),
                ["https://raw.githubusercontent.com/enhantica/edi-data/main",
                 "https://data.easydiffraction.org"],
                "Packaged builds still consult the published collection and its mirror");
    }

    function test_dotted_files_make_a_saveable_joint_series() {
        const source = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/table_display"));
        const files = [];
        for (const point of ["01", "02"]) {
            for (const bank of [1, 2]) {
                const name = "run" + point + ".bank" + bank + ".xye";
                const offset = Number(point) + bank;
                const text = [20, 40, 60, 80].map(x => x + " " + (x + offset) + " 1").join("\n") + "\n";
                verify(SettingsProof.write(source, name, text), "The series has authored raw data for " + name);
                files.push(SettingsProof.childUrl(source, name));
            }
        }
        verify(Session.openProject(source), "The single measured template opens for loading the series");
        const project = Session.project;
        MeasuredLoad.run(test, null, project, () => {
            verify(project.loadSeriesOfJointFits(project.currentExperiment, files, true),
                   "The four data files enter the ordinary series of joint fits loader");
        });
        // Before: grouping selected Joint. After: Analysis starts in Single and saves that mode.
        compare(project.analysis.fittingMode, "single", "Grouping files into scans leaves Analysis in Single");
        const names = Probe.rows(project.experiments).map(row => row.name);
        compare(names.length, 2, "Two independent point files per bank yield two experiments");
        verify(names.every(name => name.length > 0 && !name.includes(".")) && names[0] !== names[1],
               "The generated experiment names are distinct and saveable: " + names);
        verify(Session.save(), "The real project save accepts the generated series names: " + Session.lastError);
        Session.closeProject();
        verify(Session.openProject(source), "The saved series reopens from its normal project files");
        compare(Probe.rows(Session.project.experiments).map(row => row.name).sort(), names.sort(),
                "The reopened series retains both generated experiment names");
        compare(Session.project.analysis.fittingMode, "single", "Save and reopen retain Single mode for the grouped scans");
        const analysis = SettingsProof.text(source, "analysis/analysis.edi");
        verify(analysis.includes("run*.bank1.xye") && analysis.includes("run*.bank2.xye"),
               "Saving the experiment names keeps the original file patterns for both banks");
    }
}
