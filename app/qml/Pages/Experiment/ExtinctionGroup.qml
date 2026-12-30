// SPDX-License-Identifier: BSD-3-Clause
import QtQuick

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements

import edi.app

// `extinction`: a single crystal's extinction type, then that type's fields (edi ADR-0049): none, the mosaic
// distribution and spread for type I, the domain radius for type II, all three for mixed, Larson's coefficient or its
// six-term tensor. Its names are the dictionary's (edi ADR-0051).
Column {
    id: group

    property ExperimentViewModel experiment: null

    spacing: AppSizes.groupContentSpacing
    // One grid for the group: the two selectors stand on the fields' columns, each over half of them.
    readonly property int gridColumns: inline ? 2 : grid.visible && grid.columns > 0 ? grid.columns : 2
    readonly property real columnWidth: (EaStyle.Sizes.sideBarContentWidth - (gridColumns - 1) * AppSizes.inputSpacing) / gridColumns
    readonly property int selectorSpan: Math.max(1, Math.floor(gridColumns / 2))
    readonly property real selectorWidth: columnWidth * selectorSpan + (selectorSpan - 1) * AppSizes.inputSpacing

    // A type with one field (type II's radius, Larson's coefficient) and no distribution selector: the field stands
    // beside the type selector, one selector and one field sharing a row (the owner, 2026-11-30).
    readonly property bool inline: grid.fieldCount === 1 && !(experiment !== null && experiment.mosaicDistribution !== "")

    EaElements.GroupRow {
        id: selectorRow
        spacing: AppSizes.inputSpacing
        SelectorField {
            width: group.selectorWidth
            objectName: "extinction.type"
            uid: "extinction.type"
            options: group.experiment ? group.experiment.extinctionTypeOptions : null
            token: group.experiment ? group.experiment.extinctionType : ""
            optionDisabledReason: qsTr("Needs the reflections as measured: set Merge to None")
            onSelected: token => group.experiment.extinctionType = token
        }
        SelectorField {
            width: group.selectorWidth
            objectName: "extinction.mosaicDistribution"
            visible: group.experiment !== null && group.experiment.mosaicDistribution !== ""
            uid: "extinction.mosaic_distribution"
            options: group.experiment ? group.experiment.mosaicDistributionOptions : null
            token: group.experiment ? group.experiment.mosaicDistribution : ""
            onSelected: token => group.experiment.mosaicDistribution = token
        }
    }

    ParameterGrid {
        id: grid
        // One grid, moved into the selector's row while inline, so its fields are never made twice.
        parent: group.inline ? selectorRow : group
        rowWidth: group.inline ? (EaStyle.Sizes.sideBarContentWidth - AppSizes.inputSpacing) / 2 : EaStyle.Sizes.sideBarContentWidth
        sharedColumns: group.inline ? 1 : 0
        fields: group.experiment ? group.experiment.extinction : null
        prefix: "extinction"

        // The type's fields on one line, at equal widths, anisotropic Larson's six coefficients too; a lone field
        // (Larson's coefficient) as wide as the type selector above it (the owner, 2026-10-23 and 2026-10-24).
        maxColumns: fieldCount > 1 ? Math.max(3, fieldCount) : 2
        fillRows: fieldCount > 1
    }
}
