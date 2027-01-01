// SPDX-License-Identifier: BSD-3-Clause
import QtQuick

import edi.app

// A row's Instrument file cell in Experiments and Banks (edi ADR-0129): the loaded file's name as a selector, else
// Load, each opening the instrument menu; empty for an experiment without an instrument resolution.
Item {
    id: cell

    property int horizontalAlignment: Text.AlignLeft
    // The table's part of the object names, and the row's index.
    property string prefix: ""
    property int rowIndex: -1
    property ExperimentViewModel experiment: null
    property bool holds: false
    property bool arrowOnly: false
    // The row stands a moment longer than its experiment when the project closes, and `holds` with it: the cell is
    // empty then.
    readonly property string file: experiment ? experiment.instrumentFile : ""
    readonly property bool shows: holds && experiment !== null
    signal menuRequested(Item anchor)

    height: parent ? parent.height : 0

    TableFileSelector {
        id: selector
        objectName: `${cell.prefix}.instrument.${cell.rowIndex}`
        visible: cell.shows && !cell.arrowOnly && cell.file !== ""
        x: AppSizes.tableCellMargin
        height: parent.height
        maxWidth: cell.width - 2 * AppSizes.tableCellMargin
        file: cell.file
        onClicked: cell.menuRequested(selector)
    }
    LoadCellButton {
        objectName: `${cell.prefix}.loadInstrument.${cell.rowIndex}`
        anchors.fill: parent
        visible: cell.shows && (cell.arrowOnly || cell.file === "")
        text: cell.arrowOnly ? "" : qsTr("Load")
        arrowOnly: cell.arrowOnly
        accessibleName: cell.arrowOnly ? qsTr("Load an instrument file") : text
        toolTip: cell.arrowOnly && cell.file !== "" ? cell.file : cell.arrowOnly ? qsTr("Load an instrument file") : qsTr("Without a file, you enter the instrument values yourself")
        onClicked: anchor => cell.menuRequested(anchor)
    }
}
