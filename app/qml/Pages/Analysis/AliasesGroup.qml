// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements
import EasyApplication.Gui.Components as EaComponents

import edi.app

// `alias`: the short names constraints use, each with the parameter it stands for, chosen from the
// project's refinable parameters; append, duplicate and remove as the atom sites do. A loop in `.edi`, so a
// table.
Column {
    id: group

    objectName: "relations.aliases"
    property AnalysisViewModel analysis: null
    // For each parameter's coloured name (ParameterNames.pickerLine).
    property ProjectViewModel project: null
    readonly property AliasListModel aliases: analysis ? analysis.aliases : null
    // Asked again when the project's parameters change, also for others of the same names (a background estimated again).
    function parameterNamed(name: string): ParameterItem {
        return project && project.parameterSet >= 0 ? project.parameterNamed(name) : null;
    }

    spacing: AppSizes.groupContentSpacing

    DataTable {
        id: table
        objectName: "aliases.list"
        defaultInfoText: qsTr("No aliases")
        sourceModel: group.aliases

        // Its columns by kind (the shared column model, DataTable.columnKinds; ADR-0103 decision 4).
        columnKinds: ["index", "name", "name", "control"]
        // Widths from column types, not rows (ADR-0103 rule 4): the alias, then its parameter.

        header: EaComponents.ListViewHeader {
            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignHCenter
            }
            HeaderLabel {
                horizontalAlignment: Text.AlignLeft
                uid: "alias.id"
            }
            HeaderLabel {
                horizontalAlignment: Text.AlignLeft
                uid: "alias.parameter_unique_name"
            }
            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignHCenter
            }
        }

        delegate: TableRow {
            id: row

            // The roles by the model: `id` cannot be a property name.
            required property var model

            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignHCenter
                marksCurrentRow: true
                text: row.index + 1
            }
            TextCell {
                editMember: row
                editModel: group.aliases
                editIndex: row.index
                objectName: `alias.id.${row.index}`
                horizontalAlignment: Text.AlignLeft
                value: row.model.id
                onCommitted: text => group.aliases.setText(row.index, "id", text)
            }
            // The base's table combo box (TableViewComboBox), searchable: a project has many parameters. Each entry is the
            // parameter table's coloured name and the full name, and a search finds either (the owner, 2026-11-17).
            // The whole Parameter column, and a list as wide as its widest entry with its icons, within the window (the
            // owner, 2026-11-17).
            ComboCell {
                id: parameterCell

                // Use the cell's leading padding for the box frame, keeping its value aligned with the column.
                leadingInset: parameterBox.padding
                leftPadding: leadingInset

                SearchableComboBox {
                    id: parameterBox

                    // What the assistant picks by.
                    readonly property var names: options !== null ? options.names : []
                    // A name no longer offered may still be a parameter; the list then has no chosen entry.
                    readonly property ParameterItem item: group.parameterNamed(row.model.parameter)

                    inTable: true
                    padding: Math.max(4, Math.ceil(EaStyle.Sizes.fontPixelSize / 4))
                    readonly property list<Item> tutorialContents: [closedLine, indicator]
                    horizontalAlignment: Text.AlignLeft
                    objectName: `alias.parameter.${row.index}`
                    anchors.verticalCenter: parent.verticalCenter
                    options: group.aliases ? group.aliases.options : null
                    optionName: row.model.parameter
                    model: options
                    // Each entry as the search reads it, so the list is measured on what it shows.
                    textRole: "text"
                    popup.width: Math.min(Math.max(parameterBox.width, parameterBox.optionWidth + EaStyle.Sizes.fontPixelSize * 7), parameterBox.Window.width - popup.leftMargin - popup.rightMargin)
                    currentIndex: optionPlace
                    displayText: row.model.parameter
                    ToolTip.text: row.model.parameter
                    onActivated: index => {
                        if (group.aliases.setText(row.index, "parameter", parameterBox.options.nameAt(index)))
                            return;
                        currentIndex = Qt.binding(() => parameterBox.optionPlace);
                        Session.reportRefusal(Session.project.lastError);
                    }

                    contentItem: Item {
                        // The room the arrow takes at the right: the box's own label keeps it, this line must too.
                        readonly property real arrowRoom: parameterBox.indicator ? parameterBox.indicator.width : 0
                        clip: true
                        // The closed line's own width (icons, short name, separator and full name): what the box fits,
                        // so its arrow follows the line; the popup keeps its own width.
                        implicitWidth: closedLine.fullWidth + arrowRoom

                        // Cut in its middle when the column is narrow, never under the arrow (the owner, 2026-11-22).
                        IconLine {
                            id: closedLine
                            anchors.verticalCenter: parent.verticalCenter
                            x: parameterCell.leadingRoom
                            width: Math.max(1, parent.width - parent.arrowRoom - x)
                            maximumWidth: width
                            elide: Text.ElideMiddle
                            // The leading icons give way before the name is cut to its ellipsis.
                            minimumTextWidth: EaStyle.Sizes.fontPixelSize * 3
                            segments: ParameterNames.pickerLine(parameterBox.item, row.model.parameter)
                        }
                    }
                    delegate: EaElements.MenuItem {
                        id: entry

                        required property int index
                        required property var model
                        readonly property string name: entry.model.name
                        readonly property ParameterItem item: group.parameterNamed(name)
                        readonly property bool matching: parameterBox.matches(text)

                        width: entry.parent !== null ? entry.parent.width : 0
                        height: matching ? EaStyle.Sizes.comboBoxHeight : 0
                        opacity: matching ? 1 : 0
                        topPadding: 0
                        bottomPadding: 0
                        highlighted: parameterBox.highlightedIndex === entry.index
                        hoverEnabled: parameterBox.hoverEnabled
                        // What the search reads: both names.
                        text: entry.model.text

                        contentItem: Item {
                            clip: true

                            IconLine {
                                anchors.verticalCenter: parent.verticalCenter
                                maximumWidth: Math.max(1, parent.width)
                                segments: ParameterNames.pickerLine(entry.item, entry.name)
                            }
                        }
                    }
                }
            }
            EaComponents.ListViewButton {
                horizontalAlignment: Text.AlignHCenter
                objectName: `alias.remove.${row.index}`
                fontIcon: "ed:fit-skipped-or-superseded"
                background: Item {}
                ToolTip.text: qsTr("Remove this alias")
                onClicked: Session.reportRefusal(group.aliases.remove(row.index))
            }
        }
    }

    Row {
        id: buttons

        // Whole labels where the longer fits beside its icon, else the short ones, the same on both buttons (no label
        // runs out of its button).
        readonly property bool wholeLabels: labelMetrics.advanceWidth + EaStyle.Sizes.fontPixelSize * 4 <= appendButton.width
        TextMetrics {
            id: labelMetrics
            font.family: EaStyle.Fonts.fontFamily
            font.pixelSize: EaStyle.Sizes.fontPixelSize
            text: qsTr("Duplicate selected alias")
        }

        spacing: EaStyle.Sizes.fontPixelSize

        EaElements.SideBarButton {
            id: appendButton
            objectName: "aliases.append"
            enabled: group.aliases !== null && group.aliases.parameterNames.length > 0
            ToolTip.text: enabled ? qsTr("Add an alias for an offered parameter") : qsTr("No parameter is available for an alias")
            fontIcon: "ed:add-an-item"
            text: buttons.wholeLabels ? qsTr("Add alias") : qsTr("Add")
            onClicked: Session.reportRefusal(group.aliases.append())
        }
        EaElements.SideBarButton {
            objectName: "aliases.duplicate"
            enabled: table.currentIndex >= 0 || (group.aliases && group.aliases.count > 0)
            fontIcon: "ed:duplicate-an-item"
            text: buttons.wholeLabels ? qsTr("Duplicate selected alias") : qsTr("Duplicate")
            ToolTip.text: enabled ? "" : qsTr("Nothing to duplicate: add an alias first")
            onClicked: Session.reportRefusal(group.aliases.duplicate(table.chosenRow))
        }
    }
}
