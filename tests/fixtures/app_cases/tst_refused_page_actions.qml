// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import "../../unit/app/ExampleProjects.js" as FixedExamples
import QtTest

import edi.app

// A refused action of the Experiment page says why, once, in the error popup, and a refused title or check box shows the
// project's value again; a refused description stays in its field until it can be written. While a fit runs every edit is refused, so each one is asked for then.
Item {
    id: root

    width: 1400
    height: 900

    readonly property url lbco: FixedExamples.fixtureSource("pd-neut-cwl_lbco-hrpt")
    readonly property ProjectViewModel project: Session.project
    readonly property StructureViewModel structure: project ? project.currentStructure : null
    readonly property ExperimentViewModel experiment: project ? project.currentExperiment : null

    Column {
        width: 600

        ConstraintsGroup {
            id: constraints
            analysis: root.project ? root.project.analysis : null
        }
        AtomSitesGroup {
            id: atomSites
            structure: root.structure
        }
        BackgroundGroup {
            id: background
            experiment: root.experiment
        }
        ExcludedRegionsGroup {
            id: regions
            experiment: root.experiment
        }
        LinkedStructureGroup {
            id: linked
            experiment: root.experiment
            project: root.project
        }
        ExportGroup {
            id: exports
            report: root.project ? root.project.report : null
        }
    }
    DescriptionTab {
        id: description
        x: 700
        width: 600
        height: 800
        project: root.project
    }

    SignalSpy {
        id: pageRefusals
        target: Session
        signalName: "refused"
    }
    SignalSpy {
        id: projectRefusals
        target: root.project
        signalName: "refused"
    }

    TestCase {
        name: "RefusedPageActions"
        when: windowShown

        function part(group, name) {
            const found = findChild(group, name);
            verify(found !== null, name);
            return found;
        }

        function test_each_refused_action_says_why_once() {
            verify(Session.openProject(root.lbco), Session.lastError);
            tryVerify(() => !root.project.calculating, 60000);
            tryVerify(() => root.project.fit.available, 30000);
            const title = part(description, "project.title");
            const summary = part(description, "project.description");
            const typed = "A long description,\ntyped while the fit runs.";
            const written = root.project.description;
            const actions = {
                "background append": () => part(background, "background.append").clicked(),
                "background remove": () => part(background, "background.remove.0").clicked(),
                "linked structure enabled": () => root.experiment.linkedStructures.setEnabled(0, false),
                "report format": () => {
                    const box = part(exports, "report.writesPdf");
                    box.checked = !box.checked;
                    box.toggled();
                },
                "title": () => {
                    title.text = "Another title";
                    title.editingFinished();
                },
                "description": () => {
                    summary.forceActiveFocus();
                    summary.text = typed;
                    title.forceActiveFocus();
                }
            };
            root.project.fit.start();
            // Asked for before the event loop runs again, while the fit is running.
            verify(root.project.fit.running);
            const sites = root.structure.atomSites.count;
            for (const name in actions) {
                pageRefusals.clear();
                projectRefusals.clear();
                actions[name]();
                compare(pageRefusals.count + projectRefusals.count, 1, name);
                const said = pageRefusals.count === 1 ? pageRefusals.signalArguments[0][0] : projectRefusals.signalArguments[0][0];
                verify(said.indexOf("fit is running") >= 0, `${name}: ${said}`);
            }
            // A new constraint or region is a waiting row: it is not refused, and it is not in the project.
            const texts = () => [root.experiment.text.inputText, root.project.analysis.text.text];
            const before = texts();
            for (const [group, name, model] of [[constraints, "constraints", root.project.analysis.constraints], [regions, "excludedRegions", root.experiment.excludedRegions]]) {
                pageRefusals.clear();
                projectRefusals.clear();
                const held = model.count;
                part(group, name + ".append").clicked();
                compare(model.count, held + 1, "Add makes a waiting row in " + name);
                compare(pageRefusals.count + projectRefusals.count, 0, "A waiting row is not refused in " + name);
                compare(texts(), before, "The project has no new row in " + name);
                verify(model.dropRow(held), "The waiting row can be taken away from " + name);
            }
            compare(root.structure.atomSites.count, sites);
            compare(title.text, root.project.title, "a refused title shows the project's again");
            compare(part(exports, "report.writesPdf").checked, root.project.report.writesPdf);
            compare(root.project.description, written);
            compare(summary.text, typed, "a refused description stays in its field");
            tryVerify(() => !root.project.fit.running, 120000);
            // An action that is taken says nothing.
            pageRefusals.clear();
            projectRefusals.clear();
            compare(summary.text, typed, "the end of the fit keeps it too");
            summary.forceActiveFocus();
            title.forceActiveFocus();
            compare(root.project.description, typed, "written when the field is left again");
            compare(summary.text, typed);
            tryVerify(() => part(atomSites, "atomSites.append").enabled, 10000);
            part(atomSites, "atomSites.append").clicked();
            compare(root.structure.atomSites.count, sites + 1);
            // The row's button goes with its row, so its handler must not stumble over that.
            failOnWarning(/TypeError|ReferenceError/);
            tryVerify(() => findChild(atomSites, `atomSite.remove.${sites}`) !== null, 5000);
            part(atomSites, `atomSite.remove.${sites}`).clicked();
            tryCompare(root.structure.atomSites, "count", sites);
            wait(100);
            compare(pageRefusals.count + projectRefusals.count, 0);
        }

        // The cell of a background point's name shows the reason itself.
        function test_the_name_of_a_background_point_says_why() {
            verify(Session.openProject(root.lbco), Session.lastError);
            tryVerify(() => !root.project.calculating, 60000);
            tryVerify(() => root.project.fit.available, 30000);
            const name = part(background, "background.id.0");
            const held = root.experiment.background.text(0, "id");
            name.forceActiveFocus();
            name.selectAll();
            keyClick("x");
            compare(name.text, "x");
            // Before the event loop runs again, while the fit is running.
            root.project.fit.start();
            verify(root.project.fit.running);
            name.commit();
            verify(name.refusal.indexOf("fit is running") >= 0, `the reason: "${name.refusal}"`);
            compare(root.experiment.background.text(0, "id"), held);
            tryVerify(() => !root.project.fit.running, 120000);
            // A name that is taken shows no reason.
            name.forceActiveFocus();
            name.selectAll();
            keyClick("x");
            keyClick(Qt.Key_Return);
            compare(root.experiment.background.text(0, "id"), "x");
            compare(name.refusal, "");
        }
    }
}
