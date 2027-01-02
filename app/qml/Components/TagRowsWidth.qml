// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick

import edi.app

// The width of the widest tag row a catalogue shows on one line, measured with the chips themselves, so a list can be
// made wide enough for it, or let its tags wrap where it cannot. Each chip is made once, not once for every row with it:
// the examples' rows have over five hundred, and the Project page waited for them when a project opened.
Item {
    id: measure

    property ExampleListModel model: null
    readonly property int count: model?.count ?? 0
    property int made: 0
    readonly property real widest: {
        let widest = 0;
        if (made < chips.model.length)
            return widest;
        for (const row of model?.chipRows ?? [])
            widest = Math.max(widest, row.places.reduce((sum, chip) => sum + (chips.itemAt(chip)?.width ?? 0), (row.places.length - 1) * AppSizes.fieldSpacing / 2));
        return widest;
    }

    visible: false

    Repeater {
        id: chips
        model: measure.model?.chips ?? []
        onItemAdded: ++measure.made
        onItemRemoved: --measure.made
        delegate: TagChip {
            required property var modelData
            icon: modelData.glyph
            label: modelData.label
        }
    }
}
