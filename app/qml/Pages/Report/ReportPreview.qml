// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements

import edi.app

// The Report page's live preview (edi ADR-0036): the report model's sections, in its order, drawn from the model's
// JSON values only. It is set as the HTML report is, after the owner's reference report (diffraction-lib's style,
// 2026-10-13): PT Sans headings at its sizes and margins, numbered sections and records, each category of a structure
// or an experiment in its own subsection under its figure (the structure view, the pattern chart), bordered tables one
// line per row, in the app's theme colours.
Flickable {
    id: preview
    // A tutorial step on it is about the whole view (TutorialPanel.standsForAll).
    readonly property bool standsForView: true
    // Scrolled to whole device pixels: a 1 px border or a hairline falls between two otherwise and is lost.
    pixelAligned: true

    property ReportViewModel report: null
    // Whether the preview is drawn. Reading the model builds the report, so a preview that is not drawn reads
    // nothing: opening a project builds its report only when the Report page is shown.
    property bool drawn: true
    // Every table and figure at once, whatever is in view: a save takes the figures of the whole report.
    property bool everything: false
    // The report's model while the preview is drawn, else the model last drawn, so a page shown again with the report
    // unchanged keeps its sections, tables and figures (the owner, 2026-12-18: the page was made again on every
    // opening); none without a report.
    readonly property var liveModel: report && drawn ? report.model : null
    property var model: ({})
    onLiveModelChanged: {
        if (liveModel !== null)
            model = liveModel;
        else if (!report)
            model = {};
    }
    onModelChanged: followPlace()
    // The title block and the summary's own model: the report's, or what the project states until the first one is built.
    readonly property var head: model.sections ? model : report && drawn ? report.header : ({})
    readonly property var sections: head.sections ?? []
    // Whether `item` is within a screen of the view, by `top` and `height` on the content: what is made now; the rest
    // is made as it scrolls near (the owner, 2026-12-18: the page shows its top at once). The extra arguments only
    // make the binding follow the scroll and the layout.
    function near(item: Item, top: real, height: real, ...layout): bool {
        if (preview.everything)
            return true;
        const y = item.mapToItem(preview.contentItem, 0, 0).y;
        return y < top + 2 * height && y + Math.max(item.height, 1) > top - height;
    }
    // The slots ask once the columns have placed them: before that every one is at the top, and all would be made.
    signal placed
    // Set as the page is removed: a delayed call can still come after that, when its functions are gone.
    property bool removed: false
    Component.onDestruction: removed = true
    function placeSlots() {
        if (preview.removed)
            return;
        preview.layOut(column);
        if (preview.following)
            preview.toPlace();
        else
            preview.keepPlace();
        preview.tellPart();
        preview.placed();
    }
    // What is read stays in place while the sections above it are made or change their height: the first block that
    // starts in the view or fills it, and how far its top is below the view's.
    property Item readBlock: null
    property real readOffset: 0
    property bool keepingPlace: false
    // The same place by name: the structure or experiment read, its category (none above the first), and how far the
    // view's top is below that. A category begun above the view and still filling a good part of it is the one read, so
    // leaving it out returns to its own record's top. A record is updated in place, so after one before it is removed or
    // moved the block read stands in another structure or experiment: with every new model the place is looked up by
    // its name.
    property var readName: null
    property bool following: false
    function nameOf(block: Item): var {
        let slot = null;
        for (let up = block; up && up !== contentItem; up = up.parent) {
            if (up instanceof CategorySlot)
                slot = up as CategorySlot;
            const record = up as Record;
            if (record) {
                const top = (slot ?? record).mapToItem(contentItem, 0, 0).y;
                return {
                    section: record.section,
                    id: record.modelData.id,
                    at: record.index,
                    category: slot ? slot.name : "",
                    offset: contentY - top
                };
            }
        }
        return null;
    }
    function recordAt(section: string, id: string): Record {
        const at = (model[section] ?? []).findIndex(item => item.id === id);
        return at < 0 ? null : (section === "structures" ? structureRecords : experimentRecords).itemAt(at) as Record;
    }
    // A figure not made yet, by the name its item will have ("report.pattern.1", "report.structure.0"): its record's
    // top is brought into the view, so the figure is made as one scrolled to is; a tutorial card that points at it
    // finds it then. False when there is no such record, or the charts are left out.
    function showFigure(name: string): bool {
        const parts = /^report\.(pattern|structure)\.(\d+)$/.exec(name);
        const record = parts && preview.charts ? (parts[1] === "structure" ? structureRecords : experimentRecords).itemAt(Number(parts[2])) as Record : null;
        if (!record)
            return false;
        const y = Math.max(0, Math.min(record.mapToItem(contentItem, 0, 0).y, contentHeight - height));
        if (Math.abs(y - contentY) >= 1)
            contentY = y;
        return true;
    }
    // A new model: the place read is found again by its name.
    function followPlace() {
        if (!readName)
            return;
        following = true;
        readBlock = null;
        Qt.callLater(preview.placeSlots);
    }
    // A category no longer there gives way to its record's top, a record to the report's start. One whose record is
    // still being made is waited for.
    function toPlace() {
        const record = recordAt(readName.section, readName.id);
        const slot = record && readName.category ? record.slotOf(readName.category) : null;
        const lost = readName.category !== "" && !slot;
        const y = !record ? 0 : (slot ?? record).mapToItem(contentItem, 0, 0).y + (lost ? 0 : readName.offset);
        // A view the reader is scrolling goes on from where it is while what they read has not moved in the list.
        const scrolled = moving && record && !lost && record.index === readName.at;
        if (!scrolled && Math.abs(Math.max(0, y) - contentY) >= 1) {
            keepingPlace = true;
            contentY = Math.max(0, y);
            keepingPlace = false;
        }
        if (record && lost && !record.made)
            return;
        following = false;
        takePlace();
    }
    onMovementStarted: following = false
    // With `begun`, the block that starts above the view and takes at least a quarter of it.
    function blockInView(item: Column, top: real, begun: bool): Item {
        for (const child of item.children) {
            const y = top + child.y;
            if (!child.visible || y + child.height < preview.contentY)
                continue;
            if (child instanceof Column) {
                const inner = preview.blockInView(child as Column, y, begun);
                if (inner)
                    return inner;
            } else if (begun) {
                if (y < preview.contentY && y + child.height >= preview.contentY + preview.height / 4)
                    return child;
            } else if (child.height > 0 && (y >= preview.contentY || y + child.height >= preview.contentY + preview.height)) {
                return child;
            }
        }
        return null;
    }
    function takePlace() {
        if (following)
            return;
        readBlock = contentY > 0 ? blockInView(column, column.y, false) : null;
        if (readBlock)
            readOffset = readBlock.mapToItem(contentItem, 0, 0).y - contentY;
        const begun = contentY > 0 ? blockInView(column, column.y, true) : null;
        readName = (begun ? nameOf(begun) : null) ?? (readBlock ? nameOf(readBlock) : null);
    }
    function keepPlace() {
        if (!readBlock || moving)
            return;
        const y = readBlock.mapToItem(contentItem, 0, 0).y - readOffset;
        if (Math.abs(y - contentY) < 1)
            return;
        keepingPlace = true;
        contentY = y;
        keepingPlace = false;
    }
    onContentYChanged: {
        if (!keepingPlace)
            takePlace();
        tellPart();
    }
    // The part filling most of the view of those the report being made does not have yet: it is made next, also while
    // the page still shows the whole report made before.
    function tellPart() {
        if (!report)
            return;
        if (following)
            return report.showsPart(readName.section, readName.id, readName.category);
        let next = null;
        let most = 0;
        for (let part = 0; part < structureRecords.count + experimentRecords.count; ++part) {
            const at = part - structureRecords.count;
            const record = (at < 0 ? structureRecords.itemAt(part) : experimentRecords.itemAt(at)) as Record;
            if (!record || report.partMade(record.section, record.modelData.id))
                continue;
            const y = record.mapToItem(contentItem, 0, 0).y;
            const seen = Math.min(y + record.height, contentY + height) - Math.max(y, contentY);
            if (seen > most) {
                next = record;
                most = seen;
            }
        }
        const read = next && readName && readName.section === next.section && readName.id === next.modelData.id;
        report.showsPart(next ? next.section : "", next ? next.modelData.id : "", read ? readName.category : "");
    }
    Connections {
        target: preview.report
        function onPartsMadeChanged() {
            preview.tellPart();
        }
        // A category left out gives way to its record's top, a record to the report's start. An answer about another
        // place than the one read moves nothing.
        function onPartRemoved(section: string, id: string, category: string) {
            const read = preview.readName;
            if (read && (read.section !== section || read.id !== id || (category !== "" && read.category !== category)))
                return;
            if (read && category !== "") {
                preview.followPlace();
                return;
            }
            preview.following = false;
            preview.readName = null;
            preview.contentY = 0;
        }
    }
    onContentHeightChanged: Qt.callLater(preview.placeSlots)
    function layOut(item: Column) {
        for (const child of item.children) {
            if (child instanceof Column)
                preview.layOut(child as Column);
        }
        item.forceLayout();
    }
    // About how high a category not made yet will be: its heading and its tables' lines, a long table's window of them.
    function estimatedHeight(category): real {
        if (!category)
            return 2 * preview.em;
        const lines = category.table.row_count ?? category.table.rows.length;
        const listed = category.rows.length + (lines > 100 ? 20 : lines) + (lines > 0 ? 1 : 0);
        return Math.round(2.5 * preview.em + listed * 20.4 * preview.pt);
    }

    // An evolution chart's height to its width: the Evolution tab's at the app's default window size, so a report's
    // chart has the axes' proportions the app shows (the owner, 2026-10-14).
    readonly property real evolutionAspect: 1.05
    readonly property real em: EaStyle.Sizes.fontPixelSize
    // The reference's sizes and margins are in points over its 10.04 pt body.
    readonly property real pt: em / 10.04
    // The figures (the structure views and the pattern charts), unless Contents leaves the charts out.
    readonly property bool charts: ApplicationInfo.reportChartsIncluded()

    // What moves a figure onto whole device pixels, whatever the text heights above it add up to, so the plot areas'
    // borders are drawn whole.
    function pixelShift(item: Item): real {
        let y = 0;
        for (let up = item; up && up !== preview.contentItem; up = up.parent)
            y += up.y;
        const ratio = Screen.devicePixelRatio;
        return Math.round(y * ratio) / ratio - y;
    }
    function shown(name) {
        return ApplicationInfo.reportSection(name, false);
    }

    // The Text tab's background, under the scrolling content (the owner, 2026-10-21).
    Rectangle {
        parent: preview
        anchors.fill: parent
        z: -1
        color: EaStyle.Colors.textViewBackground
    }
    // The figures for the PDF as images, each at twice its size and named as the static report names it
    // (structure-0, pattern-1, ...). They are copies of the preview's figures in the light colours, as a PDF is for
    // print, made outside the view, given a few frames to draw, then grabbed and removed. `done` gets the images once
    // every grab has answered, null for a figure that cannot be drawn: the save then says so and writes nothing.
    // A save publishes the model it writes just before this, and a repeater remade for it can hold no record for a
    // moment, or one with no figure while the charts option is read again: the grab then waits for every record's
    // figure, so a repeat save keeps its figures (a pattern figure went missing from about one save in two). Past 10
    // seconds in which no further figure came, it grabs what there is.
    function grabFigures(done) {
        grabWait.done = done;
        grabWait.missing = -1;
        grabWait.left = 200;
        grabWait.check();
    }
    // How many records have no figure yet.
    function figuresMissing(): int {
        let missing = 0;
        if (preview.charts) {
            for (const records of [structureRecords, experimentRecords]) {
                for (let i = 0; i < records.count; ++i) {
                    const record = records.itemAt(i);
                    if (!record || !record.figureItem)
                        ++missing;
                }
            }
        }
        for (let i = 0; i < evolutionRecords.count; ++i) {
            if (!evolutionRecords.itemAt(i))
                ++missing;
        }
        return missing;
    }
    Timer {
        id: grabWait

        property var done: null
        property int left: 0
        property int missing: -1

        function check() {
            const now = preview.figuresMissing();
            if (missing < 0 || now < missing) {
                missing = now;
                left = 200;
            }
            if (left > 0 && now > 0) {
                --left;
                start();
                return;
            }
            const finish = done;
            done = null;
            if (finish)
                ApplicationInfo.reportGrabFigures(finish);
        }

        interval: 50
        onTriggered: check()
    }
    // A line never breaks just after a hyphen or a dash ("Per-" over "bank", "Jorgensen–" over "Von Dreele"): a word
    // joiner after each holds the two sides together (the owner's sweep, 2026-11-22).
    // Nor does a paragraph end on one word alone: its last two words are held together.
    function unbroken(text: string): string {
        return text.replace(/([-\u2013])/g, "$1\u2060").replace(/ (\S+)$/, "\u00a0$1");
    }
    function number(section) {
        return ApplicationInfo.reportSection(section, true);
    }
    // A key-value table's rows from the model's rows, each value followed by its units after a space (90 deg, 3.88 Å).
    function keyValues(rows) {
        return ApplicationInfo.reportKeyValues(rows);
    }

    contentHeight: column.implicitHeight + 2 * AppSizes.reportPadding
    clip: true
    ScrollBar.vertical: EaElements.ScrollBar {
        policy: ScrollBar.AsNeeded
    }

    // A heading: PT Sans in its regular weight at the reference's size, with its margins. A heading right under another
    // starts after the larger of the two margins between them, as the reference's margins collapse.
    component Heading: EaElements.Label {
        property int level: 2
        property int under: 0  // the level of a heading right above this one; 0 for none
        readonly property var sizes: ({
                "2": 14.35,
                "3": 11.96,
                "4": 10.91
            })
        readonly property var tops: ({
                "2": 16.8,
                "3": 17.5,
                "4": 13.2
            })
        readonly property var bottoms: ({
                "2": 7,
                "3": 10.8,
                "4": 6.2
            })

        width: parent ? parent.width : implicitWidth
        wrapMode: Text.Wrap
        topPadding: Math.max(0, tops[level] - (under > 0 ? bottoms[under] : 0)) * preview.pt
        bottomPadding: bottoms[level] * preview.pt
        font.family: EaStyle.Fonts.fontFamily
        font.pixelSize: Math.round(sizes[level] * preview.pt)
        color: EaStyle.Colors.themeForeground
    }

    // A text the user gave. A long run without spaces breaks anywhere, as the search for a place between words takes
    // seconds; each change of `text` or `wrapMode` lays out again, so neither a new nor an old run meets that search.
    component UserText: EaElements.Label {
        property string shown: ""
        onShownChanged: {
            wrapMode = Text.WrapAnywhere;
            text = shown;
            wrapMode = ApplicationInfo.wrapModeFor(shown);
        }
    }

    // One category: its heading, its labelled values, then its table.
    component CategoryBlock: Column {
        id: block

        required property var category
        property int level: 4
        property int under: 0

        width: parent ? parent.width : 0
        Heading {
            level: block.level
            under: block.under
            text: preview.unbroken(block.category.title)
        }
        ReportTable {
            visible: rows.length > 0
            rows: preview.keyValues(block.category.rows)
        }
        Item {
            visible: block.category.rows.length > 0 && (block.category.table.row_count ?? block.category.table.rows.length) > 0
            width: 1
            height: 6.2 * preview.pt
        }
        ReportTable {
            columns: block.category.table.columns
            rows: block.category.table.rows
            report: preview.report
            rowsKey: block.category.table.rows_key ?? ""
            storedRows: block.category.table.row_count ?? 0
        }
    }

    component CategorySlot: Loader {
        required property int index
        required property string name
        property var latest: null
    }

    // A structure or an experiment: its numbered heading, then its categories. The records are counted, not listed, so a
    // rebuilt model updates each record and its figure in place rather than making them again.
    component Record: Column {
        id: record

        required property int index
        property string section: ""
        readonly property var modelData: (preview.model[section] ?? [])[index] ?? ({
                "id": "",
                "categories": []
            })
        // Named but not made yet: the report is shown as its sections are made.
        readonly property bool made: modelData.categories.length > 0 || preview.report?.complete === true

        width: parent ? parent.width : 0
        // The figure, for the PDF's grab, which reads only its size: the loader, sized as the figure will be, until the
        // figure is made; null while the charts are left out.
        readonly property Item figureItem: figure.status === Loader.Ready ? figure.item as Item : figure.active ? figure : null
        Heading {
            level: 3
            under: record.index === 0 ? 2 : 0
            text: `${preview.number(record.section)}.${record.index + 1}.  ${record.modelData.id}`
        }
        // Its figure first, as the reference report places it: the structure view or the pattern chart, framed by a border
        // in the tables' colour (the owner, 2026-11-24; the charts had none, 2026-10-14); spaced as a table is.
        Item {
            id: figureBox

            visible: preview.charts
            width: parent.width
            height: visible ? figure.height : 0
            transform: Translate {
                y: preview.pixelShift(figureBox)
            }

            // Made a slice at a time, as the categories are: a report's charts and structure views, made at once, held
            // the window on the Report page's first show. And only once near the view, then kept.
            Loader {
                id: figure
                readonly property bool nearView: preview.near(figureBox, preview.contentY, preview.height, record?.y ?? 0, column.height)
                property bool wanted: false
                onNearViewChanged: Qt.callLater(preview.placeSlots)
                Component.onCompleted: Qt.callLater(preview.placeSlots)
                Connections {
                    target: preview
                    function onPlaced() {
                        if (figure.nearView)
                            figure.wanted = true;
                    }
                }
                asynchronous: true
                active: preview.charts && wanted && record.made
                width: parent.width
                height: preview.charts ? Math.round(width * 0.7) : 0
                sourceComponent: record.section === "structures" ? structureFigure : record.modelData.single_crystal ? singleCrystalFigure : patternFigure
            }
            // Every figure in the same border (the owner, 2026-11-24), its control buttons inside it.
            Rectangle {
                width: figure.width
                height: figure.height
                color: "transparent"
                border.width: EaStyle.Sizes.borderThickness
                border.color: EaStyle.Colors.appBorder
            }
            EaElements.Label {
                objectName: "report.preparing"
                anchors.centerIn: parent
                visible: !record.made
                color: EaStyle.Colors.themeForegroundMinor
                text: qsTr("Preparing…")
            }
        }
        // The figures in the light theme's colours whatever the app's, as the HTML and PDF draw them.
        Component {
            id: structureFigure
            StructureView {
                objectName: "report.structure." + record.index
                report: preview.report
                reportStructure: record.modelData.id
                reportToolbar: true
                colors: FigureColors {
                    light: true
                }
            }
        }
        Component {
            id: patternFigure
            PatternChart {
                objectName: "report.pattern." + record.index
                report: preview.report
                reportExperiment: record.modelData.id
                reportToolbar: true
                colors: FigureColors {
                    light: true
                }
            }
        }
        Component {
            id: singleCrystalFigure
            SingleCrystalChart {
                objectName: "report.singleCrystal"
                reportData: record.modelData.single_crystal
                colors: FigureColors {
                    light: true
                }
            }
        }
        // Each category is made a slice at a time (asynchronous), so a long report's first show does not hold the
        // window: made all at once, the 44k scan's report took 1.2 s in one frame.
        function slotOf(category: string): Item {
            for (let at = 0; at < categoryNames.count; ++at) {
                if (categoryNames.get(at).name === category)
                    return categorySlots.itemAt(at);
            }
            return null;
        }
        // The names of the categories, each keeping its slot: one added or left out leaves the others as they are.
        function nameCategories() {
            const names = modelData.categories.map(item => item.id);
            for (let at = categoryNames.count - 1; at >= 0; --at) {
                if (!names.includes(categoryNames.get(at).name))
                    categoryNames.remove(at);
            }
            names.forEach((name, place) => {
                let at = place;
                while (at < categoryNames.count && categoryNames.get(at).name !== name)
                    ++at;
                if (at === categoryNames.count)
                    categoryNames.insert(place, {
                        "name": name
                    });
                else if (at !== place)
                    categoryNames.move(at, place, 1);
            });
        }
        onModelDataChanged: nameCategories()
        Component.onCompleted: nameCategories()
        ListModel {
            id: categoryNames
        }
        Repeater {
            id: categorySlots
            model: categoryNames
            delegate: CategorySlot {
                id: categorySlot
                objectName: `report.${record.section}.${record.index}.${index}`
                latest: record.modelData.categories.find(item => item.id === name) ?? null
                // Kept while the report still being made repeats it: a new object would make the tables again.
                property var modelData: null
                onLatestChanged: if (!preview.report?.samePart(latest, modelData))
                    modelData = latest
                // Made once it comes within a screen of the view, and kept.
                readonly property bool nearView: preview.near(categorySlot, preview.contentY, preview.height, record?.y ?? 0, column.height)
                property bool wanted: false
                onNearViewChanged: Qt.callLater(preview.placeSlots)
                Component.onCompleted: Qt.callLater(preview.placeSlots)
                Connections {
                    target: preview
                    function onPlaced() {
                        if (categorySlot.nearView)
                            categorySlot.wanted = true;
                    }
                }
                width: parent ? parent.width : 0
                // A slot not made yet keeps a line's height, so the ones under it have a place to scroll to.
                height: status === Loader.Ready ? (item as Item).implicitHeight : preview.estimatedHeight(categorySlot.latest)
                active: wanted && modelData !== null
                asynchronous: true
                sourceComponent: CategoryBlock {
                    category: categorySlot.modelData
                    // A heading after the figure is spaced as one after a table.
                    under: categorySlot.index === 0 && !preview.charts ? 3 : 0
                }
            }
        }
    }

    Component {
        id: printStructure
        StructureView {
            colors: FigureColors {
                light: true
            }
        }
    }
    Component {
        id: printEvolution
        EvolutionChart {
            titleInText: true
            colors: FigureColors {
                light: true
            }
        }
    }
    Component {
        id: printSingleCrystal
        SingleCrystalChart {
            titleInText: true
            colors: FigureColors {
                light: true
            }
        }
    }
    Component {
        id: printPattern
        PatternChart {
            colors: FigureColors {
                light: true
            }
        }
    }

    // The PDF's figure copies, left of the window's content and so out of view, kept until they are grabbed. Not in the
    // preview: a small window hides it while the sidebar with Export is shown, and a hidden chart draws nothing.
    Item {
        id: printFigures

        parent: preview.Window.window?.contentItem ?? preview.contentItem
        property var jobs: []
        // The jobs until their capture ends; `jobs` is emptied once they are grabbed.
        property var copies: []
        // Each figure's grab by its name, null until it answers.
        property var figures: null
        property var done: null
        property int frames: 0
        // Seconds since the last drawn frame before the grab or the last answer after it. Counted by a timer of this
        // thread, so a second in which a large figure keeps the app busy is one tick at most.
        property int quiet: 0

        function start(jobs, figures, done) {
            ApplicationInfo.reportCaptureStart(jobs, figures, done);
        }
        // Grabs every copy, removes them all once the last grab has answered and hands the images on.
        function grabAll() {
            ApplicationInfo.reportCaptureAll();
        }

        // A window that draws nothing, a minimised one for example, never answers: the save ends and says so.
        Timer {
            interval: 1000
            repeat: true
            running: printFigures.done !== null
            onTriggered: {
                if (++printFigures.quiet >= 10)
                    ApplicationInfo.reportCaptureGiveUp();
            }
        }

        x: -width - AppSizes.reportPadding
        width: column.width
        height: childrenRect.height

        // Three drawn frames after the copies are made, so the charts and the 3D views have drawn.
        Connections {
            target: printFigures.jobs.length > 0 ? printFigures.Window.window : null
            function onFrameSwapped() {
                ApplicationInfo.reportCaptureFrame();
            }
        }
    }

    Column {
        id: column

        x: AppSizes.reportPadding
        y: AppSizes.reportPadding
        width: preview.width - 2 * AppSizes.reportPadding

        // The title block: what it is, then the project's title (its short name without one) and its authors.
        EaElements.Label {
            bottomPadding: 14 * preview.pt
            font.pixelSize: Math.round(14.35 * preview.pt)
            color: EaStyle.Colors.themeForeground
            text: qsTr("%1 Report").arg(Qt.application.name)
        }
        UserText {
            objectName: "report.preview.title"
            width: parent.width
            font.pixelSize: Math.round(17.22 * preview.pt)
            color: EaStyle.Colors.themeForeground
            shown: preview.unbroken(preview.head.title || preview.head.name || "")
            textFormat: Text.PlainText
        }
        EaElements.Label {
            visible: text !== ""
            topPadding: 7 * preview.pt
            color: EaStyle.Colors.themeForegroundMinor
            text: preview.head.authors ?? ""
            textFormat: Text.PlainText
        }
        // The title block's margin, less the first heading's own.
        Item {
            width: 1
            height: (22.8 - 16.8) * preview.pt
        }

        // Project summary
        Column {
            width: parent.width
            visible: preview.shown("summary")
            Heading {
                text: `${preview.number("summary")}.  ` + qsTr("Project summary")
            }
            UserText {
                objectName: "report.preview.description"
                visible: text !== ""
                width: parent.width
                topPadding: (11.9 - 7) * preview.pt
                bottomPadding: 20.4 * preview.pt
                // About one and a half lines for the font: 20.4 report points over this smaller font read as double
                // spacing, and the reference's own ratio still as near double (the owner's sweeps, 2026-11-22).
                lineHeightMode: Text.FixedHeight
                lineHeight: Math.round(font.pixelSize * 1.45)
                color: EaStyle.Colors.themeForeground
                shown: preview.unbroken(preview.head.description ?? "")
                textFormat: Text.PlainText
            }
            ReportTable {
                rows: [[qsTr("Short name"), preview.head.name ?? ""], [qsTr("Structures"), (preview.head.structure_ids ?? []).join(", ")], [qsTr("Experiments"), (preview.head.experiment_ids ?? []).join(", ")], [qsTr("Generated"), preview.head.generated ?? ""]]
            }
        }

        // Analysis: the software, the minimizer, the fitting mode and the fit result
        Column {
            width: parent.width
            visible: preview.shown("analysis")
            Heading {
                text: `${preview.number("analysis")}.  ` + qsTr("Analysis")
            }
            Repeater {
                model: preview.shown("analysis") ? (preview.model.analysis_categories ?? []).length : 0
                delegate: Loader {
                    id: analysisSlot
                    required property int index
                    readonly property var latest: (preview.model.analysis_categories ?? [])[index] ?? null
                    // Kept while the report still being made repeats it: a new object would make the tables again.
                    property var modelData: null
                    onLatestChanged: if (!preview.report?.samePart(latest, modelData))
                        modelData = latest
                    readonly property bool nearView: preview.near(analysisSlot, preview.contentY, preview.height, column.height)
                    property bool wanted: false
                    onNearViewChanged: Qt.callLater(preview.placeSlots)
                    Component.onCompleted: Qt.callLater(preview.placeSlots)
                    Connections {
                        target: preview
                        function onPlaced() {
                            if (analysisSlot.nearView)
                                analysisSlot.wanted = true;
                        }
                    }
                    width: parent ? parent.width : 0
                    height: status === Loader.Ready ? (item as Item).implicitHeight : preview.estimatedHeight(analysisSlot.latest)
                    active: wanted && modelData !== null
                    asynchronous: true
                    sourceComponent: CategoryBlock {
                        category: analysisSlot.modelData
                        level: 3
                        under: analysisSlot.index === 0 ? 2 : 0
                    }
                }
            }
        }

        // Structures, one record each
        Column {
            width: parent.width
            visible: preview.shown("structures")
            Heading {
                text: `${preview.number("structures")}.  ` + qsTr("Structures")
            }
            Repeater {
                id: structureRecords
                model: preview.shown("structures") ? (preview.model.structures ?? []).length : 0
                delegate: Record {
                    section: "structures"
                }
            }
        }

        // Experiments, one record each
        Column {
            width: parent.width
            visible: preview.shown("experiments")
            Heading {
                text: `${preview.number("experiments")}.  ` + qsTr("Experiments")
            }
            Repeater {
                id: experimentRecords
                model: preview.shown("experiments") ? (preview.model.experiments ?? []).length : 0
                delegate: Record {
                    section: "experiments"
                }
            }
        }

        // Correlations
        Column {
            width: parent.width
            visible: preview.shown("correlations")
            Heading {
                text: `${preview.number("correlations")}.  ` + qsTr("Correlations")
            }
            ReportCorrelations {
                correlations: preview.model.correlations ?? null
            }
        }

        // Evolution, for a scan
        Column {
            width: parent.width
            visible: preview.shown("evolution")
            Heading {
                text: `${preview.number("evolution")}.  ` + qsTr("Evolution")
            }
            // One chart per parameter the Evolution tab lists, in its order, as the HTML report draws them: one to a row,
            // the column's width, with the app's proportions, each in the border every figure has (the owner, 2026-11-24).
            // Placed by bindings rather than a Column, so the charts follow a width change at once, not at the next layout
            // pass.
            Item {
                id: evolutionCharts

                readonly property real spacing: EaStyle.Sizes.fontPixelSize
                readonly property real chartWidth: width
                readonly property real chartHeight: Math.round(chartWidth * preview.evolutionAspect)
                readonly property int rows: evolutionRecords.count

                width: parent.width
                height: rows > 0 ? rows * chartHeight + (rows - 1) * spacing : 0
                transform: Translate {
                    y: preview.pixelShift(evolutionCharts)
                }

                Repeater {
                    id: evolutionRecords

                    model: preview.shown("evolution") ? (preview.model.evolution ?? []) : []
                    // Each chart made a slice at a time, as the categories are: a scan's charts made at once held the
                    // Report page's first show for about 0.4 s (the owner, 2026-11-23).
                    delegate: Loader {
                        id: evolutionSlot
                        required property var modelData
                        required property int index
                        // What a PDF's print copy of the chart is made from (reportGrabFigures): read from the record,
                        // so a save never waits for the chart itself to be made.
                        readonly property var reportSeries: modelData

                        readonly property bool nearView: preview.near(evolutionSlot, preview.contentY, preview.height, column.height)
                        property bool wanted: false
                        onNearViewChanged: Qt.callLater(preview.placeSlots)
                        Component.onCompleted: Qt.callLater(preview.placeSlots)
                        Connections {
                            target: preview
                            function onPlaced() {
                                if (evolutionSlot.nearView)
                                    evolutionSlot.wanted = true;
                            }
                        }
                        y: index * (evolutionCharts.chartHeight + evolutionCharts.spacing)
                        width: evolutionCharts.chartWidth
                        height: evolutionCharts.chartHeight
                        active: wanted
                        asynchronous: true
                        Rectangle {
                            z: 1
                            anchors.fill: parent
                            color: "transparent"
                            border.width: EaStyle.Sizes.borderThickness
                            border.color: EaStyle.Colors.appBorder
                        }
                        sourceComponent: EvolutionChart {
                            objectName: "report.evolution"
                            width: evolutionSlot.width
                            height: evolutionSlot.height
                            reportSeries: evolutionSlot.reportSeries
                            reportStyles: preview.model.pattern_styles ?? []
                            colors: FigureColors {
                                light: true
                            }
                        }
                    }
                }
            }
        }
    }
}
