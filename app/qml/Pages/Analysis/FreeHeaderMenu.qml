// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements

import edi.app

// The "free" column title's menu, in the parameter menu's style: whether the rows the filters show are all free, all
// fixed or mixed, and Free or Fixed to make them so at once, one Undo step (the owner, 2026-10-11). Mixed is a state,
// never a choice. Rows a fit cannot vary (a setup value, a coordinate the symmetry fixes) are not counted unless they are
// free, a flag set before a change that blocked them, which Fixed clears and the counts include.
EaElements.Menu {
    id: menu
    objectName: "parameters.freeHeader.menu"

    property ProjectViewModel project: null
    property ParameterFilterModel filter: null

    // Counts every change of the rows the filters show (a filter, rows that come or go, a scan experiment switch), as
    // the table's selection follows them (ParametersGroup): reading a row of the filter model does not follow them.
    property int membership: 0

    // The shown rows that can be fitted, as the filter model has them now: what Free sets.
    function fittableRows() {
        return ApplicationInfo.parameterFreeRows(true);
    }

    // The shown rows that are free, fittable or not: Fixed clears a flag set before a change that blocked it too.
    function freeRows() {
        return ApplicationInfo.parameterFreeRows(false);
    }

    // The shown rows the menu acts on: those that can be fitted and those still free, what Free and Fixed between them
    // set, as the filter model has them now.
    function actedRows() {
        return ApplicationInfo.parameterActedRows();
    }

    // The rows acted on, how many of them are free and how many can be fitted. Reading each row's `free` keeps it live.
    // The counts are used, not only read: the compiled binding drops a read whose value is unused (`void x`), and with
    // it the dependency.
    readonly property var shown: menu.visible && menu.membership >= 0 ? menu.actedRows() : []
    readonly property int freeCount: ApplicationInfo.parameterFreeCount()
    readonly property int fixedCount: shown.length - freeCount
    readonly property int fittableCount: ApplicationInfo.parameterFittableCount()

    // Free or Fixed acts on the rows shown when it is chosen.
    function apply(free) {
        ApplicationInfo.applyParametersFree(free);
    }

    Connections {
        target: menu.filter
        function onRowsInserted() {
            ApplicationInfo.parameterMenuMembershipChanged();
        }
        function onRowsRemoved() {
            ApplicationInfo.parameterMenuMembershipChanged();
        }
        function onModelReset() {
            ApplicationInfo.parameterMenuMembershipChanged();
        }
        function onLayoutChanged() {
            ApplicationInfo.parameterMenuMembershipChanged();
        }
    }
    Connections {
        target: menu.project
        function onCurrentExperimentIndexChanged() {
            ApplicationInfo.parameterMenuMembershipChanged();
        }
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
    width: Math.max(freeRow.implicitWidth, fixedRow.implicitWidth, mixedRow.implicitWidth)
    padding: 0
    // The base menu sets its own vertical padding, which `padding` does not replace.
    verticalPadding: 0

    // Keep the content margins inside the full-width clickable rows. A tutorial arrow can reach a row from
    // outside the menu without crossing its frame or covering another row.
    component StateRow: EaElements.RadioButton {
        property bool choosable: true
        property bool selected: false
        property bool active: true
        signal chosen

        // One text line high: the button's own height counts its touch area, which would widen the top and bottom
        // margins past the sides'.
        implicitHeight: AppSizes.legendRowHeight
        width: menu.availableWidth
        padding: 0
        leftPadding: AppSizes.listItemPadding
        rightPadding: AppSizes.listItemPadding
        autoExclusive: false
        checkable: choosable
        allowed: active
        enabled: active
        checked: selected
        onClicked: chosen()
    }

    Column {
        topPadding: AppSizes.listItemPadding
        bottomPadding: AppSizes.listItemPadding
        spacing: EaStyle.Sizes.comboBoxHeight - AppSizes.legendRowHeight

        StateRow {
            id: freeRow
            objectName: "parameters.freeHeader.free"
            text: qsTr("Free · all %1").arg(menu.shown.length)
            active: menu.fittableCount > 0
            selected: menu.shown.length > 0 && menu.fixedCount === 0
            onChosen: menu.apply(true)
        }
        StateRow {
            id: fixedRow
            objectName: "parameters.freeHeader.fixed"
            text: qsTr("Fixed · all %1").arg(menu.shown.length)
            active: menu.shown.length > 0
            selected: menu.shown.length > 0 && menu.freeCount === 0
            onChosen: menu.apply(false)
        }
        StateRow {
            id: mixedRow
            objectName: "parameters.freeHeader.mixed"
            text: qsTr("Mixed · %1 free · %2 fixed").arg(menu.freeCount).arg(menu.fixedCount)
            choosable: false
            active: menu.freeCount > 0 && menu.fixedCount > 0
            selected: active
        }
    }
}
