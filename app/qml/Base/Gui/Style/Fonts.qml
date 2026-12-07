// SPDX-License-Identifier: BSD-3-Clause
pragma Singleton

import QtQuick

import "IconGlyphs.js" as Glyphs

QtObject {
    id: fonts

    property FontLoader notoSansRegular: FontLoader {
        source: fonts.fontPath("Noto_Sans", "NotoSans-Regular.ttf")
    }
    property FontLoader notoSansMono: FontLoader {
        source: fonts.fontPath("Noto_Sans_Mono", "NotoSansMono-Regular.ttf")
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

    property FontLoader notoSansLight: FontLoader {
        source: fonts.fontPath("Noto_Sans", "NotoSans-Light.ttf")
    }

    readonly property string fontFamily: notoSansRegular.name
    readonly property string fontSource: notoSansRegular.source
    readonly property string monoFontFamily: notoSansMono.name
    readonly property string secondFontFamily: notoSansLight.name
    readonly property string thirdFontFamily: notoSansRegular.name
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
