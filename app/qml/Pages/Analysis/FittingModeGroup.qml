// SPDX-License-Identifier: BSD-3-Clause
import QtQuick

import EasyApplication.Gui.Globals as EaGlobals
import EasyApplication.Gui.Elements as EaElements

import edi.app

// `fitting_mode`: the modes that apply to the project, by their descriptive names (the owner, 2026-10-11): single for
// one experiment, joint for several, sequential, independent or single (the shown dataset) for a scan. With only
// one, the selector shows it disabled and says why. Joint shows the joint-fit weights, the scan modes the
// sequential-fit declaration.
EaElements.GroupRow {
    id: row
    spacing: AppSizes.inputSpacing

    property AnalysisViewModel analysis: null
    readonly property bool onlyMode: row.analysis !== null && row.analysis.fittingModeOptions.count === 1

    SelectorField {
        objectName: "fittingMode.type"
        uid: "fitting_mode.type"
        options: row.analysis ? row.analysis.fittingModeOptions : null
        token: row.analysis ? row.analysis.fittingMode : ""
        writable: !row.onlyMode
        // Why it is the only mode, shown while the selector is disabled.
        disabledReason: !row.onlyMode ? "" : row.analysis.fittingMode === "joint" ? qsTr("A project with several experiments fits them all at once") : qsTr("A project with one experiment fits it on its own")
        onSelected: token => row.analysis.fittingMode = token
    }

    // A Sequential scan's parallel fits (saved with the project, as they change the results): Auto · 1 fits each file
    // from the previous one; more fits the files in batches, each batch from the previous batch's last file.
    SelectorField {
        objectName: "sequentialFit.parallelFits"
        uid: "sequential_fit.parallel_fits"
        // A count, not one of the dictionary's options: its tooltip is the item's, never an option's (the count saved
        // can be any, so no option list could name them all).
        dictionaryOptions: false
        visible: row.analysis !== null && row.analysis.fittingMode === "sequential"
        options: row.analysis ? row.analysis.parallelFitsOptions : null
        token: row.analysis ? row.analysis.parallelFits : "1"
        onSelected: token => row.analysis.parallelFits = token
    }
    // The list follows Preferences > Cores for fitting as it changes, after Preferences has applied the new count.
    Connections {
        target: Preferences
        function onEngineThreadsChanged() {
            Qt.callLater(() => {
                if (row.analysis)
                    row.analysis.refreshParallelFits();
            });
        }
    }
}
