// SPDX-License-Identifier: BSD-3-Clause
pragma Singleton
import QtQuick
import QtCore

import EasyApplication.Gui.Globals as EaGlobals

import edi.app

// The folder each kind of file or folder dialog last chose, kept across sessions in the app settings: a dialog opens
// there, or at its own default when the folder is gone.
QtObject {
    id: folders

    property Settings store: Settings {
        location: EaGlobals.Vars.settingsFile
        category: "DialogFolders"
    }
    // Where a dialog of `kind` opens: the folder it last chose, else `fallback` (empty: the dialog's own default).
    function folder(kind: string, fallback: url): url {
        return ApplicationInfo.rememberedFolder(String(folders.store.value(kind, "")), fallback);
    }
    // The open project's own folder, or the folder that holds its archive; empty while it has no place of its own.
    function projectFolder(): url {
        if (Session.project === null || Session.needsSaveAs)
            return "";
        const place = Session.projectDirectoryUrl(Session.projectLocation);
        return Session.projectLocation === Session.project.path ? place : ApplicationInfo.folderOf(place);
    }
    // Where a dialog that saves a picture or data opens: the folder it last chose (`stored`), else the reports folder of
    // a project folder, or beside an archive: its reports folder is in the temporary copy edi works in.
    function outputFolder(stored: string): url {
        const project = Session.project;
        const own = project !== null && !Session.needsSaveAs;
        const archive = own && Session.projectLocation !== project.path;
        const last = ApplicationInfo.rememberedFolder(stored, archive ? folders.projectFolder() : "").toString();
        return ApplicationInfo.imageFolder(last, own ? project.path : "", own);
    }
    // A save target moved into the folder a dialog of `kind` last chose, its name kept; the target as it was otherwise.
    function retarget(kind: string, target: url): url {
        const text = target.toString();
        const folder = folders.folder(kind, "").toString();
        if (folder === "" || text === "")
            return target;
        return Qt.url(folder + text.substring(text.lastIndexOf("/")));
    }
    // Remembers the folder holding `chosen` (a file, or a folder: its parent, where the user was looking).
    function remember(kind: string, chosen: url) {
        if (chosen.toString() !== "")
            folders.store.setValue(kind, ApplicationInfo.folderOf(chosen).toString());
    }
}
