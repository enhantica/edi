// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Components as EaComponents

import edi.app

// The Experiment page (easydiffractionbeta Pages/Experiment): the Experiments list and the current experiment's `.edi`
// categories in the sidebar, their content following the experiment's type (packet §2b (iii), §15.5, §15.6); its
// `.edi` in Text. The views are the window's one main view beside it (MainView).
WorkflowPage {
    id: page

    readonly property ProjectViewModel project: Session.project
    property ExperimentViewModel experiment: null
    Binding {
        target: page
        property: "experiment"
        value: page.project ? page.project.currentExperiment : null
        when: page.current
        restoreMode: Binding.RestoreNone
    }
    // Whether the shown experiment holds measured data: what only works on it is hidden or disabled without.
    readonly property bool measured: experiment !== null && !experiment.calculationOnly
    readonly property bool singleCrystal: experiment !== null && experiment.sampleForm === ExperimentViewModel.SingleCrystal

    // Each category's content, by `.edi` category id.
    readonly property var contents: ({
            "data": rangeContent,
            "data_range": rangeContent,
            "instrument": instrumentContent,
            "peak_profile": peakContent,
            "background": backgroundContent,
            "linked_structure": linkedStructureContent,
            "excluded_region": excludedRegionsContent,
            "absorption": absorptionContent,
            "surface_roughness": surfaceRoughnessContent,
            "extinction": extinctionContent,
            "preferred_orientation": preferredOrientationContent,
            "scattering_source": scatteringSourceContent,
            "refln": page.experiment && page.experiment.sampleForm === ExperimentViewModel.SingleCrystal ? singleCrystalReflectionsContent : reflectionsContent
        })
    // The Extras column, so a single crystal's reflection table can take the room left under the groups above it.
    property Flickable extrasColumn: null
    // Extras shows the same categories, and the Extras part of those that have one.
    readonly property var extrasContents: Object.assign({}, contents, {
        "peak_profile": peakExtrasContent,
        "background_estimate": backgroundExtrasContent,
        "linked_structure": phaseRatiosContent,
        "magnetic_reflections": magneticReflectionsContent
    })
    // Linked structures' Extra part, the shared phase ratios, applies to a set: several experiments and several linked
    // structures.
    readonly property bool phaseRatiosOffered: project !== null && project.experiments.count > 1 && experiment !== null && experiment.linkedStructures !== null && experiment.linkedStructures.count > 1

    pageName: "experiment"
    // Its own main view: Pattern, and Stacked and Map with several datasets (the owner, 2026-11-14 item 5).
    pageView: Component {
        MainView {
            shown: page.current
            defaultKey: "pattern"
            pageKey: "experiment"
            tabKeys: ["pattern", "meascalc", "stacked", "map"]
        }
    }
    onCurrentChanged: if (current && pageViewItem)
        AppState.mainView = pageViewItem
    onPageViewItemChanged: if (current && pageViewItem)
        AppState.mainView = pageViewItem
    extrasEnabled: experiment !== null
    textEnabled: experiment !== null
    basicItem: Component {
        EaComponents.SideBarColumn {
            ExperimentsGroup {
                id: experimentsGroup
                project: page.project
                pageShown: page.basicShown
            }
            BanksGroup {
                project: page.project
                onInstrumentMenuRequested: (experiment, anchor, block) => experimentsGroup.openInstrumentMenu(experiment, anchor, [block])
            }
            DatasetsGroup {
                project: page.project
                onDataMenuRequested: (experiment, anchor, replacing, adding) => experimentsGroup.openDataMenu(experiment, anchor, replacing, adding)
                pageShown: page.basicShown
            }
            Repeater {
                // One list following the current experiment's categories, so a next experiment keeps the groups
                // (ADR-0102 rule 2).
                model: CategoryListMirror {
                    source: page.experiment ? page.experiment.categories : null
                }
                delegate: CategoryGroup {
                    textSource: page.experiment ? page.experiment.text : null
                    shownTier: "Basic"
                    contents: page.contents
                    measured: page.measured
                    // The range is a powder pattern's grid; a single crystal calculates reflections (the owner, 2026-12-10).
                    admitted: categoryId !== "data_range" || !page.singleCrystal
                }
            }
        }
    }
    extrasItem: Component {
        EaComponents.SideBarColumn {
            id: extrasColumn
            Binding {
                target: page
                property: "extrasColumn"
                value: extrasColumn
            }
            Repeater {
                // One list following the current experiment's categories, so a next experiment keeps the groups
                // (ADR-0102 rule 2).
                model: CategoryListMirror {
                    source: page.experiment ? page.experiment.categories : null
                }
                delegate: CategoryGroup {
                    textSource: page.experiment ? page.experiment.text : null
                    shownTier: "Extras"
                    contents: page.extrasContents
                    measured: page.measured
                    // Background estimation is a tool, on Tools (owner, 2026-11-28, sidebar tabs by role).
                    admitted: categoryId !== "background_estimate" && (categoryId !== "linked_structure" || page.phaseRatiosOffered)
                    // A single crystal's reflections stay here with their include and exclude control (edi ADR-0118).
                    alsoShown: categoryId === "refln" && page.singleCrystal
                }
            }
        }
    }
    // Info (edi ADR-0118): what the experiment's data and calculation give and the user only reads: the measured data
    // and, for a powder, the reflections.
    infoItem: Component {
        EaComponents.SideBarColumn {
            Repeater {
                model: CategoryListMirror {
                    source: page.experiment ? page.experiment.categories : null
                }
                delegate: CategoryGroup {
                    textSource: page.experiment ? page.experiment.text : null
                    shownTier: "Info"
                    contents: page.contents
                    measured: page.measured
                    admitted: !(categoryId === "refln" && page.singleCrystal)
                }
            }
        }
    }
    // Tools (owner, 2026-11-28, sidebar tabs by role; edi ADR-0017 §2): what acts on the experiment without being one of
    // its categories. Background estimation, then the k-vector search.
    // Both work on measured data.
    toolsFilled: measured
    toolsItem: Component {
        EaComponents.SideBarColumn {
            Repeater {
                model: CategoryListMirror {
                    source: page.experiment ? page.experiment.categories : null
                }
                delegate: CategoryGroup {
                    textSource: page.experiment ? page.experiment.text : null
                    shownTier: "Extras"
                    contents: page.extrasContents
                    measured: page.measured
                    admitted: categoryId === "background_estimate"
                }
            }
            KSearchGroup {
                visible: page.measured
            }
        }
    }
    // How the page shows and runs (edi ADR-0031 §2): the reflection table's columns, and the threads a calculation runs
    // on, read-only, a Preferences setting.
    settingsItem: Component {
        EaComponents.SideBarColumn {
            // A single crystal's reflection table has no size columns.
            ReflectionColumnsGroup {
                visible: !page.singleCrystal
            }
            PerformanceGroup {
                shows: "threads"
            }
        }
    }
    textItem: Component {
        TextTab {
            source: page.experiment ? page.experiment.text : null
        }
    }
    continueText: qsTr("Continue")
    onContinueClicked: AppState.open(AppState.Page.Analysis)

    Component {
        id: rangeContent
        MeasuredRangeGroup {
            experiment: page.experiment
        }
    }
    Component {
        id: instrumentContent
        InstrumentGroup {
            experiment: page.experiment
        }
    }
    Component {
        id: peakContent
        PeakGroup {
            experiment: page.experiment
        }
    }
    Component {
        id: singleCrystalReflectionsContent
        // The observed threshold above the reflection table (edi ADR-0050).
        Column {
            spacing: AppSizes.groupContentSpacing
            ObservedThresholdRow {
                experiment: page.experiment
            }
            ReflectionAdmissionRow {
                experiment: page.experiment
            }
            SingleCrystalTable {
                id: reflectionTable

                // From the column's height and where the table starts in it, never from the table's own height, so a
                // new row count cannot move the room it was taken from (a half-pixel rounding made it flicker).
                // Set after the column has laid out: the table's place is read, not bound.
                function place() {
                    ApplicationInfo.placeReflectionTable();
                }

                experiment: page.experiment
                Component.onCompleted: Qt.callLater(place)
                Connections {
                    target: page.extrasColumn
                    function onHeightChanged() {
                        Qt.callLater(reflectionTable.place);
                    }
                    function onContentHeightChanged() {
                        Qt.callLater(reflectionTable.place);
                    }
                }
            }
        }
    }
    Component {
        id: reflectionsContent
        ReflectionsGroup {
            experiment: page.experiment
            showSizes: Preferences.experimentReflectionSizes
        }
    }
    Component {
        id: phaseRatiosContent
        PhaseRatiosGroup {
            experiment: page.experiment
            project: page.project
        }
    }
    Component {
        id: magneticReflectionsContent
        MagneticReflectionsGroup {
            experiment: page.experiment
        }
    }
    Component {
        id: peakExtrasContent
        PeakExtrasGroup {
            experiment: page.experiment
        }
    }
    Component {
        id: backgroundExtrasContent
        BackgroundExtrasGroup {
            experiment: page.experiment
        }
    }
    Component {
        id: backgroundContent
        BackgroundGroup {
            experiment: page.experiment
        }
    }
    Component {
        id: linkedStructureContent
        LinkedStructureGroup {
            experiment: page.experiment
            project: page.project
        }
    }
    Component {
        id: excludedRegionsContent
        ExcludedRegionsGroup {
            experiment: page.experiment
        }
    }
    Component {
        id: absorptionContent
        AbsorptionGroup {
            experiment: page.experiment
        }
    }
    Component {
        id: surfaceRoughnessContent
        SurfaceRoughnessGroup {
            experiment: page.experiment
        }
    }
    Component {
        id: extinctionContent
        ExtinctionGroup {
            experiment: page.experiment
        }
    }
    Component {
        id: preferredOrientationContent
        PreferredOrientationGroup {
            experiment: page.experiment
        }
    }
    Component {
        id: scatteringSourceContent
        ScatteringSourceGroup {
            experiment: page.experiment
        }
    }
}
