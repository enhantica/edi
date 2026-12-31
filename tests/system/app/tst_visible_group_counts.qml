// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import "../../unit/app/ExampleProjects.js" as FixedExamples
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import "../../unit/app/UiInteraction.js" as Ui

TestCase {
    id: test
    name: "VisibleGroupCounts"
    when: windowShown
    property var app

    Component {
        id: application
        Main { width: 1440; height: 900; visible: true }
    }

    function cleanup() {
        Session.closeProject();
        if (app) {
            app.close();
            app.destroy();
        }
    }

    function page(name, tab) {
        Ui.click(test, Probe, app, "appBar.tab." + name);
        Ui.waitForWorkflowPage(test, app);
        return Ui.selectSidebarTab(test, Ui.page(app), tab);
    }

    function changeLink(enabled) {
        const experiment = page("experiment", "basic");
        Ui.expandGroup(test, Probe, app, "group.linked_structure");
        const cell = Ui.find(experiment, "linkedStructure.structureId.0", true);
        verify(cell !== null, "The original LBCO link remains in the link table");
        const toggle = Ui.find(experiment, "linkedStructure.enabled.0", true);
        verify(toggle !== null && toggle.on !== enabled, "The checkbox starts in the opposite link state");
        Ui.click(test, Probe, app, toggle.objectName);
        tryCompare(toggle, "on", enabled, 2500, "The link's actual checkbox changes the active structure state");
    }

    function checkGroup(spec, expectedRows) {
        const pane = page("analysis", spec.tab);
        let group = null;
        tryVerify(() => (group = Ui.find(pane, "group." + spec.category, true)) !== null, 2000,
            "The full counted group stays visible in the selected tab: " + spec.category);
        Ui.expandGroup(test, Probe, app, group.objectName);
        const table = Ui.find(group, spec.table, true);
        verify(table !== null, "The counted group contains its actual visible table: " + spec.table);
        tryCompare(table, "count", expectedRows.length, 2000, "The visible table has the authored row count: " + spec.category);
        compare(Probe.rows(table.sourceModel).map(row => row.id).sort(), expectedRows,
                "The visible table contains the exact rows owned by active structures: " + spec.category);
        const title = group.title;
        const name = spec.title ?? title.replace(/\s*\([^)]*\)$/, "");
        const expected = expectedRows.length === 0 ? name : name + " (" + expectedRows.length + ")";
        return title === expected ? [] : [[spec.category, title, expected]];
    }

    function test_titles_follow_rows_hidden_by_the_structure_link_data() {
        return [{tag: "no-remaining-rows", remaining: false}, {tag: "some-remaining-rows", remaining: true}];
    }

    function test_titles_follow_rows_hidden_by_the_structure_link(data) {
        const source = FixedExamples.fixtureSource("pd-neut-cwl_lbco-hrpt");
        const location = SettingsProof.copyProject(source);
        const relative = "analysis/analysis.edi";
        const original = SettingsProof.text(location, relative);
        verify(original.includes("biso_La lbco.") && original.includes("biso_Ba lbco."),
               "The owner's measured example supplies both aliases of the LBCO structure");
        let analysis = original;
        if (data.remaining) {
            analysis = analysis.replace("biso_Ba lbco.atom_site.Ba.adp_iso\n",
                "biso_Ba lbco.atom_site.Ba.adp_iso\nbackground_first hrpt.background.1.intensity\n" +
                "background_second hrpt.background.2.intensity\n");
            analysis += '\nbackground_second "background_second = background_first"\n';
        }
        analysis += "\n_fit_result.result_kind deterministic\n_fit_result.success true\n"
                    + "\nloop_\n_fit_parameter.id\n_fit_parameter.start_value\n_fit_parameter.start_uncertainty\n" +
                    "lbco.cell.length_a 3.89 0.001\n";
        if (data.remaining)
            analysis += "hrpt.background.1.intensity 160 1\n";
        verify(SettingsProof.write(location, relative, analysis), "The project receives the authored fit-start state");
        verify(Session.openProject(location), "The owner's ordinary project opens with its authored rows");
        app = application.createObject(null);
        verify(app !== null, "The row count check uses the production window");
        app.width = 1440;
        app.height = 900;
        tryCompare(AppSizes, "appWidth", 1440, 5000,
            "The release actor reaches its declared desktop width after restoring window settings");
        tryVerify(() => app.pagesBuilt > 0 && app.pagesBuilt === app.pagesWanted, 10000,
                  "The sidebar pages are ready for their table and header checks");

        const counts = [
            {category: "alias", table: "aliases.list", tab: "extras", title: "Aliases",
             rows: ["biso_Ba", "biso_La"], remaining: ["background_first", "background_second"]},
            {category: "constraint", table: "constraints.list", tab: "extras", title: "Constraints",
             rows: ["biso_Ba"], remaining: ["background_second"]},
            {category: "fit_parameter", table: "fitStart.list", tab: "info",
             rows: ["lbco.cell.length_a"], remaining: ["hrpt.background.1.intensity"]}
        ];
        const failures = [];
        let first = true;
        for (const enabled of [true, false, true]) {
            if (!first)
                changeLink(enabled);
            first = false;
            for (const spec of counts) {
                const active = data.remaining ? spec.remaining : [];
                const wanted = enabled ? active.concat(spec.rows).sort() : active;
                failures.push(...checkGroup(spec, wanted));
            }
        }
        compare(failures, [], "Group titles show the visible rows before, during and after disabling LBCO");
    }
}
