// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle

import edi.app

// The callout and the status bar share the same button size and keyboard actions.
Row {
    id: controls

    required property TutorialPanel tutorial
    property string namePrefix: "tutorial"
    property bool stopShown: true
    property bool round: false

    readonly property bool introducing: tutorial !== null && tutorial.introShown && !round
    // The buttons are those of the card seen. While it changes for the next one they stay as they are and only Stop
    // answers (edi ADR-0064).
    readonly property bool ending: tutorial !== null && tutorial.shownAtEnd && tutorial.offersKeep && !round
    readonly property bool canGoBack: tutorial !== null && tutorial.shownStep > tutorial.firstStep
    readonly property bool canGoOn: tutorial !== null && !tutorial.shownAtEnd
    readonly property bool answers: tutorial !== null && !tutorial.changing
    readonly property string stopTip: introducing ? qsTr("Close the tutorial (Esc)") : ending ? qsTr("Close the tutorial and its project") : tutorial && tutorial.shownAtEnd ? qsTr("Finish the tutorial (Esc)") : qsTr("Stop the tutorial (Esc)")
    readonly property string nextTip: introducing ? qsTr("Start the tutorial (Right arrow)") : ending ? qsTr("Keep working in this project") : qsTr("Next step (Right arrow)")

    spacing: Math.round(EaStyle.Sizes.fontPixelSize * 0.5)

    component TutorialButton: StatusBarButton {
        id: button

        anchors.verticalCenter: parent.verticalCenter
        frameHeight: Math.round(EaStyle.Sizes.toolButtonHeight * 0.75)
        smallIcon: true
        dropsWord: true
        showWord: false
        outlined: controls.round
        tintsOnHover: controls.round
        frameColor: controls.round ? AppColors.statusButtonBackground : "transparent"
        frameHoverColor: controls.round ? button.frameColor : AppColors.calloutButtonHover
        focusBorderColor: controls.round ? EaStyle.Colors.themeAccent : AppColors.calloutBorder
        emphasizePressAndFocus: !controls.round
        iconColor: controls.round ? button.clickable ? EaStyle.Colors.themeForeground : EaStyle.Colors.themeForegroundDisabled : Qt.alpha(AppColors.calloutHeader, button.clickable ? 1 : 0.45)
    }

    TutorialButton {
        objectName: controls.introducing ? "tutorial.close" : controls.ending ? "tutorial.discard" : `${controls.namePrefix}.stop`
        shown: controls.stopShown
        clickable: true
        keyIcon: "ed:close"
        ToolTip.text: controls.stopTip
        Accessible.name: controls.ending ? qsTr("Close tutorial") : qsTr("Stop")
        onClicked: controls.tutorial.stop()
    }
    TutorialButton {
        objectName: `${controls.namePrefix}.back`
        shown: true
        clickable: controls.canGoBack
        keyIcon: "ed:back"
        ToolTip.text: qsTr("Previous step (Left arrow)")
        Accessible.name: qsTr("Back")
        onClicked: if (controls.answers)
            controls.tutorial.back()
    }
    TutorialButton {
        objectName: controls.introducing ? "tutorial.start" : controls.ending ? "tutorial.keep" : `${controls.namePrefix}.next`
        shown: true
        clickable: controls.canGoOn || controls.ending
        keyIcon: controls.ending ? "ed:files-whose-fit-converged" : "ed:continue"
        ToolTip.text: controls.nextTip
        Accessible.name: controls.ending ? qsTr("Keep working") : qsTr("Next")
        onClicked: {
            if (!controls.answers)
                return;
            if (controls.ending)
                controls.tutorial.keepWorking();
            else
                controls.tutorial.forward();
        }
    }
}
