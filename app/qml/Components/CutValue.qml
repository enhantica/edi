// SPDX-License-Identifier: BSD-3-Clause
import QtQuick

import edi.app

// The text of a table cell too narrow for it and the mark after it (ValueMark), cut where the mark begins: a text input
// cuts its own only at its edge, under the mark. The host shows its own text in no colour meanwhile.
Item {
    id: cut

    required property TextInput host
    // Where the host's text line begins, from its top (ValueMark.lineTop).
    required property real lineTop
    property alias color: text.color

    Item {
        x: cut.host.leftPadding
        width: Math.max(0, cut.host.width - cut.host.leftPadding - cut.host.rightPadding)
        height: parent.height
        clip: true

        Text {
            id: text
            y: cut.lineTop
            font: cut.host.font
            text: cut.host.text
        }
    }
}
