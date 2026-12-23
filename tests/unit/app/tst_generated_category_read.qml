// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest
import edi.app
import GeneratedCategoryReading 1.0

// Each text is written by hand. The expected labels, units and types are those of the dictionary and of
// app/data/labels.tsv; the expected values follow from the rule each case names.
TestCase {
    name: "GeneratedCategoryRead"

    GeneratedCategoryReader {
        id: reader
    }

    function loopText(category, items, rows) {
        return "data_x\nloop_\n" + items.map(item => "_" + category + "." + item + "\n").join("") + rows.join("\n") + "\n";
    }

    function test_shared_positions_data() {
        return [
            {
                tag: "shared",
                rows: ["1 1 La", "2 1 Ba", "3 2 O"],
                names: "id|cluster_id|atom_site_id",
                shown: "1|1|La\n2|1|Ba\n3|2|O"
            },
            {
                tag: "not shared",
                rows: ["1 1 La", "2 2 Co", "3 3 O"],
                names: "id|atom_site_id",
                shown: "1|La\n2|Co\n3|O"
            }
        ];
    }
    // The position number is a column only when two atoms carry the same number.
    function test_shared_positions(data) {
        const read = reader.read(loopText("expanded_atom_site", ["id", "cluster_id", "atom_site_id"], data.rows), "expanded_atom_site");
        compare(read.names, data.names);
        compare(read.rows, data.shown);
        compare(read.loop, true);
        compare(read.output, true);
    }

    // Zero is anything below 1e-10 of the longest edge (10, so 1e-9) for Cartesian values, 1e-10 for fractional ones.
    function test_rounding_errors_read_as_zero() {
        const cell = "data_x\n_cell.length_a 10\n_cell.length_b 4\n_cell.length_c 5\n\n";
        const atoms = loopText("expanded_atom_site", ["cartn_x", "cartn_y", "fract_x", "fract_y"], ["5e-10 2e-09 5e-11 5e-10", "-5e-10 4 -5e-11 0.25"]).replace("data_x\n", cell);
        compare(reader.read(atoms, "expanded_atom_site").rows, "0|2e-09|0|5e-10\n0|4|0|0.25");
    }

    function test_items_data() {
        return [
            {
                tag: "choice",
                category: "pattern_chart",
                text: "data_x\n_pattern_chart.x_axis native\n",
                output: false,
                names: "x_axis",
                labels: "X-axis",
                units: "",
                kinds: "choice",
                options: "native,d_spacing"
            },
            {
                tag: "flags",
                category: "report",
                text: "data_x\n_report.html true\n_report.pdf false\n",
                output: false,
                names: "html|pdf",
                labels: "HTML|PDF",
                units: "|",
                kinds: "flag|flag",
                options: "|"
            },
            {
                tag: "calculated",
                category: "fit_result",
                text: "data_x\n_fit_result.success true\n_fit_result.iterations 12\n_fit_result.fitting_time 3.5\n_fit_result.message converged\n",
                output: true,
                names: "success|iterations|fitting_time|message",
                labels: "Success|Iterations|Time|Message",
                units: "||s|",
                kinds: "readout|number|number|text",
                options: "|||"
            },
            {
                tag: "calculated parameter names",
                category: "fit_parameter_correlation",
                text: loopText("fit_parameter_correlation", ["parameter_unique_name_i", "parameter_unique_name_j", "correlation"], ["a.cell.length_a a.cell.length_b 0.5"]),
                output: true,
                names: "parameter_unique_name_i|parameter_unique_name_j|correlation",
                labels: "Parameter 1|Parameter 2|Correlation",
                units: "||",
                kinds: "parameter|parameter|number",
                options: "||"
            },
            {
                tag: "written parameter name",
                category: "alias",
                text: loopText("alias", ["id", "parameter_unique_name"], ["edge a.cell.length_a"]),
                output: false,
                names: "id|parameter_unique_name",
                labels: "Alias|Parameter",
                units: "|",
                kinds: "text|text",
                options: "|"
            },
            {
                tag: "name in the CIF spelling",
                category: "space_group",
                text: "data_x\n_space_group.IT_number 225\n",
                output: false,
                names: "IT_number",
                labels: "Number",
                units: "",
                kinds: "number",
                options: ""
            },
            {
                tag: "name the dictionary does not hold",
                category: "sample_note",
                text: "data_x\n_sample_note.first_author_id 7\n",
                output: false,
                names: "first_author_id",
                labels: "First author",
                units: "",
                kinds: "text",
                options: ""
            }
        ];
    }
    function test_items(data) {
        const read = reader.read(data.text, data.category);
        for (const part of ["output", "names", "labels", "units", "kinds", "options"])
            compare(read[part], data[part], part);
        compare(read.setByProgram, "");
    }

    function test_items_the_program_sets() {
        const read = reader.read("data_x\n_metadata.title Garnet\n_metadata.created 2026-01-02\n", "metadata");
        compare(read.names, "title|created");
        compare(read.setByProgram, "created");
        compare(read.rows, "Garnet|2026-01-02");
    }

    function test_magnetic_symmetry_is_read_only_data() {
        return ["space_group_symop_magn_operation", "space_group_symop_magn_centering"].map(category => ({
                    tag: category
                }));
    }
    function test_magnetic_symmetry_is_read_only(data) {
        compare(reader.read(loopText(data.tag, ["id"], ["1"]), data.tag).output, true);
    }

    function test_options_stay_while_the_text_changes() {
        verify(reader.keepsOptions("data_x\n_pattern_chart.x_axis native\n", "data_x\n_pattern_chart.x_axis d_spacing\n", "pattern_chart"));
    }
}
