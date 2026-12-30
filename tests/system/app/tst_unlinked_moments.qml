// SPDX-License-Identifier: BSD-3-Clause
import "../../fixtures/projects/ExampleRoots.js" as ExampleRoots
import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import "../../unit/app/SaveOutcome.js" as SaveOutcome

TestCase {
    id: test
    name: "UnlinkedMoments"
    when: windowShown

    Component { id: window; Main { width: 1440; height: 900; visible: true } }
    Component { id: parameters; ParametersGroup { width: 950; height: 550 } }
    Component { id: moments; AtomSiteMomentGroup { width: 650; height: 350 } }
    property var graph: null
    property string refusal: ""
    property var project: Session.project
    Connections {
        target: test.project
        function onMagneticGroupsFound(graph) { test.graph = graph; }
        function onMagneticGroupsRefused(message) { test.refusal = message; }
    }

    function links() { return project.currentExperiment.linkedStructures; }
    function linkRows() { return Probe.rows(links()).map(row => [row.structureId, row.enabled]); }
    function structureRows() {
        return Probe.rows(project.structures).map(row => [row.name,
                    Probe.rows(row.structure.atomSiteMoments).filter(moment => moment.ion !== "none").length]);
    }
    function exportedMoments(location, names) {
        return names.map(name => [name, SettingsProof.fileObservation(location, "structures/" + name + ".edi").exists,
                    SettingsProof.fileObservation(location, "structures/" + name + ".edi").exists &&
                    /_atom_site_moment\./.test(SettingsProof.text(location, "structures/" + name + ".edi"))]);
    }
    function snapshot(tag, table, status) {
        const rows = Probe.rows(table.sourceModel);
        const blocks = {};
        for (const row of rows) {
            if (!(row.blockName in blocks)) blocks[row.blockName] = [0, 0, 0];
            blocks[row.blockName][0]++;
            if (row.free) blocks[row.blockName][1]++;
            if (row.category === "atom_site_moment") blocks[row.blockName][2]++;
        }
        console.log("MOMENTS_PHASE", tag, JSON.stringify({structures: structureRows(), links: linkRows(),
                    selected: project.currentStructure.name, rows: rows.length, blocks: blocks,
                    free: project.parameters.freeCount, status: status.valueText}));
    }
    function settled() {
        tryVerify(() => !project.calculating && Probe.datasetReady(project), 15000,
                  "The measured CoSiO bank finishes calculating");
    }
    function samplePattern() {
        return JSON.stringify(Probe.rows(project.currentExperiment.pattern)
                      .filter((_, index) => index % 20 === 0).map(row => row.intensityCalc));
    }
    function test_unlink_and_delete() {
        const input = ExampleRoots.fixedUrl("pd-neut-cwl_cosio-d20_start-1/project");
        const location = SettingsProof.copyProject(input);
        verify(Session.openProject(location), "The measured CoSiO example opens: " + Session.lastError);
        Preferences.showFitResults = false;
        const app = createTemporaryObject(window, null);
        verify(app !== null, "The actual application window supplies the status bar");
        app.update();
        const view = createTemporaryObject(parameters, app.contentItem, {project: project});
        verify(view && waitForPolish(view), "The production Analysis parameter table lays out");
        const table = findChild(view, "parameters.list");
        const status = findChild(app, "statusBar.parameters");
        verify(table && status, "The production table and status bar publish counts");
        settled();

        const sites = project.magneticSites(0).filter(site => site.magnetic).map(site => site.id);
        console.log("MOMENTS_SITES", JSON.stringify(sites));
        verify(sites.length > 0, "The CoSiO parent has magnetic sites");
        const request = project.findMagneticGroups(0, ["0,0,0"], sites, false, 0, -1, false);
        tryVerify(() => graph?.graphId === request || refusal !== "", 15000,
                  "The production search settles for k = (0,0,0)");
        verify(graph?.graphId === request, "The production magnetic search succeeds: " + refusal);
        const nodes = graph.nodes.map((node, i) => [i, node.bns, node.row, node.momentAllowed]);
        const allowed = nodes.filter(node => node[1] !== "" && node[3]);
        const maximal = allowed.filter(node => node[2] <= 1);
        const picked = maximal.length === 8 || allowed.length !== 8 ? maximal : allowed;
        console.log("MOMENTS_GRAPH", JSON.stringify({nodes: nodes, picked: picked}));
        verify(picked.length > 1, "The graph offers alternate magnetic structures");
        verify(project.addMagneticCandidates(request, picked.map(node => node[0]), true, true),
               "The same add operation as the popup publishes the offered candidates: " + project.lastError);
        const active = linkRows().find(row => row[1])[0];
        const names = structureRows().map(row => row[0]);
        compare(names.length, picked.length + 1, "Every selected group adds one structure beside its parent");
        const unlinked = names.filter(name => name !== "cosio" && name !== active);
        const witness = unlinked[0];
        const witnessIndex = () => linkRows().findIndex(row => row[0] === witness);
        links().setEnabled(witnessIndex(), true);
        const free = Probe.rows(table.sourceModel).find(row => row.blockName === witness && row.parameter.fittable && !row.free);
        verify(free !== undefined, "An alternate active phase exposes a parameter that can be marked free");
        verify(project.setParametersFree([free.parameter], true), "Marking the alternate phase parameter free succeeds");
        links().setEnabled(witnessIndex(), false);
        settled();
        snapshot("disabled", table, status);
        const pattern = samplePattern();
        verify(JSON.parse(pattern).some(Number.isFinite), "The sample contains calculated intensities");
        unlinked.forEach(name => links().remove(linkRows().findIndex(row => row[0] === name)));
        settled();
        snapshot("unlinked", table, status);
        console.log("MOMENTS_PATTERN", pattern === samplePattern());
        verify(linkRows().length === 2, "Only the disabled parent and enabled magnetic phase remain linked");

        project.currentStructureIndex = project.structureIndex(witness);
        const momentPanel = createTemporaryObject(moments, app.contentItem, {structure: project.currentStructure, options: project.structureViewOptions});
        verify(momentPanel && waitForPolish(momentPanel), "The production Magnetic moments table lays out");
        const momentTable = findChild(momentPanel, "atomSiteMoments.list");
        verify(momentTable, "The selected structure supplies the table's actual model");
        console.log("MOMENTS_TABLE", witness, momentTable.count,
                    JSON.stringify(Probe.rows(momentTable.sourceModel).filter(moment => moment.ion !== "none").map(moment => moment.label)));
        project.currentStructureIndex = project.structureIndex(active);
        momentPanel.structure = project.currentStructure;
        console.log("MOMENTS_TABLE", active, momentTable.count,
                    JSON.stringify(Probe.rows(momentTable.sourceModel).filter(moment => moment.ion !== "none").map(moment => moment.label)));
        project.undo();
        snapshot("undo", table, status);
        const redo = findChild(app, "appBar.button.redo");
        console.log("MOMENTS_REDO", redo?.visible, redo?.enabled);
        const restored = linkRows().findIndex(row => row[0] !== "cosio" && row[0] !== active);
        if (restored >= 0) links().remove(restored);
        snapshot("remove_again", table, status);
        settled();

        const advertised = /\((\d+) free,/.exec(status.valueText);
        verify(advertised !== null, "The real status bar identifies how many parameters are free in this fit");
        project.analysis.maxIterations = 10;
        const fit = project.fit;
        verify(fit.available, "The remaining active structure admits a measured fit: " + fit.unavailableReason);
        fit.start();
        verify(fit.running, "The measured fit reaches the real worker");
        tryVerify(() => !fit.running && fit.outcome !== "", 45000, "The measured fit publishes a terminal outcome");
        const fitted = Probe.rows(project.analysis.fitStart).map(row => row.id);
        console.log("MOMENTS_FIT", JSON.stringify({outcome: fit.outcome, ids: fitted,
                    results: Probe.rows(fit.results).map(row => [row.metric, row.value])}));
        verify(fitted.length > 0, "The real fit publishes the actual optimized parameter names");
        let saved = false;
        tryVerify(() => {
            saved = Session.save();
            return saved || !Session.lastError.includes("while a fit is being finished");
        }, 5000, "The fit releases its save embargo once its results are written");
        verify(saved, "The project accepts save after unlink and fit: " + Session.lastError);
        console.log("MOMENTS_DISK_UNLINK", JSON.stringify(exportedMoments(location, names)));
        momentPanel.destroy();
        view.destroy();
        Session.closeProject();
        verify(Session.openProject(location), "The saved project reopens: " + Session.lastError);
        console.log("MOMENTS_REOPEN", JSON.stringify({structures: structureRows(), links: linkRows()}));
        for (const name of unlinked)
            project.removeStructure(project.structureIndex(name));
        console.log("MOMENTS_DELETE", JSON.stringify({structures: structureRows(), links: linkRows()}));
        SaveOutcome.verifySave(this, Session, () => Session.save(),
                               "The actually deleted structures come out of the saved project");
        console.log("MOMENTS_DISK_DELETE", JSON.stringify(exportedMoments(location, names)));
        Session.closeProject();
        verify(Session.openProject(location), "The project reopens after deleting the alternate structures: " + Session.lastError);
        const reopened = structureRows();
        console.log("MOMENTS_REOPEN_DELETE", JSON.stringify({structures: reopened, links: linkRows()}));
        compare(reopened, [["cosio", 0], [active, 2]],
                "Deleting the alternate structures removes their moments from the reopened project");
        verify(fitted.every(id => unlinked.every(name => !id.split(".").includes(name))),
               "The released fit records no parameter from an unlinked structure");
        compare(Number(advertised[1]), fitted.length,
                "ADR-0053: the status bar counts only free parameters used by the actual fit");
    }
}
