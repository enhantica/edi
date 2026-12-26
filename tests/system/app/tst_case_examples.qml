// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import EdiOnlineHttpFixture 1.0
import EasyApplication.Gui.Style as Style
import "../../unit/app/UiInteraction.js" as Ui
import "../../unit/app/RenderedTable.js" as Render

Item {
    width: 1100
    height: 1000
    ExamplesGroup {
        id: examples
        width: 1000
        collapsed: false
    }
    TestCase {
        name: "CaseExamples"
        when: windowShown
        function test_observe_case_catalogue_and_painted_tags() {
            observe(true);
        }
        function test_observe_workflow_tags() {
            observe(false);
        }
        function test_fit_method_chips() {
            const input = JSON.parse(Probe.readReferenceFile("case-examples.json"));
            const table = Ui.find(examples, "examples.list");
            verify(table !== null, "The native Examples table is visible");
            const rows = Probe.rows(Session.examples);
            const labels = Object.values(input.labels);
            compare(rows.map(row => row.exampleId).sort(), Object.keys(input.methods).sort(),
                    "The app lists every registered example as one independent row");
            for (let index = 0; index < rows.length; ++index) {
                // An example whose structures are calculated in two ways has a chip for each.
                const expected = input.methods[rows[index].exampleId].map(method => input.labels[method]);
                verify(expected.length > 0, "Every registered example names a calculation method: " + rows[index].exampleId);
                compare(rows[index].tagLabels.filter(label => labels.includes(label)), expected,
                        "Each model row carries exactly the chips of its own calculation methods: " + rows[index].exampleId);
                table.positionViewAtIndex(index, ListView.Contain);
                table.forceLayout();
                verify(waitForPolish(table), "The calculation chips finish layout after scrolling");
                let row = null;
                tryVerify(() => {
                    row = table.itemAtIndex(index);
                    return row !== null && row.objectName === "examples.open." + rows[index].exampleId;
                }, 2000, "The actual delegate is visible for this registered example");
                const texts = Render.texts(row).map(item => item.text);
                compare(texts.filter(label => labels.includes(label)), expected,
                        "The delegate paints exactly the corresponding calculation chips");
                verify(!texts.some(text => /same\s+data\s*:/i.test(text)),
                       "The example delegate has no Same data line");
            }
        }
        function test_fit_method_filter() {
            const input = JSON.parse(Probe.readReferenceFile("case-examples.json"));
            const picker = Ui.find(examples, "examples.filter.calculation");
            verify(picker !== null, "The app exposes a calculation-method filter beside the other facets");
            for (const method of [...Object.keys(input.labels), ""]) {
                const index = picker.options.findIndex(option => option.value === method);
                verify(index >= 0, "The calculation filter offers the project method or the clear choice");
                mouseClick(picker);
                tryCompare(picker.popup, "opened", true, 2000,
                           "A pointer click opens the real calculation selector");
                const list = picker.popup.contentItem;
                list.positionViewAtIndex(index, ListView.Contain);
                list.forceLayout();
                let option = null;
                tryVerify(() => {
                    option = list.itemAtIndex(index);
                    return option !== null && Ui.exposed(option);
                }, 2000, "The calculation choice is reachable as an actual popup row");
                mouseClick(option);
                tryCompare(picker.popup, "visible", false, 2000,
                           "A real selection closes the calculation picker before the next choice");
                const expected = Object.keys(input.methods)
                    .filter(id => !method || input.methods[id].includes(method)).sort();
                tryVerify(() => Session.examples.facetFilter("calculation") === method, 2000,
                          "The active facet follows the actual calculation selector");
                compare(Probe.rows(Session.examples).map(row => row.exampleId).sort(), expected,
                        "The app filter keeps exactly every project with the chosen calculation method");
            }
        }
        function observe(checkRequests) {
            const input = JSON.parse(Probe.readReferenceFile("case-examples.json"));
            verify(OnlineHttpFixture.attachExamples(Session), "The observer replaces only the collection transport");
            OnlineHttpFixture.clearExamples();
            OnlineHttpFixture.exampleText(200, JSON.stringify(input.index));
            OnlineHttpFixture.useReleaseCollectionLocations(Session);
            tryVerify(() => OnlineHttpFixture.exampleKnown(Session, input.ready), 5000, "The real parser adopts the complete index before the Examples list is observed");
            if (checkRequests) {
                compare(OnlineHttpFixture.exampleRequests().length, 1, "The catalogue consumes one actual index response");
                verify(OnlineHttpFixture.exampleRequests()[0].endsWith("/index.json"), "The observer exercises index loading, without downloading authored placeholder archives");
            }
            Session.examples.searchText = "";
            Session.examples.filterProperty = "purpose";
            Session.examples.filterValue = "";
            verify(waitForPolish(examples), "The actual Examples group finishes layout after the index update");
            const rows = Probe.rows(Session.examples);
            console.info("CASE_EXAMPLES_MODEL " + JSON.stringify(rows));
            const table = Ui.find(examples, "examples.list");
            verify(table !== null && table.count === rows.length, "The actual table contains every unfiltered model row");
            const iconFamilies = [Style.Fonts.iconsFamily, Style.Fonts.fontAwesomeRegular.name, Style.Fonts.edLight.name, Style.Fonts.edSolid.name, Style.Fonts.edTech.name];
            for (let index = 0; index < rows.length; ++index) {
                table.positionViewAtIndex(index, ListView.Contain);
                verify(waitForPolish(table), "Each actual Examples delegate finishes layout after scrolling");
                let row = null;
                tryVerify(() => {
                    row = table.itemAtIndex(index);
                    return row !== null && row.objectName === "examples.open." + rows[index].exampleId;
                }, 2000, "The observer reaches each current real row by identity");
                if (input.paintExtra && index === 0) {
                    const extra = Qt.createQmlObject('import QtQuick; Rectangle { radius: 3; width: 180; height: 24; color: "#abcdef"; Text { text: "Fixture Observatory" } }', row);
                    verify(extra !== null && waitForPolish(extra), "The escape control paints an opaque provenance badge outside the tag model");
                }
                const badges = Render.descendants(row).filter(item => item.radius > 0 && item.height > 0 && item.height < row.height / 2 && item.color && (item.color.a > 0 || item.border?.width > 0) && Render.texts(item).length > 0);
                let labels = [];
                for (const badge of badges)
                    labels = labels.concat(Render.texts(badge).filter(item => !iconFamilies.includes(item.font.family)).map(item => item.text));
                console.info("CASE_EXAMPLES_PAINTED " + JSON.stringify({
                    id: rows[index].exampleId,
                    labels: labels
                }));
            }
        }
    }
}
