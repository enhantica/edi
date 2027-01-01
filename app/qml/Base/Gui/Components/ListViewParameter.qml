// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2021-2026 EasyScience contributors.
// App-owned pinned ListViewParameter overlay: its menu shows the parameter's full name with the link icon.
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements

import edi.app

// A parameter cell of a ListViewDelegate row: the value, bold when it is
// fitted, with a menu that a click opens (clickOpensMenu) showing its
// name, value, units, uncertainty and fit toggle. The menu is made the first
// time it opens, as a list can hold many parameters.
EaElements.TextInput {
    id: control

    property bool flexibleWidth: false

    property var parameter: {
        'value': 0.0,
        'idx': 0,
        'error': 0.0,
        'enabled': true,
        'fittable': false,
        'fit': false,
        'category': '',
        'fullName': '',
        'name': 'default',
        'prettyName': '',
        'title': '',
        'units': '',
        'url': '',
        'cifDict': ''
    }

    // The callers pass the value and its s.u. as text the display bridge has rounded.
    property var value: typeof parameter.value === 'undefined' ? 0 : parameter.value
    property var error: typeof parameter.error === 'undefined' ? '' : parameter.error
    // Why there is no s.u. where the data cannot give one: the warning icon stands in its place.
    property string errorReason: parameter.errorReason ?? ''

    property int idx: parameter.idx ?? 0
    property bool fittable: parameter.fittable ?? false
    property bool fit: parameter.fit ?? false
    // Whether the menu offers the fit toggle: where a fit can vary the value and the cell lets it be changed.
    property bool fitOffered: fittable && !readOnly
    property string category: parameter.category ?? ''
    // The datablock-qualified name, when the cell's parameter has one.
    property string fullName: parameter.fullName ?? ''
    property string name: parameter.name ?? 'default'
    property string prettyName: parameter.prettyName ?? ''
    property string title: parameter.title ?? ''
    property string units: parameter.units ?? ''
    property string url: parameter.url ?? ''
    property string cifDict: parameter.cifDict ?? ''

    // The menu's column titles for the uncertainty and the fit toggle.
    property string errorTitle: 'error'
    property string fitTitle: 'vary'

    // Optional, for a table that edits in its menu: the editor shown in place of the read-only value, full width;
    // the range shown beside it; and whether a left click (and Enter) opens the menu, at the cell.
    property Component editorComponent: null
    property string minimumText: ''
    property string maximumText: ''
    property bool clickOpensMenu: false
    // The value the popup shows: the cell's own, unless a cell shows a shortened form (a derived value in full).
    property string menuValue: value
    // The menu's number columns (s.u., Min, Max), header and value aligned as in a table: one width, enough for a whole
    // s.u. in either of the forms it is written in (0.00021, 1.9×10⁻⁸⁸; the owner, 2026-11-24), and wider when this
    // parameter's s.u. or range is, so each shows in full, never cropped or scrolled (the owner, 2026-12-05).
    readonly property real menuNumberWidth: widestNumber([NumberText.ownUncertainty(1.9e-88), "0.00021", error, minimumText, maximumText], numberMetrics.font) + 2 * EaStyle.Sizes.fontPixelSize
    // The font is an argument so the width follows a change of font or size.
    function widestNumber(texts: list<string>, font: font): real {
        return Math.ceil(Math.max(...texts.map(text => numberMetrics.advanceWidth(text))));
    }
    // The width a popup's rows may take: the window less the menu's margins and the layout's padding. A row wider than
    // that wraps, so the popup stays on screen at the smallest window.
    readonly property real menuRowRoom: AppSizes.appWidth - 2 * AppSizes.tableCellMargin - 2.5 * EaStyle.Sizes.fontPixelSize
    function naturalRowWidth(row: Item, spacing: real): real {
        let width = 0;
        let shown = 0;
        for (const child of row.children) {
            if (!child.visible)
                continue;
            width += child.implicitWidth > 0 ? Math.max(child.width, child.implicitWidth) : child.width;
            ++shown;
        }
        return width + Math.max(0, shown - 1) * spacing;
    }
    readonly property real menuNumberRoom: menuNumberWidth - 2 * (EaStyle.Sizes.fontPixelSize * 0.5 + 1)
    // The value and its s.u. half as wide again as the range, room for the value, its badge and its units (the owner,
    // 2026-12-08).
    readonly property real menuWideWidth: Math.ceil(menuNumberWidth * 1.5)
    function menuNumberSize(text: string, room: real): real {
        return NumberText.fittedPixelSize(text, room, numberMetrics);
    }
    FontMetrics {
        id: numberMetrics
        font.family: EaStyle.Fonts.fontFamily
        font.pixelSize: EaStyle.Sizes.fontPixelSize
    }

    // The popup that edits (ADR-0061): its top line's coloured short name, and the Shared toggle, shown in a joint fit.
    property var nameSegments: []
    property bool sharedShown: false
    // While a fit runs the menu still opens and shows the value, but nothing in it edits (the owner, 2026-12-11).
    property bool editsLocked: false
    property bool sharedChecked: false
    property string shareReason: ""
    signal sharedToggled(bool checked)

    property EaElements.Menu contextMenu: null
    // What the menu was last opened under.
    property Item menuAnchor: control
    // The menu's fit toggle, once the menu is made.
    property EaElements.CheckBox fitCheckBox: null
    signal fitToggled(bool checked)
    // Escape in the menu: its editor gives up what was typed before the menu closes, which would commit it.
    signal editCancelled

    // `anchorItem`: where a menu that edits opens, under it; the cell itself unless a field row's field asks.
    function openContextMenu(parentItem, anchorItem) {
        if (contextMenu === null)
            contextMenu = contextMenuComponent.createObject(parentItem);
        const anchor = anchorItem ?? control;
        menuAnchor = anchor;
        // A menu that edits opens at the cell, under it; the plain menu where the pointer is.
        if (editorComponent !== null)
            contextMenu.popup(anchor, 0, anchor.height);
        else
            contextMenu.popup();
    }

    minored: !parameter.enabled ?? false

    // The row's height; with no row yet, its own implicit height. Binding the height to
    // implicitHeight would make the text lay out in that height, which on macOS's
    // fractional line heights changed implicitHeight again: a binding loop.
    height: parent ? parent.height : undefined

    horizontalAlignment: Text.AlignHCenter
    verticalAlignment: Text.AlignVCenter

    text: control.value
    font.bold: control.fit && enabled

    onAccepted: focus = false

    // Mouse area
    MouseArea {
        id: menuArea
        anchors.fill: parent
        cursorShape: undefined //Qt.PointingHandCursor
        // A click opens the popup where the cell offers one (the owner, 2026-11-22: no right click needed).
        enabled: control.clickOpensMenu
        acceptedButtons: Qt.LeftButton
        onClicked: mouse => {
            control.openContextMenu(menuArea);
            mouse.accepted = false;
        }
        // Menu
        Component {
            id: contextMenuComponent

            EaElements.Menu {
                id: parameterMenu
                objectName: control.objectName + ".popup"
                width: control.editorComponent !== null ? editLayout.implicitWidth : layout.implicitWidth
                // Inside the sidebar, a cell margin from its edges; one wider than that gives up the side the main view is on.
                readonly property bool fitsSideBar: width <= EaStyle.Sizes.sideBarWidth - 2 * AppSizes.tableCellMargin + 0.5
                readonly property real beside: fitsSideBar && !AppSizes.oneSide ? Math.max(0, AppSizes.appWidth - EaStyle.Sizes.sideBarWidth) : 0
                leftMargin: AppSizes.tableCellMargin + (Preferences.sideBarOnLeft ? 0 : beside)
                rightMargin: AppSizes.tableCellMargin + (Preferences.sideBarOnLeft ? beside : 0)
                // Typing goes to the editor as the menu opens; Escape closes it, from the editor too, which handles
                // Escape itself.
                // As it starts to show, not after its 220 ms opening animation: typing right after the click lands.
                // The whole value is selected, so what is typed replaces it.
                function editValue(): void {
                    (editorLoader.item as Item).forceActiveFocus();
                    // Unless it comes back with what was being typed (AppState.giveBackTyping).
                    if (!AppState.holds(editorLoader.item as Item))
                        (editorLoader.item as EaElements.TextField)?.selectAll();
                }
                onAboutToShow: if (editorLoader.item)
                    editValue()
                onOpened: if (editorLoader.item && !(editorLoader.item as Item).activeFocus)
                    editValue()
                // A field the user goes to while this closes keeps the focus.
                Connections {
                    target: AppState
                    enabled: parameterMenu.visible && !parameterMenu.opened
                    function onTypedInChanged(): void {
                        if (AppState.typedIn !== null)
                            PopupRetirement.leaveFocus(parameterMenu);
                    }
                }
                Shortcut {
                    sequences: [StandardKey.Cancel]
                    enabled: parameterMenu.opened
                    onActivated: {
                        control.editCancelled();
                        parameterMenu.close();
                    }
                }

                // Layout
                // The plain menu, of a cell that does not edit.
                Grid {
                    id: layout
                    visible: control.editorComponent === null
                    // The menu lists its items one under another, a hidden one at its height too.
                    height: visible ? implicitHeight : 0

                    leftPadding: 1.25 * EaStyle.Sizes.fontPixelSize
                    rightPadding: 1.25 * EaStyle.Sizes.fontPixelSize
                    topPadding: 0.5 * EaStyle.Sizes.fontPixelSize
                    bottomPadding: 0.75 * EaStyle.Sizes.fontPixelSize
                    rowSpacing: 0.75 * EaStyle.Sizes.fontPixelSize
                    // Every gap between neighbouring inputs one em (the owner, 2026-11-24).
                    columnSpacing: EaStyle.Sizes.fontPixelSize

                    rows: 2
                    // Every cell of the row on one centre line: the name and s.u. sat at the top of the taller inputs
                    // (the owner, 2026-11-23).
                    verticalItemAlignment: Grid.AlignVCenter

                    // Header
                    EaElements.Label {
                        color: EaStyle.Colors.themeForegroundMinor
                        text: qsTr('Full name')
                    }
                    EaElements.Label {
                        color: EaStyle.Colors.themeForegroundMinor
                        text: 'value'
                    }
                    EaElements.Label {
                        visible: control.units !== ''
                        color: EaStyle.Colors.themeForegroundMinor
                        text: 'units'
                    }
                    EaElements.Label {
                        visible: (control.fittable || control.readOnly) && (control.error !== '' || control.errorReason !== '')
                        color: EaStyle.Colors.themeForegroundMinor
                        text: control.errorTitle
                    }
                    EaElements.Label {
                        visible: control.fitOffered
                        color: EaStyle.Colors.themeForegroundMinor
                        text: control.fitTitle
                    }

                    // Content
                    EaElements.Button {
                        enabled: control.url !== ''
                        fontIcon: "ed:external-link"  // opens the parameter's documentation
                        text: control.fullName !== '' ? control.fullName : `${control.category}.${control.name}`
                        checked: true
                        onClicked: Qt.openUrlExternally(control.url)
                    }
                    EaElements.Label {
                        text: control.menuValue
                        font.bold: control.fit
                    }
                    EaElements.Label {
                        visible: control.units !== ''
                        text: control.units
                        color: EaStyle.Colors.themeForegroundMinor
                    }
                    EaElements.Label {
                        visible: (control.fittable || control.readOnly) && (control.error !== '' || control.errorReason !== '')
                        text: control.error
                        NoUncertaintyMark {
                            reason: control.errorReason
                        }
                    }
                    EaElements.CheckBox {
                        id: plainFitBox
                        visible: control.fitOffered
                        padding: 0
                        checked: control.fit
                        onToggled: {
                            control.fitToggled(checked);
                            checked = Qt.binding(() => control.fit);
                        }
                        Component.onCompleted: if (control.editorComponent === null)
                            control.fitCheckBox = plainFitBox
                    }
                    // Content
                }
                // Layout

                // The popup that edits, as the sidebar's groups (the owner, 2026-11-30; ADR-0061): a top line naming the
                // parameter, its short name in colour with its icons and its reference, then its full path on a second
                // line (owner, 2026-12-06); under it the
                // inputs with their titles above, the value, its s.u. and range, read-only, then Free and, in a joint
                // fit, Shared, each in a square frame as high as the fields.
                Column {
                    id: editLayout
                    visible: control.editorComponent !== null
                    height: visible ? implicitHeight : 0

                    readonly property real fieldHeight: suField.height

                    leftPadding: 1.25 * EaStyle.Sizes.fontPixelSize
                    rightPadding: 1.25 * EaStyle.Sizes.fontPixelSize
                    topPadding: 0.75 * EaStyle.Sizes.fontPixelSize
                    bottomPadding: 0.75 * EaStyle.Sizes.fontPixelSize
                    spacing: AppSizes.groupContentSpacing

                    Flow {
                        id: nameRow
                        spacing: 0.5 * EaStyle.Sizes.fontPixelSize
                        width: Math.min(control.naturalRowWidth(nameRow, spacing), control.menuRowRoom)

                        IconLine {
                            visible: control.nameSegments.length > 0
                            segments: control.nameSegments
                        }
                    }

                    // The full parameter path on a line of its own, then its docs link (the owner, 2026-12-08).
                    Flow {
                        id: pathRow
                        spacing: 0.5 * EaStyle.Sizes.fontPixelSize
                        width: Math.min(control.naturalRowWidth(pathRow, spacing), control.menuRowRoom)

                        EaElements.Label {
                            objectName: control.objectName + ".popup.path"
                            width: Math.min(implicitWidth, control.menuRowRoom - 4 * EaStyle.Sizes.fontPixelSize)
                            elide: Text.ElideMiddle
                            color: EaStyle.Colors.themeForegroundMinor
                            text: control.fullName !== '' ? control.fullName : `${control.category}.${control.name}`
                        }
                        // The parameter's reference (ADR-0061), a link.
                        Row {
                            objectName: control.objectName + ".popup.docs"
                            spacing: 0.3 * EaStyle.Sizes.fontPixelSize
                            enabled: control.url !== ''
                            readonly property color linkColor: !enabled ? EaStyle.Colors.themeForegroundDisabled : docsHover.hovered ? EaStyle.Colors.themeForegroundHovered : EaStyle.Colors.themeAccent

                            EaElements.Label {
                                anchors.verticalCenter: parent.verticalCenter
                                font.family: EaStyle.Fonts.iconsFamily
                                font.pixelSize: EaStyle.Sizes.smallIconPixelSize
                                color: parent.linkColor
                                text: "external-link-alt"
                            }
                            EaElements.Label {
                                anchors.verticalCenter: parent.verticalCenter
                                color: parent.linkColor
                                text: qsTr("docs")
                            }
                            HoverHandler {
                                id: docsHover
                                cursorShape: Qt.PointingHandCursor
                            }
                            TapHandler {
                                onTapped: Qt.openUrlExternally(control.url)
                            }
                        }
                    }

                    Flow {
                        id: inputRow
                        spacing: AppSizes.inputSpacing
                        width: Math.min(control.naturalRowWidth(inputRow, spacing), control.menuRowRoom)

                        Column {
                            EaElements.Label {
                                leftPadding: FieldTitles.inset
                                color: EaStyle.Colors.textTitle
                                font.pixelSize: EaStyle.Sizes.textMinorPixelSize
                                text: qsTr("Value")
                            }
                            Loader {
                                id: editorLoader
                                active: control.editorComponent !== null
                                // Half as wide again as seven characters, wider when the value is: a focused field scrolls to its
                                // cursor, which would hide the value's start (a minus sign), and a number is never
                                // cropped (owner records 2026-11-23).
                                readonly property EaElements.TextField editor: item as EaElements.TextField
                                // The cursor's width (CursorDelegate), fixed: its rectangle moves with the field's width, so
                                // reading it here made the width depend on itself.
                                readonly property int cursorWidth: 2
                                width: Math.max(Math.ceil(7 * EaStyle.Sizes.fontPixelSize * 1.5), editor === null ? 0 : Math.ceil(editor.contentWidth + editor.leftPadding + editor.rightPadding + cursorWidth + 1))
                                sourceComponent: control.editorComponent
                            }
                        }
                        // The s.u. and the range, read-only inputs of one width, there before a fit too, so the popup
                        // keeps its layout (the owner, 2026-11-22, 2026-11-23).
                        Column {
                            EaElements.Label {
                                leftPadding: FieldTitles.inset
                                color: EaStyle.Colors.textTitle
                                font.pixelSize: EaStyle.Sizes.textMinorPixelSize
                                text: control.errorTitle
                            }
                            EaElements.TextField {
                                id: suField
                                objectName: control.objectName + ".popup.su"
                                enabled: false
                                width: control.menuWideWidth
                                horizontalAlignment: Text.AlignRight
                                text: control.error
                                font.pixelSize: control.menuNumberSize(text, control.menuWideWidth - (control.menuNumberWidth - control.menuNumberRoom))
                                fullText: control.error
                                shortened: font.pixelSize < EaStyle.Sizes.fontPixelSize
                                NoUncertaintyMark {
                                    objectName: control.objectName + ".popup.noSu"
                                    rightPadding: suField.rightPadding
                                    reason: control.errorReason
                                }
                            }
                        }
                        Column {
                            EaElements.Label {
                                leftPadding: FieldTitles.inset
                                color: EaStyle.Colors.textTitle
                                font.pixelSize: EaStyle.Sizes.textMinorPixelSize
                                text: qsTr("Min")
                            }
                            EaElements.TextField {
                                enabled: false
                                width: control.menuNumberWidth
                                horizontalAlignment: Text.AlignRight
                                text: control.minimumText
                                font.pixelSize: control.menuNumberSize(text, control.menuNumberRoom)
                                fullText: control.minimumText
                                shortened: font.pixelSize < EaStyle.Sizes.fontPixelSize
                            }
                        }
                        Column {
                            EaElements.Label {
                                leftPadding: FieldTitles.inset
                                color: EaStyle.Colors.textTitle
                                font.pixelSize: EaStyle.Sizes.textMinorPixelSize
                                text: qsTr("Max")
                            }
                            EaElements.TextField {
                                enabled: false
                                width: control.menuNumberWidth
                                horizontalAlignment: Text.AlignRight
                                text: control.maximumText
                                font.pixelSize: control.menuNumberSize(text, control.menuNumberRoom)
                                fullText: control.maximumText
                                shortened: font.pixelSize < EaStyle.Sizes.fontPixelSize
                            }
                        }
                        // Shared, then Free, in the parameter table's order and colours; a title wider than its square
                        // frame widens the column.
                        Column {
                            visible: control.sharedShown
                            EaElements.Label {
                                leftPadding: FieldTitles.inset
                                color: EaStyle.Colors.textTitle
                                font.pixelSize: EaStyle.Sizes.textMinorPixelSize
                                text: qsTr("Shared")
                            }
                            Rectangle {
                                width: height
                                height: editLayout.fieldHeight
                                color: EaStyle.Colors.appBarComboBoxBackground
                                border.color: EaStyle.Colors.appBarComboBoxBorder
                                EaElements.CheckBox {
                                    id: sharedBox
                                    objectName: control.objectName + ".popup.shared"
                                    color: AppColors.shared
                                    anchors.centerIn: parent
                                    padding: 0
                                    enabled: !control.editsLocked && !control.readOnly && (control.shareReason === "" || control.sharedChecked)
                                    checked: control.sharedChecked
                                    onToggled: {
                                        control.sharedToggled(checked);
                                        checked = Qt.binding(() => control.sharedChecked);
                                    }
                                    ToolTip.text: control.shareReason !== "" ? qsTr("Cannot be shared: %1").arg(control.shareReason) : ""
                                }
                            }
                        }
                        Column {
                            visible: control.fitOffered
                            EaElements.Label {
                                leftPadding: FieldTitles.inset
                                color: EaStyle.Colors.textTitle
                                font.pixelSize: EaStyle.Sizes.textMinorPixelSize
                                text: control.fitTitle
                            }
                            Rectangle {
                                width: height
                                height: editLayout.fieldHeight
                                color: EaStyle.Colors.appBarComboBoxBackground
                                border.color: EaStyle.Colors.appBarComboBoxBorder
                                EaElements.CheckBox {
                                    id: fitBox
                                    objectName: control.objectName + ".popup.free"
                                    color: EaStyle.Colors.green
                                    anchors.centerIn: parent
                                    padding: 0
                                    checked: control.fit
                                    onToggled: {
                                        control.fitToggled(checked);
                                        checked = Qt.binding(() => control.fit);
                                    }
                                    Component.onCompleted: if (control.editorComponent !== null)
                                        control.fitCheckBox = fitBox
                                }
                            }
                        }
                    }
                }
            }
        }
        // Menu
    }
    // Mouse area

    // HoverHandler to react on hover events
    HoverHandler {
        id: mouseHoverHandler
        acceptedDevices: PointerDevice.AllDevices
        blocking: false
    }
}
