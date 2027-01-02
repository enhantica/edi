// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements

import edi.app

// The project's description (easydiffractionbeta Pages/Project/MainContent/DescriptionTab.qml): the
// `metadata` category — name, title, description — then where the project is and what it holds. The
// loader's warnings are the status bar's (edi ADR-0017 §14).
Rectangle {
    id: tab

    property ProjectViewModel project: null

    // A tag chip's width as IconLine draws it, as the selectors measure it.
    function chipWidth(chip: var): real {
        return chip ? Math.ceil(chipMetrics.advanceWidth(chip.label ?? "") + (chip.glyph ? EaStyle.Sizes.smallIconPixelSize + AppSizes.fieldSpacing / 2 : 0) + 2 * AppSizes.fieldSpacing) : 0;
    }
    // The widest name of a list, so its chips start in one column after its names; the structures and the experiments
    // each have their own column (the owner, 2026-12-09).
    function widestName(rows: var): real {
        let widest = 0;
        for (let i = 0; rows && i < rows.count; ++i)
            widest = Math.max(widest, listNameMetrics.advanceWidth(rows.text(i, "name")));
        return Math.ceil(widest);
    }
    readonly property real structureNameWidth: widestName(project ? project.structures : null)
    readonly property real experimentNameWidth: widestName(project ? project.experimentGroups : null)
    // The gap IconLine leaves between two pieces.
    readonly property real chipGap: EaStyle.Sizes.fontPixelSize * 0.5
    // A row's chips of one column as line pieces, the last one padded to the column's width, so the next column starts
    // in the same place on every line (the owner, 2026-12-09).
    function chipsWidth(tags: var): real {
        return tags.reduce((sum, tag, n) => sum + chipWidth(tag) + (n > 0 ? chipGap : 0), 0);
    }
    function chipPieces(tags: var, column: real): var {
        const pieces = tags.map(tag => ({
                    "chip": tag,
                    "fixed": chipWidth(tag)
                }));
        if (pieces.length > 0)
            pieces[pieces.length - 1].fixed += Math.max(0, column - chipsWidth(tags));
        return pieces;
    }
    function widestChips(rows: var, tagsOf: var): real {
        let widest = 0;
        for (let i = 0; rows && i < rows.count; ++i)
            widest = Math.max(widest, chipsWidth(tagsOf(i)));
        return widest;
    }
    // The chips of the Experiments table's Type column, and of the Structures table's Structure, Calculation and Modes.
    function typeTags(row: int): var {
        return project ? project.experimentGroups.tagsAt(row, "typeTags") : [];
    }
    function structureAt(row: int): StructureViewModel {
        return project ? project.structures.item(row, "structure") as StructureViewModel : null;
    }
    function structureTags(row: int): var {
        const structure = structureAt(row);
        return structure ? [Session.tag("structure", structure.magnetic ? "magnetic" : "crystal")] : [];
    }
    function calculationTags(row: int): var {
        const structure = structureAt(row);
        return structure ? [Session.tag("calculation", structure.calcMethod)] : [];
    }
    function modeTags(row: int): var {
        const structure = structureAt(row);
        if (!structure)
            return [];
        // No chip for a structure without symmetry modes (the owner, 2026-12-09).
        return structure.modeFamilies.map(family => Session.tag("modes", family));
    }
    readonly property real typeColumnWidth: widestChips(project ? project.experimentGroups : null, typeTags)
    readonly property real structureColumnWidth: widestChips(project ? project.structures : null, structureTags)
    readonly property real calculationColumnWidth: widestChips(project ? project.structures : null, calculationTags)
    readonly property real modesColumnWidth: widestChips(project ? project.structures : null, modeTags)
    FontMetrics {
        id: listNameMetrics
        font.family: EaStyle.Fonts.fontFamily
        font.pixelSize: EaStyle.Sizes.fontPixelSize
    }
    FontMetrics {
        id: chipMetrics
        font.family: EaStyle.Fonts.fontFamily
        font.pixelSize: EaStyle.Sizes.fontPixelSize * 0.9
    }

    color: "transparent"
    onProjectChanged: {
        nameInput.refusal = "";
        descriptionInput.waiting = null;
        descriptionView.contentY = 0;
        // No edit of one project goes on into the next: a field in use gives up the focus.
        if (project === null) {
            for (let item = Window.activeFocusItem; item; item = item.parent) {
                if (item === tab) {
                    tab.forceActiveFocus();
                    break;
                }
            }
        }
    }
    // The refused name's warning goes as another project's replacement starts, before it shows (AppState.retirePopup).
    Connections {
        target: Session
        function onProjectReplacing() {
            AppState.retirePopup(nameWarning, () => {
                nameInput.refusal = "";
            });
        }
    }

    Flickable {
        id: descriptionView
        anchors.fill: parent
        contentHeight: column.height + 2 * column.y
        clip: true
        flickableDirection: Flickable.VerticalFlick
        // Shown only while the page is taller than the view, the cue that it goes on below (the owner, 2026-11-21);
        // off while it fits: AsNeeded showed a bar for seconds after the project opened (the owner, 2026-11-22).
        ScrollBar.vertical: EaElements.ScrollBar {
            policy: descriptionView.contentHeight > descriptionView.height + 1 ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff
            interactive: false
        }

        // A click on the page outside a field ends the edit in progress, so it commits as Tab and Return do and Save
        // is offered (the owner, 2026-10-13): the page takes the focus. The fields above take their own clicks.
        MouseArea {
            width: tab.width
            height: Math.max(tab.height, column.height + 2 * column.y)
            onPressed: mouse => ApplicationInfo.descriptionPressed(mouse)
        }

        Column {
            id: column

            visible: tab.project !== null
            x: 1.5 * AppSizes.descriptionOuterSpacing
            y: AppSizes.descriptionOuterSpacing
            width: tab.width - 2 * x
            spacing: AppSizes.descriptionInnerSpacing

            EaElements.TextInput {
                id: nameInput

                // Why the last rename was refused (the library's name rule, or an empty name); empty
                // once a rename takes or the name changes.
                property string refusal: ""

                objectName: "project.name"
                // The column's width, not its text's: the font shrinks to fit this width, which would otherwise follow
                // the text it sizes (a binding loop).
                width: column.width
                // Measure at the largest size, with the same face as the input.
                readonly property int fittedFontPixels: Math.max(Math.round(EaStyle.Sizes.fontPixelSize * 1.5), Math.min(AppSizes.descriptionTitleFontPixelSize, Math.floor(AppSizes.descriptionTitleFontPixelSize * (width - leftPadding - rightPadding) / Math.max(1, nameMetrics.advanceWidth))))
                font: ApplicationInfo.bundledFont(EaStyle.Fonts.notoSansLight.name, fittedFontPixels, "Light", Font.Light)
                TextMetrics {
                    id: nameMetrics
                    font: ApplicationInfo.bundledFont(EaStyle.Fonts.notoSansLight.name, AppSizes.descriptionTitleFontPixelSize, "Light", Font.Light)
                    text: nameInput.text
                }
                placeholderText: qsTr("Enter project name here")
                text: tab.project ? tab.project.name : ""
                warned: refusal !== ""
                ToolTip.text: refusal
                // In the warning's style, as every refused value's.
                WarningToolTip {
                    id: nameWarning
                    text: nameInput.refusal
                    requested: nameInput.warned && (nameInput.hovered || nameInput.activeFocus)
                }
                onAccepted: commit()
                onEditingFinished: commit()

                Connections {
                    target: tab.project
                    function onNameChanged() {
                        nameInput.refusal = "";
                    }
                }

                // Return and leaving the field both commit; the second of the two finds nothing new. A
                // refused name returns the field to the project's name and shows why, as ParameterField does.
                function commit() {
                    if (AppState.holds(nameInput))
                        return;
                    ApplicationInfo.descriptionCommit(0, () => {
                        text = Qt.binding(() => tab.project ? tab.project.name : "");
                    });
                }
            }

            EaElements.Label {
                visible: ApplicationInfo.hasUncoveredText(nameInput.text, nameMetrics.font)
                width: column.width
                elide: Text.ElideRight
                text: qsTr("Characters outside the bundled fonts appear as boxes.")
            }

            Item {
                height: 1
                width: 1
            }

            DescriptionRow {
                label: qsTr("Title")
                EaElements.TextInput {
                    id: titleInput

                    objectName: "project.title"
                    width: column.width - AppSizes.descriptionNameColumnWidth
                    placeholderText: qsTr("Enter project title here")
                    text: tab.project ? tab.project.title : ""
                    onAccepted: commit()
                    onEditingFinished: commit()

                    // Return and leaving the field both commit; the second of the two finds nothing new.
                    function commit() {
                        if (AppState.holds(titleInput))
                            return;
                        ApplicationInfo.descriptionCommit(1, () => {
                            text = Qt.binding(() => tab.project ? tab.project.title : "");
                        });
                    }
                }
            }
            // The report's authors (`_metadata.authors`), separated by "; ".
            DescriptionRow {
                label: qsTr("Authors")
                EaElements.TextInput {
                    id: authorsInput

                    objectName: "project.authors"
                    width: column.width - AppSizes.descriptionNameColumnWidth
                    placeholderText: qsTr("Enter authors here, separated by ;")
                    text: tab.project ? tab.project.authors : ""
                    onAccepted: commit()
                    onEditingFinished: commit()

                    // Return and leaving the field both commit; the second of the two finds nothing new.
                    function commit() {
                        if (AppState.holds(authorsInput))
                            return;
                        ApplicationInfo.descriptionCommit(2, () => {
                            text = Qt.binding(() => tab.project ? tab.project.authors : "");
                        });
                    }
                }
            }
            // Several lines, wrapped, from its start (the owner, 2026-10-27): Return types a line break, and leaving the
            // field commits.
            DescriptionRow {
                label: qsTr("Description")
                EaElements.TextArea {
                    id: descriptionInput

                    // The project whose refused text this field still holds. It is written once that project takes edits
                    // again, or before a save or a close; closing counts it as an unsaved change.
                    property ProjectViewModel waiting: null
                    onWaitingChanged: AppState.waitingDescription = waiting

                    objectName: "project.description"
                    width: column.width - AppSizes.descriptionNameColumnWidth
                    padding: 0
                    backgroundOpacity: 0
                    wrapMode: TextEdit.Wrap
                    // As the field is made, before the project's text is laid out.
                    readonly property bool wrapsLongRuns: ApplicationInfo.wrapLongRuns(descriptionInput)
                    placeholderText: qsTr("Enter project description here")
                    text: tab.project ? tab.project.description : ""
                    onEditingFinished: commit()

                    function commit() {
                        if (AppState.holds(descriptionInput))
                            return;
                        ApplicationInfo.descriptionCommit(3, () => {
                            text = Qt.binding(() => tab.project ? tab.project.description : "");
                        });
                        waiting = tab.project !== null && text !== tab.project.description ? tab.project : null;
                    }
                    // Not while the user types on: leaving the field commits then. Nor while a fit goes on, the pauses between
                    // the stages of a shown one included: undoBlocked tells of both, and readyForEdit() of neither.
                    function writeWaiting() {
                        if (waiting !== null && waiting === tab.project && !activeFocus && tab.project.undoBlocked === "" && tab.project.readyForEdit())
                            commit();
                    }
                    Connections {
                        target: descriptionInput.waiting
                        // The field shows the project's new text.
                        function onDescriptionChanged() {
                            descriptionInput.waiting = null;
                        }
                        // What refuses an edit has ended, or a part of it.
                        function onUndoBlockedChanged() {
                            Qt.callLater(descriptionInput.writeWaiting);
                        }
                        function onCalculatingChanged() {
                            Qt.callLater(descriptionInput.writeWaiting);
                        }
                    }
                    Connections {
                        target: AppState
                        function onFinishDescription() {
                            descriptionInput.writeWaiting();
                        }
                    }
                    // Tab moves on to the next field and commits, as from the one-line fields above.
                    Keys.onTabPressed: event => ApplicationInfo.focusChainStep(event, true)
                    Keys.onBacktabPressed: event => ApplicationInfo.focusChainStep(event, false)
                }
            }

            Item {
                height: 1
                width: 1
            }

            // Where the project is: for a bundled example the working copy a save writes.
            DescriptionRow {
                label: qsTr("Location")
                EaElements.Label {
                    objectName: "project.location"
                    width: column.width - AppSizes.descriptionNameColumnWidth
                    elide: Text.ElideMiddle
                    text: Session.locationText
                    textFormat: Text.PlainText
                }
            }
            // The blocks by name, each with its icon in its colour, the count in the label (as
            // easydiffractionbeta's "Model file: …"; ADR-0017 §9).
            // Each structure with its Structure, Calculation and Modes chips, as the Structures table shows them, spaced as
            // the experiment lines (the owner, 2026-12-09).
            DescriptionRow {
                label: qsTr("Structures (%1)").arg(tab.project ? tab.project.structures.count : 0)
                Column {
                    objectName: "project.structures"
                    width: column.width - AppSizes.descriptionNameColumnWidth
                    spacing: EaStyle.Sizes.fontPixelSize * 0.25
                    Repeater {
                        model: tab.project ? tab.project.structures : null
                        delegate: IconLine {
                            id: structureLine
                            required property int index
                            required property string name
                            objectName: `project.structures.${index}`
                            height: Math.ceil(EaStyle.Sizes.fontPixelSize * 1.75)
                            segments: [
                                {
                                    "icon": ParameterNames.blockIcon("structure", structureLine.index),
                                    "color": AppColors.block("structure", structureLine.index)
                                },
                                {
                                    "text": structureLine.name,
                                    "fixed": tab.structureNameWidth
                                }
                            ].concat(tab.chipPieces(tab.structureTags(structureLine.index), tab.structureColumnWidth), tab.chipPieces(tab.calculationTags(structureLine.index), tab.calculationColumnWidth), tab.chipPieces(tab.modeTags(structureLine.index), tab.modesColumnWidth))
                        }
                    }
                }
            }
            // Each experiment with its dataset-count chip (ADR-0134).
            DescriptionRow {
                label: qsTr("Experiments (%1)").arg(tab.project ? tab.project.experimentGroups.count : 0)
                Column {
                    objectName: "project.experiments"
                    width: column.width - AppSizes.descriptionNameColumnWidth
                    spacing: EaStyle.Sizes.fontPixelSize * 0.25
                    Repeater {
                        model: tab.project ? tab.project.experimentGroups : null
                        delegate: IconLine {
                            id: group
                            required property int index
                            required property string name
                            required property var datasetsTag
                            required property ExperimentViewModel experiment
                            required property int datasetCount
                            required property int bankCount
                            required property int firstDataset
                            // No ×N without measured data, as in the Experiments table.
                            readonly property bool counted: (tab.project !== null && tab.project.scan) || group.experiment === null || !group.experiment.calculationOnly
                            objectName: `project.experiments.${index}`
                            // As tall as a chip and a little more, so the lines are evenly apart and chips never touch.
                            height: Math.ceil(EaStyle.Sizes.fontPixelSize * 1.75)
                            segments: [
                                {
                                    "icon": ParameterNames.blockIcon("experiment"),
                                    "color": AppColors.experimentFlask(Math.max(group.datasetCount, group.bankCount), group.firstDataset, tab.project)
                                },
                                {
                                    "text": group.name,
                                    "fixed": tab.experimentNameWidth
                                }
                            ].concat(tab.chipPieces(tab.typeTags(group.index), tab.typeColumnWidth), group.counted ? [
                                {
                                    "chip": group.datasetsTag,
                                    "fixed": tab.chipWidth(group.datasetsTag)
                                }
                            ] : [])
                        }
                    }
                }
            }
        }
    }
}
