import "../../fixtures/projects/ExampleRoots.js" as ExampleRoots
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
    property var compactRestoreSize: null
    property int oldTheme
    property string oldTextShow
    property bool oldShowByConstraint
    readonly property var categoriesWithoutSidebarGroup: [
        "geom", "edi", "calculator", "rendering_plot", "atom_sites_cartn_transform",
        "pd_calc_overall", "pd_block", "fit_parameter_correlation", "experiment_type", "metadata"
    ]
    // Older diffraction-lib projects preserve these renderer and CLI records in Text without sidebar controls.
    readonly property var legacyProjectTextCategories: ["rendering_table", "rendering_structure", "structure_style", "verbosity"]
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
        if (appWindow && compactRestoreSize) {
            appWindow.width = compactRestoreSize.width;
            appWindow.height = compactRestoreSize.height;
            appWindow.storeGeometry();
        }
        compactRestoreSize = null;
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
        click("sideBar.tab.info");
        Ui.expandGroup(test, Probe, appWindow, "group.space_group_symop");
        const operators = Ui.find(Ui.page(appWindow), "group.space_group_symop");
        verify(operators && operators.title.startsWith("Symmetry operators"),
               "The open Info pane shows the generated loop under its plural dictionary title");
        const table = Ui.find(operators, "generated.space_group_symop.list", true);
        verify(table && table.count > 0 && table.readOnly, "The visible loop uses a populated read-only DataTable");
        Ui.scrollIntoView(table);
        let operation;
        tryVerify(() => (operation = Ui.find(table, "generated.space_group_symop.operation_xyz.0")) !== null &&
                        operation.text !== "", 3000, "The Info pane draws an actual symmetry operation");
        const header = Render.cells(table.headerItem).find(item => item.title === "Operation");
        verify(header && header.index === operation.modelData.column, "The authored Operation heading names the shown column");
        tryVerify(() => Math.abs(header.mapToItem(table, 0, 0).x - operation.mapToItem(table, 0, 0).x) < 1,
                  3000, "The read-only operation is under its own heading");
        verify(operation.readOnly && operation.displayed, "The shown operation uses the read-only display role");
    }
    function checkTable(table, category) {
        table.forceLayout();
        let head = [];
        tryVerify(() => {
            const labels = Render.cells(table.headerItem);
            head = labels.length ? labels[0].parent.children.filter(item => item.visible && item.width > 1) : [];
            return !table.refitting && !table.columnFitLife?.queued && head.length > 0;
        }, 5000, "The shared table lays out visible header cells: " + category + " " + table.objectName);
        const filler = table.fillerIndex < 0 ? -1 : table.columnWidths.slice(0, table.fillerIndex).filter(width => width > 1).length;
        const scientificColumns = category === "atom_site" ? [
            ["atom_site.fract_x", "atomSite.fractX.0"],
            ["atom_site.fract_y", "atomSite.fractY.0"],
            ["atom_site.fract_z", "atomSite.fractZ.0"],
            ["atom_site.occupancy", "atomSite.occupancy.0"]
        ] : category === "atom_site_aniso" ? ["11", "22", "33", "12", "13", "23"].map(component =>
            ["atom_site_aniso.adp_" + component, "atomSiteAdp.ani" + component + ".0"]) : [];
        if (scientificColumns.length) {
            const scientific = head.filter(item => scientificColumns.some(([uid]) => item.uid === uid));
            compare(scientific.map(item => item.uid), scientificColumns.map(([uid]) => uid),
                    "The scientific headings stay in their authored order: " + category);
            const widths = scientific.map(item => item.width - (head.indexOf(item) === filler ? table.fillerWidth : 0));
            verify(Math.max(...widths) - Math.min(...widths) < 1,
                   "Scientific cores retain equal widths after the T4 spare block is removed: " + category + " " + widths.join(", "));
        }
        if (category === "experiments") {
            const fit = head[2];
            compare(fit?.objectName, "experiments.header.fitted", "The fitted heading stays in the third column");
            compare(fit.text, "Fitted", "The fitted-status heading uses the approved caption");
            compare(fit.horizontalAlignment, Text.AlignHCenter, "The caption is centered above its status marks");
            fitHeaderInk.font = fit.font;
            fitHeaderInk.text = fit.text;
            const room = fit.width - (fit.leftPadding ?? 0) - (fit.rightPadding ?? 0);
            verify(fitHeaderInk.advanceWidth <= room + 0.5,
                   "The full Fitted title fits between its shared table edge margins");
        }
        if (!table.count)
            return;
        const row = table.itemAtIndex(0);
        verify(row !== null, "The populated table creates an actual row for geometry comparison");
        const rowCells = Render.cells(row);
        verify(rowCells.length > 0, "The populated table has a laid-out row container: " + category);
        // Plain cells, such as Atom Type and the experiment's chips, occupy a column without a text-alignment property.
        const body = rowCells[0].parent.children.filter(item => item.visible && item.width > 1);
        compare(body.length, head.length, "Every shown header column corresponds to a real row cell: " + category +
                " (" + body.map(cell => cell.objectName).join(", ") + ")");
        if (category === "experiments")
            compare(body[2]?.objectName, "experiments.fit.0", "The fitted status is the third cell of the first row");
        for (const [uid, name] of scientificColumns) {
            const column = head.findIndex(item => item.uid === uid);
            compare(body[column]?.objectName, name, "The scientific cell is under its own heading: " + uid);
        }
        for (let i = 0; i < head.length; ++i) {
            const headerLeft = () => head[i].mapToItem(table, 0, 0).x;
            const valueLeft = () => body[i].mapToItem(table, 0, 0).x;
            tryVerify(() => Math.abs(headerLeft() - valueLeft()) < 1, 2000,
                      "A header and its value share one column origin: " + category + " column " + i +
                      " at " + headerLeft() + " and " + valueLeft() + " px");
            const headerX = headerLeft();
            const combo = Render.descendants(body[i]).find(item => typeof item.textAt === "function" && item.contentItem);
            if (combo) {
                const valueLine = combo.contentItem.children.find(item => Array.isArray(item.segments)) ?? combo.contentItem;
                Ui.scrollIntoView(combo);
                tryVerify(() => Ui.rendered(valueLine), 2000, "The combobox has a drawn closed value: " + combo.objectName);
                const valueInk = valueLine.mapToItem(table, valueLine.leftPadding ?? 0, 0).x;
                const headerInk = headerX + (head[i].leftPadding ?? 0);
                verify(combo.popup !== null, "A table combobox retains its own option popup");
                // The popup container can have zero padding; the option delegates own
                // the inset around their text. Inspect the actual opened list.
                verify(combo.objectName !== "", "The visible table combobox has an input target: " + category + " column " + i);
                click(combo.objectName);
                tryCompare(combo.popup, "opened", true, 1000, "A real click opens the table combobox for the padding check");
                const list = combo.popup.contentItem;
                list.forceLayout();
                const option = list.itemAtIndex(Math.max(0, combo.currentIndex));
                verify(option !== null && option.contentItem !== null, "The opened combobox list creates its selected option delegate");
                const optionInk = option.contentItem.mapToItem(option, option.contentItem.leftPadding ?? 0, 0).x;
                verify(optionInk > 0, "Popup option text keeps its own inset rather than inheriting the table value alignment");
                combo.popup.close();
                tryCompare(combo.popup, "opened", false, 1000, "The inspected option list closes before the next table cell");
                if (head[i].horizontalAlignment === Text.AlignRight) {
                    // A column on the right: the value ends where the header's text does, its arrow after it.
                    const valueEnd = valueInk + valueLine.implicitWidth - (valueLine.leftPadding ?? 0) - (valueLine.rightPadding ?? 0);
                    const headerEnd = headerX + head[i].width - (head[i].rightPadding ?? 0);
                    verify(Math.abs(valueEnd - headerEnd) < 1, "The value of a right-hand column ends where its header ends: " +
                           category + "/" + combo.objectName + " at " + valueEnd + " px, header at " + headerEnd + " px");
                    const boxEnd = combo.mapToItem(table, combo.width, 0).x;
                    verify(valueInk >= headerX && boxEnd > valueEnd && boxEnd <= headerX + head[i].width + 0.5,
                           "The box with its arrow stays inside its column: " + category + "/" + combo.objectName +
                           " from " + valueInk + " to " + boxEnd + " px");
                } else {
                    verify(Math.abs(valueInk - headerInk) < 1, "The drawn combobox value starts at its header's inset: " +
                           category + "/" + combo.objectName + " at " + valueInk + " px, header at " + headerInk + " px");
                }
            }
        }
        if (table.fillerIndex >= 0 && table.fillerWidth > 0.5) {
            // T4 puts the spare after the last data column, which need not be the last text cell.
            const lastData = body[filler];
            verify(lastData !== undefined, "The shared spare block belongs to a shown data column: " + category);
            for (const cell of body.slice(filler + 1)) {
                const controls = Render.descendants(cell).filter(item => typeof item.clicked === "function");
                verify(controls.length > 0,
                       "Only controls follow the T4 spare block: " + category + " " + cell.objectName);
            }
            const edge = lastData.mapToItem(table, lastData.width, 0).x;
            const firstControl = body[filler + 1];
            if (firstControl) {
                const next = firstControl.mapToItem(table, 0, 0).x;
                verify(Math.abs(next - edge - table.columnSpacing) <= 1,
                       "The first trailing control follows the spare block at the shared column gap: " + category);
            } else {
                verify(Math.abs(table.width - edge) <= AppSizes.fieldSpacing + 1,
                       "The final data column fills the row to its edge margin: " + category);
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
        for (const theme of [Style.Colors.LightTheme, Style.Colors.DarkTheme]) {
            const reached = new Set();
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
                        for (const table of Render.descendants(current).filter(item => item.visible && item.sourceModel !== undefined && typeof item.itemAtIndex === "function")) {
                            const category = current.categoryId || current.objectName.slice(6);
                            checkTable(table, category);
                            reached.add(category);
                        }
                    }
                }
            }
            for (const category of ["atom_site", "atom_site_aniso", "experiments"])
                verify(reached.has(category), "The selected theme reaches the visible " + category + " table");
        }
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
        function selectPageFile(entry) {
            click("appBar.tab." + entry.page);
            if (entry.page === "structure") {
                if (Session.project.currentStructure.text.file !== entry.file)
                    click("mainArea.blocks.up");
                tryVerify(() => Session.project.currentStructure.text.file === entry.file, 3000,
                          "The rendered Structure selector and the independently read file name the same block");
            }
        }
        for (const entry of pages) {
            selectPageFile(entry);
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
            selectPageFile(entry);
            const found = new Set();
            for (const tier of ["basic", "extras", "info"]) {
                let button;
                tryVerify(() => (button = Ui.find(Ui.page(appWindow), "sideBar.tab." + tier)) !== null, 2000, "The selected page exposes its sidebar tab before the category inventory: " + entry.page + ":" + tier);
                if (!button.enabled)
                    continue;
                click("sideBar.tab." + tier);
                tryVerify(() => !Ui.moving(Ui.page(appWindow)), 2000, "The selected sidebar pane finishes moving before its group order is observed");
                const groups = Render.descendants(Ui.page(appWindow)).filter(item => item.objectName.startsWith("group.") && Ui.inPane(item) && item.titleArea);
                const observed = [];
                for (const group of groups) {
                    const id = group.categoryId || group.objectName.slice(6);
                    found.add(id);
                    if (!rows[id])
                        continue;
                    // ADR-0118 gives read-only groups their own Info presentation.
                    if (tier === "info")
                        continue;
                    observed.push({
                        id: id,
                        y: group.mapToItem(Ui.page(appWindow), 0, 0).y
                    });
                    // These Extra panes have their own scope and title under ADR-0017 and ADR-0087.
                    const extraTitle = tier === "extras" ? ({peak_profile: "Peak cutoff", linked_structure: "Phase ratios"})[id] : undefined;
                    const title = extraTitle ?? (rows[id].data.loop ? rows[id].data.loop_title : rows[id].data.title);
                    verify(group.title === title || group.title.startsWith(title + " ("),
                           "The category group uses its authored title: " + entry.page + "/" + tier + "/" + id +
                           " shows " + JSON.stringify(group.title) + ", expected " + JSON.stringify(title));
                }
                const actual = observed.sort((a, b) => a.y - b.y).map(row => row.id);
                const expected = actual.slice().sort((a, b) => rows[a].order - rows[b].order || rows[a].declaration - rows[b].declaration);
                compare(JSON.stringify(actual), JSON.stringify(expected), "The actual sidebar group sequence follows SDK presentation order with declaration-order ties");
            }
            const text = SettingsProof.text(proof.project(), entry.file);
            verify(text.length > 0, "The every-category census reaches the saved file for each page");
            const carried = new Set((text.match(/^_[A-Za-z0-9_]+\./gm) ?? []).map(tag => tag.slice(1, -1)));
            for (const id of carried) {
                if (id === "instrument_profile" && entry.page === "experiment") {
                    verify(found.has("peak_profile"), "The saved instrument widths have the Experiment page's Peak profile group");
                } else if (id === "data" && entry.page === "experiment") {
                    verify(found.has("data") || found.has("data_range"), "The saved Experiment data has its Data or Range group");
                } else if (id === "report" && entry.page === "report") {
                    verify(found.has("reportContents") && found.has("reportExport"),
                           "The saved Report settings have their actual Contents and Export groups");
                } else if (!categoriesWithoutSidebarGroup.includes(id)) {
                    verify(found.has(id), "Every user-facing category has a real group on its own page: " + entry.page + ":" + id);
                }
            }
        }
    }
    function test_text_controls_and_generated_groups_fit_at_minimum() {
        click("appBar.tab.report");
        click("appBar.tab.project");
        Ui.waitForWorkflowPage(test, appWindow);
        const minimum = AppSizes.minimumAppWidth;
        const height = AppSizes.minimumAppHeight;
        verify(appWindow.width > minimum, "The same visible production window starts wider than the minimum");
        compactRestoreSize = Qt.size(appWindow.width, appWindow.height);
        appWindow.height = height;
        appWindow.width = minimum;
        tryVerify(() => appWindow.width === minimum && AppSizes.appWidth === minimum && appWindow.height === height &&
                        !findChild(appWindow, "app.tooSmall").visible, 4000,
                  "The live window reaches the exact supported minimum after resizing");
        for (const page of ["structure", "experiment", "analysis", "report", "project"]) {
            click("appBar.tab." + page);
            Ui.waitForWorkflowPage(test, appWindow);
            appWindow.update();
            verify(waitForRendering(appWindow.contentItem), "The selected compact workflow page renders before its Text tab is located: " + page);
            const current = Ui.page(appWindow);
            let sidebar;
            tryVerify(() => (sidebar = findChild(current, "workflow." + page + ".sidebarHost")) !== null,
                      5000, "The current compact workflow page owns its sidebar: " + page);
            if (!Ui.exposed(sidebar))
                click("appBar.button.sideBar");
            // Before: its width alone. After: its place too, as it slides in for half a second and takes its tabs along.
            tryVerify(() => Ui.exposed(sidebar) && Math.abs(sidebar.width - appWindow.width) <= 1
                            && Math.abs(sidebar.mapToItem(appWindow.contentItem, 0, 0).x) <= 1, 2000,
                      "The chosen sidebar fills the actual narrow page before opening its Text tab");
            tryVerify(() => {
                const tab = Ui.find(current, "sideBar.tab.text");
                return tab && tab.enabled && Ui.exposed(tab);
            }, 5000, "The current compact workflow page exposes its own Text tab: " + page);
            click("sideBar.tab.text");
            verify(waitForPolish(appWindow.contentItem), "The active compact Text tab settles before its controls are measured");
            appWindow.update();
            verify(waitForRendering(appWindow.contentItem), "Every selected Text tab renders at the supported minimum size");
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

        function checkCell(table, cell, heading) {
            verify(heading.visible, "The constrained value's header is visible");
            tryVerify(() => Math.abs(heading.mapToItem(table, 0, 0).x - cell.mapToItem(table, 0, 0).x) < 1 &&
                            Math.abs(heading.width - cell.width) < 1, 2000,
                      "The constrained value occupies its expected column: " + cell.objectName);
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
        const adpHeading = Render.cells(adpTable.headerItem)[3];
        compare(adpHeading?.uid, "atom_site.adp_iso", "The isotropic displacement is the fourth Structure column");
        checkCell(adpTable, adp, adpHeading);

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
        const valueHeading = Render.cells(parameters.headerItem)[3];
        compare(valueHeading?.text, "Value", "Value is the fourth Analysis column");
        checkCell(parameters, value, valueHeading);
    }
    function test_reference_projects_expose_every_carried_category_data() {
        return [
            {
                tag: "lbco",
                project: "pd-neut-cwl_lbco-hrpt",
                structures: ["structures/lbco.edi"],
                experiment: "experiments/hrpt.edi"
            },
            {
                tag: "wish-five-banks",
                project: "pd-neut-tof_ncaf-wish-5bank_start-5",
                structures: ["structures/ncaf.edi"],
                experiment: "experiments/wish.edi"
            },
            {
                tag: "scan",
                project: "pd-neut-cwl_cosio-d20_scan-3f",
                structures: ["structures/cosio.edi"],
                experiment: "experiments/d20.edi"
            },
            {
                tag: "taurine",
                project: "sc-neut-tof_taurine-senju",
                structures: ["structures/taurine.edi"],
                experiment: "experiments/senju.edi"
            },
            {
                tag: "two-structures",
                project: "pd-neut-tof_ferrite-austenite-beer",
                structures: ["structures/austenite.edi", "structures/ferrite.edi"],
                experiment: "experiments/beer.edi"
            }
        ];
    }
    function test_reference_projects_expose_every_carried_category(data) {
        Session.closeProject();
        const directory = ExampleRoots.fixedUrl(data.project + "/project");
        verify(Session.openProject(directory), "Each required reference project opens through the production application: " + Session.lastError);
        let projectAppearance = false;
        for (const page of ["project", "structure", "experiment", "analysis", "report"]) {
            click("appBar.tab." + page);
            const count = page === "structure" ? Session.project.structures.count : page === "experiment" ? Session.project.experiments.count : 1;
            verify(count > 0, "Every reference page reaches at least one actual datablock");
            const visited = new Set();
            for (let index = 0; index < count; ++index) {
                if (page === "structure")
                    Session.project.currentStructureIndex = index;
                if (page === "experiment")
                    Session.project.currentExperimentIndex = index;
                click("sideBar.tab.text");
                const current = Ui.page(appWindow);
                const editor = findChild(current, "text.view");
                verify(editor !== null, "Each reference datablock has a real Text editor");
                const show = Ui.find(current, "text.show");
                verify(show && show.textAt(1) === "Everything", "The real Text filter offers Everything");
                if (show.currentIndex !== 1) {
                    click("text.show");
                    tryCompare(show.popup, "opened", true, 2000, "A real click opens the Text filter");
                    const option = show.popup.contentItem.itemAtIndex(1);
                    const point = Ui.clickPoint(option);
                    verify(point !== null, "The Everything option is exposed in the real dropdown");
                    mouseClick(option, point.x, point.y);
                }
                tryCompare(editor, "readOnly", true, 2000, "The clicked Everything option makes the editor read-only");
                const file = page === "structure" ? Session.project.currentStructure.text.file
                    : page === "experiment" ? Session.project.currentExperiment.text.file
                    : page === "analysis" ? "analysis/analysis.edi" : page === "report" ? "reports/report.edi" : "project.edi";
                visited.add(file);
                let saved = page === "report" && !SettingsProof.fileFacts(directory, file).exists
                    ? "" : SettingsProof.text(directory, file);
                if (page === "experiment" && data.tag === "wish-five-banks") {
                    const name = "data_" + Session.project.currentExperiment.name;
                    const rows = saved.split("\n");
                    const start = rows.findIndex(line => line.trim() === name);
                    verify(start >= 0, "The selected WISH bank names an authored block on disk: " + name);
                    const end = rows.findIndex((line, at) => at > start && line.startsWith("data_"));
                    saved = rows.slice(start, end >= 0 ? end : rows.length).join("\n");
                }
                const carried = new Set((saved.match(/^_[A-Za-z0-9_]+\./gm) ?? []).map(tag => tag.slice(1, -1)));
                if (page === "experiment") {
                    const ambient = saved.match(/^_diffrn\..+$/gm) ?? [];
                    if (ambient.length > 0 && ambient.every(line => /\s\?\s*$/.test(line)))
                        carried.delete("diffrn"); // Unknown ambient values have no displayed entries.
                    if (data.tag === "wish-five-banks" && /_microstructure\.strain_lorentz\s+"ncaf" none none 1 0 0 0 0 0(?:\s|$)/.test(saved))
                        carried.delete("microstructure"); // This authored row has both models disabled and zero widths.
                }
                const scanReflections = page === "experiment" && data.tag === "scan" && carried.has("refln") &&
                    /^_refln\.f_calc$/m.test(saved) && !/^_refln\.(intensity_meas|intensity_meas_su)$/m.test(saved);
                if (page === "report" && !saved)
                    carried.add("report"); // The authored examples use the default report when no report file exists.
                verify(carried.size > 0, "The independent saved reference supplies categories: " + data.tag + "/" + file);
                const shown = new Set((editor.text.match(/^_[A-Za-z0-9_]+\./gm) ?? []).map(tag => tag.slice(1, -1)));
                const missing = Array.from(carried).filter(id => !shown.has(id) && !(scanReflections && id === "refln"));
                compare(missing, [], "Everything retains the saved categories: " + data.tag + "/" + file);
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
                    } else if (page === "project" && id === "structure_view") {
                        projectAppearance = true;
                    } else if (page === "experiment" && id === "data") {
                        verify(found.has("data") || found.has("data_range"), "The reference experiment has its Data or Range group");
                        if (data.tag === "scan" && /^_data\.intensity_meas\s*$/m.test(saved)) {
                            Ui.selectSidebarTab(test, current, "info");
                            const owner = Ui.find(current, "group.data", true) ? "group.data" : "group.data_range";
                            Ui.expandGroup(test, Probe, appWindow, owner);
                            const grid = Ui.find(current, "data.list", true);
                            verify(grid && grid.count > 0, "The measured scan shows a populated measured-data table");
                            for (const [column, name, suffix] of [[2, "intensity_meas", "intensityMeas"], [3, "intensity_meas_su", "intensityMeasSu"]]) {
                                const cell = Ui.find(grid, "data." + suffix + ".0", true);
                                const heading = Render.cells(grid.headerItem)[column];
                                verify(cell && heading && Ui.exposed(cell) && heading.uid === "data." + name &&
                                       Math.abs(heading.mapToItem(grid, 0, 0).x - cell.mapToItem(grid, 0, 0).x) < 1,
                                       "The shown scan row has its measured " + name + " in the authored column");
                            }
                        }
                    } else if (scanReflections && id === "refln") {
                        Ui.selectSidebarTab(test, current, "info");
                        Ui.expandGroup(test, Probe, appWindow, "group.refln");
                        const reflections = Ui.find(current, "reflections.list", true);
                        verify(reflections && reflections.count > 0, "Calculated powder reflections appear in their Info table");
                    } else if (page === "project" && legacyProjectTextCategories.includes(id)) {
                        verify(!found.has(id), "The legacy display or CLI record stays in Project Text: " + id);
                    } else if (id !== "metadata" && !categoriesWithoutSidebarGroup.includes(id)) {
                        verify(found.has(id), "Every category carried by every reference block has a group on its page: " +
                               data.tag + "/" + page + "/" + index + "/" + id + " among " + Array.from(found).join(", "));
                    }
                }
                if (page === "structure" && projectAppearance) {
                    Ui.selectSidebarTab(test, current, "settings");
                    Ui.expandGroup(test, Probe, appWindow, "group.appearance");
                    if (data.tag === "scan") {
                        const appearance = Ui.find(current, "group.appearance");
                        verify(appearance && appearance.options, "The open Appearance pane owns the scan's loaded view options");
                        compare(appearance.options.showLabels, false, "Appearance uses the fixture's saved Labels choice");
                        compare(appearance.options.showMoments, true, "Appearance uses the fixture's saved Moments choice");
                    }
                }
            }
            if (page === "structure")
                compare(Array.from(visited).sort(), data.structures, "Every authored Structure file was selected");
            else if (page === "experiment")
                compare(Array.from(visited).sort(), [data.experiment], "The selected experiments come from the authored file");
        }
    }
}
