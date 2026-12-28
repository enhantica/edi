// SPDX-License-Identifier: BSD-3-Clause
// Fit a small series once and save it, so its Report has the Evolution charts.
(function () {
    return {schema: 2, inputs: "cif-and-data", example: "pd-neut-cwl_y2o3-spodi", build: function () {
        return [{id: "01-fitted", page: "analysis", description: "01-fitted", highlights: [], sidebar: "", capture: true,
                 actions: ["open-project:@PROJECT@", "wait-enabled:appBar.tab.analysis", "appBar.tab.analysis",
                           "statusBar.fit.button", "wait-fit", "choose:OK", "save-as:@SAVED@"]}];
    }};
})()
