// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest

import edi.app

// The load menu's lines come from the core's file families, and a line hands its family to the file chooser (ADR-0017 §4).
TestCase {
    id: test

    name: "LoadFileMenu"
    when: windowShown
    width: 800
    height: 600

    property var chosen: null
    property var series: null

    LoadFileMenu {
        id: data

        namePrefix: "probe.data"
        onFamilyChosen: family => test.chosen = family
        onSeriesChosen: families => test.series = families
    }
    LoadFileMenu {
        id: instrument

        kind: LoadFileMenu.InstrumentFile
        namePrefix: "probe.instrument"
        onFamilyChosen: family => test.chosen = family
    }

    function line(menu, name) {
        for (let i = 0; i < menu.count; ++i) {
            if (menu.itemAt(i).objectName === name)
                return menu.itemAt(i);
        }
        return null;
    }
    function names(menu) {
        const listed = [];
        for (let i = 1; i < menu.count; ++i)
            listed.push(menu.itemAt(i).objectName.replace(menu.namePrefix, ""));
        return listed;
    }
    function init() {
        chosen = null;
        series = null;
        data.sampleForm = "powder";
    }

    function test_measured_data() {
        compare(names(data), [".text", ".gsas", ".raw", ".nexus", "Series", "Folder", "Web", "Address"]);
        const gsas = line(data, "probe.data.gsas");
        compare(gsas.text, "GSAS…");
        verify(gsas.hint.startsWith("."), gsas.hint);
        gsas.triggered();
        compare(chosen.key, "gsas");
        compare(chosen.nameFilter, "GSAS (*" + chosen.extensions.join(" *") + ")");
        data.sampleForm = "single crystal";
        compare(names(data)[0], ".reflections");
        compare(line(data, "probe.data.reflections").text, Session.categoryTitle("refln") + "…");
    }

    function test_series_offers_every_family() {
        line(data, "probe.dataSeries").triggered();
        verify(series.length > 1);
        verify(series.every(family => family.available && family.extensions.length > 0));
        compare(series.map(family => family.nameFilter).concat(["All files (*)"]).length, series.length + 1);
    }

    function test_instrument_file() {
        compare(instrument.count, FileFamilies.instrument().length + 1);
        const first = instrument.itemAt(1);
        first.triggered();
        compare("probe.instrument." + chosen.key, first.objectName);
    }
}
