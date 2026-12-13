// SPDX-License-Identifier: BSD-3-Clause
// Pinned gui-components copy with the bundled placeholder font.
import QtQuick
import edi.app

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Animations as EaAnimations
import EasyApplication.Gui.Elements as EaElements

Item {
    id: page

    property string defaultInfo: ""
    property alias mainView: mainViewContainer.data
    property alias sideBar: sideBarContainer.data

    // Main content
    Item {
        id: mainViewContainer

        anchors.top: page.top
        anchors.bottom: page.bottom
        anchors.left: page.left
        anchors.right: sideBarContainer.left

        clip: true
    }

    // Defaul info box
    Rectangle {
        visible: page.defaultInfo !== ""
        anchors.top: mainViewContainer.top
        anchors.bottom: mainViewContainer.bottom
        anchors.left: mainViewContainer.left
        anchors.right: mainViewContainer.right

        color: EaStyle.Colors.contentBackground
        Behavior on color {
            EaAnimations.ThemeChange {}
        }

        // Information, not a disabled control: in the title grey (the owner, 2026-12-12).
        EaElements.Label {
            anchors.centerIn: parent
            color: EaStyle.Colors.textTitle
            font: ApplicationInfo.bundledFont(EaStyle.Fonts.secondFontFamily, EaStyle.Sizes.fontPixelSize * 3, "ExtraLight", Font.ExtraLight)
            text: page.defaultInfo
        }
    }

    // Sidebar container
    Item {
        id: sideBarContainer

        anchors.top: page.top
        anchors.bottom: page.bottom
        anchors.right: page.right
        //width: childrenRect.width === border.width ? 0 : EaStyle.Sizes.sideBarWidth
        width: EaStyle.Sizes.sideBarWidth

        clip: true

        // Vertical border on the left side
        Rectangle {
            id: border

            z: 2
            anchors.left: parent.left
            anchors.top: parent.top
            anchors.bottom: parent.bottom
            width: EaStyle.Sizes.borderThickness

            color: EaStyle.Colors.appBorder
            Behavior on color {
                EaAnimations.ThemeChange {}
            }
        }
    }
}
