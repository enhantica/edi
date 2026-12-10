// SPDX-License-Identifier: BSD-3-Clause
pragma Singleton

import QtQuick

import edi.app

// An irrep label as the app shows it (edi ADR-0078, the isotropy lines): Γ, Δ, Λ, Σ, Ω for ISODISTORT's two-letter k
// points and superscript signs (`mGM1+ (a)` → `mΓ1⁺ (a)`); files and comparisons keep the ASCII. The mapping is the
// app's irrep_label, which the Parameters table's mode names use too.
QtObject {
    function display(s) {
        return Session.irrepLabel(String(s));
    }

    function safeName(s) {
        const name = String(s);
        return name.includes("~") ? display(name) : name;
    }

    // A mode's short name: what follows the site in ISODISTORT's grammar
    // (`Pnma[0,0,0]mGM1+(a)[Co1:a:mag]Ag_1(a)` → `Ag_1(a)`); the full name stays the tooltip.
    function shortMode(name) {
        const text = String(name);
        const at = text.lastIndexOf("]");
        return at < 0 ? text : text.substring(at + 1);
    }
}
