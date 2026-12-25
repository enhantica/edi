// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtTest

import edi.app

// A refused action of the Experiment page says why, once, in the error popup, and a refused title or check box shows the
// project's value again. While a fit runs every edit is refused, so each one is asked for then.
Item {
    id: root

    width: 1400
    height: 900

    readonly property url lbco: Qt.resolvedUrl("../../../docs/user/cli/pd-neut-cwl_lbco-hrpt/project")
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
            const actions = {
                "constraint append": () => part(constraints, "constraints.append").clicked(),
                "background append": () => part(background, "background.append").clicked(),
                "background remove": () => part(background, "background.remove.0").clicked(),
                "region append": () => part(regions, "excludedRegions.append").clicked(),
                "linked structure enabled": () => root.experiment.linkedStructures.setEnabled(0, false),
                "report format": () => {
                    const box = part(exports, "report.writesPdf");
                    box.checked = !box.checked;
                    box.toggled();
                },
                "title": () => {
                    title.text = "Another title";
                    title.editingFinished();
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
            compare(root.structure.atomSites.count, sites);
            compare(title.text, root.project.title, "a refused title shows the project's again");
            compare(part(exports, "report.writesPdf").checked, root.project.report.writesPdf);
            tryVerify(() => !root.project.fit.running, 120000);
            // An action that is taken says nothing.
            pageRefusals.clear();
            projectRefusals.clear();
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
    }
}
