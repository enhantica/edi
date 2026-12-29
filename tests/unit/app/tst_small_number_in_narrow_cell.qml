import QtQuick
import QtTest
import edi.app

// A number whose display format leaves only zeros (0.00004 as 0.000), in a cell too narrow for it.
TestCase {
    id: test
    name: "SmallNumberInNarrowCell"
    when: windowShown
    FontMetrics {
        id: metrics
    }

    function test_zeros_stay_as_written_data() {
        return [
            {tag: "positive", value: 0.00004, text: "0.000"},
            {tag: "negative", value: -0.00004, text: "-0.0000"},
            {tag: "just below the last digit", value: 0.0004, text: "0.000"},
            {tag: "very small", value: 1e-12, text: "0.0000"}
        ];
    }
    function test_zeros_stay_as_written(data) {
        const whole = metrics.advanceWidth(data.text);
        for (const room of [1, whole / 2, whole - 1, whole + 1, 3 * whole])
            compare(NumberText.rowValue(data.value, data.text, room, metrics), data.text,
                    "A number shown as zeros keeps its text in a cell of any width");
    }
    function test_other_numbers_lose_digits_as_before_data() {
        return [
            {tag: "0.5634", value: 0.5634, text: "0.5634", shorter: "0.56"},
            {tag: "-0.5634", value: -0.5634, text: "-0.5634", shorter: "-0.56"},
            {tag: "3.8909", value: 3.8909, text: "3.8909", shorter: "3.89"}
        ];
    }
    function test_other_numbers_lose_digits_as_before(data) {
        compare(NumberText.rowValue(data.value, data.text, metrics.advanceWidth(data.shorter) + 0.5, metrics), data.shorter,
                "A narrow cell shows the digits that fit, rounded");
        compare(NumberText.rowValue(data.value, data.text, metrics.advanceWidth(data.text) + 0.5, metrics), data.text,
                "A wide cell shows the number as its format gives it");
        const bracketed = data.text + "(12)";
        compare(NumberText.rowValue(data.value, bracketed, metrics.advanceWidth(bracketed) + 0.5, metrics), bracketed,
                "The full value keeps its uncertainty where both fit");
        compare(NumberText.rowValue(data.value, bracketed, metrics.advanceWidth(data.text) + 0.5, metrics), data.text,
                "The number loses its uncertainty before it loses digits");
        compare(NumberText.rowValue(data.value, bracketed, metrics.advanceWidth(data.shorter) + 0.5, metrics), data.shorter,
                "The narrower cell rounds the value after dropping the uncertainty");
        const percent = data.shorter + "%";
        const percentRoom = metrics.advanceWidth(data.shorter) + NumberText.renderedWidth("%", metrics) + 0.5;
        compare(NumberText.rowValue(data.value, data.text + "%", percentRoom, metrics), percent,
                "Fewer digits leave the displayed unit in place");
    }
}
