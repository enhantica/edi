// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtCore
import QtQuick
import QtTest

import EasyApplication.Gui.Style as EaStyle

import edi.app

Item {
    id: root

    width: 1400
    height: 900

    readonly property url scan: Qt.resolvedUrl("../../../docs/user/cli/pd-neut-cwl_cosio-d20_scan-213f/project")
    readonly property url wish: Qt.resolvedUrl("../../../docs/user/cli/pd-neut-tof_ncaf-wish-5bank_start-5/project")

    DatasetsGroup {
        id: datasetsTable

        width: 530
        height: 600
        project: Session.project
        collapsed: false
        pageShown: true
    }

    ExperimentsGroup {
        id: experimentsTable

        x: 550
        width: 650
        project: Session.project
        collapsed: false
        pageShown: true
    }

    MainAreaBlockSelector {
        id: selectors

        y: 640
        areaWidth: 1050
        project: Session.project
        blocks: project ? project.experimentGroups : null
        blockIndex: project ? project.currentExperimentGroup : -1
        blocksTextRole: "name"
        blockKind: "experiment"
        outcomeRole: "fitOutcome"
        datasets: project ? project.datasets : null
        datasetIndex: project ? project.currentDatasetIndex : -1
        chipFor: project ? index => selectors.project.experimentGroups.tagsAt(index, "datasetsTag")[0] : null
        onDatasetActivated: index => project.currentExperimentIndex = index
        function watcherFor(openProject: ProjectViewModel): var {
            return (index, shown) => openProject.watchExperimentRow(selectors, index, shown);
        }
        rowWatcher: project ? watcherFor(project) : null
        readonly property bool datasetListOpen: selectors.datasetPopup.opened
        onDatasetListOpenChanged: if (project)
            project.setExperimentListShown(selectors, datasetListOpen)
    }

    ParametersGroup {
        id: parametersTable

        x: 550
        y: 300
        width: 820
        project: Session.project
    }

    TextMetrics {
        id: titleMetrics
        font.family: EaStyle.Fonts.fontFamily
        font.pixelSize: EaStyle.Sizes.fontPixelSize
    }
    TextMetrics {
        id: arrowMetrics
    }

    TestCase {
        id: test

        name: "ScanDatasetPresentation"
        when: windowShown

        function open(folder) {
            verify(Session.openProject(folder), Session.lastError);
            tryVerify(() => !Session.project.calculating, 30000);
        }

        function cleanup() {
            selectors.areaWidth = 1050;
            selectors.popup.close();
            const box = findChild(selectors, "mainArea.datasets.box");
            if (box)
                box.popup.close();
            Session.closeProject();
        }

        function fileCell(index) {
            return findChild(datasetsTable, `datasets.file.${index}`);
        }

        function start(index) {
            return findChild(datasetsTable, `datasets.start.${index}`);
        }

        function datasetIcon(index) {
            return findChild(datasetsTable, `datasets.color.${index}`);
        }

        function startIs(first) {
            const project = Session.project;
            compare(project.templateIndex, first);
            const marked = [];
            for (let index = 0; index < project.datasets.count; ++index)
                if (project.datasets.text(index, "isTemplate") === "true")
                    marked.push(index);
            compare(marked, [first]);
            tryVerify(() => start(0) && start(1) && start(0).checked === (first === 0) && start(1).checked === (first === 1));
        }

        function mark(line) {
            return line.segments.filter(piece => piece.slot || piece.fitCount);
        }

        function chip(line) {
            return line.segments.find(piece => piece.chip)?.chip.glyph;
        }

        // An empty Datasets and an empty Instrument file cell read alike: Load, and what happens without a file.
        function test_empty_cells_read_load() {
            open(root.wish);
            verify(Session.project.createExperiment(), Session.project.lastError);
            const row = Session.project.experimentGroups.count - 1;
            for (const [name, tip] of [["loadData", "Without data, edi calculates a pattern"], ["loadInstrument", "Without a file, you enter the instrument values yourself"]]) {
                tryVerify(() => findChild(experimentsTable, `experiments.${name}.${row}`)?.visible);
                const cell = findChild(experimentsTable, `experiments.${name}.${row}`);
                compare(cell.text, "Load");
                compare(cell.toolTip, tip);
            }
        }

        function test_extension_and_passive_ring() {
            open(root.scan);
            tryVerify(() => fileCell(0) && start(0));
            compare(fileCell(0).text, ".dat");
            verify(!fileCell(0).truncated);
            const fitMark = findChild(datasetsTable, "datasets.fit.0");
            verify(fitMark.ring);
            compare(fitMark.iconColor, String(EaStyle.Colors.themeForegroundDisabled));
            verify(fitMark.iconColor !== String(start(0).color));
        }

        function test_popup_rows_share_geometry_and_colour() {
            open(root.scan);
            const box = findChild(selectors, "mainArea.datasets.box");
            const closed = findChild(selectors, "mainArea.datasets.line");
            verify(box && closed);
            tryVerify(() => datasetIcon(0) && datasetIcon(1));
            const blue = EaStyle.Colors.blue;
            verify(blue.b > blue.r && blue.b > blue.g);
            compare(datasetIcon(0).iconColor, String(blue));
            compare(datasetIcon(1).iconColor, String(blue));
            compare(String(closed.segments[1].color), String(blue));
            const composite = findChild(experimentsTable, "experiments.color.0");
            // The title grey: the disabled grey is only for what is disabled (edi ADR-0140).
            compare(composite.iconColor, String(EaStyle.Colors.textTitle));
            verify(composite.iconColor !== String(EaStyle.Colors.themeForegroundDisabled));

            selectors.areaWidth = 440;
            box.popup.open();
            tryVerify(() => box.popup.opened);
            verify(box.popup.width > box.width);
            const popupList = box.popup.contentItem;
            // The owner's AS and AT: no data file column; the start dataset's row ends with the word Start.
            const keys = ["number", "color", "fitted", "name", "value", "start"];
            const cell = (key, index) => findChild(popupList, `datasets.popup.${key}.${index}${key === "value" ? ".0" : ""}`);
            function positions(index) {
                tryVerify(() => cell("value", index)?.text.endsWith(" K"), 15000);
                verify(cell("file", index) === null);
                compare(String(cell("color", index).segments[0].color), String(blue));
                return keys.map(key => cell(key, index).mapToItem(popupList, 0, 0).x);
            }
            popupList.positionViewAtIndex(0, ListView.Beginning);
            const first = positions(0);
            verify(first.every((x, index) => index === 0 || first[index - 1] < x));
            popupList.positionViewAtIndex(10, ListView.Beginning);
            compare(positions(10), first);
            selectors.areaWidth = 1050;
        }

        function test_banks_keep_their_own_colours() {
            open(root.wish);
            const project = Session.project;
            compare(project.experimentGroups.count, 1);
            compare(project.datasets.count, 1);
            compare(project.experimentGroups.tagsAt(0, "datasetsTag")[0].label, "5 banks");
            verify(!findChild(selectors, "mainArea.blocks").visible);
            verify(!findChild(selectors, "mainArea.datasets").visible);
            const bank = findChild(selectors, "mainArea.series.bank");
            const line = findChild(selectors, "mainArea.series.bank.line");
            tryVerify(() => bank && bank.visible && line && line.segments.length > 0);
            compare(bank.count, 5);
            // The row's name is the file group's: editing it must not rename the first bank.
            const name = findChild(experimentsTable, "experiments.name.0");
            verify(name && name.locked);
            const first = String(line.segments[0].color);
            compare(first, String(AppColors.experiment(0)));

            bank.blockActivated(1);
            tryCompare(project, "currentBank", 1);
            compare(project.currentExperiment.name, "wish_2_9");
            compare(project.currentDatasetIndex, 0);
            tryVerify(() => String(line.segments[0].color) === String(AppColors.experiment(1)));
            verify(String(line.segments[0].color) !== first);
        }

        function test_start_survives_selection_fit_and_undo() {
            open(root.scan);
            const project = Session.project;
            const line = findChild(selectors, "mainArea.blocks.line");
            const policy = findChild(experimentsTable, "experiments.fit.0");
            tryVerify(() => line && policy && chip(line));
            compare(mark(line), policy.segments);
            startIs(0);

            project.currentExperimentIndex = 1;
            tryCompare(project, "currentExperimentIndex", 1);
            startIs(0);
            tryVerify(() => !project.calculating && project.fit.available, 30000);
            compare(chip(line), Session.tag("fittingMode", "sequential").glyph);
            project.analysis.fittingMode = "single";
            const singleGlyph = Session.tag("fittingMode", "single").glyph;
            tryCompare(project.analysis, "fittingMode", "single");
            tryVerify(() => project.experimentGroups.tagsAt(0, "datasetsTag")[0].glyph === singleGlyph);
            tryVerify(() => chip(line) === singleGlyph);
            tryVerify(() => !project.calculating && project.fit.available, 30000);
            project.fit.start();
            tryVerify(() => !project.fit.running && project.experimentGroups.text(0, "fittedCount") === "1", 90000);
            compare(project.datasets.text(0, "fitted"), "false");
            compare(project.datasets.text(1, "fitted"), "true");
            startIs(0);
            compare(mark(line), policy.segments);
            compare(policy.segments[1].text, "1/213");
            compare(chip(line), singleGlyph);

            verify(project.canUndo);
            project.undo();
            tryVerify(() => project.experimentGroups.text(0, "fittedCount") === "0", 30000);
            startIs(0);

            tryVerify(() => !project.calculating && project.fit.available, 30000);
            project.fit.start();
            tryVerify(() => !project.fit.running && project.experimentGroups.text(0, "fittedCount") === "1", 90000);
            const folder = StandardPaths.writableLocation(StandardPaths.TempLocation) + `/edi-scan-start-${Date.now()}`;
            const savedProject = Session.projectDirectoryUrl(folder);
            verify(Session.saveAs(savedProject), Session.lastError);
            verify(project.canUndo, "Moving Save As keeps the shown fit undoable");
            Session.closeProject();
            open(savedProject);
            startIs(0);
            compare(Session.project.datasets.text(1, "fitted"), "true");
        }

        function test_parameter_columns_fit_the_header_and_control() {
            open(root.scan);
            const analysis = Session.project.analysis;
            analysis.fittingMode = "joint";
            tryCompare(analysis, "fittingMode", "joint");
            const shared = findChild(parametersTable, "parameters.sharedHeader");
            const free = findChild(parametersTable, "parameters.freeHeader");
            tryVerify(() => shared && free && shared.visible && free.visible);
            for (const header of [shared, free]) {
                const role = header.objectName === "parameters.sharedHeader" ? "shared" : "free";
                const box = findChild(parametersTable, `parameters.${role}.0`);
                verify(box);
                // The title, the gap to its arrow, the arrow and the inset at the right edge, each as measured text.
                const arrow = Array.from(header.children).find(child => child.text !== undefined && child.text !== "");
                verify(arrow, `the ${role} title has its arrow`);
                arrowMetrics.font = arrow.font;
                arrowMetrics.text = arrow.text;
                titleMetrics.text = header.text;
                const em = EaStyle.Sizes.fontPixelSize;
                const title = Math.ceil(titleMetrics.advanceWidth + 0.25 * em + arrowMetrics.advanceWidth + 0.5 * em);
                tryCompare(header, "width", Math.max(Math.ceil(box.implicitWidth), title), 5000, `the ${role} column is as wide as its title and its box need`);
                tryVerify(() => Math.abs(header.mapToItem(root, header.width, 0).x - box.mapToItem(root, box.width, 0).x) < 0.5, 5000, `${role} header and check box share a right edge`);
            }
        }
    }
}
