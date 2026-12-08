// SPDX-License-Identifier: BSD-3-Clause
import QtQuick

import edi.app

// The badge after a value a user constraint computes or a shared one (edi ADR-0116): a glyph of the bundled Edi Sans,
// a rounded square with an equals sign or a link cut out, written after the value's digits in the value's colour (grey
// or indigo; the owner, 2026-12-08). The value is then plain text: its width, elision and alignment are the text's.
// A host shows it after its idle text only, never in the text being edited. Empty when neither.
QtObject {
    id: badge

    property ParameterItem item: null
    readonly property bool constrained: item !== null && item.fitGroup === 3
    readonly property bool shared: item !== null && item.shared && !constrained
    readonly property bool shown: constrained || shared
    // U+E000 the shared badge, U+E001 the constrained one (tools/fonts/build_fallback_fonts.py).
    readonly property string glyph: constrained ? "" : shared ? "" : ""
    objectName: shown ? (constrained ? "valueBadge.constrained" : "valueBadge.shared") : ""
}
