// SPDX-License-Identifier: BSD-3-Clause
pragma Singleton

import QtQuick

// An irrep label as the app shows it (edi ADR-0078, the isotropy lines): Γ, Δ, Λ, Σ, Ω for ISODISTORT's two-letter k
// points and superscript signs (`mGM1+ (a)` → `mΓ1⁺ (a)`); files and comparisons keep the ASCII. A sign after a digit
// is the irrep's parity; a minus inside a k's coordinates (`m[0,0,-1/3]~1`) follows a comma and stays. The one place
// the mapping lives: the magnetic dialog's cards and the Symmetry modes group both read it.
QtObject {
    function display(s) {
        return String(s).replace(/GM/g, "Γ").replace(/DT/g, "Δ").replace(/LD/g, "Λ").replace(/SM/g, "Σ").replace(/OM/g, "Ω")
            .replace(/(\d)\+(?![\d\/,])/g, "$1⁺").replace(/(\d)-(?![\d\/,])/g, "$1⁻");
    }
}
