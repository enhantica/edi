// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0
import EdiOnlineHttpFixture 1.0
import ReportAcceptance 1.0
import EasyApplication.Gui.Style as Style
import "ExampleProjects.js" as Examples
import "RenderedTable.js" as Render
import "CurrentRowColumns.js" as Columns
import "UiInteraction.js" as Ui

Item {
    id: surface
    width: 1200
    height: 1000

    Component {
        id: application
        Main {}
    }

    // Only the marked peaks are supplied here. The real search group owns its
    // sorted rows, selected mark and input handling.
    Item {
        id: markedPeaks
        visible: false
        property bool peakMode: false
        property var peakMarks: [0, 1]
        property var peakCandidates: [{x: 24.0, d: 3.7}, {x: 48.0, d: 1.9}]
        property int selectedMark: -1
        property int hoveredMark: -1
    }

    TestCase {
        id: test
        name: "CurrentRowCatalogue"
        when: windowShown
        property var owner
        property var app
        property var table
        property var popup
        property int theme
        property var originalChart
        property string importedSkill

        function initTestCase() {
            theme = Style.Colors.theme;
            originalChart = AppState.kChart;
            surface.Window.window.width = surface.width;
            surface.Window.window.height = surface.height;
        }

        function cleanup() {
            if (popup?.opened)
                popup.close();
            if (owner?.opened || (app && owner?.visible))
                owner.close();
            if (app && owner)
                tryCompare(Preferences, "dialogShown", false, 2000,
                    "Preferences finishes closing and clears its shared flag before the window is destroyed");
            popup = null;
            owner = null;
            table = null;
            if (app) {
                app.destroy();
                tryVerify(() => !app || !Qt.isQtObject(app), 2000,
                    "The preferences window is destroyed before the next theme");
            }
            app = null;
            if (importedSkill !== "") {
                verify(Session.assistant.removeSkillSource(importedSkill, Session.assistant.skillSourceRevision),
                    "The preferences witness removes the temporary skills source it added");
                importedSkill = "";
            }
            AppState.kChart = originalChart;
            Session.closeProject();
            Style.Colors.theme = theme;
        }

        function definitions() {
            return JSON.parse(SettingsProof.text(Qt.resolvedUrl("../../fixtures/current_row_input/"), "additional.json"));
        }

        function test_input_data() {
            const result = [];
            for (const row of definitions().filter(row => !row.qtCase && !row.offlineAssistant))
                for (const theme of ["light", "dark"])
                    result.push(Object.assign({}, row, {
                        tag: row.table + "-cells-" + theme,
                        dark: theme === "dark"
                    }));
            return result;
        }

        function prepare(data) {
            Style.Colors.theme = data.dark ? Style.Colors.DarkTheme : Style.Colors.LightTheme;
            if (data.fixture) {
                const copy = SettingsProof.copyProject(Probe.repoUrl(data.fixture));
                if (data.table === "magneticFormFactors.list")
                    verify(SettingsProof.write(copy, "structures/cosio.edi", Probe.readFile("tests/fixtures/magnetic_pnma/form-factor-ions.edi")),
                        "The scratch project has independent Ho and Er form-factor rows");
                verify(Session.openProject(copy), "Open the saved fixture for " + data.table + ": " + Session.lastError);
            } else if (data.example) {
                verify(Examples.fixture(Session, data.example), "Open the committed example for " + data.table + ": " + Session.lastError);
            }
            if (data.table === "peak.resolutionTable")
                openProfile();
            const project = Session.project;
            if (data.table === "microstructure.list" || data.table === "magneticReflections.list") {
                verify(project.duplicateStructure(), "The second structure has a distinct identity");
                const links = project.currentExperiment.linkedStructures;
                if (links.count < 2)
                    links.append();
                tryCompare(links, "count", 2, 2000, "Both real structure links are present");
            }
            const experiment = project?.currentExperiment;
            const structure = project?.currentStructure;
            if (data.table === "symmetryModes.list" && !structure.modeFamilies.includes("mag"))
                compare(structure.setModeFamilies(["mag"]), "", "The crystal engine admits magnetic mode amplitudes for the saved structure");
            const props = {};
            if (data.owner)
                props[data.owner] = {project, experiment, structure}[data.owner];
            if (!data.type.endsWith("Dialog") && !data.type.endsWith("Popup"))
                props.width = 1050;
            if (data.table === "kSearch.list")
                AppState.kChart = markedPeaks;
            if (data.table === "chart.kVectors")
                props.project = project;
            if (data.table === "onlineLoad.results")
                props.project = project;
            if (data.table === "magnetic.sites.list") {
                props.allocatedWidth = 1000;
                props.sites = Probe.rows(structure.atomSites).map(row => ({id: row.label, type: row.typeSymbol}));
                props.chosen = [props.sites[0].id];
            }
            if (data.table === "atomSiteMoments.converted") {
                props.options = project.structureViewOptions;
                props.options.momentForm = "spherical";
                compare(props.options.momentForm, "spherical", "The actual Structure view opts into the converted table");
            }
            if (data.table === "microstructure.list") {
                props.rows = experiment.microstructureTable;
                props.prefix = "microstructure";
            }
            if (data.table === "assistant.accounts.list") {
                props.accounts = [
                    {id: "first", provider: "chatgpt", email: "first@example.invalid", active: true, installed: true},
                    {id: "second", provider: "claude", email: "second@example.invalid", active: false, installed: true}
                ];
            }
            if (data.table === "magnetic.list") {
                props.structure = structure;
                props.structureIndex = project.currentStructureIndex;
                props.initialK = "0,0,0";
            }
            if (data.table === "preferences.ai.sources") {
                verify(!Preferences.dialogShown, "The new window starts with Preferences closed");
                app = application.createObject(null, {width: 1200, height: 1000});
                verify(app !== null, "The production window owns the Assistant preferences");
                // Keys and the focus belong to the active window, as for a user.
                app.requestActivate();
                tryCompare(app, "active", true, 5000, "The production window is active before the input");
                openSkillSources();
            } else {
                const component = Qt.createComponent("edi.app", data.type);
                compare(component.status, Component.Ready, component.errorString());
                owner = createTemporaryObject(component, surface, props);
                verify(owner !== null, "Instantiate the production owner " + data.type);
                if (owner.collapsed !== undefined)
                    owner.collapsed = false;
                openTable(data);
            }
            tryVerify(() => table && table.visible && table.enabled && table.count >= 2, 5000,
                "The production table exposes two real delegates: " + data.table
                + " (rows " + (table ? table.count : "missing") + ")");
            table.positionViewAtIndex(0, ListView.Beginning);
            table.forceLayout();
            verify(waitForPolish(table), "The current table viewport settles before pointer input");
        }

        function openTable(data) {
            if (data.table === "instrumentBanks.list") {
                const project = Session.project;
                const file = ApplicationInfo.localPath(Probe.repoUrl("tests/fixtures/instrument_banks/four_banks.irf"));
                const blocks = project.instrumentBlocks(project.currentExperimentGroup);
                const plan = project.planInstrumentLoad(file, blocks);
                verify(!plan.error && plan.banks.length > 1, "The real instrument plan has several destination banks");
                owner.openFor(file, plan);
            } else if (data.table === "magnetic.sites.list") {
                sendClick(owner);
                popup = owner.popup;
            } else if (data.table === "onlineLoad.results") {
                verify(OnlineHttpFixture.attach(owner.search), "Keep COD search on the committed offline transport");
                OnlineHttpFixture.useCodService(Session);
                OnlineHttpFixture.separateJournalResponse();
                owner.openFor("structure", null);
                tryCompare(owner, "opened", true, 2500, "Opening the dialog finishes its journal setup before the search");
                OnlineHttpFixture.clear();
                const body = SettingsProof.fileObservation(Probe.repoUrl("tests/fixtures/online_sources"), "cod_response.json");
                verify(body.exists, "The committed COD response is available");
                OnlineHttpFixture.enqueue(200, String(JSON.parse(body.text).length));
                OnlineHttpFixture.enqueue(200, body.text);
                owner.search.sourceId = "cod";
                owner.search.setField("space_group", "P 21/c");
                owner.search.setField("elements", "Ag");
                owner.search.search();
                tryCompare(owner.search, "busy", false, 3000, "The offline transport finishes the real COD search");
                const requests = OnlineHttpFixture.requests();
                verify(requests.some(url => url.includes("format=count")) && requests.some(url => url.includes("format=json")),
                    "The search reaches both the count and details routes: " + owner.search.message + " " + requests.join(" "));
                verify(owner.search.results.count >= 2, "The committed COD response exposes two matching results: " + owner.search.message + " " + requests.join(" "));
            } else if (typeof owner.open === "function") {
                owner.open();
            }
            if (owner.opened !== undefined)
                tryCompare(owner, "opened", true, 2500, "The actual dialog finishes opening");
            if (popup)
                tryCompare(popup, "opened", true, 2500, "The popup contains the visible table");
            if (data.table === "preferences.online.sources")
                sendClick(findChild(owner, "preferences.tab.projects"));
            if (data.table === "chart.kVectors") {
                owner.searching = false;
                owner.rows = [
                    {rank: 1, k: "0,0,0", label: "Gamma", explained: 2, members: [], misfit: 0.02, parentCells: 1},
                    {rank: 2, k: "0,0,1/2", label: "", explained: 1, members: [], misfit: 0.07, parentCells: 2}
                ];
            }
            if (data.table === "magnetic.list") {
                tryVerify(() => !owner.busy && owner.found !== null, 8000, "The real magnetic analysis delivers its group candidates");
                owner.listMode = true;
            }
            table = owner.objectName === data.table ? owner : findChild(popup?.contentItem ?? owner, data.table);
        }

        function openProfile() {
            const directory = SettingsProof.emptyDirectory();
            const source = "tests/fixtures/instrument_resolution/fullprof/res5-table/";
            for (const name of ["case.pcr", "pearl-table.irf"])
                verify(SettingsProof.write(directory, name, Probe.readFile(source + name)), "Stage the real FullProf resolution input " + name);
            const observations = Array.from({length: 10}, (_, i) => (3001 + 3 * i) + " " + (10 + i) + " 1");
            verify(SettingsProof.write(directory, "case.dat", "! heading\n".repeat(6) + observations.join("\n") + "\n"),
                "The isolated FullProf project has the required observed points");
            verify(Session.openProject(Qt.resolvedUrl(String(directory) + "/case.pcr")), "The FullProf profile loads through ordinary Open: " + Session.lastError);
            verify(Session.project.currentExperiment.resolutionTable, "The imported file selects the real tabulated resolution");
        }

        function openSkillSources() {
            const directory = SettingsProof.emptyDirectory();
            verify(SettingsProof.write(directory, "table-witness/SKILL.md", "---\nname: table-witness\ndescription: An inert local table fixture\n---\nTable fixture.\n"),
                "The second skill source is an isolated local collection");
            const token = Session.assistant.beginSkillSourceSelection();
            verify(token !== "", "The assistant opens its actual source chooser: " + Session.assistant.skillSourceError);
            verify(Session.assistant.addSkillSource(token, directory),
                "The assistant admits the local source: " + Session.assistant.skillSourceError);
            const added = Probe.rows(Session.assistant.skillSources).find(row => !row.builtin && row.path === ApplicationInfo.localPath(directory));
            verify(added && added.id, "The exact added source is exposed by the production model");
            importedSkill = added.id;
            Ui.click(this, Probe, app, "appBar.button.preferences");
            owner = findChild(app, "preferences");
            verify(owner !== null, "The app's preferences dialog owns its Assistant sources");
            tryCompare(owner, "opened", true, 2000, "Preferences has finished opening before selecting a tab");
            sendClick(findChild(owner, "preferences.tab.aiAssistance"));
            table = findChild(owner, "preferences.ai.sources");
        }

        function sendClick(item) {
            verify(item && item.enabled && item.Window.window, "The real input target is enabled and attached");
            Ui.scrollIntoView(item);
            let point;
            tryVerify(() => (point = Ui.clickPoint(item)) !== null, 2500, "The target has a pointer point in the production viewport");
            const root = item.Window.window.contentItem;
            const at = item.mapToItem(root, point.x, point.y);
            let delay = 0;
            for (let parent = item.parent; parent; parent = parent.parent)
                if (typeof parent.pressDelay === "number")
                    delay = Math.max(delay, parent.pressDelay + 1);
            mouseClick(root, at.x, at.y, Qt.LeftButton, Qt.NoModifier, delay);
        }

        function cell(index) {
            let item;
            tryVerify(() => {
                const row = table.itemAtIndex(index);
                item = row && Render.descendants(row).find(child => child.marksCurrentRow === true && child.visible);
                return item && Ui.exposed(item);
            }, 2000, "Row " + index + " exposes its actual number cell in " + table.objectName);
            return item;
        }

        function marked(index) {
            tryCompare(table, "markerRow", index, 2000, "The real input marks the addressed row");
            const row = table.itemAtIndex(index);
            tryVerify(() => {
                const bars = Render.descendants(table).filter(item => item.objectName === "currentRowBar" && item.visible && item.opacity > 0);
                return row && bars.length === 1 && Math.abs(bars[0].mapToItem(row, 0, 0).y) < 0.5;
            }, 2000, "Exactly one visible marker is aligned with the addressed row");
            const number = cell(index);
            tryVerify(() => number.font.bold && String(number.color) === String(Style.Colors.themeAccent),
                2000, "The marked row number becomes bold in the accent colour");
        }

        function checkNumberColumns() {
            for (const index of [0, 1]) {
                const row = table.itemAtIndex(index);
                verify(row !== null, "The real row is laid out before checking its numeric cells");
                compare(Columns.numericErrors(table, row).join("; "), "",
                    "Every visible numeric editor is under its own column in " + table.objectName);
            }
        }

        function checkRowClick(tableName) {
            const data = definitions().find(row => row.table === tableName);
            verify(data && data.qtCase, "The click has a separately collected table case");
            prepare(data);
            checkNumberColumns();
            sendClick(cell(1));
            compare(table.currentIndex, 1, "The production view received the click on the second row");
            tryCompare(table, "markerRow", 1, 2000, "A click on the second row must move the current-row marker");
            marked(1);
        }

        function test_click_marks_instrument_bank() {
            checkRowClick("instrumentBanks.list");
        }

        function test_click_marks_bond_rule() {
            checkRowClick("geom.bondRules");
        }

        function test_click_marks_bond() {
            checkRowClick("geom.bonds");
        }

        function test_input(data) {
            prepare(data);
            checkNumberColumns();
            if (data.table === "onlineLoad.results") {
                OnlineHttpFixture.clear();
                for (const index of [1, 0, 1]) {
                    // This row action starts a load. Use an offline refusal to keep
                    // the dialog and both results visible for the next input.
                    OnlineHttpFixture.enqueue(503, "");
                    const row = table.itemAtIndex(index);
                    const id = findChild(row, "onlineLoad.id." + index).text;
                    sendClick(cell(index));
                    marked(index);
                    tryVerify(() => OnlineHttpFixture.requests().some(url => url.includes("/" + id + ".cif")),
                        2000, "Clicking this numbered result requests its own CIF: " + id);
                    tryCompare(owner.search, "busy", false, 2000, "The offline load refusal settles before the next row");
                    OnlineHttpFixture.clear();
                }
                // The result row's click is a Load command, not the table's focus action.
                table.forceActiveFocus();
                keyClick(Qt.Key_Up);
                marked(0);
                keyClick(Qt.Key_Down);
                marked(1);
                compare(OnlineHttpFixture.requests().length, 0, "Moving the marker with arrows does not load a result");
                return;
            }
            if (data.table === "tutorials.list") {
                const row = table.itemAtIndex(0);
                const button = findChild(row, "tutorials.open." + row.exampleId);
                const requested = createTemporaryObject(signalSpy, surface, {target: AppState, signalName: "tutorialRequested"});
                verify(requested.valid, "The chooser publishes the exact requested tutorial");
                compare(table.markerRow, -1, "The chooser has a launch action instead of a current row");
                sendClick(button);
                tryCompare(requested, "count", 1, 1500, "One click requests one tutorial");
                compare(requested.signalArguments[0][0].id, row.exampleId);
                tryCompare(owner, "opened", false, 1500, "A chosen tutorial closes the passive list");
                owner.open();
                tryCompare(owner, "opened", true, 1500, "The same chooser reopens before keyboard input");
                const next = table.itemAtIndex(1);
                const second = findChild(next, "tutorials.open." + next.exampleId);
                verify(second && second.enabled && Ui.exposed(second), "A different tutorial has an exposed launch button");
                second.forceActiveFocus();
                keyClick(Qt.Key_Space);
                tryCompare(requested, "count", 2, 1500, "Space requests exactly one different tutorial");
                compare(requested.signalArguments[1][0].id, next.exampleId);
                compare(table.markerRow, -1, "The chooser keeps launch separate from row marking");
                return;
            }
            if (data.table === "assistant.accounts.list") {
                const row = table.itemAtIndex(1);
                const radio = findChild(row, "assistant.switchAccount");
                const requested = createTemporaryObject(signalSpy, surface, {target: radio, signalName: "clicked"});
                verify(requested.valid, "The second account has its own action");
                sendClick(radio);
                compare(requested.count, 1, "The click reaches the requested account's radio");
                tryCompare(radio, "activeFocus", true, 1000, "The account action receives keyboard focus");
                keyClick(Qt.Key_Space);
                compare(requested.count, 2, "Space reaches the same account action once");
                compare(table.markerRow, 0, "The existing active account remains marked until the backend switches");
                compare(table.selectedIndexes.length, 0, "The account radio is an action, independent of list selection");
                return;
            }
            sendClick(cell(1));
            marked(1);
            sendClick(cell(0));
            marked(0);
            sendClick(cell(1));
            marked(1);
            tryCompare(table, "activeFocus", true, 1000, "The clicked table receives the next key without forced focus");
            keyClick(Qt.Key_Up);
            marked(0);
            keyClick(Qt.Key_Down);
            marked(1);
            if (data.table === "propagationVectors.list") {
                const vector = findChild(table.itemAtIndex(0), "propagationVector.vector.0");
                verify(vector !== null, "The first row has its named vector editor");
                compare(Columns.namedError(table, vector, "parent_propagation_vector.kxkykz"), "",
                    "The vector editor appears under its own heading before real input");
                sendClick(vector);
                marked(0);
                tryVerify(() => Render.descendants(vector).some(item => item.activeFocus && item.cursorVisible),
                    1500, "The same click enters the actual propagation-vector editor");
            }
        }
    }

    Component {
        id: signalSpy
        SignalSpy {}
    }
}
