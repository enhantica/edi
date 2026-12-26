// SPDX-License-Identifier: BSD-3-Clause
pragma Singleton
import QtQuick
import QtCore

import EasyApplication.Gui.Globals as EaGlobals

import edi.app

QtObject {
    id: recentProjects

    readonly property ListModel rows: ListModel {}
    property Settings settings: Settings {
        id: recentSettings
        location: EaGlobals.Vars.settingsFile
        category: "Projects"
        // The project directories, most recent first, and the last one open (ADR-0031: the store's Projects group).
        property list<string> recent: []
        property string last: ""
        onRecentChanged: recentProjects.refresh()
    }
    // The last project open, where a new project goes beside unless a folder was chosen (GetStartedGroup).
    readonly property string last: recentSettings.last
    property Connections sessionConnection: Connections {
        target: Session
        // A downloaded example or a working copy in the temporary folder is never a recent project.
        function onProjectDirectoryUsed(path) {
            if (!Session.isTemporaryPath(path))
                recentProjects.remember(path);
        }
    }
    // The web app lists the places the browser keeps (edi ADR-0052 §9): first the unsaved changes kept for a project,
    // to continue where they were left off, then the projects, each in the browser or on the disk.
    property Connections storageConnection: Connections {
        target: WebStorage
        function onPlacesChanged() {
            recentProjects.refresh();
        }
    }
    function webRows(): list<var> {
        return ApplicationInfo.recentWebRows();
    }
    // A web row's place and whether it is the unsaved state kept for it.
    function webKey(path: string): string {
        return ApplicationInfo.recentWebKey(path);
    }
    function open(path: string) {
        ApplicationInfo.recentOpen(path);
    }

    function paths(): list<string> {
        return ApplicationInfo.recentPaths();
    }
    // Rows are updated in place, so a project that goes missing or comes back changes the cell already shown.
    function refresh() {
        ApplicationInfo.recentRefresh();
    }
    function remember(path: string) {
        ApplicationInfo.recentRemember(path);
    }
    function forget(index: int) {
        ApplicationInfo.recentForget(index);
    }
    // The row that shows `path`, or -1.
    function rowOf(path: string): int {
        for (let i = 0; i < rows.count; ++i)
            if (rows.get(i).path === path)
                return i;
        return -1;
    }
    // What the browser deletes for good with a row: "project" for one stored in it, "changes" for unsaved changes it
    // keeps, also beside a project on the disk, or "" where only the row goes.
    function loss(path: string): string {
        if (path.startsWith("kept:"))
            return "changes";
        const row = rowOf(path);
        if (row < 0 || !path.startsWith("place:"))
            return "";
        return rows.get(row).inBrowser ? "project" : rowOf("kept:" + webKey(path)) >= 0 ? "changes" : "";
    }
    // The name of a web row's project; a row whose place is gone has only its label.
    function nameOf(path: string): string {
        const places = WebStorage.places;
        for (let i = 0; i < places.count; ++i)
            if (places.key(i) === webKey(path))
                return places.name(i);
        return rows.get(rowOf(path)).label;
    }
    // Entries an earlier version kept for temporary copies go first (the owner, 2026-11-16).
    Component.onCompleted: {
        const kept = recentSettings.recent.filter(path => !Session.isTemporaryPath(path));
        if (kept.length !== recentSettings.recent.length)
            recentSettings.recent = kept;
        ApplicationInfo.recentCompleted();
    }
}
