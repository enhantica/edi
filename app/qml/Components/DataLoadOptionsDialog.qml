// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements
import EasyApplication.Gui.Components as EaComponents

import edi.app

// Loading measured data (edi ADR-0117): after the files are read and before their data goes into the experiments, one
// popup asks only what the files cannot supply (the wavelength, the d-to-TOF conversion, for the experiments that lack
// it), then offers the three automatic starting steps as plain check boxes, each checked on every load (the owner,
// 2026-11-30), each with one line saying what it does: the excluded regions (the low-angle direct beam the detector
// found, listed per file and editable), the background (ADR-0040) and the scale (ADR-0094). OK applies everything with
// the data as one undo step; Cancel loads nothing. It follows the datasets choice dialog of the Experiment page.
AppDialog {
    id: dialog
    objectName: "dataLoad.options"

    readonly property ProjectViewModel project: Session.project
    // The question as the project asked it (ProjectViewModel::dataLoadQuestion): files, experiments, essentials
    // (each naming the files it is for), regions and whether the detector applies to this data.
    property var question: ({})
    readonly property var experiments: question.experiments ?? []
    readonly property var essentials: question.essentials ?? []
    readonly property bool detector: question.detector === true
    readonly property bool backgroundAuto: experiments.length > 0 && experiments.every(e => e.backgroundAuto === true)
    // Loading the single file, or the batch, into the experiment(s).
    readonly property string loadingText: {
        const files = question.files ?? [];
        if (files.length === 0 || experiments.length === 0)
            return "";
        if (files.length === 1)
            return qsTr("Loading %1 into %2").arg(files[0]).arg(experiments[0].name);
        return qsTr("Loading %n file(s) into %1", "", files.length).arg(experiments.length === 1 ? experiments[0].name : qsTr("%n experiment(s)", "", experiments.length));
    }
    readonly property bool acceptable: essentialsOk && (!regionsBox.checked || regionsOk)

    // The essential values as typed, each checked by the project against every experiment that lacks it, as the Main
    // tab checks a value; OK waits for every one.
    property var essentialTexts: ({})
    property var essentialRefusals: ({})
    readonly property bool essentialsOk: essentials.every(e => (essentialRefusals[e.item] ?? "") === "" && String(essentialTexts[e.item] ?? "").trim() !== "")
    function checkEssential(item, text) {
        const texts = Object.assign({}, essentialTexts);
        texts[item] = text;
        essentialTexts = texts;
        const refusals = Object.assign({}, essentialRefusals);
        const value = Number(text);
        refusals[item] = text.trim() === "" ? "" : !isFinite(value) ? qsTr("Enter a number") : project !== null ? project.essentialValueRefusal(item, value) : "";
        essentialRefusals = refusals;
    }

    // The detected regions as an editable suggestion, per file: start and end fields, Remove.
    ListModel {
        id: regions
    }
    readonly property bool regionsOk: {
        for (let i = 0; i < regions.count; ++i) {
            const row = regions.get(i);
            if (!(isFinite(row.start) && isFinite(row.end) && row.start < row.end))
                return false;
        }
        return true;
    }

    function openFor(asked) {
        question = asked;
        regions.clear();
        for (const region of asked.regions ?? [])
            regions.append({
                "file": region.file,
                "experiment": region.experiment,
                "start": Number(region.start),
                "end": Number(region.end)
            });
        // Prefilled with the experiment's current value (the start value it was built with when nothing set it), to
        // confirm or replace; selected on focus so typing replaces it.
        const texts = {};
        const refusals = {};
        for (const value of asked.essentials ?? []) {
            texts[value.item] = value.value > 0 ? NumberText.plain(value.value, 10) : "";
            refusals[value.item] = "";
        }
        essentialTexts = texts;
        essentialRefusals = refusals;
        // Every step on, on every load (the owner, 2026-11-30).
        regionsBox.checked = true;
        backgroundBox.checked = true;
        scaleBox.checked = true;
        for (const value of asked.essentials ?? [])
            checkEssential(value.item, texts[value.item]);
        answered = false;
        open();
    }
    // Whether OK or Cancel answered; a close by any other way (Escape, the window) cancels the load too.
    property bool answered: false

    Connections {
        target: dialog.project
        function onDataLoadQuestionChanged() {
            const asked = dialog.project.dataLoadQuestion;
            if (asked && asked.files !== undefined && asked.files.length > 0)
                dialog.openFor(asked);
            else if (dialog.opened)
                dialog.close();
        }
    }
    // The Settings switch, handed to every project (Preferences, Projects).
    Binding {
        target: dialog.project
        property: "askDataLoadOptions"
        value: Preferences.askDataLoadOptions
        when: dialog.project !== null
    }

    title: qsTr("Load measured data")
    standardButtons: Dialog.Ok | Dialog.Cancel
    contentWidth: AppSizes.messagesDialogContentWidth
    contentHeight: column.implicitHeight
    onAcceptableChanged: {
        const ok = dialog.standardButton(Dialog.Ok);
        if (ok)
            ok.enabled = dialog.acceptable;
    }
    onOpened: {
        const ok = dialog.standardButton(Dialog.Ok);
        if (ok)
            ok.enabled = dialog.acceptable;
    }
    onAccepted: {
        answered = true;
        const chosen = [];
        for (const value of essentials)
            chosen.push({
                "item": value.item,
                "value": Number(essentialTexts[value.item])
            });
        const kept = [];
        for (let i = 0; i < regions.count; ++i) {
            const row = regions.get(i);
            kept.push({
                "file": row.file,
                "start": row.start,
                "end": row.end
            });
        }
        if (project !== null)
            project.applyDataLoad({
                "essentials": chosen,
                "excludedRegions": regionsBox.checked,
                "regions": kept,
                "background": backgroundBox.checked,
                "scale": scaleBox.checked
            });
    }
    onRejected: {
        answered = true;
        if (project !== null)
            project.cancelDataLoad();
    }
    onClosed: if (!answered && project !== null)
        project.cancelDataLoad()

    Column {
        id: column
        width: dialog.contentWidth
        spacing: EaStyle.Sizes.fontPixelSize * 0.5

        EaElements.Label {
            objectName: "dataLoad.loading"
            width: column.width
            wrapMode: Text.Wrap
            text: dialog.loadingText
        }

        // The values the files cannot supply, first (ADR-0117 §1): for the experiments that lack them.
        EaElements.Label {
            visible: dialog.essentials.length > 0
            width: column.width
            wrapMode: Text.Wrap
            topPadding: EaStyle.Sizes.fontPixelSize * 0.5
            text: dialog.essentials.length === 1 ? qsTr("The file does not say the %1. Enter it:").arg(dialog.essentials[0].label.toLowerCase()) : qsTr("The file does not say these values. Enter them:")
        }
        Repeater {
            model: dialog.essentials
            delegate: Column {
                id: essentialRow
                required property var modelData
                readonly property string refusal: dialog.essentialRefusals[modelData.item] ?? ""
                // The files the value is for, when the batch has others that know it.
                readonly property var forFiles: modelData.files ?? []
                width: column.width
                spacing: EaStyle.Sizes.fontPixelSize * 0.25

                Row {
                    spacing: EaStyle.Sizes.fontPixelSize * 0.5
                    EaElements.Label {
                        anchors.verticalCenter: parent.verticalCenter
                        text: essentialRow.modelData.label
                    }
                    EaElements.TextField {
                        objectName: `dataLoad.essential.${essentialRow.modelData.item}`
                        width: Math.round(EaStyle.Sizes.fontPixelSize * 8)
                        height: AppSizes.toolbarControlSize
                        text: dialog.essentialTexts[essentialRow.modelData.item] ?? ""
                        onTextChanged: if (text !== (dialog.essentialTexts[essentialRow.modelData.item] ?? ""))
                            dialog.checkEssential(essentialRow.modelData.item, text)
                        onActiveFocusChanged: if (activeFocus)
                            selectAll()
                        Component.onCompleted: if (dialog.essentials.length > 0 && essentialRow.modelData.item === dialog.essentials[0].item)
                            forceActiveFocus()
                    }
                    EaElements.Label {
                        anchors.verticalCenter: parent.verticalCenter
                        text: essentialRow.modelData.unit
                    }
                    EaElements.Label {
                        anchors.verticalCenter: parent.verticalCenter
                        visible: (dialog.question.files ?? []).length > 1 && essentialRow.forFiles.length > 0
                        color: EaStyle.Colors.themeForegroundDisabled
                        text: qsTr("for %1").arg(essentialRow.forFiles.join(", "))
                    }
                }
                EaElements.Label {
                    visible: essentialRow.refusal !== ""
                    width: column.width
                    wrapMode: Text.Wrap
                    color: EaStyle.Colors.red
                    text: essentialRow.refusal
                }
            }
        }

        // The automatic steps, in the order they apply (the owner, 2026-11-30): regions, background, scale.
        EaElements.CheckBox {
            id: regionsBox
            objectName: "dataLoad.excludedRegions"
            width: column.width
            topPadding: EaStyle.Sizes.fontPixelSize * 0.5
            text: qsTr("Automatic excluded regions")
        }
        EaElements.Label {
            width: column.width
            wrapMode: Text.Wrap
            leftPadding: EaStyle.Sizes.fontPixelSize * 2
            color: EaStyle.Colors.themeForegroundDisabled
            text: !dialog.detector ? qsTr("Detected for constant-wavelength powder data only; checked, the new data starts without excluded regions") : regions.count === 0 ? qsTr("No direct-beam region found at the lowest angles; checked, the new data starts without excluded regions") : qsTr("The direct beam at the lowest angles, where the pattern begins far above its level and falls to it; edit or remove the suggestion")
        }
        Repeater {
            model: regions
            delegate: Row {
                id: regionRow
                required property int index
                required property string file
                required property string experiment
                required property real start
                required property real end
                readonly property bool good: isFinite(start) && isFinite(end) && start < end
                leftPadding: EaStyle.Sizes.fontPixelSize * 2
                spacing: EaStyle.Sizes.fontPixelSize * 0.5
                enabled: regionsBox.checked

                EaElements.Label {
                    visible: (dialog.question.files ?? []).length > 1
                    anchors.verticalCenter: parent.verticalCenter
                    text: regionRow.experiment
                }
                EaElements.Label {
                    anchors.verticalCenter: parent.verticalCenter
                    text: qsTr("From")
                }
                EaElements.TextField {
                    objectName: `dataLoad.region.${regionRow.index}.start`
                    width: Math.round(EaStyle.Sizes.fontPixelSize * 5)
                    height: AppSizes.toolbarControlSize
                    text: NumberText.plain(regionRow.start, 6)
                    onEditingFinished: regions.setProperty(regionRow.index, "start", Number(text))
                }
                EaElements.Label {
                    anchors.verticalCenter: parent.verticalCenter
                    text: qsTr("to")
                }
                EaElements.TextField {
                    objectName: `dataLoad.region.${regionRow.index}.end`
                    width: Math.round(EaStyle.Sizes.fontPixelSize * 5)
                    height: AppSizes.toolbarControlSize
                    text: NumberText.plain(regionRow.end, 6)
                    onEditingFinished: regions.setProperty(regionRow.index, "end", Number(text))
                }
                EaElements.Label {
                    anchors.verticalCenter: parent.verticalCenter
                    visible: !regionRow.good
                    color: EaStyle.Colors.red
                    text: qsTr("end before start")
                }
                EaComponents.ListViewButton {
                    objectName: `dataLoad.region.${regionRow.index}.remove`
                    anchors.verticalCenter: parent.verticalCenter
                    horizontalAlignment: Text.AlignHCenter
                    fontIcon: "minus-circle"
                    ToolTip.text: qsTr("Remove this region")
                    onClicked: regions.remove(regionRow.index)
                }
            }
        }

        EaElements.CheckBox {
            id: backgroundBox
            objectName: "dataLoad.background"
            width: column.width
            topPadding: EaStyle.Sizes.fontPixelSize * 0.5
            text: qsTr("Automatic background")
        }
        EaElements.Label {
            width: column.width
            wrapMode: Text.Wrap
            leftPadding: EaStyle.Sizes.fontPixelSize * 2
            color: EaStyle.Colors.themeForegroundDisabled
            text: dialog.backgroundAuto ? qsTr("Estimated from the new data outside the excluded regions; unchecked, the points stay as they are and count as the estimate for the new data") : qsTr("Estimated from the new data outside the excluded regions, and kept estimated as the data or settings change")
        }

        EaElements.CheckBox {
            id: scaleBox
            objectName: "dataLoad.scale"
            width: column.width
            topPadding: EaStyle.Sizes.fontPixelSize * 0.5
            text: qsTr("Automatic scale")
        }
        EaElements.Label {
            width: column.width
            wrapMode: Text.Wrap
            leftPadding: EaStyle.Sizes.fontPixelSize * 2
            color: EaStyle.Colors.themeForegroundDisabled
            text: qsTr("Brings the calculated pattern to the data's level by matching the peak heights")
        }
    }
}
