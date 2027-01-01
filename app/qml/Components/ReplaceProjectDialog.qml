// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Elements as EaElements

import edi.app

// Asks before a new project takes the place of the one there (edi ADR-0052).
AppDialog {
    id: dialog

    property string projectName: ""
    property string folder: ""

    title: qsTr("Replace project?")
    standardButtons: Dialog.Yes | Dialog.Cancel
    contentWidth: AppSizes.fittedWidth([replaceText])
    contentHeight: replaceText.implicitHeight
    onAboutToShow: {
        const yes = dialog.standardButton(Dialog.Yes);
        yes.text = qsTr("Replace");
        yes.objectName = dialog.objectName + ".accept";
    }

    EaElements.Label {
        id: replaceText
        width: dialog.contentWidth
        wrapMode: Text.Wrap
        textFormat: Text.PlainText
        text: qsTr("A project named %1 already exists in %2. Replace it?").arg(dialog.projectName).arg(dialog.folder)
    }
}
