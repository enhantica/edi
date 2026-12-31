// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtQuick.Window
import QtTest
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import EdiHiddenEditWork 1.0
import edi.app
import "RenderedTable.js" as Render

Item {
    id: surface
    width: 1000
    height: 360

    SwipeView {
        id: pages
        anchors.fill: parent
        interactive: false
        clip: true
        Item {
            Flickable {
                id: viewport
                anchors.fill: parent
                contentHeight: 3 * height
                contentWidth: width
                clip: true
                SideBarGroup {
                    id: shell
                    title: "Test group"
                    width: viewport.width
                    y: viewport.height + 16
                    collapsed: true
                    Loader {
                        id: group
                        width: viewport.width
                    }
                }
            }
        }
        Item {}
    }
    Component {
        id: fractions
        LinkedStructureGroup {
            project: Session.project
            experiment: Session.project?.currentExperiment ?? null
        }
    }
    Component {
        id: magnetic
        MagneticReflectionsGroup {
            experiment: Session.project?.currentExperiment ?? null
        }
    }
    FontMetrics { id: metrics }
    SignalSpy {
        id: previews
        target: Session.project
        signalName: "recalculated"
    }

    TestCase {
        id: test
        name: "HiddenEditWork"
        when: windowShown
        property bool countMagnetic: false
        readonly property bool magneticGateEnabled: false
        readonly property string workKind: countMagnetic ? "magnetic" : "fraction"

        function init() {
            if (!EditWork.available()) skip("This runner was built without native work observations");
        }

        function cleanup() {
            SettingsProof.releaseWorker();
            EditWork.stop();
            group.sourceComponent = null;
            Session.closeProject();
            Probe.releaseScratchProjects();
        }

        function open(which) {
            countMagnetic = which;
            shell.collapsed = true;
            pages.currentIndex = 0;
            viewport.contentY = shell.y;
            group.sourceComponent = which ? magnetic : fractions;
            const source = which ? "docs/user/cli/pd-neut-tof_ho2bacuo5-wish/project"
                : "tests/fixtures/analysis_filters/project";
            const copy = SettingsProof.copyProject(Probe.repoUrl(source));
            if (!which) {
                // Both phases have identical cells and compositions. Hill–Howard reduces
                // to the ratio of the two authored scales, with no uncertainty.
                const amber = SettingsProof.text(copy, "structures/amber.edi");
                verify(SettingsProof.write(copy, "structures/violet.edi", amber.replace("data_amber", "data_violet")),
                    "The two fixture phases have identical cell mass and volume");
                for (const [bank, scales] of [["east", "amber 2\nviolet 2"], ["west", "amber 1\nviolet 4"]]) {
                    const path = "experiments/" + bank + ".edi";
                    const original = SettingsProof.text(copy, path);
                    verify(original.includes("amber 0.7()\nviolet 0.3"), "The fixture has the two expected authored scales");
                    verify(SettingsProof.write(copy, path, original.replace("amber 0.7()\nviolet 0.3", scales)),
                        "Each bank is given its own exact phase scales without uncertainties");
                }
            }
            verify(Session.openProject(copy), "The ordinary project reader opens the fixture: " + Session.lastError);
            settle();
            verify(Session.project.experiments.count > 1, "The fixture contains another real bank");
            verify(table() && table().count === (which ? 1 : 2),
                "The actual group already holds the authored links before its contents are exposed");
            if (which) {
                verify(Session.project.currentExperiment.magneticReflections.setMode(0, "manual"),
                    "The magnetic link starts with a real Manual limit for the edit witness");
                settle();
            }
        }

        function settle() {
            tryCompare(Session.project, "calculating", false, 15000, "The project has delivered its current calculation");
            surface.Window.window.update();
            verify(waitForRendering(surface), "The current model has reached a rendered frame");
        }

        function table() {
            const id = countMagnetic ? "magneticReflections.list" : "linkedStructure.list";
            return Render.descendants(group.item).find(item => item.objectName === id);
        }

        function wholeInk(label) {
            const ink = Render.glyphInk(label, surface, metrics, label?.text, true);
            return ink?.paints && ink.visible.left <= ink.natural.x + 0.01
                && ink.visible.right >= ink.natural.x + ink.natural.width - 0.01
                && ink.visible.top <= ink.natural.y + 0.01
                && ink.visible.bottom >= ink.natural.y + ink.natural.height - 0.01;
        }

        function exposed() {
            const list = table();
            // The authored result may be blank on a broken implementation. Use the
            // surrounding header and row ink to catch its first frame anyway.
            return Render.texts(list?.headerItem).some(wholeInk)
                || Render.texts(list?.itemAtIndex(0)).some(wholeInk);
        }

        function firstFrame(change, bankIndex = Session.project.currentExperimentIndex, ready = () => true) {
            const window = surface.Window.window;
            let witness = null;
            const take = () => {
                if (witness || Session.project.currentExperimentIndex !== bankIndex || !ready() || !exposed())
                    return;
                const list = table();
                const stem = countMagnetic ? "magneticReflections.count." : "linkedStructure.weightFraction.";
                witness = Array.from({length: countMagnetic ? 1 : 2}, (_, row) => {
                    const item = Render.descendants(list.itemAtIndex(row)).find(cell => cell.objectName === stem + row);
                    return {
                        text: item?.text ?? "",
                        ink: !!wholeInk(item),
                        tooltip: item?.ToolTip.text ?? "",
                        error: item?.uncertainty ?? "",
                        reason: item?.uncertaintyReason ?? ""
                    };
                });
            };
            window.frameSwapped.connect(take);
            try {
                change();
                tryVerify(() => {
                    window.update();
                    return witness !== null;
                }, 8000, "The group reaches its first truly exposed frame");
                return witness;
            } finally {
                window.frameSwapped.disconnect(take);
            }
        }

        function assertFrame(witness, amber) {
            verify(witness.every(cell => cell.ink && cell.text !== ""), "Every count or fraction has drawn ink on the first frame");
            if (countMagnetic) {
                const expected = EditWork.magneticReference(Session.project);
                verify(expected.kept !== undefined && expected.all !== undefined,
                    "The same published bank has a kept and an unlimited regression reference");
                compare(witness[0].text, expected.kept, "The first frame shows the current bank's kept count");
                compare(witness[0].tooltip, qsTr("%1 without a limit").arg(expected.all),
                    "The first frame carries the current unlimited count on hover");
            } else {
                for (const [index, fraction] of [amber, 1 - amber].entries()) {
                    verify(Math.abs(Number(witness[index].text) - fraction) < 1e-9,
                        "The first frame shows the authored mass fraction of each phase");
                    compare(witness[index].error, "", "The authored scale has no uncertainty to display");
                    compare(witness[index].reason, "", "The exact fraction has no unknown-uncertainty notice");
                }
            }
        }

        function calls() {
            return EditWork.observed().filter(call => call.kind === workKind);
        }

        function assertCalls(bank, bound, minimum = 0) {
            const observed = calls();
            verify(observed.length >= minimum && observed.length <= bound && observed.every(call => call.bank === bank),
                "Only the exposed bank may compute, with " + minimum + " to " + bound
                + " calls for this publication. Observed " + JSON.stringify(observed));
        }

        function edit(value) {
            const bank = Session.project.currentExperiment;
            if (countMagnetic) {
                verify(bank.magneticReflections.setMinD(0, value), "The ordinary magnetic Min d edit is accepted");
            } else {
                const scale = bank.linkedStructures.item(0, "scale");
                verify(scale, "The first linked phase has its own writable scale");
                scale.value = value;
                compare(scale.value, value, "The normal parameter writer accepts the new scale");
            }
        }

        function conceal(how) {
            pages.currentIndex = how === "behind" ? 1 : 0;
            viewport.contentY = how === "below" ? 0 : shell.y;
            shell.collapsed = how !== "behind" && how !== "below";
            settle();
            verify(!exposed(), "The real table has no exposed content before the edit: " + how);
            if (how === "below")
                verify(!shell.collapsed && shell.mapToItem(viewport, 0, 0).y >= viewport.height,
                    "The unfolded group is below the clipped viewport");
            if (how === "behind")
                verify(!shell.collapsed && pages.currentIndex === 1,
                    "The unfolded group belongs to the page behind the current page");
        }

        function reveal() {
            pages.currentIndex = 0;
            viewport.contentY = shell.y;
            shell.collapsed = false;
        }

        function hiddenEdit(data, magneticCase) {
            open(magneticCase);
            const project = Session.project;
            const bank = project.currentExperiment.name;
            const changed = magneticCase ? 2 : 6;
            conceal(data.tag);
            if (data.tag === "immediate")
                verify(SettingsProof.holdWorker(project), "The preview stays pending through the first exposed frame");
            EditWork.begin();
            previews.clear();
            edit(changed);

            if (data.tag !== "immediate")
                settle();
            else
                verify(project.calculating, "The accepted edit has its preview still pending");
            const hidden = calls();
            verify(hidden.length === 0, "The hidden group computed no values in either thread: " + JSON.stringify(hidden));
            const first = firstFrame(reveal);
            assertFrame(first, 0.75);
            assertCalls(bank, 1, 1);

            if (data.tag === "immediate") {
                verify(project.calculating, "The first witnessed result belongs to the pre-delivery state");
                EditWork.begin();
                const delivered = firstFrame(() => verify(SettingsProof.releaseWorker(), "The test releases the accepted preview"),
                    project.currentExperimentIndex, () => previews.count === 1);
                assertFrame(delivered, 0.75);
                assertCalls(bank, 1);
            }
            if (data.tag === "undo") {
                EditWork.begin();
                assertFrame(firstFrame(() => project.undo()), 0.5);
                settle();
                verify(calls().length <= (magneticCase ? 2 : 1) && calls().every(call => call.bank === bank),
                    "Undo requests only the exposed bank and does not repeat derivation for the same published input");
            }
            if (data.tag === "bank-switch") {
                EditWork.begin();
                assertFrame(firstFrame(() => { project.currentExperimentIndex = 1; }, 1), 0.2);
                compare(project.currentExperimentIndex, 1, "The displayed table switched banks");
                assertCalls(project.currentExperiment.name, 1);
            }
        }

        function scenarios() {
            return ["folded", "below", "behind", "immediate", "undo", "bank-switch"].map(tag => ({tag}));
        }

        function test_hidden_weight_fractions_data() { return scenarios(); }
        function test_hidden_weight_fractions(data) { hiddenEdit(data, false); }

        function test_hidden_magnetic_counts_regression_pin_data() { return scenarios(); }
        function test_hidden_magnetic_counts_regression_pin(data) {
            if (!magneticGateEnabled) skip("Waiting for agreement on deferring magnetic reflection counts");
            hiddenEdit(data, true);
        }

        function editControl(data, magneticCase) {
            open(magneticCase);
            const project = Session.project;
            if (data.tag === "refused") {
                assertFrame(firstFrame(reveal), 0.5);
                previews.clear();
                EditWork.begin();
                const length = project.currentStructure.cell.lengthA;
                const before = length.value;
                length.value = -1;
                compare(length.value, before, "A negative cell length is refused by the ordinary parameter writer");
                verify(length.lastError !== "", "The refused cell length says why it did not change");
                assertFrame(firstFrame(() => {}), 0.5);
                settle();
                compare(previews.count, 0, "A refused edit has no accepted preview");
                compare(calls().length, 0, "A refused edit cannot cause new derived work");
                return;
            }

            previews.clear();
            EditWork.begin();
            edit(magneticCase ? 2 : 6);
            verify(EditWork.previewIsQueued(project), "The older preview finished while delivery was held on the GUI thread");
            compare(previews.count, 0, "The completed older result has not been published");
            edit(magneticCase ? 3 : 8);
            compare(calls().length, 0, "Neither hidden edit derives cells before the group is exposed");
            const first = firstFrame(reveal);
            assertFrame(first, 0.8);
            settle();
            compare(previews.count, 1, "Of the two requests only the newer preview is published");
            assertFrame(firstFrame(() => {}), 0.8);
            assertCalls(project.currentExperiment.name, magneticCase ? 2 : 1);
        }

        function controls() { return [{tag: "refused"}, {tag: "superseded"}]; }

        function test_weight_fraction_edit_controls_data() { return controls(); }
        function test_weight_fraction_edit_controls(data) { editControl(data, false); }

        function test_magnetic_count_edit_controls_regression_pin_data() { return controls(); }
        function test_magnetic_count_edit_controls_regression_pin(data) {
            if (!magneticGateEnabled) skip("Waiting for agreement on deferring magnetic reflection counts");
            editControl(data, true);
        }

        function test_magnetic_count_modes_regression_pin_data() {
            return [{tag: "auto"}, {tag: "manual"}, {tag: "full"}];
        }

        function test_magnetic_count_modes_regression_pin(data) {
            if (!magneticGateEnabled) skip("Waiting for agreement on deferring magnetic reflection counts");
            open(true);
            const project = Session.project;
            const model = project.currentExperiment.magneticReflections;
            EditWork.begin();
            verify(model.setMode(0, data.tag), "The measured magnetic bank takes the requested mode");
            if (data.tag === "manual") edit(2);
            settle();
            compare(calls().length, 0, "A folded count group does no derivation when its mode changes");
            assertFrame(firstFrame(reveal), 0);
            assertCalls(project.currentExperiment.name, 1, 1);
        }
    }
}
