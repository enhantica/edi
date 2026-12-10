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
    title: qsTr("Structures (%1)").arg(project ? project.structures.count : 0)
    icon: "ed:structure"
    last: SideBarGroups.isLast(group)
    // Open at the start, unlike the category groups (owner, 2026-10-05; edi ADR-0017 §3).
    collapsed: false

    Column {
        spacing: AppSizes.groupContentSpacing

        DataTable {
            id: table
            objectName: "structures.list"
            defaultInfoText: qsTr("No structures yet")
            sourceModel: group.project ? group.project.structures : null
            marksCurrentRow: true
            currentRow: group.project ? group.project.currentStructureIndex : -1
            onRowActivated: index => {
                // Opening a Crystal row's magnetic analysis keeps the selected child available for its initial k set.
                const kindFocused = table.Window.activeFocusItem?.objectName === `structures.kind.${index}`;
                if (kindFocused && group.project?.currentStructure?.magnetic && group.project.structureAt(index)?.magnetic === false)
                    return;
                ApplicationInfo.activateFormBlock(index, true);
            }

            // The Type column, right after the name, says how the structure is described. It is fixed by where the
            // structure comes from, so it is shown disabled (the owner, 2026-11-15): Mode-based for a structure whose
            // file holds a symmetry-mode family with fitted amplitudes, else Atom-based.
            readonly property string atomBased: qsTr("Atom-based")
            readonly property string modeBased: qsTr("Mode-based")
            // After Type, Crystal or Magnetic for an atom-based structure (edi ADR-0078; the owner, 2026-11-18).
            readonly property var kinds: [qsTr("Crystal"), qsTr("Magnetic")]
            // The calculation methods crysta offers, by their dictionary names.
            readonly property var methods: ["rietveld", "le_bail", "pawley"].map(token => Session.optionLabel("structure.calc_method", token))
            // A selector column as wide as its widest option and the arrow, so a choice never crops or moves it (as
            // the ADP type column; ADR-0103: a number kind is a selector sized from its options).
            function selectorWidth(options: var): real {
                return Math.ceil(Math.max(0, ...options.map(option => selectorMetrics.advanceWidth(option)))) + EaStyle.Sizes.fontPixelSize * 2.5;
            }
            FontMetrics {
                id: selectorMetrics
                font.family: EaStyle.Fonts.fontFamily
                font.pixelSize: EaStyle.Sizes.fontPixelSize
            }
            // Its columns by kind (the shared column model, DataTable.columnKinds; ADR-0103 decision 4).
            columnKinds: ["index", "mark", "name", "text", selectorWidth(kinds), selectorWidth(methods), "control"]
            // Widths from column types, not rows (ADR-0103 rule 4): the name and the type are texts, the kind and the
            // calculation selectors. Every column shows at every width: only the Analysis table drops columns
            // (ADR-0103 decision 2).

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
                    text: qsTr("Type")
                }
                EaComponents.ListViewLabel {
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignLeft
                    text: qsTr("Structure")
                }
                HeaderLabel {
                    horizontalAlignment: Text.AlignLeft
                    uid: "structure.calc_method"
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
                    icon: "ed:structure"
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
                EaComponents.ListViewLabel {
                    horizontalAlignment: Text.AlignLeft
                    objectName: `structures.type.${row.index}`
                    text: row.structure && row.structure.modeBased ? table.modeBased : table.atomBased
                }
                // Magnetic sets the grey group of the space group; Crystal sets the family space group and drops the
                // moments, after asking.
                ComboCell {
                    SearchableComboBox {
                        objectName: `structures.kind.${row.index}`
                        horizontalAlignment: Text.AlignLeft
                        inTable: true
                        anchors.verticalCenter: parent.verticalCenter
                        model: table.kinds
                        currentIndex: row.structure && row.structure.magnetic ? 1 : 0
                        onActivated: index => {
                            const structure = row.structure;
                            currentIndex = Qt.binding(() => row.structure && row.structure.magnetic ? 1 : 0);
                            if (!structure || (index === 1) === structure.magnetic)
                                return;
                            // An atom-based Crystal structure opens the magnetic popup (edi ADR-0078); Cancel changes
                            // nothing.
                            if (index === 1) {
                                const input = group.project.magneticAnalysisInput(row.index);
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
                                return;
                            }
                            const dialog = toCrystalComponent.createObject(Overlay.overlay, {
                                structure: structure
                            }) as AppDialog;
                            dialog.open();
                        }
                    }
                }
                // How the reflection intensities are calculated (edi ADR-0114): crysta's options for the structure.
                // Where only Rietveld applies (a link to a single crystal or to total scattering) crysta's reason is the
                // tooltip, and the box is disabled unless the structure is still Le Bail or Pawley: it then shows that
                // method and offers Rietveld. Switching keeps the atoms; Undo switches back.
                ComboCell {
                    SearchableComboBox {
                        id: calcMethodBox

                        readonly property OptionListModel methods: row.structure ? row.structure.calcMethodOptions : null
                        readonly property string reason: row.structure ? row.structure.calcMethodReason : ""
                        readonly property string token: row.structure ? row.structure.calcMethod : ""

                        objectName: `structures.calcMethod.${row.index}`
                        horizontalAlignment: Text.AlignLeft
                        inTable: true
                        anchors.verticalCenter: parent.verticalCenter
                        model: methods
                        textRole: "label"
                        enabled: methods !== null && (reason === "" || token !== "rietveld")
                        currentIndex: methods && methods.revision >= 0 ? methods.indexOf(token) : -1
                        ToolTip.text: reason !== "" ? reason : token !== "" ? Session.optionTooltip("structure.calc_method", token) : ""
                        onActivated: index => {
                            const structure = row.structure;
                            const chosen = calcMethodBox.methods ? calcMethodBox.methods.tokenAt(index) : "";
                            currentIndex = Qt.binding(() => calcMethodBox.methods && calcMethodBox.methods.revision >= 0 ? calcMethodBox.methods.indexOf(calcMethodBox.token) : -1);
                            if (!structure || chosen === "" || chosen === structure.calcMethod)
                                return;
                            if (!structure.setCalcMethod(chosen))
                                Session.reportRefusal(structure.calcMethodRefusal);
                        }
                    }
                }
                EaComponents.ListViewButton {
                    horizontalAlignment: Text.AlignHCenter
                    objectName: `structures.remove.${row.index}`
                    fontIcon: "ed:fit-skipped-or-superseded"
                    ToolTip.text: qsTr("Remove this structure")
                    onClicked: group.project.removeStructure(row.index)
                }
            }
        }

        Component {
            id: magneticPopupComponent
            MagneticPopup {}
        }

        Component {
            id: magneticParentComponent
            MagneticParentDialog {}
        }

        Component {
            id: toCrystalComponent
            AppDialog {
                id: toCrystal
                objectName: "structures.toCrystal"
                property StructureViewModel structure: null
                title: qsTr("Make the structure a crystal")
                standardButtons: Dialog.Ok | Dialog.Cancel
                contentWidth: AppSizes.messagesDialogContentWidth
                onClosed: destroy()
                onAccepted: if (toCrystal.structure && !toCrystal.structure.setMagnetic(false))
                    Session.reportRefusal(toCrystal.structure.magneticGroupRefusal)

                EaElements.Label {
                    width: toCrystal.contentWidth
                    wrapMode: Text.Wrap
                    text: qsTr("The structure loses its magnetic moments, form factors and magnetic modes. If the crystal setting has different symmetry operations, distortion modes are cleared and their values are kept on the sites and cell. Undo restores the previous description.")
                }
            }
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
                onClicked: group.project.createStructure()
            }
            EaElements.SideBarButton {
                id: loadButton
                objectName: "structures.load"
                width: buttons.buttonWidth
                enabled: group.project !== null && group.project.canLoadStructure
                fontIcon: "ed:upload"
                text: qsTr("Load")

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
                    width: Math.ceil(Math.max(loadButton.width, fileEntry.implicitWidth, webEntry.implicitWidth)) + leftPadding + rightPadding

                    LoadMenuHeader {
                        first: true
                        text: qsTr("Structure")
                    }
                    LoadMenuItem {
                        id: fileEntry
                        objectName: "structures.load.file"
                        fontIcon: "ed:settings-file"
                        text: qsTr("From file…")
                        hint: ".cif .mcif .edi"
                        toolTip: qsTr("Load a structure from a CIF, magnetic CIF or .edi file")
                        // In the browser the files come through the page (edi ADR-0023).
                        onTriggered: ApplicationInfo.loadFormFiles(false)
                    }
                    LoadMenuItem {
                        id: webEntry
                        objectName: "structures.load.web"
                        fontIcon: "ed:online-sources"
                        text: qsTr("From web…")
                        hint: "COD · EasyDiffraction"
                        toolTip: qsTr("Search the Crystallography Open Database or EasyDiffraction's collection for a structure")
                        onTriggered: onlineLoad.openFor("structure", null)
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
        return ApplicationInfo.chooseStructureFile();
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
