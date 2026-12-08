// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import TooltipAcceptance 1.0
import EasyApplication.Gui.Style as Style
import "NativeTurn.js" as Turn
import "UiInteraction.js" as Ui
import "RenderedTable.js" as Render
import "../../fixtures/magnetic_type_iv/graph_oracle.js" as Oracle

TestCase {
    id: test
    name: "MagneticOperatorWorkflow"
    when: windowShown
    property var app
    property string selector: ""
    property url inputUrl
    FontMetrics { id: toolbarFont }
    Component {
        id: application
        Main {}
    }
    Component {
        id: markingSpy
        SignalSpy {}
    }

    function initTestCase() {
        RunLog.dismissCrash();
        AppState.reset();
        app = application.createObject(null, {
            width: 1400,
            height: 1000,
            visible: true
        });
        verify(app && waitForRendering(app.contentItem), "Magnetic type checks use the rendered production application");
    }
    function keyboardWindow() {
        app.requestActivate();
        tryCompare(app, "active", true, 3000, "The production window receives native pointer and keyboard input");
    }
    function init() {
        selector = Turn.begin(test, Probe, message => test.warn(message));
    }
    function cleanup() {
        const dialogs = Probe.objectsWithProperty(app, "opened").filter(item => item.opened && typeof item.close === "function");
        for (const dialog of dialogs)
            dialog.close();
        Session.closeProject();
        Turn.end(selector, message => test.warn(message));
    }
    function cleanupTestCase() {
        if (app)
            app.destroy();
    }
    function openInput(name, controls = true, prepare = null) {
        inputUrl = SettingsProof.copyProject(Qt.resolvedUrl("../../fixtures/magnetic_type_iv/gui/" + name));
        if (prepare)
            prepare(inputUrl);
        verify(Session.openProject(inputUrl), "The app opens the independently authored " + name + " input");
        if (!controls)
            return;
        tryVerify(() => app.pagesWanted > 0 && app.pagesBuilt === app.pagesWanted, 10000, "The magnetic input's real workflow pages finish preparing");
        tryCompare(Session.project, "calculating", false, 15000, "The magnetic input calculation finishes before editing");
        Ui.click(test, Probe, app, "appBar.tab.structure");
        Ui.click(test, Probe, app, "sideBar.tab.basic");
    }
    function groups(tier) {
        Ui.click(test, Probe, app, "sideBar.tab." + tier);
        verify(waitForPolish(app.contentItem), "The selected sidebar completes its category layout");
        return Render.descendants(Ui.page(app)).filter(item => item.categoryId !== undefined && item.shown && Ui.inPane(Ui.target(item)));
    }
    function group(id, tier = "basic") {
        const found = groups(tier).filter(item => item.categoryId === id);
        compare(found.length, 1, "The selected sidebar contains exactly one " + id + " group");
        Ui.expandGroup(test, Probe, app, "group." + id);
        return found[0];
    }
    function press(item, waitForResult = true) {
        Ui.scrollIntoView(item);
        app.update();
        verify(waitForRendering(app.contentItem), "The pointer target finishes its rendered layout");
        const point = Ui.clickPoint(item);
        verify(point && item.enabled, "A real visible enabled control receives the pointer");
        let inputDelay = 0;
        for (let parent = item.parent; parent; parent = parent.parent)
            if (typeof parent.pressDelay === "number")
                inputDelay = Math.max(inputDelay, parent.pressDelay + 1);
        mouseClick(item, point.x, point.y, undefined, undefined, inputDelay);
        if (waitForResult) {
            app.update();
            verify(waitForRendering(app.contentItem), "The real pointer action produces its rendered result");
        }
    }
    function typeChoice() {
        const table = findChild(Ui.page(app), "structures.list");
        verify(table && table.count > 0, "The Structures table has a real current row");
        table.positionViewAtIndex(Session.project.currentStructureIndex, ListView.Contain);
        table.forceLayout();
        const row = table.itemAtIndex(Session.project.currentStructureIndex);
        const choices = Render.descendants(row).filter(item => item.visible && typeof item.textAt === "function" && Array.from({
                length: item.count
            }, (_, i) => item.textAt(i)).includes("Crystal") && Array.from({
                length: item.count
            }, (_, i) => item.textAt(i)).includes("Magnetic"));
        compare(choices.length, 1, "An atom-based structure offers one Crystal or Magnetic choice");
        const oldType = Render.descendants(row).find(item => item.value === "Atom-based");
        verify(oldType, "The original atom-based Type column remains visible");
        verify(choices[0].mapToItem(row, 0, 0).x > oldType.mapToItem(row, 0, 0).x, "The Crystal or Magnetic column follows the original Type column");
        return choices[0];
    }
    function choose(combo, label) {
        const index = Array.from({
            length: combo.count
        }, (_, i) => combo.textAt(i)).indexOf(label);
        verify(index >= 0, "The real selector contains the requested choice " + label);
        press(combo);
        tryCompare(combo.popup, "opened", true, 2000, "Pointer input opens the selector for " + combo.objectName);
        const list = combo.popup.contentItem;
        list.positionViewAtIndex(index, ListView.Contain);
        list.forceLayout();
        tryVerify(() => list.itemAtIndex(index) && Ui.exposed(list.itemAtIndex(index)), 2000, "The requested choice is visibly instantiated");
        press(list.itemAtIndex(index));
        tryCompare(combo.popup, "opened", false, 2000, "The selector closes after pointer selection");
        tryCompare(combo.popup, "visible", false, 2000, "The closed selector releases its popup pointer surface");
    }
    function identifies(item, suffix) {
        return String(item.uid || "").toLowerCase().replace(/-/g, "_").endsWith(suffix) || String(item.objectName || "").toLowerCase().startsWith("generated.") && String(item.objectName).toLowerCase().replace(/-/g, "_").endsWith(suffix);
    }
    function field(owner, suffix, title) {
        const found = Render.descendants(owner).filter(item => item.visible && (identifies(item, suffix) || item.title === title || item.label === title));
        verify(found.length > 0, "The category visibly exposes " + title);
        return found[0];
    }
    function value(item) {
        return String(item.fieldValue ?? item.displayText ?? item.text ?? "");
    }
    function readOnly(item) {
        verify(item.readOnly === true || item.editable === false || !item.enabled, "The derived dictionary field is read-only: " + item.objectName);
    }
    function popup() {
        return Probe.objectsWithProperty(app, "opened").find(item => item.opened && item.objectName === "structures.magneticPopup");
    }
    function openPopup(name = "popup", prepare = null) {
        openInput(name, true, prepare);
        Session.project.currentStructureIndex = Session.project.structureIndex("parent");
        choose(typeChoice(), "Magnetic");
        tryVerify(() => !!popup(), 1000, "Choosing Magnetic opens the parent-to-child popup");
        compare(Session.project.currentStructure.magnetic, false, "Opening the popup keeps the nuclear parent intact");
        return popup();
    }
    function pcontrol(name) {
        const found = Render.descendants(popup().contentItem).concat(Render.descendants(popup().footer)).find(item => item.objectName === name);
        verify(found !== undefined, "The popup exposes its actual " + name + " control");
        return found;
    }
    function enterWave(vector) {
        const combo = pcontrol("magnetic.k");
        tryCompare(combo, "enabled", true, 5000, "The initial graph finishes before choosing another k");
        const label = Array.from({
            length: combo.count
        }, (_, i) => combo.textAt(i)).find(text => text.replace(/\s/g, "").includes("(" + vector + ")"));
        if (label !== undefined)
            choose(combo, label);
        else {
            keyboardWindow();
            choose(combo, "Other…");
            const fields = Render.descendants(popup().contentItem).filter(item => ["k₁", "k₂", "k₃"].includes(item.placeholderText));
            compare(fields.length, 3, "Typed k has three visible reciprocal-basis components");
            fields.sort((a, b) => a.placeholderText.localeCompare(b.placeholderText));
            vector.split(",").forEach((value, i) => {
                if (fields[i].text === value)
                    return;
                tryCompare(fields[i], "enabled", true, 5000, "The typed k field becomes ready after the preceding entry");
                press(fields[i]);
                tryVerify(() => fields[i].activeFocus || Render.descendants(fields[i]).some(item => item.activeFocus), 2000, "The real typed component owns keyboard focus");
                keyClick(Qt.Key_A, Qt.ControlModifier);
                for (const character of value)
                    keyClick(character.charCodeAt(0));
                tryCompare(fields[i], "text", value, 2000, "Pointer and keyboard enter the independent k component literally");
                keyClick(Qt.Key_Return);
            });
        }
    }
    function primaryLabelShows(vector) {
        const label = pcontrol("magnetic.k").displayText;
        verify(label.replace(/\s/g, "").includes("(" + vector + ")"), "The first chip displays the committed reciprocal coordinates: " + label);
    }

    function test_custom_label_survives_graph_data() {
        return [
            {
                tag: "admitted",
                coordinates: "1/3,0,0",
                refused: false
            },
            {
                tag: "refused",
                coordinates: "1/49,0,0",
                refused: true
            }
        ];
    }

    function test_custom_label_survives_graph(data) {
        const dialog = openPopup("unlinked");
        enterWave(data.coordinates);
        compare(dialog.members, [data.coordinates], "The submitted custom vector is the sole committed input");
        if (!data.refused)
            verify(dialog.busy, "The committed custom input starts a graph request before its first label is checked");
        primaryLabelShows(data.coordinates);
        tryVerify(() => !dialog.busy, 15000, "The custom graph request reaches a terminal state");
        if (data.refused) {
            verify(dialog.found === null && dialog.refusal.includes("needs a magnetic cell too large to count"), "The independent 49-cell period exceeds the supported denominator bound: " + dialog.refusal);
        } else {
            verify(dialog.found !== null && dialog.refusal === "", "The independent three-cell period admits a graph");
        }
        primaryLabelShows(data.coordinates);
    }

    function draftPrimary(text) {
        const fields = pcontrol("magnetic.kFields");
        const field = Render.descendants(fields).find(item => item.placeholderText === "k₁");
        verify(field && field.visible, "The first custom reciprocal coordinate is an exposed field");
        keyboardWindow();
        press(field);
        keyClick(Qt.Key_A, Qt.ControlModifier);
        for (const character of text)
            keyClick(character.charCodeAt(0));
        compare(field.text, text, "The keyboard leaves the requested first coordinate in the draft field");
        verify(pcontrol("magnetic.k").displayText.includes("Other"), "The first chip visibly marks the value as an uncommitted draft");
    }

    function test_first_arm_draft_data() {
        return ["tools", "structure_kind", "find_k"].map(route => ({
                    tag: route,
                    route
                }));
    }

    function test_first_arm_draft(data) {
        if (data.route === "find_k") {
            const chart = openPattern("find-k", directory => {
                const relative = "structures/parent.edi";
                const parent = SettingsProof.text(directory, relative);
                verify(SettingsProof.write(directory, relative, parent.replace(/\s+$/, "") + "\nCo2 Co . .20 .23 .32 .01 .17 Biso\n"), "The ranked control has a second magnetic site without changing its reciprocal lattice");
            });
            startMarking(chart);
            const results = runSearch();
            const index = results.rows.findIndex(row => row.k === "1/2,0,0");
            verify(index >= 0, "The measured half-period satellite still supplies the ranked handoff");
            const list = findChild(results.contentItem, "chart.kVectors");
            list.positionViewAtIndex(index, ListView.Contain);
            list.forceLayout();
            pressChart(list.itemAtIndex(index));
            pressChart(findChild(results.footer, "chart.kVectorPopup.analyse"));
            tryVerify(() => popup() && popup().members[0] === "1/2,0,0", 3000, "Find k opens its real analysis toolbar with the ranked selection");
            primaryLabelShows("1/2,0,0");
        } else {
            openFileParent("parents/honio3-parent.cif");
            loadMagneticChild(Probe.repoUrl(parentFiles + "parents/honio3.mcif"), ["1/2,0,1/2", "0,0,0"]);
            launchMagneticAnalysis(data.route);
        }
        const dialog = popup();
        tryVerify(() => !dialog.busy && dialog.found !== null, 15000, "The initial committed graph is available before editing another vector");
        if (data.route === "find_k")
            primaryLabelShows("1/2,0,0");
        verify(dialog.chosenSites.length > 1, "The site control can remove one of two selected magnetic sites");

        const escaped = [];
        for (const action of ["site", "arm count", "add arm", "remove arm", "choose secondary", "commit secondary", "reuse Other", "refused draft"]) {
            dialog.setK("1/3,1/4,0");
            if (action !== "reuse Other")
                draftPrimary(action === "refused draft" ? "1/49" : "1/5");
            else {
                const combo = pcontrol("magnetic.k");
                const gamma = Array.from({
                    length: combo.count
                }, (_, i) => combo.textAt(i)).find(text => text.includes("(0, 0, 0)"));
                verify(gamma !== undefined, "The Γ preset is available before returning to Other");
                // Activations on the exposed selector exercise the same handlers as its menu items.
                const gammaIndex = Array.from({
                    length: combo.count
                }, (_, i) => combo.textAt(i)).indexOf(gamma);
                combo.activated(gammaIndex);
                combo.activated(combo.count - 1);
                verify(combo.displayText.includes("Other"), "Returning to Other leaves the previous custom text uncommitted");
            }

            if (action === "site" || action === "reuse Other" || action === "refused draft") {
                const site = dialog.chosenSites[0];
                const sites = pcontrol("magnetic.sites");
                sites.toggled(site, false);
                if (dialog.chosenSites.length === 1)
                    sites.toggled(site, true);
            } else if (action === "arm count") {
                const arms = pcontrol("magnetic.arms");
                verify(arms.visible && arms.count > 1, "The authored draft has an equivalent arm for the count control");
                arms.activated(arms.count - 1);
            } else if (action === "add arm") {
                verify(dialog.starArms.length > 1, "An equivalent arm is available for the visible plus control");
                pcontrol("magnetic.addK").clicked();
            } else {
                dialog.extraArms = ["1/2,0,0"];
                if (action === "remove arm")
                    pcontrol("magnetic.removeK").clicked();
                else {
                    const chip = pcontrol("magnetic.kChip.1");
                    if (action === "choose secondary") {
                        const labels = Array.from({
                            length: chip.count
                        }, (_, i) => chip.textAt(i));
                        const gamma = labels.findIndex(text => text.includes("(0, 0, 0)"));
                        verify(gamma >= 0, "The secondary chip offers an independent Γ choice");
                        chip.activated(gamma);
                    } else {
                        chip.activated(chip.count - 2);
                        const editor = pcontrol("magnetic.kChipText.1");
                        verify(editor.visible, "Other opens the editable second propagation vector");
                        editor.text = "0,0,0";
                        editor.accepted();
                    }
                }
            }

            const label = pcontrol("magnetic.k").displayText;
            if (label.includes("Other") && (dialog.graphRequest >= 0 || dialog.found !== null || pcontrol("magnetic.add").enabled))
                escaped.push(action + " (" + dialog.graphRequest + ")");
            // Start the next control from the same unselected state, even on a failing build.
            dialog.editCustomK();
        }
        compare(escaped, [], "Toolbar actions must not search or enable Add while the first chip exposes only a draft");

        const late = markingSpy.createObject(test, {
            target: Session.project,
            signalName: "magneticGroupsFound"
        });
        dialog.setK("1/3,0,0");
        dialog.find();
        verify(dialog.busy, "A committed valid custom request is in flight before it is superseded");
        dialog.editCustomK();
        tryVerify(() => late.count > 0, 15000, "The superseded request really produces a late response");
        verify(dialog.found === null && !pcontrol("magnetic.add").enabled, "A late graph cannot publish or enable Add for an uncommitted first arm");
        late.destroy();
    }

    function wave(vector) {
        enterWave(vector);
        tryVerify(() => !popup().busy && popup().found !== null, 5000, "The bounded magnetic graph computation finishes from the submitted k");
        verify(popup().found !== null, "The selected k produces its magnetic graph: " + popup().refusal);
        compare(popup().k.replace(/\s/g, ""), vector, "The graph uses exactly the entered or chosen k");
    }
    function shownNodes() {
        return Render.descendants(popup().contentItem).filter(item => item.visible && /^magnetic\.node\.\d+$/.test(item.objectName));
    }
    function snapshot() {
        return JSON.stringify({
            structures: Probe.rows(Session.project.structures).map(row => [row.name, row.structure.text.text]),
            experiments: Probe.rows(Session.project.experiments).map(row => [row.name, row.experiment.text.text]),
            undo: Session.project.canUndo
        });
    }
    function kConsumerRows() {
        const source = SettingsProof.fileObservation(Qt.resolvedUrl("../../fixtures/magnetic_type_iv/"), "k-consumers.tsv");
        verify(source.exists, "The exact cross-consumer k table is available to the real app tests");
        return source.text.trim().split(/\r?\n/).filter(line => !line.startsWith("#")).map(line => {
            const [tag, written, exact, period, admission, routes] = line.split("\t");
            return {tag, written, exact, period: Number(period), admission, routes};
        });
    }
    function test_shared_k_popup_data() {
        return kConsumerRows().filter(row => row.routes !== "file" && row.routes !== "centred");
    }
    function test_shared_k_popup(data) {
        const dialog = openPopup();
        enterWave(data.written);
        tryVerify(() => !dialog.busy && (dialog.found !== null || dialog.refusal.startsWith("k = (")), 8000, "The graph resolves the actual chosen preset or submitted input");
        if (data.admission === "refuse")
            verify(dialog.refusal.includes("needs a magnetic cell too large to count"), "The actual popup reports the shared denominator diagnostic");
        else {
            verify(dialog.found !== null, "The exact admitted value reaches the actual graph");
            compare(dialog.found.cell.replace(/\s/g, ""), data.period + "a,b,c;0,0,0", "The popup creates the independently counted commensurate cell");
        }
    }
    function test_shared_k_editor_data() {
        return kConsumerRows().filter(row => row.routes !== "centred");
    }
    function test_shared_k_editor(data) {
        openInput("type-iv", false, root => {
            const text = `data_parent
_edi.schema_version 3
_cell.length_a 4
_cell.length_b 5
_cell.length_c 6
_cell.angle_alpha 90
_cell.angle_beta 90
_cell.angle_gamma 90
_space_group.name_h_m 'P 1'
_parent_space_group.name_H-M_alt 'P 1'
_parent_space_group.IT_number 1
_parent_space_group.child_transform_Pp_abc '${data.period}a,b,c;0,0,0'
loop_
_space_group_symop_magn_operation.id
_space_group_symop_magn_operation.xyz
1 x,y,z,+1
loop_
_parent_propagation_vector.id
_parent_propagation_vector.kxkykz
q 0,0,0
loop_
_atom_site.id
_atom_site.type_symbol
_atom_site.wyckoff_letter
_atom_site.fract_x
_atom_site.fract_y
_atom_site.fract_z
_atom_site.occupancy
_atom_site.adp_iso
_atom_site.adp_type
Co1 Co a .13 .23 .31 1 .17 Biso
`;
            verify(SettingsProof.write(root, "structures/parent.edi", text),
                   "The editor opens an independently compatible cell for this wave");
        });
        const rows = Session.project.currentStructure.propagationVectors;
        const applied = rows.setVector(0, data.written);
        const actual = Probe.rows(rows)[0].vector;
        if (data.admission === "refuse") {
            verify(!applied && rows.refusal.includes("needs a magnetic cell too large to count"),
                   "The editor refuses with the same denominator diagnostic");
            compare(actual, "0,0,0", "A rejected editor change keeps the specified prior row");
        } else {
            verify(applied && (actual === data.written || actual === data.exact),
                   "The actual editor keeps the independently reduced exact value");
        }
    }

    function test_f_cubic_presets() {
        openPopup("f-cubic");
        const combo = pcontrol("magnetic.k");
        const texts = Array.from({
            length: combo.count
        }, (_, i) => combo.textAt(i).replace(/\s/g, ""));
        for (const expected of ["(0,0,0)", "X(0,1,0)", "L(1/2,1/2,1/2)", "W(1/2,1,0)", "K(3/4,3/4,0)"])
            verify(texts.some(text => text.includes(expected)), "The rendered F-centred presets use the independent reciprocal-lattice convention: " + expected);
    }
    function test_a_setting_presets() {
        openPopup("a-setting");
        const combo = pcontrol("magnetic.k");
        const texts = Array.from({
            length: combo.count
        }, (_, i) => combo.textAt(i).replace(/\s/g, ""));
        verify(texts.some(text => text.includes("Y(0,0,1)")), "The A-setting Y point follows the independent axis permutation");
    }
    function graph(kind, vector) {
        openPopup();
        wave(vector);
        const expected = Oracle.expected[kind].nodes;
        const levels = pcontrol("magnetic.levels");
        compare(levels.currentText, "Maximal only", "The graph opens with Maximal only selected");
        compare(shownNodes().length, expected.filter(node => node.row === 1).length, "Only the independent maximal classes are initially visible");
        const renderedEdges = () => Render.descendants(popup().contentItem).filter(item => item.visible && item.corners !== undefined && item.corners.length >= 2);
        compare(renderedEdges().length, 0, "Maximal-only cards render without subgroup edges");
        const greyParentBns = "62.442";
        const greyParent = findChild(popup().contentItem, "magnetic.parentGroup");
        verify(greyParent && greyParent.visible && greyParent.width > 0 && greyParent.height > 0,
            "The Pnma fixture renders its separate Parent grey group card");
        verify(/\b62\.442\b.*\btype II\b/.test(Ui.text(greyParent)),
            "The Parent grey group displays the independent Pnma grey group identity");
        const footer = pcontrol("magnetic.add");
        const footerOffset = () => Math.round(footer.mapToItem(popup().contentItem, 0, 0).y - popup().contentItem.height);
        const initialFooterOffset = footerOffset();
        verify(popup().height <= app.height * .91 && popup().width <= app.width * .91, "The dialog fits within the window with an outer margin");
        choose(levels, "All");
        const nodes = shownNodes();
        compare(nodes.length, expected.length, "Expanding levels retains every independently enumerated class");
        const headers = Render.descendants(popup().contentItem).filter(item => item.visible && /^magnetic\.level\./.test(item.objectName));
        compare(headers.length, Math.max(...expected.map(node => node.row)), "Every independent subgroup level has a title");
        const hasVisibleToggle = owner => Render.descendants(owner).some(item => item.visible && item.checkable === true);
        for (let i = 0; i < headers.length; ++i) {
            const count = expected.filter(node => node.row === i + 1).length;
            verify(headers[i].font.bold && !hasVisibleToggle(headers[i].parent), "The level title is bold and has no level-selection checkbox");
            verify(headers[i].text.includes(count + (count === 1 ? " group" : " groups")), "Each level header displays its independent group count");
        }
        const actualRows = nodes.map(item => {
            const text = Render.texts(item).map(label => label.text).join(" ");
            const identity = text.match(/(\d+\.\d+)(?:\s*#(\d+))?/);
            verify(identity !== null && /type (I|II|III|IV)\b/.test(text), "Each compact card displays BNS identity and magnetic type");
            const level = headers.filter(header => header.mapToItem(popup().contentItem, 0, 0).y < item.mapToItem(popup().contentItem, 0, 0).y).length;
            return [identity[1], level, /\bFM\b/.test(text)].join("|");
        }).sort();
        const expectedRows = expected.map(node => [node.bns, node.row, node.fm].join("|")).sort();
        compare(actualRows.join(";"), expectedRows.join(";"), "Rendered levels and FM marks equal the independent signed census");
        const withChildren = expected.findIndex((node, i) => node.parents.length > 0 && expected.some(child => child.parents.includes(i)) && expected.filter(peer => peer.bns === node.bns).length === 1);
        verify(withChildren >= 0, "The independent graph has an unambiguous interior group with ancestors and descendants");
        const card = nodes.find(node => node.data_.bns === expected[withChildren].bns);
        verify(card, "The graph renders the independently identified interior group");
        const unselectedLook = card.children.find(item => item.visible && item.ink !== undefined);
        const labels = Render.texts(unselectedLook);
        compare(labels.length, 3, "A card displays its symbol, group identity, and irrep information on separate lines");
        verify(labels.every(item => item.horizontalAlignment === Text.AlignLeft) && !labels[0].font.bold, "The card labels align left and the group symbol uses normal weight");
        compare(String(card.color), String(Style.Colors.chartBackground), "An unselected card uses the chart background");
        verify(!hasVisibleToggle(card), "A group card has no checkbox");
        verify(!findChild(popup().contentItem, "magnetic.details"), "The popup has no card details strip");

        Ui.scrollIntoView(card);
        const point = Ui.clickPoint(card);
        verify(point, "The interior card is reachable by pointer");
        mouseMove(card, point.x, point.y);
        const eye = findChild(card, card.objectName + ".eye");
        const pin = findChild(card, card.objectName + ".pin");
        const cardDetails = () => Probe.objectsWithProperty(app, "opened").find(item => item.opened && item.objectName === "magnetic.details");
        tryVerify(() => eye && eye.visible && eye.opacity > 0 && Ui.exposed(eye), 2000, "Hover reveals the actual card-details eye");
        verify(pin && pin.visible && eye.x + eye.width <= pin.x, "The eye is to the left of the visible card pin");
        verify(labels[0].mapToItem(card, labels[0].paintedWidth, 0).x <= eye.mapToItem(card, 0, 0).x,
            "The rendered magnetic symbol ends before the visible eye and pin");
        verify(!cardDetails() && !findChild(card, card.objectName + ".tooltip"), "Hover opens no card details and the former card tooltip is absent");
        press(eye);
        tryVerify(() => !!cardDetails(), 3000, "Clicking the eye opens the actual card details popup");
        const details = cardDetails();
        verify(details.title.endsWith(" · " + expected[withChildren].bns), "The details title identifies the independently selected BNS group");
        const detailLabels = () => Render.texts(details.contentItem).filter(Ui.rendered);
        tryVerify(() => detailLabels().length > 0, 3000, "The card details finish their rendered layout");
        const view = details.contentItem;
        const visibleLabels = detailLabels();
        const site = visibleLabels.find(item => /^Co1(?:_\d+)?:?$/.test(item.text));
        verify(site, "The details popup renders the selected site label: " + JSON.stringify(visibleLabels.map(item => item.text)));
        const at = site.mapToItem(view, 0, site.height / 2);
        verify(visibleLabels.some(item => {
            const point = item.mapToItem(view, 0, item.height / 2);
            return point.x > at.x && Math.abs(point.y - at.y) < 1 && /[Mm][xyz]/.test(item.text);
        }), "The details popup renders the selected site's signed moment form in its row: " + JSON.stringify(visibleLabels.map(item => item.text)));
        const close = details.standardButton(Dialog.Close);
        verify(close && close.visible, "The card details popup exposes its standard Close button");
        press(close);
        tryVerify(() => !cardDetails() && !!popup(), 2000, "Closing details restores the underlying symmetry popup");
        compare(popup().selected.length, 0, "Opening and closing details does not select the card");
        mouseMove(card, point.x, point.y);
        tryVerify(() => pin.visible, 2000, "Returning to the card restores its hover controls");
        const walk = next => {
            const reached = new Set([withChildren]);
            for (const i of reached)
                for (const j of next(i))
                    reached.add(j);
            return reached;
        };
        const ancestors = walk(i => expected[i].parents);
        const descendants = walk(i => expected.map((node, j) => node.parents.includes(i) ? j : -1).filter(j => j >= 0));
        const lineage = [];
        for (const [i, node] of expected.entries()) {
            if (node.row === 1 && ancestors.has(i))
                lineage.push(greyParentBns + ">" + node.bns);
            for (const parent of node.parents) {
                if (ancestors.has(i) && ancestors.has(parent) || descendants.has(i) && descendants.has(parent))
                    lineage.push(expected[parent].bns + ">" + node.bns);
            }
        }
        const sources = [...nodes, greyParent];
        const edges = () => renderedEdges().map(edge => {
            const first = edge.corners[0], last = edge.corners[edge.corners.length - 1];
            const source = sources.find(node => Math.round(node.x + node.width / 2) === first.x && node.y + node.height === first.y);
            const target = nodes.find(node => node.x === last.x && Math.round(node.y + node.height / 2) === last.y);
            verify(source && target, "Every visible lineage edge joins the whole-pixel midpoint of two actual card edges");
            const sourceBns = source === greyParent ? greyParentBns : source.data_.bns;
            return sourceBns + ">" + target.data_.bns;
        }).sort();
        compare(edges(), lineage.sort(), "The hovered interior card shows exactly the independent ancestor and descendant edges");
        verify(pin.visible, "A hovered card exposes its pin");
        press(pin);
        mouseMove(levels, levels.width / 2, levels.height / 2);
        compare(edges(), lineage, "Moving the pointer keeps the pinned lineage");
        const net = pcontrol("magnetic.netMoment");
        choose(net, expected[withChildren].fm ? "Zero" : "Ferromagnetic");
        tryVerify(() => !card.visible && !pin.on, 2000, "A net filter that hides a pinned card also drops its pin");
        choose(net, "Any");

        press(card);
        compare(popup().selected.length, 1, "A click selects exactly the clicked card");
        compare(String(card.color), String(Style.Colors.themeAccent), "The selected card uses the app accent fill");
        mouseMove(levels, levels.width / 2, levels.height / 2);
        let selectedLook;
        tryVerify(() => {
            selectedLook = card.children.find(item => item.visible && item.opacity === 1 &&
                item.width === card.width && item.height === card.height &&
                String(item.color) === String(Style.Colors.themeAccent));
            return !!selectedLook;
        }, 2000, "The card finishes its transition to the full accent look");
        const selectedLabels = Render.texts(selectedLook);
        compare(selectedLabels.map(item => item.text), labels.map(item => item.text), "The selected accent fill retains all three card labels");
        const explainsIrrep = /^(needs|inside) /.test(labels[2].text);
        const whiteLabels = selectedLabels.slice(0, explainsIrrep ? 2 : 3);
        verify(whiteLabels.every(item => [item.color.r, item.color.g, item.color.b, item.color.a].every(channel => channel === 1)),
            "The selected look draws the symbol, identity and any admitted irrep in opaque white");
        if (explainsIrrep)
            compare(String(selectedLabels[2].color), String(Style.Colors.themeForegroundDisabled), "The reason a group is outside an irrep stays grey on selection");
        verify(footer.enabled && footer.text === "Add", "A single selected card enables the unnumbered Add button");
        compare(footerOffset(), initialFooterOffset, "Changing levels and selecting a card keeps the footer anchored below the scrolling content");
        press(card);
        compare(popup().selected.length, 0, "Clicking the selected card again clears it");
        const visibleList = () => {
            const button = pcontrol("magnetic.listView");
            if (!button.checked)
                press(button);
            let list;
            tryVerify(() => {
                list = findChild(popup().contentItem, "magnetic.list");
                return list && list.visible && list.width > 0 && list.height > 0;
            }, 2000, "Switching to List exposes the current group table");
            verify(waitForPolish(list), "The visible group table finishes its layout");
            return list;
        };
        const initialList = visibleList();
        compare(initialList.count, expected.length, "The list retains every class shown by the expanded graph");
        verify(/Co1/.test(Ui.text(popup().contentItem)), "The list has per-site moment columns");
        for (const [label, predicate] of [["Ferromagnetic", node => node.fm], ["Zero", node => !node.fm], ["Any", () => true]]) {
            choose(net, label);
            const filtered = expected.filter(predicate).map(node => node.bns).sort();
            const list = visibleList();
            compare(list.count, filtered.length, "List uses the independent class count for " + label);
            press(pcontrol("magnetic.graphView"));
            compare(shownNodes().map(item => item.data_.bns).sort(), filtered, "Graph uses the same independently classified identities for " + label);
        }
        Ui.scrollIntoView(card);
        const finalPoint = Ui.clickPoint(card);
        verify(finalPoint, "The interior card is still reachable after the view switches");
        mouseMove(card, finalPoint.x, finalPoint.y);
        tryVerify(() => pin.visible, 2000, "The real pointer restores the card pin");
        press(pin);
        tryVerify(() => pin.on, 2000, "The card is pinned before pressing Escape");
        keyClick(Qt.Key_Escape);
        tryVerify(() => !!popup() && !pin.on, 2000, "Escape unpins the lineage while leaving the popup open");
        const wideCard = card.width;
        const initialWindow = app.width;
        const initialDialog = popup().width;
        try {
            app.width = 920;
            tryVerify(() => popup().width < initialDialog, 2000,
                "The actual magnetic dialog narrows with the window");
            verify(waitForPolish(app), "The narrower graph completes its layout");
            fuzzyCompare(card.width, wideCard, 1, "Narrowing the magnetic dialog retains the group card width");
        } finally {
            app.width = initialWindow;
        }
    }
    function test_half_graph() {
        graph("half", "1/2,0,0");
    }
    function test_third_graph() {
        graph("third", "1/3,0,0");
    }
    function selectTwo() {
        wave("1/2,0,0");
        const nodes = shownNodes().filter(item => item.opacity > .9);
        verify(nodes.length >= 2, "The synthetic parent offers multiple selectable candidates");
        press(nodes[0]);
        press(nodes[1]);
        choose(pcontrol("magnetic.startMoments"), "Zero");
        compare(pcontrol("magnetic.add").text, "Add 2 structures", "The Add button shows the number when two cards are selected");
    }
    function test_add_links_and_undo() {
        openPopup();
        const before = snapshot();
        const originalBank = Probe.rows(Session.project.experiments).find(row => row.name === "first").experiment;
        const originalProfile = originalBank.measCalcPoints().calc.slice();
        const originalWeight = Probe.rows(originalBank.linkedStructures).find(row => row.structureId === "parent").weightFraction.value;
        verify(originalProfile.length > 0, "The nuclear control has a calculated profile before Add");
        selectTwo();
        press(pcontrol("magnetic.add"));
        tryVerify(() => !popup(), 1000, "Successful Add closes the popup: " + (popup()?.refusal ?? ""));
        tryCompare(Session.project, "calculating", false, 3000, "Added candidates publish their live calculations");
        const structures = Probe.rows(Session.project.structures);
        compare(structures.length, 4, "Two children are added beside the parent and unrelated phase");
        const children = structures.filter(row => row.name.startsWith("parent_"));
        compare(children.length, 2, "Each selected candidate receives its parent and BNS based name");
        for (const bank of Probe.rows(Session.project.experiments)) {
            const links = Probe.rows(bank.experiment.linkedStructures);
            compare(links.length, 4, "Every existing parent link gains both candidates");
            compare(links.find(row => row.structureId === "parent").enabled, false, "The parent remains linked and disabled");
            compare(links.find(row => row.structureId === "unrelated").enabled, true, "An unrelated enabled phase stays enabled");
            const added = links.filter(row => row.structureId.startsWith("parent_"));
            compare(added.filter(row => row.enabled).length, 1, "Only the first added candidate is enabled in each linked bank");
            for (const row of added)
                compare(row.scale.value, bank.name === "first" ? .9 : 2.1, "Each two-cell candidate uses the independently required S divided by four");
            const textures = Probe.rows(bank.experiment.preferredOrientation).filter(row => row.structureId.startsWith("parent_"));
            compare(textures.length, 2, "Both added candidates retain their texture rows");
            for (const row of textures) {
                compare([row.indexH, row.indexK, row.indexL].join(","), "2,1,0", "The child texture axis is D transpose times the parent axis");
                compare(row.marchR.value, .7, "The child's texture value is inherited");
                compare(row.marchR.free, true, "The carried March parameter retains the stored parent free flag for " + row.structureId);
            }
        }
        const changedBank = Probe.rows(Session.project.experiments).find(row => row.name === "first").experiment;
        const active = Probe.rows(changedBank.linkedStructures).find(row => row.enabled && row.structureId.startsWith("parent_"));
        compareProfile(changedBank.measCalcPoints().calc, originalProfile);
        verify(Math.abs(active.weightFraction.value - originalWeight) < 1e-10, "S divided by N squared also preserves the parent weight fraction");
        for (const child of children)
            for (const row of Probe.rows(child.structure.atomSiteMoments))
                for (const axis of ["mx", "my", "mz"])
                    compare(row[axis].value, 0, "Moments Off writes zero to every added child component");
        Ui.click(test, Probe, app, "appBar.button.undo");
        tryCompare(Session.project, "calculating", false, 3000, "Undo restores the live project calculation");
        compare(snapshot(), before, "Undo restores all saved structures, links, texture rows and prior history");
    }
    function test_add_unlinked() {
        openPopup("unlinked");
        selectTwo();
        press(pcontrol("magnetic.add"));
        tryVerify(() => !popup(), 1000, "An unlinked parent can add candidates");
        compare(Probe.rows(Session.project.experiments).length, 0, "Add invents no experiment or link for an unlinked parent");
    }
    function test_texture_overflow_is_atomic() {
        openPopup("overflow");
        const before = snapshot();
        selectTwo();
        press(pcontrol("magnetic.add"));
        verify(!!popup(), "An invalid mapped texture axis keeps the popup open");
        verify(/1002/.test(Ui.text(popup().contentItem)) && /1000/.test(Ui.text(popup().contentItem)), "The refusal names the mapped texture axis and its bound");
        compare(snapshot(), before, "A failed candidate batch changes neither the project nor Undo history");
    }
    // MAGNDATA 2.42 lists these arms in this order in the I-centred parent.
    readonly property var laWaves: ["1/2,1/2,0", "1/2,-1/2,0"]

    function openLaModeParent() {
        // The narrow Fe model uses a linked neutron pattern so Analysis exposes a Free control.
        openInput("note-longitudinal", true, directory => {
            // The orthogonal a+b,-a+b,c child has basal lengths sqrt(2) times the parent's.
            const cif = `data_parent
_edi.schema_version 3
_space_group.name_h_m 'I 4/m m m'
_cell.length_a ${5.47264 / Math.sqrt(2)}
_cell.length_b ${5.47264 / Math.sqrt(2)}
_cell.length_c 12.70782
_cell.angle_alpha 90
_cell.angle_beta 90
_cell.angle_gamma 90
loop_
_atom_site.id
_atom_site.type_symbol
_atom_site.wyckoff_letter
_atom_site.fract_x
_atom_site.fract_y
_atom_site.fract_z
_atom_site.occupancy
_atom_site.adp_iso
_atom_site.adp_type
Fe1 Fe a 0 0 0 1 .3 Biso
`;

            verify(SettingsProof.write(directory, "structures/parent.edi", cif), "The copied project receives the independently specified tetragonal parent");
        });
        const parent = Session.project.structureAt(Session.project.structureIndex("parent"));
        compare(Probe.rows(parent.propagationVectors).map(row => row.vector), [], "The Crystal parent starts without propagation vectors of its own");
    }

    function launchMagneticAnalysis(route, parentName = "parent", available = true) {
        const index = Session.project.structureIndex(parentName);
        verify(index >= 0, "The project has the named Crystal row for analysis: " + parentName);
        if (route === "tools") {
            Ui.click(test, Probe, app, "sideBar.tab.tools");
            Ui.expandGroup(test, Probe, app, "group.magnetic_analysis");
            const action = findChild(Ui.page(app), "spaceGroup.magneticAnalysis");
            verify(action && action.visible, "The Structure Tools analysis control is rendered");
            compare(action.enabled, available, "Tools requires a geometrically matching Crystal parent");
            if (!available) {
                verify(!popup(), "A false Crystal parent cannot open magnetic analysis from Tools");
                return;
            }
            press(action);
        } else {
            Ui.click(test, Probe, app, "sideBar.tab.basic");
            const table = findChild(Ui.page(app), "structures.list");
            table.positionViewAtIndex(index, ListView.Contain);
            table.forceLayout();
            const parent = table.itemAtIndex(index);
            const kind = findChild(parent, "structures.kind." + index);
            verify(kind, "The declared Crystal parent's structure-kind chooser is rendered");
            choose(kind, "Magnetic");
        }
        tryVerify(() => !!popup(), 3000, "The desktop launch opens analysis over the Structure page");
        compare(popup().structureIndex, index, "The analysis uses the intended Crystal row");
    }

    readonly property string parentFiles: "tests/fixtures/magnetic_k_set/published_same_star/"

    function openFileParent(first, name = "parent") {
        openInput("unlinked", true, directory => {
            const parent = SettingsProof.repoText(parentFiles + first);
            verify(SettingsProof.write(directory, "structures/parent.edi", parent.replace(/^data_[^\n]+/, "data_" + name)), "The copied project receives the complete independently specified Crystal parent");
        });
        const parent = Session.project.structureAt(Session.project.structureIndex(name));
        verify(parent && !parent.magnetic, "The project opens a Crystal row with the requested identity");
        compare(Probe.rows(parent.propagationVectors).map(row => row.vector), [], "The Crystal parent starts without stored propagation vectors");
    }

    function reportStructureBlock(text, name) {
        const lines = text.split("\n");
        let textField = false;
        let start = -1;
        for (let i = 0; i < lines.length; ++i) {
            if (lines[i].startsWith(";"))
                textField = !textField;
            if (textField)
                continue;
            const header = /^data_(\S+)/.exec(lines[i]);
            if (!header)
                continue;
            if (start >= 0)
                return lines.slice(start, i).join("\n") + "\n";
            if (header[1] === name)
                start = i;
        }
        verify(start >= 0, "The unmodified report contains the named structure block");
        return lines.slice(start).join("\n");
    }

    function showParentStructurePage() {
        tryVerify(() => app.pagesWanted > 0 && app.pagesBuilt === app.pagesWanted, 10000, "The reopened project's workflow tabs are ready");
        if (!Ui.control(Probe, app, "appBar.tab.structure")?.checked)
            Ui.click(test, Probe, app, "appBar.tab.structure", true);
        tryVerify(() => Ui.control(Probe, app, "appBar.tab.structure")?.checked, 5000, "The Structure tab is current before launching magnetic analysis");
    }

    function loadMagneticChild(input, expectedWaves) {
        const refusal = markingSpy.createObject(test, {
            target: Session.project,
            signalName: "refused"
        });
        const loaded = Session.project.loadStructure(input);
        const explanation = refusal.signalArguments.map(args => args[0]).join("; ");
        refusal.destroy();
        verify(loaded, "The app loads the magnetic child. " + explanation);
        const child = Session.project.currentStructure;
        verify(child && child.magnetic, "The loaded magnetic child becomes current");
        compare(Probe.rows(child.propagationVectors).map(row => row.vector), expectedWaves, "The loaded magnetic child keeps its written propagation order");
        return Session.project.currentStructureIndex;
    }

    function comparePopupMembers(waves) {
        compare(popup().members, waves, "The analysis has the expected ordered propagation vectors");
        const primary = pcontrol("magnetic.k");
        const initialLabel = primary.displayText;
        const coordinate = "(" + waves[0] + ")";
        const fieldsRow = pcontrol("magnetic.kFields");
        if (fieldsRow.visible) {
            const components = ["k₁", "k₂", "k₃"].map(name => Render.descendants(fieldsRow).find(item => item.placeholderText === name));
            verify(components.every(Ui.rendered), "All three custom k component fields are rendered");
            compare(components.map(item => item.text.trim()).join(","), waves[0], "The custom fields display the first arm in reciprocal-basis order");
        }
        if (waves.length > 1)
            verify(pcontrol("magnetic.kChip.1").displayText.replace(/\s/g, "").includes(waves[1]), "The second expected arm appears in its own k selector");
        tryVerify(() => !popup().busy, 15000, "The parent graph settles before the popup closes");
        verify(primary.displayText.replace(/\s/g, "").includes(coordinate), "The settled primary selector displays the first arm: " + primary.displayText);
        verify(initialLabel.replace(/\s/g, "").includes(coordinate), "The primary selector displays the first arm as soon as the analysis opens: " + initialLabel);
    }

    function test_magcif_child_analysis_data() {
        return [
            {
                tag: "tools",
                route: "tools",
                parent: "2.42_LaSrFeO4_parent.cif",
                child: "2.42_LaSrFeO4.mcif",
                waves: laWaves
            },
            {
                tag: "structure_kind",
                route: "structure_kind",
                parent: "2.42_LaSrFeO4_parent.cif",
                child: "2.42_LaSrFeO4.mcif",
                waves: laWaves
            },
            {
                tag: "honio3_tools",
                route: "tools",
                parent: "parents/honio3-parent.cif",
                child: "parents/honio3.mcif",
                waves: ["1/2,0,1/2", "0,0,0"]
            },
            {
                tag: "honio3_structure_kind",
                route: "structure_kind",
                parent: "parents/honio3-parent.cif",
                child: "parents/honio3.mcif",
                waves: ["1/2,0,1/2", "0,0,0"]
            }
        ];
    }

    function test_magcif_child_analysis(data) {
        openFileParent(data.parent);
        loadMagneticChild(Probe.repoUrl(parentFiles + data.child), data.waves);
        launchMagneticAnalysis(data.route);
        comparePopupMembers(data.waves);
    }

    function test_magnetic_parent_identity_data() {
        const cases = [];
        for (const route of ["tools", "structure_kind"])
            for (const scenario of ["false_only", "with_decoy", "different_orders"])
                cases.push({
                    tag: scenario + "_" + route,
                    route,
                    scenario
                });
        return cases;
    }

    function test_magnetic_parent_identity(data) {
        const input = Probe.repoUrl(parentFiles + "2.42_LaSrFeO4.mcif");
        if (data.scenario === "false_only") {
            openFileParent("parents/lasr-decoy.cif", "decoy");
            loadMagneticChild(input, laWaves);
            launchMagneticAnalysis(data.route, "decoy", false);
            if (data.route === "structure_kind")
                comparePopupMembers(["0,0,0"]);
            return;
        }

        if (data.scenario === "with_decoy") {
            openFileParent("parents/lasr-decoy.cif", "decoy");
            verify(Session.project.loadStructure(Probe.repoUrl(parentFiles + "2.42_LaSrFeO4_parent.cif")), "The same-metric decoy precedes the independently matched Crystal parent");
            const parent = Session.project.structureIndex("lasr_parent");
            const decoy = Session.project.structureIndex("decoy");
            verify(decoy >= 0 && parent > decoy, "The imported Crystal row follows the geometrically different decoy");
            const child = loadMagneticChild(input, laWaves);
            launchMagneticAnalysis(data.route, "lasr_parent");
            comparePopupMembers(laWaves);
            if (data.route === "structure_kind") {
                popup().close();
                tryVerify(() => !popup(), 2000, "The true parent's popup closes before trying the decoy row");
                Session.project.currentStructureIndex = child;
                launchMagneticAnalysis(data.route, "decoy");
                comparePopupMembers(["0,0,0"]);
            }
            return;
        }

        openFileParent("2.42_LaSrFeO4_parent.cif");
        const nativeChild = loadMagneticChild(input, laWaves);
        const text = SettingsProof.repoText(parentFiles + "2.42_LaSrFeO4.mcif");
        const rows = /(^k1 \[1\/2 1\/2 0\])\n(^k2 \[1\/2 -1\/2 0\])/m;
        verify(rows.test(text), "The published block contains the two independent rows to reorder");
        const reversed = text.replace(/^data_[^\n]+/m, "data_lasr_reverse").replace(rows, "$2\n$1");
        const directory = Session.projectDirectoryUrl(Session.projectLocation);
        const name = "reversed-child.mcif";
        verify(SettingsProof.write(directory, name, reversed), "The private second child changes only the block name and the row order");
        const reverseWaves = laWaves.slice().reverse();
        const reverseChild = loadMagneticChild(Qt.resolvedUrl(directory.toString() + "/" + name), reverseWaves);
        for (const [index, order] of [[reverseChild, reverseWaves], [nativeChild, laWaves]]) {
            Session.project.currentStructureIndex = index;
            launchMagneticAnalysis(data.route);
            comparePopupMembers(order);
            popup().close();
            tryVerify(() => !popup(), 2000, "The selection closes before analysing the other child");
        }
        Session.project.currentStructureIndex = Session.project.structureIndex("parent");
        launchMagneticAnalysis(data.route);
        comparePopupMembers(["0,0,0"]);
    }

    function test_positional_parent_handoff_data() {
        const cases = [];
        for (const route of ["tools", "structure_kind"])
            for (const [file, coordinate] of [["positional_start.edi", .252], ["positional_fitted.edi", .2500001], ["positional_fitted.mcif", .2500001]])
                cases.push({
                    tag: file.replace(".", "_") + "_" + route,
                    route,
                    file,
                    coordinate
                });
        return cases;
    }

    function test_positional_parent_handoff(data) {
        const parentFile = data.file.endsWith(".mcif") ? "positional_cif_parent.edi" : "positional_parent.edi";
        openFileParent("parents/" + parentFile);
        verify(Session.project.loadStructure(Probe.repoUrl(parentFiles + "parents/positional_wrong.edi")), "The equal-metric special-position decoy opens beside the original general-position parent");
        const ordered = ["1/2,0,0"];
        const child = loadMagneticChild(Probe.repoUrl(parentFiles + "parents/" + data.file), ordered);
        const loaded = Session.project.currentStructure;
        const site = Probe.rows(loaded.atomSites)[0];
        fuzzyCompare(site.fractX.value, data.coordinate, 1e-8, "The file preserves the independently specified type-IV fit coordinate");
        launchMagneticAnalysis("structure_kind", "positional_wrong");
        comparePopupMembers(["0,0,0"]);
        const wrong = popup();
        wrong.close();
        tryVerify(() => !wrong || !wrong.visible, 3000, "The refused parent control closes before confirming the real Crystal");
        Session.project.currentStructureIndex = child;
        const unchanged = data.coordinate === .252;
        const parentIndex = Session.project.structureIndex("parent");
        const matching = Session.project.magneticAnalysisInput(child);
        compare(matching.parent, unchanged ? parentIndex : -1, "The unrecorded import uses only the exact metric and occupied images");
        compare(matching.parentChoices, [], "An unrecorded displaced child supplies no speculative parent choices");
        if (!unchanged)
            compare(Session.project.confirmedMagneticAnalysisInput(child, parentIndex).parent, -1, "Direct confirmation cannot bypass the strict unrecorded match");
        launchMagneticAnalysis(data.route, "parent", data.route !== "tools" || unchanged);
        if (unchanged || data.route === "structure_kind")
            comparePopupMembers(unchanged ? ordered : ["0,0,0"]);
    }

    function recordedParentText(name, iron1, iron2, oxygen) {
        return `data_${name}
_edi.schema_version 3
_cell.length_a 4
_cell.length_b 5
_cell.length_c 6
_cell.angle_alpha 90
_cell.angle_beta 90
_cell.angle_gamma 90
_space_group.name_h_m 'P 1'
loop_
_atom_site.id
_atom_site.type_symbol
_atom_site.wyckoff_letter
_atom_site.fract_x
_atom_site.fract_y
_atom_site.fract_z
_atom_site.occupancy
_atom_site.adp_iso
_atom_site.adp_type
Fe1 Fe a ${iron1} 1 .2 Biso
Fe2 Fe a ${iron2} 1 .2 Biso
O1 O a ${oxygen} 1 .2 Biso
`;
    }

    function test_stored_parent_geometry_data() {
        const cases = [];
        for (const route of ["tools", "structure_kind"])
            for (const cif of [false, true])
                cases.push({
                    tag: route + (cif ? "_magcif" : "_native"),
                    route,
                    cif
                });
        return cases;
    }

    function test_stored_parent_geometry(data) {
        const original = recordedParentText("parent", ".11 .23 .31", ".41 .37 .53", ".19 .43 .61");
        const decoys = {
            held_axis: recordedParentText("held_axis", ".11 .33 .31", ".41 .37 .53", ".19 .43 .61"),
            moved_origin: recordedParentText("moved_origin", ".11 .23 .48", ".41 .37 .70", ".19 .43 .78"),
            crossed_sites: recordedParentText("crossed_sites", ".11 .37 .53", ".41 .23 .31", ".19 .43 .61")
        };
        function prepare(directory) {
            verify(SettingsProof.write(directory, "structures/parent.edi", original), "The P1 parent keeps two distinct general iron sites and one fixed oxygen site");
        }
        openPopup("unlinked", prepare);
        wave("1/2,0,0");
        const dialog = popup();
        const graph = dialog.found;
        const node = graph.nodes.findIndex(row => row.bns === "1.3" && row.momentAllowed);
        verify(node >= 0, "The half-cell anti-translation gives the independently specified type-IV child");
        verify(Session.project.addMagneticCandidates(graph.graphId, [node], true, true), "Production Add supplies the generated child and its original parent identity");
        const generated = Session.project.currentStructure;
        const generatedName = generated.name;
        const generatedIndex = Session.project.currentStructureIndex;
        const originalParent = Session.project.structureIndex("parent");
        compare(Session.project.magneticAnalysisInput(generatedIndex).parent, originalParent, "The original generated child resolves strictly to its parent");
        compare(Session.project.confirmedMagneticAnalysisInput(generatedIndex, originalParent).parent, originalParent, "Explicit validation accepts the recorded parent before the child changes");
        const firstIron = Probe.rows(generated.atomSites).find(row => /^Fe1(_1)?$/.test(row.label));
        verify(firstIron, "The generated child exposes the first parent iron representative");
        fuzzyCompare(firstIron.fractX.value, .055, 1e-8, "The written two-cell transform halves the parent's x");
        const firstIronName = firstIron.label;
        firstIron.fractX.value = .061;
        tryVerify(() => Math.abs(firstIron.fractX.value - .061) < 1e-8, 5000, "The public atom editor changes the child coordinate before saving");
        fuzzyCompare(firstIron.fractY.value, .23, 1e-8, "The direct edit leaves the independently known y held");
        const fittedText = generated.text.text;
        Session.closeProject();
        openInput("unlinked", false, directory => {
            prepare(directory);
            verify(SettingsProof.write(directory, "fitted-child.edi", fittedText), "The child edit is saved through the real native writer with its original parent record");
        });
        let directory = Session.projectDirectoryUrl(Session.projectLocation);
        const childPath = Qt.resolvedUrl(directory.toString() + "/fitted-child.edi");
        const ordered = ["1/2,0,0"];
        let child = loadMagneticChild(childPath, ordered);
        if (data.cif) {
            const report = Session.project.report;
            report.writesHtml = false;
            report.writesPdf = false;
            report.writesCif = true;
            report.prepareSave();
            report.saveReport("");
            const saved = report.savedReports.find(row => row.format === "cif");
            verify(saved, "The edited generated child is exported by the application's CIF writer");
            const text = SettingsProof.text(directory, "reports/" + saved.name);
            const cif = reportStructureBlock(text, generatedName);
            Session.closeProject();
            openInput("unlinked", false, root => {
                prepare(root);
                verify(SettingsProof.write(root, "fitted-child.mcif", cif), "The report's unchanged child block is the magCIF input");
            });
            directory = Session.projectDirectoryUrl(Session.projectLocation);
            child = loadMagneticChild(Qt.resolvedUrl(directory.toString() + "/fitted-child.mcif"), ordered);
        }
        const loaded = Session.project.structureAt(child);
        const fittedIron = Probe.rows(loaded.atomSites).find(row => row.label === firstIronName);
        verify(fittedIron, "The reopened child retains the same iron representative");
        fuzzyCompare(fittedIron.fractX.value, .061, 1e-8, "Reopen retains the fitted free x");
        fuzzyCompare(fittedIron.fractY.value, .23, 1e-8, "Reopen holds the independently set y");
        for (const name of Object.keys(decoys)) {
            const file = "/" + name + ".edi";
            verify(SettingsProof.write(directory, name + ".edi", decoys[name]), "The decoy keeps the same metric and element set");
            verify(Session.project.loadStructure(Qt.resolvedUrl(directory.toString() + file)), "The alternate Crystal row loads beside the original");
        }
        Session.project.currentStructureIndex = child;
        const parentIndex = Session.project.structureIndex("parent");
        const input = Session.project.magneticAnalysisInput(child);
        compare(input.parent, parentIndex, "The stored record selects the original Crystal even after the child moves");
        compare(Session.project.confirmedMagneticAnalysisInput(child, parentIndex).parent, parentIndex, "Explicit validation accepts the recorded parent after the moved child reopens");
        const falseConfirmations = Object.keys(decoys).filter(name => Session.project.confirmedMagneticAnalysisInput(child, Session.project.structureIndex(name)).parent >= 0);
        compare(falseConfirmations, [], "A held-axis change, wrong origin or exchange of repeated sites cannot confirm the original child");
        compare(input.parentChoices, [], "One matching recorded parent opens without a chooser");
        showParentStructurePage();
        launchMagneticAnalysis(data.route, "parent");
        comparePopupMembers(ordered);
    }

    function test_stored_parent_cif_precision_data() {
        const rows = [];
        for (const route of ["tools", "structure_kind"])
            for (const cif of [false, true])
                for (const uncertainty of [false, true])
                    rows.push({
                        tag: route + (cif ? "_magcif" : "_native") + (uncertainty ? "_uncertain" : "_fixed"),
                        route,
                        cif,
                        uncertainty
                    });
        return rows;
    }

    function test_stored_parent_cif_precision(data) {
        exerciseReportedParent(data);
    }

    function recordedParentFileCases(kind) {
        const cases = [];
        for (const route of ["tools", "structure_kind"])
            for (const cif of [false, true])
                cases.push({
                    tag: route + (cif ? "_magcif" : "_native"),
                    route,
                    cif,
                    ionic: kind === "ion",
                    numericParent: kind === "numeric"
                });
        return cases;
    }

    function test_recorded_ionic_parent_data() {
        return recordedParentFileCases("ion");
    }

    function test_recorded_ionic_parent(data) {
        exerciseReportedParent(data);
    }

    function test_recorded_numeric_parent_data() {
        return recordedParentFileCases("numeric");
    }

    function test_recorded_numeric_parent(data) {
        exerciseReportedParent(data);
    }

    function exerciseReportedParent(data) {
        const parentX = 0.188123456;
        const occupancy = 0.812345678;
        const a = 4.123456789;
        const written = (value, u) => String(value) + (data.uncertainty ? "(" + u + ")" : "");
        let original = recordedParentText("parent", written(parentX, 37) + " .23 .31", ".41 .37 .53", ".19 .43 .61").replace("_cell.length_a 4", "_cell.length_a " + written(a, 37)).replace(" .23 .31 1 .2 Biso", " .23 .31 " + written(occupancy, 37) + " .2 Biso");
        if (data.ionic)
            original = original.replace("Fe1 Fe a ", "Fe1 Fe3+ a ");
        const ironType = structure => Probe.rows(structure.atomSites).find(row => row.label === "Fe1")?.typeSymbol;
        const values = structure => {
            const iron = Probe.rows(structure.atomSites).find(row => row.label === "Fe1");
            verify(iron, "The parent keeps the independently specified Fe1 site");
            return [iron.fractX.value, iron.occupancy.value, structure.cell.lengthA.value];
        };
        const distance = actual => Math.max(...actual.map((value, i) => Math.abs(value - [parentX, occupancy, a][i])));
        openPopup("unlinked", directory => {
            verify(SettingsProof.write(directory, "structures/parent.edi", original), "The original Crystal records three independent high-precision values");
        });
        verify(distance(values(Session.project.currentStructure)) <= 1e-9, "The original Crystal starts with the authored values");
        if (data.ionic)
            compare(ironType(Session.project.currentStructure), "Fe3+", "The source Crystal carries the native ionic scattering type");
        wave("1/2,0,0");
        const graph = popup().found;
        const candidate = graph.nodes.findIndex(row => row.bns === "1.3" && row.momentAllowed);
        verify(candidate >= 0, "A purely translated P1 parent gives the signed half-period group");
        verify(Session.project.addMagneticCandidates(graph.graphId, [candidate], true, true), "The child and its parent record come from the actual Add action");
        const generated = Session.project.currentStructure;
        const generatedIndex = Session.project.currentStructureIndex;
        const originalParent = Session.project.structureIndex("parent");
        compare(Session.project.magneticAnalysisInput(generatedIndex).parent, originalParent, "The exact original parent matches the newly recorded child");
        const nativeChild = generated.text.text;
        const report = Session.project.report;
        const directory = Session.projectDirectoryUrl(Session.projectLocation);
        report.writesHtml = false;
        report.writesPdf = false;
        report.writesCif = true;
        report.prepareSave();
        report.saveReport("");
        const saved = report.savedReports.find(row => row.format === "cif");
        verify(saved, "The application exports the parent and child in the same actual report");
        const text = SettingsProof.text(directory, "reports/" + saved.name);
        const parentCif = reportStructureBlock(text, "parent");
        let childText = data.cif ? reportStructureBlock(text, generated.name) : nativeChild;
        if (data.numericParent) {
            const parentName = /^_parent_space_group\.name_H-M_alt[ \t]+[^\n]+\n/im;
            verify(parentName.test(childText), "The valid original file supplies the outer parent H–M tag");
            childText = childText.replace(parentName, "");
        }
        const childName = data.cif ? "recorded.mcif" : "recorded.edi";

        Session.closeProject();
        openInput("unlinked", false, root => {
            verify(SettingsProof.remove(root, "structures/parent.edi"), "No old native parent can mask the CIF import");
            verify(SettingsProof.write(root, "parent.cif", parentCif), "The input is the unchanged Crystal block of the actual report");
            verify(SettingsProof.write(root, childName, childText), "The second input is the actual saved native or report child");
        });
        const root = Session.projectDirectoryUrl(Session.projectLocation).toString();
        verify(Session.project.loadStructure(Qt.resolvedUrl(root + "/parent.cif")), "The real Crystal CIF loader accepts the reported parent");
        const parentIndex = Session.project.structureIndex("parent");
        const actual = values(Session.project.structureAt(parentIndex));
        const actualType = ironType(Session.project.structureAt(parentIndex));
        const ordered = ["1/2,0,0"];
        const child = loadMagneticChild(Qt.resolvedUrl(root + "/" + childName), ordered);
        const implicit = Session.project.magneticAnalysisInput(child).parent;
        const explicit = Session.project.confirmedMagneticAnalysisInput(child, parentIndex).parent;
        const decoys = {
            wrong_coordinate: original.replace(written(parentX, 37), "0.288123456"),
            wrong_occupancy: original.replace(written(occupancy, 37), "0.912345678"),
            wrong_group: original.replace("'P 1'", "'P -1'").replace(/^(Fe\d|O1)( \w+) a /gm, "$1$2 i ")
        };
        if (data.ionic) {
            decoys.neutral_iron = original.replace("Fe1 Fe3+ a ", "Fe1 Fe a ");
            decoys.cobalt = original.replace("Fe1 Fe3+ a ", "Fe1 Co3+ a ");
        }
        for (const [name, candidateText] of Object.entries(decoys)) {
            const file = name + ".edi";
            verify(SettingsProof.write(Qt.resolvedUrl(root), file, candidateText.replace("data_parent", "data_" + name)), "The alternate parent differs in only one tested property");
            verify(Session.project.loadStructure(Qt.resolvedUrl(root + "/" + file)), "The well-formed alternate Crystal loads as a distinct row");
            const candidateIndex = Session.project.structureIndex(name);
            compare(Session.project.confirmedMagneticAnalysisInput(child, candidateIndex).parent, -1, "The exact record excludes " + name);
        }
        Session.project.currentStructureIndex = child;
        if (data.ionic)
            compare(actualType, "Fe3+", "Loading the actual report preserves the ionic type in the matching Crystal");
        verify(distance(actual) <= 1e-9 && implicit === parentIndex && explicit === parentIndex, "The CIF report and import preserve the parent coordinate, occupancy and metric for both matching doors. " + JSON.stringify({
            values: actual,
            discovered: implicit,
            confirmed: explicit
        }));
        showParentStructurePage();
        launchMagneticAnalysis(data.route, "parent");
        comparePopupMembers(ordered);
    }

    function test_malformed_parent_load_data() {
        return [
            {
                tag: "native",
                cif: false
            },
            {
                tag: "magcif",
                cif: true
            }
        ];
    }

    function test_malformed_parent_load(data) {
        openPopup("unlinked");
        wave("1/2,0,0");
        const graph = popup().found;
        const candidate = graph.nodes.findIndex(row => row.bns === "1.3" && row.momentAllowed);
        verify(candidate >= 0, "The sourced child comes from the signed half-period P1 group");
        verify(Session.project.addMagneticCandidates(graph.graphId, [candidate], true, true), "Add supplies a legitimate record and child");
        const generated = Session.project.currentStructure;
        const childName = generated.name;
        let source = generated.text.text;
        if (data.cif) {
            const report = Session.project.report;
            const directory = Session.projectDirectoryUrl(Session.projectLocation);
            report.writesHtml = false;
            report.writesPdf = false;
            report.writesCif = true;
            report.prepareSave();
            report.saveReport("");
            const saved = report.savedReports.find(row => row.format === "cif");
            verify(saved, "The actual report supplies the magCIF load control");
            source = reportStructureBlock(SettingsProof.text(directory, "reports/" + saved.name), generated.name);
        }
        const embedded = "\ndata_parent_identity\n";
        verify(source.includes(embedded), "The valid input contains the actual parent record");
        const malformed = source.replace(embedded, "\ndata_surplus\n_edi.schema_version 3" + embedded);
        const file = data.cif ? "recorded.mcif" : "recorded.edi";

        Session.closeProject();
        openInput("unlinked", false, directory => {
            verify(SettingsProof.write(directory, file, malformed), "The malformed inner document has two blocks and leaves the outer grammar intact");
        });
        const malformedDirectory = Session.projectDirectoryUrl(Session.projectLocation);
        const before = Session.project.currentStructure.name;
        const refusedDirectly = !Session.project.loadStructure(Qt.resolvedUrl(malformedDirectory.toString() + "/" + file));
        const retained = Session.project.currentStructure.name === before;
        Session.closeProject();
        openInput("unlinked", false, directory => {
            verify(SettingsProof.write(directory, file, source), "A fresh direct load uses the untouched sibling control");
        });
        const repairedDirectory = Session.projectDirectoryUrl(Session.projectLocation);
        loadMagneticChild(Qt.resolvedUrl(repairedDirectory.toString() + "/" + file), ["1/2,0,0"]);

        Session.closeProject();
        const template = Qt.resolvedUrl("../../fixtures/magnetic_type_iv/gui/unlinked");
        const invalidRoot = SettingsProof.copyProject(template);
        const validRoot = SettingsProof.copyProject(template);
        verify(SettingsProof.write(invalidRoot, "structures/recorded.edi", malformed), "Construction Open reads the malformed present content");
        verify(SettingsProof.write(validRoot, "structures/recorded.edi", source), "Construction Open also has a byte-matched valid control");
        const invalidOpened = Session.openProject(invalidRoot);
        const invalidPublished = invalidOpened && Session.project.structureIndex(childName) >= 0;
        Session.closeProject();
        verify(Session.openProject(validRoot), "Construction Open admits the real recorded child");
        verify(Session.project.structureIndex(childName) >= 0, "The valid construction project publishes the original child");
        compare([refusedDirectly, retained, invalidPublished], [true, true, false], "Both app file readers refuse the malformed record before publishing any child");
    }

    function test_recorded_origin_open_data() {
        return [
            {
                tag: "native",
                extension: "edi"
            },
            {
                tag: "magcif",
                extension: "mcif"
            }
        ];
    }

    function test_recorded_origin_open(data) {
        const fixture = SettingsProof.repoText("tests/fixtures/magnetic_pnma/recorded_alternate_origin." + data.extension);
        const claim = '_parent_space_group.transform_Pp_abc "a,b,c;1/4,1/4,1/4"';
        verify(fixture.includes(claim), "The alternate-origin input explicitly declares the correct quarter origin shift");
        const wrong = fixture.replace(claim, '_parent_space_group.transform_Pp_abc "a,b,c;0,0,0"');
        const goodFile = "good." + data.extension;
        const badFile = "bad." + data.extension;
        openInput("unlinked", false, directory => {
            verify(SettingsProof.write(directory, goodFile, fixture), "The actual app loader receives the correct setting");
            verify(SettingsProof.write(directory, badFile, wrong), "The conflicting file differs only in the explicit setting item");
        });
        const folder = Session.projectDirectoryUrl(Session.projectLocation);
        const initial = Session.project.currentStructure.name;
        const refusedDirectly = !Session.project.loadStructure(Qt.resolvedUrl(folder + "/" + badFile));
        const retained = Session.project.currentStructure.name === initial;
        Session.closeProject();
        verify(Session.openProject(folder), "The correct sibling is loaded in a fresh project");
        loadMagneticChild(Qt.resolvedUrl(folder + "/" + goodFile), ["1/2,0,0"]);
        Session.closeProject();

        const template = Qt.resolvedUrl("../../fixtures/magnetic_type_iv/gui/unlinked");
        const invalid = SettingsProof.copyProject(template);
        const valid = SettingsProof.copyProject(template);
        verify(SettingsProof.write(invalid, "structures/recorded_origin.edi", wrong), "The false setting enters Construction Open");
        verify(SettingsProof.write(valid, "structures/recorded_origin.edi", fixture), "The correct quarter shift enters Construction Open");
        const invalidOpened = Session.openProject(invalid);
        const invalidPublished = invalidOpened && Session.project.structureIndex("recorded_origin") >= 0;
        Session.closeProject();
        verify(Session.openProject(valid) && Session.project.structureIndex("recorded_origin") >= 0, "The project reader admits the correct recorded setting");
        compare([refusedDirectly, retained, invalidPublished], [true, true, false], "Both app file readers refuse an explicit identity that contradicts the recorded origin");
    }

    readonly property string measuredParentProject: "docs/user/cli/pd-neut-cwl_ho2banio5-d1b/project/"
    readonly property string measuredParent: "Ho2BaNiO5"
    readonly property string measuredChild: "Ho2BaNiO5_14_80"

    function handoffText(file, fitted = false) {
        const input = SettingsProof.repoText(measuredParentProject + file).replace(/(\d)\(\d*\)(?=\s|$)/g, "$1");
        if (!fitted || !file.startsWith("structures/"))
            return input;
        const axis = /^_cell.length_a +\S+/m;
        verify(axis.test(input), "The FullProf input declares its basal metric");
        // Start from the same displaced a on both sides of the written 2a,b,2c transform.
        return input.replace(axis, "_cell.length_a " + (file.includes(measuredChild) ? "7.60()" : "3.80"));
    }

    function handoffLength(structureName) {
        const row = Session.project.structureAt(Session.project.structureIndex(structureName));
        verify(row, "The project holds the named structural block " + structureName);
        return row.cell.lengthA.value;
    }

    function test_fitted_parent_handoff_data() {
        return [
            {
                tag: "unchanged_native",
                fitted: false,
                magcif: false
            },
            {
                tag: "fitted_native",
                fitted: true,
                magcif: false
            },
            {
                tag: "fitted_magcif",
                fitted: true,
                magcif: true
            }
        ];
    }

    function test_fitted_parent_handoff(data) {
        const files = [`structures/${measuredParent}.edi`, `structures/${measuredChild}.edi`, "experiments/pattern.edi"];
        const directory = SettingsProof.copyProject(Probe.repoUrl(measuredParentProject));
        for (const file of files)
            verify(SettingsProof.write(directory, file, handoffText(file, data.fitted)), "The scratch project receives the independent measured pattern and held start inputs");
        verify(Session.openProject(directory), "The app loads the independent measured FullProf project");
        tryCompare(Session.project, "calculating", false, 15000, "The measured starting calculation completes before fitting");
        const parentLength = handoffLength(measuredParent);
        const start = handoffLength(measuredChild);
        fuzzyCompare(start, 2 * parentLength, 1e-4, "The native start has the written doubled basal axis");
        if (data.fitted) {
            const fit = Session.project.fit;
            verify(fit.available, "The measured child admits the single basal cell fit: " + fit.unavailableReason);
            const showResults = Preferences.showFitResults;
            Preferences.showFitResults = false;
            try {
                fit.start();
                tryVerify(() => !fit.running && fit.results.count > 0, 30000, "The measured fit publishes a real result");
            } finally {
                Preferences.showFitResults = showResults;
            }
        }
        const fitted = handoffLength(measuredChild);
        if (data.fitted) {
            verify(Number.isFinite(fitted) && Math.abs(fitted - 7.50825) < .02, "The measured axis approaches the independent FullProf basal metric: " + fitted);
            verify(Math.abs(fitted - start) > .02, "The fitted axis moves past the strict metric tolerance");
        }
        compare(handoffLength(measuredParent), parentLength, "The fit leaves the original Crystal cell held");
        let childName = measuredChild;
        if (data.fitted) {
            let fittedText = Session.project.structureAt(Session.project.structureIndex(measuredChild)).text.text;
            const extension = data.magcif ? ".mcif" : ".edi";
            if (data.magcif) {
                const report = Session.project.report;
                report.writesHtml = false;
                report.writesPdf = false;
                report.writesCif = true;
                report.prepareSave();
                report.saveReport("");
                const saved = report.savedReports.find(row => row.format === "cif");
                verify(saved, "The native report publishes an independently reopenable CIF file");
                const text = SettingsProof.text(directory, "reports/" + saved.name);
                fittedText = reportStructureBlock(text, measuredChild);
            }
            Session.closeProject();
            openInput("unlinked", true, root => {
                verify(SettingsProof.write(root, "structures/parent.edi", handoffText(files[0], true)), "The structure-reopen project receives the unchanged Crystal parent");
                verify(SettingsProof.write(root, "fitted-child" + extension, fittedText), "The fitted child is stored through its real structure writer");
            });
            const scratch = Session.projectDirectoryUrl(Session.projectLocation);
            const refusal = markingSpy.createObject(test, {
                target: Session.project,
                signalName: "refused"
            });
            const reopened = Session.project.loadStructure(Qt.resolvedUrl(scratch.toString() + "/fitted-child" + extension));
            const explanation = refusal.signalArguments.map(args => args[0]).join("; ");
            refusal.destroy();
            verify(reopened, "The real file loader reopens the fitted magnetic block. " + explanation);
            childName = Session.project.currentStructure.name;
        } else {
            verify(Session.save(), "The unchanged magnetic child saves in the native project: " + Session.lastError);
            Session.closeProject();
            verify(Session.openProject(directory), "The unchanged project reopens through the native loader");
            Ui.click(test, Probe, app, "appBar.tab.structure", true);
        }
        fuzzyCompare(handoffLength(childName), fitted, 1e-4, "Reopen retains the basal metric published by the measured fit");
        compare(handoffLength(measuredParent), parentLength, "Reopen keeps the distinct Crystal metric");
        const scratch = Session.projectDirectoryUrl(Session.projectLocation);
        const parentText = handoffText(files[0], data.fitted);
        const decoy = parentText.replace(/^data_[^\n]+/m, "data_decoy").replace(/^O1 O 0 0\.2439 0\.1496 l 8 /m, "O1 O 0 0.34 0.1496 l 8 ");
        verify(decoy.includes("O1 O 0 0.34 "), "The control displaces the general oxygen orbit in the same Crystal cell");
        verify(SettingsProof.write(scratch, "equal-metric-decoy.edi", decoy), "The wrong-orbit Crystal control is written independently");
        verify(Session.project.loadStructure(Qt.resolvedUrl(scratch.toString() + "/equal-metric-decoy.edi")), "The equally sized wrong-orbit Crystal loads beside the real parent");
        const childIndex = Session.project.structureIndex(childName);
        const input = Session.project.magneticAnalysisInput(childIndex);
        const expectedParent = Session.project.structureIndex(measuredParent);
        const unchanged = !data.fitted;
        compare(input.parent, unchanged ? expectedParent : -1, "Unrecorded measured geometry matches only until the fit changes the cell: " + JSON.stringify(input));
        compare(input.parentChoices, [], "The legacy measured file supplies no speculative parent choices");
        if (data.fitted)
            compare(Session.project.confirmedMagneticAnalysisInput(childIndex, expectedParent).parent, -1, "The direct confirmation door preserves the unrecorded metric refusal");
        const ordered = ["1/2,0,1/2", "-1/2,0,1/2"];
        tryCompare(Session.project, "calculating", false, 15000, "The reopened project settles before testing both launchers");
        for (const route of ["tools", "structure_kind"]) {
            Session.project.currentStructureIndex = childIndex;
            launchMagneticAnalysis(route, measuredParent, route !== "tools" || unchanged);
            if (!unchanged && route === "tools")
                continue;
            comparePopupMembers(unchanged ? ordered : ["0,0,0"]);
            const opened = popup();
            opened.close();
            tryVerify(() => !opened || !opened.visible, 3000, "The current graph closes before the next parent launcher");
        }
        Session.project.currentStructureIndex = childIndex;
        launchMagneticAnalysis("structure_kind", "decoy");
        comparePopupMembers(["0,0,0"]);
    }

    function laModeTable(expectedValue, selectedWaves) {
        const structure = Session.project.currentStructure;
        compare(structure.modeFamilies, ["mag"], "The magnetic family is selected for amplitude fitting");
        const model = structure.symmetryModes;
        // The MAGNDATA 134.481 domain on the Fe origin has one mode with both arms.
        const modes = Probe.rows(model);
        const index = modes.findIndex(row => row.kind === "mode");
        compare(modes.filter(row => row.kind === "mode").length, 1, "The published signed domain has one Fe mode with a coupled amplitude");
        const support = selectedWaves.join(" + ");
        compare(modes[index].k, support, "The mode role reports both independent arms in written order");

        const pane = Ui.selectSidebarTab(test, Ui.page(app), "basic");
        tryVerify(() => structure.categories.contains("iso_magneticmode"), 3000, "The selected magnetic family exposes its Structure category");
        const modeGroup = Ui.find(pane, "group.iso_magneticmode", true);
        verify(modeGroup, "The Basic sidebar displays the selected magnetic family");
        modeGroup.collapsed = false;
        let table = null;
        tryVerify(() => {
            table = Ui.find(modeGroup, "symmetryModes.list", true);
            return table && table.headerItem;
        }, 3000, "Opening the magnetic mode group renders the table and its headers");
        const headers = Render.cells(table.headerItem);
        const kColumn = headers.findIndex(item => item.visible && String(item.text).trim() === "k support");
        verify(kColumn >= 0, "The rendered mode table has a k column");
        table.positionViewAtIndex(index, ListView.Contain);
        table.forceLayout();
        const row = table.itemAtIndex(index);
        verify(row && row.visible, "The coupled Fe mode is instantiated as a visible table row");
        const supportCell = Render.cells(row)[kColumn];
        verify(supportCell && supportCell.visible, "The mode's k cell is visible under the header");
        compare(String(supportCell.text).replace(/\s/g, ""), support.replace(/\s/g, ""), "The rendered k cell contains both arms of the coupled mode");
        const amplitude = findChild(row, "symmetryMode.amplitude." + index);
        verify(amplitude && amplitude.visible && amplitude.editable, "The mode amplitude exposes a visible editable value");
        fuzzyCompare(modes[index].amplitude, expectedValue, 1e-6, "The rendered mode model retains the edited amplitude");
        return {
            amplitude,
            index
        };
    }

    function laModeFreeControl(childName, expectedValue, expectedFree) {
        Ui.click(test, Probe, app, "appBar.tab.analysis", true);
        const table = findChild(Ui.page(app), "parameters.list");
        verify(table && table.visible, "The Analysis page renders its parameter table");
        const filter = table.sourceModel;
        filter.clearFilters();
        filter.datablockFilter = "structure:" + childName;
        filter.categoryFilter = "iso_magneticmode";
        const modes = Probe.rows(filter);
        compare(modes.length, 1, "Analysis exposes the selected child's single amplitude parameter");
        compare(modes[0].blockName, childName, "The amplitude parameter belongs to the selected child");
        fuzzyCompare(modes[0].parameter.value, expectedValue, 1e-6, "Analysis displays the edited amplitude value");
        table.positionViewAtIndex(0, ListView.Contain);
        table.forceLayout();
        const free = findChild(table.itemAtIndex(0), "parameters.free.0");
        verify(free && free.visible && free.enabled, "Analysis renders the enabled Free box for the amplitude");
        compare(free.checked, expectedFree, "The rendered Free box shows the stored amplitude state");
        return free;
    }

    function test_magnetic_mode_support_round_trip_data() {
        return [
            {
                tag: "tools"
            },
            {
                tag: "structure_kind"
            }
        ];
    }

    function test_magnetic_mode_support_round_trip(data) {
        keyboardWindow();
        // Set the arms by pointer input so the mode workflow can run independently of file handoff.
        openLaModeParent();
        launchMagneticAnalysis(data.tag);
        enterWave(laWaves[0]);
        const arms = pcontrol("magnetic.arms");
        tryCompare(arms, "enabled", true, 18000, "The selected X arm finishes analysis before choosing its peers");
        choose(arms, "all");
        const selectedWaves = popup().members.slice();
        // Manual star expansion may display the conjugate of the second published arm.
        verify(selectedWaves.length === 2 && selectedWaves[0] === laWaves[0] && [laWaves[1], "-1/2,1/2,0"].includes(selectedWaves[1]), "The parent analysis carries both published reciprocal classes in order");
        tryVerify(() => !popup().busy && popup().found !== null, 18000, "The two arms produce a complete magnetic candidate graph");
        choose(pcontrol("magnetic.levels"), "All");
        choose(pcontrol("magnetic.startMoments"), "Zero");
        const index = popup().found.nodes.findIndex(node => node.bns === "134.481");
        verify(index >= 0, "The graph offers the independently published magnetic BNS identity");
        press(pcontrol("magnetic.listView"));
        const list = pcontrol("magnetic.list");
        const listIndex = list.sourceModel.indexOf(index);
        verify(listIndex >= 0, "The published class is listed among the selectable signed embeddings");
        list.positionViewAtIndex(listIndex, ListView.Contain);
        list.forceLayout();
        const toggle = findChild(list.itemAtIndex(listIndex), "magnetic.row." + index);
        verify(toggle, "The published magnetic class has a rendered selection box");
        press(toggle);
        const analysis = popup();
        press(pcontrol("magnetic.add"));
        tryVerify(() => !analysis || !analysis.visible, 20000, "Add publishes a child and the analysis popup finishes closing");
        tryCompare(Session.project, "calculating", false, 10000, "The added child completes its first calculation");
        const candidate = Probe.rows(Session.project.structures).find(row => row.name.endsWith("_134_481"));
        verify(candidate, "The app publishes the selected magnetic BNS 134.481 child");
        const childName = candidate.name;
        const child = Session.project.currentStructure;
        compare(child?.name, childName, "Add leaves the new magnetic child current before entering the mode editor");
        compare(child.magneticGroup.number_bns, "134.481", "The selected child has the published magnetic group");
        compare(child.setModeFamilies(["mag"]), "", "The published magnetic family can be selected for amplitude fitting");
        tryCompare(Session.project, "calculating", false, 10000, "The magnetic family finishes updating before the amplitude edit");
        tryVerify(() => Ui.page(app).item?.structure?.name === childName, 3000, "The Structure page follows the child selected by Add");
        const widgets = laModeTable(0, selectedWaves);
        Ui.scrollIntoView(widgets.amplitude);
        tryVerify(() => Ui.exposed(widgets.amplitude), 3000, "The amplitude control settles in the visible sidebar");
        const editorPopup = Ui.parameterPopup(test, widgets.amplitude);
        const editor = findChild(editorPopup.contentItem, widgets.amplitude.objectName + ".popup.value");
        verify(editor && !editor.readOnly, "The amplitude popup supplies a writable full value");
        Ui.focusParameter(test, editor);
        keyClick(Qt.Key_A, Qt.ControlModifier);
        keyClick(Qt.Key_0);
        keyClick(Qt.Key_Period);
        keyClick(Qt.Key_7);
        keyClick(Qt.Key_5);
        keyClick(Qt.Key_Return);
        tryVerify(() => Math.abs(Probe.rows(child.symmetryModes)[widgets.index].amplitude - .75) < 1e-6, 3000, "Typing Return commits the independent amplitude value");
        if (editorPopup.opened)
            keyClick(Qt.Key_Escape);
        tryVerify(() => !editorPopup || !editorPopup.visible, 3000, "The amplitude editor closes before switching to Analysis");
        tryCompare(Session.project, "calculating", false, 10000, "The edited amplitude finishes updating before it is freed");
        const free = laModeFreeControl(childName, .75, false);
        press(free, false);
        tryCompare(free, "checked", true, 2000, "A pointer click frees the edited mode amplitude");
        tryCompare(Session.project, "calculating", false, 10000, "The amplitude's free state settles before the project saves");
        Ui.click(test, Probe, app, "appBar.tab.structure", true);
        verify(Session.save(), "The edited amplitude and its free state save through the app: " + Session.lastError);
        const directory = Session.projectDirectoryUrl(Session.projectLocation);
        Session.closeProject();
        verify(Session.openProject(directory), "The native project reopens after the mode edit");
        Session.project.currentStructureIndex = Session.project.structureIndex(childName);
        Ui.click(test, Probe, app, "appBar.tab.structure", true);
        laModeTable(.75, selectedWaves);
        laModeFreeControl(childName, .75, true);
    }

    function test_structure_analysis_entry_keeps_k_in_popup() {
        openInput("find-k");
        const page = Ui.page(app);
        verify(!Probe.objectsWithProperty(page, "categoryId").some(item => item.shown && item.categoryId === "propagation_vectors"), "A Crystal structure has no Propagation vectors group");
        const atomGroup = group("atom_site");
        const atomTable = findChild(atomGroup, "atomSites.list");
        verify(atomTable && atomTable.headerItem && atomTable.count === 1, "The original Atom sites table supplies the one cobalt row");
        const headerUids = table => Render.descendants(table.headerItem).filter(item => item.uid && item.uid.startsWith("atom_site.")).map(item => item.uid);
        const sourceHeaders = headerUids(atomTable);
        Ui.click(test, Probe, app, "sideBar.tab.tools");
        Ui.expandGroup(test, Probe, app, "group.magnetic_analysis");
        const tool = Ui.find(page, "group.magnetic_analysis", true);
        verify(tool !== null, "Structure Tools displays the magnetic analysis group");
        const action = findChild(tool, "spaceGroup.magneticAnalysis");
        verify(action && action.visible, "Structure Tools exposes Magnetic symmetry analysis for the Crystal");
        press(action);
        tryVerify(() => !!popup(), 2000, "The Structure Tools button independently opens magnetic symmetry analysis");
        compare(Ui.page(app), page, "The Structure analysis opens over the current page");
        const toolbar = pcontrol("magnetic.toolbar");
        const inputRow = pcontrol("magnetic.inputRow");
        const viewRow = pcontrol("magnetic.viewRow");
        const inputNames = ["structure", "sites", "cell", "arms", "k", "removeK", "addK"];
        const viewNames = ["levels", "netMoment", "isotropy", "startMoments", "graphView", "listView"];
        const inputs = inputNames.map(name => pcontrol("magnetic." + name));
        const views = viewNames.map(name => pcontrol("magnetic." + name));
        verify(inputRow.parent === toolbar && viewRow.parent === toolbar && viewRow.y >= inputRow.y + inputRow.height, "The shared toolbar puts the input row above the view row");
        verify(inputs.every(item => item && item.parent === inputRow), "The structure, sites, cell and propagation fields belong to the input row");
        verify(views.every(item => item.visible && item.parent === viewRow), "The filters, starting moments and graph controls are visible in the view row");
        function rowGaps(row, items) {
            const bounds = items.map(item => item.mapToItem(row, 0, item.height / 2));
            verify(bounds.every(point => Math.abs(point.y - bounds[0].y) < 1), "Each toolbar row aligns its controls at full width");
            const gaps = bounds.slice(1).map((point, i) => point.x - bounds[i].x - items[i].width);
            verify(gaps.every(gap => gap > 0), "The controls in each toolbar row keep their order and do not overlap");
            return gaps;
        }
        const visibleInputs = inputs.filter(item => item.visible);
        const inputGaps = rowGaps(inputRow, visibleInputs);
        verify(inputGaps[1] > inputGaps[0] && inputGaps[2] > inputGaps[0], "The cell is separated from the structure and sites group and the propagation group");
        const gaps = rowGaps(viewRow, views);
        verify([2, 3].every(i => gaps[i] > Math.max(gaps[0], gaps[1], gaps[4])), "The view row separates filters, starting moments, and Graph and List");
        primaryLabelShows("0,0,0");
        compare(inputs[2].text.replace(/\s/g, ""), "cell:a,b,c", "The separate cell field shows the independent Gamma cell");
        verify(!findChild(toolbar, "magnetic.zeroMoment"), "Zero-only groups have no header toggle");
        const sites = inputs[1];
        tryCompare(sites, "enabled", true, 5000, "The initial graph completes before opening the sites toolbar control");
        press(sites);
        tryCompare(sites.popup, "opened", true, 2000, "The actual sites toolbar button opens the Atom sites dropdown");
        let table;
        tryVerify(() => {
            table = Render.descendants(sites.popup.contentItem).find(item => item.objectName === "magnetic.sites.list");
            return table && table.visible && table.headerItem;
        }, 2000, "The open Sites dropdown exposes its Atom sites table and header");
        verify(waitForPolish(table), "The open Sites table finishes its layout");
        compare(headerUids(table), sourceHeaders, "The dropdown renders the Atom sites headers in their original order");
        compare(table.columnKinds, atomTable.columnKinds, "The site table keeps the Atom sites column layout, including the trailing control slot");
        let cobalt;
        tryVerify(() => {
            table.forceLayout();
            cobalt = table.itemAtIndex(0);
            return !!cobalt;
        }, 2000, "The selectable cobalt row reaches the dropdown");
        const choice = findChild(cobalt, "magnetic.site.0");
        verify(choice && choice.checked && !choice.enabled, "The sole chosen cobalt site stays checked");
        const cells = Render.descendants(cobalt).filter(item => item.visible);
        const locked = cells.filter(item => item.locked === true && item.item);
        const number = cells.find(item => item.marksCurrentRow && String(item.text) === "1");
        const label = cells.find(item => item.text === "Co1");
        const x = item => item.mapToItem(cobalt, 0, 0).x;
        verify(number && label && x(number) < x(label), "The dropdown leads with the grey-style row number and the actual site name");
        compare(locked.length, 4, "The dropdown renders the coordinates and occupancy as read-only Atom sites cells");
        verify(locked.every(cell => x(cell) < x(choice)) && x(label) < x(choice), "The selection checkbox follows the last scientific value column");
        sites.popup.close();
        popup().setK("1/3,1/4,0");
        tryVerify(() => inputs[3].visible, 3000, "A generic orthorhombic vector makes the arms control visible");
        const withArms = [...inputs.slice(0, 5), pcontrol("magnetic.kFields"), ...inputs.slice(5)];
        rowGaps(inputRow, withArms.filter(item => item.visible));

        verify(!/Find k from data/i.test(Ui.text(popup().contentItem)), "Peak search is available from the experiment pattern");
    }
    function test_symmetry_toolbar_keeps_controls_and_full_labels_accessible_data() {
        return [
            {tag: "one-wide-site", names: ["Co" + "W".repeat(22)]},
            {tag: "all-compact-sites", names: ["CoWWWWW", "CoMMMMM", "CoWWWW"]}
        ];
    }

    function test_symmetry_toolbar_keeps_controls_and_full_labels_accessible(data) {
        const originalWidth = app.width;
        const originalLevel = Preferences.toolTipLevel;
        const originalDelay = Preferences.toolTipDelay;
        const vector = "900000000000001/2,-800000000000000,700000000000000";
        const compact = text => String(text).replace(/\s/g, "").toLowerCase();
        const failures = [];
        const widths = [0, 24, 72, 144, 240];
        const fullText = {
            k: "k: (" + vector + ") · 2a,b,c",
            sites: "sites: " + data.names.join(", "),
            levels: "levels: Maximal only",
            netMoment: "net moment: Ferromagnetic",
            startMoments: "start: Non-zero",
            graphView: "Graph",
            listView: "List"
        };
        const fits = (item, owner) => {
            const rect = item.mapToItem(owner, 0, 0, item.width, item.height);
            return rect.x >= -0.5 && rect.y >= -0.5 &&
                rect.x + rect.width <= owner.width + 0.5 &&
                rect.y + rect.height <= owner.height + 0.5;
        };
        try {
            Preferences.toolTipLevel = "All";
            Preferences.toolTipDelay = 0;
            openPopup("popup", root => {
                const path = "structures/parent.edi";
                const input = SettingsProof.fileObservation(root, path);
                const original = "Co1 Co c .13 .25 .31 1 .17 Biso";
                verify(input.exists && input.text.includes(original), "The scratch crystal has the independent cobalt row");
                const lines = data.names.map((name, i) => name + " Co c " +
                    [".13", ".28", ".41"][i] + " .25 " + [".31", ".08", ".42"][i] + " 1 .17 Biso");
                verify(SettingsProof.write(root, path, input.text.replace(original, lines.join("\n"))),
                       "The real project reader receives valid wide site names");
            });
            compare(Array.from(popup().chosenSites), data.names, "All real magnetic sites are selected before measuring the toolbar");
            wave(vector);
            choose(pcontrol("magnetic.netMoment"), "Ferromagnetic");
            keyboardWindow();
            const dialog = popup();
            const toolbar = pcontrol("magnetic.toolbar");
            const frame = dialog.contentItem.parent;
            verify(app.minimumWidth > 0 && frame.width > 0, "The app exposes its real window minimum and dialog frame");
            for (const offset of widths) {
                const width = app.minimumWidth + offset;
                app.width = width;
                tryCompare(app, "width", width, 3000, "The actual window reaches the requested width");
                verify(waitForPolish(dialog.contentItem) && waitForPolish(toolbar),
                       "The dialog and toolbar settle at the actual window width");
                app.update();
                verify(waitForRendering(toolbar), "Each measured toolbar layout is drawn by the app");

                const controls = toolbar.children.filter(item => item.visible && item.width > 0 && item.height > 1);
                const fields = findChild(toolbar, "magnetic.kFields");
                const inputs = Render.descendants(fields).filter(item => item.visible && /^k[₁₂₃]$/.test(item.placeholderText));
                compare(inputs.length, 3, "The long exact vector reaches all three real Other fields");
                verify(Object.keys(fullText).every(name => controls.includes(pcontrol("magnetic." + name))),
                       "The real toolbar inventory includes every requested control");
                for (const item of controls.concat(inputs)) {
                    const name = item.objectName || item.placeholderText || "unnamed toolbar control";
                    if (!fits(item, toolbar) || !fits(item, frame))
                        failures.push(width + " " + name + " exceeds the toolbar or dialog");
                }
                for (const [name, labelText] of Object.entries(fullText)) {
                    const control = pcontrol("magnetic." + name);
                    const label = control.contentItemLabel;
                    if (label) {
                        toolbarFont.font = label.font;
                        const available = label.width - label.leftPadding - label.rightPadding;
                        const enough = toolbarFont.advanceWidth(labelText) <= available + 0.5;
                        const shortened = label.truncated || compact(label.text) !== compact(labelText);
                        if (shortened === enough)
                            failures.push(width + " " + name + " shortening disagrees with the allocated text width");
                    }
                    const point = Ui.clickPoint(control);
                    if (!point || !TooltipClock.movePointer(control, point.x, point.y)) {
                        failures.push(width + " " + name + " cannot be hovered");
                        continue;
                    }
                    let tip;
                    tryVerify(() => {
                        tip = SettingsProof.tooltipObjects(control).find(item =>
                            TooltipClock.isTooltip(item) && item.requested && item.visible &&
                            item.contentItem && Render.texts(item.contentItem).length > 0);
                        return !!tip;
                    }, 2000, "Hover exposes the rendered tooltip for " + name);
                    const visible = Render.texts(tip.contentItem).find(item =>
                        compact(item.text).includes(compact(labelText)));
                    if (!visible || visible.truncated || visible.paintedWidth > visible.width + 0.5 ||
                        !fits(visible, app.contentItem))
                        failures.push(width + " " + name + " tooltip does not show the full label");
                }
            }
            compare(failures, [], "Every toolbar control fits and every full label remains readable at all tested widths");
        } finally {
            app.width = originalWidth;
            Preferences.toolTipLevel = originalLevel;
            Preferences.toolTipDelay = originalDelay;
        }
    }

    function visibleWyckoffText(owner, expected) {
        const letter = Render.descendants(owner).find(item => item.objectName === "atomSite.wyckoffText.0");
        verify(letter && Ui.inPane(letter), "The first site's Wyckoff text is in the actual Atom sites pane");
        Ui.scrollIntoView(letter);
        tryVerify(() => Ui.rendered(letter), 2000, "The Wyckoff text scrolls into the visible table viewport");
        compare(letter.text, expected, "The visible Wyckoff text agrees with the independent orbit witness");
        const selector = Render.descendants(owner).find(item => item.objectName === "atomSite.wyckoffLetter.0");
        verify(!selector || !selector.visible, "The read-only Wyckoff cell has no visible dropdown");
    }
    function test_type_iv_letters_and_coordinate_edit() {
        openInput("type-iv", true, root => {
            const path = "structures/parent.edi";
            const input = SettingsProof.fileObservation(root, path);
            const written = '_parent_space_group.transform_Pp_abc "a,b,c;0,0,0"\n';
            verify(input.exists && input.text.includes(written), "The independent P n m a fixture supplies a standard reference transform");
            verify(SettingsProof.write(root, path, input.text.replace(written, "")),
                "The private fixture can omit the explicit transform while retaining the standard parent setting");
        });
        keyboardWindow();
        const owner = group("atom_site");
        const structure = Session.project.currentStructure;
        let row = Probe.rows(structure.atomSites)[0];
        compare(row.wyckoffLetter, "d", "The displayed type IV letter is the independent P_c nma mirror letter");
        compare(row.fractY.value, .25, "The mirror coordinate is exactly one quarter");
        verify(row.fractX.fittable && !row.fractY.fittable && row.fractZ.fittable, "Only the independent mirror coordinates can be fitted");
        visibleWyckoffText(owner, "d");
        const cell = Render.descendants(owner).find(item => item.objectName === "atomSite.fractX.0");
        verify(cell !== undefined, "The actual coordinate editor is rendered");
        const dialog = Ui.parameterPopup(test, cell);
        const editor = Ui.parameterValue(test, cell, dialog);
        Ui.focusParameter(test, editor);
        keyClick(Qt.Key_A, Qt.ControlModifier);
        for (const character of "0.173")
            keyClick(character.charCodeAt(0));
        keyClick(Qt.Key_Return);
        dialog.close();
        tryVerify(() => Math.abs(Probe.rows(structure.atomSites)[0].fractX.value - .173) < 1e-10, 1000, "The legal coordinate edit reaches the live type IV site");
        row = Probe.rows(structure.atomSites)[0];
        compare(row.fractY.value, .25, "A legal coordinate edit preserves the exact mirror tie");
        compare(row.wyckoffLetter, "d", "A coordinate edit on the orbit preserves its derived letter");
        verify(structure.text.text.includes("0.173"), "The saved structure text publishes the accepted coordinate");
        const parent = group("parent_space_group", "extras");
        const toStandard = findChild(parent, "parentSpaceGroup.transform");
        verify(toStandard && !toStandard.editable, "The omitted parent transform has a read-only display");
        Ui.scrollIntoView(toStandard);
        tryVerify(() => Ui.rendered(toStandard), 2000, "The parent transform is visible in Extra");
        const shown = String(toStandard.text || toStandard.placeholderText || toStandard.fieldValue).replace(/\s/g, "");
        compare(shown, "a,b,c;0,0,0",
            "A parent in the standard P n m a setting shows the identity to standard");

    }
    function test_monoclinic_candidate_sidebar() {
        openPopup();
        wave("1/2,0,0");
        const card = shownNodes().find(item => item.data_?.bns === "14.82");
        verify(card, "The cobalt test input yields the independently enumerated BNS 14.82 candidate");
        const settingsFailures = [], placementFailures = [], symbolFailures = [];
        press(card);
        choose(pcontrol("magnetic.startMoments"), "Zero");
        press(pcontrol("magnetic.add"));
        tryVerify(() => !popup(), 3000, "Adding the magnetic candidate closes the real dialog");
        const candidate = Probe.rows(Session.project.structures).find(row => row.name.endsWith("_14_82"));
        verify(candidate, "The magnetic analysis adds the selected BNS 14.82 structure to the project");
        // Start sidebar inspection from a row selection made after Add publishes its calculation.
        tryCompare(Session.project, "calculating", false, 5000, "The Add calculation publishes its result before the next selection");
        if (!Ui.control(Probe, app, "appBar.tab.structure")?.checked)
            Ui.click(test, Probe, app, "appBar.tab.structure");
        const page = Ui.page(app);
        const main = Ui.selectSidebarTab(test, page, "basic");
        const table = Ui.find(main, "structures.list");
        const index = Session.project.structureIndex(candidate.name);
        verify(table && index >= 0, "Main lists the newly added magnetic structure");
        table.positionViewAtIndex(index, ListView.Contain);
        table.forceLayout();
        let row;
        tryVerify(() => {
            row = table.itemAtIndex(index);
            return row && row.name === candidate.name;
        }, 2000, "The actual Structures list renders the added candidate's row");
        const marker = Render.descendants(row).find(item => item.marksCurrentRow === true &&
            String(item.text) === String(index + 1));
        verify(marker, "The candidate row has its own pointer-selectable index cell");
        press(marker);
        tryVerify(() => page.item?.structure?.name === candidate.name &&
            Session.project.currentStructure?.name === candidate.name, 3000,
            "The real row selection makes the added magnetic child current in both the project and the Structure page");
        compare(Session.project.currentStructure.magneticGroup.number_bns, "14.82",
            "The selected child has the independently known BNS identity");
        let settingsGroup;
        tryVerify(() => {
            settingsGroup = Render.descendants(main).find(item =>
                item.categoryId === "space_group_magn" && item.shown && Ui.inPane(Ui.target(item)));
            return !!settingsGroup;
        }, 3000, "The selected magnetic child's settings group reaches the Main pane");
        settingsGroup.collapsed = false;
        let setting;
        tryVerify(() => {
            setting = findChild(settingsGroup, "magneticSpaceGroup.setting");
            return setting && setting.visible && setting.count > 0;
        }, 3000, "The unfolded monoclinic settings pane renders the real selector choices");
        const transforms = Array.from({length: setting.count}, (_, i) => setting.textAt(i).replace(/\s/g, ""));
        verify(transforms.includes("a,b,c;0,0,0"), "The monoclinic selector retains its BNS standard setting");
        // No. 14 has one unique axis. Its tabulated settings keep b as a pure signed axis,
        // possibly in another position, with linear combinations only in the companion plane.
        for (const transform of transforms) {
            const axes = transform.split(";")[0].split(",");
            const pureB = axes.filter(axis => /^[+-]?b$/.test(axis));
            if (axes.length !== 3 || pureB.length !== 1 || axes.filter(axis => axis.includes("b")).length !== 1)
                settingsFailures.push("Non-monoclinic axes: " + transform);
            const matrix = axes.map(axis => ["a", "b", "c"].map(letter =>
                axis.includes("-" + letter) ? -1 : axis.includes(letter) ? 1 : 0));
            if (matrix.length !== 3) continue;
            const [a, b, c] = matrix;
            const determinant = a[0] * (b[1] * c[2] - b[2] * c[1]) -
                a[1] * (b[0] * c[2] - b[2] * c[0]) + a[2] * (b[0] * c[1] - b[1] * c[0]);
            if (determinant !== 1)
                settingsFailures.push("Non-right-handed basis: " + transform);
        }
        if (setting.displayText.includes("operators only"))
            settingsFailures.push("The Setting field still appends operators only");
        const paneCategories = tier => {
            const pane = Ui.selectSidebarTab(test, page, tier);
            let visible = [];
            tryVerify(() => {
                visible = Render.descendants(pane)
                    .filter(item => item.categoryId !== undefined && item.shown && Ui.inPane(Ui.target(item)));
                return visible.length > 0;
            }, 2000, "The settled " + tier + " pane displays its own real sidebar categories");
            return visible.sort((left, right) => left.mapToItem(app.contentItem, 0, 0).y -
                right.mapToItem(app.contentItem, 0, 0).y);
        };
        const infoTab = Ui.control(Probe, app, "sideBar.tab.info");
        if (!infoTab) {
            placementFailures.push("The added magnetic structure has no Info tab");
            symbolFailures.push("No Info pane for the magnetic symbol readouts");
        } else {
            const info = paneCategories("info");
            const actual = info.map(item => item.categoryId);
            const bonds = actual.includes("geom_bond") ? ["geom_bond"] : [];
            const order = ["space_group_symop", "expanded_atom_site", ...bonds, "space_group_symop_magn_operation",
                "space_group_symop_magn_centering", "expanded_atom_site_moment", "space_group_magn_symbols"];
            if (actual.join(",") !== order.join(","))
                placementFailures.push("Structure Info group order: " + actual.join(", "));
            const symbolGroup = info.find(item => item.categoryId === "space_group_magn_symbols");
            if (symbolGroup) {
                symbolGroup.collapsed = false;
                verify(waitForPolish(symbolGroup), "The shown magnetic symbol readouts finish their layout");
            }
            const readout = field => symbolGroup && findChild(symbolGroup, "magneticSymbols." + field);
            // OG identity and transform come from crysta's magnetic_space_groups.tsv row for 14.82.
            const symbols = {
                numberOg: "11.7.65",
                nameOg: "P_2c2_1/m'",
                // This candidate holds a transformed BNS basis. The tabulated
                // transform starts in the reference basis and must say so.
                ogSetting: "BNSreferencetoOG(a,b,2c;0,0,1/2)"
            };
            for (const [field, expected] of Object.entries(symbols)) {
                const value = readout(field);
                const shown = String(value?.fieldValue ?? value?.text ?? "").replace(/\s/g, "");
                if (!value || value.editable || shown !== expected)
                    symbolFailures.push(field + " is not the expected nonempty, read-only symbol: " + shown);
            }
            const pointGroup = readout("pointGroupUni");
            const pointText = String(pointGroup?.fieldValue ?? pointGroup?.text ?? "").replace(/\s/g, "");
            if (!pointGroup || pointGroup.editable || !pointText.startsWith("2/m"))
                symbolFailures.push("The point group does not identify the twofold and mirror of the BNS 14.82 operators: " + pointText);
            // The pinned 14.82 row provides no UNI symbol, and the Litvin number is only supplied by a file.
            for (const field of ["nameUni", "pointGroupLitvin"]) {
                const value = readout(field);
                if (!value || value.editable)
                    symbolFailures.push(field + " is missing or editable");
            }
            const extras = paneCategories("extras");
            const extraOrder = ["scattering_length", "geom", "magnetic_form_factor", "parent_space_group", "space_group_magn_transforms"];
            const current = extras.map(item => item.categoryId).filter(id => extraOrder.includes(id));
            const present = extraOrder.filter(id => current.includes(id));
            if (!current.includes("parent_space_group") || !current.includes("magnetic_form_factor") ||
                current.join(",") !== present.join(","))
                placementFailures.push("Structure Extra crystal/magnetic order: " + current.join(", "));
        }
        console.log("MONOCLINIC_SIDEBAR " + JSON.stringify({
            settings: settingsFailures, placement: placementFailures, symbols: symbolFailures
        }));
    }
    function test_unverified_letter_is_retracted() {
        openInput("unverified");
        const owner = group("atom_site");
        const row = Probe.rows(Session.project.currentStructure.atomSites)[0];
        compare(row.wyckoffLetter, ".", "A wrong BNS identity retracts the stale magnetic letter");
        visibleWyckoffText(owner, ".");

    }
    function checkA10Refusal(message) {
        verify(/Crystal structure it came from/i.test(message) && /Structure page.*Tools.*Magnetic symmetry analysis/i.test(message) && /Experiment page.*Tools.*k-vector search.*Mark peaks/i.test(message), "The refusal identifies the original Crystal role and both current analysis routes: " + message);
    }
    function test_k_field_refusal_is_atomic() {
        openInput("type-iv", false);
        const structure = Session.project.currentStructure;
        const before = snapshot();
        verify(!structure.propagationVectors.setVector(0, "0,0,1/3"), "A k requiring another magnetic cell is refused in the existing structure");
        checkA10Refusal(structure.propagationVectors.refusal);
        compare(snapshot(), before, "A refused k edit preserves fields, operators, cell, links and Undo history");
        verify(structure.propagationVectors.setVector(0, "0,0,1/2"), "The admitted same-cell propagation vector remains editable");
    }
    function test_bns_field_refusal_is_atomic() {
        openInput("type-iv", false);
        const structure = Session.project.currentStructure;
        const before = snapshot();
        const index = structure.magneticGroupNumbersBns.indexOf("62.442");
        verify(index >= 0, "The independent grey-group BNS number is offered");
        verify(!structure.setMagneticGroup(index), "The BNS control cannot silently change the existing nonzero-k cell contract");
        checkA10Refusal(structure.magneticGroupRefusal);
        compare(snapshot(), before, "A refused BNS edit preserves the complete project and Undo history");
    }
    function compareProfile(actual, expected) {
        compare(actual.length, expected.length, "The child and parent profiles share the observed grid");
        let norm = 0, error = 0;
        for (let i = 0; i < expected.length; ++i) {
            norm += expected[i] * expected[i];
            error += (actual[i] - expected[i]) * (actual[i] - expected[i]);
        }
        verify(norm > 0, "The nuclear profile control observes nonzero intensity");
        verify(Math.sqrt(error / norm) < 1e-8, "Moments Off with S divided by N squared and the mapped texture preserves the nuclear profile");
    }
    function mixed(name) {
        openPopup(name);
        const before = snapshot();
        selectTwo();
        press(pcontrol("magnetic.add"));
        verify(!!popup(), "A linked single-crystal experiment refuses the whole candidate Add");
        verify(/single.crystal/i.test(Ui.text(popup().contentItem)), "The refusal names the parent-indexed single-crystal reflections");
        compare(snapshot(), before, "A mixed-project refusal preserves structures, links, texture and Undo history");
    }
    function test_single_crystal_enabled_refuses() {
        mixed("mixed-enabled");
    }
    function test_single_crystal_disabled_refuses() {
        mixed("mixed-disabled");
    }
    function test_added_children_reopen() {
        openPopup();
        const writable = Session.save();
        verify(writable, "The plain input must save before exercising an Add round trip: " + Session.lastError);
        selectTwo();
        press(pcontrol("magnetic.add"));
        tryVerify(() => !popup(), 1000, "The candidate batch is added before saving: " + (popup()?.refusal ?? ""));
        tryCompare(Session.project, "calculating", false, 3000, "The added children finish their live calculation");
        const bank = Probe.rows(Session.project.experiments).find(row => row.name === "first").experiment;
        const profile = bank.measCalcPoints().calc.slice();
        const before = Probe.rows(Session.project.experiments).map(row => row.experiment.text.text).join("\n");
        const saved = Session.save();
        verify(saved, "The normal Save persists the added candidates and links: " + Session.lastError);
        Session.closeProject();
        verify(Session.openProject(inputUrl), "The saved candidate project reopens through the normal loader");
        tryCompare(Session.project, "calculating", false, 3000, "Reopened candidates publish a current calculation");
        compare(Probe.rows(Session.project.experiments).map(row => row.experiment.text.text).join("\n"), before, "Reopen preserves all candidate links, scales and texture rows");
        compareProfile(Probe.rows(Session.project.experiments).find(row => row.name === "first").experiment.measCalcPoints().calc, profile);
    }

    function chartControl(name) {
        let item;
        tryVerify(() => {
            item = Ui.control(Probe, app, name);
            return item !== null && item !== undefined;
        }, 2000, "Experiment Pattern exposes " + name);
        return item;
    }
    function pressChart(item) {
        const at = Ui.clickPoint(item);
        verify(at && item.enabled, "The chart action reaches an exposed enabled control");
        mouseClick(item, at.x, at.y);
    }
    function openedVectors() {
        return Probe.objectsWithProperty(app, "opened").find(item => item.opened && item.objectName === "chart.kVectorPopup");
    }
    function openPattern(name = "find-k", prepare = null) {
        openInput(name, false, prepare);
        const first = Probe.rows(Session.project.experiments).findIndex(row => row.name === "first");
        verify(first >= 0, "The measured fixture contains the first powder experiment");
        Session.project.currentExperimentIndex = first;
        AppState.open(AppState.Page.Experiment);
        let owner;
        tryVerify(() => {
            owner = Render.descendants(Ui.page(app)).find(item => item.pageName === "experiment" && item.current);
            return !!owner;
        }, 3000, "The active loader exposes the Experiment page");
        let tab;
        tryVerify(() => {
            tab = owner.pageViewItem ? Array.from(owner.pageViewItem.tabs).find(item => item.objectName === "mainArea.tab.pattern") : null;
            return tab && tab.enabled && Ui.rendered(tab);
        }, 3000, "The Experiment page renders its Pattern tab");
        if (!tab.checked)
            pressChart(tab);
        tryCompare(tab, "checked", true, 2000, "The experiment's Pattern tab is active");
        const view = owner.pageViewItem;
        let chart;
        tryVerify(() => {
            chart = Render.descendants(view).find(item => item.objectName === "chart" && item.shown && Ui.rendered(item) && item.axisProject === Session.project && !item.report);
            return !!chart;
        }, 2000, "The current experiment owns the visible live powder chart");
        return chart;
    }
    function startMarking(chart) {
        Ui.click(test, Probe, app, "sideBar.tab.tools");
        Ui.expandGroup(test, Probe, app, "group.k_search");
        const sidebar = Ui.find(Ui.page(app), "group.k_search", true);
        compare(sidebar.title, "k-vector search", "Experiment Tools names the search group");
        const tools = Render.descendants(chart.imageToolbar).filter(item => item.visible && (/findK|kSearch/i.test(item.objectName) || ["Find k", "Clear", "Mark peaks"].includes(item.text)));
        compare(tools.length, 0, "The chart toolbar has no propagation-vector search controls");
        const toggle = sidebarControl("mark");
        const table = sidebarControl("list");
        const find = sidebarControl("findK");
        verify(toggle.checkable && toggle.enabled && !toggle.checked, "The search starts with marking off");
        compare(toggle.text, "Mark peaks", "The inactive button offers Mark peaks");
        compare(toggle.fontIcon, "ed:mark-peaks-off", "The inactive state uses the crossed flag");
        compare(table.count, 0, "The search table starts empty");
        verify(!table.enabled && !find.enabled, "The visible empty table and Find k start disabled");
        press(toggle);
        tryCompare(toggle, "checked", true, 2000, "The Extra group starts chart marking");
        compare(toggle.text, "Stop marking", "The active button offers Stop marking");
        compare(toggle.fontIcon, "ed:fit-start-values", "The active state uses the flag");
        compare(find.text, "Find k", "The search uses its visible Find k label");
        return sidebar;
    }
    function sidebarControl(name) {
        const sidebar = Ui.find(Ui.page(app), "group.k_search", true);
        verify(sidebar, "The Experiment sidebar owns the propagation vector search group");
        const control = findChild(sidebar, "kSearch." + name);
        verify(control && control.visible, "The active search group exposes its " + name + " control");
        return control;
    }
    function sidebarPeak(table, index, angle, role) {
        table.positionViewAtIndex(index, ListView.Contain);
        let row;
        tryVerify(() => {
            table.forceLayout();
            row = table.itemAtIndex(index);
            return !!row;
        }, 2000, "The marked peak is instantiated in the sidebar table");
        Ui.scrollIntoView(row);
        const cells = Render.texts(row).filter(Ui.rendered).map(label => label.text);
        const x = Number(cells[1]);
        const d = 1.54 / (2 * Math.sin(x * Math.PI / 360));
        verify(Math.abs(x - angle) <= .056, "The peak row displays the independently positioned 2θ in degrees");
        verify(Math.abs(Number(cells[2]) - d) < .005, "The same peak row displays the Bragg d-spacing in angstroms");
        compare(cells[3], role, "The same peak row displays its expected indexing role");
        return row;
    }
    function markedPeaks(chart) {
        return Array.from(chart.peakMarks, index => chart.peakCandidates[index]);
    }
    function chartAxis(chart) {
        const axis = findChild(chart, "chart.axis.x");
        verify(axis && axis.max > axis.min, "The real rendered chart has a usable horizontal axis");
        return axis;
    }
    function clickPeak(chart, x) {
        const layer = chartControl("chart.peaks");
        const point = Math.round(layer.px(x));
        verify(point > 0 && point < layer.width, "The reference position falls on the visible native chart axis");
        const axis = chartAxis(chart);
        const clicked = axis.min + point / layer.width * (axis.max - axis.min);
        mouseClick(layer, point, layer.height / 2);
        return clicked;
    }
    function checkMarkingNavigation(chart) {
        const layer = chartControl("chart.peaks");
        const axis = chartAxis(chart);
        const full = [axis.min, axis.max];
        const marks = () => JSON.stringify(markedPeaks(chart).map(peak => peak.x));
        const before = marks();
        const changes = markingSpy.createObject(test, {
            target: chart.axisProject,
            signalName: "kSearchChanged"
        });
        verify(changes.valid, "The gesture control observes mark changes from the real project");
        mouseWheel(layer, layer.width * .4, layer.height * .55, 0, 120);
        tryVerify(() => axis.max - axis.min < .85 * (full[1] - full[0]), 2000, "The wheel zooms the real chart while marking");
        compare(marks(), before, "Wheel zoom changes no marks");
        pressChart(chartControl("chart.toolbar.zoom"));
        const wheelSpan = axis.max - axis.min;
        mouseDrag(layer, layer.width * .2, layer.height * .2, layer.width * .55, layer.height * .55, Qt.LeftButton);
        tryVerify(() => axis.max - axis.min < .65 * wheelSpan, 2000, "Dragging a zoom box still narrows the chart while marking");
        compare(marks(), before, "A zoom drag does not add a mark");
        pressChart(chartControl("chart.toolbar.pan"));
        const zoomed = axis.min;
        mouseDrag(layer, layer.width * .5, layer.height * .55, layer.width * .12, 0, Qt.LeftButton);
        tryVerify(() => axis.min < zoomed - .1, 2000, "Dragging in pan mode moves the zoomed range while marking");
        compare(marks(), before, "A pan drag does not add a mark");
        mouseDoubleClickSequence(layer, layer.width * .55, layer.height * .55, Qt.LeftButton);
        verify(waitForRendering(app.contentItem), "The chart remains rendered after a double-click with marking on");
        compare(marks(), before, "A double-click is not treated as a single marking tap");
        mouseClick(layer, layer.width * .5, layer.height * .55, Qt.RightButton);
        tryVerify(() => Math.abs(axis.min - full[0]) < .01 && Math.abs(axis.max - full[1]) < .01, 2000, "The normal chart reset restores the initial range with marking enabled");
        compare(marks(), before, "Reset leaves the same marks at their measured angles");
        compare(changes.count, 0, "Viewport gestures never emit even a transient change to the marks");
        changes.destroy();
    }
    function runSearch() {
        const findK = sidebarControl("findK");
        compare(findK.text, "Find k", "The Experiment group has a Find k button");
        press(findK);
        tryVerify(() => !!openedVectors() && !openedVectors().searching, 8000, "Find k opens and completes a bounded ranked table");
        const results = openedVectors();
        verify(results.rows.length > 0 && results.rows.length <= 10, "The table offers a short list of matching vectors");
        verify(results.rows.every(row => row.parentCells >= 1 && row.parentCells <= 48),
            "Every offered vector has a buildable cell of at most 48 parent cells: " + results.rows.map(row => `${row.k}: ${row.parentCells}`).join(", "));
        const firstOther = results.rows.findIndex(row => row.stage !== 1);
        verify(firstOther < 0 || results.rows.slice(firstOther).every(row => row.stage !== 1), "Special points precede general k rows");
        return results;
    }
    function test_find_k_marks_without_kept_fit() {
        const chart = openPattern();
        verify(!Session.project.fit.canUndo, "No fit has been kept for this measured bank");
        const before = snapshot();
        startMarking(chart);
        const peaks = markedPeaks(chart);
        const satellite = 13.285477100052015;
        const index = peaks.findIndex(peak => Math.abs(peak.x - satellite) < .051);
        verify(index >= 0, "The independently calculated half-period satellite is pre-marked from measured data");
        const table = sidebarControl("list");
        compare(table.count, peaks.length, "Every chart pre-mark has one sidebar row");
        Ui.scrollIntoView(table.headerItem);
        const headings = Render.texts(table.headerItem).filter(Ui.rendered);
        compare(headings.slice(0, 3).map(label => label.text), ["2θ (deg)", "d (Å)", "Role"], "The table shows angle in degrees, spacing in angstroms, and role");
        const clear = sidebarControl("clear");
        verify(headings.length === 4 && (headings[3] === clear || Render.descendants(clear).includes(headings[3])),
            "The remove-all icon is drawn in the final table heading");
        checkMarkingNavigation(chart);
        const x = peaks[index].x;
        const peakLayer = chartControl("chart.peaks");
        const mark = findChild(peakLayer, "chart.peak." + chart.peakMarks[index]);
        verify(mark && mark.visible, "The observed satellite has a visible line and pin");
        const bars = Array.from(mark.children).filter(item => item.visible && item.color !== undefined);
        compare(bars.length, 2, "Each chart mark draws a line and a pin");
        const widths = bars.map(item => item.width);
        const colors = bars.map(item => String(item.color));
        mouseMove(peakLayer, peakLayer.px(x), peakLayer.height * .75);
        tryVerify(() => bars.every(item => String(item.color) === String(Style.Colors.themeForegroundMinor)), 2000, "Hovering low on the line greys both the mark line and its pin");
        verify(colors.some(color => color !== String(Style.Colors.themeForegroundMinor)), "Hover changes the actual mark color");
        compare(bars.map(item => item.width), widths, "Hovering leaves the drawn line and pin widths unchanged");
        verify(!/click to remove/i.test(Ui.text(peakLayer)), "A hovered line offers no removal tooltip");
        const rowIndex = peaks.filter(peak => peak.x < x).length;
        const row = sidebarPeak(table, rowIndex, satellite, "forbidden reflection");
        const remove = findChild(row, "kSearch.remove." + rowIndex);
        verify(remove, "The suggested row offers its own remove button");
        press(remove);
        compare(table.count, peaks.length - 1, "Removing the suggested row drops exactly one sidebar entry");
        verify(!markedPeaks(chart).some(peak => peak.x === x), "Removing the suggested row unmarks that exact peak on the chart");
        const toggle = sidebarControl("mark");
        const kept = JSON.stringify(markedPeaks(chart));
        const occupiedHeight = table.height;
        press(toggle);
        tryCompare(toggle, "checked", false, 2000, "Stop marking turns off marking mode");
        verify(table.visible && chartControl("chart.peaks").visible, "Stopping leaves the table and plotted marks visible");
        compare(JSON.stringify(markedPeaks(chart)), kept, "Stopping keeps the exact current marks");
        press(toggle);
        tryCompare(toggle, "checked", true, 2000, "Mark peaks resumes marking mode");
        compare(JSON.stringify(markedPeaks(chart)), kept, "Resuming an occupied table does not resuggest a removed peak");
        table.positionViewAtBeginning();
        table.forceLayout();
        Ui.scrollIntoView(table.headerItem);
        compare(clear.fontIcon, "ed:fit-skipped-or-superseded", "Clear uses the shared remove-all icon in the table heading");
        press(clear);
        tryCompare(table, "count", 0, 2000, "Clear empties the sidebar table");
        compare(markedPeaks(chart).length, 0, "Clear removes all chart marks");
        compare(snapshot(), before, "Transient marking changes neither the saved model nor Undo history");
        verify(!sidebarControl("findK").enabled && !clear.enabled, "An empty sidebar disables Find k and Clear");
        tryVerify(() => table.height < occupiedHeight, 2000, "Clearing a populated table retracts its row-driven height");
        press(toggle);
        press(toggle);
        tryVerify(() => markedPeaks(chart).some(peak => Math.abs(peak.x - x) < .051), 2000, "Restarting on the empty table suggests the independently known satellite again");
        const resuggested = markedPeaks(chart).map(peak => peak.x).sort((a, b) => a - b);
        compare(resuggested, peaks.map(peak => peak.x).sort((a, b) => a - b), "A fresh marking run restores the same measured suggestions");
        const resuggestedRow = resuggested.findIndex(angle => Math.abs(angle - x) < 1e-8);
        verify(resuggestedRow >= 0, "The fresh table reaches the satellite for the snap check");
        const removeAgain = findChild(sidebarPeak(table, resuggestedRow, satellite, "forbidden reflection"), "kSearch.remove." + resuggestedRow);
        verify(removeAgain, "The fresh table exposes the satellite removal control");
        press(removeAgain);


        const layer = chartControl("chart.peaks");
        const axis = chartAxis(chart);
        // The invented Gaussian is centred at the Bragg angle. The measured grid
        // starts at 10° and is sampled every 0.05°, so the sample nearest the
        // centre is the measured maximum. The pre-mark comes from smoothed data.
        const measuredMaximum = 10 + .05 * Math.round((satellite - 10) / .05);
        mouseWheel(layer, layer.px(measuredMaximum), layer.height * .55, 0, 960);
        tryVerify(() => (axis.max - axis.min) / layer.width < .035, 2000, "Zoom resolves the offset tap from the measured maximum");
        const offset = clickPeak(chart, measuredMaximum + .07);
        verify(Math.abs(offset - measuredMaximum) > .04 && Math.abs(offset - measuredMaximum) < .1, "The tap falls beside the maximum within the fixture's known half width");
        tryCompare(table, "count", peaks.length, 2000, "An offset tap restores the observed peak to the sidebar");
        const rebased = markedPeaks(chart).map(peak => peak.x);
        verify(rebased.some(angle => Math.abs(angle - measuredMaximum) < 1e-8), "The offset tap at " + offset + " snaps to the independently sampled maximum " + measuredMaximum + ", marks " + rebased);

        const blank = 16.2;
        const clicked = clickPeak(chart, blank);
        tryCompare(table, "count", peaks.length + 1, 2000, "A click on a flat interval still creates a mark");
        const free = markedPeaks(chart).map(peak => peak.x).sort((a, b) => a - b).findIndex(angle => Math.abs(angle - clicked) < .02);
        verify(free >= 0, "With no maximum nearby the chart keeps the clicked angle");
        sidebarPeak(table, free, blank, "added by hand");
        mouseClick(layer, Math.round(layer.px(measuredMaximum)), layer.height * .85);
        tryCompare(table, "count", peaks.length, 2000, "Clicking down the line drops the snapped sidebar row");
        verify(!markedPeaks(chart).some(peak => Math.abs(peak.x - measuredMaximum) < 1e-8), "The click drops only the snapped maximum");
        clickPeak(chart, clicked);
        tryCompare(table, "count", peaks.length - 1, 2000, "Clicking the new free mark removes it");

    }
    function test_find_k_mask_excludes_observed_peak() {
        const chart = openPattern();
        const mask = Session.project.currentExperiment.excludedRegions;
        mask.append();
        const row = Probe.rows(mask).length - 1;
        verify(mask.setStart(row, 13) && mask.setEnd(row, 13.6), "The mask covers the independent first satellite");
        startMarking(chart);
        const peaks = markedPeaks(chart);
        verify(peaks.length > 0, "Other unmasked peaks still reach the chart");
        verify(peaks.every(peak => peak.x < 13 || peak.x > 13.6), "An excluded strong peak is not pre-marked");
        clickPeak(chart, 13.285477100052015);
        verify(waitForRendering(app.contentItem), "The chart processes a tap within the excluded interval");
        compare(markedPeaks(chart).map(peak => peak.x), peaks.map(peak => peak.x), "A real click inside the mask adds no mark");
    }
    function test_find_k_disabled_parent_refuses() {
        const chart = openPattern();
        verify(Session.project.currentExperiment.linkedStructures.setEnabled(0, false), "The real edit disables the sole Crystal link");
        const sidebar = startMarking(chart);
        compare(markedPeaks(chart).length, 0, "A disabled parent produces no chart marks");
        Ui.scrollIntoView(sidebarControl("list"));
        verify(/link.*enable.*crystal/i.test(Ui.text(sidebar)), "The sidebar explains that an enabled Crystal link is required");
    }
    function test_find_k_multiple_crystal_links_refuse() {
        const chart = openPattern("popup");
        const links = Probe.rows(Session.project.currentExperiment.linkedStructures);
        verify(links.some(link => link.structureId === "parent" && link.enabled) && links.some(link => link.structureId === "unrelated" && link.enabled), "The measured experiment has two enabled Crystal phases");
        const before = snapshot();
        const sidebar = startMarking(chart);
        compare(markedPeaks(chart).length, 0, "Link order cannot choose a Crystal target when both links are enabled");
        Ui.scrollIntoView(sidebarControl("list"));
        verify(/several.*crystal/i.test(Ui.text(sidebar)), "The sidebar identifies the ambiguous Crystal target");
        verify(!sidebarControl("findK").enabled, "The ambiguous target cannot start indexing");
        compare(snapshot(), before, "Refusing an ambiguous target leaves both links unchanged");
    }
    function indexedTooltip(results, row, index, expected) {
        verify(!findChild(results.contentItem, "chart.kVectorRoles"), "The k dialog has no role details strip");
        const cell = findChild(row, "chart.kVector." + index + ".indexedCell");
        app.update();
        verify(cell && waitForRendering(cell), "The selected Indexed cell is rendered before hover");
        const point = Ui.clickPoint(cell);
        verify(point, "The selected row exposes its actual Indexed cell");
        verify(TooltipClock.movePointer(results.contentItem, 1, 1), "The native pointer starts outside the Indexed cell");
        verify(TooltipClock.movePointer(cell, point.x, point.y), "Native hover reaches the exposed Indexed cell");
        let tip;
        tryVerify(() => {
            tip = findChild(cell, "chart.kVector." + index + ".indexed");
            return tip && tip.requested && tip.visible;
        }, 2500, "Hovering Indexed opens the application's data tooltip");
        const roles = Array.from(tip.contentItem.children).filter(item => item.modelData !== undefined);
        compare(roles.length, results.markedPeaks.length, "The tooltip displays one status for every marked reflection");
        for (const [position, role, indexed] of expected) {
            const text = position.toFixed(4) + "° " + role;
            const match = roles.find(item => Ui.text(item).split("\n").includes(text));
            verify(match, "The rendered Indexed tooltip lists " + text);
            verify(Render.descendants(match).some(item => item.icon === (indexed ? "ed:fit-converged" : "ed:fit-failed-or-was-refused")), "The row carries the matching app status icon for " + text);
        }
    }
    function test_find_k_gamma_labels_forbidden_and_allowed_marks() {
        const chart = openPattern("find-k-gamma");
        const bank = Session.project.currentExperiment;
        tryVerify(() => !Session.project.calculating && bank.measCalcPoints().calc.some(value => Number.isFinite(value) && value > 0), 3000, "The two-label control uses a current calculated curve");
        startMarking(chart);
        const bragg = d => 360 / Math.PI * Math.asin(1.54 / (2 * d));
        const peaks = markedPeaks(chart).sort((a, b) => a.x - b.x);
        const allowedPosition = bragg(1 / Math.hypot(1 / 6, 1 / 8));
        const table = sidebarControl("list");
        compare(table.count, 2, "The isolated forbidden 001 and allowed 101 excess are both suggested");
        sidebarPeak(table, 0, bragg(8), "forbidden reflection");
        sidebarPeak(table, 1, allowedPosition, "excess on an allowed reflection");
        const allowed = peaks[1];
        const free = clickPeak(chart, 16.2);
        tryCompare(table, "count", 3, 2000, "An off-reflection click adds a third mark to the Gamma coverage witness");
        const results = runSearch();
        const index = results.rows.findIndex(row => row.k === "0,0,0");
        verify(index >= 0, "Gamma indexes both Pnma lattice peaks");
        const list = findChild(results.contentItem, "chart.kVectors");
        list.positionViewAtIndex(index, ListView.Contain);
        let row;
        tryVerify(() => {
            list.forceLayout();
            row = list.itemAtIndex(index);
            return !!row && Ui.exposed(row);
        }, 2000, "The selected k row is instantiated in the visible table");
        verify(row, "The Gamma result is visibly available");
        pressChart(row);
        compare(results.current, index, "A pointer click chooses the actual Gamma row");
        indexedTooltip(results, row, index, [[peaks[0].x, "forbidden reflection", true], [allowed.x, "allowed reflection", true], [free, "not indexed", false]]);
        pressChart(findChild(results.footer, "chart.kVectorPopup.cancel"));
        tryVerify(() => !openedVectors(), 2000, "Closing the vector dialog reveals the updated sidebar");
        sidebarPeak(table, 0, bragg(8), "forbidden reflection");
        const sorted = markedPeaks(chart).map(peak => peak.x).sort((a, b) => a - b);
        const allowedRow = sorted.findIndex(x => Math.abs(x - allowed.x) < 1e-8);
        verify(allowedRow >= 0, "The allowed reflection stays in the marked sidebar");
        sidebarPeak(table, allowedRow, allowedPosition, "allowed reflection");
    }
    function test_find_k_table_analyse_add_stays_on_pattern() {
        const chart = openPattern();
        keyboardWindow();
        const project = Session.project;
        const bank = project.currentExperiment;
        const page = Ui.page(app);
        const before = snapshot();
        startMarking(chart);
        const table = sidebarControl("list");
        const peaks = markedPeaks(chart).sort((a, b) => a.x - b.x);
        const satellite = 13.285477100052015;
        const satelliteIndex = peaks.findIndex(peak => Math.abs(peak.x - satellite) < .051);
        verify(satelliteIndex >= 0, "The observed half-period satellite has a marked sidebar row");
        const results = runSearch();
        sidebarPeak(table, satelliteIndex, satellite, "satellite");
        const index = results.rows.findIndex(row => row.k === "1/2,0,0");
        verify(index >= 0, "The independently known half-period vector is offered");
        const list = findChild(results.contentItem, "chart.kVectors");
        list.positionViewAtIndex(index, ListView.Contain);
        let row;
        tryVerify(() => {
            list.forceLayout();
            row = list.itemAtIndex(index);
            return !!row && Ui.exposed(row);
        }, 2000, "The selected k row is instantiated in the visible table");
        verify(row && /1\/2,0,0/.test(Ui.text(row)), "The ranked table renders the non-default half-period vector");
        const cells = Render.texts(row).map(label => label.text);
        verify(cells.includes("2 parent cells") && cells.some(text => /^\d+\.\d{2}$/.test(text)), "The same row renders cell size and numeric misfit");
        verify(results.rows.length > 1, "The ranked fixture supplies an independent row for real input");
        const startedOnTarget = results.current === index;
        const expectedSatellite = [[peaks[satelliteIndex].x, "satellite", true]];
        if (startedOnTarget) {
            indexedTooltip(results, row, index, expectedSatellite);
            const other = index === 0 ? 1 : index - 1;
            list.positionViewAtIndex(other, ListView.Contain);
            let alternate;
            tryVerify(() => {
                list.forceLayout();
                alternate = list.itemAtIndex(other);
                return alternate && Ui.exposed(alternate);
            }, 2000, "The initially unselected alternate row is visible for the pointer check");
            pressChart(alternate);
            tryCompare(results, "current", other, 2000, "A pointer click selects the initially unselected alternate row");
            list.positionViewAtIndex(index, ListView.Contain);
            list.forceLayout();
            row = list.itemAtIndex(index);
            verify(row && Ui.exposed(row), "The target half-period row is visible after the alternate selection");
        }
        verify(results.current !== index, "The intended half-period row starts unselected");
        pressChart(row);
        tryCompare(results, "current", index, 2000, "A pointer click chooses the previously unselected half-period row");
        if (!startedOnTarget)
            indexedTooltip(results, row, index, expectedSatellite);
        const adjacent = index === 0 ? 1 : index - 1;
        keyClick(index === 0 ? Qt.Key_Down : Qt.Key_Up);
        tryCompare(results, "current", adjacent, 2000, "A keyboard arrow moves the actual ranked table selection");
        keyClick(index === 0 ? Qt.Key_Up : Qt.Key_Down);
        tryCompare(results, "current", index, 2000, "Reversing the arrow restores the selected half-period result");
        pressChart(findChild(results.footer, "chart.kVectorPopup.analyse"));
        tryVerify(() => popup() && popup().members[0] === "1/2,0,0", 3000, "Analyse hands the ranked half-period vector to the first chip");
        primaryLabelShows("1/2,0,0");
        tryVerify(() => !popup().busy && popup().found !== null, 5000, "Analyse closes the k table and builds the graph over the chart");
        primaryLabelShows("1/2,0,0");
        verify(!openedVectors(), "The k table closes on Analyse");
        compare(popup().k, "1/2,0,0", "The chart hands off the exact selected k");
        compare(Ui.page(app), page, "The analysis overlays Experiment Pattern");
        choose(pcontrol("magnetic.startMoments"), "Zero");
        const node = shownNodes().find(item => item.data_.type === 4 && item.data_.momentAllowed && item.data_.bns);
        verify(node, "The half-period graph offers a selectable type IV candidate");
        const expectedBns = node.data_.bns;
        const expectedSymbol = node.data_.name + " " + expectedBns;
        press(node);
        press(pcontrol("magnetic.add"));
        tryVerify(() => !popup(), 2000, "Add closes magnetic analysis");
        tryCompare(project, "calculating", false, 5000, "The first added candidate gets a current powder calculation");
        compare(project.currentExperiment, bank, "Add retains the chart experiment selection");
        compare(Ui.page(app), page, "Add retains Experiment Pattern");
        const links = Probe.rows(bank.linkedStructures);
        verify(links.some(link => link.structureId === "parent" && !link.enabled), "The original Crystal link remains and is disabled");
        const active = links.filter(link => link.enabled);
        compare(active.length, 1, "Only the first magnetic candidate is enabled");
        const child = project.structureAt(project.structureIndex(active[0].structureId));
        verify(child.magnetic, "The active replacement is magnetic");
        verify(bank.measCalcPoints().calc.some(value => Number.isFinite(value) && value > 0), "A populated calculated powder profile remains on the experiment");
        const vector = Probe.rows(child.propagationVectors)[0];
        verify(vector && /^(?:1\/2|0\.5),\s*0,\s*0$/.test(String(vector.vector)), "The active child publishes the chosen non-default propagation vector");
        let added;
        tryVerify(() => {
            added = Probe.objectsWithProperty(app, "opened").find(item => item.opened && item.objectName === "chart.findK.addedDialog");
            return !!added;
        }, 5000, "Chart Add opens the Magnetic structures added dialog");
        compare(added.title, "Magnetic structures added", "The after-Add report has its own dialog title");
        const entry = findChild(added.contentItem, "chart.findK.added.0");
        verify(entry, "The dialog renders a row for the enabled child");
        compare(child.magneticGroup.number_bns, expectedBns, "The added child has the selected card's BNS number");
        compare(entry.text, child.name + " · " + expectedSymbol, "The after-Add row contains exactly the added name and BNS symbol");
        compare(Render.descendants(added.contentItem).filter(item => /^chart\.findK\.added\.\d+$/.test(item.objectName)).length, 1, "The after-Add report lists exactly the one added structure");
        verify(!/no magnetic intensity|not indexed|allowed reflection/i.test(Ui.text(added.contentItem)), "The removed marked-peak intensity check leaves no notice in the dialog");
        verify(!Ui.find(page, "chart.findK.added", true), "Add leaves no status strip above the chart");
        verify(markedPeaks(chart).length > 0, "After Add the original marks remain available on the recalculated chart");
        const close = findChild(added.footer, "chart.findK.addedDialog.close");
        verify(close && close.enabled && close.text === "Close", "The dialog offers Close");
        const open = findChild(added.footer, "chart.findK.openStructure");
        verify(open && open.text === "Open in Structure page", "The dialog offers an explicit way to open Structure");
        pressChart(open);
        tryVerify(() => Ui.page(app) !== page && chartControl("appBar.tab.structure").checked, 2000, "The explicit Open in Structure action opens the Structure page");
        compare(project.currentStructure, child, "Structure opens the first added magnetic child");
        Ui.click(test, Probe, app, "appBar.button.undo");
        tryCompare(project, "calculating", false, 5000, "Undo republishes the original chart bank");
        compare(snapshot(), before, "Undo from the chart-Add route restores every original scientific record");
    }
    function staleRowChoice(kind) {
        const chart = openPattern();
        startMarking(chart);
        const results = runSearch();
        const project = Session.project;
        const bank = project.currentExperiment;
        if (kind === "zero") {
            const zero = Probe.rows(bank.instrument).find(row => row.parameter && row.parameter.name === "calib_twotheta_offset");
            verify(zero, "The stale-row witness reaches the CW zero parameter");
            zero.parameter.value = .1;
        } else if (kind === "link") {
            verify(bank.linkedStructures.setEnabled(0, false), "The stale-row witness edits the enabled link");
        } else {
            bank.excludedRegions.append();
            const row = Probe.rows(bank.excludedRegions).length - 1;
            verify(bank.excludedRegions.setStart(row, 13) && bank.excludedRegions.setEnd(row, 13.6), "The stale-row witness edits the mask");
        }
        pressChart(findChild(results.footer, "chart.kVectorPopup.analyse"));
        verify(!popup(), "An outdated chart snapshot cannot open analysis");
        verify(/changed.*mark the peaks again/i.test(Ui.text(results.contentItem)), "A stale row tells the user to mark the peaks again");
    }
    function test_find_k_late_choice_after_calibration_edit_refuses() {
        staleRowChoice("zero");
    }
    function test_find_k_late_choice_after_link_edit_refuses() {
        staleRowChoice("link");
    }
    function test_find_k_late_choice_after_mask_edit_refuses() {
        staleRowChoice("mask");
    }
    function noteNodes(name, forms) {
        openPopup(name);
        wave("0,0,0");
        choose(pcontrol("magnetic.levels"), "All");
        const nodes = shownNodes();
        if (name === "note-longitudinal") {
            const expected = Oracle.expected.pmmmOrigin;
            verify(expected.forbidden.length > 0, "The independent Pmmm origin has groups with no allowed axial component");
            compare(nodes.map(node => node.data_.bns).sort(), expected.allowed, "Groups with zero local moment are excluded before showing All");
        }
        for (const form of forms) {
            const node = nodes.find(item => form.test(String(item.data_.moments).replace(/\s/g, "")));
            verify(node !== undefined, "The independent point-group moment form is selectable");
            press(node);
        }
        compare(pcontrol("magnetic.startMoments").currentText, "Non-zero", "Nonzero starting moments are selected by default");
        press(pcontrol("magnetic.add"));
        tryVerify(() => !popup(), 1000, "The note witness is added through the live popup");
        tryCompare(Session.project, "calculating", false, 3000, "The note witness completes its observed reflection calculation");
        return Probe.rows(Session.loadWarnings).map(row => row.message).join("\n");
    }
    function test_start_longitudinal_note() {
        const text = noteNodes("note-longitudinal", [/0,0,[Mm]z/]);
        verify(/no magnetic intensity/i.test(text), "A moment parallel to the sole 001 scattering vector shows the zero-intensity note");
    }
    function test_start_uniform_dilution_has_no_note() {
        const text = noteNodes("note-diluted", [/[Mm]x,0,0/]);
        verify(!/no magnetic intensity/i.test(text), "Uniform dilution leaves the transverse intensity-to-bound ratio equal to one");
    }
    function test_start_below_cancellation_cutoff() {
        const text = noteNodes("note-below", [/[Mm]x,[Mm]y,[Mm]z/]);
        verify(/no magnetic intensity/i.test(text), "The independently constructed ratio below one trillionth shows the note");
    }
    function test_start_above_cancellation_cutoff() {
        const text = noteNodes("note-above", [/[Mm]x,[Mm]y,[Mm]z/]);
        verify(!/no magnetic intensity/i.test(text), "The independently constructed ratio above one trillionth retains its positive signal");
    }
    function mn3o4Add(start) {
        openPopup("note-mn3o4");
        const project = Session.project;
        const bank = Probe.rows(project.experiments)[0].experiment;
        wave("1/2,0,0");
        choose(pcontrol("magnetic.levels"), "All");
        const node = shownNodes().find(item => item.data_.bns === "62.452");
        verify(node !== undefined, "The MAGNDATA Mn3O4 signed group is offered at the published propagation vector");
        press(node);
        const startingMoments = pcontrol("magnetic.startMoments");
        if (start === "Zero")
            choose(startingMoments, start);
        compare(startingMoments.currentText, start, "The popup has the requested starting moments before Add");
        const recalculated = markingSpy.createObject(test, {target: project, signalName: "recalculated"});
        const published = markingSpy.createObject(test, {target: bank, signalName: "patternSourceChanged"});
        try {
            press(pcontrol("magnetic.add"));
            tryVerify(() => !popup(), 1000, "The published candidate is added through the live popup");
            tryVerify(() => recalculated.count > 0 && published.count > 0 && !project.calculating, 5000,
                "Add completes a new calculation and publishes the linked Mn3O4 powder curve");
        } finally {
            recalculated.destroy();
            published.destroy();
        }
        const children = Probe.rows(project.structures).filter(row => row.name !== "parent");
        compare(children.length, 1, "The published witness has exactly one added child");
        const child = children[0].structure;
        compare(child.magneticGroup.number_bns, "62.452", "Both starting choices add the same published signed group");
        const links = Probe.rows(bank.linkedStructures);
        verify(links.some(link => link.structureId === "parent" && !link.enabled),
            "Add leaves the original Crystal link disabled");
        compare(links.filter(link => link.enabled).map(link => link.structureId), [children[0].name],
            "The new powder curve uses only the added child");
        const moments = Probe.rows(child.atomSiteMoments).filter(row => row.ion !== "none");
        verify(moments.length > 0 && moments.every(row => ["mx", "my", "mz"].every(axis => row[axis])),
            "The added Mn3O4 child exposes the real magnetic rows and their three components");
        const components = [];
        for (const row of moments)
            components.push(row.mx.value, row.my.value, row.mz.value);
        verify(components.every(Number.isFinite), "The added magnetic moment components are finite");
        const points = bank.measCalcPoints();
        const grid = Probe.rows(bank.pattern).map(row => row.x);
        verify(points.calc.length > 0 && points.calc.every(Number.isFinite),
            "The linked Mn3O4 starting state has a calculable powder pattern");
        compare(points.calc.length, grid.length, "The compared curve includes the entire observed powder grid");
        return {
            components,
            grid,
            calculated: points.calc.slice(),
            warnings: Probe.rows(Session.loadWarnings).map(row => row.message).join("\n")
        };
    }
    function test_start_mn3o4_has_no_note() {
        const seeded = mn3o4Add("Non-zero");
        verify(seeded.components.some(moment => Math.abs(moment) > 0), "Mn3O4 retains a nonzero seeded magnetic moment");
        verify(!/no magnetic intensity/i.test(seeded.warnings),
            "The linked Mn3O4 positive-signal witness does not show the zero-intensity note");
        Session.closeProject();
        const zero = mn3o4Add("Zero");
        verify(zero.components.every(moment => moment === 0), "The fresh Zero Add has only zero magnetic moment components");
        compare(zero.grid, seeded.grid, "The positive-intensity control compares the identical observed powder grid");
        verify(seeded.calculated.some((value, i) => value - zero.calculated[i] > 1e-8),
            "The starting Mn3O4 moments produce an observed magnetic contribution above the zero-moment control");
    }
    function test_start_unlinked_has_no_note() {
        const text = noteNodes("note-unlinked", [/[Mm]x,[Mm]y,[Mm]z/]);
        verify(!/no magnetic intensity/i.test(text), "An unlinked parent supplies no experiment on which to claim zero magnetic intensity");
    }
    function test_start_batch_notes_are_per_candidate() {
        const text = noteNodes("note-longitudinal", [/0,0,[Mm]z/, /[Mm]x,0,0/]);
        const warnings = Probe.rows(Session.loadWarnings).filter(row => /no magnetic intensity/i.test(row.message));
        compare(warnings.length, 1, "A mixed longitudinal and transverse batch reports only the candidate with zero perpendicular intensity");
        verify(/set.*moments.*hand/i.test(text), "The zero-intensity note tells the user how to supply the starting moments");
    }
    function test_candidate_toggle_preserves_profile_and_free_set() {
        openPopup();
        const bank = Probe.rows(Session.project.experiments).find(row => row.name === "first").experiment;
        const profile = bank.measCalcPoints().calc.slice();
        selectTwo();
        press(pcontrol("magnetic.add"));
        tryVerify(() => !popup(), 1000, "The normal candidate toggle starts from a committed Add: " + (popup()?.refusal ?? ""));
        tryCompare(Session.project, "calculating", false, 3000, "The candidate Add completes its calculation");
        const links = Probe.rows(bank.linkedStructures);
        const candidates = links.map((row, index) => ({
                    row: row,
                    index: index
                })).filter(item => item.row.structureId.startsWith("parent_"));
        compare(candidates.length, 2, "Both added links are present before a normal candidate switch");
        verify(bank.linkedStructures.setEnabled(candidates[0].index, false), "The normal linked-structure edit disables the first candidate");
        verify(bank.linkedStructures.setEnabled(candidates[1].index, true), "The normal linked-structure edit enables the second candidate");
        tryCompare(Session.project, "calculating", false, 3000, "The normal candidate switch publishes its own calculation");
        compareProfile(bank.measCalcPoints().calc, profile);
        const texture = Probe.rows(bank.preferredOrientation).find(row => row.structureId === candidates[1].row.structureId);
        verify(texture && texture.marchR.fittable, "The newly enabled candidate's inherited March parameter is eligible");
        compare(texture.marchR.free, true, "The newly enabled candidate retains the parent's stored March free flag");
        const inactive = Probe.rows(bank.preferredOrientation).find(row => row.structureId === candidates[0].row.structureId);
        verify(!inactive.marchR.fittable, "The disabled candidate's texture does not enter the live fit vector");
        const free = Probe.rows(Session.project.parameters).filter(row => row.parameter.free && row.parameter.fittable);
        verify(free.some(row => row.parameter === texture.marchR), "The Analysis free set contains the enabled texture parameter");
        verify(!free.some(row => row.parameter === inactive.marchR), "The Analysis free set excludes the disabled texture parameter");
        verify(Session.save(), "The switched candidate state saves normally");
        Session.closeProject();
        verify(Session.openProject(inputUrl), "The switched candidate state reopens normally");
        tryCompare(Session.project, "calculating", false, 3000, "The switched state recalculates after reopen");
        const reopened = Probe.rows(Session.project.experiments).find(row => row.name === "first").experiment;
        compareProfile(reopened.measCalcPoints().calc, profile);
        compare(Probe.rows(reopened.linkedStructures).find(row => row.enabled && row.structureId.startsWith("parent_")).structureId, candidates[1].row.structureId, "Reopen retains the normally selected second candidate");
    }
    function test_three_candidate_texture_failure_is_atomic() {
        openPopup("overflow");
        const before = snapshot();
        wave("1/2,0,0");
        const nodes = shownNodes().filter(item => item.opacity > .9);
        verify(nodes.length >= 3, "The whole-change witness selects three identified candidates");
        for (const node of nodes.slice(0, 3))
            press(node);
        press(pcontrol("magnetic.add"));
        verify(!!popup(), "An invalid disabled member refuses the three-candidate batch");
        compare(snapshot(), before, "Validation of every disabled candidate precedes every live mutation");
    }
    function test_type_iv_adp_cell_and_new_atom_edits_complete() {
        openInput("type-iv");
        const structure = Session.project.currentStructure;
        structure.atomSiteAdps.setType(0, "Uani");
        tryCompare(Session.project, "calculating", false, 3000, "The type IV ADP edit publishes its calculation");
        compare(Probe.rows(structure.atomSiteAdps)[0].adpType, "Uani", "A type IV site admits anisotropic displacement through the live edit path");
        compare(Probe.rows(structure.atomSites)[0].wyckoffLetter, "d", "Changing ADP type preserves the independently known mirror letter");
        structure.cell.lengthA.value = 6.3;
        tryCompare(Session.project, "calculating", false, 3000, "A legal cell edit completes before inspecting its site");
        compare(structure.cell.lengthA.value, 6.3, "The type IV orthorhombic a length stays independently editable");
        compare(Probe.rows(structure.atomSites)[0].fractY.value, .25, "Cell editing retains the completed site mirror");
        structure.atomSites.append();
        compare(Probe.rows(structure.atomSites).length, 2, "The normal new-atom action adds one completed type IV site");
        const added = Probe.rows(structure.atomSites)[1];
        verify(/[abcde]/.test(added.wyckoffLetter), "A new type IV atom receives a derived magnetic-table letter");
        verify(Session.save(), "The edited type IV structure saves normally");
        Session.closeProject();
        verify(Session.openProject(inputUrl), "The edited type IV structure reopens normally");
        compare(Probe.rows(Session.project.currentStructure.atomSites)[0].wyckoffLetter, "d", "Reopen retains the completed original mirror letter");
    }
    function renderedBnsRefusal(byName) {
        openInput("type-iv");
        const owner = group("space_group_magn");
        const number = field(owner, ".number_bns", "Number BNS");
        const name = field(owner, ".name_bns", "Name BNS");
        const control = byName ? name : number;
        const structure = Session.project.currentStructure;
        const index = structure.magneticGroupNumbersBns.indexOf("62.442");
        verify(index >= 0, "The real linked BNS controls include the independent grey Pnma entry");
        const before = snapshot();
        choose(control, control.textAt(index));
        compare(snapshot(), before, "Either rendered BNS field refuses a different translation character without changing the project");
        checkA10Refusal(structure.magneticGroupRefusal);
        verify(/62\.452/.test(value(number)), "A refused BNS name edit leaves the linked BNS number unchanged");
    }
    function test_rendered_bns_number_refusal() {
        renderedBnsRefusal(false);
    }
    function test_rendered_bns_name_refusal() {
        renderedBnsRefusal(true);
    }
    function test_a10_refusal_ignores_renamed_and_reused_parent_name() {
        openInput("refusal-reuse", false);
        const project = Session.project;
        const child = project.structureAt(project.structureIndex("parent_62_452"));
        verify(child && child.magnetic, "The fixture retains the magnetic child's original parent-based name");
        project.structureAt(project.structureIndex("parent")).name = "renamed_origin";
        project.structureAt(project.structureIndex("unrelated")).name = "parent";
        verify(project.structureIndex("renamed_origin") >= 0 && project.structureIndex("parent") >= 0, "The original name is reused by another Crystal structure");
        const before = snapshot();
        const index = child.magneticGroupNumbersBns.indexOf("62.442");
        verify(index >= 0 && !child.setMagneticGroup(index), "A different translation character is still refused");
        checkA10Refusal(child.magneticGroupRefusal);
        verify(!/\b(?:parent|unrelated|renamed_origin)\b/.test(child.magneticGroupRefusal), "Neither the renamed origin nor the structure reusing its old name is named in the refusal");
        compare(snapshot(), before, "The refusal preserves the entire project after the renames");
    }
    function test_equivalent_signed_rows_retain_derived_identity() {
        openInput("type-iv");
        const structure = Session.project.currentStructure;
        const before = structure.text.text;
        verify(before.includes("_space_group_symop_magn_operation.xyz"), "The current saved structure text carries the signed operation loop");
        const changed = before.replace(/\bx\s*,\s*y\s*,\s*z\s*,\s*\+?1\b/, "x+1,y,z,+1");
        verify(changed !== before, "The equivalent signed-row edit actually changes an identity representative by an integral translation");
        compare(Session.project.applyText(structure.text.file, changed), "", "The live Text edit accepts an equivalent signed decomposition");
        const after = Session.project.currentStructure;
        compare(after.magneticGroup.number_bns, "62.452", "A verified type IV equivalent signed-row edit retains its BNS identity");
        compare(Probe.rows(after.atomSites)[0].wyckoffLetter, "d", "The equivalent signed-row edit republishes the independent mirror letter");
        compare(Probe.rows(after.atomSites)[0].fractY.value, .25, "The equivalent signed-row edit completes the same exact mirror");
        verify(Session.save(), "The equivalent signed representation saves through the normal writer");
        Session.closeProject();
        verify(Session.openProject(inputUrl), "The equivalent signed representation reopens through the normal loader");
        compare(Session.project.currentStructure.magneticGroup.number_bns, "62.452", "Reopen verifies the signed set instead of comparing operator spellings");
    }
    function test_legacy_grey_fields_obey_current_cell_admission() {
        openInput("unlinked");
        const structure = Session.project.currentStructure;
        verify(structure.setMagnetic(true), "The legacy core kind-switch route constructs the parent's grey group");
        compare(structure.magneticGroup.number_bns, "62.442", "The legacy Pnma grey group retains its established BNS identity");
        const before = snapshot();
        structure.propagationVectors.append();
        const afterAppend = snapshot();
        verify(!structure.propagationVectors.setVector(0, "0,0,1/2"), "A legacy grey structure cannot acquire a half-period k in its existing cell");
        compare(snapshot(), afterAppend, "The grey k refusal preserves the model and its existing Undo history");
        const idx = structure.magneticGroupNumbersBns.indexOf("62.452");
        verify(!structure.setMagneticGroup(idx), "The legacy grey structure cannot gain a doubled magnetic atom set from its BNS field");
        checkA10Refusal(structure.magneticGroupRefusal);
        verify(before.length > 0, "The legacy grey control observes a serialized model before attempted edits");
    }
}
