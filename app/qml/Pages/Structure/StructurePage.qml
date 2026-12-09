// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Components as EaComponents

import edi.app

// The Structure page (easydiffractionbeta Pages/Model): the Structures list and the current structure's `.edi`
// categories in the sidebar (packet §2b (ii), §15.6), with the structure view's Appearance group on Extras; the
// structure block's `.edi` in Text. The views are the window's one main view beside it (MainView).
WorkflowPage {
    id: page

    readonly property ProjectViewModel project: Session.project
    property StructureViewModel structure: null
    Binding {
        target: page
        property: "structure"
        value: page.project ? page.project.currentStructure : null
        when: page.current
        restoreMode: Binding.RestoreNone
    }

    // All structures are Atom-based here until mode-based structures are available.
    readonly property var modeCategories: ["iso_magneticmode", "iso_displacivemode", "iso_occupancymode", "iso_rotationalmode", "iso_strainmode"]

    // Each category's content, by `.edi` category id.
    readonly property var contents: ({
            "space_group": spaceGroupContent,
            "cell": cellContent,
            "atom_site": atomSitesContent,
            "atom_site_aniso": atomSiteAdpContent,
            "atom_site_moment": atomSiteMomentContent,
            "magnetic_form_factor": magneticFormFactorsContent,
            "space_group_magn": magneticSpaceGroupContent,
            "space_group_magn_symbols": magneticSymbolsContent,
            "parent_space_group": parentSpaceGroupContent,
            "parent_propagation_vector": propagationVectorsContent,
            "iso_magneticmode": symmetryModesContent,
            "iso_mode_type": modeTypesContent,
            "iso_displacivemode": displaciveModesContent,
            "iso_occupancymode": occupancyModesContent,
            "iso_strainmode": strainModesContent,
            "iso_rotationalmode": rotationalModesContent,
            "scattering_length": scatteringLengthsContent,
            "geom": geomContent,
            "geom_bond": bondsContent
        })

    pageName: "structure"
    // Its own main view: Structure, and Pattern disabled until there is one (the owner, 2026-11-14 item 5).
    pageView: Component {
        MainView {
            shown: page.current
            defaultKey: "structure"
            pageKey: "structure"
            tabKeys: ["structure", "pattern"]
        }
    }
    onCurrentChanged: if (current && pageViewItem)
        AppState.mainView = pageViewItem
    onPageViewItemChanged: if (current && pageViewItem)
        AppState.mainView = pageViewItem
    extrasEnabled: structure !== null
    textEnabled: structure !== null
    basicItem: Component {
        EaComponents.SideBarColumn {
            StructuresGroup {
                project: page.project
            }
            Repeater {
                // One list following the current structure's categories, so a next structure keeps the groups
                // (ADR-0102 rule 2).
                model: CategoryListMirror {
                    source: page.structure ? page.structure.categories : null
                }
                delegate: CategoryGroup {
                    textSource: page.structure ? page.structure.text : null
                    shownTier: "Basic"
                    admitted: !page.modeCategories.includes(categoryId)
                    contents: page.contents
                }
            }
        }
    }
    extrasItem: Component {
        EaComponents.SideBarColumn {
            Repeater {
                // One list following the current structure's categories, so a next structure keeps the groups
                // (ADR-0102 rule 2).
                model: CategoryListMirror {
                    source: page.structure ? page.structure.categories : null
                }
                delegate: CategoryGroup {
                    textSource: page.structure ? page.structure.text : null
                    shownTier: "Extras"
                    admitted: !page.modeCategories.includes(categoryId)
                    contents: page.contents
                }
            }
        }
    }
    // Info (edi ADR-0118): what the structure gives and the user only reads: the symmetry operators and the atoms in
    // the cell, then the magnetic operators, centring vectors, moments in the cell and the group's symbols.
    infoItem: Component {
        EaComponents.SideBarColumn {
            Repeater {
                model: CategoryListMirror {
                    source: page.structure ? page.structure.categories : null
                }
                delegate: CategoryGroup {
                    textSource: page.structure ? page.structure.text : null
                    shownTier: "Info"
                    admitted: !page.modeCategories.includes(categoryId)
                    contents: page.contents
                }
            }
        }
    }
    // Tools (owner, 2026-11-28, sidebar tabs by role; edi ADR-0017 §2): the magnetic symmetry analysis.
    toolsItem: Component {
        EaComponents.SideBarColumn {
            MagneticAnalysisGroup {
                project: page.project
                structure: page.structure
                popupComponent: magneticAnalysisComponent
            }
        }
    }
    // Settings: how the page shows the structure, the view's appearance and polyhedra (moved from Extra, owner,
    // 2026-11-28, sidebar tabs by role).
    settingsItem: Component {
        EaComponents.SideBarColumn {
            AppearanceGroup {
                options: page.project ? page.project.structureViewOptions : null
                controller: page.pageViewItem ? page.pageViewItem.structureController : null
                structure: page.structure
            }
            PolyhedraGroup {
                options: page.project ? page.project.structureViewOptions : null
            }
        }
    }
    textItem: Component {
        TextTab {
            source: page.structure ? page.structure.text : null
        }
    }
    continueText: qsTr("Continue")
    onContinueClicked: AppState.open(AppState.Page.Experiment)

    Component {
        id: spaceGroupContent
        SpaceGroupGroup {
            structure: page.structure
        }
    }
    Component {
        id: magneticAnalysisComponent
        MagneticPopup {}
    }
    Component {
        id: cellContent
        CellGroup {
            structure: page.structure
        }
    }
    Component {
        id: atomSitesContent
        AtomSitesGroup {
            structure: page.structure
        }
    }
    Component {
        id: atomSiteAdpContent
        AtomSiteAdpGroup {
            structure: page.structure
        }
    }
    Component {
        id: magneticSpaceGroupContent
        MagneticSpaceGroupGroup {
            structure: page.structure
        }
    }
    Component {
        id: magneticSymbolsContent
        MagneticSymbolsGroup {
            structure: page.structure
        }
    }
    Component {
        id: parentSpaceGroupContent
        ParentSpaceGroupGroup {
            structure: page.structure
        }
    }
    Component {
        id: propagationVectorsContent
        PropagationVectorsGroup {
            structure: page.structure
        }
    }
    Component {
        id: modeTypesContent
        ModeTypesGroup {
            structure: page.structure
        }
    }
    Component {
        id: displaciveModesContent
        DistortionModesGroup {
            structure: page.structure
            modeType: "displacive"
        }
    }
    Component {
        id: occupancyModesContent
        DistortionModesGroup {
            structure: page.structure
            modeType: "occupancy"
        }
    }
    Component {
        id: strainModesContent
        DistortionModesGroup {
            structure: page.structure
            modeType: "strain"
        }
    }
    Component {
        id: rotationalModesContent
        RotationalModesGroup {
            structure: page.structure
        }
    }
    Component {
        id: symmetryModesContent
        SymmetryModesGroup {
            structure: page.structure
        }
    }
    Component {
        id: atomSiteMomentContent
        AtomSiteMomentGroup {
            structure: page.structure
            options: page.project ? page.project.structureViewOptions : null
        }
    }
    Component {
        id: magneticFormFactorsContent
        MagneticFormFactorsGroup {
            structure: page.structure
        }
    }
    Component {
        id: geomContent
        GeomGroup {
            structure: page.structure
        }
    }
    Component {
        id: bondsContent
        BondsGroup {
            structure: page.structure
        }
    }
    Component {
        id: scatteringLengthsContent
        ScatteringLengthsGroup {
            structure: page.structure
        }
    }
}
