// SPDX-License-Identifier: BSD-3-Clause
pragma Singleton

import QtQuick
import edi.app

import EasyApplication.Gui.Elements as EaElements

// Every field's title the same way (edi ADR-0017 §5): the base's ParamTextField and ParamComboBox each draw
// their `shortPrettyName` as a label with no width, the text field's right-aligned, the combo box's inset from
// the left by its content label's padding. `align` sets them all the same way: left, starting at the box's left
// edge (owner, 2026-12-06: every title aligned with its box, app-wide), as wide as the field, ending in "…" when
// longer, so no title runs past its field or over a neighbour. The vertical gap, font and colour are the base's
// and the same for both. The base names the label nowhere, so it is found as the field's child whose text is the
// name.
QtObject {
    id: titles

    function align(field) {
        ApplicationInfo.alignFieldTitle(field, child => {
            child.anchors.leftMargin = 0;
            child.leftPadding = 0;
        }, child => {
            child.width = Qt.binding(() => field.width);
        });
    }
}
