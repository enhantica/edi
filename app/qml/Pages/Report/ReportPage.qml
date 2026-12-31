// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick

import EasyApplication.Gui.Components as EaComponents

import edi.app

// The Report page (edi ADR-0036; the owner's notes 30 and 31, and the sidebar of 2026-10-13): the report's live preview
// in the main area, drawn from the report model; the sidebar's Export and Contents; reports/report.edi in Text.
WorkflowPage {
    id: page

    readonly property ProjectViewModel project: Session.project
    readonly property ReportViewModel report: project ? project.report : null
    // Export's save under way (ExportGroup.saving): the report stays built and the preview drawn until it is written.
    property bool saving: false

    pageName: "report"
    defaultInfo: project ? "" : qsTr("No report generated")
    mainTabs: [
        IconTabButton {
            objectName: "mainArea.report.tab.report"
            // The view's icon, as the page's in the app bar, and its name (ADR-0118).
            fontIcon: "ed:report"
            text: qsTr("Report")
        }
    ]
    mainItems: [
        ReportPreview {
            id: reportPreview
            objectName: "report.preview"
            report: page.report
            // Drawn while the page's main view is shown, and while a save is under way: a PDF takes its figures, every one.
            drawn: page.current && AppState.mainDrawn || page.saving
            everything: page.saving
        }
    ]
    textEnabled: project !== null
    // Main: Contents, the report's own settings in reports/report.edi, then Export, which writes the report's files
    // (the owner, 2026-12-08: Export moves here from Tools).
    basicItem: Component {
        EaComponents.SideBarColumn {
            ContentsGroup {
                report: page.report
                shown: page.current
            }
            ExportGroup {
                report: page.report
                preview: reportPreview
                shown: page.current
                onSavingChanged: page.saving = saving
            }
        }
    }
    // Info (edi ADR-0118): the rest of `reports/report.edi`, the saved reports, each category in a group made from the
    // dictionary; the report's settings are Main's Contents.
    infoEnabled: project !== null
    infoItem: Component {
        EaComponents.SideBarColumn {
            Repeater {
                model: page.project ? page.project.reportCategories : null
                delegate: CategoryGroup {
                    textSource: page.project ? page.project.reportText : null
                    shownTier: "Info"
                }
            }
        }
    }
    textItem: Component {
        TextTab {
            source: page.project ? page.project.reportText : null
            underContinue: false
        }
    }
    continueVisible: false

    // The report rebuilds at once only while this page is shown, on either side (Contents lists what the report can
    // hold; the preview rests on its own), or while a save is under way: a save that waited
    // for a calculation takes the report from its outcome, which a hidden page has only marked stale.
    Binding {
        target: page.report
        property: "active"
        value: page.current || page.saving
        when: page.report !== null
    }
}
