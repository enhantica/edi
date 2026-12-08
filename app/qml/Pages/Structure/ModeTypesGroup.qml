// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Components as EaComponents

import edi.app

SideBarGroup {
    id: group

    property StructureViewModel structure: null
    readonly property var families: [
        {
            token: "mag",
            id: "magnetic",
            name: qsTr("Magnetic")
        },
        {
            token: "displ",
            id: "displacive",
            name: qsTr("Displacive")
        },
        {
            token: "occ",
            id: "occupancy",
            name: qsTr("Occupancy")
        },
        {
            token: "strain",
            id: "strain",
            name: qsTr("Strain")
        }
    ].filter(family => family.token !== "mag" || structure?.magnetic)
    readonly property var descriptions: [qsTr("Atom-based"), qsTr("Mode-based")]

    objectName: "group.iso_mode_type"
    title: qsTr("Mode types")
    icon: "wave-square"
    pinKey: "Basic:iso_mode_type"
    visible: structure !== null
    collapsed: !SideBarGroups.isOpen(pinKey, group)
    onCollapsedChanged: SideBarGroups.setOpen(pinKey, !collapsed, group)
    titleHelp: qsTr("Choose which families use mode amplitudes. Modes use this structure's own sites, parent space group and transform.")

    Column {
        spacing: AppSizes.groupContentSpacing

        DataTable {
            objectName: "modeTypes.list"
            sourceModel: group.families

            FontMetrics {
                id: selectorMetrics
                font.family: EaStyle.Fonts.fontFamily
                font.pixelSize: EaStyle.Sizes.fontPixelSize
            }
            readonly property real descriptionWidth: Math.ceil(Math.max(...group.descriptions.map(option => selectorMetrics.advanceWidth(option)))) + EaStyle.Sizes.fontPixelSize * 2.5
            columnKinds: ["index", "text", descriptionWidth]
            columnTexts: ["", "name", ""]

            header: EaComponents.ListViewHeader {
                EaComponents.ListViewLabel {
                    horizontalAlignment: Text.AlignHCenter
                }
                EaComponents.ListViewLabel {
                    horizontalAlignment: Text.AlignLeft
                    text: qsTr("Type")
                }
                EaComponents.ListViewLabel {
                    horizontalAlignment: Text.AlignLeft
                    text: qsTr("Description")
                }
            }

            delegate: TableRow {
                id: row

                required property var modelData
                readonly property bool modeBased: group.structure?.modeFamilies.includes(modelData.token) ?? false

                EaComponents.ListViewLabel {
                    horizontalAlignment: Text.AlignHCenter
                    marksCurrentRow: true
                    text: row.index + 1
                }
                EaComponents.ListViewLabel {
                    horizontalAlignment: Text.AlignLeft
                    text: row.modelData.name
                }
                ComboCell {
                    SearchableComboBox {
                        objectName: `modeTypes.${row.modelData.id}.description`
                        horizontalAlignment: Text.AlignLeft
                        inTable: true
                        anchors.verticalCenter: parent.verticalCenter
                        model: group.descriptions
                        currentIndex: row.modeBased ? 1 : 0
                        ToolTip.text: row.modeBased ? qsTr("Use individual values and keep the values the modes give") : qsTr("Use amplitudes against this structure's own reference")
                        onActivated: index => {
                            currentIndex = Qt.binding(() => row.modeBased ? 1 : 0);
                            if (!group.structure || (index === 1) === row.modeBased)
                                return;
                            const token = row.modelData.token;
                            const selected = Array.from(group.structure.modeFamilies);
                            const next = index === 1 ? selected.concat(token) : selected.filter(family => family !== token);
                            const refusal = group.structure.setModeFamilies(next);
                            if (refusal !== "")
                                Session.reportRefusal(refusal);
                        }
                    }
                }
            }
        }
    }
}
