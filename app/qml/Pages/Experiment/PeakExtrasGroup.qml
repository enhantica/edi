// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Globals as EaGlobals
import EasyApplication.Gui.Elements as EaElements

import edi.app

// `peak_profile` in Extras: the profile window `cutoff_widths`, a calculation setting rather than
// a profile parameter, in a group of its own category's name; the profile stays in Basic (PeakGroup). Beside
// it, Set automatically — no automatic cutoff exists yet, so it is disabled, with a tooltip saying so (edi
// ADR-0017 §4). Field and button take half the row each, their bottoms aligned.
EaElements.GroupRow {
    id: group
    spacing: AppSizes.inputSpacing

    property ExperimentViewModel experiment: null

    ValueField {
        id: cutoffField
        objectName: "peak_profile.cutoff_widths"
        uid: "peak_profile.cutoff_widths"
        fieldValue: group.experiment ? group.experiment.cutoffFwhm : ""
        accepts: "number"
        onCommitted: text => group.experiment.cutoffFwhm = Number(text)
    }

    // A disabled button takes no hover, so its tooltip hangs on the item around it. The button is exactly as
    // tall as the field's box (the field less its title inset) and shares its bottom, so top and bottom line
    // up: the base sizes a text field's box by its text and padding and a sidebar button by a fixed token,
    // which differ (edi ADR-0017 §4).
    Item {
        width: autoButton.width
        height: autoButton.height
        anchors.bottom: parent.bottom

        EaElements.SideBarButton {
            id: autoButton
            height: cutoffField.height - cutoffField.topInset
            objectName: "peak_profile.cutoff_widths.auto"
            enabled: false
            fontIcon: "ed:estimate-automatically"
            text: qsTr("Set automatically")
            ToolTip.text: qsTr("Not available yet: enter the cutoff yourself")
        }
    }
}
