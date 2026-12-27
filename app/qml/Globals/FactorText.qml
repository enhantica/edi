// SPDX-License-Identifier: BSD-3-Clause
pragma Singleton

import QtQuick

import edi.app

// Names written with their index below the line (edi ADR-0045; the owner, 2026-10-21 and 2026-12-27): the agreement
// factors (Rp, Rwp, Rexp, cRp, cRwp, R_Bragg, R_F, R_mag, Rint, R-sigma), B and U with iso, eq and ani, the widths H_G and
// H_L and F_M⊥ in a plain text become R<sub>p</sub> and so on, through Qt's rich text. The rest of the text is escaped, so
// a name with `<` or `&` shows as written. ApplicationInfo.factorPresentation holds the same names.
QtObject {
    readonly property var pattern: /\b(c?R(?=(?:_?(?:wp|p|exp|int)|[ _]?(?:Bragg|F|mag)|-sigma)\b)|[BU](?= ?(?:iso|eq|aniso|ani)\b)|H(?=_[GL]\b)|F(?=_M⊥))[ _-]?(M⊥|\w+)/g

    // Whether `text` has such a name.
    function has(text) {
        return ApplicationInfo.factorPresentation(text, false);
    }

    // `text` as rich text with every index below the line.
    function rich(text) {
        return ApplicationInfo.factorPresentation(text, true);
    }

    // The same for a text that can hold a user's name, which stays as written: only a quantity the text starts with, up
    // to a comma or its units, is drawn so. Empty where it starts with none.
    function quantity(text) {
        return ApplicationInfo.quantityPresentation(text);
    }
}
