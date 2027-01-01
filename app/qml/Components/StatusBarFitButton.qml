// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle

import edi.app

// The status bar's Fit button, in its right corner (the owner, 2026-10-26): from any page, it fits the project and reads
// Fit, Continue, Refit or Stop, with the matching icon; a click while a fit runs stops it. Black with white text in light mode
// and the other way round in dark mode while it can act, its background the accent on hover
// (AppColors.fitButtonBackground); otherwise it looks like Reset and Follow. It keeps its word when the bar runs short of
// room.
StatusBarButton {
    id: control

    property FitViewModel fit: null
    // A data load the bar shows: the button stops it, before a fit that runs as well.
    property bool loading: false
    // The same while a save copies a scan's files.
    property bool saving: false
    signal stopLoad
    // Fit with nothing free: the bar says so, and offers the fit in auto mode where it can run (the owner, 2026-12-14).
    signal autoFitAsked

    // Waiting for collection data to download counts as running: Stop ends the wait (edi ADR-0069).
    readonly property bool running: fit !== null && fit.action === "stop"

    operation: loading ? "stopLoad" : running ? "stopFit" : "fit"
    clickable: loading || (fit !== null && (running || !fit.userFitLocked && (fit.available || fit.nothingSelected)))
    // With nothing selected a click offers Auto fit, so the button shows Auto fit's wand (the owner, 2026-12-14).
    readonly property bool offersAutoFit: fit !== null && !fit.available && fit.nothingSelected && fit.autoFitOffered
    // Stop, for a fit or a data read, takes the place of the wand.
    readonly property bool showsWand: operation === "fit" && offersAutoFit
    keyIcon: showsWand ? "ed:estimate-automatically" : operation !== "fit" ? "ed:stop-assistant-work" : "ed:fit"
    // Every state's icon smaller than the word and further from the frame's left end (the owner, 2026-11-16); the
    // wand is drawn finer than the other icons, so it is a little larger (the owner, 2026-12-14).
    smallIcon: true
    iconPixelSize: showsWand ? Math.round(EaStyle.Sizes.fontPixelSize * 1.1) : EaStyle.Sizes.smallIconPixelSize
    iconLeftPadding: Math.round(font.pixelSize * 0.8)
    // Refit while a scan's results are outdated: every file again from the template (the owner, 2026-10-26).
    valueText: loading ? qsTr("Stop") : fit !== null && fit.waitingForData ? qsTr("Downloading… Stop") : running ? qsTr("Stop") : fit !== null && fit.action === "refit" ? qsTr("Refit") : fit !== null && fit.action === "continue" ? qsTr("Continue") : qsTr("Fit")
    iconColor: clickable ? AppColors.fitButtonForeground : EaStyle.Colors.themeForegroundDisabled
    frameColor: clickable ? AppColors.fitButtonBackground : AppColors.statusButtonBackground
    frameHoverColor: clickable ? EaStyle.Colors.themeAccent : frameColor
    // No border while it can act, so its hover is the accent alone, without a ring.
    outlined: !clickable
    tintsOnHover: !clickable
    // Shown only while tool tips are on, as every tool tip is.
    // Why it cannot fit, when it cannot (no free parameter, no measured data).
    ToolTip.text: fit !== null && !clickable && fit.userFitLocked ? qsTr("The assistant is working: wait for it to finish, or stop it, before you fit") : fit !== null && !clickable && fit.unavailableReason !== "" ? fit.unavailableReason : saving ? qsTr("Stop the save: nothing is written") : loading ? qsTr("Stop loading the data") : running ? qsTr("Stop the fit") : fit !== null && !fit.available ? (fit.autoFitOffered ? qsTr("Nothing is selected: select the parameters to fit, or let Auto fit choose them") : qsTr("Nothing is selected: select the parameters to fit")) : qsTr("Fit the free parameters")
    onClicked: loading ? stopLoad() : running ? fit.cancel() : !fit.available && fit.nothingSelected ? autoFitAsked() : fit.start()
}
