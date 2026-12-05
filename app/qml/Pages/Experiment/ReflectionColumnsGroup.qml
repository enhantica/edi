// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements

import edi.app

// Which columns the reflection table adds besides those it always has: each reflection's sizes and strain, which the
// phases' size and strain models give after a calculation. A setting of this user, not part of the project, so it is
// on the page's Settings tab (edi ADR-0031 §2), laid out as the Analysis page's Parameters shown.
SideBarGroup {
    id: group

    readonly property string openKey: "Settings:reflectionColumns"

    objectName: "group.reflectionColumns"
    collapsed: !SideBarGroups.isOpen(openKey, group)
    onCollapsedChanged: SideBarGroups.setOpen(openKey, !collapsed, group)
    last: SideBarGroups.isLast(group)
    title: qsTr("Reflection columns")
    icon: ParameterNames.categoryIcon("refln", "")

    EaElements.CheckBox {
        objectName: "experiment.show.reflectionSizes"
        width: (EaStyle.Sizes.sideBarContentWidth - AppSizes.inputSpacing) / 2
        leftPadding: 0
        text: qsTr("Sizes and strain")
        checked: Preferences.experimentReflectionSizes
        onToggled: Preferences.experimentReflectionSizes = checked
        ToolTip.text: qsTr("Each reflection's volume- and area-weighted sizes and its apparent strain, from the phases' size and strain models")
    }
}
