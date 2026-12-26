.pragma library

var callers = [
    {
        "component": "GeneratedGroup",
        "path": "app/qml/Components/GeneratedGroup.qml",
        "owner": "generated",
        "names": [
            "generated.*"
        ]
    },
    {
        "component": "FittingModeGroup",
        "path": "app/qml/Pages/Analysis/FittingModeGroup.qml",
        "owner": "analysis",
        "names": [
            "fittingMode.type",
            "sequentialFit.parallelFits"
        ]
    },
    {
        "component": "MinimizerGroup",
        "path": "app/qml/Pages/Analysis/MinimizerGroup.qml",
        "owner": "analysis",
        "magnetic": true,
        "names": [
            "minimizer.type",
            "minimizer.descent",
            "minimizer.stopRule",
            "minimizer.momentsNearZero"
        ],
        "choices": {
            "minimizer.stopRule": {"property": "stopRule", "tokens": ["chi_square_change", "shift_su", "chi_square_change shift_su"]},
            "minimizer.momentsNearZero": {"property": "momentsNearZero", "tokens": ["try_exact_zero", "keep_free"]}
        }
    },
    {
        "component": "AbsorptionGroup",
        "path": "app/qml/Pages/Experiment/AbsorptionGroup.qml",
        "owner": "experiment",
        "names": [
            "absorption.type"
        ]
    },
    {
        "component": "SurfaceRoughnessGroup",
        "path": "app/qml/Pages/Experiment/SurfaceRoughnessGroup.qml",
        "owner": "experiment",
        "example": "pd-xray-cwl_ceo2-round-robin",
        "names": [
            "surface_roughness.type"
        ]
    },
    {
        "component": "BackgroundExtrasGroup",
        "path": "app/qml/Pages/Experiment/BackgroundExtrasGroup.qml",
        "owner": "experiment",
        "names": [
            "background_estimate.use_model",
            "background_estimate.method",
            "background_estimate.mode"
        ]
    },
    {
        "component": "BackgroundGroup",
        "path": "app/qml/Pages/Experiment/BackgroundGroup.qml",
        "owner": "experiment",
        "names": [
            "background.type"
        ]
    },
    {
        "component": "ExperimentTypeGroup",
        "path": "app/qml/Pages/Experiment/ExperimentTypeGroup.qml",
        "owner": "experiment",
        "names": [
            "experiments.typeDialog.type.sampleForm",
            "experiments.typeDialog.type.beamMode",
            "experiments.typeDialog.type.radiationProbe",
            "experiments.typeDialog.type.scatteringType",
            "experiments.typeDialog.type.dimensionality",
            "experiments.typeDialog.type.polarisation"
        ]
    },
    {
        "component": "ExtinctionGroup",
        "path": "app/qml/Pages/Experiment/ExtinctionGroup.qml",
        "owner": "experiment",
        "names": [
            "extinction.type",
            "extinction.mosaicDistribution"
        ]
    },
    {
        "component": "InstrumentGroup",
        "path": "app/qml/Pages/Experiment/InstrumentGroup.qml",
        "owner": "experiment",
        "names": [
            "instrument.facility",
            "instrument.name"
        ]
    },
    {
        "component": "ObservedThresholdRow",
        "path": "app/qml/Pages/Experiment/ObservedThresholdRow.qml",
        "owner": "experiment",
        "names": [
            "reflns.thresholdBasis"
        ]
    },
    {
        "component": "PeakGroup",
        "path": "app/qml/Pages/Experiment/PeakGroup.qml",
        "owner": "experiment",
        "names": [
            "peak_profile.function",
            "peak_profile.width_model"
        ]
    },
    {
        "component": "ReflectionAdmissionRow",
        "path": "app/qml/Pages/Experiment/ReflectionAdmissionRow.qml",
        "owner": "experiment",
        "fixture": "sc-neut-cwl_tb2ti2o7-heidi_exclusions",
        "names": [
            "reflns.merge",
            "reflns.absences"
        ]
    },
    {
        "component": "ScatteringSourceGroup",
        "path": "app/qml/Pages/Experiment/ScatteringSourceGroup.qml",
        "owner": "experiment",
        "names": [
            "scatteringSource.*"
        ]
    },
    {
        "component": "AppearanceGroup",
        "path": "app/qml/Pages/Structure/AppearanceGroup.qml",
        "owner": "appearance",
        "magnetic": true,
        "names": [
            "structure.appearance.momentView"
        ],
        "choices": {
            "structure.appearance.momentView": {"property": "momentView", "tokens": ["through_atom", "from_centre", "from_surface"]}
        }
    },
    {
        "component": "PolyhedraGroup",
        "path": "app/qml/Pages/Structure/PolyhedraGroup.qml",
        "owner": "polyhedra",
        "names": [
            "structure.polyhedra.colour",
            "structure.polyhedra.extent"
        ]
    },
    {
        "component": "AtomSiteMomentGroup",
        "path": "app/qml/Pages/Structure/AtomSiteMomentGroup.qml",
        "owner": "moments",
        "magnetic": true,
        "names": ["atomSiteMoments.form"],
        "choices": {
            "atomSiteMoments.form": {"property": "momentForm", "tokens": ["crystal_axes", "cartesian", "spherical"]}
        }
    }
];
