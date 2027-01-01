// SPDX-License-Identifier: BSD-3-Clause
// Pinned gui-components copy; a menu opens above the dialog its control is in (AppState.popupLevel) and lays out late
// entries while closed.
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Window
import QtQuick.Controls.Material
import QtQuick.Controls.Material.impl
import QtQuick.Templates as T

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements

import edi.app

T.Menu {
    id: control

    Material.elevation: 8

    implicitWidth: Math.max(implicitBackgroundWidth + leftInset + rightInset, contentWidth + leftPadding + rightPadding)
    implicitHeight: Math.max(implicitBackgroundHeight + topInset + bottomInset, contentHeight + topPadding + bottomPadding)

    margins: 0
    verticalPadding: 8

    // Above the dialog it opens from, else Qt puts it behind.
    onAboutToShow: {
        enabled = true;
        z = AppState.popupLevel(parent, T.Overlay.overlay);
    }
    // An option seen fading out takes no input.
    onAboutToHide: enabled = false
    onClosed: enabled = true

    // What the user goes to while this closes keeps the focus: a field, and a button, whose press would end without a
    // click. After an Escape only the window's root has it, and the focus goes back.
    Connections {
        target: control.parent?.Window.window ?? null
        enabled: control.visible && !control.opened
        function onActiveFocusItemChanged(): void {
            if (control.parent?.Window.activeFocusItem?.parent)
                PopupRetirement.leaveFocus(control);
        }
    }

    // Entries that come after the menu is made are laid out while it is closed. Those first laid out as it opens are left
    // out of what a screen reader in the browser is told.
    onCountChanged: Qt.callLater(layOutEntries)
    function layOutEntries(): void {
        const list = contentItem as ListView;
        list?.forceLayout();
        // The first makes the list as tall as its entries, the second lays out those that have room only then.
        list?.forceLayout();
    }

    transformOrigin: !cascade ? Item.Top : (mirrored ? Item.TopRight : Item.TopLeft)

    // An action shown in the menu names its icon, from the icon font, in icon.name.
    delegate: EaElements.MenuItem {
        fontIcon: action ? action.icon.name : ""
    }

    enter: Transition {
        // grow_fade_in
        NumberAnimation {
            property: "scale"
            from: 0.9
            to: 1.0
            easing.type: Easing.OutQuint
            duration: 220
        }
        NumberAnimation {
            property: "opacity"
            from: 0.0
            to: 1.0
            easing.type: Easing.OutCubic
            duration: 150
        }
    }

    exit: Transition {
        // shrink_fade_out
        NumberAnimation {
            property: "scale"
            from: 1.0
            to: 0.9
            easing.type: Easing.OutQuint
            duration: 220
        }
        NumberAnimation {
            property: "opacity"
            from: 1.0
            to: 0.0
            easing.type: Easing.OutCubic
            duration: 150
        }
    }

    contentItem: ListView {
        implicitHeight: contentHeight

        model: control.contentModel
        interactive: Window.window ? contentHeight + control.topPadding + control.bottomPadding > Window.window.height : false
        clip: true
        currentIndex: control.currentIndex

        ScrollIndicator.vertical: ScrollIndicator {}
    }

    background: Rectangle {
        implicitWidth: 200
        implicitHeight: control.Material.menuItemHeight

        radius: 3
        color: EaStyle.Colors.themeBackground

        layer.enabled: control.Material.elevation > 0
        layer.effect: ElevationEffect {
            elevation: control.Material.elevation
        }
    }

    T.Overlay.modal: Rectangle {
        color: control.Material.backgroundDimColor
        Behavior on opacity {
            NumberAnimation {
                duration: 150
            }
        }
    }

    T.Overlay.modeless: Rectangle {
        color: control.Material.backgroundDimColor
        Behavior on opacity {
            NumberAnimation {
                duration: 150
            }
        }
    }
}
