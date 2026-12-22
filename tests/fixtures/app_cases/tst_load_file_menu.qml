// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest

import edi.app

// The menu is the shared source selector for measured data and instrument files (ADR-0017 §4).
TestCase {
    id: test

    name: "LoadFileMenu"
    when: windowShown
    width: 800
    height: 600

    LoadFileMenu {
        id: data
        namePrefix: "probe.data"
    }
    LoadFileMenu {
        id: instrument
        kind: LoadFileMenu.InstrumentFile
        namePrefix: "probe.instrument"
    }

    function actions(menu) {
        return Array.from({length: menu.count}, (_, index) => menu.itemAt(index))
            .filter(item => item && typeof item.triggered === "function");
    }

    function checkActions(menu, names) {
        const rows = actions(menu);
        compare(rows.map(row => row.text), names, "The menu displays the approved source labels in order");
        verify(rows.every(row => (row.hint ?? "") === ""), "These source lines have no secondary hints");
    }

    function test_measured_lines() {
        // The source actions replace separate format and series lines for both experiment forms.
        const sources = ["From files on this computer…", "From a folder on this computer…",
                         "From EasyDiffraction database…", "From web address…"];
        for (const form of ["powder", "single crystal"]) {
            data.sampleForm = form;
            checkActions(data, sources);
        }
    }

    function test_instrument_file() {
        // The one file source replaces the FullProf, GSAS, MAUD and CIF actions.
        checkActions(instrument, ["From a file on this computer…"]);
    }
}
