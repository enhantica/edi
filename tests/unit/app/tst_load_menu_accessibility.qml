// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest
import edi.app
import EasyApplication.Gui.Elements as Elements
import EasyApplication.Gui.Style as Style

TestCase {
    name: "LoadMenuAccessibility"
    when: windowShown
    visible: true
    width: 500
    height: 200

    LoadMenuItem {
        id: action
        text: "From file…"
        fontIcon: "file"
        hint: ".cif .edi"
    }
    Elements.RadioButton {
        id: standardRadio
        checked: true
    }
    ChoiceRadioButton {
        id: choiceRadio
        checked: true
    }
    ListModel {
        id: firstOptions
        ListElement {
            text: "short"
        }
        ListElement {
            text: "label"
        }
    }
    SearchableComboBox {
        id: measuredCombo
        model: firstOptions
        textRole: "text"
    }
    function test_checked_dot_geometry() {
        // Before: the base and dialog choice drew their own 0.6-font dots.
        // After: both use the same smaller dot at a whole-pixel position.
        const sizes = [];
        for (const radio of [standardRadio, choiceRadio]) {
            verify(radio.checked, "The fixture observes the selected indicator");
            const ring = radio.indicator;
            const dots = Array.from(ring.children).filter(item =>
                item.radius > 0 && item.width > 0 && item.width < ring.width);
            compare(dots.length, 1, "The checked radio paints one inner dot");
            const dot = dots[0];
            verify(dot.width <= Style.Sizes.fontPixelSize * 0.5 + 0.5,
                   "The checked dot uses at most half the font pixel size, rounded to the nearest pixel");
            const innerWidth = ring.width - 2 * ring.border.width;
            verify(dot.width <= innerWidth * 0.5 + 0.5, "The dot fills at most half the ring interior");
            fuzzyCompare(dot.height, dot.width, 0.01, "The checked dot remains round");
            for (const [offset, extent] of [[dot.x, ring.width], [dot.y, ring.height]]) {
                fuzzyCompare(offset, Math.round(offset), 0.01, "The dot is placed on a whole pixel");
                fuzzyCompare(offset + dot.width / 2, extent / 2, 0.5,
                             "Rounding places the dot within half a pixel of the ring centre");
            }
            sizes.push([ring.width, ring.height, dot.width, dot.height]);
        }
        compare(sizes[0], sizes[1], "The regular and dialog radios draw the same ring and dot");
    }

    function test_native_metrics_follow_model_data_and_replacement() {
        tryVerify(() => measuredCombo.optionWidth > 0);
        const firstWidth = measuredCombo.optionWidth;
        firstOptions.setProperty(1, "text", "a much longer option for native width observation");
        tryVerify(() => measuredCombo.optionWidth > firstWidth);
        const longWidth = measuredCombo.optionWidth;
        measuredCombo.model = ["a", "b"];
        tryVerify(() => measuredCombo.optionWidth < longWidth);
        const replacementWidth = measuredCombo.optionWidth;
        firstOptions.setProperty(0, "text", "an obsolete model must no longer invalidate or size this control");
        wait(0);
        compare(measuredCombo.optionWidth, replacementWidth);
    }
    function test_action_name_excludes_icon_and_hint() {
        compare(action.Accessible.name, "From file…");
        compare(action.Accessible.description, ".cif .edi");
        verify(action.contentItem.children[0].Accessible.ignored);
        verify(action.contentItem.children[2].Accessible.ignored);
        compare(action.contentItem.children[1].text, "From file…");
        action.fontIcon = "folder";
        action.hint = "Sequential: each from the previous";
        compare(action.Accessible.name, "From file…");
        action.text = "From folder…";
        compare(action.Accessible.name, "From folder…");
    }
    function test_source_kind_chips_have_the_shared_typed_fields() {
        const chips = ApplicationInfo.sourceKindTags(["structure", "data", "unknown", "project"]);
        compare(chips.length, 3);
        compare(chips[0].label, "Structures");
        compare(chips[0].glyph, "ed:structure");
        compare(chips[2].label, "Projects");
        // A project chip formerly used the archive glyph. It now shares the Project page glyph.
        compare(chips[2].glyph, "ed:project", "Projects use the shared project glyph");
        for (let index = 0; index < chips.length; ++index) {
            verify(chips[index].light.length > 0);
            verify(chips[index].dark.length > 0);
        }
        compare(ApplicationInfo.sourceKindTags([]).length, 0);
    }
    function test_column_width_comparison_keeps_the_layout_values_native() {
        verify(ApplicationInfo.sameColumnWidths([], []));
        verify(ApplicationInfo.sameColumnWidths([0, 1.25, 80], [-0, 1.25, 80]));
        verify(!ApplicationInfo.sameColumnWidths([0, 1.25], [0, 1.5]));
        verify(!ApplicationInfo.sameColumnWidths([0], [0, 0]));
        verify(ApplicationInfo.sameColumnWidths([NaN, Infinity], [-Infinity, NaN]));
    }
}
