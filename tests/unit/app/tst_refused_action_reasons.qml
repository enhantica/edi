// SPDX-License-Identifier: BSD-3-Clause
import "../../fixtures/projects/ExampleRoots.js" as ExampleRoots
import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import "UiInteraction.js" as Ui

// Every edit the project refuses says why, in the window all refused edits share or at the field that was typed in. Each
// row makes one edit as a user does. The refusal is the project's own: it takes no edit while a fit runs, and the fit is
// held at its start. The other refusals need no fit: the engine refuses the value (crysta,
// geom_bond_rule_refusal), or the page itself does.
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
    readonly property string scan: ExampleRoots.fixed("pd-neut-cwl_cosio-d20_scan-3f/project")
    readonly property string powder: ExampleRoots.fixed("pd-neut-cwl_lbco-hrpt/project")
    readonly property string magnetic: ExampleRoots.fixed("pd-neut-cwl_nio-d20_synthetic/project")
    readonly property string isotopes: ExampleRoots.fixed("pd-neut-cwl_lab6-11b-echidna_basic/project")
    readonly property string phases: ExampleRoots.fixed("pd-neut-cwl_yalo3-al2o3-spodi/project")
    readonly property string textured: ExampleRoots.fixed("pd-neut-cwl_lbco-hrpt_start-2/project")
    readonly property string crystal: ExampleRoots.fixed("sc-neut-cwl_tb2ti2o7-heidi_exclusions/project")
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
        if (state() !== untouched || warning(used) !== "")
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
        tryVerify(() => project.readyForEdit() && !project.calculating && (data.calculated || project.fit.available), 30000, "The example is ready to fit");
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
        // A table wider than the sidebar is scrolled to its last columns.
        if (data.wide) {
            tryVerify(() => (control(data.wide)?.count ?? 0) > 0, 5000, "The page has the table " + data.wide);
            const table = control(data.wide);
            tryVerify(() => {
                table.contentX = table.originX + Math.max(0, table.contentWidth - table.width);
                return control(data.control) !== null;
            }, 5000, "The table shows its last columns");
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
        else if (data.wide) {
            // A list passes a press on after a moment, which a click without any length is over by then.
            const point = Ui.clickPoint(item);
            mousePress(item, point.x, point.y);
            wait(60);
            mouseRelease(item, point.x, point.y);
        } else
            press(item);
    }
    // A field that is marked shows its refusal, a selector also why a ruled-out option was not taken.
    function warning(field) {
        const shown = field?.toolTipWarning ?? "";
        return shown !== "" ? shown : field?.warned === true ? field.refusal ?? "" : "";
    }
    // What the user reads: the window, or the warning of the field itself.
    function said(data) {
        const field = control(data.control);
        const read = windows().filter(dialog => dialog.visible).map(dialog => dialog.message);
        return read.length === 0 && warning(field) !== "" ? [warning(field)] : read;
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
        const experiment = (tag, example, tab, group, name, how = {}) => Object.assign({
                tag: "experiment: " + tag,
                example: example,
                page: AppState.Page.Experiment,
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
            analysis("parameter of an alias", powder, "alias", "alias.parameter.0", {find: "lbco.cell.length_a"}),
            analysis("remove an alias", powder, "alias", "alias.remove.0"),
            analysis("duplicate a constraint", powder, "constraint", "constraints.duplicate"),
            analysis("remove a constraint", powder, "constraint", "constraint.remove.0"),
            analysis("save the patterns of a scan", scan, "sequential_fit", "sequentialFit.savePatterns.box"),
            analysis("reverse order of a scan", scan, "sequential_fit", "sequentialFit.reverse.box"),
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
            experiment("add a background point", powder, "basic", "background", "background.append"),
            experiment("remove a background point", powder, "basic", "background", "background.remove.0"),
            experiment("name of a background point", powder, "basic", "background", "background.id.0", {text: "first"}),
            experiment("position of a background point", powder, "basic", "background", "background.position.0", {text: "11"}),
            experiment("add a background term", isotopes, "basic", "background", "background.appendTerm"),
            experiment("remove a background term", isotopes, "basic", "background", "background.removeTerm.0"),
            experiment("name of a background term", isotopes, "basic", "background", "background.termId.0", {text: "first"}),
            experiment("order of a background term", isotopes, "basic", "background", "background.order.0", {text: "9"}),
            experiment("remove an excluded region", powder, "basic", "excluded_region", "excludedRegion.remove.0"),
            experiment("axis of an excluded region", crystal, "basic", "excluded_region", "excludedRegion.axis.0", {pick: true}),
            experiment("add a linked structure", phases, "basic", "linked_structure", "linkedStructure.append", {first: "linkedStructure.remove.1"}),
            experiment("remove a linked structure", phases, "basic", "linked_structure", "linkedStructure.remove.0"),
            experiment("switch a linked structure off", phases, "basic", "linked_structure", "linkedStructure.enabled.0"),
            experiment("one linked structure alone", phases, "basic", "linked_structure", "linkedStructure.solo.0"),
            experiment("another linked structure", phases, "basic", "linked_structure", "linkedStructure.structureId.0", {first: "linkedStructure.remove.1", pick: true}),
            experiment("mode of magnetic reflections", magnetic, "extras", "magnetic_reflections", "magneticReflections.mode.0", {pick: true}),
            experiment("add a preferred orientation", powder, "extras", "preferred_orientation", "preferredOrientation.append"),
            experiment("remove a preferred orientation", textured, "extras", "preferred_orientation", "preferredOrientation.remove.0"),
            experiment("axis of a preferred orientation", textured, "extras", "preferred_orientation", "preferredOrientation.indexH.0", {text: "1"}),
            experiment("structure of a preferred orientation", phases, "extras", "preferred_orientation", "preferredOrientation.structureId.0", {first: "preferredOrientation.append", pick: true}),
            experiment("exclude a reflection", crystal, "extras", "refln", "singleCrystal.reflections.fitUse.1", {wide: "singleCrystal.reflections"}),
            described("name", "project.name", {text: "renamed"}),
            described("title", "project.title", {text: "Another title"}),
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
    function startHeldFit() {
        verify(SettingsProof.holdWorker(project), "The fit waits at its start");
        project.fit.start();
        verify(project.fit.running, "The fit runs");
    }
    function check(data) {
        show(data);
        if (!data.engine)
            startHeldFit();
        // An older refusal must not stand in for this one's reason.
        project.forgetLastError();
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

    function test_experiment_data() {
        return rows("experiment");
    }
    function test_experiment(data) {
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

    function closeWindows() {
        windows().forEach(dialog => dialog.close());
        tryVerify(() => windows().every(dialog => !dialog.visible), 5000, "The window with the reason closes");
    }
    // An older refusal of another edit, which no later one may show as its own.
    function refuseAnother() {
        const older = "min_distance 9 is above its max_distance";
        const rule = rows("structure").find(row => row.engine);
        show(rule);
        type(control(rule.control), rule.text, Qt.Key_Return);
        tryVerify(() => said(rule).join("|").includes(older), 2000, "The older edit is refused");
        closeWindows();
        return older;
    }
    function hasOwnReason(data, older) {
        tryVerify(() => said(data).length > 0, 2000, "The reason is shown");
        compare(said(data).length, 1, "The user reads one reason");
        verify(!said(data)[0].includes(older), "The reason is not that of an older edit");
    }

    // A row of the regions takes text at any time and is refused when it is applied: it is red, with the reason below the
    // table and in no window. Add makes such a row, so it is not refused.
    function test_region_typed_during_a_fit() {
        const data = {example: powder, page: AppState.Page.Experiment, tab: "basic", group: "group.excluded_region", control: "excludedRegion.start.0"};
        show(data);
        startHeldFit();
        opened = "";
        untouched = state();
        const table = control("excludedRegions.list");
        const count = table.count;
        press(control("excludedRegions.append"));
        tryCompare(table, "count", count + 1, 2000, "Add makes a waiting row");
        SettingsProof.key(table, Qt.Key_Escape);
        tryCompare(table, "count", count, 2000, "Escape takes it away again");
        type(control(data.control), "1", Qt.Key_Return);
        tryVerify(() => control("excludedRegions.problem") !== null, 2000, "The reason is shown below the table");
        compare(control("excludedRegions.problem").text, "Not applied: " + reason + ".", "The user reads the project's own reason");
        verify(table.itemAtIndex(0).refused, "The row is marked");
        compare(Number(control(data.control).text), 1, "The row keeps the typed start");
        compare(windows().filter(dialog => dialog.visible).length, 0, "The reason is given once, with no window");
        compare(state(), untouched, "The refused row leaves the project as it was");
        verify(project.fit.running, "The fit still runs after the edit");
    }

    // A constraint too: it may ask first, whether the parameter shall lose its free state.
    function test_constraint_typed_during_a_fit() {
        const data = {example: powder, page: AppState.Page.Analysis, tab: "extras", group: "group.constraint", control: "constraints.append"};
        const question = () => Ui.find(Ui.windowRoot(app), "entry.question.ok");
        show(data);
        startHeldFit();
        opened = "";
        untouched = state();
        const table = control("constraints.list");
        const count = table.count;
        press(control(data.control));
        tryCompare(table, "count", count + 1, 2000, "Add makes a waiting row");
        compare(said(data).length, 0, "A waiting row is not refused");
        const field = control("constraint.expression." + count);
        tryCompare(field, "activeFocus", true, 2000, "The cursor is in the new row");
        SettingsProof.key(field, Qt.Key_Return);
        tryVerify(() => question() !== null || control("constraints.problem") !== null, 2000, "The row is answered when Enter leaves it");
        if (question())
            mouseClick(question());
        tryVerify(() => control("constraints.problem") !== null, 2000, "The reason is shown below the table");
        compare(control("constraints.problem").text, "Not applied: " + reason + ".", "The user reads the project's own reason");
        verify(table.itemAtIndex(count).refused, "The row is marked");
        compare(windows().filter(dialog => dialog.visible).length, 0, "The reason is given once, with no window");
        compare(state(), untouched, "The refused row leaves the project as it was");
        verify(project.fit.running, "The fit still runs after the edit");
    }

    // A long description typed while a fit runs is the user's work: it stays, and is written once the project takes edits.
    function test_description_typed_during_a_fit() {
        const typed = "First paragraph of a long description.\n\nSecond paragraph, typed while the fit runs.";
        const data = {example: powder, page: AppState.Page.Project, control: "project.description"};
        show(data);
        startHeldFit();
        opened = "";
        const before = project.description;
        untouched = state();
        const field = control(data.control);
        type(field, typed, Qt.Key_Tab);
        tryVerify(() => said(data).length > 0, 2000, "The reason is shown");
        compare(said(data).join("|"), reason, "The user reads the project's own reason, once");
        compare(field.text, typed, "The typed description stays in its field");
        compare(project.description, before, "The running fit's project is unchanged");
        compare(state(), untouched, "The refused description leaves the project as it was");
        cleanup();
        compare(field.text, typed, "The typed description is still there after the fit");
        press(field);
        tryCompare(field, "activeFocus", true, 2000, "The field takes the keys");
        SettingsProof.key(field, Qt.Key_Tab);
        tryCompare(project, "description", typed, 2000, "The project takes the description once the fit has ended");
        compare(field.text, typed, "The field shows the project's description");
        compare(windows().filter(dialog => dialog.visible).length, 0, "A description that is written gives no reason");
    }

    // The model's form factor has no limit of its own and the experiment has no pattern: Manual has no d to begin with.
    function test_manual_magnetic_reflections_with_no_d_to_start_from() {
        const older = refuseAnother();
        Session.closeProject();
        const copy = SettingsProof.copyProject(Probe.repoUrl(magnetic));
        const model = SettingsProof.text(copy, "structures/nio.edi");
        verify(model.includes("Ni Ni2+ dipole 0\n"), "The example's form factor ends in a second term of 0");
        verify(SettingsProof.write(copy, "structures/nio.edi", model.replace("Ni Ni2+ dipole 0\n", "Ni Ni2+ dipole 0.5\n")), "The second term counts");
        const pattern = SettingsProof.text(copy, "experiments/d20.edi");
        const data = pattern.indexOf("loop_\n_data.two_theta");
        verify(data > 0, "The example holds a measured pattern");
        verify(SettingsProof.write(copy, "experiments/d20.edi", pattern.slice(0, data)), "The experiment holds no pattern and no range");
        verify(Session.openProject(copy), "The changed example opens: " + Session.lastError);
        opened = "nio without a pattern";
        const row = Object.assign({}, rows("experiment").find(entry => entry.control === "magneticReflections.mode.0"), {example: opened, calculated: true});
        show(row);
        opened = "";
        untouched = state();
        const mode = control(row.control);
        const before = mode.displayText;
        pick(mode);
        hasOwnReason(row, older);
        compare(control(row.control).displayText, before, "The list shows the mode the project has");
        compare(state(), untouched, "The refused mode leaves the project as it was");
    }

    function test_distance_that_is_none_data() {
        return [
            {tag: "negative shortest bond", control: "geom.min_bond_distance_cutoff", text: "-1"},
            {tag: "unreadable shortest bond", control: "geom.min_bond_distance_cutoff", text: "1.2.3"},
            {tag: "negative tolerance", control: "geom.bond_distance_inc", text: "-1"},
            {tag: "unreadable tolerance", control: "geom.bond_distance_inc", text: "1.2.3"}
        ];
    }
    function test_distance_that_is_none(data) {
        const older = refuseAnother();
        const row = Object.assign({}, rows("structure").find(entry => entry.control === data.control), {text: data.text});
        show(row);
        opened = "";
        untouched = state();
        const field = control(row.control);
        const before = field.text;
        type(field, data.text, Qt.Key_Return);
        hasOwnReason(row, older);
        compare(control(row.control).text, before, "The field shows the held distance again");
        compare(state(), untouched, "The refused distance leaves the project as it was");
    }

    // The mouse cannot choose an option the other settings rule out; the keys reach it in the closed box.
    function test_ruled_out_option_reached_by_key() {
        const data = {example: crystal, page: AppState.Page.Experiment, tab: "basic", group: "group.extinction", control: "extinction.type"};
        show(data);
        project.currentExperiment.reflnsMerge = "laue_class";
        opened = "";
        const box = control(data.control);
        const tokens = Array.from({length: box.options.count}, (_, i) => box.options.tokenAt(i));
        const ruledOut = tokens.indexOf("larson-anisotropic");
        tryVerify(() => !box.options.isEnabled(tokens[ruledOut]) && project.readyForEdit() && !project.calculating, 30000, "Merged reflections rule out this extinction type (ADR-0095)");
        project.currentExperiment.extinctionType = tokens[ruledOut - 1];
        tryVerify(() => project.readyForEdit() && !project.calculating && box.currentIndex === ruledOut - 1, 30000, "The option before it is chosen");
        const shown = box.displayText;
        untouched = state();
        used = box;
        box.forceActiveFocus();
        SettingsProof.key(box, Qt.Key_Down);
        tryVerify(() => said(data).length > 0, 2000, "The reason is shown");
        compare(said(data).join("|"), box.optionDisabledReason, "The user reads why the option cannot be chosen, once");
        compare(box.displayText, shown, "The box shows the held option again");
        compare(state(), untouched, "The refused option leaves the project as it was");
    }

    // The evolution chart's two switches change no calculation, so a fit does not stop them (ADR-0017): they are taken, and
    // an older refusal is not shown for them.
    function test_evolution_switch_during_a_fit_data() {
        return [
            {tag: "error bars", control: "evolution.toolbar.errorBars", setting: "evolutionErrorBars"},
            {tag: "range", control: "evolution.toolbar.range", setting: "evolutionRangeWithSu"}
        ];
    }
    function test_evolution_switch_during_a_fit(data) {
        show(Object.assign({example: scan, page: AppState.Page.Analysis, main: "mainArea.tab.evolution"}, data));
        startHeldFit();
        opened = "";
        const title = project.title;
        project.title = title + ", changed";
        compare(project.title, title, "A title is refused while the fit runs");
        closeWindows();
        const before = project[data.setting];
        press(control(data.control));
        tryVerify(() => project[data.setting] === !before, 2000, "The switch is taken while the fit runs");
        compare(control(data.control).checked, !before, "The switch shows its new state");
        wait(200);
        compare(windows().filter(dialog => dialog.visible).length, 0, "A switch that is taken gives no reason");
        verify(project.fit.running, "The fit still runs after the switch");
    }

    // Peaks are marked on the pattern's own axis only.
    function test_peaks_are_not_marked_on_a_refused_axis() {
        const data = {example: powder, page: AppState.Page.Experiment, main: "mainArea.tab.pattern", tab: "tools", group: "group.k_search", control: "kSearch.mark"};
        show(data);
        opened = "";
        project.patternXAxis = "d_spacing";
        tryVerify(() => project.patternXAxis === "d_spacing" && project.readyForEdit() && !project.calculating, 30000, "The pattern is shown along d");
        startHeldFit();
        press(control(data.control));
        tryVerify(() => said(data).length > 0, 2000, "The reason is shown");
        compare(said(data).join("|"), reason, "The user reads the project's own reason, once");
        compare(project.patternXAxis, "d_spacing", "The pattern stays along d");
        verify(!project.kSearch.active, "No peak can be marked while d is shown");
        compare(control(data.control).checked, false, "The button does not say that peaks are marked");
    }
}
