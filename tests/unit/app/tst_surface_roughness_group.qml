import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0
import EasyApplication.Gui.Elements as EaElements
import "ExampleProjects.js" as Examples
import "RenderedTable.js" as Render
import "UiInteraction.js" as Ui

TestCase {
    id: test
    name: "SurfaceRoughnessGroup"
    when: windowShown
    property var app

    Component {
        id: application
        Main {
            width: 1350
            height: 950
        }
    }

    function cleanup() {
        if (app) {
            app.close();
            app.destroy();
        }
        app = null;
        Session.closeProject();
    }

    // The names of the groups on both editing tabs of the Experiment page.
    function experimentGroups(id) {
        verify(Session.openExample(id), "The example opens: " + id);
        Examples.waitForOpen(test, Session, id);
        app = application.createObject(null);
        verify(app && waitForRendering(app.contentItem), "The application window renders");
        tryVerify(() => app.pagesWanted > 0 && app.pagesBuilt === app.pagesWanted, 15000, "All pages finish loading");
        Ui.click(test, Probe, app, "appBar.tab.experiment");
        let names = [];
        for (const tab of ["basic", "extras"])
            names = names.concat(Ui.groupNames(Ui.selectSidebarTab(test, Ui.page(app), tab)));
        return names;
    }

    function test_group_is_shown_where_the_correction_applies_data() {
        return [
            {tag: "xray", example: "pd-xray-cwl_ceo2-round-robin", shown: true, witness: "absorption"},
            {tag: "neutron", example: "pd-neut-cwl_lbco_simulation", shown: false, witness: "absorption"},
            {tag: "neutron-time-of-flight", example: "pd-neut-tof_diamond-dream_basic", shown: false, witness: "absorption"},
            {tag: "single-crystal", example: "sc-neut-cwl_tb2ti2o7-heidi_exclusions", shown: false, witness: "extinction"}
        ];
    }

    function test_group_is_shown_where_the_correction_applies(data) {
        const names = experimentGroups(data.example);
        verify(names.includes(data.witness), "The groups of the page are found: " + names.join(", "));
        compare(names.includes("surface_roughness"), data.shown,
                "The surface roughness group is shown for X-ray powder data at constant wavelength only");
    }

    // A group holds fields and their labels. Sentences belong to the tooltips.
    function sentences(group) {
        return Render.descendants(group).filter(item => item.visible && item.wrapMode !== undefined
                && typeof item.text === "string" && item.text.trim().split(/\s+/).length > 3).map(item => item.text);
    }

    function test_group_has_fields_and_no_free_text() {
        verify(experimentGroups("pd-xray-cwl_ceo2-round-robin").includes("surface_roughness"),
               "The X-ray example shows the group");
        Ui.expandGroup(test, Probe, app, "group.surface_roughness");
        const group = Ui.find(Ui.page(app), "group.surface_roughness", true);
        for (const model of ["suortti", "pitschke", "none"]) {
            Session.project.currentExperiment.surfaceRoughnessType = model;
            compare(Session.project.currentExperiment.surfaceRoughnessType, model, "The model is chosen: " + model);
            verify(waitForPolish(app), "The group settles after a choice");
            const names = Render.descendants(group).filter(item => item.visible).map(item => item.objectName);
            verify(names.includes("surface_roughness.type"), "The model stays selectable with " + model);
            for (const coefficient of ["a", "b"])
                compare(names.includes("surface_roughness." + model + "_" + coefficient), model !== "none",
                        "The group shows the coefficient " + coefficient + " of " + model);
            compare(sentences(group), [], "The group has no free text with " + model);
        }
    }

    function test_group_has_its_own_icon() {
        const names = experimentGroups("pd-xray-cwl_ceo2-round-robin");
        verify(names.includes("surface_roughness") && names.includes("absorption"), "Both corrections have a group");
        const icon = name => Ui.find(Ui.page(app), "group." + name, true).icon;
        verify(icon("surface_roughness"), "The surface roughness group has an icon");
        verify(icon("surface_roughness") !== icon("absorption"), "Surface roughness and absorption differ in their icons");
    }
}
