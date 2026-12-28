// SPDX-License-Identifier: BSD-3-Clause
// Home, then a press on Start: the first two scenes of the documentation capture, as VARIANT asks for them.
(function () {
    const VARIANT = "@VARIANT@";
    return {schema: 2, inputs: "cif-and-data", example: "pd-neut-cwl_y2o3-spodi", build: function () {
        function shot(id, page, actions) {
            return {id: id, page: page, description: id, actions: actions, highlights: [], sidebar: "", capture: true};
        }
        const home = shot("01-home", "home", ["platform:light", "theme:light"]);
        // The driver takes an image every 100 ms until the window is still. With capture-at it takes one, that long after the press.
        const pictures = shot("02-project-start", "project", ["home.start"]);
        const quiet = shot("02-project-start", "project", ["capture-at:4000", "home.start"]);
        const short = shot("02-project-start", "project", ["capture-at:1500", "home.start"]);
        return {short: [home, short], pictures: [home, pictures], quiet: [home, quiet], atonce: [quiet]}[VARIANT];
    }};
})()
