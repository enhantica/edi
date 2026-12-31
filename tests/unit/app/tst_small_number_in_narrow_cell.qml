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
    function test_rounding_across_the_small_number_boundary() {
        const value = -0.00009994, wide = "-9.994×10⁻⁵";
        const forms = [wide, "-9.99×10⁻⁵", "-0.0001"];
        const found = new Set();
        for (let room = 1; room <= Math.ceil(metrics.advanceWidth(wide)) + 1; ++room) {
            const shown = NumberText.rowValue(value, wide, room, metrics);
            verify(forms.includes(shown), "Each width shows a complete hand-rounded value in its own notation: " + room + " px, " + shown);
            found.add(shown);
        }
        verify(found.has(wide) && found.has("-0.0001"),
               "The width sweep observes both sides of the notation boundary");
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
        const one = (data.value < 0 ? "-" : "") + (Math.abs(data.value) < 1 ? "0.6" : "4");
        const oneRoom = (metrics.advanceWidth(one) + metrics.advanceWidth(data.shorter)) / 2;
        verify(metrics.advanceWidth(one) < oneRoom && oneRoom < metrics.advanceWidth(data.shorter),
               "Only the one-digit rounding fits the measured narrow width");
        compare(NumberText.rowValue(data.value, data.text, oneRoom, metrics), one,
                "The full one-digit number replaces a two-digit form only where two do not fit");

        const marked = NumberText.besideMark(data.value, data.text, oneRoom, metrics.advanceWidth(data.text), metrics);
        compare(marked.text, one, "With room for a complete number beside the mark it can round to one digit");
        compare(marked.marked, true, "The mark remains while the one-digit number fits beside it");
        const emptyRoom = metrics.advanceWidth(one) - 1;
        const alone = NumberText.besideMark(data.value, data.text, emptyRoom, metrics.advanceWidth(data.text), metrics);
        compare(alone.text, data.text, "The complete number takes the mark's room when no number fits beside it");
        compare(alone.marked, false, "The mark gives way before a number is cut");

        const zero = "0.000";
        for (const [digits, expected] of [[3, zero], [2, "0.00"], [1, "0.0"], [0, "0"]])
            compare(NumberText.rowValue(0, zero, metrics.advanceWidth(expected) + 0.5, metrics), expected,
                    "Zero keeps exactly the decimal places that fit, including " + digits);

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
