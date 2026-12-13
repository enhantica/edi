// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Templates as T

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements

// What a dialog's choice or check box does, directly under it: in the hint role, starting where its label text starts (the owner,
// 2026-12-03 and 2026-12-10). It is shown whether or not its choice is taken, so the dialog keeps its height.
EaElements.Label {
    required property T.AbstractButton box
    readonly property real indent: box.leftPadding + ((box.contentItem as Text)?.leftPadding ?? 0)

    x: indent
    width: box.width - indent
    wrapMode: Text.Wrap
    color: EaStyle.Colors.textSecondary
    font.pixelSize: EaStyle.Sizes.textMinorPixelSize
}
