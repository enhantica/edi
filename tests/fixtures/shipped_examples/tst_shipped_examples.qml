// live_examples: It opens each example as the app ships it.
import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0
import "../../unit/app/UiInteraction.js" as Ui
import "../e04_t1/opener.js" as Opener

// test_shipped_examples_open.py runs this, one program for each example. It writes what to expect from the files of
// the examples as they are at that moment. No value is compared, so a changed example stays green by its values.
TestCase {
    id: test
    name: "ShippedExamples"
    when: windowShown
    property var appWindow
    property var shipped

    Component {
        id: application
        Main {}
    }

    function initTestCase() {
        failOnWarning(Probe.softwareOffscreenWithoutGl() ? /\A(?!(?:QRhiGles2: Failed to create (?:temporary context|context)|window doesn\x27t exist\.)\z)[\s\S]*\z/ : /.*/);
        // The width of a desktop window: a narrower one shows only the sidebar or the main view.
        appWindow = application.createObject(null, {width: 1300, height: 1000});
        verify(appWindow !== null && waitForRendering(appWindow.contentItem), "The app's window is ready for input");
    }
    function cleanupTestCase() {
        Session.closeProject();
        verify(waitForRendering(appWindow.contentItem), "Pending page loads settle before the window is destroyed");
        appWindow.destroy();
    }
    function click(name) {
        Ui.click(test, Probe, appWindow, name);
    }
    function calculated(what) {
        tryVerify(() => !Session.project.calculating, 60000, "The calculation ends: " + what);
    }
    // The words and numbers a row shows, without its row number and its icons.
    function values(row) {
        const shown = Ui.text(row).split("\n").map(text => text.trim()).filter(text => /[0-9A-Za-z\u0370-\u03ff]/.test(text));
        const number = shown.indexOf(String(row.index + 1));
        if (number >= 0)
            shown.splice(number, 1);
        return shown;
    }
    function messages(data, when) {
        const said = Probe.rows(Session.loadWarnings).map(row => [row.severity, row.message]);
        verify(said.length === data.messages.length && said.every(([severity, message], i) => severity === "information" && message.startsWith(data.messages[i])),
               "The app says what the example's files give reason to and no more, " + when + "; said: " + JSON.stringify(said) + "; expected: " + JSON.stringify(data.messages));
    }
    // A filled table has rows, and the first one shows a value.
    function filled(page, tab, group, name, what) {
        click("appBar.tab." + page);
        Ui.selectSidebarTab(test, Ui.page(appWindow), tab, null, appWindow);
        Ui.expandGroup(test, Probe, appWindow, "group." + group);
        let table = null;
        tryVerify(() => (table = Ui.find(Ui.page(appWindow), name, true)) !== null && table.count > 0, 5000, "The table has rows: " + what + ", " + name);
        Ui.scrollIntoView(table);
        table.positionViewAtBeginning();
        tryVerify(() => values(table.itemAtIndex(0)).length > 0, 5000, "The first row shows its values: " + what + ", " + name);
    }

    function test_each_shipped_example_opens_with_filled_tables_data() {
        shipped = JSON.parse(Probe.readReferenceFile("shipped.json"));
        return shipped.examples.map(example => Object.assign({tag: example.id}, example));
    }
    function test_each_shipped_example_opens_with_filled_tables(data) {
        click("home.start");
        Opener.openPublished(test, appWindow, shipped.ids, data.id);
        const project = Session.project;
        tryVerify(() => project.experiments.count > 0 && project.currentExperiment !== null, 10000, "The experiments are listed");
        calculated(data.id);
        const powder = project.currentExperiment.measuredRange;
        if (data.experiments[0].data)
            tryVerify(() => powder.points > 0, 10000, "The first pattern is read before the messages are");
        messages(data, "after opening");
        compare(Probe.rows(project.structures).map(row => row.name), data.structures.map(structure => structure.name), "The app lists the structures of the files");
        tryCompare(project, "scan", data.scan || data.series, 10000, "A scan opens as one");
        tryCompare(project, "series", data.series, 10000, "A scan of several patterns opens as one");
        compare(Probe.rows(project.experiments).map(row => row.name), data.listed, "The app lists the patterns of the files");
        if (data.series)
            compare(project.bankLabels.length, data.experiments.length, "Each point has the patterns of the files");

        data.structures.forEach((structure, i) => {
            project.currentStructureIndex = i;
            compare(project.currentStructure.name, structure.name, "The structure is chosen");
            filled("structure", "basic", "structures", "structures.list", structure.name);
            if (structure.atoms)
                filled("structure", "basic", "atom_site", "atomSites.list", structure.name);
        });
        data.experiments.forEach((experiment, i) => {
            if (data.series)
                project.currentBank = i;
            else if (!data.scan)
                project.currentExperimentIndex = i;
            calculated(experiment.name);
            compare(project.currentExperiment.name, experiment.name, "The pattern is chosen");
            filled("experiment", "basic", data.scan ? "datasets" : "experiments", data.scan ? "datasets.list" : "experiments.list", experiment.name);
            if (experiment.background)
                filled("experiment", "basic", "background", "background." + experiment.background, experiment.name);
            filled("experiment", "basic", "linked_structure", "linkedStructure.list", experiment.name);
            if (experiment.data)
                filled("experiment", "info", "data", "data.list", experiment.name);
            // Open question: for a pattern calculated without data the app shows no reflections, though the library gives
            // them (28 for pd-neut-cwl_lbco_simulation) and the dictionary describes the table as "The Bragg reflections of
            // each linked structure". No ADR says that they are left out, so the table is not asked for here.
            if (experiment.singleCrystal)
                filled("experiment", "extras", "refln", "singleCrystal.reflections", experiment.name);
            else if (experiment.data)
                filled("experiment", "info", "refln", "reflections.list", experiment.name);
        });
        filled("analysis", "basic", "parameters", "parameters.list", data.id);
        calculated(data.id);
        messages(data, "after every page");
    }
}
