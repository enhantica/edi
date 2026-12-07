import QtQuick
import QtTest
import EasyApplication.Gui.Style as EaStyle
import DisplayFontTests 1.0
import edi.app

TestCase {
    id: originalTestHost
    name: "BundledDisplayFonts"
    DisplayFontProof { id: proof }
    Component {
        id: projectDescription
        DescriptionTab {
            width: 640
            height: 480
            project: Session.project
        }
    }
    function test_actual_shaping_uses_only_packaged_faces_data() {
        return [
            { tag: "default-regular", family: EaStyle.Fonts.fontFamily, weight: 400, italic: false,
                style: "", face: "PT_Sans/EdiSans-Regular.ttf", corpus: "Edi Sans" },
            { tag: "default-bold", family: EaStyle.Fonts.fontFamily, weight: 700, italic: false,
                style: "", face: "PT_Sans/EdiSans-Bold.ttf", corpus: "Edi Sans", characters: "Bragg peaks" },
            { tag: "default-italic", family: EaStyle.Fonts.fontFamily, weight: 400, italic: true,
                style: "", face: "PT_Sans/EdiSans-Italic.ttf", corpus: "Edi Sans" },
            { tag: "default-bold-italic", family: EaStyle.Fonts.fontFamily, weight: 700, italic: true,
                style: "", face: "PT_Sans/EdiSans-BoldItalic.ttf", corpus: "Edi Sans" },
            { tag: "wyckoff", family: EaStyle.Fonts.fontFamily, weight: 400, italic: false,
                style: "", face: "PT_Sans/EdiSans-Regular.ttf", characters: "¼½¾⅓⅔⅙⅚⅛⅜⅝⅞−" },
            { tag: "mono", family: EaStyle.Fonts.monoFontFamily, weight: 400, italic: false,
                style: "", face: "PT_Mono/EdiMono-Regular.ttf", corpus: "Edi Mono" },
            { tag: "light", family: EaStyle.Fonts.notoSansLight.name, weight: 300, italic: false,
                style: "Light", face: "Noto_Sans/EdiSans-Light.ttf", corpus: "Edi Sans Light",
                characters: "¼½¾⅓⅔⅙⅚⅛⅜⅝⅞−" },
            { tag: "extra-light", family: EaStyle.Fonts.secondFontFamily, weight: 200, italic: false,
                style: "ExtraLight", face: "Noto_Sans/EdiSans-ExtraLight.ttf", corpus: "Edi Sans ExtraLight",
                characters: "No structure" },
            { tag: "arrow", family: EaStyle.Fonts.encodeSansRegular.name, weight: 400, italic: false,
                style: "", face: "Encode_Sans/EncodeSans-Regular.ttf", corpus: "Encode Sans" },
            { tag: "icons", family: EaStyle.Fonts.iconsFamily, weight: 900, italic: false,
                style: "Solid", face: "FontAwesome/Font Awesome 5 Free-Solid-900.otf", corpus: "Font Awesome" }
        ];
    }
    function test_actual_shaping_uses_only_packaged_faces(data) {
        const corpus = data.corpus ? proof.characters(data.corpus) : "";
        const characters = corpus + (data.characters ?? "");
        verify(characters.length > 0, "The font gate must reach the production display alphabet");
        compare(proof.failures(characters, data.family, data.weight, data.italic, data.style, data.face).join("\n"), "",
                "Actual Qt glyph runs must use nonzero glyphs from the exact packaged face");
    }
    function test_unbundled_face_cannot_satisfy_coverage() {
        const family = proof.unbundledFamily();
        verify(family.length > 0, "The escape witness must load an actual unbundled test face");
        verify(proof.unbundledFaceDrawsLatin(family), "Qt must actually draw the control glyph from the unbundled face");
        verify(proof.failures("A", family, 400, false, "", "PT_Sans/EdiSans-Regular.ttf").length > 0,
               "An unbundled font must not satisfy the actual rendering-face invariant");
    }
    function test_uncovered_character_draws_packaged_missing_glyph() {
        const samples = ["A中B", "中"];
        for (const sample of samples) {
            compare(proof.uncoveredGlyphFailure(sample, proof.designFont(), "PT_Sans/EdiSans-Regular.ttf"), "",
                    "The default text font draws the bundled missing-glyph box for " + sample);
        }
    }
    function test_project_name_draws_packaged_missing_glyph() {
        verify(Session.startUntitledProject("iucr_99", false), "The real Project description needs an editable project");
        try {
            tryVerify(() => Session.project !== null, 3000, "The untitled project must reach the real description page");
            const page = createTemporaryObject(projectDescription, originalTestHost.parent);
            verify(page !== null, "The app's Project description must be created");
            const input = findChild(page, "project.name");
            verify(input !== null && input.visible, "The live project-name input must be visible");
            for (const sample of ["A中B", "中"]) {
                input.text = sample;
                compare(proof.uncoveredGlyphFailure(input.text, input.font, "Noto_Sans/EdiSans-Light.ttf"), "",
                        "The live Project name uses its own bundled missing-glyph box for " + sample);
            }
        } finally {
            Session.closeProject();
        }
    }
    function test_original_assistant_renderer_keeps_valid_pixel_point_and_default_font_units() {
        tryVerify(() => originalTestHost.windowShown, undefined, "The original Qt Quick window must exist before font-unit rendering");
        const result=proof.assistantRendererFontUnits(originalTestHost, EaStyle.Fonts.fontFamily);
        verify(result.ok, "The original reply renderer must not convert pixel sentinels to invalid point sizes: " + result.error);
    }
}
