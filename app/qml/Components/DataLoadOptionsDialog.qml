// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements
import EasyApplication.Gui.Components as EaComponents

import edi.app

// Loading measured data (edi ADR-0126): after the files are read and before their data goes into the experiments, one
// popup asks only what the files cannot supply (the wavelength, the d-to-TOF conversion, for the experiments that lack
// it), in one row of the sidebar's own fields, then offers the three automatic starting steps as plain check boxes,
// each checked on every load (the owner, 2026-11-30), each with at most two lines saying what it does and where it is
// changed later (the owner, 2026-12-03): the excluded regions (the low-angle direct beam the detector found, added as
// found), the background (ADR-0040) and the scale (ADR-0094). OK applies everything with the data as one undo step;
// Cancel loads nothing. It follows the datasets choice dialog of the Experiment page.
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
    // Time-of-flight data: the detector finds the pattern's noisy ends, not a direct beam.
    readonly property bool timeOfFlight: experiments.length > 0 && experiments.every(e => e.constantWavelength !== true)
    // Single-crystal data offers the scale only: no regions and no background to set on load (the owner, 2026-12-03).
    readonly property bool powder: experiments.length === 0 || experiments.some(e => e.powder === true)
    readonly property bool backgroundAuto: experiments.length > 0 && experiments.every(e => e.backgroundAuto === true)
    readonly property bool acceptable: essentialsOk

    // The essential values as typed, each checked by the project against every experiment that lacks it, as the Main
    // tab checks a value; OK waits for every one.
    property var essentialTexts: ({})
    property var essentialRefusals: ({})
    // An optional value (an X-ray tube's second line) may stay empty.
    readonly property bool essentialsOk: essentials.every(e => (essentialRefusals[e.item] ?? "") === "" && (e.optional === true || String(essentialTexts[e.item] ?? "").trim() !== ""))
    // Every field is checked again whenever one changes: the X-ray pair is valid or not only together.
    function checkEssential(item, text) {
        const texts = Object.assign({}, essentialTexts);
        texts[item] = text;
        essentialTexts = texts;
        const draft = [];
        const refusals = {};
        for (const e of essentials) {
            const typed = String(texts[e.item] ?? "").trim();
            refusals[e.item] = "";
            if (typed === "")
                continue;
            if (!isFinite(Number(typed)))
                refusals[e.item] = qsTr("Enter a number");
            else
                draft.push({
                    "item": e.item,
                    "value": Number(typed)
                });
        }
        const checked = project !== null ? project.essentialDraftRefusals(draft) : ({});
        for (const key in checked)
            if (refusals[key] === "")
                refusals[key] = checked[key];
        essentialRefusals = refusals;
    }
    // The refusals of the typed values, each named by its field's title when there are several fields.
    readonly property string essentialsRefusal: essentials.filter(e => (essentialRefusals[e.item] ?? "") !== "").map(e => essentials.length > 1 ? `${Session.label(e.item)}: ${essentialRefusals[e.item]}` : essentialRefusals[e.item]).join("\n")

    // The detected regions, per file, added as found: the data is not shown here, so they are changed in the sidebar's
    // Excluded regions group (the owner, 2026-12-03).
    readonly property var regions: question.regions ?? []

    function openFor(asked) {
        question = asked;
        // Prefilled with the experiment's current value (the start value it was built with when nothing set it), to
        // confirm or replace; selected on focus so typing replaces it.
        const texts = {};
        const refusals = {};
        for (const value of asked.essentials ?? []) {
            // The plain number, so the text the check reads is the number shown (not 7.00×10³).
            texts[value.item] = value.present === true ? String(Number(value.value)) : "";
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
    // The Settings switch, handed to every project (Preferences, Projects). A lesson always asks: its steps say which
    // boxes to keep, and the user's switch is left as it is.
    Binding {
        target: dialog.project
        property: "askDataLoadOptions"
        value: Preferences.askDataLoadOptions || AppState.tutorialRunning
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
        if (ok) {
            // A lesson's card points at it.
            ok.objectName = "dataLoad.options.ok";
            ok.enabled = dialog.acceptable;
        }
    }
    onAccepted: {
        answered = true;
        const chosen = [];
        for (const value of essentials)
            if (String(essentialTexts[value.item] ?? "").trim() !== "")
                chosen.push({
                    "item": value.item,
                    "value": Number(essentialTexts[value.item])
                });
        const kept = regions.map(region => ({
                    "file": region.file,
                    "start": Number(region.start),
                    "end": Number(region.end)
                }));
        if (project !== null)
            project.applyDataLoad({
                "essentials": chosen,
                "excludedRegions": dialog.powder && regionsBox.checked,
                "regions": kept,
                "background": dialog.powder && backgroundBox.checked,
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

        // The values the files cannot supply, first (ADR-0126 §1), for the experiments that lack them: one row of the
        // sidebar's fields, title above and unit inside, sharing the row equally from the check boxes' left edge, with no
        // heading above it (the owner, 2026-12-03).
        Row {
            id: essentialRow

            readonly property int boxes: Math.max(1, dialog.essentials.length)
            readonly property real boxWidth: (width - (boxes - 1) * spacing) / boxes

            // Lined up with the check boxes themselves (the owner, 2026-12-03); the scale box shows for every load.
            x: scaleBox.leftPadding
            width: column.width - x
            visible: dialog.essentials.length > 0
            spacing: AppSizes.inputSpacing

            Repeater {
                model: dialog.essentials
                delegate: EaElements.ParamTextField {
                    id: essentialField
                    required property var modelData
                    required property int index
                    readonly property string item: modelData.item

                    objectName: `dataLoad.essential.${item}`
                    width: essentialRow.boxWidth
                    parameter: ({
                            "value": dialog.essentialTexts[essentialField.item] ?? "",
                            "error": 0,
                            "enabled": true,
                            "fittable": false,
                            "shortPrettyName": Session.label(essentialField.item),
                            "units": Session.units(essentialField.item)
                        })
                    placeholderText: essentialField.modelData.optional === true ? qsTr("optional") : ""
                    warned: (dialog.essentialRefusals[item] ?? "") !== ""
                    onTextChanged: if (text !== (dialog.essentialTexts[item] ?? ""))
                        dialog.checkEssential(item, text)
                    onActiveFocusChanged: if (activeFocus)
                        selectAll()
                    Component.onCompleted: {
                        FieldTitles.align(essentialField);
                        if (index === 0)
                            forceActiveFocus();
                    }
                }
            }
        }
        EaElements.Label {
            visible: dialog.essentialsRefusal !== ""
            width: column.width
            wrapMode: Text.Wrap
            color: EaStyle.Colors.red
            text: dialog.essentialsRefusal
        }

        // The automatic steps, in the order they apply (the owner, 2026-11-30): regions, background, scale. Each says
        // in at most two lines, under its label's text, what it does and where it is changed afterwards.
        EaElements.CheckBox {
            id: regionsBox
            objectName: "dataLoad.excludedRegions"
            visible: dialog.powder
            width: column.width
            // A clear gap between the values and the steps (the owner, 2026-12-03).
            topPadding: dialog.essentials.length > 0 ? EaStyle.Sizes.fontPixelSize * 1.5 : 0
            text: qsTr("Automatic excluded regions")
        }
        StepNote {
            id: regionsNote
            visible: dialog.powder
            box: regionsBox
            objectName: "dataLoad.excludedRegions.note"
            text: !dialog.detector ? qsTr("Found for powder data only, so none is added. You can add regions in the sidebar's Excluded regions group.") : dialog.timeOfFlight ? (dialog.regions.length === 0 ? qsTr("No noisy ends found in the time-of-flight data, so none is added. You can add or estimate regions in the sidebar's Excluded regions group.") : qsTr("Excludes the noisy ends found in the time-of-flight data. You can remove, re-estimate or adjust them in the sidebar's Excluded regions group.")) : dialog.regions.length === 0 ? qsTr("No direct beam found at the lowest angles, so none is added. You can add or estimate regions in the sidebar's Excluded regions group.") : qsTr("Excludes the direct beam found at the lowest angles. You can remove, re-estimate or adjust it in the sidebar's Excluded regions group.")
        }

        EaElements.CheckBox {
            id: backgroundBox
            objectName: "dataLoad.background"
            visible: dialog.powder
            width: column.width
            topPadding: EaStyle.Sizes.fontPixelSize * 0.5
            text: qsTr("Automatic background")
        }
        StepNote {
            visible: dialog.powder
            box: backgroundBox
            objectName: "dataLoad.background.note"
            text: qsTr("Estimates the background from the new data and keeps it estimated. You can remove, re-estimate or adjust it in the sidebar's Background group.")
        }

        EaElements.CheckBox {
            id: scaleBox
            objectName: "dataLoad.scale"
            width: column.width
            topPadding: !dialog.powder && dialog.essentials.length > 0 ? EaStyle.Sizes.fontPixelSize * 1.5 : EaStyle.Sizes.fontPixelSize * 0.5
            text: qsTr("Automatic scale")
        }
        StepNote {
            box: scaleBox
            objectName: "dataLoad.scale.note"
            text: qsTr("Matches the calculated peak heights to the data. You can re-estimate or adjust it in the sidebar's Linked structures group.")
        }
    }

    // A step's note: grey, starting where its check box's label text starts, at most two lines.
    component StepNote: EaElements.Label {
        required property EaElements.CheckBox box
        readonly property real indent: box.leftPadding + (box.indicator ? box.indicator.width + box.spacing : 0)

        x: indent
        width: column.width - indent
        wrapMode: Text.Wrap
        maximumLineCount: 2
        elide: Text.ElideRight
        color: EaStyle.Colors.themeForegroundDisabled
    }
}
