// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import EasyApplication.Gui.Style as EaStyle
import edi.app

FitStatusItem {
    id: button

    property var updates: DesktopUpdates
    readonly property color ink: EaStyle.Colors.isDarkPalette ? "#ff9b9b" : "#b52a2a"

    objectName: "statusBar.button.update"
    shown: updates.available
    // Once the updater is started it stays disabled until that tool has ended.
    clickable: updates.managed && !updates.toolOpen
    framed: true
    showKey: false
    valueText: updates.toolOpen ? qsTr("Updater open") : qsTr("Update")
    valueColor: ink
    tintsOnHover: false
    frameColor: EaStyle.Colors.isDarkPalette ? "#492c2c" : "#fde9e9"
    frameHoverColor: EaStyle.Colors.isDarkPalette ? "#633333" : "#fbd6d6"
    frameBorderColor: EaStyle.Colors.isDarkPalette ? "#684747" : "#e9cbcb"
    ToolTip.text: updates.toolOpen ? qsTr("The updater is open; Update is available again once it has closed") : (updates.availableTestBuild ? qsTr("Update to test build %1") : qsTr("Update to EasyDiffraction %1")).arg(updates.availableVersion)
}
