// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements
import EasyApplication.Gui.Components as EaComponents

import edi.app

// `atom_site` (easydiffractionbeta Pages/Model/SideBarBasic/AtomSite.qml): label, the type with its atom icon,
// coordinates, Wyckoff position and occupancy; append, duplicate and remove as the library's AtomSites do. The ADP
// columns are the Atomic displacement group's (the owner, 2026-10-06).
Column {
    id: group

    property StructureViewModel structure: null
    readonly property AtomSiteListModel sites: structure ? structure.atomSites : null
    AtomTypeDialog {
        id: typeDialog
        parent: Overlay.overlay
        structure: group.structure
        onChosen: (siteRow, key) => {
            if (!group.sites.setText(siteRow, "typeSymbol", key))
                Session.reportRefusal(Session.project.lastError);
        }
    }
    readonly property bool hasModeRows: structure !== null && structure.modeBased
    readonly property bool positionsFromModes: structure !== null && structure.modeFamilies.indexOf("displ") >= 0
    readonly property bool occupanciesFromModes: structure !== null && structure.modeFamilies.indexOf("occ") >= 0

    spacing: AppSizes.groupContentSpacing

    // A type with its icon and the arrow right after it, as every selector in a table; no arrow where it is only shown.
    component TypeLine: Row {
        id: typeLine
        property string type: ""
        property string icon: ""
        property string iconName: ""
        property string arrowName: ""
        property bool arrowShown: true
        property bool hovered: false
        readonly property real fittedWidth: implicitWidth
        spacing: EaStyle.Sizes.fontPixelSize * 0.5
        IconLine {
            objectName: typeLine.iconName
            segments: [
                {
                    "icon": typeLine.icon,
                    "color": AppColors.element(typeLine.type)
                },
                {
                    "text": typeLine.type
                }
            ]
        }
        EaElements.Label {
            readonly property var resolvedIcon: EaStyle.Fonts.icon("fa-solid:caret-down")
            objectName: typeLine.arrowName
            anchors.verticalCenter: parent.verticalCenter
            visible: typeLine.arrowShown
            font.family: resolvedIcon.family
            font.styleName: resolvedIcon.style
            font.pixelSize: EaStyle.Sizes.smallIconPixelSize
            color: typeLine.hovered ? EaStyle.Colors.themeForegroundHovered : EaStyle.Colors.themeForeground
            text: resolvedIcon.text
        }
    }
    FontMetrics {
        id: typeMetrics
        font.family: EaStyle.Fonts.fontFamily
        font.pixelSize: EaStyle.Sizes.fontPixelSize
    }
    TypeLine {
        id: widestType
        visible: false
        icon: ParameterNames.categoryIcon("atom_site", "")
        readonly property string listed: widestOf(group.structure?.atomTypes ?? [])
        // A typed type the list does not hold is shown too. The column keeps its room until another structure or font.
        readonly property var held: ({
                structure: null,
                font: "",
                type: ""
            })
        type: {
            const widths = group.sites?.widths ?? null;
            const font = typeMetrics.font.toString();
            if (held.structure !== group.structure || held.font !== font) {
                held.structure = group.structure;
                held.font = font;
                held.type = "";
            }
            held.type = widestOf([held.type, listed, widths !== null && table.widthsTaken >= 0 ? widths.widestText("typeSymbol", typeMetrics.font) : ""]);
            return held.type;
        }
        function widestOf(types) {
            return types.reduce((widest, type) => typeMetrics.advanceWidth(type) > typeMetrics.advanceWidth(widest) ? type : widest, "");
        }
    }

    DataTable {
        id: table
        objectName: "atomSites.list"
        defaultInfoText: qsTr("No atom sites yet")
        sourceModel: group.sites

        // The type's column as wide as the widest type the structure can take, with its icon and arrow (the owner,
        // 2026-10-27), so choosing another type never moves a column.
        // Widths from column types, not rows (ADR-0103 rule 4): the label is a short text, the
        // coordinates, occupancy and B numbers.
        // Its columns by kind (the shared column model, DataTable.columnKinds; ADR-0103 decision 4).
        readonly property real typeWidth: Math.ceil(widestType.implicitWidth + 2 * AppSizes.tableCellMargin)
        columnKinds: ["index", "name", typeWidth, "value", "value", "value", "code", "value", "control"]
        // The label, an input unless the modes set it, and the Wyckoff position as its list shows it.
        columnTexts: ["",
            {
                role: "label",
                edited: !group.hasModeRows
            },
            "", "", "", "", "wyckoffName"]
        keepsWidths: true
        numberRoles: ({
                3: "fractX",
                4: "fractY",
                5: "fractZ",
                7: "occupancy"
            })
        codeArrowRoom: group.sites !== null && group.sites.wyckoffLabels.length > 0 && !group.hasModeRows ? AppSizes.listArrowRoom : 0
        // Narrowed to a small number's shortest whole form, it scrolls sideways, the row number and the label kept in view
        // (edi ADR-0103, as Atomic displacement).
        scrollsInSidebar: true
        narrowsFirst: true
        columnNumbers: {
            const shown = role => row => NumberText.shown(group.sites.item(row, role), 6);
            return {
                3: shown("fractX"),
                4: shown("fractY"),
                5: shown("fractZ"),
                7: shown("occupancy")
            };
        }
        pinnedColumns: 2

        header: EaComponents.ListViewHeader {
            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignHCenter
            }
            HeaderLabel {
                horizontalAlignment: Text.AlignLeft
                uid: "atom_site.id"
            }
            HeaderLabel {
                horizontalAlignment: Text.AlignLeft
                uid: "atom_site.type_symbol"
            }
            HeaderLabel {
                horizontalAlignment: Text.AlignHCenter
                uid: "atom_site.fract_x"
            }
            HeaderLabel {
                horizontalAlignment: Text.AlignHCenter
                uid: "atom_site.fract_y"
            }
            HeaderLabel {
                horizontalAlignment: Text.AlignHCenter
                uid: "atom_site.fract_z"
            }
            HeaderLabel {
                horizontalAlignment: Text.AlignRight
                uid: "atom_site.wyckoff_letter"
            }
            HeaderLabel {
                horizontalAlignment: Text.AlignHCenter
                uid: "atom_site.occupancy"
            }
            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignHCenter
            }
        }

        delegate: TableRow {
            id: row

            required property string label
            required property string typeSymbol
            required property string wyckoffLetter
            required property ParameterItem fractX
            required property ParameterItem fractY
            required property ParameterItem fractZ
            required property ParameterItem occupancy

            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignHCenter
                marksCurrentRow: true
                text: row.index + 1
            }
            TextCell {
                editMember: row
                editModel: group.sites
                editIndex: row.index
                objectName: `atomSite.label.${row.index}`
                horizontalAlignment: Text.AlignLeft
                readOnly: group.hasModeRows
                value: row.label
                onCommitted: text => group.sites.setText(row.index, "label", text)
            }
            // The type picked from the types the linked experiments' scattering tables hold (isotopes for neutrons,
            // ions for X-rays), or typed into the list's search field (the owner, 2026-10-06); a type outside the list
            // is shown as it is. A typed type the list does not hold but the structure computes with (13C with
            // X-rays) is taken with Enter, as the Text tab takes it (the owner, 2026-11-25). Each entry carries its
            // element-coloured atom icon.
            // The type opens the Atom type dialog (edi ADR-0151): the element on the periodic table and the isotope or ion
            // the linked experiments' tables hold, in place of the type list (the owner, 2026-12-20).
            Item {
                id: typeCell
                height: parent ? parent.height : 0
                TypeLine {
                    x: AppSizes.tableCellMargin
                    anchors.verticalCenter: parent.verticalCenter
                    type: row.typeSymbol
                    icon: row.fractX ? ParameterNames.categoryIcon(row.fractX.category, row.fractX.categoryIcon) : ""
                    iconName: `atomSite.icon.${row.index}`
                    arrowName: `atomSite.typeArrow.${row.index}`
                    arrowShown: typeMouse.enabled
                    hovered: typeMouse.containsMouse
                }
                MouseArea {
                    id: typeMouse
                    objectName: `atomSite.typeSymbol.${row.index}`
                    anchors.fill: parent
                    hoverEnabled: true
                    enabled: !group.hasModeRows
                    cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                    onClicked: {
                        row.activated();
                        typeDialog.openFor(row.index, row.typeSymbol);
                    }
                }
                EaElements.ToolTip {
                    text: qsTr("Choose the atom type")
                    requested: typeMouse.containsMouse && typeMouse.enabled
                }
            }
            ParameterCell {
                columnAlignment: Text.AlignHCenter
                objectName: `atomSite.fractX.${row.index}`
                item: row.fractX
                active: !group.positionsFromModes
                muteDisabledValue: group.positionsFromModes
            }
            ParameterCell {
                columnAlignment: Text.AlignHCenter
                objectName: `atomSite.fractY.${row.index}`
                item: row.fractY
                active: !group.positionsFromModes
                muteDisabledValue: group.positionsFromModes
            }
            ParameterCell {
                columnAlignment: Text.AlignHCenter
                objectName: `atomSite.fractZ.${row.index}`
                item: row.fractZ
                active: !group.positionsFromModes
                muteDisabledValue: group.positionsFromModes
            }
            // The Wyckoff position, chosen among the space group's: its multiplicity, letter and coordinates
            // (the owner, 2026-10-08). A letter the group does not know is shown as it is. A group with no list of
            // positions (a type IV magnetic group) shows the letter as read-only text, not an empty list.
            ComboCell {
                id: wyckoffCell
                readonly property bool listed: group.sites !== null && group.sites.wyckoffLabels.length > 0
                // The column is as wide as the position name shown; the list's longer coordinates open in a popup.
                // The box is as wide as its value and arrow, the arrow right after the value, as every table's combo box
                // (the owner, 2026-11-22).
                SearchableComboBox {
                    readonly property int letterIndex: group.sites ? group.sites.wyckoffLetters.indexOf(row.wyckoffLetter) : -1

                    horizontalAlignment: Text.AlignRight
                    objectName: `atomSite.wyckoffLetter.${row.index}`
                    // Set by the modes: shown, not chosen here.
                    readOnly: group.hasModeRows
                    visible: wyckoffCell.listed
                    inTable: true
                    anchors.verticalCenter: parent.verticalCenter
                    model: group.sites ? group.sites.wyckoffLabels : []
                    currentIndex: letterIndex
                    displayText: letterIndex >= 0 ? group.sites.wyckoffNames[letterIndex] : row.wyckoffLetter
                    onActivated: index => ApplicationInfo.scientificSelectorChanged(index, 1, () => {
                            currentIndex = Qt.binding(() => letterIndex);
                        })
                }
                EaComponents.ListViewLabel {
                    // The cell places its children by their fitted width, as it does the combo box.
                    readonly property real fittedWidth: implicitWidth
                    objectName: `atomSite.wyckoffText.${row.index}`
                    visible: !wyckoffCell.listed
                    anchors.verticalCenter: parent.verticalCenter
                    horizontalAlignment: Text.AlignRight
                    text: row.wyckoffLetter
                }
            }
            ParameterCell {
                columnAlignment: Text.AlignHCenter
                objectName: `atomSite.occupancy.${row.index}`
                item: row.occupancy
                active: !group.occupanciesFromModes
                muteDisabledValue: group.occupanciesFromModes
            }
            EaComponents.ListViewButton {
                horizontalAlignment: Text.AlignHCenter
                objectName: `atomSite.remove.${row.index}`
                enabled: !group.hasModeRows
                fontIcon: "ed:fit-skipped-or-superseded"
                background: Item {}
                ToolTip.text: qsTr("Remove this atom site")
                onClicked: Session.reportRefusal(group.sites.remove(row.index))
            }
        }
    }

    Row {
        id: buttons
        enabled: !group.hasModeRows

        // Whole labels where the longer fits beside its icon, else the short ones, the same on both buttons (no label
        // runs out of its button).
        readonly property bool wholeLabels: labelMetrics.advanceWidth + EaStyle.Sizes.fontPixelSize * 4 <= appendButton.width
        TextMetrics {
            id: labelMetrics
            font.family: EaStyle.Fonts.fontFamily
            font.pixelSize: EaStyle.Sizes.fontPixelSize
            text: qsTr("Duplicate selected atom site")
        }

        spacing: EaStyle.Sizes.fontPixelSize

        EaElements.SideBarButton {
            id: appendButton
            objectName: "atomSites.append"
            fontIcon: "ed:add-an-item"
            text: buttons.wholeLabels ? qsTr("Add atom site") : qsTr("Add")
            ToolTip.text: buttons.wholeLabels ? "" : qsTr("Add an atom site")
            onClicked: Session.reportRefusal(group.sites.append())
        }
        EaElements.SideBarButton {
            objectName: "atomSites.duplicate"
            enabled: table.currentIndex >= 0 || (group.sites && group.sites.count > 0)
            fontIcon: "ed:duplicate-an-item"
            text: buttons.wholeLabels ? qsTr("Duplicate selected atom site") : qsTr("Duplicate")
            ToolTip.text: enabled ? "" : qsTr("Nothing to duplicate: add an atom site first")
            onClicked: Session.reportRefusal(group.sites.duplicate(table.chosenRow))
        }
    }
}
