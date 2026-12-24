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
    property dataLoadQuestion question
    readonly property list<dataLoadEssential> essentials: question.essentials
    readonly property bool detector: question.detector
    readonly property bool timeOfFlight: question.timeOfFlight
    readonly property bool powder: question.powder
    readonly property bool acceptable: essentialsOk

    // The essential values as typed, each checked by the project against every experiment that lacks it, as the Main
    // tab checks a value; OK waits for every one.
    property var essentialTexts: ({})
    property var essentialRefusals: ({})
    // An optional value (an X-ray tube's second line) may stay empty.
    readonly property bool essentialsOk: essentials.every(e => (essentialRefusals[e.item] ?? "") === "" && (e.optional === true || String(essentialTexts[e.item] ?? "").trim() !== ""))
    function checkEssential(item, text) {
        const texts = Object.assign({}, essentialTexts);
        texts[item] = text;
        checkEssentials(texts);
    }
    // The whole draft, as the X-ray pair is valid or not only together. The project checks again only the patterns whose
    // answers changed.
    function checkEssentials(texts) {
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
            else if (project !== null)
                draft.push(project.dataLoadAnswer(e.item, Number(typed)));
        }
        const checked = project !== null ? project.essentialDraftRefusals(draft) : [];
        for (const refusal of checked)
            if (refusals[refusal.item] === "")
                refusals[refusal.item] = refusal.message;
        essentialRefusals = refusals;
    }
    function essentialTitle(value) {
        const detector = value.bank !== "" && value.file !== "" ? qsTr("%1 of %2").arg(value.bank).arg(value.file) : value.bank + value.file;
        return detector === "" ? Session.label(value.name) : `${Session.label(value.name)}, ${detector}`;
    }
    // The refusals of the typed values, each named by its field's title when there are several fields.
    readonly property string essentialsRefusal: essentials.filter(e => (essentialRefusals[e.item] ?? "") !== "").map(e => essentials.length > 1 ? `${essentialTitle(e)}: ${essentialRefusals[e.item]}` : essentialRefusals[e.item]).join("\n")

    function openFor(asked) {
        question = asked;
        // Prefilled with the experiment's current value (the start value it was built with when nothing set it), to
        // confirm or replace; selected on focus so typing replaces it.
        const texts = {};
        for (const value of asked.essentials) {
            // The plain number, so the text the check reads is the number shown (not 7.00×10³).
            texts[value.item] = value.present === true ? String(Number(value.value)) : "";
        }
        // Every step on, on every load (the owner, 2026-11-30).
        regionsBox.checked = true;
        backgroundBox.checked = true;
        scaleBox.checked = true;
        // ADR-0069's preset for data from a collection or a web address (ADR-0130).
        copyBox.checked = asked.copy;
        checkEssentials(texts);
        answered = false;
        open();
    }
    // Whether OK or Cancel answered; a close by any other way (Escape, the window) cancels the load too.
    property bool answered: false

    Connections {
        target: dialog.project
        function onDataLoadQuestionChanged() {
            const asked = dialog.project.dataLoadQuestion;
            if (asked.active)
                dialog.openFor(asked);
            else if (dialog.visible) {
                // Answered elsewhere, also while the dialog is still opening: nothing is left to cancel.
                dialog.answered = true;
                dialog.close();
            }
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
    // The scale note, always shown, is longer than this line, so the dialog is as wide as its content already.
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
        if (project === null)
            return;
        const chosen = [];
        for (const value of essentials)
            if (String(essentialTexts[value.item] ?? "").trim() !== "")
                chosen.push(project.dataLoadAnswer(value.item, Number(essentialTexts[value.item])));
        project.applyDataLoad(chosen, dialog.powder && regionsBox.checked, dialog.powder && backgroundBox.checked, scaleBox.checked, !dialog.question.linkable || copyBox.checked);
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
        width: dialog.availableWidth
        spacing: EaStyle.Sizes.fontPixelSize * 0.5

        // The values the files cannot supply, first (ADR-0126 §1), for the experiments that lack them: one row of the
        // sidebar's fields, title above and unit inside, sharing the row equally from the check boxes' left edge, with no
        // heading above it (the owner, 2026-12-03). The banks of GSAS
        // files, one field each, can need more rows, which then scroll; with several files each title names its file.
        Flickable {
            id: essentialArea

            // Lined up with the check boxes themselves (the owner, 2026-12-03); the scale box shows for every load.
            x: scaleBox.leftPadding
            width: column.width - x
            height: Math.min(contentHeight, AppSizes.unit * 20)
            contentHeight: essentialRow.implicitHeight
            visible: dialog.essentials.length > 0
            interactive: contentHeight > height
            clip: interactive
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: EaElements.ScrollBar {
                id: essentialBar
                visible: essentialArea.interactive
                policy: ScrollBar.AsNeeded
            }
            function show(top: real, extent: real) {
                contentY = Math.max(0, Math.min(top, Math.max(contentY, top + extent - height)));
            }

            Grid {
                id: essentialRow

                readonly property int boxes: dialog.essentials.some(e => e.file !== "") ? 1 : Math.max(1, Math.min(3, dialog.essentials.length))
                columns: boxes
                readonly property real boxWidth: (width - (boxes - 1) * spacing) / boxes

                width: essentialArea.width - (essentialArea.interactive ? essentialBar.width : 0)
                spacing: AppSizes.inputSpacing

                Repeater {
                    model: dialog.essentials
                    delegate: EaElements.ParamTextField {
                        id: essentialField
                        required property dataLoadEssential modelData
                        required property int index
                        readonly property string item: modelData.item

                        objectName: `dataLoad.essential.${item}`
                        width: essentialRow.boxWidth
                        parameter: ({
                                "value": dialog.essentialTexts[essentialField.item] ?? "",
                                "error": 0,
                                "enabled": true,
                                "fittable": false,
                                "shortPrettyName": dialog.essentialTitle(essentialField.modelData),
                                "units": Session.units(essentialField.modelData.name)
                            })
                        placeholderText: essentialField.modelData.optional === true ? qsTr("optional") : ""
                        ToolTip.text: essentialField.modelData.file !== "" ? dialog.essentialTitle(essentialField.modelData) : ""
                        warned: (dialog.essentialRefusals[item] ?? "") !== ""
                        onTextChanged: if (text !== (dialog.essentialTexts[item] ?? ""))
                            dialog.checkEssential(item, text)
                        onActiveFocusChanged: if (activeFocus) {
                            selectAll();
                            essentialArea.show(essentialField.y, essentialField.height);
                        }
                        Component.onCompleted: {
                            FieldTitles.align(essentialField);
                            if (index === 0)
                                forceActiveFocus();
                        }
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
        ChoiceNote {
            id: regionsNote
            maximumLineCount: 2
            elide: Text.ElideRight
            visible: dialog.powder
            box: regionsBox
            objectName: "dataLoad.excludedRegions.note"
            text: !dialog.detector ? qsTr("Found for powder data only, so none is added. You can add regions in the sidebar's Excluded regions group.") : dialog.question.onlyUnmeasured ? (dialog.timeOfFlight ? qsTr("Adds no region for noisy ends. The points that were not measured are always excluded, whether or not this is checked.") : qsTr("Adds no region for the direct beam. The points that were not measured are always excluded, whether or not this is checked.")) : dialog.question.hasUnmeasured ? (dialog.timeOfFlight ? qsTr("Excludes the noisy ends found in the time-of-flight data. The points that were not measured are always excluded, whether or not this is checked.") : qsTr("Excludes the direct beam found at the lowest angles. The points that were not measured are always excluded, whether or not this is checked.")) : dialog.timeOfFlight ? (dialog.question.hasRegions ? qsTr("Excludes the noisy ends found in the time-of-flight data. You can remove, re-estimate or adjust them in the sidebar's Excluded regions group.") : qsTr("No noisy ends found in the time-of-flight data, so none is added. You can add or estimate regions in the sidebar's Excluded regions group.")) : dialog.question.hasRegions ? qsTr("Excludes the direct beam found at the lowest angles. You can remove, re-estimate or adjust it in the sidebar's Excluded regions group.") : qsTr("No direct beam found at the lowest angles, so none is added. You can add or estimate regions in the sidebar's Excluded regions group.")
        }

        EaElements.CheckBox {
            id: backgroundBox
            objectName: "dataLoad.background"
            visible: dialog.powder
            width: column.width
            topPadding: EaStyle.Sizes.fontPixelSize * 0.5
            text: qsTr("Automatic background")
        }
        ChoiceNote {
            maximumLineCount: 2
            elide: Text.ElideRight
            visible: dialog.powder
            box: backgroundBox
            objectName: "dataLoad.background.note"
            text: qsTr("Estimates the background once from the new data. You can remove, re-estimate or adjust it in the sidebar's Background group.")
        }

        EaElements.CheckBox {
            id: scaleBox
            objectName: "dataLoad.scale"
            width: column.width
            topPadding: !dialog.powder && dialog.essentials.length > 0 ? EaStyle.Sizes.fontPixelSize * 1.5 : EaStyle.Sizes.fontPixelSize * 0.5
            text: qsTr("Automatic scale")
        }
        ChoiceNote {
            maximumLineCount: 2
            elide: Text.ElideRight
            box: scaleBox
            objectName: "dataLoad.scale.note"
            text: qsTr("Matches the calculated peak heights to the data. You can re-estimate or adjust it in the sidebar's Linked structures group.")
        }

        // The storage choice for one measured-data file, local or from a data collection or a web address (ADR-0130): Load N datasets as's
        // box, its wording and preset (ADR-0069), as the last row.
        EaElements.CheckBox {
            id: copyBox
            objectName: "dataLoad.copy"
            visible: dialog.question.linkable
            width: column.width
            topPadding: EaStyle.Sizes.fontPixelSize * 0.5
            text: qsTr("Copy data into the project")
        }
        ChoiceNote {
            maximumLineCount: 2
            elide: Text.ElideRight
            visible: dialog.question.linkable
            box: copyBox
            objectName: "dataLoad.copy.note"
            text: copyBox.checked ? qsTr("The experiment holds its data in the project.") : dialog.question.online ? qsTr("The project keeps where the data comes from and its checksum, and downloads the data again when a fit needs it.") : qsTr("The experiment reads its file where it is; the project keeps the file's location.")
        }
    }
}
