// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Components as EaComponents

// A row's enable switch: on in the accent colour, off in the minor grey (the owner, 2026-12-09). Not checkable, so a
// click never leaves the base's checked ink on it; `on` alone says its state.
EaComponents.ListViewButton {
    id: toggle

    property bool on: false

    checkable: false
    // No box in a table row, only the icon (the owner, 2026-12-08).
    background: Item {}
    horizontalAlignment: Text.AlignHCenter
    fontIcon: on ? "ed:enable-an-item" : "ed:disable-an-item"
    // The base takes its icon colour as a string.
    iconColor: String(!enabled ? EaStyle.Colors.themeForegroundDisabled : on ? EaStyle.Colors.themeAccent : EaStyle.Colors.themeForegroundMinor)
    Accessible.checkable: true
    Accessible.checked: on
}
