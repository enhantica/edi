// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements

import edi.app

// The "Shared" column title's menu (edi ADR-0116), a copy of the Free title's (FreeHeaderMenu): whether the rows the
// filters show are all shared, none shared or mixed, and Shared or Not shared to make them so at once, one Undo step.
// Mixed is a state, never a choice. A parameter set by a relation or by symmetry is not counted.
EaElements.Menu {
    id: menu
    objectName: "parameters.sharedHeader.menu"

    property ProjectViewModel project: null
    property ParameterFilterModel filter: null

    // The shown rows that can be shared, as the filter model has them when the menu is open.
    function shownRows() {
        const rows = [];
        if (!menu.filter)
            return rows;
        for (let i = 0; i < menu.filter.rowCount(); ++i) {
            const item = menu.filter.parameterAt(i);
            if (item && item.refinable)
                rows.push(item);
        }
        return rows;
    }

    readonly property var shown: menu.visible ? menu.shownRows() : []
    readonly property int sharedCount: menu.shown.filter(item => item.shared).length
    readonly property int notSharedCount: shown.length - sharedCount

    // Shared or Not shared acts on the rows shown when it is chosen.
    function apply(shared) {
        if (menu.project)
            menu.project.setParametersShared(menu.shownRows(), shared);
        menu.close();
    }

    // A drop-down under its column title, its right edge at the title's arrow, opening upwards when the window has no
    // room below, as a combo box list does (the owner, 2026-11-26; it replaced the centred placement of 2026-10-27).
    // Placed when it opens: the title scrolls with the table.
    property Item header: null
    property bool opensUp: false
    parent: header ? header : Overlay.overlay
    x: header ? Math.round(header.width - width) : 0
    y: header ? (opensUp ? -height : header.height) : 0
    onAboutToShow: {
        if (header)
            opensUp = header.mapToItem(Overlay.overlay, 0, header.height).y + implicitHeight > Overlay.overlay.height;
    }
    width: layout.implicitWidth
    verticalPadding: 0

    // Every row as wide as the longest text, measured, so none is cut when the counts change after the menu opens.
    TextMetrics {
        id: notSharedText
        font.family: EaStyle.Fonts.fontFamily
        font.pixelSize: EaStyle.Sizes.fontPixelSize
        text: qsTr("Not shared · all %1").arg(menu.shown.length)
    }
    TextMetrics {
        id: mixedText
        font.family: EaStyle.Fonts.fontFamily
        font.pixelSize: EaStyle.Sizes.fontPixelSize
        text: qsTr("Mixed · %1 shared · %2 not shared").arg(menu.sharedCount).arg(menu.notSharedCount)
    }
    readonly property real rowWidth: Math.ceil(Math.max(notSharedText.advanceWidth, mixedText.advanceWidth)) + EaStyle.Sizes.fontPixelSize * 2.5

    component StateRow: EaElements.RadioButton {
        width: menu.rowWidth
        property bool choosable: true
        property bool selected: false
        property bool active: true
        signal chosen

        implicitHeight: AppSizes.legendRowHeight
        padding: 0
        autoExclusive: false
        checkable: choosable
        allowed: active
        enabled: active
        checked: selected
        onClicked: chosen()
    }

    Column {
        id: layout

        padding: AppSizes.listItemPadding
        spacing: EaStyle.Sizes.comboBoxHeight - AppSizes.legendRowHeight

        StateRow {
            objectName: "parameters.sharedHeader.shared"
            text: qsTr("Shared · all %1").arg(menu.shown.length)
            active: menu.shown.length > 0
            selected: menu.shown.length > 0 && menu.notSharedCount === 0
            onChosen: menu.apply(true)
        }
        StateRow {
            objectName: "parameters.sharedHeader.notShared"
            text: qsTr("Not shared · all %1").arg(menu.shown.length)
            active: menu.shown.length > 0
            selected: menu.shown.length > 0 && menu.sharedCount === 0
            onChosen: menu.apply(false)
        }
        StateRow {
            objectName: "parameters.sharedHeader.mixed"
            text: qsTr("Mixed · %1 shared · %2 not shared").arg(menu.sharedCount).arg(menu.notSharedCount)
            choosable: false
            active: menu.sharedCount > 0 && menu.notSharedCount > 0
            selected: active
        }
    }
}
