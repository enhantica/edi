// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import "UiInteraction.js" as Ui

// Every edit the project refuses says why, in the window all refused edits share or at the field that was typed in. Each
// row makes one edit as a user does. The refusal is the project's own: it takes no edit while a fit runs, and the fit is
// held at its start. One row needs no fit: the engine refuses its value (crysta, geom_bond_rule_refusal).
TestCase {
    id: test
    name: "RefusedActionReasons"
    when: windowShown

    property var app: null
    // The example the open project is a copy of: a refused edit changes nothing, so rows of one example share it.
    property string opened: ""
    // The project's state just before the refused edit.
    property string untouched: ""
    // The control of the row.
    property var used: null
    readonly property var project: Session.project
    readonly property string reason: "The project cannot be edited while a fit is running"
    readonly property string scan: "docs/user/cli/pd-neut-cwl_cosio-d20_scan-3f/project"
    readonly property string powder: "docs/user/cli/pd-neut-cwl_lbco-hrpt/project"
    readonly property string magnetic: "docs/user/cli/pd-neut-cwl_nio-d20_synthetic/project"
    readonly property string isotopes: "docs/user/cli/pd-neut-cwl_lab6-11b-echidna_basic/project"
    // Saved with the correlations of its fit.
    readonly property string fitted: "tests/fixtures/report_context/joint"

    Component {
        id: application
        Main {}
    }

    function initTestCase() {
        RunLog.dismissCrash();
        app = application.createObject(null, {
            width: 1500,
            height: 1000
        });
        verify(app !== null, "The main window loads");
        app.visible = true;
        app.requestActivate();
        tryVerify(() => app.active, 5000, "The main window takes the keys");
    }
    function cleanupTestCase() {
        Session.closeProject();
        app?.destroy();
    }
    function windows() {
        return ["change.error", "refusal.dialog"].map(name => findChild(app, name));
    }
    // Changes with every edit made.
    function state() {
        return project ? JSON.stringify([project.modified, project.undoLabel]) : "";
    }
    function cleanup() {
        windows().forEach(dialog => dialog.close());
        // A field that keeps its warning shows it over the fields below, where the next row presses.
        if (state() !== untouched || warns(used))
            opened = "";
        used = null;
        const running = project?.fit?.running ?? false;
        if (running)
            project.fit.cancel();
        SettingsProof.releaseWorker();
        tryVerify(() => !project?.fit?.running, 20000, "The held fit ends");
        // The stopped fit shows its results after a moment.
        const results = findChild(app, "fit.results");
        if (running)
            tryCompare(results, "opened", true, 5000, "The stopped fit shows its results");
        results.close();
        const all = windows().concat(results);
        tryVerify(() => all.every(dialog => !dialog.visible) && !AppState.fitResultsOpen, 5000, "The windows close");
    }

    function control(name) {
        return Ui.find(Ui.page(app), name, true);
    }
    function show(data) {
        if (opened !== data.example) {
            Session.closeProject();
            const copy = SettingsProof.copyProject(Probe.repoUrl(data.example));
            verify(Session.openProject(copy), "The example opens");
            opened = data.example;
        }
        tryVerify(() => project.readyForEdit() && !project.calculating && project.fit.available, 30000, "The example is ready to fit");
        AppState.open(data.page);
        tryVerify(() => Ui.preparingWorkflowTabs(app).length === 0, 15000, "The pages are made");
        tryVerify(() => !Ui.moving(Ui.page(app)), 5000, "The page is shown");
        if (data.main)
            Ui.click(test, Probe, app, data.main);
        if (data.tab)
            Ui.selectSidebarTab(test, Ui.page(app), data.tab);
        if (data.group)
            Ui.expandGroup(test, Probe, app, data.group);
        // Only a changed rule can be reset.
        if (data.first) {
            tryVerify(() => control(data.first) !== null, 5000, "The page has the control " + data.first);
            Ui.scrollIntoView(control(data.first));
            press(control(data.first));
            tryVerify(() => project.modified && project.readyForEdit() && !project.calculating && project.fit.available, 30000, "The first edit is made");
            opened = "";
        }
        tryVerify(() => control(data.control) !== null, 5000, "The page has the control " + data.control);
        Ui.scrollIntoView(control(data.control));
        tryVerify(() => {
            const found = control(data.control);
            return found.enabled && Ui.exposed(found) && !Ui.moving(Ui.page(app));
        }, 5000, "The control can be used: " + data.control);
    }
    function press(item) {
        let delay = 0;
        for (let parent = item.parent; parent; parent = parent.parent)
            if (typeof parent.pressDelay === "number")
                delay = Math.max(delay, parent.pressDelay + 1);
        const point = Ui.clickPoint(item);
        verify(point !== null, "The control lies in view");
        mouseClick(item, point.x, point.y, undefined, undefined, delay);
    }
    // A choice of the list that is not the one it shows.
    function pick(combo) {
        press(combo);
        tryCompare(combo.popup, "opened", true, 2000, "The list opens");
        const list = combo.popup.contentItem;
        let choice = null;
        for (let i = 0; i < combo.count && choice === null; ++i) {
            const item = i === combo.currentIndex ? null : list.itemAtIndex(i);
            if (item && item.enabled && item.allowed !== false)
                choice = item;
        }
        verify(choice !== null, "The list offers another choice");
        press(choice);
        tryCompare(combo.popup, "visible", false, 2000, "The choice closes the list");
    }
    // A list with a search field: its text finds one choice.
    function search(combo, text) {
        press(combo);
        tryCompare(combo.popup, "opened", true, 2000, "The list opens");
        const field = Ui.find(combo.popup.contentItem.headerItem, "comboBox.search");
        verify(field !== null, "The list has a search field");
        field.forceActiveFocus();
        verify(SettingsProof.type(field, text), "The search text is typed");
        SettingsProof.key(field, Qt.Key_Return);
        tryCompare(combo.popup, "visible", false, 2000, "The choice closes the list");
    }
    function type(field, text, last) {
        press(field);
        tryCompare(field, "activeFocus", true, 2000, "The field takes the keys");
        verify(SettingsProof.type(field, text), "The new text is typed");
        SettingsProof.key(field, last);
    }
    function act(data) {
        const item = control(data.control);
        if (data.text !== undefined)
            type(item, data.text, data.leave ? Qt.Key_Tab : Qt.Key_Return);
        else if (data.find !== undefined)
            search(item, data.find);
        else if (data.pick)
            pick(item);
        else
            press(item);
    }
    function warns(field) {
        return (field?.refusal ?? "") !== "" && (field.warned === true || field.toolTipWarning === field.refusal);
    }
    // What the user reads: the window, or the warning of the field itself.
    function said(data) {
        const field = control(data.control);
        const read = windows().filter(dialog => dialog.visible).map(dialog => dialog.message);
        return read.length === 0 && warns(field) ? [field.refusal] : read;
    }

    function rows(page) {
        const analysis = (tag, example, group, name, how = {}) => Object.assign({
                tag: "analysis: " + tag,
                example: example,
                page: AppState.Page.Analysis,
                tab: "extras",
                group: "group." + group,
                control: name
            }, how);
        const structure = (tag, example, tab, group, name, how = {}) => Object.assign({
                tag: "structure: " + tag,
                example: example,
                page: AppState.Page.Structure,
                tab: tab,
                group: "group." + group,
                control: name
            }, how);
        const charted = (tag, example, name, how) => Object.assign({
                tag: "report: " + tag,
                example: example,
                page: AppState.Page.Analysis,
                tab: "",
                group: "",
                control: name
            }, how);
        const described = (tag, name, how) => Object.assign({
                tag: "project: " + tag,
                example: powder,
                page: AppState.Page.Project,
                tab: "",
                group: "",
                control: name
            }, how);
        const report = (tag, group, name) => ({
                    tag: "report: " + tag,
                    example: powder,
                    page: AppState.Page.Report,
                    tab: "basic",
                    group: "group." + group,
                    control: name
                });
        return [
            analysis("add an extracted value", scan, "sequential_fit_extract", "sequentialExtract.append"),
            analysis("duplicate an extracted value", scan, "sequential_fit_extract", "sequentialExtract.duplicate"),
            analysis("remove an extracted value", scan, "sequential_fit_extract", "sequentialExtract.remove.0"),
            analysis("add an alias", powder, "alias", "aliases.append"),
            analysis("duplicate an alias", powder, "alias", "aliases.duplicate"),
            analysis("remove an alias", powder, "alias", "alias.remove.0"),
            analysis("duplicate a constraint", powder, "constraint", "constraints.duplicate"),
            analysis("remove a constraint", powder, "constraint", "constraint.remove.0"),
            analysis("save the patterns of a scan", scan, "sequential_fit", "sequentialFit.savePatterns.box"),
            analysis("fitting mode", scan, "fitting_mode", "fittingMode.type", {pick: true}),
            structure("space group name", powder, "basic", "space_group", "spaceGroup.nameHM", {find: "F m -3 m"}),
            structure("space group setting", scan, "basic", "space_group", "spaceGroup.coordSystemCode", {find: "cab"}),
            structure("space group number", powder, "basic", "space_group", "spaceGroup.itNumber", {text: "225"}),
            structure("add an atom site", powder, "basic", "atom_site", "atomSites.append"),
            structure("duplicate an atom site", powder, "basic", "atom_site", "atomSites.duplicate"),
            structure("remove an atom site", powder, "basic", "atom_site", "atomSite.remove.0"),
            structure("displacement type", powder, "basic", "atom_site_aniso", "atomSiteAdp.type.0", {pick: true}),
            structure("moment ion", magnetic, "basic", "atom_site_moment", "atomSiteMoment.ion.0", {pick: true}),
            structure("form factor approximation", magnetic, "extras", "magnetic_form_factor", "magneticFormFactor.approximation.0", {pick: true}),
            structure("add a scattering length", isotopes, "extras", "scattering_length", "scatteringLengths.append"),
            structure("remove a scattering length", isotopes, "extras", "scattering_length", "scatteringLength.remove.0"),
            structure("name", powder, "basic", "structures", "structures.name.0", {text: "renamed"}),
            structure("shortest bond", powder, "extras", "geom", "geom.min_bond_distance_cutoff", {text: "0.7"}),
            structure("bond tolerance", powder, "extras", "geom", "geom.bond_distance_inc", {text: "0.4"}),
            structure("shortest distance of a bond rule", powder, "extras", "geom", "geom.bondRules.minDistance.0", {text: "0.6"}),
            structure("longest distance of a bond rule", powder, "extras", "geom", "geom.bondRules.maxDistance.0", {text: "3.1"}),
            structure("switch a bond rule off", powder, "extras", "geom", "geom.bondRules.enabled.0"),
            structure("reset a bond rule", powder, "extras", "geom", "geom.bondRules.reset.0", {first: "geom.bondRules.enabled.0"}),
            structure("a bond rule the engine refuses", powder, "extras", "geom", "geom.bondRules.minDistance.0", {text: "9", engine: "min_distance 9 is above its max_distance"}),
            described("name", "project.name", {text: "renamed"}),
            described("title", "project.title", {text: "Another title"}),
            described("description", "project.description", {text: "Another description", leave: true}),
            described("authors", "project.authors", {text: "A. Author"}),
            described("rule for uncertainties", "project.suRule", {tab: "extras", group: "group.su_format", pick: true}),
            charted("axis of the pattern", powder, "chart.toolbar.xaxis", {main: "mainArea.tab.pattern", pick: true}),
            charted("correlation level", fitted, "correlations.toolbar.level.number", {main: "mainArea.tab.correlations", text: "0.5"}),
            report("write HTML", "reportExport", "report.writesHtml"),
            report("write PDF", "reportExport", "report.writesPdf"),
            report("write CIF", "reportExport", "report.writesCif"),
            report("embed the chart libraries", "reportExport", "report.embedLibraries"),
            report("contents", "reportContents", "report.contents.data")
        ].filter(row => row.tag.startsWith(page));
    }
    function check(data) {
        show(data);
        if (!data.engine) {
            verify(SettingsProof.holdWorker(project), "The fit waits at its start");
            project.fit.start();
            verify(project.fit.running, "The fit runs");
        }
        untouched = state();
        used = control(data.control);
        act(data);
        tryVerify(() => said(data).length > 0, 2000, "The reason of the refused edit is shown");
        if (data.engine) {
            compare(said(data).length, 1, "The user reads one reason");
            verify(said(data)[0].includes(data.engine), "The reason is the engine's own");
        } else {
            compare(said(data).join("|"), reason, "The user reads the project's own reason, once");
            verify(project.fit.running, "The fit still runs after the edit");
        }
        compare(state(), untouched, "The refused edit leaves the project as it was");
    }

    function test_analysis_data() {
        return rows("analysis");
    }
    function test_analysis(data) {
        check(data);
    }

    function test_structure_data() {
        return rows("structure");
    }
    function test_structure(data) {
        check(data);
    }

    function test_project_data() {
        return rows("project");
    }
    function test_project(data) {
        check(data);
    }

    function test_report_data() {
        return rows("report");
    }
    function test_report(data) {
        check(data);
    }
}
