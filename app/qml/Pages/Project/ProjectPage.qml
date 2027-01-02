// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick

import EasyApplication.Gui.Globals as EaGlobals
import EasyApplication.Gui.Components as EaComponents

import edi.app

// The Project page (easydiffractionbeta Pages/Project): the project's description in the main area;
// Project, Examples and Recent projects in the sidebar; how standard uncertainties are written in Extra;
// the project block's `.edi` in Text.
WorkflowPage {
    id: page

    // The page stays when another project replaces the open one (edi ADR-0052): it lets go of a project before that one
    // is retired, and shows the next as a page made for it would.
    property bool letGo: false
    readonly property ProjectViewModel project: letGo ? null : Session.project
    // Untitled work is not a project yet: the page looks as it does with none until it is created (edi ADR-0017 §13).
    readonly property bool created: project !== null && !Session.untitled

    Connections {
        target: Session
        function onProjectAboutToChange() {
            page.letGo = true;
            page.leaveUnfinishedTabs();
        }
        function onProjectChanged() {
            page.letGo = false;
            page.buildLeftTabs();
            page.textDirty = false;
            page.showSidebarTab(false);
            // Main stays as the user left it: the group an example or a recent project was opened from stays open at
            // its row and scroll (the owner, 2026-12-11).
        }
    }

    pageName: "project"
    tabsFollow: true
    // The examples' rows, once made, stay while another project's pages are built.
    property bool rowsDue: false
    onRestDueChanged: if (restDue)
        rowsDue = true
    defaultInfo: created ? "" : qsTr("No project yet")
    mainTabs: [
        IconTabButton {
            objectName: "mainArea.project.tab.description"
            // The view's icon, as the page's in the app bar, and its name (ADR-0118).
            fontIcon: "ed:project"
            text: qsTr("Project")
        }
    ]
    mainItems: [
        DescriptionTab {
            project: page.created ? page.project : null
        }
    ]
    textEnabled: created
    // Extra and Info stay loaded while another project replaces this one. Dropped while still being built, they would
    // be given the new project before they are deleted, and Qt 6.11.2 crashes on that.
    extrasEnabled: created || letGo
    basicItem: Component {
        EaComponents.SideBarColumn {
            GetStartedGroup {}
            ExamplesGroup {
                rowsDue: page.rowsDue || page.restDue
            }
            RecentProjectsGroup {}
        }
    }
    extrasItem: Component {
        EaComponents.SideBarColumn {
            StandardUncertaintiesGroup {
                project: page.project
            }
            // The rest of `project.edi`, each category in a group made from the dictionary; the standard
            // uncertainties have theirs above, the report's settings theirs on the Report page.
            Repeater {
                model: page.project ? page.project.categories : null
                delegate: CategoryGroup {
                    shownTier: "Extras"
                    textSource: page.project ? page.project.metadataText : null
                    admitted: categoryId !== "su_format" && categoryId !== "report"
                }
            }
        }
    }
    // Info: what the program writes in `project.edi`, its times and location, to read (edi ADR-0118).
    infoItem: Component {
        EaComponents.SideBarColumn {
            Repeater {
                model: page.project ? page.project.categories : null
                delegate: CategoryGroup {
                    shownTier: "Info"
                    textSource: page.project ? page.project.metadataText : null
                    admitted: categoryId === "metadata"
                    alsoShown: true
                    programItemsOnly: true
                }
            }
        }
    }
    // Settings: whether this project's measured data is saved with it, kept in the app's settings for the project,
    // never in its `.edi` text (owner, 2026-11-28, sidebar tabs by role; edi ADR-0017 §2).
    settingsItem: Component {
        EaComponents.SideBarColumn {
            SaveDataGroup {
                project: page.project
            }
        }
    }
    textItem: Component {
        TextTab {
            source: page.project ? page.project.metadataText : null
        }
    }
    continueText: qsTr("Continue")
    // As the tab does: the window starts untitled work once the page is there (Main.qml).
    onContinueClicked: EaGlobals.Vars.appBarCurrentIndex = AppState.Page.Structure
}
