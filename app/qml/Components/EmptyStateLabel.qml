// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import edi.app

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements

// A page's or a panel's empty state ("No project yet", "No structure yet", "No assistant connected") and its connecting
// text: plain text in the second font family, three font units, extra light, centred and wrapped, in the title grey,
// information rather than a disabled control (the owner, 2026-12-12). One colour from this one component on every page
// and panel (the owner, 2026-12-21), a sidebar tab's note and a table's empty line included: those are `compact`, in the
// text font at `compactSize`; every chart's empty state uses it too (owner, 2026-10-11).
EaElements.Label {
    property bool compact: false
    property real compactSize: EaStyle.Sizes.fontPixelSize

    color: EaStyle.Colors.textTitle
    horizontalAlignment: Text.AlignHCenter
    wrapMode: Text.WordWrap
    font: compact ? Qt.font({
        "family": EaStyle.Fonts.fontFamily,
        "pixelSize": compactSize
    }) : ApplicationInfo.bundledFont(EaStyle.Fonts.secondFontFamily, EaStyle.Sizes.fontPixelSize * 3, "ExtraLight", Font.ExtraLight)
}
