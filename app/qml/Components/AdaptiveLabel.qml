// SPDX-License-Identifier: BSD-3-Clause
import QtQuick

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Components as EaComponents

import edi.app

// A fixed label in the widest of its forms that fits its width: the long text, else the short one, else its icon alone
// (the label registry, app/data/labels.tsv). It is never cut; while it shows another form, its tooltip holds the long
// text. The forms' widths come from the font alone, so a table can reserve a column for a label before it is made.
EaComponents.ListViewLabel {
    id: label

    // The registry row, and the token its forms depend on (an ADP's type). A caller may give the forms itself instead.
    property string key: ""
    property string variant: ""
    readonly property var forms: key !== "" ? Session.labelForms(key, variant) : ({})
    property string longText: forms.longText ?? ""
    property string shortText: forms.shortText ?? ""
    property string icon: forms.icon ?? ""

    // Each form's width with the label's padding; a missing form takes the next wider one's.
    readonly property real longWidth: Math.ceil(longMetrics.advanceWidth) + leftPadding + rightPadding
    readonly property real shortWidth: shortText !== "" ? Math.ceil(shortMetrics.advanceWidth) + leftPadding + rightPadding : longWidth
    readonly property real iconWidth: icon !== "" ? Math.ceil(iconGlyph.implicitWidth) + leftPadding + rightPadding : shortWidth

    // The form shown in `room` pixels: "long", "short" or "icon". With room for none, the narrowest there is. A text is
    // compared by its own width, not rounded up, so a label as wide as its text has room for it.
    function formFor(room: real): string {
        if (longMetrics.advanceWidth + leftPadding + rightPadding <= room + 0.5)
            return "long";
        if (shortText !== "" && shortMetrics.advanceWidth + leftPadding + rightPadding <= room + 0.5)
            return "short";
        if (icon !== "")
            return "icon";
        return shortText !== "" ? "short" : "long";
    }
    // The form is chosen on the next turn after the width or the forms change, never inside that change. A label no one
    // gives a width, as in a table not laid out yet, is as wide as its text and keeps the long form: with another one its
    // width would change, and it would choose again without end.
    property string form: "long"
    function choose() {
        const fits = form === "long" && implicitWidth <= width + 0.5;
        form = width > 0 && !fits ? formFor(width) : "long";
    }
    // A timer of the label's own, not Qt.callLater: a label destroyed in between (a table rebuilt after a fit) takes its
    // pending choice with it.
    Timer {
        id: chooser
        interval: 0
        onTriggered: label.choose()
    }
    // Qt keeps an unelided text where it was laid out while its padding was wider than the label: a table pads its last
    // column's header before widening the column, which left the header far from its values. Laid out again a turn later.
    Timer {
        id: relayout
        interval: 0
        onTriggered: label.forceLayout()
    }
    onWidthChanged: {
        chooser.restart();
        relayout.restart();
    }
    onLeftPaddingChanged: relayout.restart()
    onRightPaddingChanged: relayout.restart()
    onLongWidthChanged: chooser.restart()
    onShortWidthChanged: chooser.restart()
    onIconWidthChanged: chooser.restart()
    Component.onCompleted: choose()

    // A name with an index draws it below the line (FactorText); its room stays that of the plain text, which is wider.
    readonly property string plainText: form === "long" ? longText : form === "short" ? shortText : ""
    readonly property bool indexed: FactorText.has(plainText)
    textFormat: indexed ? Text.RichText : Text.PlainText
    text: indexed ? FactorText.rich(plainText) : plainText
    fullText: longText
    shortened: form !== "long"
    elide: Text.ElideNone

    TextMetrics {
        id: longMetrics
        font: label.font
        text: label.longText
    }
    TextMetrics {
        id: shortMetrics
        font: label.font
        text: label.shortText
    }
    // The icon in the label's place and colour, drawn only while it is the form shown.
    Text {
        id: iconGlyph
        visible: label.form === "icon"
        anchors.verticalCenter: parent.verticalCenter
        x: label.horizontalAlignment === Text.AlignLeft ? label.leftPadding : label.horizontalAlignment === Text.AlignRight ? label.width - label.rightPadding - width : (label.width - width) / 2
        font.family: EaStyle.Fonts.iconsFamily
        font.pixelSize: EaStyle.Sizes.smallIconPixelSize
        color: label.color
        text: label.icon
    }
}
