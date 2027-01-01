// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements
import EasyApplication.Gui.Components as EaComponents

import edi.app

// Structures (N) (easydiffractionbeta Pages/Model/SideBarBasic/Models.qml): the project's structures,
// one current. The original Load accepts native .edi and the already supported
// single-structure CIF vocabulary; all additions use the same editor/Undo.
SideBarGroup {
    id: group

    property ProjectViewModel project: null

    objectName: "group.structures"
    title: project && project.structures.count > 0 ? qsTr("Structures (%1)").arg(project.structures.count) : qsTr("Structures")
    icon: "ed:structure"
    // Open at the start, unlike the category groups (owner, 2026-10-05; edi ADR-0017 §3).
    collapsed: false

    Column {
        spacing: AppSizes.groupContentSpacing

        DataTable {
            id: table
            objectName: "structures.list"
            defaultInfoText: qsTr("No structures yet")
            sourceModel: group.project ? group.project.structures : null
            // Columns that do not fit scroll, the structure's name kept in view (ADR-0103).
            scrollsInSidebar: true
            pinnedColumns: 3
            marksCurrentRow: true
            currentRow: group.project ? group.project.currentStructureIndex : -1
            onRowActivated: index => ApplicationInfo.activateFormBlock(index, true)

            // Three columns after the name (the owner, 2026-12-08): Structure (crystal, magnetic) and Calculation
            // (Rietveld, Le Bail, Pawley) as dropdown cells, and Modes, a chip per symmetry-mode family the structure
            // uses or `none`, opening Symmetry modes. Each column is as wide as its widest content.
            function modeTags(structure: StructureViewModel): var {
                if (!structure)
                    return [];
                const tags = structure.modeFamilies.map(family => Session.tag("modes", family));
                return tags.length > 0 ? tags : [Session.tag("modes", "none")];
            }
            function structureTags(structure: StructureViewModel): var {
                return structure ? [Session.tag("structure", structure.magnetic ? "magnetic" : "crystal")] : [];
            }
            function calculationTags(structure: StructureViewModel): var {
                return structure ? [Session.tag("calculation", structure.calcMethod)] : [];
            }
            function chipsWidth(tags: var): real {
                let width = 0;
                for (const tag of tags)
                    width += Math.ceil(chipFont.advanceWidth(tag.label ?? "") + (tag.glyph ? EaStyle.Sizes.smallIconPixelSize + AppSizes.fieldSpacing / 2 : 0) + 2 * AppSizes.fieldSpacing) + AppSizes.fieldSpacing / 2;
                return width;
            }
            function columnWidth(title: string, tagsOf: var): real {
                let widest = headerFont.advanceWidth(title);
                for (let row = 0; row < count && modelRevision >= 0; ++row)
                    widest = Math.max(widest, chipsWidth(tagsOf(group.project.structures.item(row, "structure") as StructureViewModel)) + EaStyle.Sizes.fontPixelSize * 1.2);
                return Math.ceil(widest) + 2 * AppSizes.tableCellMargin;
            }
            readonly property real structureWidth: columnWidth(qsTr("Structure"), structureTags)
            readonly property real calculationWidth: columnWidth(Session.categoryTitle("structure"), calculationTags)
            readonly property real modesWidth: columnWidth(qsTr("Modes"), modeTags)
            FontMetrics {
                id: headerFont
                font.family: EaStyle.Fonts.fontFamily
                font.pixelSize: EaStyle.Sizes.fontPixelSize
            }
            FontMetrics {
                id: chipFont
                font.family: EaStyle.Fonts.fontFamily
                font.pixelSize: EaStyle.Sizes.fontPixelSize * 0.9
            }
            // Its columns by kind (the shared column model, DataTable.columnKinds; ADR-0103 decision 4).
            columnKinds: ["index", "mark", "name", structureWidth, calculationWidth, modesWidth, "control"]
            columnTexts: ["", "",
                {
                    role: "name",
                    edited: true
                }
            ]

            header: EaComponents.ListViewHeader {
                EaComponents.ListViewLabel {
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignHCenter
                }
                EaComponents.ListViewLabel {
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignHCenter
                }
                EaComponents.ListViewLabel {
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignLeft
                    text: qsTr("Name")
                }
                EaComponents.ListViewLabel {
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignLeft
                    text: qsTr("Structure")
                }
                EaComponents.ListViewLabel {
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignLeft
                    text: Session.categoryTitle("structure")
                }
                EaComponents.ListViewLabel {
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignLeft
                    text: qsTr("Modes")
                }
                EaComponents.ListViewLabel {
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignHCenter
                }
            }

            delegate: TableRow {
                id: row

                required property string name
                required property StructureViewModel structure

                objectName: `structures.row.${index}`
                EaComponents.ListViewLabel {
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignHCenter
                    marksCurrentRow: true
                    text: row.index + 1
                }
                // The block's icon in its colour (easydiffractionbeta's colour column; ADR-0017 §8).
                IconCell {
                    horizontalAlignment: Text.AlignHCenter
                    objectName: `structures.color.${row.index}`
                    icon: ParameterNames.blockIcon("structure", row.index)
                    iconColor: AppColors.structure(row.index)
                    toolTip: qsTr("Calculated pattern color")
                }
                // The datablock name, editable: a refused rename returns the cell to the stored name and shows why.
                // Editing a name also makes its row current, as a click on the row does.
                TextCell {
                    editMember: row
                    editModel: group.project ? group.project.structures : null
                    editIndex: row.index
                    horizontalAlignment: Text.AlignLeft
                    objectName: `structures.name.${row.index}`
                    value: row.name
                    onActiveFocusChanged: ApplicationInfo.finishUiEvent(10, undefined)
                    onCommitted: text => row.structure.name = text
                }
                ChipMenuCell {
                    objectName: `structures.structure.${row.index}`
                    family: "structure"
                    options: row.structure ? row.structure.kindOptions : null
                    token: row.structure ? (row.structure.magnetic ? "magnetic" : "crystal") : ""
                    toolTip: qsTr("Crystal or magnetic structure")
                    // The analysis starts from this structure's k set, whichever row is current when the question is
                    // answered.
                    onClicked: typeDialog.selectedRow = group.project.structures.keptRow(group.project.currentStructureIndex)
                    onChosen: token => typeDialog.choose(row.structure, row.index, "structure", token)
                }
                ChipMenuCell {
                    objectName: `structures.calculation.${row.index}`
                    family: "calculation"
                    options: row.structure ? row.structure.calcMethodOptions : null
                    token: row.structure ? row.structure.calcMethod : ""
                    toolTip: qsTr("How the structure's intensities are calculated")
                    onChosen: token => typeDialog.choose(row.structure, row.index, "calculation", token)
                }
                // The mode families, several at once, in the Structure and Calculation cells' menu (the owner,
                // 2026-12-08); each toggle is one Undo step.
                ChipMenuCell {
                    objectName: `structures.modes.${row.index}`
                    family: "modes"
                    entries: typeDialog.families.map(family => ({
                                "token": family.type,
                                "label": family.text,
                                "enabled": family.type !== "mag" || (row.structure !== null && row.structure.magnetic)
                            }))
                    checkedTokens: row.structure ? row.structure.modeFamilies : []
                    tags: table.modeTags(row.structure)
                    toolTip: qsTr("Symmetry modes")
                    onClicked: ApplicationInfo.activateFormBlock(row.index, true)
                    onTokenToggled: (token, on) => typeDialog.setFamily(row.structure, token, on)
                }
                RowButtonCell {
                    horizontalAlignment: Text.AlignHCenter
                    objectName: `structures.remove.${row.index}`
                    fontIcon: "ed:fit-skipped-or-superseded"
                    toolTip: qsTr("Remove this structure")
                    onClicked: group.project.removeStructure(row.index)
                }
            }
        }

        Component {
            id: magneticPopupComponent
            MagneticPopup {}
        }
        StructureTypeDialog {
            id: typeDialog
            parent: Overlay.overlay
            project: group.project
            // Magnetic opens the magnetic popup (edi ADR-0078), which asks for the group; Cancel changes nothing.
            // With more than one possible parent it asks which first (multi-k, edi ADR-0078). A magnetic child of this
            // Crystal that was selected gives its k set.
            onMagneticRequested: (structure, index, selected) => {
                const ofSelected = group.project.confirmedMagneticAnalysisInput(selected, index);
                const input = ofSelected.parent >= 0 ? ofSelected : group.project.magneticAnalysisInput(index);
                if (input.parentChoices.length > 0) {
                    const dialog = magneticParentComponent.createObject(Overlay.overlay, {
                        project: group.project,
                        analysisComponent: magneticPopupComponent,
                        childIndex: input.child,
                        parentIndexes: input.parentChoices
                    }) as AppDialog;
                    dialog.open();
                    return;
                }
                const popup = magneticPopupComponent.createObject(Overlay.overlay, {
                    project: group.project,
                    structureIndex: input.parent,
                    initialMembers: input.members,
                    structure: structure
                }) as AppDialog;
                popup.open();
            }
        }

        Component {
            id: magneticParentComponent
            MagneticParentDialog {}
        }

        // Create, Load ▾ and Duplicate side by side at equal widths (the owner, 2026-11-03; Create first, as on the
        // Experiment page, 2026-11-14): Create adds easydiffractionbeta's default phase as structure1, structure2, …
        // (edi ADR-0017 §4). The Load menu takes a structure from a file or from the web (COD or EasyDiffraction's
        // collection).
        Row {
            id: buttons

            readonly property real buttonWidth: (EaStyle.Sizes.sideBarContentWidth - 2 * spacing) / 3
            // Whole labels where the longest fits beside its icon, else the short ones, the same on every button
            // (the owner, 2026-11-23: no label runs out of its button).
            readonly property bool wholeLabels: labelMetrics.advanceWidth + EaStyle.Sizes.fontPixelSize * 4 <= buttonWidth
            TextMetrics {
                id: labelMetrics
                font.family: EaStyle.Fonts.fontFamily
                font.pixelSize: EaStyle.Sizes.fontPixelSize
                text: qsTr("Duplicate structure")
            }

            spacing: EaStyle.Sizes.fontPixelSize

            EaElements.SideBarButton {
                objectName: "structures.create"
                width: buttons.buttonWidth
                enabled: group.project !== null
                fontIcon: "ed:add-an-item"
                text: buttons.wholeLabels ? qsTr("Create structure") : qsTr("Create")
                ToolTip.text: qsTr("Add a structure with one atom site, to edit into the one you need")
                onClicked: {
                    if (group.project.takesChanges())
                        typeDialog.openCreate();
                }
            }
            EaElements.SideBarButton {
                id: loadButton
                objectName: "structures.load"
                width: buttons.buttonWidth
                enabled: group.project !== null && group.project.canLoadStructure
                fontIcon: "ed:upload"
                text: buttons.wholeLabels ? qsTr("Load structure") : qsTr("Load")

                // The menu's caret, from the icon font: the text fonts have no such character.
                EaElements.Label {
                    anchors.right: parent.right
                    anchors.rightMargin: EaStyle.Sizes.fontPixelSize * 0.75
                    anchors.verticalCenter: parent.verticalCenter
                    readonly property var resolvedIcon: EaStyle.Fonts.icon("fa-solid:caret-down")
                    font.family: resolvedIcon.family
                    font.styleName: resolvedIcon.style
                    font.pixelSize: EaStyle.Sizes.smallIconPixelSize
                    color: loadButton.enabled ? EaStyle.Colors.themeForeground : EaStyle.Colors.themeForegroundDisabled
                    text: resolvedIcon.text
                }
                ToolTip.text: qsTr("Load a structure from a file or from the web")
                onClicked: loadMenu.open()

                EaElements.Menu {
                    id: loadMenu
                    objectName: "structures.load.menu"
                    y: loadButton.height
                    // Nothing below the last item (the owner, 2026-11-04).
                    bottomPadding: 0
                    width: Math.ceil(Math.max(loadButton.width, fileEntry.implicitWidth, webEntry.implicitWidth, addressEntry.implicitWidth)) + leftPadding + rightPadding

                    LoadMenuHeader {
                        first: true
                        text: qsTr("Structure")
                    }
                    readonly property real labelWidth: Math.ceil(Math.max(fileEntry.labelImplicitWidth, webEntry.labelImplicitWidth, addressEntry.labelImplicitWidth))
                    LoadMenuItem {
                        id: fileEntry
                        labelWidth: loadMenu.labelWidth
                        objectName: "structures.load.file"
                        fontIcon: "ed:settings-file"
                        text: qsTr("From file…")
                        hint: ".cif .mcif .edi"
                        toolTip: qsTr("Load a structure from a CIF, magnetic CIF or .edi file")
                        // In the browser the files come through the page (edi ADR-0023).
                        onTriggered: {
                            if (group.project.takesChanges())
                                ApplicationInfo.loadFormFiles(false);
                        }
                    }
                    LoadMenuItem {
                        id: webEntry
                        labelWidth: loadMenu.labelWidth
                        objectName: "structures.load.web"
                        fontIcon: "ed:online-sources"
                        text: qsTr("From online database…")
                        hint: "COD · EasyDiffraction"
                        toolTip: qsTr("Search the Crystallography Open Database or EasyDiffraction's collection for a structure")
                        onTriggered: onlineLoad.openFor("structure", null)
                    }
                    LoadMenuItem {
                        id: addressEntry
                        objectName: "structures.load.address"
                        labelWidth: loadMenu.labelWidth
                        fontIcon: "ed:online-sources"
                        text: qsTr("From web address…")
                        hint: qsTr("Link to a file or folder")
                        toolTip: qsTr("Load a structure from the web address of its file")
                        onTriggered: webAddress.openFor("structure", null)
                    }
                }
            }
            EaElements.SideBarButton {
                objectName: "structures.duplicate"
                width: buttons.buttonWidth
                enabled: group.project !== null && group.project.currentStructure !== null
                fontIcon: "ed:duplicate-an-item"
                text: buttons.wholeLabels ? qsTr("Duplicate structure") : qsTr("Duplicate")
                ToolTip.text: qsTr("Add a copy of the selected structure, linked to no experiment")
                onClicked: group.project.duplicateStructure()
            }
        }
    }

    OnlineLoadDialog {
        id: onlineLoad
        project: group.project
    }
    WebAddressDialog {
        id: webAddress
        project: group.project
    }

    property var pickerLife: ({
            alive: true
        })
    Component.onDestruction: ApplicationInfo.formPickerDestroyed()
    // This page's browser file request and the project it was made for: only its own answer is used, and only
    // while that project is still open.
    property int webRequest: 0
    property var webRequestProject: null
    property var webIntent: null
    function chooseStructure() {
        return project !== null && project.takesChanges() && ApplicationInfo.chooseStructureFile();
    }
    function takeWebIntent(request) {
        return ApplicationInfo.takeStructureWebIntent(request);
    }
    Connections {
        target: WebFiles
        function onFilesOpened(request, files) {
            ApplicationInfo.formFilesOpened(request, files, false);
        }
        function onFailed(request) {
            ApplicationInfo.formFilesCancelled(request, false);
        }
        function onCancelled(request) {
            ApplicationInfo.formFilesCancelled(request, false);
        }
    }

    FileDialog {
        id: loadDialog
        title: qsTr("Load a structure from a CIF, magnetic CIF or .edi file")
        nameFilters: [qsTr("Structure files (*.cif *.mcif *.edi)"), qsTr("CIF files (*.cif *.mcif)"), qsTr("edi block files (*.edi)")]
        currentFolder: DialogFolders.folder("loadStructure", "")
        onAccepted: {
            DialogFolders.remember("loadStructure", selectedFile);
            group.project.loadStructure(selectedFile);
        }
    }
}
