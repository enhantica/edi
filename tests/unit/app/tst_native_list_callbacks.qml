// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest
import edi.app

// The functions ApplicationInfo hands to a list (map, filter, find) or keeps for a later answer, asked by hand. The
// expected values follow from the inputs written beside them.
Item {
    id: surface
    width: 400
    height: 300

    // The names these functions read from the component that asks.
    Component {
        id: askingInputs
        Item {
            property var chart: null
            property var descriptionCell: null
            property var detailLabel: null
            property var entries: []
            property var identityLabel: null
            property var legend: null
            property var models: []
            property var printFigures: null
            property var recentSettings: null
            property bool reportMode: false
            property var reportStyles: []
            property int revision: 0
            property var row: null
            property var segments: []
            property var tab: null
            property var tagRow: null
            function calculated() {
                return ApplicationInfo.singleCalculated();
            }
            function captureAll() {
                ApplicationInfo.reportCaptureAll();
            }
            function closedTexts(kind) {
                return ApplicationInfo.scanClosedTexts(kind);
            }
            function elided() {
                return ApplicationInfo.iconElidedIndex();
            }
            function gridTicks(axis) {
                return ApplicationInfo.patternGridTicks(axis);
            }
            function keyValues(rows) {
                return ApplicationInfo.reportKeyValues(rows);
            }
            function measuredStyle() {
                return ApplicationInfo.evolutionMeasuredStyle();
            }
            function recent() {
                return ApplicationInfo.recentPaths();
            }
            function richLabel(pieces) {
                return ApplicationInfo.legendRichLabel(pieces);
            }
            function tabHidden() {
                ApplicationInfo.textTabChanged(2);
            }
            function toggleRow(key) {
                ApplicationInfo.singleToggleRow(key);
            }
            function truncatedTexts() {
                return ApplicationInfo.nativeListProjection(4);
            }
        }
    }

    TestCase {
        name: "NativeListCallbacks"
        when: windowShown

        function asking(properties) {
            const made = createTemporaryObject(askingInputs, surface, properties);
            verify(made !== null);
            return made;
        }

        function test_leaving_an_edited_text_can_show_the_block_again() {
            let shown = 0;
            let answers = [];
            const tab = {
                shown: false,
                dirty: true,
                askLeave: (apply, leave, drop, stay) => answers = [apply, leave, drop, stay],
                showBlock: () => ++shown
            };
            asking({tab: tab}).tabHidden();
            compare(answers.length, 4);
            compare(shown, 0, "Nothing is shown before the answer");
            answers[1]();
            compare(shown, 1);
        }
        function test_the_marked_piece_gives_way() {
            compare(asking({segments: [{}, {elides: true}, {}]}).elided(), 1);
        }
        function test_a_value_is_followed_by_its_units() {
            const rows = [{label: "Rwp", text: "4.2", units: "%"}, {label: "Points", text: "120", units: ""}];
            compare(asking({}).keyValues(rows), [["Rwp", "4.2 %"], ["Points", "120"]]);
        }
        function test_only_a_coloured_piece_of_a_legend_label_has_a_colour() {
            const pieces = [{text: "Co", color: "#ff0000"}, {text: " x", color: ""}];
            compare(asking({legend: {labelInColor: true}}).richLabel(pieces), "<font color=\"#ff0000\">Co</font> x");
        }
        function test_the_measured_style_is_found_by_its_key() {
            const styles = [{key: "calc", mark: "line"}, {key: "meas.0", mark: "circle"}];
            compare(asking({reportStyles: styles}).measuredStyle().mark, "circle");
        }
        function test_one_calculated_model_is_enough() {
            verify(asking({models: [{calculatedShown: false}, {calculatedShown: true}]}).calculated());
            verify(!asking({models: [{calculatedShown: false}]}).calculated());
        }
        function test_a_closed_box_names_its_axis_once() {
            const box = asking({entries: ["x: q", "T"]});
            compare(box.closedTexts(0), ["x: q", "x: T"]);
            compare(box.closedTexts(1), ["y: x: q", "y: T"]);
        }
        function test_an_empty_recent_path_is_left_out() {
            compare(asking({recentSettings: {recent: ["", "/a"]}}).recent(), ["/a"]);
        }
        function test_grid_ticks_are_shares_of_the_axis() {
            const chart = {tickValues: () => [10, 15, 30]};
            compare(asking({chart: chart}).gridTicks({min: 10, max: 30}), [0, 0.25, 1]);
        }
        function test_a_hidden_row_is_shown_again() {
            const chart = {hiddenRows: ["a", "b"], zoom: [], updateLegend: () => {}};
            const made = asking({chart: chart});
            made.toggleRow("a");
            compare(made.chart.hiddenRows, ["b"]);
        }
        function test_truncated_texts_are_joined_without_empty_lines() {
            const made = asking({
                identityLabel: {truncated: true, text: "A"},
                tagRow: {width: 0},
                descriptionCell: {width: 10},
                detailLabel: {truncated: true},
                row: {detail: "d"}
            });
            compare(made.truncatedTexts(), "A\nd");
        }
        function test_the_images_are_handed_on_once_after_the_last_grab() {
            const answers = [];
            let handed = [];
            let destroyed = 0;
            const picture = {
                width: 10,
                height: 5,
                grabToImage: answer => {
                    answers.push(answer);
                    return true;
                },
                destroy: () => ++destroyed
            };
            const jobs = [{name: "first", item: picture}, {name: "second", item: picture}];
            const figures = {
                jobs: jobs,
                copies: jobs,
                figures: {first: null, second: null},
                done: images => handed.push(images)
            };
            const made = asking({printFigures: figures});
            made.captureAll();
            compare(answers.length, 2);
            answers[0]({image: "one"});
            compare(handed.length, 0, "The second grab is still awaited");
            answers[1]({image: "two"});
            compare(handed.length, 1);
            // Each grab itself is handed on: its picture is read only when the report is written.
            compare(handed[0].first.image, "one");
            compare(handed[0].second.image, "two");
            compare(destroyed, 2);
            compare(made.printFigures.figures, null, "The capture is over");
            answers[1]({image: "late"});
            compare(handed.length, 1, "A later answer hands nothing on");
        }
    }
}
