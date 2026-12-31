// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import "../../unit/app/ExampleProjects.js" as FixedExamples
import QtTest

import edi.app
import edi.app.test

// Where the save dialogs for data and pictures open first: the project's reports folder, or beside the archive a project
// was opened from, never in the temporary copy edi works in, whose files go when the project is closed.
Item {
    id: root

    width: 1100
    height: 700

    SaveDataButton {
        id: data

        project: Session.project
        structure: true
    }
    SaveImageButton {
        id: picture

        target: drawn
        fileName: "mine"
    }
    Rectangle {
        id: drawn

        y: 100
        width: 50
        height: 50
    }

    TestCase {
        name: "SaveDialogFolder"
        when: windowShown

        property var kept: ({})

        function init() {
            for (const kind of ["saveData", "saveImage"]) {
                kept[kind] = DialogFolders.store.value(kind, "");
                DialogFolders.store.setValue(kind, "");
            }
        }
        function cleanup() {
            for (const kind in kept)
                DialogFolders.store.setValue(kind, kept[kind]);
            Session.closeProject();
        }
        function dialog(holder) {
            return [...holder.resources].find(each => each.selectedFile !== undefined);
        }
        function open(url) {
            verify(Session.openProject(url), Session.lastError);
            tryVerify(() => Session.project !== null && !Session.project.calculating, 60000);
        }
        function test_the_folder_data() {
            return [
                {tag: "data, folder", archive: "", holder: data},
                {tag: "data, zip", archive: "saved.zip", holder: data},
                {tag: "data, h5", archive: "saved.h5", holder: data},
                {tag: "picture, folder", archive: "", holder: picture},
                {tag: "picture, zip", archive: "saved.zip", holder: picture},
                {tag: "picture, h5", archive: "saved.h5", holder: picture},
                {tag: "all datasets, folder", archive: "", holder: data, all: true},
                {tag: "all datasets, zip", archive: "saved.zip", holder: data, all: true}
            ];
        }
        function test_the_folder(row) {
            const folder = TestFiles.copyFolder(ApplicationInfo.localPath(FixedExamples.fixtureSource("pd-neut-cwl_lbco-hrpt")));
            verify(folder !== "");
            open(TestFiles.url(folder));
            let place = folder + "/reports";
            if (row.archive !== "") {
                place = TestFiles.copyFolder(folder + "/structures");
                verify(Session.saveProjectAs(TestFiles.url(place + "/" + row.archive), true, false), Session.lastError);
                Session.closeProject();
                open(TestFiles.url(place + "/" + row.archive));
            }
            const work = Session.project.path;
            if (row.all) {
                data.planned = data.patterns;
                data.chooseFolder();
            } else if (row.holder === data)
                findChild(data, "mainArea.saveStructure").clicked();
            else
                picture.grab();
            const asked = row.all ? data.folderDialog : dialog(row.holder);
            tryVerify(() => asked.visible);
            const offered = ApplicationInfo.localPath(asked.currentFolder);
            asked.close();
            verify(TestFiles.writeText(offered + "/mine.csv", "1"));
            Session.closeProject();
            compare(TestFiles.readText(offered + "/mine.csv"), "1", `${offered} is gone with ${work}`);
            compare(offered, place);
        }
    }
}
