// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic  // Fixes EasyApp/Gui/Elements/GroupBox.qml:51:22: QML Row: The current style does not support customization of this control (property: "contentItem" item: QQuickRow(0x60000381e200, parent=0x0, geometry=0,0 0x0)). Please customize a non-native style (such as Basic, Fusion, Material, etc). For more information, see: https://doc.qt.io/qt-6/qtquickcontrols2-customize.html#customization-reference
import QtQuick.Templates as T

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Globals as EaGlobals
import EasyApplication.Gui.Animations as EaAnimations
import EasyApplication.Gui.Elements as EaElements

import edi.app

T.GroupBox {
    id: control

    property var titleArea: titleArea
    property string titleToolTip: ""
    property string icon: ''
    // The title is its icon alone, centred in the box's width: a folded group in a line of groups (SideBarColumn).
    property bool iconOnly: false
    // How much of the title's text, its chevron and the line under the box shows, on the way to and from that.
    property real textShown: 1
    // Titles on their way into one row come to stand over each other: a text is gone before the next one reaches it.
    readonly property real textOpacity: Math.max(0, (textShown - 0.4) / 0.6)
    // How far the chevron has turned, from folded to open.
    property real unfolded: collapsed ? 0 : 1
    // How far the title is moved down over the content, to stay in view while the content scrolls.
    property real titleOffset: 0
    // A control that keeps its presses where this box moves over it: neither the box nor its title takes them there.
    property Item pressedThrough: null
    property bool givesWay: pressedThrough !== null
    // Whether a press at the item's point is another control's.
    function belongsElsewhere(item: Item, point: point): bool {
        return pressedThrough !== null && pressedThrough.contains(pressedThrough.mapFromItem(item, point));
    }
    readonly property Item titleIcon: titleIcon
    component GivesWay: QtObject {
        required property Item over
        property var box: null
        function contains(point: point): bool {
            return point.x >= 0 && point.y >= 0 && point.x < over.width && point.y < over.height && !box.belongsElsewhere(over, point);
        }
    }
    readonly property GivesWay boxGivesWay: GivesWay {
        over: control
        box: control
    }
    containmentMask: givesWay ? boxGivesWay : null
    // The line under the box, unless something else ends it.
    property bool bottomBorder: !last
    property bool collapsible: true
    property bool collapsed: collapsible ? true : false
    property bool lastCollapsedState: collapsible ? true : false
    property bool last: {
        if (parent.children.length) {
            const lastGroupBox = parent.children[parent.children.length - 1];  // NEED FIX: Check if last item is GroupBox
            if (lastGroupBox === control) {
                return true;
            }
            return false;
        }
        return false;
    }

    implicitWidth: parent.width
    implicitHeight: collapsed ? titleArea.height : titleArea.height + spacing + contentHeight + bottomPadding
    Behavior on implicitHeight {
        EaAnimations.ThemeChange {
            duration: 500
        }
    }

    spacing: title === '' ? EaStyle.Sizes.fontPixelSize : 0.5 * EaStyle.Sizes.fontPixelSize  // between title and content
    padding: 0
    topPadding: titleArea.height + spacing
    bottomPadding: EaStyle.Sizes.fontPixelSize
    leftPadding: EaStyle.Sizes.fontPixelSize
    rightPadding: EaStyle.Sizes.fontPixelSize

    // Drawn through a layer, for the reason in SideBarColumn, at rest as well as while it folds or an
    // enclosing view scrolls. The clip stays for input and visibility.
    clip: true
    layer.enabled: RenderingInfo.keepsLayers

    // Folded, the content is not drawn: Qt Quick's software painter may leave rows of it over the titles below.
    Binding {
        target: control.contentItem
        property: "opacity"
        value: control.collapsed && control.height <= control.titleArea.height ? 0 : 1
    }

    font.pixelSize: EaStyle.Sizes.fontPixelSize

    onCollapsedChanged: {
        if (collapsed || !EaGlobals.Vars.autoCollapseSideBarGroups) {
            return;
        }
        // Collapse all other sidebar groups on this page
        for (const groupBox of parent.children) {
            if (groupBox !== control && typeof groupBox.collapsible !== 'undefined' && typeof groupBox.collapsed !== 'undefined') {
                if (groupBox.collapsible && !groupBox.collapsed) {
                    groupBox.collapsed = true;
                }
            }
        }
    }

    // Group box title area

    label: EaElements.Button {
        id: titleArea

        visible: control.title !== ''
        enabled: control.collapsible
        ToolTip.text: control.titleToolTip
        toolTipSelfExplanatory: true
        Accessible.name: control.title

        height: control.title === '' ? 0 : EaStyle.Sizes.tabBarHeight
        width: control.iconOnly ? control.width : titleLayout.childrenRect.width + anchors.leftMargin + EaStyle.Sizes.fontPixelSize * 0.5
        leftPadding: control.iconOnly ? (width - EaStyle.Sizes.mediumIconPixelSize) / 2 : 0
        y: control.titleOffset
        z: 2

        anchors.left: control.left
        anchors.leftMargin: control.iconOnly ? 0 : EaStyle.Sizes.fontPixelSize * 0.5
        topInset: 0
        bottomInset: 0

        checkable: false
        flat: true
        readonly property GivesWay titleGivesWay: GivesWay {
            over: titleArea
            box: control
        }
        containmentMask: control.givesWay ? titleGivesWay : null

        // Group box title layout
        contentItem: Row {
            id: titleLayout

            anchors.verticalCenter: parent.verticalCenter
            spacing: EaStyle.Sizes.fontPixelSize * 0.5

            // Group box collapse icon
            Label {
                id: collapseIcon

                visible: !control.iconOnly
                opacity: control.textOpacity
                // The chevron's width does not hang on what the font measures.
                width: control.collapsible ? font.pixelSize : implicitWidth
                horizontalAlignment: Text.AlignHCenter
                anchors.verticalCenter: parent.verticalCenter

                readonly property var resolvedIcon: EaStyle.Fonts.icon(control.collapsible ? "ed:disclosure" : "fa-solid:circle")
                text: resolvedIcon.text

                font.family: resolvedIcon.family
                font.styleName: resolvedIcon.style
                font.pixelSize: EaStyle.Sizes.smallIconPixelSize

                color: control.foregroundColor()
                Behavior on color {
                    EaAnimations.ThemeChange {}
                }

                transform: Rotation {
                    id: collapseIconRotation

                    origin.x: collapseIcon.width * 0.5
                    origin.y: collapseIcon.height * 0.5

                    angle: 90 * control.unfolded
                }
            }

            // Group box title icon
            Label {
                id: titleIcon

                visible: control.icon !== ""
                // Alone it stands where the row begins, also before the row is laid out again.
                transform: Translate {
                    x: control.iconOnly ? -titleIcon.x : 0
                }

                width: font.pixelSize
                horizontalAlignment: Text.AlignHCenter
                anchors.verticalCenter: parent.verticalCenter

                text: resolvedIcon.text

                readonly property var resolvedIcon: EaStyle.Fonts.icon(control.icon)
                font.family: resolvedIcon.family
                font.styleName: resolvedIcon.style
                // A title icon is Medium, not the chips' Small (the owner, 2026-12-08)
                font.pixelSize: EaStyle.Sizes.mediumIconPixelSize

                color: control.foregroundColor()
                Behavior on color {
                    EaAnimations.ThemeChange {}
                }
            }

            // Group box title text
            Label {
                id: titleTextlabel

                visible: !control.iconOnly
                opacity: control.textOpacity
                anchors.verticalCenter: parent.verticalCenter

                text: control.title

                font.family: EaStyle.Fonts.fontFamily
                font.pixelSize: control.font.pixelSize

                color: control.foregroundColor()
                Behavior on color {
                    EaAnimations.ThemeChange {}
                }
            }
        }

        //Mouse area to react on click events
        MouseArea {
            id: mouseArea
            anchors.fill: parent
            hoverEnabled: false
            cursorShape: undefined  // prevents changing the cursor
            containmentMask: titleArea.containmentMask
            onClicked: titleArea.clicked()
            //onPressed: (mouse) => mouse.accepted = false
        }

        // HoverHandler to react on hover events
        HoverHandler {
            id: mouseHoverHandler
            acceptedDevices: PointerDevice.AllDevices
            blocking: false
            cursorShape: Qt.PointingHandCursor
            onHoveredChanged: {
                if (hovered) {
                    //console.error(`${control} [TextInput.qml] hovered`)
                }
            }
        }

        // Folding-unfolding animation on title area clicked
        onClicked: control.collapsed = !control.collapsed
    }

    // Group box content area
    background: Rectangle {
        id: contentArea

        y: titleArea.height
        width: control.width
        height: control.height - control.topPadding + control.bottomPadding

        color: 'transparent'

        // Horisontal border at the bottom
        Rectangle {
            visible: control.bottomBorder && !control.iconOnly
            opacity: control.textOpacity

            anchors.bottom: parent.bottom
            anchors.bottomMargin: 6 + height // 6?

            width: control.width
            height: EaStyle.Sizes.borderThickness

            color: EaStyle.Colors.appBorder
            Behavior on color {
                EaAnimations.ThemeChange {}
            }
        }
    }

    // Logic

    function foregroundColor() {
        if (!control.enabled)
            return EaStyle.Colors.themeForegroundDisabled;
        if (mouseHoverHandler.hovered || titleArea.visualFocus || !control.collapsed)
            return EaStyle.Colors.themeForegroundHovered;
        return EaStyle.Colors.themeForeground;
    }
}
