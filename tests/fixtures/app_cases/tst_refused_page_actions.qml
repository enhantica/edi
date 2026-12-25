// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtTest

import edi.app

// A refused action of a page says why, once, in the error popup: a button, a check box, a list of choices and a title
// have no place of their own for the reason. While a fit runs every edit is refused, so each one is asked for then.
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

        AliasesGroup {
            id: aliases
            analysis: root.project ? root.project.analysis : null
            project: root.project
        }
        ConstraintsGroup {
            id: constraints
            analysis: root.project ? root.project.analysis : null
        }
        SpaceGroupGroup {
            id: spaceGroup
            structure: root.structure
        }
        AtomSitesGroup {
            id: atomSites
            structure: root.structure
        }
        ScatteringLengthsGroup {
            id: lengths
            structure: root.structure
        }
        GeomGroup {
            id: geometry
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
        StandardUncertaintiesGroup {
            id: rule
            project: root.project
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
            const minimum = part(geometry, "geom.min_bond_distance_cutoff");
            const actions = {
                "alias append": () => part(aliases, "aliases.append").clicked(),
                "constraint append": () => part(constraints, "constraints.append").clicked(),
                "space group": () => part(spaceGroup, "spaceGroup.nameHM").activated(0),
                "atom site append": () => part(atomSites, "atomSites.append").clicked(),
                "atom site remove": () => part(atomSites, "atomSite.remove.0").clicked(),
                "scattering length append": () => part(lengths, "scatteringLengths.append").clicked(),
                "bond distance": () => {
                    minimum.text = "0.7";
                    minimum.commit();
                },
                "background append": () => part(background, "background.append").clicked(),
                "background remove": () => part(background, "background.remove.0").clicked(),
                "region append": () => part(regions, "excludedRegions.append").clicked(),
                "linked structure append": () => root.experiment.linkedStructures.append(),
                "linked structure enabled": () => root.experiment.linkedStructures.setEnabled(0, false),
                "report format": () => {
                    const box = part(exports, "report.writesPdf");
                    box.checked = !box.checked;
                    box.toggled();
                },
                "uncertainty rule": () => part(rule, "project.suRule").activated(1),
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
            part(atomSites, `atomSite.remove.${sites}`).clicked();
            tryCompare(root.structure.atomSites, "count", sites);
            wait(100);
            compare(pageRefusals.count + projectRefusals.count, 0);
        }
    }
}
