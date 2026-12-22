// SPDX-License-Identifier: BSD-3-Clause
import QtQuick

import edi.app

// The mark after a value (edi ADR-0116 §8): a glyph of the bundled Edi Sans, a rounded square with the sign cut out,
// written after the value's digits in the value's colour (the owner, 2026-12-16). One design, four signs: a chain
// link for a shared value, a head and shoulders for one a user constraint sets, a mirror for one symmetry fixes or
// ties, a square root for one computed from other values (an anisotropic site's Iso/eq). Every table, field and
// popup reads the mark, its glyph and its words from here. The value is then plain text: its width, elision and
// alignment are the text's. A host shows it after its idle text only, never in the text being edited. Empty when none.
QtObject {
    id: badge

    property ParameterItem item: null
    // A host's own kind for a value no item stands for: a derived cell's value is "computed".
    property string givenKind: ""
    // "shared", "constraint", "symmetry", "computed" or "".
    readonly property string kind: givenKind !== "" ? givenKind : item === null ? "" : item.fitGroup === 3 ? (item.computed ? "computed" : "constraint") : item.fitGroup === 2 ? "symmetry" : item.shared ? "shared" : ""
    // A value another value or a constraint gives: drawn grey, as its text is.
    readonly property bool constrained: kind === "constraint" || kind === "computed"
    readonly property bool shared: kind === "shared"
    readonly property bool shown: kind !== ""
    // U+E000 the link, U+E001 the head and shoulders, U+E002 the mirror, U+E003 the square root
    // (tools/fonts/build_fallback_fonts.py).
    readonly property string glyph: kind === "shared" ? "\uE000" : kind === "constraint" ? "\uE001" : kind === "symmetry" ? "\uE002" : kind === "computed" ? "\uE003" : ""
    // What the mark means, as the tooltip and the popup say it.
    readonly property string title: kind === "shared" ? (item !== null && item.shareCount > 1 ? qsTr("Shared: one value for %1 experiments").arg(item.shareCount) : qsTr("Shared: one value for every experiment")) : kind === "constraint" ? qsTr("Set by a user constraint") : kind === "symmetry" ? qsTr("Fixed or tied by symmetry") : kind === "computed" ? qsTr("Computed from other values") : ""
    objectName: kind === "constraint" ? "valueBadge.constrained" : shown ? "valueBadge." + kind : ""
}
