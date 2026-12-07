// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick

import EasyApplication.Gui.Style as EaStyle

import EasyApplication.Gui.Elements as EaElements

import edi.app

// `microstructure`, the Peak profile · Microstructure group (ADR-0129): the phase, when several are linked, then its
// size and strain models, the crystallite shape when the size model is one, the fields its models read (the isotropic
// terms of an Isotropic model, a shape's lengths and the angles its class has), then the models' coefficients by basis
// label. Six columns: the three selectors share one row, and the numbers run six to a row, so a model's terms (the six
// Stephens terms, say) fit one row.
Column {
    id: group

    property ExperimentViewModel experiment: null

    spacing: AppSizes.groupContentSpacing
    readonly property int gridColumns: AppSizes.fieldColumns(6, 6, EaStyle.Sizes.sideBarContentWidth, AppSizes.inputSpacing, "deg\u00b2")

    // A selector shares its row with every child of it, shown or not, so each row holds only those shown together.
    EaElements.GroupRow {
        spacing: AppSizes.inputSpacing
        visible: group.experiment !== null && group.experiment.broadeningPhaseOptions.count > 1
        SelectorField {
            objectName: "microstructure.structure_id"
            uid: "microstructure.structure_id"
            options: group.experiment ? group.experiment.broadeningPhaseOptions : null
            token: group.experiment ? group.experiment.broadeningPhase : ""
            onSelected: token => group.experiment.broadeningPhase = token
        }
    }
    EaElements.GroupRow {
        spacing: AppSizes.inputSpacing
        visible: group.experiment !== null && group.experiment.broadeningPhase !== ""
        SelectorField {
            objectName: "microstructure.size_model"
            uid: "microstructure.size_model"
            options: group.experiment ? group.experiment.sizeModelOptions : null
            token: group.experiment ? group.experiment.sizeModel : ""
            // A refused choice keeps the old one and says why, as the other groups' selectors do.
            onSelected: token => {
                group.experiment.sizeModel = token;
                refusal = group.experiment.lastError;
            }
        }
        SelectorField {
            objectName: "microstructure.strain_model"
            uid: "microstructure.strain_model"
            options: group.experiment ? group.experiment.strainModelOptions : null
            token: group.experiment ? group.experiment.strainModel : ""
            // A refused choice keeps the old one and says why, as the other groups' selectors do.
            onSelected: token => {
                group.experiment.strainModel = token;
                refusal = group.experiment.lastError;
            }
        }
        // A third of the row whether shown or not, so the two models keep their width.
        SelectorField {
            visible: group.experiment !== null && group.experiment.sizeModel === "shape"
            objectName: "microstructure_shape.shape"
            uid: "microstructure_shape.shape"
            options: group.experiment ? group.experiment.crystalliteShapeOptions : null
            token: group.experiment ? group.experiment.crystalliteShape : ""
            note: !group.experiment ? "" : group.experiment.shapeHint === "platelet" ? Session.label("microstructure.size_axial_form=platelet") : group.experiment.shapeHint === "needle" ? Session.label("microstructure.size_axial_form=needle") : ""
            // A refused choice keeps the old one and says why, as the other groups' selectors do.
            onSelected: token => {
                group.experiment.crystalliteShape = token;
                refusal = group.experiment.lastError;
            }
        }
    }

    // An orthorhombic cylinder's axis, a third of its row like the selectors above.
    EaElements.GroupRow {
        spacing: AppSizes.inputSpacing
        visible: group.experiment !== null && group.experiment.showsShapeAxis
        SelectorField {
            objectName: "microstructure_shape.shape_axis"
            uid: "microstructure_shape.shape_axis"
            options: group.experiment ? group.experiment.shapeAxisOptions : null
            token: group.experiment ? group.experiment.shapeAxis : ""
            onSelected: token => {
                group.experiment.shapeAxis = token;
                refusal = group.experiment.lastError;
            }
        }
        Item {}
        Item {}
    }

    ParameterGrid {
        visible: fieldCount > 0
        fields: group.experiment ? group.experiment.shapeFields : null
        prefix: "microstructure_shape"
        sharedColumns: group.gridColumns
    }

    ParameterGrid {
        visible: fieldCount > 0
        fields: group.experiment ? group.experiment.broadeningFields : null
        prefix: "microstructure"
        sharedColumns: group.gridColumns
    }

    ParameterGrid {
        visible: fieldCount > 0
        fields: group.experiment ? group.experiment.sizeCoefficients : null
        prefix: "microstructure_size_coefficient"
        namesAsLabels: true
        sharedColumns: group.gridColumns
    }

    ParameterGrid {
        visible: fieldCount > 0
        fields: group.experiment ? group.experiment.strainCoefficients : null
        prefix: "microstructure_strain_coefficient"
        namesAsLabels: true
        sharedColumns: group.gridColumns
    }
}
