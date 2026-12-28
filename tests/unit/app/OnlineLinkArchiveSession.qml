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
        Ui.waitForWorkflowPage(this, app, () => settle());
        tryVerify(() => {
            settle();
            return app.pagesBuilt > 0;
        }, 5000, "The live Project page is ready before locating Save As");
        Ui.expandGroup(this, Probe, app, "group.getStarted");
        const save = pageControl("project.saveAs");
        Ui.scrollIntoView(save);
        const point = Ui.pointerAfterFrame(this, app, save);
        mouseClick(save, point.x, point.y);
        const panel = findChild(save, "project.saveAs.menu");
        verify(panel !== null, "Save as exposes the ordinary format chooser");
        tryVerify(() => {
            settle();
            return panel.opened;
        }, 3000, "The project format chooser is shown");
        const hdf5 = findChild(panel, "project.saveAs.h5");
        verify(hdf5 !== null && hdf5.visible && /NeXus|HDF5/i.test(hdf5.text),
               "The native Save as chooser offers a NeXus project");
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
