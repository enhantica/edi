// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import "UiInteraction.js" as Ui

OnlineLoadSession {
    function check_save_hdf5() {
        const fixture = JSON.parse(SettingsProof.fileObservation(mailbox, "archive.json").text);
        Session.closeProject();
        verify(Session.openProject(fixture.project), "The native save begins with a measured folder project");
        AppState.open(AppState.Page.Project);
        settle();
        Ui.expandGroup(this, Probe, app, "group.getStarted");
        click(pageControl("project.saveAs"));
        const panel = findChild(app, "project.saveAs.menu");
        verify(panel !== null, "Save as exposes the ordinary format chooser");
        tryCompare(panel, "opened", true, 3000, "The project format chooser is shown");
        const hdf5 = Array.from({length: panel.count}, (_, index) => panel.itemAt(index))
                          .find(item => item.visible && /NeXus|HDF5/i.test(item.text));
        verify(hdf5 !== undefined, "The native Save as chooser offers a NeXus project");
        click(hdf5);
        let dialogs;
        tryVerify(() => {
            dialogs = SettingsProof.projectFileDialogs(app, false);
            return dialogs.length === 1;
        }, 3000, "The NeXus format opens one normal save destination chooser");
        verify(SettingsProof.chooseProjectLocation(dialogs[0], fixture.archive, false),
               "The save chooser supplies the NeXus destination");
        compare(Session.lastError, "", "The archive is saved without a refusal");
        const members = SettingsProof.projectFolderBytes(Session.projectDirectoryUrl(Session.project.path));
        verify(SettingsProof.write(mailbox, "folder-project.b64", members["project.edi"]),
               "The check retains the exact folder-project bytes before the working copy closes");
        Session.closeProject();
        verify(Session.openProject(fixture.archive), "The ordinary application opener reads the HDF5 project");
    }
}
