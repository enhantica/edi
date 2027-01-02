// SPDX-License-Identifier: BSD-3-Clause
pragma Singleton

import QtQuick

import edi.app

import EasyApplication.Gui.Style as EaStyle

// How a fit ended, drawn one way everywhere (edi ADR-0017 §17): the status bar's summary, the results window's
// Overall status row and the Fit column of the experiment lists all take the icon, word and colour of an
// outcome key (FitViewModel.outcome, recorded_outcome) from here. A scan's outcome is its worst file's. An
// experiment the last fit did not take part in (an empty key) is "Not fitted": a hollow circle in the minor colour,
// drawn rather than taken from the icon font, whose solid face has no hollow circle (`ring`).
QtObject {
    readonly property real markDiameter: Math.round(EaStyle.Sizes.mediumIconPixelSize * 0.8)

    function datasetMark(fitted: bool, outdated = false): var {
        if (outdated)
            return {
                "icon": icon("outdated"),
                "color": color("outdated"),
                "ring": false,
                "fitMark": "outdated",
                "slot": true
            };
        return {
            "icon": fitted ? icon("success") : "",
            "color": fitted ? color("success") : EaStyle.Colors.themeForegroundDisabled,
            "ring": !fitted,
            "fitMark": fitted ? "fitted" : "empty",
            "slot": true
        };
    }

    function experimentMark(fitted: int, total: int): var {
        if (fitted <= 0 || total <= 0)
            return [datasetMark(false)];
        if (fitted >= total)
            return [datasetMark(true)];
        const green = color("success");
        return [
            {
                "icon": "fa-solid:adjust",
                "color": green,
                "fitMark": "partial",
                "slot": true
            },
            {
                "text": `${fitted}/${total}`,
                "color": green,
                "fitCount": true
            }
        ];
    }

    // The separator between the fit area's items, inside and beside the progress bar.
    readonly property string separator: " · "

    function icon(key) {
        return ApplicationInfo.fitOutcomePresentation(ApplicationInfo.FitIcon, key, undefined);
    }

    // Whether the outcome is drawn as the hollow "Not fitted" circle.
    function ring(key) {
        return ApplicationInfo.fitOutcomePresentation(ApplicationInfo.FitRing, key, undefined);
    }

    function word(key) {
        return ApplicationInfo.fitOutcomePresentation(ApplicationInfo.FitWord, key, undefined);
    }

    // What a dataset's round mark says: a file changed since its fit, or one the fit did not record, in a sentence.
    function datasetWord(key) {
        return key === "outdated" || key === "unrecorded" ? meaning(key) : word(key);
    }

    // What the outcome means, for a tooltip.
    function meaning(key) {
        return ApplicationInfo.fitOutcomePresentation(ApplicationInfo.FitMeaning, key, undefined);
    }

    // An outcome's colour for its icon. Stopped, Superseded and Skipped have none of their own: their icon takes
    // `neutral`, the grey of the icons around it (the minor colour unless given), and their word the text colour
    // (`textColor`), so they never look disabled (the owner, 2026-10-26).
    function color(key, neutral) {
        return ApplicationInfo.fitOutcomePresentation(ApplicationInfo.FitColor, key, neutral);
    }

    // An outcome's colour for its word: its own colour, or the text colour for one that has none.
    function textColor(key) {
        return ApplicationInfo.fitOutcomePresentation(ApplicationInfo.FitTextColor, key, undefined);
    }
}
