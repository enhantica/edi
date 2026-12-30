import QtQuick
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import ProjectTextAcceptance 1.0
import EasyApplication.Gui.Style as Style
import "RenderedTable.js" as Render
import "UiInteraction.js" as Ui
import "CaptionCapitalisation.js" as Captions
import "NumericCellInk.js" as Ink

TestCase {
    id: test
    name: "ProjectCategoryTables"
    when: windowShown
    property var appWindow
    property int oldTheme
    property string oldTextShow
    property bool oldShowByConstraint
    readonly property var categoriesWithoutSidebarGroup: [
        "geom", "edi", "calculator", "rendering_plot", "atom_sites_cartn_transform",
        "pd_calc_overall", "pd_block", "fit_parameter_correlation", "experiment_type", "metadata"
    ]
    ProjectTextProof {
        id: proof
    }
    TextMetrics {
        id: fitHeaderInk
    }
    Component {
        id: application
        Main {}
    }
    Component { id: dictionaryColumn; HeaderLabel {} }
    Component { id: dictionaryField; ValueField {} }
    function init() {
        oldTheme = Style.Colors.theme;
        oldTextShow = Preferences.textShow;
        oldShowByConstraint = Preferences.analysisShowByConstraint;
        Session.closeProject();
        verify(Session.openProject(proof.project()), "The category and geometry witness opens an independent project");
        appWindow = application.createObject(null, {
            width: 1300,
            height: 1000,
            visible: true
        });
        verify(appWindow !== null, "The category gates use the production application window");
        tryVerify(() => appWindow.pagesBuilt > 0 && appWindow.pagesBuilt === appWindow.pagesWanted, 10000, "The production window finishes preparing its pages before category controls are inspected");
    }
    function cleanup() {
        Session.closeProject();
        if (appWindow)
            appWindow.destroy();
        appWindow = null;
        Style.Colors.theme = oldTheme;
        Preferences.textShow = oldTextShow;
        Preferences.analysisShowByConstraint = oldShowByConstraint;
    }
    function click(name) {
        Ui.click(test, Probe, appWindow, name);
    }
    function group(id) {
        let result;
        tryVerify(() => {
            result = Render.descendants(Ui.page(appWindow)).find(item => item.categoryId === id && item.shown);
            return result !== undefined;
        }, 2000, "Every declared category has a group on its actual page: " + id);
        result.collapsed = false;
        Ui.scrollIntoView(result);
        verify(waitForPolish(result), "The actual category completes layout before geometry is observed");
        return result;
    }
    function test_dictionary_field_and_header_capitalisation_census() {
        const items = proof.dictionary().items;
        verify(items && items.length > 0, "The independently captured SDK dictionary enumerates the display captions");
        const parent = appWindow.contentItem;
        const header = dictionaryColumn.createObject(parent);
        const field = dictionaryField.createObject(parent);
        verify(header && field, "Both production dictionary consumers are instantiated");
        const ownerTitles = new Map(Probe.readFile("app/data/parameter_names.tsv").trim().split("\n").slice(1)
            .map(line => line.split("\t")).filter(columns => columns[0] && columns[3] && !columns[3].includes("%1"))
            .map(columns => [columns[0], columns[3]]));
        verify(ownerTitles.size > 0, "ADR-0139 supplies authored sidebar titles for table headings");
        const symbolLabels = new Set(["κ", "τ", "ξ size", "ξ strain", "σ²", "sin θ/λ", "cRp", "cRwp"]);
        const registeredSymbols = new Map(Probe.readFile("app/data/labels.tsv").split("\n")
            .map(line => line.split("\t")).filter(columns => symbolLabels.has(columns[1]))
            .map(columns => [columns[0], columns[1]]));
        const offenders = [];
        for (const item of items) {
            if (!item.display_name)
                continue;
            header.uid = item.uid;
            field.uid = item.uid;
            for (const [surface, text] of [["table", header.plainText], ["field", field.label]]) {
                const indexed = /^j([0246])(?=\s)/.exec(item.display_name);
                const ownerTitle = surface === "table" ? ownerTitles.get(item.uid) : undefined;
                const expected = ownerTitle ?? registeredSymbols.get(item.uid) ?? (indexed ? "j" + "₀₁₂₃₄₅₆"[Number(indexed[1])] + item.display_name.slice(2)
                    : Captions.significant(item.display_name) ? item.display_name : Captions.expected(text));
                if (!text || text !== expected)
                    offenders.push(item.uid + " " + surface + ": " + text + " expected " + expected);
            }
        }
        header.uid = "fit_result.prof_wr_factor";
        header.width = 300;
        tryCompare(header, "text", "R<sub>wp</sub>", 2000, "The real adaptive heading draws the weighted profile index below the line");
        const indexed = [["Rint", "R<sub>int</sub>"], ["Ueq", "U<sub>eq</sub>"], ["H_G", "H<sub>G</sub>"], ["F_M⊥", "F<sub>M⊥</sub>"]];
        for (const [plain, rich] of indexed) {
            verify(FactorText.has(plain), "The shared display recognizes the approved index in " + plain);
            compare(FactorText.rich(plain), rich, "The indexed symbol has the exact rich-text spelling");
        }
        header.destroy();
        field.destroy();
        // Qt Test's text report cuts a message at about 4,000 bytes, and the program can crash on a longer one.
        compare(offenders.length, 0, "Dictionary fields and headers start with a capital or a case-significant symbol: " + offenders.slice(0, 40).join(", "));
    }
    function test_generated_single_row_and_loop_groups() {
        const supplied = SettingsProof.copyProject(proof.project());
        verify(SettingsProof.write(supplied, "analysis/analysis.edi", SettingsProof.text(supplied, "analysis/analysis.edi") + "\n_pattern_chart.x_axis d_spacing\n"), "The independent generated-enum witness declares a nondefault chart axis in Analysis");
        verify(Session.openProject(supplied), "The ordinary reader opens the independently declared generated-enum category");
        tryVerify(() => appWindow.pagesBuilt > 0 && appWindow.pagesBuilt === appWindow.pagesWanted, 10000, "The generated-enum witness finishes preparing the reopened project pages");
        click("appBar.tab.analysis");
        click("sideBar.tab.extras");
        const settings = group("pattern_chart");
        compare(settings.title, "Pattern chart", "The generated single-row title is the independent dictionary title");
        const fields = Render.descendants(settings).filter(item => typeof item.label === "string"
            && item.objectName.startsWith("generated.pattern_chart.") && !item.objectName.endsWith(".tag"));
        verify(fields.length > 0, "A generated single-row category exposes its actual dictionary fields");
        const reference = proof.dictionary();
        verify(reference.items && reference.items.length > 0, "Generated-field labels come from an independent dictionary YAML capture");
        for (const field of fields) {
            const expected = reference.items.find(row => row.uid === field.objectName.slice("generated.".length));
            verify(expected !== undefined, "Every generated field belongs to the captured dictionary: " + field.objectName);
            compare(field.label, Captions.expected(expected.display_name), "Generated fields capitalise the dictionary label while preserving symbols");
            if (field.unit !== undefined)
                compare(field.unit, expected.display_units ?? "", "Generated numeric fields show the dictionary units");
        }
        for (const uid of ["pattern_chart.x_axis"]) {
            const selector = fields.find(item => item.objectName === "generated." + uid && typeof item.textAt === "function");
            verify(selector !== undefined, "Every generated selector is a real combobox for its dictionary item: " + uid);
        }
        click("appBar.tab.structure");
        click("sideBar.tab.extras");
        const operators = group("space_group_symop");
        verify(operators.title.startsWith("Symmetry operators"), "A generated loop uses the dictionary's plural title");
        const table = Render.descendants(operators).find(item => item.sourceModel !== undefined && typeof item.itemAtIndex === "function");
        verify(table !== undefined && table.count > 0, "A generated loop uses the shared populated DataTable");
        const editors = Render.descendants(table).filter(item => "readOnly" in item && "cursorPosition" in item);
        verify(editors.every(item => item.readOnly || !item.enabled), "A generated output group cannot edit computed values");
    }
    function checkTable(table, category) {
        table.forceLayout();
        const head = Render.cells(table.headerItem).filter(item => item.visible && item.width > 1);
        verify(head.length > 0, "Every reached table has real laid-out header cells");
        const equal = ["atom_site", "atom_site_aniso"].includes(category);
        const scientific = head.filter(item => category === "atom_site" ? /^atom_site\.(fract_[xyz]|occupancy)$/.test(item.uid ?? "") : /^atom_site_aniso\./.test(item.uid ?? ""));
        if (equal) {
            if (category === "atom_site_aniso")
                compare(scientific.length, 6, "All six anisotropic components keep a numeric column");
            else
                verify(scientific.length >= 2, "The atom site table reaches its equal-width scientific columns");
            const widths = scientific.map(item => item.width);
            verify(Math.max.apply(null, widths) - Math.min.apply(null, widths) < 1, "Atom-site and displacement tables retain equal-width scientific columns");
        }
        if (category === "experiments") {
            const fit = head.find(item => item.text === "Fit");
            verify(fit !== undefined, "The Experiments table retains its Fit column");
            fitHeaderInk.font = fit.font;
            fitHeaderInk.text = fit.text;
            const rightMargin = fit.width - (fit.leftPadding ?? 0) - fitHeaderInk.advanceWidth;
            verify(rightMargin >= Style.Sizes.tableColumnSpacing - 1, "The left-aligned Experiments Fit title keeps the shared table edge margin to its right");
        }
        if (!table.count)
            return;
        const row = table.itemAtIndex(0);
        verify(row !== null, "The populated table creates an actual row for geometry comparison");
        const rowCells = Render.cells(row);
        const columns = category === "atom_site" && rowCells.length > 0
            ? Array.from(rowCells[0].parent.children) : rowCells;
        const body = columns.filter(item => item.visible && item.width > 1);
        compare(body.length, head.length, "Every shown header column corresponds to a real row cell");
        for (let i = 0; i < head.length; ++i) {
            const headerX = head[i].mapToItem(table, 0, 0).x, valueX = body[i].mapToItem(table, 0, 0).x;
            verify(Math.abs(headerX - valueX) < 1, "A header and its value share one column origin");
            const combo = Render.descendants(body[i]).find(item => typeof item.textAt === "function" && item.contentItem);
            if (combo) {
                const valueInk = combo.contentItem.mapToItem(table, combo.contentItem.leftPadding ?? 0, 0).x;
                const headerInk = headerX + (head[i].leftPadding ?? 0);
                verify(Math.abs(valueInk - headerInk) < 1, "A combobox's shown value aligns with its header rather than its padded popup");
                verify(combo.popup !== null, "A table combobox retains its own option popup");
                // The popup container can have zero padding; the option delegates own
                // the inset around their text. Inspect the actual opened list.
                combo.popup.open();
                tryCompare(combo.popup, "opened", true, 1000, "The table combobox opens its real option list for the padding check");
                const list = combo.popup.contentItem;
                list.forceLayout();
                const option = list.itemAtIndex(Math.max(0, combo.currentIndex));
                verify(option !== null && option.contentItem !== null, "The opened combobox list creates its selected option delegate");
                const optionInk = option.contentItem.mapToItem(option, option.contentItem.leftPadding ?? 0, 0).x;
                verify(optionInk > 0, "Popup option text keeps its own inset rather than inheriting the table value alignment");
                combo.popup.close();
                tryCompare(combo.popup, "opened", false, 1000, "The inspected option list closes before the next table cell");
            }
        }
        if (!equal) {
            const textColumns = body.map((cell, index) => ({
                        cell: cell,
                        index: index
                    })).filter(row => row.cell.text !== undefined && row.cell.text !== "" && !/^\d+$/.test(row.cell.text) || Render.descendants(row.cell).some(item => typeof item.textAt === "function"));
            if (textColumns.length) {
                const last = textColumns[textColumns.length - 1].index;
                const edge = body[last].mapToItem(table, body[last].width, 0).x;
                const right = last + 1 < body.length ? body[last + 1].mapToItem(table, 0, 0).x : table.width;
                verify(Math.abs(edge - right) <= AppSizes.fieldSpacing + 1, "The last text or combobox column fills the row up to its trailing controls");
                for (let index = last + 1; index < body.length; ++index) {
                    const controls = Render.descendants(body[index]).filter(item => typeof item.clicked === "function");
                    verify(controls.length > 0, "Only row controls may occupy space after the last text or combobox column");
                }
            }
        }
    }
    function numericProblems(table, category) {
        const issues = [];
        for (const cell of Render.descendants(table).filter(item =>
                Ui.rendered(item) && !item.activeFocus && typeof item.positionToRectangle === "function")) {
            const full = cell.valueText ?? cell.written ?? cell.text;
            if (Ink.number(full))
                issues.push(...Ink.problems(cell, full, category + " numeric cell " + cell.objectName));
        }
        return issues;
    }
    function test_tables_use_one_layout_rule_in_both_themes() {
        let reached = 0;
        for (const theme of [Style.Colors.LightTheme, Style.Colors.DarkTheme]) {
            Style.Colors.theme = theme;
            for (const page of ["structure", "experiment", "analysis"]) {
                click("appBar.tab." + page);
                for (const tier of ["basic", "extras"]) {
                    click("sideBar.tab." + tier);
                    const groups = Render.descendants(Ui.page(appWindow)).filter(item => item.objectName.startsWith("group.") && Ui.inPane(Ui.target(item)));
                    for (const current of groups) {
                        if ("collapsed" in current)
                            current.collapsed = false;
                        Ui.scrollIntoView(current);
                        verify(waitForPolish(current), "The real category is laid out in the selected theme");
                        for (const table of Render.descendants(current).filter(item => item.sourceModel !== undefined && typeof item.itemAtIndex === "function")) {
                            checkTable(table, current.categoryId ?? current.objectName.slice(6));
                            ++reached;
                        }
                    }
                }
            }
        }
        verify(reached > 0, "Both-theme geometry checks reach populated production table groups");
    }
    function test_numeric_table_census_draws_full_cells_at_default_width() {
        let reached = 0;
        const issues = [];
        for (const theme of [Style.Colors.LightTheme, Style.Colors.DarkTheme]) {
            Style.Colors.theme = theme;
            for (const page of ["structure", "experiment", "analysis"]) {
                click("appBar.tab." + page);
                for (const tier of ["basic", "extras"]) {
                    click("sideBar.tab." + tier);
                    const groups = Render.descendants(Ui.page(appWindow)).filter(item => item.objectName.startsWith("group.") && Ui.inPane(Ui.target(item)));
                    for (const current of groups) {
                        if ("collapsed" in current)
                            current.collapsed = false;
                        Ui.scrollIntoView(current);
                        verify(waitForPolish(current), "The real category is laid out in the selected theme");
                        for (const table of Render.descendants(current).filter(item => item.sourceModel !== undefined && typeof item.itemAtIndex === "function")) {
                            issues.push(...numericProblems(table, current.categoryId ?? current.objectName.slice(6)));
                            ++reached;
                        }
                    }
                }
            }
        }
        verify(reached > 0, "The numeric census reaches production tables across both themes");
        compare(issues.length, 0, "Rendered numeric cells keep the complete token within their column: " + issues.join("; "));
    }
    function test_file_categories_and_sidebar_order_follow_sdk_dictionary() {
        const reference = proof.dictionary();
        verify(reference.categories && reference.categories.length > 0, "The category reference reads the captured dictionary YAML independently of the display bridge");
        const rows = {};
        reference.categories.forEach((row, index) => {
            const numbers = Object.keys(row).filter(key => typeof row[key] === "number");
            compare(numbers.length, 1, "Each SDK category declares one presentation order");
            rows[row.id] = {
                data: row,
                order: row[numbers[0]],
                declaration: index
            };
        });
        verify(Session.save(), "The category census uses the real saved files of its loaded project");
        const pages = [
            {
                page: "project",
                file: "project.edi"
            },
            {
                page: "structure",
                file: "structures/structure.edi"
            },
            {
                page: "experiment",
                file: "experiments/experiment.edi"
            },
            {
                page: "analysis",
                file: "analysis/analysis.edi"
            },
            {
                page: "report",
                file: "reports/report.edi"
            }
        ];
        for (const entry of pages) {
            click("appBar.tab." + entry.page);
            const text = SettingsProof.text(proof.project(), entry.file);
            verify(text.length > 0, "The page-category witness reaches each saved file");
            const carried = new Set((text.match(/^_[A-Za-z0-9_]+\./gm) ?? []).map(tag => tag.slice(1, -1)));
            if (entry.page === "project") {
                let description;
                tryVerify(() => (description = Ui.find(Ui.page(appWindow), "project.description")) !== null && !description.readOnly, 2000, "Project metadata remains editable in the Project page's Description view");
                compare(description.text, Session.project.description, "The Description view displays the actual project metadata");
            }
            click("sideBar.tab.text");
            Preferences.textShow = "everything";
            let editor;
            tryVerify(() => (editor = Ui.find(Ui.page(appWindow), "text.view")) !== null && editor.readOnly, 2000, "Each page exposes its own read-only Everything text for the category census");
            const shown = new Set((editor.text.match(/^_[A-Za-z0-9_]+\./gm) ?? []).map(tag => tag.slice(1, -1)));
            compare(JSON.stringify(Array.from(shown).sort()), JSON.stringify(Array.from(carried).sort()), "Each page's Text tab shows exactly the categories of that page's file");
            compare(shown.has("metadata"), entry.page === "project", "Project metadata appears only in the Project page's Text tab");
        }
        for (const entry of pages) {
            click("appBar.tab." + entry.page);
            const found = new Set();
            const tiers = entry.page === "structure" ? ["basic", "extras", "info"] : ["basic", "extras"];
            for (const tier of tiers) {
                let button;
                tryVerify(() => (button = Ui.find(Ui.page(appWindow), "sideBar.tab." + tier)) !== null, 2000, "The selected page exposes its sidebar tab before the category inventory: " + entry.page + ":" + tier);
                if (!button.enabled)
                    continue;
                click("sideBar.tab." + tier);
                tryVerify(() => !Ui.moving(Ui.page(appWindow)), 2000, "The selected sidebar pane finishes moving before its group order is observed");
                const groups = Render.descendants(Ui.page(appWindow)).filter(item => item.objectName.startsWith("group.") && Ui.inPane(item) && item.titleArea);
                const observed = [];
                for (const group of groups) {
                    const id = group.categoryId ?? group.objectName.slice(6);
                    if (!rows[id])
                        continue;
                    found.add(id);
                    // ADR-0017 gives the read-only Structure groups their own presentation.
                    if (tier === "info")
                        continue;
                    observed.push({
                        id: id,
                        y: group.mapToItem(Ui.page(appWindow), 0, 0).y
                    });
                    const title = rows[id].data.loop ? rows[id].data.loop_title : rows[id].data.title;
                    verify(group.title === title || group.title.startsWith(title + " ("), "Each category group uses the independently read dictionary title");
                }
                const actual = observed.sort((a, b) => a.y - b.y).map(row => row.id);
                const expected = actual.slice().sort((a, b) => rows[a].order - rows[b].order || rows[a].declaration - rows[b].declaration);
                compare(JSON.stringify(actual), JSON.stringify(expected), "The actual sidebar group sequence follows SDK presentation order with declaration-order ties");
            }
            const text = SettingsProof.text(proof.project(), entry.file);
            verify(text.length > 0, "The every-category census reaches the saved file for each page");
            const carried = new Set((text.match(/^_[A-Za-z0-9_]+\./gm) ?? []).map(tag => tag.slice(1, -1)));
            for (const id of carried)
                if (!categoriesWithoutSidebarGroup.includes(id))
                    verify(found.has(id), "Every user-facing category has a real group on its own page, except explicitly deferred or separate views: " + entry.page + ":" + id);
        }
    }
    function test_text_controls_and_generated_groups_fit_at_minimum() {
        appWindow.width = appWindow.minimumWidth;
        appWindow.height = AppSizes.minimumAppHeight;
        tryVerify(() => !findChild(appWindow, "app.tooSmall").visible, 2000,
                  "The window reaches the supported minimum for its compact width");
        for (const page of ["project", "structure", "experiment", "analysis", "report"]) {
            click("appBar.tab." + page);
            Ui.waitForWorkflowPage(test, appWindow);
            const sidebar = findChild(Ui.page(appWindow), "workflow." + page + ".sidebarHost");
            if (!Ui.exposed(sidebar))
                click("appBar.button.sideBar");
            tryVerify(() => Ui.exposed(sidebar) && Math.abs(sidebar.width - appWindow.width) <= 1, 2000,
                      "The chosen sidebar fills the actual narrow page before opening its Text tab");
            click("sideBar.tab.text");
            verify(waitForPolish(appWindow.contentItem) && waitForRendering(appWindow.contentItem), "Every Text tab completes a frame at the supported minimum size");
            const current = Ui.page(appWindow);
            let editor;
            tryVerify(() => {
                editor = Ui.find(current, "text.view");
                return editor !== null && Ui.exposed(editor);
            }, 2000, "Every page has a reachable Text editor at the supported minimum: " + page);
            const controls = [Ui.find(current, "text.show"), Ui.find(current, "text.apply")];
            verify(controls.every(item => item !== null), "The Show and Apply controls are both present at minimum size: " + page + "; candidates=" + JSON.stringify(Render.descendants(current).filter(item => ["text.show", "text.apply"].includes(item.objectName)).map(item => ({
                        name: item.objectName,
                        visible: item.visible,
                        width: item.width,
                        height: item.height,
                        x: item.mapToItem(appWindow.contentItem, 0, 0).x,
                        y: item.mapToItem(appWindow.contentItem, 0, 0).y
                    }))));
            for (const control of controls) {
                const at = control.mapToItem(appWindow.contentItem, 0, 0);
                verify(at.x >= 0 && at.x + control.width <= appWindow.width && at.y >= 0 && at.y + control.height <= appWindow.height, "The minimum-size Text-tab controls stay wholly within the native window");
            }
        }
    }
    function test_dirty_text_navigation_data() {
        return [
            {
                tag: "page",
                boundary: "page"
            },
            {
                tag: "block",
                boundary: "block"
            },
            {
                tag: "show",
                boundary: "show"
            }
        ];
    }
    function test_dirty_text_navigation(data) {
        click("appBar.tab.structure");
        click("sideBar.tab.text");
        const pageIndex = appWindow.appBarCentralTabs.currentIndex;
        const blockIndex = Session.project.currentStructureIndex;
        const page = Ui.page(appWindow), editor = findChild(page, "text.view");
        verify(editor !== null && !editor.readOnly, "Navigation starts from the real editable Text tab");
        const selector = data.boundary === "block" ? Ui.find(page, "mainArea.blocks") : null;
        let blockName = "";
        if (data.boundary === "block") {
            verify(selector !== null, "The Structure page shows its real block selector");
            compare(selector.currentIndex, blockIndex, "The selector starts on the block being edited");
            blockName = selector.currentText;
            verify(blockName.length > 0, "The selector names the block being edited");
        }
        editor.text += "\n# pending text edit\n";
        const pending = editor.text;
        const show = Render.descendants(page).find(item => typeof item.textAt === "function" && item.count === 2 && item.textAt(0) === "Editable");
        verify(show !== undefined, "The dirty-show witness reaches the actual category selector");
        function leave() {
            if (data.boundary === "page")
                click("appBar.tab.experiment");
            else if (data.boundary === "block")
                click("mainArea.blocks.down");
            else {
                show.currentIndex = 1;
                show.activated(1);
            }
        }
        function prompt() {
            let dialog;
            tryVerify(() => {
                dialog = Probe.visibleDialogs(appWindow).find(item => /Discard changes\?/i.test([item.title].concat(Render.descendants(item.contentItem).map(child => child.text ?? "")).join(" ")));
                return dialog !== undefined;
            }, 2000, "Leaving a block, page or Show choice with dirty text asks Discard changes");
            return dialog;
        }
        leave();
        let dialog = prompt();
        const cancel = dialog.standardButton(Dialog.Cancel) ?? dialog.standardButton(Dialog.No);
        verify(cancel !== null, "The discard prompt offers a way to keep editing");
        mouseClick(cancel, cancel.width / 2, cancel.height / 2);
        if (selector !== null) {
            tryCompare(dialog, "visible", false, 2000, "The Cancel answer closes the block question");
            tryCompare(selector, "currentIndex", blockIndex, 2000, "The rendered selector returns to the block being edited");
            compare(selector.currentText, blockName, "The selector shows the name of the block whose text was kept");
        }
        compare(editor.text, pending, "Cancelling navigation retains the unapplied text");
        compare(Session.project.currentStructureIndex, blockIndex, "Cancelling navigation keeps the original block selected");
        compare(appWindow.appBarCentralTabs.currentIndex, pageIndex, "Cancelling navigation keeps the original page selected");
        compare(show.currentIndex, 0, "Cancelling navigation keeps Editable selected");
        leave();
        dialog = prompt();
        const discard = dialog.standardButton(Dialog.Discard) ?? dialog.standardButton(Dialog.Yes);
        verify(discard !== null, "The discard prompt offers an explicit discard action");
        mouseClick(discard, discard.width / 2, discard.height / 2);
        if (data.boundary === "page")
            tryVerify(() => appWindow.appBarCentralTabs.currentIndex !== pageIndex, 1000, "Confirming discard completes the requested page change");
        else if (data.boundary === "block")
            tryVerify(() => Session.project.currentStructureIndex !== blockIndex, 1000, "Confirming discard completes the requested block change");
        else
            tryCompare(show, "currentIndex", 1, 1000, "Confirming discard completes the requested Show change");
    }
    function test_constraints_disable_every_visible_parameter_editor() {
        Preferences.analysisShowByConstraint = true;
        const item = Session.project.currentStructure.atomSiteAdps.item(1, "adpIso");
        verify(item !== null, "The declared atom-displacement constraint reaches its real parameter");
        compare(item.value, 1.8, "The dependent displacement shows the hand-authored constraint's implied value");

        function checkCell(cell) {
            verify(cell.readOnly, "A constrained value cannot be typed into");
            verify(cell.enabled, "A constrained value stays enabled so its value and help can be read");
            compare(cell.item.value, 1.8, "Every read-only constrained cell retains the implied value");
        }

        click("appBar.tab.structure");
        const displacement = group("atom_site_aniso");
        let adpTable;
        tryVerify(() => (adpTable = Ui.find(displacement, "atomSiteAdps.list", true)) !== null,
                  3000, "The Structure page shows the table for the constrained displacement");
        adpTable.positionViewAtIndex(1, ListView.Center);
        let adp;
        tryVerify(() => {
            adp = Ui.find(adpTable, "atomSiteAdp.iso.1", true);
            return adp !== null && adp.item === item;
        }, 3000, "The Structure table renders the constrained displacement row");
        checkCell(adp);

        click("appBar.tab.analysis");
        let parameters;
        tryVerify(() => (parameters = Ui.find(Ui.page(appWindow), "parameters.list", true)) !== null,
                  3000, "The Analysis page shows its parameter table");
        let index = -1;
        tryVerify(() => {
            for (let row = 0; row < parameters.count; ++row) {
                if (parameters.sourceModel.parameterAt(row)?.path === item.path) {
                    index = row;
                    break;
                }
            }
            return index >= 0;
        }, 3000, "Analysis includes the constrained displacement when constrained values are shown");
        parameters.positionViewAtIndex(index, ListView.Center);
        let value;
        tryVerify(() => {
            value = Ui.find(parameters, "parameters.value." + index);
            return value !== null && value.item?.path === item.path;
        }, 3000, "The Analysis table renders the same constrained parameter");
        checkCell(value);
    }
    function test_reference_projects_expose_every_carried_category_data() {
        return [
            {
                tag: "lbco",
                project: "pd-neut-cwl_lbco-hrpt"
            },
            {
                tag: "wish-five-banks",
                project: "pd-neut-tof_ncaf-wish-5bank_start-5"
            },
            {
                tag: "scan",
                project: "pd-neut-cwl_cosio-d20_scan-3f"
            },
            {
                tag: "taurine",
                project: "sc-neut-tof_taurine-senju"
            },
            {
                tag: "two-structures",
                project: "pd-neut-tof_ferrite-austenite-beer"
            }
        ];
    }
    function test_reference_projects_expose_every_carried_category(data) {
        Session.closeProject();
        verify(Session.openProject(Probe.repoUrl("docs/user/cli/" + data.project + "/project")), "Each required reference project opens through the production application: " + Session.lastError);
        for (const page of ["project", "structure", "experiment", "analysis", "report"]) {
            click("appBar.tab." + page);
            const count = page === "structure" ? Session.project.structures.count : page === "experiment" ? Session.project.experiments.count : 1;
            verify(count > 0, "Every reference page reaches at least one actual datablock");
            for (let index = 0; index < count; ++index) {
                if (page === "structure")
                    Session.project.currentStructureIndex = index;
                if (page === "experiment")
                    Session.project.currentExperimentIndex = index;
                click("sideBar.tab.text");
                const current = Ui.page(appWindow);
                const editor = findChild(current, "text.view");
                verify(editor !== null, "Each reference datablock has a real Text editor");
                const show = Render.descendants(current).find(item => typeof item.textAt === "function" && item.count === 2 && item.textAt(0) === "Editable");
                verify(show !== undefined, "Each reference Text tab offers the declared category filter");
                show.currentIndex = 1;
                show.activated(1);
                tryCompare(editor, "readOnly", true, 1000, "Reference category discovery uses the complete read-only view");
                const carried = new Set((editor.text.match(/^_[A-Za-z0-9_]+\./gm) ?? []).map(tag => tag.slice(1, -1)));
                verify(carried.size > 0, "Every reference block contributes actual categories to the app census");
                const found = new Set();
                for (const tier of ["basic", "extras", "info"]) {
                    const button = Ui.find(current, "sideBar.tab." + tier);
                    if (!button || !button.enabled)
                        continue;
                    click("sideBar.tab." + tier);
                    tryVerify(() => !Ui.moving(current), 2000, "The real reference sidebar reaches its selected pane");
                    for (const group of Render.descendants(current).filter(item => item.objectName.startsWith("group.") && item.titleArea && Ui.inPane(item)))
                        found.add(group.categoryId || group.objectName.slice(6));
                }
                for (const id of carried) {
                    if (id === "metadata" && page === "project") {
                        const description = Ui.find(current, "project.description");
                        verify(description !== null && !description.readOnly, "Project metadata has an editable Description view");
                        compare(description.text, Session.project.description, "The Description view shows the reference project description");
                    } else if (id === "report" && page === "project") {
                        verify(!found.has(id), "The legacy project report category has no editable group");
                    } else if (id === "report" && page === "report") {
                        verify(found.has("reportContents") && found.has("reportExport"),
                               "Report metadata has Contents and Export controls on its page");
                    } else if (id === "instrument_profile" && page === "experiment") {
                        verify(found.has("peak_profile"), "The Experiment page shows instrument widths in Peak profile");
                    } else if (id !== "metadata" && !categoriesWithoutSidebarGroup.includes(id)) {
                        verify(found.has(id), "Every category carried by every reference block has a group on its page: " + id);
                    }
                }
            }
        }
    }
}
