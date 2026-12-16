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
        function test_open_variant_from_parent() {
            const input = JSON.parse(Probe.readReferenceFile("case-examples.json"));
            tryVerify(() => OnlineHttpFixture.exampleKnown(Session, input.variant), 5000,
                      "The collection knows the variant ID before the user opens a project");
            Session.examples.searchText = input.parent;
            const rows = Probe.rows(Session.examples);
            const index = rows.findIndex(row => row.exampleId === input.parent);
            verify(index >= 0, "The parent remains in the Examples list");
            verify(!rows.some(row => row.exampleId === input.variant),
                   "The variant never appears as a separate Examples row");
            const table = Ui.find(examples, "examples.list");
            verify(table !== null, "The actual Examples list is visible");
            table.positionViewAtIndex(index, ListView.Contain);
            let parentRow = null;
            tryVerify(() => {
                parentRow = table.itemAtIndex(index);
                return parentRow !== null && parentRow.exampleId === input.parent;
            }, 2000, "The parent's real row is visible");
            let action = null;
            tryVerify(() => {
                action = Ui.find(parentRow, "examples.open." + input.variant);
                return action !== null && action.enabled;
            }, 2000, "The parent's entry offers a visible action for the variant");
            mouseClick(action);
            tryCompare(Session, "openedExample", input.variant, 5000,
                       "Activating the parent entry's variant opens that variant by ID");
            verify(Session.hasProject, "The variant action adopts the downloaded project");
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
