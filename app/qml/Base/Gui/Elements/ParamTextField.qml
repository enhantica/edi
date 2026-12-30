// SPDX-License-Identifier: BSD-3-Clause
// Pinned gui-components copy; edi terminology and units (ADR-0029). It has no menu of its own: a parameter opens the
// full parameter popup on a click (ParameterField; the owner, 2026-11-22), and a right click is left to the text field.
pragma ComponentBehavior: Bound
import QtQuick
import edi.app
import QtQuick.Templates as T
import QtQuick.Controls
import QtQuick.Controls.impl

import EasyApplication.Gui.Logic as EaLogic
import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements

EaElements.TextField {
    id: control

    property var parameter: {
        'value': 0.0,
        'error': 0.0,
        'enabled': true,
        'fittable': false,
        'fit': false,
        'category': '',
        'name': 'default',
        'prettyName': '',
        'shortPrettyName': '',
        'units': '',
        'url': '',
        'cifDict': ''
    }

    property var value: ApplicationInfo.parameterFieldValue(false)
    property var error: ApplicationInfo.parameterFieldValue(true)

    property bool fittable: parameter.fittable ?? false
    property bool fit: parameter.fit ?? false
    property string category: parameter.category ?? ''
    // The datablock-qualified name the menu shows, when the field's parameter has one.
    property string fullName: parameter.fullName ?? ''
    property string name: parameter.name ?? 'default'
    property string prettyName: parameter.prettyName ?? ''
    property string shortPrettyName: parameter.shortPrettyName ?? ''
    property string units: parameter.units ?? ''
    property string url: parameter.url ?? ''
    property string cifDict: parameter.cifDict ?? ''

    readOnly: !parameter.enabled ?? false

    // The room a caller keeps after the value for its mark (ParameterField's ValueMark), before the units.
    property real markSpace: 0
    readonly property real unitsSpace: unitsPlaceholder.width
    // What the gap before the units gives to a number that has no room beside it (ParameterField).
    readonly property real unitsGap: units !== '' ? EaStyle.Sizes.fontPixelSize * 0.5 : 0
    property real unitsGiven: 0
    rightPadding: unitsSpace + markSpace - unitsGiven
    topInset: control.shortPrettyName === '' ? 0 : EaStyle.Sizes.fontPixelSize * 1.5
    topPadding: topInset + padding

    // Shares the row's width with its siblings, a quarter of the font size apart (edi's AppSizes.inputSpacing).
    width: (EaStyle.Sizes.sideBarContentWidth - (parent.children.length - 1) * EaStyle.Sizes.fontPixelSize * 0.25) / parent.children.length

    // Match ParameterCell's idle overflow policy without changing active editing.
    horizontalAlignment: !activeFocus && contentWidth > width - leftPadding - rightPadding ? TextInput.AlignLeft : TextInput.AlignRight
    text: control.value
    font.bold: control.fit && enabled

    onAccepted: focus = false

    // Title
    EaElements.Label {
        anchors.right: parent.right
        rightPadding: unitsPlaceholder.rightPadding

        color: EaStyle.Colors.textTitle

        font.bold: false
        font.pixelSize: EaStyle.Sizes.textMinorPixelSize
        text: control.shortPrettyName
    }
    // Title

    // Units
    PlaceholderText {
        id: unitsPlaceholder

        x: control.width - width
        // One size smaller than the value, on the value's baseline.
        topPadding: control.topPadding + Math.round(valueMetrics.ascent - unitsMetrics.ascent)
        leftPadding: control.unitsGap
        rightPadding: EaStyle.Sizes.fontPixelSize * 0.75

        font.family: control.font.family
        font.pixelSize: EaStyle.Sizes.textMinorPixelSize
        font.bold: false
        color: EaStyle.Colors.textUnits

        text: control.units
        textFormat: Text.RichText
    }
    // Units
    FontMetrics {
        id: valueMetrics
        font.family: control.font.family
        font.pixelSize: EaStyle.Sizes.fontPixelSize
    }
    FontMetrics {
        id: unitsMetrics
        font.family: control.font.family
        font.pixelSize: EaStyle.Sizes.textMinorPixelSize
    }
}
