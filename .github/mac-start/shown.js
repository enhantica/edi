// SPDX-License-Identifier: BSD-3-Clause
// Open a project, show its Report and scroll it from its top to its end.
(function () {
    return {schema: 2, inputs: "cif-and-data", example: "pd-neut-cwl_y2o3-spodi", build: function () {
        function shot(id, actions) {
            return {id: id, page: "report", description: id, actions: actions, highlights: [], sidebar: "", capture: true};
        }
        return [shot("01-report", ["open-project:@PROJECT@", "wait-enabled:appBar.tab.report", "appBar.tab.report"]),
                shot("02-end", ["scroll-frames:report.preview"])];
    }};
})()
