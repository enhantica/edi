// live_examples: It opens whichever example its caller names, among them those the app ships.
.pragma library
.import QtQuick as Quick
.import edi.app as Gui
.import EdiAcceptance 1.0 as Acceptance
.import ReportAcceptance 1.0 as Report
.import "../../unit/app/UiInteraction.js" as Ui

// Opens an example as a user does: the Project page, the search field, and the row of the example.
function openPublished(test, appWindow, ids, id) {
    const click = name => Ui.click(test, Acceptance.Probe, appWindow, name);
    const visibleControl = name => Ui.control(Acceptance.Probe, appWindow, name);
    click("appBar.tab.project");
    const pane = Ui.selectSidebarTab(test, Ui.page(appWindow), "basic");
    Ui.expandGroup(test, Acceptance.Probe, appWindow, "group.examples");
    let list, search;
    test.tryVerify(() => {
        list = Ui.find(pane, "examples.list", true);
        search = Ui.find(pane, "examples.search", true);
        return list !== null && search !== null;
    }, 2000, "The selected Main pane materializes the example list and search after expansion");
    test.compare(list.count, ids.length, "Every catalogue and declared app-only example reaches its row");
    test.verify(Acceptance.Probe.rows(Gui.Session.examples).some(row => row.exampleId === id), "The requested example is in the unfiltered catalogue: " + id);
    Ui.scrollIntoView(search);
    test.tryVerify(() => search.enabled && visibleControl("examples.search") === search && Ui.exposed(search), 2000, "Scrolling exposes the actual catalogue search field for input");
    click("examples.search");
    test.verify(Report.SettingsProof.type(search, id), "Actual input searches for the registered example ID: " + id);
    test.tryCompare(Gui.Session.examples, "searchText", id, 2000, "The catalogue applies the text typed into its search field");
    let index = -1;
    test.tryVerify(() => {
        index = Acceptance.Probe.rows(Gui.Session.examples).map(row => row.exampleId).indexOf(id);
        return index >= 0;
    }, 2000, "The filtered catalogue still contains the exact registered ID: " + id);
    list.positionViewAtIndex(index, Quick.ListView.Contain);
    list.forceLayout();
    test.tryVerify(() => list.itemAtIndex(index)?.exampleId === id, 2000, "Positioning materializes the matching catalogue row: " + id);
    const row = list.itemAtIndex(index);
    Ui.scrollIntoView(row);
    test.tryVerify(() => {
        const target = visibleControl("examples.open." + id);
        return target !== null && target.exampleId === id && target.enabled && Ui.exposed(target);
    }, 2000, "The matching catalogue row is visible and enabled for real input: " + id);
    click("examples.open." + id);
    // Rendering a frame does not prove that a deferred row press opened its
    // project. Observe the result, including identity, before reading it.
    test.tryVerify(() => (Gui.Session.hasProject && Gui.Session.openedExample === id) || Gui.Session.lastError !== "", 2000, "I19: the selected Example completes its open: " + id);
    test.verify(Gui.Session.hasProject && Gui.Session.openedExample === id, "I19: the selected Example opens without refusal: " + id + " " + Gui.Session.lastError);
}
