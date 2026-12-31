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
            SwipeView {
                id: tabs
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
                        CategoryGroup {
                            id: shell
                            width: viewport.width
                            y: viewport.height + 16
                            model: ({categoryId: test.countMagnetic ? "magnetic_reflections" : "linked_structure",
                                        tier: shownTier, title: "Test group", isLoop: false, needsData: false,
                                        icon: "", toolTip: ""})
                            shownTier: test.countMagnetic ? "Extras" : "Basic"
                            contents: ({linked_structure: fractions, magnetic_reflections: magnetic})
                        }
                    }
                }
                Item {}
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
    Binding {
        id: firstValue
        property: "shownValue"
        value: ""
        when: false
        restoreMode: Binding.RestoreBindingOrValue
    }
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
        readonly property string workKind: countMagnetic ? "magnetic" : "fraction"

        function init() {
            if (!EditWork.available()) skip("This runner was built without native work observations");
        }

        function cleanup() {
            SettingsProof.releaseWorker();
            EditWork.stop();
            EditWork.stopFrames();
            firstValue.when = false;
            firstValue.target = null;
            shell.collapsed = true;
            shell.made = false;
            Session.closeProject();
            Probe.releaseScratchProjects();
        }

        function open(which, constructed = true) {
            countMagnetic = which;
            shell.collapsed = true;
            pages.currentIndex = 0;
            tabs.currentIndex = 0;
            viewport.contentY = shell.y;
            // A folded group that has already been opened retains its content.
            shell.made = constructed;
            const source = which ? "docs/user/cli/pd-neut-tof_ho2bacuo5-wish/project"
                : "tests/fixtures/analysis_filters/project";
            const copy = SettingsProof.copyProject(Probe.repoUrl(source));
            if (which) {
                const path = "experiments/wish.edi";
                const original = SettingsProof.text(copy, path);
                const links = /^_linked_structure\.weight_fraction\n(Ho2BaCuO5 [^\n]+)\n(Ho2O3 [^\n]+)$/gm;
                compare(original.match(links)?.length, 4, "The fixture has one magnetic link in each of its four banks");
                const authored = original.replace(links, "_linked_structure.weight_fraction\n"
                    + "_linked_structure.magnetic_d_min_mode\n_linked_structure.magnetic_d_min\n$1 manual 1\n$2 auto .");
                verify(SettingsProof.write(copy, path, authored),
                    "Each magnetic link starts with an authored Manual limit of 1 Å");
            } else {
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
            if (constructed)
                verify(table() && table().count === (which ? 1 : 2),
                    "The retained group already holds the authored links before being exposed");
            else
                verify(!table(), "An unopened group has made no table");
            if (which) {
                const magneticModel = Session.project.currentExperiment.magneticReflections;
                compare(magneticModel.text(0, "mode"), "manual", "The model loads the authored Manual mode");
                compare(Number(magneticModel.text(0, "minD")), 1, "The model loads the authored 1 Å limit");
            }
        }

        function settle() {
            tryCompare(Session.project, "calculating", false, 15000, "The project has delivered its current calculation");
            surface.Window.window.update();
            verify(waitForRendering(surface), "The current model has reached a rendered frame");
        }

        function table() {
            const id = countMagnetic ? "magneticReflections.list" : "linkedStructure.list";
            return Render.descendants(shell).find(item => item.objectName === id);
        }

        function wholeInk(label) {
            const ink = Render.glyphInk(label, surface, metrics, label?.text, true);
            return ink?.paints && ink.visible.left <= ink.natural.x + 0.01
                && ink.visible.right >= ink.natural.x + ink.natural.width - 0.01
                && ink.visible.top <= ink.natural.y + 0.01
                && ink.visible.bottom >= ink.natural.y + ink.natural.height - 0.01;
        }

        function anyRowInk() {
            const list = table();
            return Render.texts(list?.itemAtIndex(0)).some(wholeInk);
        }

        function firstFrame(change, bankIndex = Session.project.currentExperimentIndex, afterPreview = false) {
            const window = surface.Window.window;
            EditWork.watchFrames(shell, Session.project, bankIndex, countMagnetic, afterPreview);
            try {
                change();
                tryVerify(() => {
                    window.update();
                    return EditWork.frames().length === (countMagnetic ? 1 : 2);
                }, 8000, "Every row draws the ink of a neighbouring cell");
                const witness = EditWork.frames();
                if (shell.contentShown !== undefined) {
                    verify(shell.contentShown, "The category declares the contents on screen");
                    compare(table().parent.contentShown, true, "The category loader tells the table's real group it is shown");
                }
                if (countMagnetic)
                    verify(EditWork.samePublication(witness[0], Session.project),
                        "The native count reference reads the bank and publication of the witnessed frame");
                return witness;
            } finally {
                EditWork.stopFrames();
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
            const otherPage = how === "behind";
            const otherTab = how === "other-tab";
            const below = how === "below";
            pages.currentIndex = otherPage ? 1 : 0;
            tabs.currentIndex = otherTab ? 1 : 0;
            viewport.contentY = below ? 0 : shell.y;
            shell.collapsed = !otherPage && !otherTab && !below;
            settle();
            tryVerify(() => !anyRowInk(), 5000, "The real table has no exposed content before the edit: " + how);
            if (below)
                verify(!shell.collapsed && shell.mapToItem(viewport, 0, 0).y >= viewport.height,
                    "The unfolded group is below the clipped viewport");
            if (shell.contentShown !== undefined)
                compare(shell.contentShown, below, "The real category uses the page, tab and folded state for exposure");
            if (shell.contentShown !== undefined && table())
                compare(table().parent.contentShown, below, "The real content receives the category's exposure state");
        }

        function reveal() {
            pages.currentIndex = 0;
            tabs.currentIndex = 0;
            viewport.contentY = shell.y;
            shell.collapsed = false;
        }

        function selectBank(index) {
            const project = Session.project;
            project.currentExperimentIndex = index;
            settle();
            compare(project.currentExperimentIndex, index, "The requested bank is current");
            const bank = project.currentExperiment;
            compare(table().sourceModel, countMagnetic ? bank.magneticReflections : bank.linkedStructures,
                "The retained table has rebound to the selected bank's model");
        }

        function prepareOtherMagneticBank() {
            const project = Session.project;
            selectBank(1);
            const model = project.currentExperiment.magneticReflections;
            verify(model.setMode(0, "manual"), "The other bank takes its own Manual limit");
            edit(3);
            settle();
            const other = EditWork.magneticReference(project);
            selectBank(0);
            verify(other.kept !== undefined, "The other bank has a measured count");
            return other.kept;
        }

        function hiddenEdit(data, magneticCase) {
            open(magneticCase, data.tag !== "never-opened");
            const project = Session.project;
            const bank = project.currentExperiment.name;
            const changed = magneticCase ? 2 : 6;
            const restored = data.tag === "restored-before-show";
            const rebind = data.tag === "hidden-rebind";
            const otherMagnetic = magneticCase && (restored || rebind || data.tag === "bank-switch")
                ? prepareOtherMagneticBank() : undefined;
            let originalCount;
            if (restored) {
                const original = firstFrame(reveal);
                assertFrame(original, 0.5);
                originalCount = original[0].text;
            }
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
            if (magneticCase && (restored || rebind || data.tag === "bank-switch")) {
                const changedCount = EditWork.magneticReference(project).kept;
                verify(changedCount !== undefined && changedCount !== otherMagnetic,
                    "The changed bank and the rebound bank have distinguishable counts");
                if (restored)
                    verify(changedCount !== originalCount, "The intervening edit changes the last drawn magnetic count");
            }
            if (rebind || restored)
                selectBank(1);
            if (restored) {
                selectBank(0);
                project.undo();
                settle();
                if (!magneticCase)
                    compare(project.currentExperiment.linkedStructures.item(0, "scale").value, 2,
                        "Undo restored the original authored scale while the group stayed folded");
            }
            const below = data.tag === "below";
            if (!below)
                compare(calls().length, 0, "No derived work while hidden, including any rebinding and Undo: " + JSON.stringify(calls()));
            const first = firstFrame(reveal);
            assertFrame(first, restored ? 0.5 : rebind ? 0.2 : 0.75);
            if (restored)
                compare(first[0].text, originalCount, "The first frame after Undo shows the last value that was drawn");
            if (rebind && magneticCase)
                compare(first[0].text, otherMagnetic, "The first frame belongs to the bank selected while folded");
            assertCalls(project.currentExperiment.name, below && magneticCase ? 2 : 1, restored || below ? 0 : 1);

            if (data.tag === "immediate") {
                verify(project.calculating, "The first witnessed result belongs to the pre-delivery state");
                EditWork.begin();
                const delivered = firstFrame(() => verify(SettingsProof.releaseWorker(), "The test releases the accepted preview"),
                    project.currentExperimentIndex, true);
                assertFrame(delivered, 0.75);
                compare(previews.count, 1, "The witnessed update belongs to the delivered preview");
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
            return ["folded", "never-opened", "below", "behind", "other-tab", "immediate", "undo",
                "bank-switch", "hidden-rebind", "restored-before-show"].map(tag => ({tag}));
        }

        function test_first_row_witness_keeps_a_blank_result() {
            open(false);
            assertFrame(firstFrame(reveal), 0.5);
            firstValue.target = Render.descendants(table().itemAtIndex(0))
                .find(cell => cell.objectName === "linkedStructure.weightFraction.0");
            verify(firstValue.target, "The first row has a real fraction cell");
            const blank = firstFrame(() => { firstValue.when = true; });
            assertFrame(firstFrame(() => { firstValue.when = false; }), 0.5);
            compare(blank[0].text, "", "The first drawn row's blank fraction survives the later correction");
            compare(blank[0].ink, false, "The blank fraction has no ink, even though its neighbour shows");
            compare(Number(blank[1].text), 0.5, "The second row keeps its own correct result");
            verify(blank[1].ink, "The second row is witnessed on its own first drawn frame");
        }

        function test_hidden_weight_fractions_data() { return scenarios(); }
        function test_hidden_weight_fractions(data) { hiddenEdit(data, false); }

        function test_hidden_magnetic_counts_regression_pin_data() { return scenarios(); }
        function test_hidden_magnetic_counts_regression_pin(data) {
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
            editControl(data, true);
        }

        function test_magnetic_count_modes_regression_pin_data() {
            return [{tag: "auto"}, {tag: "manual"}, {tag: "full"}];
        }

        function test_magnetic_count_modes_regression_pin(data) {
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
