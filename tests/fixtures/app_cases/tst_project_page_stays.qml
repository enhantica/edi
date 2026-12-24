// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest

import EasyApplication.Gui.Globals as EaGlobals

import edi.app
import edi.app.test

// The Project page stays when one project replaces another (edi ADR-0052): what the old project showed, or had under
// way, goes, and the Load menu stays open. Its Main tab stays as the user left it: the groups open, the row and the
// scroll; the other pages start over (the owner, 2026-12-11).
TestCase {
    id: test

    name: "ProjectPageStays"
    when: windowShown

    property var window: null
    // The examples come from this computer, never from the network.
    TestWebServer {
        id: server
    }
    readonly property url lbco: Qt.resolvedUrl("../../../docs/user/cli/pd-neut-cwl_lbco-hrpt/project")
    readonly property url y2o3: Qt.resolvedUrl("../../../docs/user/cli/pd-neut-cwl_y2o3-spodi/project")

    function find(name) {
        return findChild(window, name);
    }
    function initTestCase() {
        const component = Qt.createComponent("qrc:/qt/qml/edi/app/qml/Main.qml");
        verify(component.status === Component.Ready, component.errorString());
        window = component.createObject(null);
        verify(window);
        // Wider than the sidebar's switch to the narrow layout (800): at the switch the sidebar is made anew.
        window.width = 1400;
        window.height = 900;
        window.visible = true;
        verify(Session.openProject(lbco), Session.lastError);
        tryVerify(() => find("project.load") !== null && find("project.name") !== null, 20000);
        tryCompare(find("project.name"), "text", Session.project.name);
        AppState.open(AppState.Page.Project);
        wait(500);
    }
    // Each test starts on Main once its groups are loaded: they load after a tab change or another project.
    function init() {
        const basic = tab("sideBar.tab.basic");
        if (basic !== null && !basic.checked) {
            basic.checked = true;
            wait(300);
        }
        tryVerify(() => find("project.name") !== null && find("group.getStarted") !== null && find("group.examples") !== null, 20000, "Main's groups are loaded");
    }
    function cleanupTestCase() {
        Session.closeProject();
        window.destroy();
    }
    // Opens the other project of the two; the page's own Load button before and after is the same.
    function replace() {
        const load = find("project.load");
        const other = Session.project.name.indexOf("lbco") >= 0 ? y2o3 : lbco;
        verify(Session.openProject(other), Session.lastError);
        compare(find("project.load"), load, "the Project page is the same");
        compare(find("project.name").text, Session.project.name);
        compare(find("project.title").text, Session.project.title);
        compare(find("project.description").text, Session.project.description);
        return load;
    }

    function test_a_the_page_stays_and_shows_the_next_project() {
        replace();
        replace();
    }
    function tab(name) {
        return findChild(find("workflow.project.sidebarHost") ?? window, name);
    }
    function test_b_extra_and_text_start_over_on_main() {
        const rules = ["iucr_19", "iucr_99"];
        Session.project.suRule = Session.project.suRule === rules[0] ? rules[1] : rules[0];
        for (const name of ["sideBar.tab.extras", "sideBar.tab.text"]) {
            const button = tab(name);
            verify(button !== null, name);
            button.checked = true;
            wait(300);
            replace();
            verify(!button.checked, name + " gives way to Main");
        }
        const edited = Session.project.suRule;
        tab("sideBar.tab.extras").checked = true;
        tryVerify(() => find("project.suRule") !== null, 5000, "Extra is shown again");
        compare(find("project.suRule").currentIndex, rules.indexOf(edited));
        replace();
        tab("sideBar.tab.extras").checked = true;
        tryVerify(() => find("project.suRule") !== null, 5000);
        compare(find("project.suRule").currentIndex, rules.indexOf(Session.project.suRule));
    }
    function test_c_an_edit_in_progress_is_not_committed_to_the_next_project() {
        const name = find("project.name");
        name.forceActiveFocus();
        name.selectAll();
        name.remove(0, name.length);
        name.insert(0, "typed-for-the-old-project");
        const before = Session.project.name;
        replace();
        verify(!name.activeFocus);
        wait(100);
        compare(name.text, Session.project.name);
        verify(Session.project.name !== "typed-for-the-old-project" && Session.project.name !== before);
        verify(!Session.project.modified);
        verify(!Session.project.canUndo);
    }
    function test_d_menus_and_dialogs() {
        const load = find("project.load.menu"), save = find("project.saveAs.menu"), create = find("createProject.dialog");
        load.open();
        tryVerify(() => load.opened, 5000);
        replace();
        verify(load.opened, "the Load menu stays open");
        load.close();
        tryVerify(() => !load.visible, 5000);
        save.open();
        tryVerify(() => save.opened, 5000);
        replace();
        tryVerify(() => !save.visible, 5000);
        EaGlobals.Vars.showProjectDescriptionDialog = true;
        tryVerify(() => create.opened, 5000);
        replace();
        tryVerify(() => !create.visible, 5000);
        verify(!EaGlobals.Vars.showProjectDescriptionDialog);
    }
    // Before 2026-12-11 the groups started as on a new page (Project open, Examples and Recent projects folded); now
    // each stays as the user left it.
    function test_e_groups_stay_as_left() {
        tab("sideBar.tab.basic").checked = true;
        const examples = find("group.examples"), recent = find("group.recentProjects"), started = find("group.getStarted");
        examples.collapsed = false;
        started.collapsed = true;
        const recentFolded = recent.collapsed;
        replace();
        verify(!examples.collapsed);
        compare(recent.collapsed, recentFolded);
        verify(started.collapsed);
        started.collapsed = false;
    }
    function test_f_a_create_under_way_is_dropped() {
        const started = find("group.getStarted"), life = started.createLife;
        started.createIntent = {
            "project": Session.project,
            "assistant": null
        };
        replace();
        tryCompare(started, "createIntent", null);
        verify(!life.alive);
        verify(started.createLife.alive);
    }
    function createField(name) {
        return find("createProject." + name);
    }
    // What the form holds for the old project: its draft fields, and the location typed for it.
    function test_g_the_create_form_starts_empty_for_the_next_project() {
        const dialog = find("createProject.dialog");
        const parent = dialog.projectParentDirectory;
        const names = ["name", "title", "authors", "description"];
        for (const closedByHand of [true, false]) {
            find("group.getStarted").chooseCreate();
            tryVerify(() => dialog.opened, 5000);
            for (const name of names)
                createField(name).text = "draft_" + name;
            if (createField("location") !== null)
                createField("location").text = "/somewhere/else";
            if (closedByHand) {
                dialog.reject();
                tryVerify(() => !dialog.visible, 5000);
                tryCompare(find("group.getStarted"), "createIntent", null);
                compare(createField("title").text, "draft_title", "a draft of the open project is kept");
            }
            replace();
            tryVerify(() => !dialog.visible, 5000);
            tryCompare(createField("name"), "text", "");
            find("group.getStarted").chooseCreate();
            tryVerify(() => dialog.opened, 5000);
            for (const name of names)
                compare(createField(name).text, "", name);
            if (createField("location") !== null)
                verify(createField("location").text !== "/somewhere/else");
            compare(dialog.projectParentDirectory, parent);
            dialog.reject();
            tryVerify(() => !dialog.visible, 5000);
            tryCompare(find("group.getStarted"), "createIntent", null);
        }
    }
    // The form's own OK, as the assistant's shown Create presses it, without its request.
    function test_h_a_create_leaves_no_draft() {
        const dialog = find("createProject.dialog");
        find("group.getStarted").chooseCreate();
        tryVerify(() => dialog.opened, 5000);
        createField("name").text = "made_here";
        createField("title").text = "A title";
        createField("authors").text = "Some Author";
        createField("description").text = "Some words";
        createField("location").text = "";  // not saved by its OK
        const before = Session.project;
        dialog.tryAccept();
        tryVerify(() => Session.project !== null && Session.project !== before, 10000, "the project is made");
        compare(Session.project.title, "A title");
        tryCompare(createField("name"), "text", "");
        find("group.getStarted").chooseCreate();
        tryVerify(() => dialog.opened, 5000);
        for (const name of ["name", "title", "authors", "description"])
            compare(createField(name).text, "", name);
        dialog.reject();
        tryVerify(() => !dialog.visible, 5000);
        verify(Session.openProject(lbco), Session.lastError);
    }
    function test_i_a_closed_project_and_a_new_one() {
        Session.closeProject();
        compare(Session.project, null);
        tryCompare(find("project.name"), "text", "");
        verify(Session.createProject("made-after", "its own description"));
        compare(find("project.name").text, "made-after");
        compare(find("project.description").text, "its own description");
        verify(Session.openProject(lbco), Session.lastError);
        compare(find("project.name").text, Session.project.name);
    }
    // The row's own click: its MouseArea, the pointing hand over the row.
    function rowClick(row) {
        for (const child of row.children) {
            if (child.cursorShape === Qt.PointingHandCursor && child.clicked !== undefined)
                return child;
        }
        return null;
    }
    // A project opened from a group's row: the group stays open at that row and the sidebar where it was.
    function openFromRow(groupName, listName, index) {
        tab("sideBar.tab.basic").checked = true;
        let group;
        tryVerify(() => {
            group = find(groupName);
            return group && group.visible;
        }, 5000, "The active Project sidebar exposes the group before opening a row");
        group.collapsed = false;
        let list;
        tryVerify(() => {
            list = find(listName);
            return list && typeof list.itemAtIndex === "function" && list.count > index;
        }, 10000, "The visible group loads the live project list");
        list.positionViewAtIndex(index, ListView.Contain);
        tryVerify(() => list.itemAtIndex(index) !== null, 5000, "The chosen row is materialized in the live project list");
        const area = rowClick(list.itemAtIndex(index));
        verify(area, `${listName} row ${index} opens on a click`);
        const before = Session.project;
        let flick = group.parent;
        while (flick && !(flick instanceof Flickable))
            flick = flick.parent;
        verify(flick && Number.isFinite(flick.contentY) && Number.isFinite(flick.contentHeight), "The Project group belongs to the active sidebar's scroll viewport");
        tryVerify(() => !group.folding && flick.height > 0 && Number.isFinite(flick.originY), 5000, "The group finishes opening in a laid-out sidebar");
        if (groupName === "group.examples")
            tryVerify(() => flick.contentHeight - flick.height > 1, 5000, "The open Examples group gives the Project sidebar room to scroll");
        const origin = flick.originY;
        const maxScroll = Math.max(0, flick.contentHeight - flick.height);
        const requested = Math.min(24, maxScroll);
        flick.contentY = origin + requested;
        const scrolled = flick.contentY - origin;
        fuzzyCompare(scrolled, requested, 0.5, "The sidebar has reached the requested position before opening the row");
        // A press makes the row current (TableRow) and the click opens the current row.
        list.currentIndex = index;
        area.clicked(null);
        tryVerify(() => Session.project !== null && Session.project !== before, 30000, "the row's project opens");
        wait(300);
        verify(!group.collapsed, `${groupName} stays open`);
        // The scroll stays where it was, or as near as the new project's content allows.
        compare(find(groupName), group, "Project Main keeps the same visible group after opening a project");
        const expected = Math.min(scrolled, Math.max(0, flick.contentHeight - flick.height));
        fuzzyCompare(flick.contentY - flick.originY, expected, 0.5, "The active sidebar keeps its scroll offset");
        return list;
    }
    // An example collection holding only `id`, whose project is the archive of the online tests.
    function serveExample(id) {
        const index = JSON.parse(TestFiles.readText(Qt.resolvedUrl("../online_sources/easydiffraction/index.json")));
        const entry = index.entries.find(each => each.kind === "project");
        entry.id = id;
        verify(server.serveFile("/collection/" + entry.files[0].path, Qt.resolvedUrl("../online_sources/easydiffraction/" + entry.files[0].path)));
        server.serveText("/collection/index.json", JSON.stringify({
            "schema": index.schema,
            "entries": [entry]
        }));
        Session.onlineSources.add();
        Session.onlineSources.setKinds("new-source", ["project"]);
        Session.onlineSources.setUrl("new-source", server.url("/collection"));
    }
    function test_j_an_example_keeps_its_group() {
        serveExample(Session.examples.text(1, "exampleId"));
        const originalHeight = window.height;
        window.height = 530;
        try {
            const shown = openFromRow("group.examples", "examples.list", 1);
            compare(shown.currentIndex, 1, "The example opened stays current");
        } finally {
            window.height = originalHeight;
            Session.onlineSources.remove("new-source");
        }
    }
    function test_k_a_recent_project_keeps_its_group() {
        verify(Session.openProject(y2o3), Session.lastError);
        verify(Session.openProject(lbco), Session.lastError);
        const opened = RecentProjects.rows.get(1).path;
        const list = openFromRow("group.recentProjects", "recentProjects.list", 1);
        // The opened project moves to the top; the current row is its row, not the number it had (before: row 1).
        tryCompare(list, "currentIndex", 0);
        compare(RecentProjects.rows.get(list.currentIndex).path, opened, "the opened project is the current row");
    }
    function test_l_another_page_starts_over() {
        AppState.open(AppState.Page.Structure);
        tryVerify(() => find("workflow.structure.sidebarHost") !== null, 20000);
        const host = find("workflow.structure.sidebarHost");
        replace();
        tryVerify(() => find("workflow.structure.sidebarHost") !== null && find("workflow.structure.sidebarHost") !== host, 20000, "the Structure page is made anew");
        AppState.open(AppState.Page.Project);
    }
}
