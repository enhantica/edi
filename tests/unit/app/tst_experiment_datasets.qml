// SPDX-License-Identifier: BSD-3-Clause
import "../../fixtures/projects/ExampleRoots.js" as ExampleRoots
import QtQuick
import QtQuick.Controls
import QtQuick.Templates as T
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import EasyApplication.Gui.Style as Style
import "RenderedTable.js" as Render
import "UiInteraction.js" as Ui
import "TooltipSettings.js" as TooltipSettings

TestCase {
    id: test
    name: "ExperimentDatasets"
    when: windowShown
    property var app
    property string oldTooltips
    property int oldDelay

    readonly property string single: "pd-xray-cwl_pbso4-lab"
    readonly property string multi: "pd-neut-tof_ncaf-wish-5bank_start-5"
    readonly property string mixed: "pd-neut-xray-cwl_pbso4-d1a-lab"
    readonly property string magnetic: "pd-neut-cwl_cosio-d20_2k"
    readonly property var banks: ["wish_1_10", "wish_2_9", "wish_3_8", "wish_4_7", "wish_5_6"]
    readonly property var experimentTypes: ["Sample form", "Beam mode", "Probe", "Scattering type", "Dimensionality", "Polarisation"]

    FontMetrics { id: headingMetrics }

    Component {
        id: application
        Main {}
    }

    function init() {
        oldTooltips = TooltipSettings.level(Preferences);
        oldDelay = Preferences.toolTipDelay;
        TooltipSettings.setLevel(Preferences, "All");
        Preferences.toolTipDelay = 0;
        app = application.createObject(null, {
            visible: true
        });
        verify(app !== null, "Dataset acceptance runs the production Main window");
        // Main restores the last window size while it is created. Set this suite's canvas afterwards.
        app.width = 1490;
        app.height = 900;
        tryCompare(app.contentItem, "width", 1490, 3000, "The dataset fixtures begin with their wide layout");
    }

    function cleanup() {
        Session.closeProject();
        if (app)
            app.destroy();
        app = null;
        TooltipSettings.setLevel(Preferences, oldTooltips);
        Preferences.toolTipDelay = oldDelay;
    }

    function open(source, page) {
        verify(Session.openProject(source), "The application opens the authored project: " + Session.lastError);
        tryVerify(() => app.pagesBuilt > 0 && app.pagesBuilt === app.pagesWanted, 5000, "The real workflow pages are ready before the acceptance actions");
        Ui.click(test, Probe, app, "appBar.tab." + page);
        return Ui.page(app);
    }

    function project(caseId) {
        return ExampleRoots.fixedUrl(caseId + "/project");
    }

    function exposed(root, name) {
        let control;
        tryVerify(() => (control = Ui.find(root, name, true)) !== null, 1500, "The production workflow exposes " + name);
        Ui.scrollIntoView(Ui.target(control));
        verify(waitForPolish(app.contentItem), "The observed control finishes layout: " + name);
        return control;
    }

    function clickItem(item) {
        Ui.scrollIntoView(item);
        verify(waitForPolish(app.contentItem), "The input target finishes layout");
        const point = Ui.clickPoint(item);
        verify(point !== null, "The original control is in the viewport before clicking");
        mouseClick(item, point.x, point.y);
    }

    function headers(table) {
        return Render.texts(table.headerItem)
            .filter(item => Render.glyphInk(item, table, headingMetrics, item.text, true)?.paints)
            .map(item => item.text);
    }

    function rowAt(table, index) {
        table.positionViewAtIndex(index, ListView.Contain);
        let row;
        tryVerify(() => (row = table.itemAtIndex(index)) !== null, 1500, "The requested table row is actually rendered");
        return row;
    }

    function unfittedMark(row, name) {
        const cell = exposed(row, name);
        const items = Render.descendants(cell);
        verify(items.some(item => item instanceof Rectangle && item.visible && item.width > 0 &&
            item.width === item.height && item.radius === item.width / 2 &&
            item.border.width > 0 && item.color.a === 0),
            "An unfitted row shows a hollow circle in the Fitted column: " + name);
        verify(items.every(item => !(item instanceof T.AbstractButton) &&
            (!(item instanceof MouseArea) || item.acceptedButtons === Qt.NoButton) &&
            Array.from(item.data || []).every(handler => !(handler instanceof TapHandler) || !handler.enabled)),
            "The Fitted mark does not accept clicks: " + name);
        return cell;
    }

    function caption(text) {
        return text.replace(/\s*[…▾]+\s*$/u, "").trim();
    }

    function chips(root) {
        return Render.descendants(root).filter(item => item.visible && item.width > 0 && item.radius > 0 && typeof item.label === "string" && item.label && Render.texts(item).some(text => text.text === item.label));
    }

    function caret(root) {
        const glyphs = ["▾", "▼", Style.Fonts.icon("fa-solid:caret-down").text, Style.Fonts.icon("ed:caret-down").text];
        return Render.texts(root).find(item => glyphs.includes(item.text));
    }

    function test_experiment_table_data() {
        return [
            {
                tag: "single",
                source: project(single),
                rows: 1,
                counts: ["×1"]
            },
            {
                tag: "five-banks",
                source: project(multi),
                rows: 1,
                counts: ["5 banks"]
            },
            {
                tag: "mixed",
                source: project(mixed),
                rows: 2,
                counts: ["×1", "×1"]
            }
        ];
    }

    function test_experiment_table(data) {
        const page = open(data.source, "experiment");
        const table = exposed(page, "experiments.list");
        // The table's last column is inside it once the sidebar has its width.
        tryVerify(() => headers(table).length === 5, 3000, "Every Experiments header is drawn inside the table");
        compare(headers(table), ["Fitted", "Name", "Type", "Datasets", "Instrument file"], "Experiment headers are separate and follow the approved column order");
        compare(table.count, data.rows, "There is one Experiments row per measurement setup");
        for (let index = 0; index < data.rows; ++index) {
            const row = rowAt(table, index);
            const rendered = Render.texts(row);
            const number = rendered.find(item => item.text === String(index + 1));
            verify(number, "Each Experiment row starts with its number");
            const fit = unfittedMark(row, "experiments.fit." + index);
            const count = chips(row).find(item => item.label === data.counts[index]);
            verify(count, "Each setup displays its own dataset or bank count chip");
            const positions = [number, exposed(row, "experiments.color." + index), fit, exposed(row, "experiments.name." + index), exposed(row, "experiments.type." + index), count, exposed(row, "experiments.remove." + index)].map(item => item.mapToItem(row, 0, 0).x);
            verify(positions.every((x, i) => i === 0 || x > positions[i - 1]), "The rendered row keeps number, colour, Fitted, Name, Type, Datasets and remove in column order");
        }
        compare(exposed(page, "experiments.load").text, "Load experiment", "The experiment group names what it loads");
        if (data.tag === "single") {
            verify(!visibleDatasetGroup(page), "A one-dataset experiment needs no separate Datasets group");
            const band = exposed(page, "mainArea.blockSelectorRow");
            compare(blockSelectors(band).map(item => item.blockKind), ["experiment"], "A one-dataset experiment keeps just its experiment selector");
        }
    }

    function visibleDatasetGroup(page) {
        return Render.descendants(page).find(item => item.visible && item.contentItem && /^Datasets( \(\d+\))?$/.test(item.title || ""));
    }

    function datasetGroup(page) {
        let group;
        tryVerify(() => !!(group = visibleDatasetGroup(page)), 1500, "A multi-dataset experiment has a Datasets group below Experiments");
        const experiments = exposed(page, "experiments.list");
        verify(group.mapToItem(page, 0, 0).y >= experiments.mapToItem(page, 0, experiments.height).y, "The Datasets group starts below the Experiments table");
        if (group.collapsed)
            clickItem(group.titleArea);
        return group;
    }

    function datasetTable(group) {
        let table;
        tryVerify(() => {
            table = Render.descendants(group.contentItem).find(item => item.visible && item.sourceModel && item.headerItem);
            return !!table;
        }, 1500, "The Datasets group renders its own table");
        return table;
    }

    function assertDatasetGroup(page, names, count) {
        const group = datasetGroup(page);
        const table = datasetTable(group);
        compare(headers(table).slice(0, 3), ["Fitted", "Name", "Data file"], "Dataset headers cover Fitted, Name and Data file in that order");
        compare(table.count, count, "The Datasets table is scoped to the current experiment");
        names.forEach((name, index) => {
            const row = rowAt(table, index);
            verify(Render.texts(row).some(item => item.text === name), "The dataset retains its own authored name: " + name);
            unfittedMark(row, "datasets.fit." + index);
            verify(caret(row) !== undefined, "Each dataset file exposes the dropdown caret");
        });
        const tableItems = new Set(Render.descendants(table));
        const buttons = Render.descendants(group.contentItem).filter(item => item.visible && item instanceof T.AbstractButton && !tableItems.has(item));
        compare(buttons.map(item => caption(item.text)), ["Load data"], "The Datasets group offers exactly one group action");
        verify(Math.abs(buttons[0].width - table.width) < table.width / 100, "Load data spans the same width as the datasets table");
        verify(caret(buttons[0]) !== undefined, "The Load data group button opens through a caret");
        return table;
    }

    function ordinaryWish() {
        const source = SettingsProof.copyProject(project(multi));
        const file = "experiments/wish.edi";
        const data = SettingsProof.text(source, file);
        const declaration = /^_edi\.dataset_id wish\r?\n/gm;
        compare((data.match(declaration) || []).length, banks.length, "The source declares the same dataset once per bank before making the unlabelled control");
        verify(SettingsProof.write(source, file, data.replace(declaration, "")), "The control packs the same five measured patterns as five independent datasets");
        return source;
    }

    function assertBankedWish(page) {
        const project = Session.project;
        compare(exposed(page, "experiments.list").count, 1, "The application shows one WISH setup");
        compare(project.datasets.count, 1, "WISH has one measured dataset");
        compare(project.datasets.text(0, "name"), "wish", "The shared dataset retains its authored name");
        verify(!visibleDatasetGroup(page), "The single dataset needs no separate Datasets table");
        const band = exposed(page, "mainArea.blockSelectorRow");
        const boxes = blockSelectors(band);
        compare(boxes.map(item => item.blockKind), ["bank"], "One setup and one banked dataset need only the bank selector");
        const selector = boxes[0];
        compare(selector.count, banks.length, "The selector exposes all five authored banks");
        clickItem(exposed(selector, "mainArea.series.bank.box"));
        tryCompare(selector.popup, "opened", true, 1500, "The bank selector opens its real list");
        const popup = selector.popup.contentItem;
        for (const [index, name] of banks.entries()) {
            const line = exposed(popup, "mainArea.series.bank.entry." + index);
            verify(line.segments.some(segment => segment.text === name), "The bank choices keep the authored ID in order: " + name);
            verify(!line.segments.some(segment => segment.text === "wish.edi"), "The bank selector leaves file names out of its choices");
        }
        clickItem(exposed(popup, "mainArea.series.bank.entry.1"));
        tryCompare(selector.popup, "opened", false, 1500, "Choosing a bank closes its list");
        tryCompare(project, "currentBank", 1, 2000, "Pointer input selects the requested bank");
        compare(project.currentExperiment.name, banks[1], "The chart targets the selected bank's block");
        compare(project.currentDatasetIndex, 0, "Bank selection keeps the same dataset");
    }

    function test_wish_dataset_group() {
        const page = open(ordinaryWish(), "experiment");
        assertDatasetGroup(page, banks, banks.length);
    }

    function test_app_save_and_reopen_keeps_wish_datasets() {
        open(project(multi), "experiment");
        const target = Probe.scratchProjectUrl();
        verify(target.toString() !== "", "The application save gets its own empty destination");
        verify(Session.saveAs(target), "The real app writes a copy of the experiment and its banks: " + Session.lastError);
        const file = "experiments/wish.edi";
        const savedFiles = Object.keys(SettingsProof.projectBytes(target)).filter(path => path.startsWith("experiments/") && path.endsWith(".edi"));
        compare(savedFiles, [file], "Save keeps all WISH banks in one physical experiment file");
        const content = SettingsProof.text(target, file);
        const blocks = content.split(/\r?\ndata_/).map((block, index) => index === 0 ? block : "data_" + block);
        compare(blocks.map(block => block.split(/\r?\n/, 1)[0]), banks.map(bank => "data_" + bank), "Save preserves all five bank block IDs in order");
        for (const block of blocks)
            compare(block.match(/^_edi\.dataset_id [^\r\n]+/gm), ["_edi.dataset_id wish"], "Each saved bank declares the shared dataset exactly once");
        Session.closeProject();
        assertBankedWish(open(target, "experiment"));
    }

    function appDialog(predicate) {
        return Render.descendants(Ui.windowRoot(app)).filter(item => item.objectName === "tutorial.dialogOwner").map(item => item.owner).find(dialog => dialog.opened && predicate(dialog));
    }

    function dialog(title) {
        let popup;
        tryVerify(() => (popup = appDialog(item => item.title === title)) !== undefined, 1500, "The genuine action opens the app dialog " + title);
        return popup;
    }

    function fields(popup) {
        return Render.descendants(popup.contentItem).filter(item => item.visible && typeof item.token === "string" && typeof item.label === "string" && item.options !== undefined);
    }

    function fieldLabels(popup) {
        return fields(popup).map(field => {
            const title = field.children.find(item => item.visible && item.text === field.label && item.width > 0);
            verify(title && field.background, "The selector has a rendered title and a field box: " + field.label);
            const left = title.mapToItem(field.background, title.leftPadding || 0, 0).x;
            fuzzyCompare(left, 0, 0.01, "The selector title starts flush with its field box: " + field.label);
            return field.label.replace(/^Neutron Polarisation$/i, "Polarisation");
        });
    }

    readonly property var typeTagsByField: ({
        "Sample form": {
            "powder": "pd",
            "single crystal": "sc"
        },
        "Beam mode": {
            "constant wavelength": "cwl",
            "time-of-flight": "tof"
        },
        "Probe": {
            "neutron": "neut",
            "xray": "xray"
        },
        "Scattering type": {
            "bragg": "Bragg",
            "total": "total"
        }
    })
    readonly property var fixedExperimentTags: ({
        "Dimensionality": "1d",
        "Polarisation": "unpol"
    })
    readonly property color experimentTypeInk: "#0168a6"

    function assertChipStyle(chip, ink, isDefault, context) {
        // The dark chip base is a regression pin for light-text contrast.
        const base = Style.Colors.isDarkPalette ? "#262626" : "#ffffff";
        const border = Qt.rgba(ink.r, ink.g, ink.b, 0.35);
        const fill = isDefault ? Qt.tint(base, Qt.rgba(ink.r, ink.g, ink.b, 0.13)) : base;
        compare(chip.border.width, 1, "Every chip has a one-pixel border: " + context);
        compare(chip.border.color, border, "The chip border uses its label colour at 35% opacity: " + context);
        compare(chip.color, fill, (isDefault ? "A default chip tints its opaque base with 13% label colour: " :
                                             "An alternate chip keeps its opaque base colour: ") + context);
    }

    function optionTag(root, field, token, optionText, index = -1) {
        const context = field.label + " / " + token;
        const name = field.objectName + (index < 0 ? ".tag" : ".option." + index + ".tag");
        const tags = chips(root);
        compare(tags.length, 1, "Each type choice shows one visible chip with a rendered label: " + context);
        const tag = tags[0];
        compare(tag.objectName, name, "The shown value or its indexed menu row owns the chip: " + context);
        const spellings = typeTagsByField[field.label];
        if (spellings) {
            compare(tag.label, spellings[token], "The choice uses the approved table tag for its token: " + context);
        } else
            compare(tag.label, fixedExperimentTags[field.label.replace(/^Neutron Polarisation$/i, "Polarisation")], "A fixed choice uses its approved tag: " + context);
        const tagText = Render.texts(tag).find(item => item.text === tag.label);
        const defaultLabels = ["pd", "neut", "cwl", "Bragg", "1d", "unpol"];
        const tagItems = Render.descendants(tag);
        const caption = Render.texts(index < 0 ? field.contentItem : root).find(item => !tagItems.includes(item) && item.text.replace(/<\/?font\b[^>]*>/g, "") === optionText);
        verify(caption, "The tag is accompanied by separate visible option text: " + context);
        verify(tag.mapToItem(root, tag.width, 0).x <= caption.mapToItem(root, caption.leftPadding || 0, 0).x,
               "The option tag sits entirely to the left of the option text: " + context);
        if (root.enabled) {
            compare(tagText.color, experimentTypeInk, "An enabled selector uses the experiment group's light tag colour: " + context);
        } else {
            const disabledInk = Style.Colors.themeForegroundDisabled;
            const inlineColour = caption.text.match(/<font\s+color="([^"]+)">/);
            if (inlineColour) {
                verify(caption.textFormat !== Text.PlainText, "The disabled caption renders its inline colour: " + context);
                compare(inlineColour[1], String(disabledInk), "A disabled menu choice uses the app's disabled colour for its rendered caption: " + context);
            } else {
                tryCompare(caption, "color", disabledInk, 1500, "A disabled selector uses the app's disabled colour for the option text: " + context);
            }
            tryCompare(tagText, "color", disabledInk, 1500, "A disabled selector uses the same disabled colour for its tag label: " + context);
        }
        assertChipStyle(tag, tagText.color, defaultLabels.includes(tag.label), context);
        return tag;
    }

    function shownOptionTag(field) {
        return optionTag(field, field, field.token, field.displayText);
    }

    function optionEntry(field, index) {
        let entry;
        tryVerify(() => {
            entry = Render.descendants(field.popup.contentItem).find(item => item.visible && item.index === index && item instanceof T.AbstractButton);
            return !!entry;
        }, 1500, "The open list renders the option at index " + index + " for " + field.label);
        return entry;
    }

    function openOptionList(field) {
        clickItem(field);
        tryCompare(field.popup, "opened", true, 1500, "The selector opens its real option list: " + field.label);
    }

    function checkTypeOptions(popup, inspectLists) {
        const shown = [];
        for (const field of fields(popup)) {
            const tag = shownOptionTag(field);
            if (typeTagsByField[field.label])
                shown.push(tag.label);
            if (!inspectLists || !field.enabled)
                continue;
            openOptionList(field);
            let firstColumn;
            for (let index = 0; index < field.options.count; ++index) {
                const token = field.options.tokenAt(index);
                const entry = optionEntry(field, index);
                const option = optionTag(entry, field, token, field.options.labelOf(token), index);
                const column = option.mapToItem(field.popup.contentItem, 0, 0).x;
                if (index === 0)
                    firstColumn = column;
                fuzzyCompare(column, firstColumn, 0.0001, "The open list aligns tags in one column: " + field.label + " / " + token);
            }
            field.popup.close();
            tryCompare(field.popup, "visible", false, 1500, "The option list closes before checking the next selector");
        }
        return shown;
    }

    function checkTypeCell(type, shown) {
        const spellings = Object.values(typeTagsByField);
        const tableTags = chips(type).filter(tag => spellings.some(values => Object.values(values).includes(tag.label)));
        compare(tableTags.map(tag => tag.label).sort(), shown.sort(), "The Experiments Type cell shows the same labels as the selected options");
        for (const tag of tableTags) {
            const label = Render.texts(tag).find(item => item.text === tag.label);
            compare(label.color, experimentTypeInk, "The Experiments Type cell uses the experiment group's light tag colour: " + tag.label);
        }
    }

    function test_create_type_option_labels_data() {
        return [
            {
                tag: "sample-form",
                label: "Sample form",
                token: "single crystal"
            },
            {
                tag: "beam-mode",
                label: "Beam mode",
                token: "time-of-flight"
            },
            {
                tag: "probe",
                label: "Probe",
                token: "xray"
            }
        ];
    }

    function test_create_type_option_labels(data) {
        const original = Style.Colors.theme;
        try {
            Style.Colors.theme = Style.Colors.LightTheme;
            const page = open(project(single), "experiment");
            const table = exposed(page, "experiments.list");
            const index = table.count;
            Ui.click(test, Probe, app, "experiments.create");
            const popup = dialog("Create experiment");
            compare(fieldLabels(popup), experimentTypes, "Create experiment exposes each type selector");
            checkTypeOptions(popup, true);
            const field = fields(popup).find(item => item.label === data.label);
            verify(field.token !== data.token, "This witness starts from a different choice: " + data.label);
            choose(field, data.token);
            tryCompare(field, "token", data.token, 1500, "Choosing the alternative changes the shown option: " + data.label);
            const selected = checkTypeOptions(popup, false);
            const ok = findChild(popup.footer, "experiments.createDialog.create");
            verify(ok && ok.visible, "The Create dialog exposes its own Create button (ADR-0149)");
            tryCompare(ok, "enabled", true, 2000, "The selected experiment type can be simulated with its valid instrument values");
            clickItem(ok);
            tryCompare(table, "count", index + 1, 2000, "Creating the selected type adds an Experiment row");
            checkTypeCell(exposed(rowAt(table, index), "experiments.type." + index), selected);
        } finally {
            Style.Colors.theme = original;
        }
    }

    function test_edit_type_option_labels_data() {
        return [
            {
                tag: "editable",
                source: "sc-neut-cwl_tb2ti2o7-heidi_simulation",
                inspectLists: true
            },
            {
                tag: "measured",
                source: "pd-neut-cwl_cosio-d20",
                inspectLists: false
            }
        ];
    }

    function test_edit_type_option_labels(data) {
        const original = Style.Colors.theme;
        try {
            Style.Colors.theme = Style.Colors.LightTheme;
            const page = open(project(data.source), "experiment");
            const row = rowAt(exposed(page, "experiments.list"), 0);
            const type = exposed(row, "experiments.type.0");
            clickItem(type);
            const popup = dialog("Experiment type");
            compare(fieldLabels(popup), experimentTypes, "Experiment type exposes each type selector");
            checkTypeCell(type, checkTypeOptions(popup, data.inspectLists));
            if (data.tag === "measured") {
                const locked = fields(popup).slice(0, 4);
                verify(locked.every(field => !field.enabled), "Measured data disables the four selectors whose values it determines");
                Style.Colors.theme = Style.Colors.DarkTheme;
                for (const field of locked)
                    shownOptionTag(field);
            }
        } finally {
            Style.Colors.theme = original;
        }
    }

    function test_create_experiment_sections() {
        const page = open(project(single), "experiment");
        const count = exposed(page, "experiments.list").count;
        Ui.click(test, Probe, app, "experiments.create");
        const popup = dialog("Create experiment");
        compare(fieldLabels(popup), experimentTypes, "Create experiment presents all six type selectors in order");
        // Each heading is a bold title, with a note after it where the section has one (ADR-0017).
        const sections = Render.texts(popup.contentItem).map(item => /^<b>([^<]+)<\/b>/.exec(item.text)?.[1]).filter(Boolean);
        compare(sections, ["Type", "Instrument", "Data"], "Create experiment shows the sections Type, Instrument and Data in this order");
        const buttons = Render.descendants(popup.contentItem).filter(item => item instanceof T.AbstractButton && item.visible);
        for (const label of ["Load data", "Load instrument file"])
            verify(buttons.some(item => caption(item.text) === label), "The optional create action is named " + label);
        const ok = Ui.find(popup.footer, "experiments.createDialog.create", true);
        verify(ok && ok.enabled, "Both file loads are optional for a simulated experiment");
        clickItem(ok);
        tryCompare(exposed(page, "experiments.list"), "count", count + 1, 2000, "Accepting without uploads adds one experiment");
        verify(Session.project.currentExperiment.calculationOnly, "A new experiment without observations simulates");
        const table = exposed(page, "experiments.list");
        const newRow = rowAt(table, count);
        const loadCells = Render.descendants(newRow).filter(item => item.visible && /^experiments\.load(Data|Instrument)\./.test(item.objectName));
        compare(loadCells.length, 2, "Empty Datasets and Instrument file use two separate Load cells");
        verify(loadCells.every(item => item.text === "Load"), "Each empty file cell says Load");
        verify(!chips(newRow).some(chip => /^×[0-9]+$/.test(chip.label)),
               "A newly simulated experiment with a Load… Datasets cell has no measured dataset count");
        verify(loadCells.every(item => caret(item) !== undefined), "The two empty file menus each have a caret");
    }

    function test_measured_type_cell_opens_locked_selectors() {
        const page = open(project("pd-neut-cwl_cosio-d20"), "experiment");
        const row = rowAt(exposed(page, "experiments.list"), 0);
        const type = exposed(row, "experiments.type.0");
        const tags = chips(type);
        compare(tags.map(item => item.label), ["pd", "neut", "cwl", "Bragg"], "The measured neutron row has four ordered Type chips");
        const indicator = caret(type);
        verify(indicator !== undefined, "The caret belongs to the Type cell");
        const last = tags[tags.length - 1];
        const gap = indicator.mapToItem(type, 0, 0).x - last.mapToItem(type, last.width, 0).x;
        verify(gap >= 0 && gap < indicator.width, "The Type caret immediately follows its final chip");
        mouseMove(type, type.width / 2, type.height / 2);
        tryVerify(() => Render.texts(Ui.windowRoot(app)).some(item => item.text === "Change type"), 1500, "Hovering over the Type row shows Change type");
        clickItem(type);
        const popup = dialog("Experiment type");
        compare(fieldLabels(popup), experimentTypes, "Experiment type repeats the six type selectors");
        verify(fields(popup).slice(0, 4).every(item => !item.enabled), "Measured data locks the four selectors whose values it determines");
    }

    function test_create_structure_selectors() {
        const page = open(project(single), "structure");
        compare(exposed(page, "structures.load").text, "Load structure", "The structure group names what it loads");
        Ui.click(test, Probe, app, "structures.create");
        const popup = dialog("Create structure");
        compare(fieldLabels(popup), ["Structure", "Calculation"], "Create structure exposes the two choices shared with the table");
        verify(fields(popup).every(item => item.enabled), "Each create-structure selector is available before creating the structure");
        const structure = exposed(popup.contentItem, "structures.createDialog.type.structure").options;
        compare(Array.from({
            length: structure.count
        }, (_, i) => structure.tokenAt(i)).sort(), ["crystal", "magnetic"], "Create structure can choose crystal or magnetic");
        const calculationField = exposed(popup.contentItem, "structures.createDialog.type.calculation");
        const calculation = calculationField.options;
        compare(Array.from({
            length: calculation.count
        }, (_, i) => calculation.tokenAt(i)).sort(), ["le_bail", "pawley", "rietveld"], "The popup offers the three approved calculation methods");
        choose(calculationField, "pawley");
        tryCompare(calculationField, "token", "pawley", 2000, "The chosen method reaches its popup field");
        tryCompare(calculationField.popup, "visible", false, 2000, "The choice list releases the Create dialog");
        const before = Session.project.structures.count;
        popup.accept();
        tryCompare(Session.project.structures, "count", before + 1, 2000,
                   "Confirming the popup creates exactly one structure");
        compare(Session.project.currentStructure.calcMethod, "pawley",
                "The actual Calculation selector writes the chosen method into the new structure");
    }

    function choose(field, token) {
        const index = field.options.indexOf(token);
        verify(index >= 0 && field.enabled, "The type popup offers this enabled choice: " + token);
        openOptionList(field);
        clickItem(optionEntry(field, index));
    }

    function openModesMenu(cell, target) {
        clickItem(target);
        const menu = findChild(cell, cell.objectName + ".menu");
        verify(menu instanceof T.Menu, "The Modes cell owns a drop-down menu");
        tryCompare(menu, "opened", true, 1500, "Clicking the Modes cell or its caret opens the menu");
        verify(appDialog(() => true) === undefined, "The Modes menu opens without a separate dialog");
        return menu;
    }

    function test_structure_conversion_asks_and_one_undo_restores_it() {
        const page = open(project(magnetic), "structure");
        const row = rowAt(exposed(page, "structures.list"), 0);
        const structure = Session.project.currentStructure;
        verify(structure.magnetic, "The committed magnetic example starts with a magnetic structure");
        const modeCell = exposed(row, "structures.modes.0");
        const modes = openModesMenu(modeCell, modeCell);
        verify(exposed(modes.contentItem, "structures.modes.0.option.mag").enabled,
               "Magnetic structures can check their magnetic mode family");
        keyClick(Qt.Key_Escape);
        tryCompare(modes, "visible", false, 1500, "Escape dismisses the Modes menu before structure conversion");
        const cell = exposed(row, "structures.structure.0");
        verify(caret(cell) !== undefined, "The Structure cell advertises its dropdown");
        clickItem(cell);
        const menu = findChild(cell, "structures.structure.0.menu");
        verify(menu, "The Structure cell opens a plain dropdown");
        tryCompare(menu, "opened", true, 1500, "The Structure choices are exposed from the clicked row");
        compare(Array.from({length: menu.count}, (_, i) => menu.itemAt(i).objectName).sort(),
                ["structures.structure.0.option.crystal", "structures.structure.0.option.magnetic"],
                "The row offers exactly crystal and magnetic");
        const crystal = menu.itemAt(0).objectName.endsWith(".crystal") ? menu.itemAt(0) : menu.itemAt(1);
        clickItem(crystal);
        let confirm;
        tryVerify(() => (confirm = appDialog(item => item.objectName === "structures.typeDialog.confirm")) !== undefined,
                  1500, "Changing a magnetic structure to crystal asks for confirmation");
        const warning = Render.texts(confirm.contentItem).map(item => item.text).join(" ");
        verify(warning.includes("The structure loses its magnetic moments, form factors and magnetic modes."),
               "The confirmation names all three kinds of magnetic data lost in the conversion");
        verify(warning.includes("Undo restores the previous description."),
               "The confirmation explains that Undo restores the previous structure description");
        verify(structure.magnetic, "Choosing Crystal changes no model state before confirmation");
        const accept = confirm.standardButton(Dialog.Ok) || confirm.standardButton(Dialog.Yes);
        verify(accept && accept.enabled, "The conversion confirmation has an enabled acceptance button");
        clickItem(accept);
        const deadline = Ui.readinessDeadline(test, 2000, "Confirming the structure conversion");
        tryCompare(structure, "magnetic", false, deadline(), "Accepting the prompt performs the real conversion");
        tryCompare(confirm, "visible", false, deadline(), "The closed confirmation releases input for Undo");
        Ui.click(test, Probe, app, "appBar.button.undo");
        tryCompare(Session.project.currentStructure, "magnetic", true, 2000, "One ordinary app Undo restores the previous magnetic structure");
    }

    function test_modes_menu_checkboxes_and_family_undo() {
        const page = open(project(single), "structure");
        const row = rowAt(exposed(page, "structures.list"), 0);
        const modeCell = exposed(row, "structures.modes.0");
        compare(chips(modeCell).map(tag => tag.label), ["none"], "A new crystal row starts with the none chip");
        const indicator = caret(modeCell);
        verify(indicator !== undefined, "The Modes cell shows its dropdown caret");
        const menu = openModesMenu(modeCell, indicator);
        verify(menu.contentItem.mapToItem(modeCell, 0, 0).y >= modeCell.height - 1,
               "The open menu is anchored under the Modes cell");
        const families = [["displ", "Displacive modes"], ["occ", "Occupancy modes"], ["strain", "Strain modes"], ["mag", "Magnetic modes"]];
        compare(menu.count, families.length, "The menu contains exactly one option per mode family");
        const checks = [];
        const options = [];
        for (const [family, title] of families) {
            const option = exposed(menu.contentItem, modeCell.objectName + ".option." + family);
            verify(option instanceof T.MenuItem, "The " + title + " option is a menu row");
            compare(option.enabled, family !== "mag", "Only magnetic modes are unavailable for a crystal");
            const indicators = Render.descendants(option).filter(item => item.visible && item.control === option && typeof item.checkState === "number");
            compare(indicators.length, 1, "The " + title + " option draws one checkbox indicator");
            const check = indicators[0];
            checks.push(check);
            options.push(option);
            compare(check.checkState, Qt.Unchecked, "The " + title + " family defaults to unchecked");
            const tags = chips(option);
            compare(tags.map(tag => tag.label), [family], "The option shows the chip for its own family");
            const label = Render.texts(option).find(item => item.text === title);
            verify(label !== undefined, "The option renders the full family name");
            verify(check.mapToItem(option, check.width, 0).x < tags[0].mapToItem(option, 0, 0).x &&
                   tags[0].mapToItem(option, tags[0].width, 0).x < label.mapToItem(option, label.leftPadding, 0).x,
                   "The menu option draws checkbox, chip and name in that order");
        }
        const structure = Session.project.currentStructure;
        compare(Array.from(structure.modeFamilies), [], "No mode family is stored initially");
        clickItem(options[0]);
        tryCompare(checks[0], "checkState", Qt.Checked, 1500, "Selecting Displacive modes checks its row");
        verify(menu.opened, "Checking the first family keeps the menu open for another selection");
        options[2].forceActiveFocus(Qt.TabFocusReason);
        tryCompare(options[2], "activeFocus", true, 1500, "The Strain option can receive keyboard focus");
        keyClick(Qt.Key_Return);
        tryCompare(checks[2], "checkState", Qt.Checked, 1500, "Return selects Strain modes and checks its row");
        compare(Array.from(structure.modeFamilies), ["displ", "strain"], "Each checkbox switches only its own family without confirmation");
        verify(menu.opened && appDialog(() => true) === undefined, "Checking modes keeps the same menu open without a dialog");
        compare(chips(modeCell).map(tag => tag.label), ["displ", "strain"], "The Modes cell renders only the selected families in order");
        keyClick(Qt.Key_Space);
        tryCompare(checks[2], "checkState", Qt.Unchecked, 1500, "Space clears just the focused Strain option");
        verify(menu.opened, "Clearing a family also keeps the menu open");
        mouseClick(app.contentItem, app.contentItem.width - 10, app.contentItem.height / 2);
        tryCompare(menu, "visible", false, 1500, "A click outside the menu releases input before Undo");
        tryCompare(Session.project, "canUndo", true, 1500, "Changing a mode family registers an ordinary Undo step");
        const structureName = structure.name;
        for (const restored of [["displ", "strain"], ["displ"], []]) {
            Ui.click(test, Probe, app, "appBar.button.undo");
            tryVerify(() => Session.project.currentStructure?.name === structureName, 1500,
                      "Undo keeps the edited structure selected");
            compare(Array.from(Session.project.currentStructure.modeFamilies), restored,
                    "Each Undo restores just the previous selection of mode families");
        }
    }

    function test_legacy_example_opens_in_app() {
        const page = open(ExampleRoots.fixedUrl("pd-xray-cwl_lif/project"), "experiment");
        const table = exposed(page, "experiments.list");
        compare(table.count, 1, "The pre-dataset LiF example retains its one experiment");
        compare(Session.project.currentExperiment.name, "cu_ka", "The previous project format preserves the experiment name");
        verify(Session.project.currentExperiment.calculationOnly, "Opening the legacy example still produces a simulation");
    }

    function test_series_has_one_setup_and_only_experiment_and_dataset_selectors() {
        const source = project("pd-neut-cwl_cosio-d20_scan-3f");
        const series = SettingsProof.copyProject(source);
        verify(series.toString() !== "", "The hundred-file witness owns a copy of the pre-existing single-bank project");
        const analysisPath = "analysis/analysis.edi";
        const analysis = Probe.readFile(SettingsProof.localPath(series) + "/" + analysisPath);
        const withPattern = analysis.replace(/(^_sequential_fit\.file_pattern\s+).+$/m, "$1T*.dat");
        verify(analysis !== withPattern && SettingsProof.write(series, analysisPath, withPattern), "The one-bank witness uses just the independently named temperature files");
        const template = Probe.readFile(SettingsProof.localPath(series) + "/experiments/d20_scan/all594687.dat");
        verify(template !== "", "The temperature series reuses committed observations");
        // The text matched by the glob in each file stem is the authored point name.
        const names = [];
        for (let index = 0; index < 100; ++index) {
            const name = "T" + String(5 + 3 * index).padStart(3, "0");
            names.push(name);
            const contents = template.replace(/(^TEMP\s+)[0-9.]+/m, (_, prefix) => prefix + (200 + index));
            verify(SettingsProof.write(series, "experiments/d20_scan/" + name + ".dat", contents), "Each series observation retains its authored file name");
        }
        const page = open(series, "experiment");
        const experiments = exposed(page, "experiments.list");
        compare(experiments.count, 1, "A hundred scans from one bank represent one setup");
        verify(chips(rowAt(experiments, 0)).some(item => item.label === "×100"), "The setup shows a hundred datasets on one chip");
        const table = assertDatasetGroup(page, [names[0]], 100);
        verify(Render.texts(rowAt(table, 99)).some(item => item.text === names[99]), "The final dataset keeps the matched file text without a generated prefix");
        const selectorBand = exposed(page, "mainArea.blockSelectorRow");
        compare(blockSelectors(selectorBand).map(item => item.blockKind), ["experiment", "dataset"], "A one-bank series offers only experiment and dataset selectors");
        verify(Ui.find(selectorBand, "mainArea.series.point", true) === null, "The one-bank series has no separate point selector");
    }

    function test_multibank_dataset_file_cell_counts_banks() {
        const page = open(project("pd-neut-tof_ncaf-wish-5bank_synthetic-100p"), "experiment");
        const table = datasetTable(datasetGroup(page));
        const file = exposed(rowAt(table, 0), "datasets.file.0");
        compare(file.text, "5 banks", "The Data file cell calls the five parts banks");
        verify(file.contentWidth + file.leftPadding + file.rightPadding <= file.width + 1,
            "The full five-bank summary fits in its Data file cell");
    }

    function test_multibank_series_selector_uses_short_bank_names() {
        const page = open(project("pd-neut-tof_ncaf-wish-5bank_synthetic-100p"), "experiment");
        const selector = exposed(page, "mainArea.series.bank");
        const box = exposed(selector, "mainArea.series.bank.box");
        const closed = exposed(box, "mainArea.series.bank.line");
        clickItem(box);
        tryCompare(selector.popup, "opened", true, 1500, "The third selector opens its bank choices");
        for (const [index, declared] of banks.entries()) {
            const line = exposed(selector.popup.contentItem, "mainArea.series.bank.entry." + index);
            const labels = line.segments.filter(segment => segment.text !== undefined).map(segment => segment.text);
            const caption = "Bank " + (index + 1);
            const shortName = declared.substring("wish_".length).replace("_", "-");
            if (labels[0] === caption + " ·")
                labels.shift();
            verify(labels.length === 1 && [caption, declared, shortName].includes(labels[0]),
                "Each list row shows its Bank N fallback or authored bank name: " + labels.join(" | "));
            const icon = line.segments.find(segment => segment.icon !== undefined);
            verify(icon, "Every bank row draws an icon");
            compare(icon.icon, "ed:measured-data", "Each bank uses the Datasets group icon");
            compare(String(icon.color), String(AppColors.experiment(index)), "Each bank row uses its curve colour");
            verify(line.fullWidth <= line.maximumWidth + 1, "The bank name fits in the open list: " + labels[0]);
            if (index === box.currentIndex)
                compare(closed.segments.map(segment => segment.icon ?? segment.text),
                    ["ed:measured-data", labels[0]], "The closed selector puts the dataset icon before the authored bank caption");
        }
    }

    function test_narrow_experiment_table_folds_type_chips_only() {
        const page = open(project(multi), "experiment");
        const table = exposed(page, "experiments.list");
        const row = rowAt(table, 0);
        const type = exposed(row, "experiments.type.0");
        const datasets = exposed(row, "experiments.datasets.0");
        const instrument = exposed(row, "experiments.loadInstrument.0");
        const labels = ["pd", "neut", "tof", "Bragg"];
        const originalMode = Preferences.sideBarWidthMode;
        const originalWidth = Preferences.sideBarManualWidth;
        try {
            Preferences.sideBarWidthMode = "manual";
            Preferences.sideBarManualWidth = 400;
            tryCompare(Style.Sizes, "sideBarWidth", 400, 2000, "The live sidebar reaches the owner's narrow width");
            verify(waitForPolish(table), "The narrowed table finishes layout");
            const visible = chips(type).map(chip => chip.label);
            verify(visible.length > 0 && /^\+[1-4]$/.test(visible[visible.length - 1]),
                "A narrow Type cell ends with one chip counting the omitted types");
            const count = visible.length - 1;
            compare(visible, labels.slice(0, count).concat("+" + (labels.length - count)),
                "The Type cell preserves the leading chips and counts exactly the rest");
            const datasetChips = chips(datasets);
            compare(datasetChips.map(chip => chip.label), ["5 banks"], "Datasets keeps the full five-bank chip");
            verify(datasetChips[0].mapToItem(datasets, datasetChips[0].width, 0).x <= datasets.width,
                "The full Datasets chip fits inside its column");
            // In the narrowest table the column keeps its arrow alone, otherwise the whole word Load with it.
            compare(instrument.text, instrument.arrowOnly ? "" : "Load", "Instrument file has its complete Load label, or the arrow alone");
            verify(instrument.arrowOnly || instrument.buttonWidth <= instrument.width, "Instrument file keeps room for its complete Load button");
            const arrow = caret(instrument), arrowLeft = arrow ? arrow.mapToItem(instrument, 0, 0).x : -1;
            verify(arrowLeft >= 0 && arrowLeft + arrow.width <= instrument.width + 0.5, "The Load arrow stands inside its column");
            verify(instrument.mapToItem(table, instrument.width, 0).x <= table.width + 0.5,
                "The entire Instrument file column fits inside the narrowed table viewport");
            clickItem(type);
            compare(fieldLabels(dialog("Experiment type")), experimentTypes,
                "The narrowed Type cell still opens every selector");
        } finally {
            Preferences.sideBarManualWidth = originalWidth;
            Preferences.sideBarWidthMode = originalMode;
        }
    }

    function test_linked_structure_solo_is_one_undo() {
        const fixture = Probe.repoUrl("tests/fixtures/analysis_filters/project");
        const page = open(SettingsProof.copyProject(fixture), "experiment");
        Ui.expandGroup(test, Probe, app, "group.linked_structure");
        const table = exposed(page, "linkedStructure.list");
        compare(table.count, 2, "The authored experiment starts with two linked structures");
        const enabled = index => exposed(rowAt(table, index), "linkedStructure.enabled." + index).on;
        const showEnabled = () => [enabled(0), enabled(1)];
        compare(showEnabled(), [true, true], "Both authored linked structures start enabled");
        const solo = exposed(rowAt(table, 1), "linkedStructure.solo.1");
        compare(solo.checked, false, "A mixed selection has no checked Solo radio");
        clickItem(solo);
        tryCompare(solo, "checked", true, 2000, "Clicking the second Solo radio checks that row");
        compare(showEnabled(), [false, true], "One click leaves only the chosen structure enabled");
        Ui.click(test, Probe, app, "appBar.button.undo");
        compare(showEnabled(), [true, true], "One ordinary Undo restores the previous pair of enabled rows");
        verify(!exposed(rowAt(table, 1), "linkedStructure.solo.1").checked,
            "Restoring both rows also clears the Solo radio");
    }

    function test_project_lines_show_type_dataset_and_structure_chips_data() {
        return [{tag: "experiments"}, {tag: "structures"}];
    }

    function test_project_lines_show_type_dataset_and_structure_chips(data) {
        const page = open(Probe.repoUrl("tests/fixtures/analysis_filters/project"), "project");
        const experiments = exposed(page, "project.experiments");
        const structures = exposed(page, "project.structures");
        const experimentLines = Render.descendants(experiments).filter(item => item.visible &&
            /^project\.experiments\.\d+$/.test(item.objectName));
        compare(experimentLines.map(line => line.segments[1].text).sort(), ["east", "west"],
            "Project lists both experiments by their authored names");
        if (data.tag === "experiments") {
            for (const line of experimentLines)
                compare(chips(line).map(chip => chip.label), ["pd", "neut", "cwl", "Bragg", "×1"],
                    "Each Project experiment shows its four declared Type chips and its Datasets chip");
            return;
        }
        const structureLines = Render.descendants(structures).filter(item => item.visible &&
            /^project\.structures\.\d+$/.test(item.objectName));
        compare(structureLines.map(line => line.segments[1].text).sort(), ["amber", "violet"],
            "Project lists both structures by their authored names");
        for (const line of structureLines)
            compare(chips(line).map(chip => chip.label), ["crystal", "Rietveld"],
                "Each Project structure shows its Structure and Calculation chips without an empty Modes chip");
        const spacing = lines => Math.abs(lines[1].mapToItem(page, 0, 0).y - lines[0].mapToItem(page, 0, 0).y);
        compare(spacing(structureLines), spacing(experimentLines),
            "Project structures and experiments give their chips the same line spacing");
        verify(spacing(structureLines) >= chips(structureLines[0])[0].height,
            "Chips on adjacent Project structure lines have separate room");
    }

    function blockSelectors(band) {
        return Render.descendants(band).filter(item => item.visible && item.popup && typeof item.blockKind === "string" && typeof item.currentIndex === "number" && item.objectName && !item.objectName.endsWith(".box"));
    }

    function selectorLine(selector) {
        const box = Render.descendants(selector).find(item => item.objectName === selector.objectName + ".box");
        verify(box && box.contentItem, "The selector has a live displayed line");
        return box.contentItem;
    }

    function selectorPieces(line, name, tail) {
        const rendered = item => item.opacity > 0 && Ui.rendered(item);
        function identify(item) {
            if (item.text === "1")
                return "number";
            if (item.text === Style.Fonts.icon("ed:experiment").text)
                return "icon";
            if (item.text === name)
                return "name";
            if (item.text === tail)
                return "tail";
            return "";
        }
        const pieces = Render.texts(line).filter(rendered).map(item => ({
                    item: item,
                    label: identify(item)
                })).filter(entry => entry.label);
        // WISH has no saved fit. Its selector paints the Fit outcome as a hollow ring.
        const fit = Render.descendants(line).find(item => rendered(item) && item.modelData?.slot === true &&
            item.children.some(child => child instanceof Rectangle && rendered(child) &&
                child.width === child.height && child.radius > 0 && child.border.width > 0 && child.color.a === 0));
        if (fit)
            pieces.push({item: fit, label: "fit"});
        pieces.sort((left, right) => left.item.mapToItem(line, 0, 0).x - right.item.mapToItem(line, 0, 0).x);
        return pieces.map(entry => entry.label).join(" ");
    }

    function assertDropOrder(selector, name, tail, states) {
        const line = selectorLine(selector);
        const shown = findChild(line, selector.objectName + ".line");
        verify(shown, "The selector exposes the line which paints its current choice");
        const [full, ...afterDrops] = states;
        verify(Render.texts(line).every(item => !item.text.includes("·")), "Selector pieces are spaced without separator dots");
        compare(selectorPieces(line, name, tail), full, "The full selector draws the pieces of its approved layout");
        const fullName = Render.texts(shown).find(item => item.text === name);
        verify(fullName, "The full selector draws the current name");
        compare(fullName.elide, Text.ElideMiddle, "With room for both ends, the selector elides the middle of the name");
        const observed = [];
        const start = Math.ceil(selector.width);
        const step = Math.max(1, Math.floor(Style.Sizes.fontPixelSize / 4));
        for (let width = start - step; width >= 0; width -= step) {
            selector.width = width;
            wait(0);
            const pieces = selectorPieces(line, name, tail);
            if (pieces === full || observed[observed.length - 1] === pieces)
                continue;
            observed.push(pieces);
            if (pieces === "number name")
                break;
        }
        compare(observed, afterDrops, "Shrinking the real selector removes auxiliary pieces in the approved order and keeps number and name");
        const label = Render.texts(shown).find(item => item.text === name);
        verify(label, "The narrowed selector still draws its current name");
        // The owner retains the distinguishing end when there is too little room for both ends.
        const hasRoomForBothEnds = shown.maximumWidth - shown.otherWidth >= Style.Sizes.fontPixelSize * 4;
        compare(label.elide, hasRoomForBothEnds ? Text.ElideMiddle : Text.ElideLeft,
                "A narrowed selector keeps both ends when they fit and the distinguishing end in tight space");
    }

    FontMetrics {
        id: selectorFont
    }

    SignalSpy {
        id: selectorFrames
        target: app
        signalName: "frameSwapped"
    }

    Component {
        id: selectorReference
        Binding {}
    }

    function selectorCrop(box) {
        const root = app.contentItem;
        const previous = selectorFrames.count;
        app.update();
        tryVerify(() => selectorFrames.count > previous, 1500, "The selector has a completed window frame");
        const frame = grabImage(root);
        const sx = frame.width / root.width, sy = frame.height / root.height;
        const pixels = [];
        for (let y = Math.ceil(box.y * sy); y < Math.floor((box.y + box.height) * sy); ++y)
            for (let x = Math.ceil(box.x * sx); x < Math.floor((box.x + box.width) * sx); ++x)
                pixels.push(frame.pixel(x, y));
        return pixels;
    }

    function inkCoverage(pixels, blank, foreground) {
        const distance = (a, b) => Math.max(Math.abs(a.r - b.r), Math.abs(a.g - b.g), Math.abs(a.b - b.b));
        return pixels.map((pixel, index) => distance(pixel, blank[index]) / Math.max(distance(foreground, blank[index]), 0.1));
    }

    function assertPaintedSelectorName(combo, label, samples, message) {
        tryVerify(() => !Ui.moving(app.contentItem) && !combo.hovered &&
            String(combo.background.color) === String(combo.backgroundColor) &&
            String(label.color) === String(label.modelData.color ?? label.parent.parent.textColor),
            3000, message + ": movement, hover and colour transitions finish");
        const root = app.contentItem;
        const box = label.mapToItem(root, 0, 0, label.width, label.height);
        for (let ancestor = label.parent; ancestor; ancestor = ancestor.parent) {
            if (ancestor === root || ancestor.clip) {
                const bounds = label.mapToItem(ancestor, 0, 0, label.width, label.height);
                verify(bounds.x >= 0 && bounds.y >= 0 && bounds.x + bounds.width <= ancestor.width
                    && bounds.y + bounds.height <= ancestor.height, message + ": the composed label is inside its clip");
            }
        }
        const drawn = selectorCrop(box);
        // Qt keeps the uncut string in Text.text. Draw the blank and the literal
        // references in the same window crop as the original.
        const name = label.text;
        const width = selectorReference.createObject(test, {target: label, property: "width", value: label.width});
        const text = selectorReference.createObject(test, {target: label, property: "text", value: ""});
        verify(width && text, message + ": the literal reference is available in the original label box");
        try {
            const blank = selectorCrop(box);
            const actual = inkCoverage(drawn, blank, label.color);
            // Solid glyph pixels must have ink at the same location in both
            // directions. Faint antialias edges can change with rasterization.
            verify(samples.some(sample => {
                text.value = sample;
                if (label.truncated)
                    return false;
                const literal = inkCoverage(selectorCrop(box), blank, label.color);
                return literal.some(value => value >= 0.55) &&
                    literal.every((value, index) => (value < 0.55 || actual[index] >= 0.2) &&
                        (actual[index] < 0.55 || value >= 0.2));
            }), message);
        } finally {
            text.destroy();
            width.destroy();
            tryCompare(label, "text", name, 1500, message + ": the original label binding is restored");
        }
    }

    function assertSelectorName(box, name) {
        const line = selectorLine(box);
        const label = () => Render.texts(line).find(item => item.text === name);
        const originalWidth = box.width;
        const fullWidth = Math.floor(app.width / 3);
        box.width = fullWidth;
        tryVerify(() => label() && !label().truncated, 1500, "The full " + box.blockKind + " selector fits " + name);
        selectorFont.font = label().font;
        assertPaintedSelectorName(line.parent, label(), [name], "The full " + box.blockKind + " selector draws " + name);

        // Use the fixture's recognizable ends to choose the space left for name ink.
        // Andrew Sazonov, 8 December (edi 39b7c1b7): keep the end if both ends do not fit.
        const bothEnds = selectorFont.advanceWidth("WIS…Z9");
        const widths = [
            {room: Math.ceil(bothEnds) - 2, both: false},
            {room: Math.ceil(selectorFont.advanceWidth("…Z9")) + 2, both: false},
            {room: Math.ceil(selectorFont.advanceWidth(name.slice(0, 4) + "…" + name.slice(-8))) + 2, both: true}
        ];
        for (const {room, both} of widths) {
            let min = 0;
            let max = fullWidth;
            for (let attempt = 0; attempt < 12; ++attempt) {
                box.width = (min + max) / 2;
                verify(waitForPolish(app.contentItem), "The resized " + box.blockKind + " selector has settled");
                const available = label()?.width ?? 0;
                if (Math.abs(available - room) < 1)
                    break;
                if (available < room)
                    min = box.width;
                else
                    max = box.width;
            }
            const narrowed = label();
            const at = box.blockKind + " selector with " + narrowed?.width + " px for " + name;
            verify(narrowed && Math.abs(narrowed.width - room) < 1, at + ": the requested legibility width is reached");
            verify(narrowed.truncated && selectorFont.advanceWidth(name) > narrowed.width, at + ": the full name really overflows");
            // Text layout and FontMetrics may round a marginal glyph differently.
            const mode = both ? Qt.ElideMiddle : Qt.ElideLeft;
            const samples = [...new Set([0, -1, 1].map(delta => selectorFont.elidedText(name, mode, narrowed.width + delta)))]
                .filter(text => text.includes("…") && text.endsWith("Z9") &&
                    (both ? text.startsWith("WIS") : text.startsWith("…")));
            verify(samples.length > 0, at + ": a reference shows the required ends of the name");
            assertPaintedSelectorName(line.parent, narrowed, samples, at + " draws " + samples.join(" or "));
        }
        box.width = originalWidth;
    }

    function test_selector_lines_drop_auxiliary_pieces_in_order() {
        app.requestActivate();
        tryCompare(app, "active", true, 2000, "The application window receives the selector keyboard input");
        const experimentName = "WISH_instrument_setup_Z9";
        const datasetName = "WISH_measured_pattern_Z9";
        const source = ordinaryWish();
        const originalFile = "experiments/wish.edi";
        const data = SettingsProof.text(source, originalFile).replace(/^data_wish_1_10$/m, "data_" + datasetName);
        const analysis = "analysis/analysis.edi";
        const fit = SettingsProof.text(source, analysis).replace(/^wish_1_10 /m, datasetName + " ");
        verify(SettingsProof.write(source, "experiments/" + experimentName + ".edi", data) && SettingsProof.remove(source, originalFile),
            "The copied WISH setup and its first dataset have long, distinguishable names");
        verify(SettingsProof.write(source, analysis, fit), "The renamed first dataset keeps its authored joint-fit weight");
        const page = open(source, "experiment");
        const band = exposed(page, "mainArea.blockSelectorRow");
        const boxes = blockSelectors(band);
        compare(boxes.map(item => item.blockKind), ["experiment", "dataset"], "The unlabelled multi-dataset setup has separate experiment and dataset selectors");
        const dataRow = rowAt(datasetTable(datasetGroup(page)), 0);
        const file = exposed(dataRow, "datasets.file.0").text;
        verify(/\.edi$/i.test(file), "The selected dataset row has a visible EDI file name");
        const closedWidth = boxes[0].width;
        assertDropOrder(boxes[0], experimentName, "×5", ["number icon fit name tail", "number icon fit name", "number icon name", "number name"]);
        verify(closedWidth > boxes[0].width, "The drop-order witness reached an actually shorter width");
        clickItem(Render.descendants(boxes[0]).find(item => item.objectName === boxes[0].objectName + ".box"));
        tryCompare(boxes[0].popup, "opened", true, 1500, "The experiment selector opens its real list");
        verify(boxes[0].popup.width > boxes[0].width && boxes[0].popup.width <= app.width, "The open selector widens beyond the shortened control while staying in the window");
        verify(chips(boxes[0].popup.contentItem).some(item => item.label === "×5"), "The wider open list restores the row's full dataset chip");
        keyClick(Qt.Key_Escape);
        tryCompare(boxes[0].popup, "visible", false, 1500, "Escape closes the experiment choices before opening the datasets");
        clickItem(Render.descendants(boxes[1]).find(item => item.objectName === boxes[1].objectName + ".box"));
        tryCompare(boxes[1].popup, "opened", true, 1500, "The dataset selector opens its real list");
        const datasetChoices = boxes[1].popup.contentItem;
        compare(exposed(datasetChoices, "datasets.popup.name.0").text, datasetName, "The open selector labels the unbanked dataset by its block name");
        verify(!Render.texts(datasetChoices).some(item => item.text === file), "The open dataset selector leaves the file label to the table");
        keyClick(Qt.Key_Escape);
        tryCompare(boxes[1].popup, "visible", false, 1500, "Escape closes the dataset choices before changing the selector width");
        assertDropOrder(boxes[1], datasetName, file, ["number icon fit name", "number icon name", "number name"]);
        compare(file, experimentName + ".edi", "The Datasets table names the file containing the selected dataset");
        mouseMove(app.contentItem, app.width - 3, app.height - 3);
        assertSelectorName(boxes[0], experimentName);
        assertSelectorName(boxes[1], datasetName);
    }

    function test_open_experiment_selector_aligns_the_dataset_count_column() {
        const page = open(project(mixed), "experiment");
        const band = exposed(page, "mainArea.blockSelectorRow");
        const selector = blockSelectors(band).find(item => item.blockKind === "experiment");
        verify(selector, "The mixed project shows an experiment selector");
        clickItem(Render.descendants(selector).find(item => item.objectName === selector.objectName + ".box"));
        tryCompare(selector.popup, "opened", true, 1500, "The normal control opens the experiment choices");
        const content = selector.popup.contentItem;
        const counts = chips(content).filter(item => item.label === "×1");
        compare(counts.length, 2, "Both setups in the mixed list show their one-dataset chip");
        const offset = Math.abs(counts[0].mapToItem(content, 0, 0).x - counts[1].mapToItem(content, 0, 0).x);
        verify(offset < counts[0].width / 20, "The open list aligns count chips in a single column");
    }

    // WCAG 2.1 SC 1.4.3, using sRGB relative luminance after alpha compositing.
    function overlay(ink, background) {
        return Qt.rgba(ink.r * ink.a + background.r * (1 - ink.a), ink.g * ink.a + background.g * (1 - ink.a), ink.b * ink.a + background.b * (1 - ink.a), 1);
    }

    function luminance(color) {
        function linear(channel) {
            return channel <= 0.04045 ? channel / 12.92 : Math.pow((channel + 0.055) / 1.055, 2.4);
        }
        return 0.2126 * linear(color.r) + 0.7152 * linear(color.g) + 0.0722 * linear(color.b);
    }

    function checkChip(chip, rowColor, light) {
        const swatch = Render.texts(chip).find(item => item.text === chip.label);
        const colors = {
            "#0168a6": ["pd", "sc", "neut", "xray", "cwl", "tof", "Bragg", "total"],
            "#ad1457": ["crystal", "magnetic", "Rietveld", "Le Bail", "Pawley", "none", "displ", "occ", "strain", "mag"],
            "#276b2b": ["fitting", "simulation", "single", "joint", "sequential", "independent"]
        };
        const hue = Object.keys(colors).find(key => colors[key].includes(chip.label)) || (/^×\d+$/.test(chip.label) ? "#276b2b" : "");
        if (light && hue) {
            compare(String(swatch.color), hue, "The label uses its page group's approved light colour: " + chip.label);
            const defaults = ["pd", "neut", "cwl", "Bragg", "crystal", "Rietveld", "none", "fitting", "single", "×1"];
            assertChipStyle(chip, swatch.color, defaults.includes(chip.label), chip.label);
        }
        const background = overlay(chip.color, rowColor);
        const a = luminance(overlay(swatch.color, background));
        const b = luminance(background);
        verify((Math.max(a, b) + 0.05) / (Math.min(a, b) + 0.05) >= 4.5, "Rendered chip text meets the WCAG minimum contrast: " + chip.label);
        const icon = Render.texts(chip).find(item => item !== swatch);
        if (icon) {
            const motif = [Style.Fonts.edLight.name, Style.Fonts.edSolid.name, Style.Fonts.edTech.name];
            verify(motif.includes(icon.font.family) && icon.text.codePointAt(0) < 0xf000, "The visible label icon uses a motif font and codepoint: " + chip.label);
            compare(icon.font.pixelSize, Style.Sizes.smallIconPixelSize, "Label glyphs use the small icon size");
        }
    }

    function test_coloured_label_chips_data() {
        return [
            {
                tag: "light",
                theme: Style.Colors.LightTheme
            },
            {
                tag: "dark",
                theme: Style.Colors.DarkTheme
            }
        ];
    }

    function test_coloured_label_chips(data) {
        const original = Style.Colors.theme;
        try {
            Style.Colors.theme = data.theme;
            for (const [pageName, listName, expected] of [["structure", "structures.list", ["crystal", "Rietveld", "none"]], ["experiment", "experiments.list", ["pd", "xray", "cwl", "Bragg", "×1"]]]) {
                const page = open(project(single), pageName);
                const table = exposed(page, listName);
                const row = rowAt(table, 0);
                if (pageName === "structure") {
                    compare(headers(table).slice(0, 4), ["Name", "Structure", "Calculation", "Modes"], "The Structures table has the three approved columns after Name");
                    for (const [column, label] of [["structure", "crystal"], ["calculation", "Rietveld"], ["modes", "none"]]) {
                        const cell = exposed(row, "structures." + column + ".0");
                        compare(chips(cell).map(tag => tag.label), [label], "Each new Structure table column owns its own chip");
                        verify(caret(cell) !== undefined, "Each new Structure table column exposes its own caret: " + column);
                    }
                }
                const tags = chips(row);
                compare(tags.map(item => item.label), expected, "The actual table uses the approved chips in row order");
                for (const chip of tags)
                    checkChip(chip, row.color, data.tag === "light");
                Session.closeProject();
            }
        } finally {
            Style.Colors.theme = original;
        }
    }

    function test_first_drawn_create_option_sets_sample_form() {
        open(project(single), "experiment");
        Ui.click(test, Probe, app, "experiments.create");
        const popup = dialog("Create experiment");
        const field = Ui.experimentTypeField(test, popup, "sampleForm");
        const choice = "single crystal";
        const index = field.options.indexOf(choice);
        verify(index >= 0 && field.token === "powder", "The draft offers an alternative to its Powder default");
        Ui.scrollIntoView(field);
        const point = Ui.pointerAfterFrame(test, app, field);
        const option = () => field.popup.visible ? field.popup.contentItem.itemAtIndex(index) : null;
        verify(!option(), "The Create option begins hidden");
        Ui.pressFirstDrawn(test, app, option, () => mouseClick(field, point.x, point.y), "Create Sample Form option");
        tryCompare(field, "token", choice, 2000, "One first-frame click changes the draft");
        tryCompare(field.popup, "visible", false, 2000, "The pointer selection closes the option list");
        verify(popup.opened, "Selecting a Sample Form leaves Create open");
        popup.reject();
    }
}
