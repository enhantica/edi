// SPDX-License-Identifier: BSD-3-Clause
pragma Singleton

import QtQuick

import "IconGlyphs.js" as Glyphs

// edi's font set, built in place of the pinned base's Style/Fonts.qml (cmake/EdiGuiBase.cmake; ADR-0015 §10).
// The base's file loads additional Encode Sans and Nunito faces that edi does not bundle, and a loader without its file
// warns. This one keeps every name the base's components read (fontFamily, monoFontFamily, secondFontFamily,
// thirdFontFamily, iconsFamily) and loads the derived PT faces, the other text faces, and the icon fonts.
QtObject {
    id: fonts

    // The PT faces with the missing glyphs built in (ADR-0015 §10).
    property FontLoader ptSansRegular: FontLoader {
        source: fonts.fontPath("Display", "EasyDiffractionSans-Regular.ttf")
    }
    property FontLoader ptSansBold: FontLoader {
        source: fonts.fontPath("Display", "EasyDiffractionSans-Bold.ttf")
    }
    // The italic face, for italic text such as a reference's authors: a platform without it (macOS) draws upright.
    property FontLoader ptSansItalic: FontLoader {
        source: fonts.fontPath("Display", "EasyDiffractionSans-Italic.ttf")
    }
    property FontLoader ptMono: FontLoader {
        source: fonts.fontPath("Display", "EasyDiffractionMono-Regular.ttf")
    }
    property FontLoader encodeSansRegular: FontLoader {
        source: fonts.fontPath("Encode_Sans", "EncodeSans-Regular.ttf")
    }
    property FontLoader fontAwesomeSolid: FontLoader {
        source: fonts.fontPath("FontAwesome", "Font Awesome 5 Free-Solid-900.otf")
    }

    property FontLoader fontAwesomeRegular: FontLoader {
        source: fonts.fontPath("FontAwesome", "Font Awesome 5 Free-Regular-400.otf")
    }
    property FontLoader edSolid: FontLoader {
        source: fonts.fontPath("Icons", "ed-solid.ttf")
    }
    property FontLoader edLight: FontLoader {
        source: fonts.fontPath("Icons", "ed-light.ttf")
    }
    property FontLoader edTech: FontLoader {
        source: fonts.fontPath("Icons", "ed-tech.ttf")
    }

    // Noto Sans Light draws the large light placeholder text and Baloo 2 draws the wordmark.
    property FontLoader notoSansLight: FontLoader {
        source: fonts.fontPath("Noto_Sans", "NotoSans-Light.ttf")
    }
    property FontLoader baloo2Regular: FontLoader {
        source: fonts.fontPath("Baloo_2", "Baloo2-Regular.ttf")
    }
    property FontLoader baloo2SemiBold: FontLoader {
        source: fonts.fontPath("Baloo_2", "Baloo2-SemiBold.ttf")
    }

    // Font families, by the base's names
    readonly property string fontFamily: ptSansRegular.name
    readonly property string fontSource: ptSansRegular.source
    readonly property string monoFontFamily: ptMono.name
    readonly property string secondFontFamily: notoSansLight.name
    readonly property string thirdFontFamily: baloo2Regular.name
    property string iconStyle: "ed-solid"
    readonly property var iconStyles: ["ed-solid", "ed-light", "ed-tech"]
    readonly property string iconsFamily: fontAwesomeSolid.name

    function ediFont(prefix) {
        switch (prefix) {
        case "ed-solid":
            return edSolid;
        case "ed-light":
            return edLight;
        case "ed-tech":
            return edTech;
        default:
            return null;
        }
    }

    function icon(reference) {
        const separator = reference.indexOf(":");
        const prefix = separator < 0 ? "" : reference.slice(0, separator);
        const name = separator < 0 ? reference : reference.slice(separator + 1);
        const style = prefix === "ed" ? iconStyle : prefix;
        const face = ediFont(style);
        const code = Glyphs.edi[name];
        if (face && face.status === FontLoader.Ready && code)
            return {
                family: face.name,
                style: "Regular",
                text: String.fromCharCode(code)
            };

        const faName = prefix.startsWith("ed") ? Glyphs.faFromEdi[name] : name;
        const regular = style === "fa-regular" && fontAwesomeRegular.status === FontLoader.Ready && Glyphs.faRegular[faName];
        const fallback = regular || Glyphs.faSolid[faName];
        return {
            family: regular ? fontAwesomeRegular.name : fontAwesomeSolid.name,
            style: regular ? "Regular" : "Solid",
            text: fallback ? String.fromCharCode(fallback) : prefix === "" ? name : ""
        };
    }

    // Logic
    function fontPath(fontDirName, fontFileName) {
        const fontsDirPath = Qt.resolvedUrl("../Resources/Fonts");
        return fontsDirPath + "/" + fontDirName + "/" + fontFileName;
    }
}
