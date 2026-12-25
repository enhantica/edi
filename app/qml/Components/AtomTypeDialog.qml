// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements
import EasyApplication.Gui.Components as EaComponents
import edi.app

// The atom type picker (edi ADR-0151; the owner's design in edi #490): a search field over the periodic table at the
// left, and at the right the chosen element with its isotopes as the linked neutron experiments' table holds them, with
// each isotope's natural abundance (IUPAC) and the table's scattering values. A tile is dimmed while the typed text
// matches neither its symbol nor its name, and disabled when the table has no value for the element. A typed isotope
// highlights its row, and Enter takes a typed symbol or isotope. OK sets the site's type.
AppDialog {
    id: dialog
    objectName: "atomType.dialog"
    property StructureViewModel structure: null
    // The site whose type is chosen, and the type it had.
    property int siteRow: -1
    property string element: ""
    property string chosenKey: ""
    property string search: ""
    // The type the site had when the dialog opened: deuterium's two spellings, D and 2H (ADR-0067 §8), are one row,
    // and a site keeps its own spelling when the choice stays on it.
    property string openedType: ""
    function rowKeyOf(type) {
        return type.toLowerCase() === "2h" ? "D" : type;
    }
    signal chosen(int siteRow, string key)
    title: qsTr("Atom type")
    modal: !AppState.tutorialRunning
    standardButtons: Dialog.Ok | Dialog.Cancel
    readonly property real em: EaStyle.Sizes.fontPixelSize
    readonly property real gap: Math.round(em * 0.25)
    readonly property var elements: ApplicationInfo.periodicTable()
    // The elements the structure's tables hold a type for, by symbol, so a tile without one is disabled.
    readonly property var typed: {
        const held = {};
        const types = structure ? structure.atomTypes : [];
        for (const type of types)
            held[dialog.elementOf(type)] = true;
        return held;
    }
    function elementOf(type) {
        const match = /^\d*([A-Z][a-z]?)/.exec(type);
        const symbol = match ? match[1] : "";
        return symbol === "D" ? "H" : symbol;
    }
    // The element a typed text names, whatever its case: "7li" and "7Li" are lithium, "2d" deuterium's hydrogen.
    function typedElementOf(text) {
        const letters = /^\d*([a-z]{1,2})/i.exec(text.trim());
        if (!letters)
            return "";
        const symbol = dialog.elementOf(letters[1].charAt(0).toUpperCase() + letters[1].slice(1).toLowerCase());
        return dialog.elements.some(entry => entry.symbol === symbol) ? symbol : "";
    }
    function matches(entry) {
        const text = dialog.search.trim().toLowerCase();
        if (text === "")
            return true;
        const typedElement = dialog.typedElementOf(text);
        return entry.symbol.toLowerCase().startsWith(text.replace(/^\d+/, "")) || entry.name.toLowerCase().startsWith(text) || (typedElement !== "" && entry.symbol === typedElement && /^\d/.test(text));
    }
    readonly property var matching: dialog.elements.filter(entry => dialog.matches(entry) && dialog.typed[entry.symbol])
    readonly property var chosenEntry: dialog.elements.find(entry => entry.symbol === dialog.element) ?? null
    // The room the window leaves the content.
    readonly property real roomWidth: Math.min(parent ? Math.max(parent.width * 0.95, parent.width - 2 * em) : 1200, em * 90) - leftPadding - rightPadding
    readonly property real roomHeight: (parent ? parent.height * 0.95 : 800) - topPadding - bottomPadding - implicitHeaderHeight - implicitFooterHeight
    // The smallest tile that holds its symbol between its two small numbers, with a margin around each.
    function tileFor(margin) {
        void smallSymbolMetrics.height; // a measurement is not taken again by itself when the font is set
        return Math.ceil(Math.max(dialog.widestText(dialog.elements.map(entry => entry.symbol), smallSymbolMetrics) + 2 * margin, smallSymbolMetrics.tightBoundingRect("H").height + 2 * digitHeight + 4 * margin));
    }
    function besideWidth(tile, spacing) {
        return 18 * tile + 17 * spacing + em + isotopeArea.width;
    }
    // The tiles stand closer, with smaller margins, where the isotopes would not fit beside them otherwise.
    readonly property bool compact: besideWidth(tileFor(gap), gap) > roomWidth
    readonly property real tileMargin: compact ? Math.round(em * 0.2) : gap
    readonly property real tileSpacing: compact ? Math.round(em * 0.15) : gap
    readonly property real smallestTile: tileFor(tileMargin)
    // The isotopes stand beside the periodic table where its tiles keep that size, else under it. What the window
    // still cannot hold is scrolled.
    readonly property bool beside: besideWidth(smallestTile, tileSpacing) <= roomWidth
    // The tiles fit the window: 18 across, at most 2.75 em each.
    readonly property real tile: Math.max(smallestTile, Math.floor(Math.min(em * 2.75, (roomWidth - (beside ? em + isotopeArea.width : 0) - 17 * tileSpacing) / 18)))
    readonly property real tableWidth: 18 * tile + 17 * tileSpacing
    readonly property real tableHeight: 9 * tile + 8 * tileSpacing + gap * 2
    // The tile last under the pointer. One tooltip serves them all, so two are never open at once.
    property var hoveredTile: null
    function openFor(row, type) {
        siteRow = row;
        openedType = type;
        chosenKey = rowKeyOf(type);
        element = elementOf(type);
        search = "";
        searchField.text = "";
        open();
        area.show(dialog.chosenEntry);
        searchField.forceActiveFocus();
    }
    function choose(symbol) {
        if (!dialog.typed[symbol])
            return;
        if (symbol !== dialog.element) {
            dialog.element = symbol;
            dialog.chosenKey = isotopeModel.count > 0 ? isotopeModel.get(0).key : symbol;
        }
    }
    // The rows of the chosen element: the types every linked experiment computes with (StructureViewModel.isotopes),
    // the isotopes with their abundances and the numbers of the one table shown, an ion without numbers.
    ListModel {
        id: isotopeModel
    }
    // Whose numbers the table shows: a neutron source's name, "structure" for the structure's own lengths, or none.
    property string valuesSource: ""
    // The table's rows for an element, as shown; `source` names whose length a row has, empty without one.
    function rowsOf(symbol) {
        if (dialog.structure === null)
            return [];
        const abundances = ApplicationInfo.isotopeAbundances(symbol);
        return dialog.structure.isotopes(symbol).map(row => {
            const abundance = abundances.find(entry => entry.massNumber === row.massNumber)?.percent;
            return {
                "key": row.key,
                "abundance": abundance === undefined ? "" : dialog.shown(abundance),
                "length": dialog.lengthText(row.bReal, row.bImag),
                "incoherent": dialog.shown(row.incoherent),
                "absorption": dialog.shown(row.absorption),
                "source": isFinite(row.bReal) ? row.source : "",
                "papers": row.papers.join("; ")
            };
        });
    }
    function fillIsotopes() {
        isotopeModel.clear();
        dialog.valuesSource = "";
        if (dialog.structure === null || dialog.element === "")
            return;
        for (const row of dialog.rowsOf(dialog.element)) {
            isotopeModel.append({
                "key": row.key,
                "abundance": row.abundance,
                "length": row.length,
                "incoherent": row.incoherent,
                "absorption": row.absorption,
                "papers": row.papers
            });
            if (row.source !== "")
                dialog.valuesSource = row.source;
        }
        // A type of this element that no row shows, such as 13C with X-rays, stays the choice.
        if (dialog.elementOf(dialog.chosenKey) !== dialog.element && isotopeModel.count > 0)
            dialog.chosenKey = isotopeModel.get(0).key;
    }
    function rowOf(key) {
        for (let i = 0; i < isotopeModel.count; ++i)
            if (isotopeModel.get(i).key === key)
                return i;
        return -1;
    }
    // The row a typed key names, whatever its case (57fe is 57Fe) or spelling (2H is D).
    function rowOfTyped(text) {
        const wanted = dialog.rowKeyOf(text.trim()).toLowerCase();
        for (let i = 0; i < isotopeModel.count; ++i)
            if (isotopeModel.get(i).key.toLowerCase() === wanted)
                return i;
        return -1;
    }
    // A number with three significant digits; none for a value the table shown does not have.
    function shown(x) {
        return !isFinite(x) ? "" : x === 0 ? "0" : String(Number(Number(x).toPrecision(3)));
    }
    // A length with the decimals its table gives, two at least.
    function lengthPart(x) {
        const digits = String(Number(x.toFixed(6))).split(".")[1] ?? "";
        return x.toFixed(Math.max(2, digits.length));
    }
    // A scattering length, complex for an absorber.
    function lengthText(real, imag) {
        if (!isFinite(real))
            return "";
        return isFinite(imag) && imag !== 0 ? `${lengthPart(real)} ${imag < 0 ? "−" : "+"} ${lengthPart(Math.abs(imag))}i` : lengthPart(real);
    }
    // What each isotope column can show over every element, so a column fits its content and the dialog keeps its size
    // when another element is chosen.
    readonly property var columnTexts: {
        const texts = {
            "key": [],
            "abundance": [],
            "length": [],
            "incoherent": [],
            "absorption": []
        };
        for (const entry of dialog.elements) {
            if (!dialog.typed[entry.symbol])
                continue;
            for (const row of dialog.rowsOf(entry.symbol))
                for (const role of Object.keys(texts))
                    texts[role].push(row[role]);
        }
        return texts;
    }
    function widestText(texts, metrics) {
        void metrics.height; // as in tileFor
        return Math.ceil(texts.reduce((width, text) => Math.max(width, metrics.advanceWidth(text)), 0));
    }
    // Here, as the table's header is made on its own and the widths cannot read it.
    readonly property var columnTitles: ({
            "key": qsTr("Isotope"),
            "abundance": qsTr("Abundance %"),
            "length": qsTr("b_c (fm)"),
            "incoherent": qsTr("σ_inc (barn)"),
            "absorption": qsTr("σ_abs (barn)")
        })
    // A column as wide as its widest text or its title, with a cell's margins.
    function columnWidth(role) {
        return Math.max(dialog.widestText(dialog.columnTexts[role], cellMetrics), dialog.widestText([dialog.columnTitles[role]], titleMetrics)) + 2 * AppSizes.tableCellMargin;
    }
    FontMetrics {
        id: cellMetrics
        font.family: EaStyle.Fonts.fontFamily
        font.pixelSize: EaStyle.Sizes.fontPixelSize
        font.bold: true
    }
    FontMetrics {
        id: titleMetrics
        font.family: EaStyle.Fonts.fontFamily
        font.pixelSize: EaStyle.Sizes.textMinorPixelSize
    }
    FontMetrics {
        id: nameMetrics
        font: elementName.font
    }
    // A tile's small numbers, placed by their ink: the atomic number's digits as far under the tile's top as the
    // count's baseline is over its bottom.
    FontMetrics {
        id: digitMetrics
        font.family: EaStyle.Fonts.fontFamily
        font.pixelSize: Math.round(EaStyle.Sizes.textMinorPixelSize * 0.75)
    }
    FontMetrics {
        id: smallSymbolMetrics
        font.family: EaStyle.Fonts.fontFamily
        font.pixelSize: EaStyle.Sizes.textMinorPixelSize
        font.bold: true
    }
    readonly property real digitHeight: digitMetrics.height > 0 ? -digitMetrics.tightBoundingRect("0").y : 0 // read with the height, as in tileFor
    onElementChanged: fillIsotopes()
    onStructureChanged: fillIsotopes()
    // The type a typed text is in full, whatever its case and whatever element the table shows: a row's ("ce" is Ce,
    // "fe3+" Fe3+), else an isotope no table lists but the structure computes with, such as 13C with X-rays.
    function typeOfTyped(text) {
        const symbol = dialog.typedElementOf(text);
        if (symbol === "")
            return "";
        const wanted = dialog.rowKeyOf(text).toLowerCase();
        const row = dialog.rowsOf(symbol).find(entry => entry.key.toLowerCase() === wanted);
        if (row)
            return row.key;
        const isotope = /^(\d+)[a-z]+$/i.exec(text);
        const key = isotope ? isotope[1] + symbol : "";
        return key !== "" && key.toLowerCase() === wanted && dialog.structure !== null ? dialog.structure.typedAtomType(key, []) : "";
    }
    // Enter takes the typed type, else the element whose symbol the text is, else the one element the text leaves. A
    // mass number asks for that isotope: the natural mixture never stands in for a missing one.
    function takeTyped() {
        const text = dialog.search.trim();
        const key = dialog.typeOfTyped(text);
        const named = dialog.elements.find(entry => entry.symbol.toLowerCase() === text.toLowerCase() && dialog.typed[entry.symbol]);
        if (key !== "") {
            dialog.choose(dialog.elementOf(key));
            dialog.chosenKey = key;
        } else if (/^\d/.test(text)) {
            return;
        } else if (named || dialog.matching.length === 1) {
            dialog.choose((named ?? dialog.matching[0]).symbol);
        } else {
            return;
        }
        dialog.accept();
    }
    onAccepted: {
        if (dialog.chosenKey !== "")
            dialog.chosen(dialog.siteRow, dialog.chosenKey === dialog.rowKeyOf(dialog.openedType) ? dialog.openedType : dialog.chosenKey);
    }
    // The periodic table and the isotope panel, as wide and as high as they are where the window has the room.
    contentWidth: area.fittedWidth
    contentHeight: area.fittedHeight
    leftPadding: em
    rightPadding: em
    implicitWidth: contentWidth + leftPadding + rightPadding

    DialogScrollArea {
        id: area
        objectName: "atomType.area"
        anchors.fill: parent
        contentWidth: dialog.beside ? isotopeArea.x + isotopeArea.width : Math.max(dialog.tableWidth, isotopeArea.width)
        contentHeight: dialog.beside ? tableArea.y + tableArea.height : isotopeArea.y + isotopeArea.height
        roomWidth: dialog.roomWidth
        roomHeight: dialog.roomHeight
        // Scrolled so an element's tile is in view.
        function show(entry) {
            const left = entry ? (entry.column - 1) * (dialog.tile + dialog.tileSpacing) : 0;
            contentX = Math.max(0, Math.min(left - (width - dialog.tile) / 2, contentWidth - width));
            contentY = 0;
        }

        EaElements.TextField {
            id: searchField
            objectName: "atomType.search"
            // In view however far the table is scrolled sideways.
            x: area.contentX
            width: Math.min(dialog.tableWidth, area.width)
            height: EaStyle.Sizes.comboBoxHeight
            placeholderText: qsTr("Search")
            onTextChanged: dialog.search = text
            onAccepted: dialog.takeTyped()
        }
        // The chosen element, as its tile and its name, over the isotope table.
        Row {
            id: chosenRow
            x: isotopeArea.x
            y: dialog.beside ? (searchField.height - height) / 2 : tableArea.y + tableArea.height + dialog.em
            spacing: dialog.em * 0.5
            Rectangle {
                width: EaStyle.Sizes.comboBoxHeight
                height: width
                radius: dialog.gap
                color: EaStyle.Colors.themeAccent
                visible: dialog.element !== ""
                EaElements.Label {
                    anchors.centerIn: parent
                    color: EaStyle.Colors.textOnAccent
                    font.bold: true
                    text: dialog.element
                }
            }
            EaElements.Label {
                id: elementName
                objectName: "atomType.elementName"
                anchors.verticalCenter: parent.verticalCenter
                font.pixelSize: dialog.em * 1.2
                text: dialog.chosenEntry ? dialog.chosenEntry.name : ""
            }
        }
        // Whose numbers the b_c and cross-section columns hold, at the heading's right: nothing is written under the
        // table (ADR-0151 §3).
        EaElements.Label {
            id: valuesLabel
            objectName: "atomType.valuesSource"
            x: isotopeArea.x + isotopeArea.width - width
            anchors.verticalCenter: chosenRow.verticalCenter
            visible: dialog.valuesSource !== ""
            color: EaStyle.Colors.textSecondary
            font.pixelSize: EaStyle.Sizes.textMinorPixelSize
            text: dialog.valuesSource === "structure" ? qsTr("Values: this structure's own scattering lengths") : qsTr("Values: %1").arg(dialog.valuesSource)
        }
        Item {
            id: tableArea
            y: searchField.height + dialog.em
            width: dialog.tableWidth
            height: dialog.tableHeight
            Repeater {
                model: dialog.elements
                delegate: Rectangle {
                    id: tileItem
                    required property var modelData
                    readonly property bool held: dialog.typed[modelData.symbol] === true
                    readonly property bool chosen: modelData.symbol === dialog.element
                    readonly property bool dimmed: !dialog.matches(modelData)
                    readonly property bool hovered: tileMouse.containsMouse && dialog.hoveredTile === tileItem
                    readonly property string toolTipText: held ? modelData.name : qsTr("%1: not in the scattering table").arg(modelData.name)
                    objectName: `atomType.tile.${modelData.symbol}`
                    x: (modelData.column - 1) * (dialog.tile + dialog.tileSpacing)
                    y: (modelData.row - 1) * (dialog.tile + dialog.tileSpacing) + (modelData.row > 7 ? dialog.gap * 2 : 0)
                    width: dialog.tile
                    height: dialog.tile
                    radius: dialog.gap
                    color: chosen ? EaStyle.Colors.themeAccent : held ? EaStyle.Colors.themeBackgroundHovered2 : "transparent"
                    border.width: EaStyle.Sizes.borderThickness
                    border.color: chosen ? EaStyle.Colors.themeAccent : hovered && held ? EaStyle.Colors.themeAccent : EaStyle.Colors.appBorder
                    opacity: dimmed ? 0.3 : 1
                    EaElements.Label {
                        anchors.centerIn: parent
                        font.bold: true
                        font.pixelSize: dialog.tile >= dialog.em * 2.4 ? dialog.em : EaStyle.Sizes.textMinorPixelSize
                        color: tileItem.chosen ? EaStyle.Colors.textOnAccent : tileItem.held ? EaStyle.Colors.textPrimary : EaStyle.Colors.textDisabled
                        text: tileItem.modelData.symbol
                    }
                    EaElements.Label {
                        objectName: `atomType.number.${tileItem.modelData.symbol}`
                        x: dialog.tileMargin
                        y: dialog.tileMargin + dialog.digitHeight - baselineOffset
                        font: digitMetrics.font
                        color: tileItem.chosen ? EaStyle.Colors.textOnAccent : EaStyle.Colors.textDisabled
                        text: tileItem.modelData.z
                    }
                    EaElements.Label {
                        readonly property int count: tileItem.held && dialog.structure ? dialog.structure.isotopes(tileItem.modelData.symbol).length : 0
                        objectName: `atomType.count.${tileItem.modelData.symbol}`
                        anchors.right: parent.right
                        anchors.rightMargin: dialog.tileMargin
                        y: tileItem.height - dialog.tileMargin - baselineOffset
                        font: digitMetrics.font
                        color: tileItem.chosen ? EaStyle.Colors.textOnAccent : EaStyle.Colors.textDisabled
                        text: count > 1 ? count : ""
                    }
                    MouseArea {
                        id: tileMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: tileItem.held ? Qt.PointingHandCursor : Qt.ArrowCursor
                        onContainsMouseChanged: if (containsMouse)
                            dialog.hoveredTile = tileItem
                        onClicked: dialog.choose(tileItem.modelData.symbol)
                        onDoubleClicked: {
                            dialog.choose(tileItem.modelData.symbol);
                            dialog.accept();
                        }
                    }
                }
            }
        }
        EaElements.ToolTip {
            parent: dialog.hoveredTile ?? tableArea
            requested: dialog.hoveredTile !== null && dialog.hoveredTile.hovered
            text: dialog.hoveredTile ? dialog.hoveredTile.toolTipText : ""
        }
        // The isotopes: a numbered table whose header sits level with the first row of tiles where it stands beside them.
        Item {
            id: isotopeArea
            x: dialog.beside ? dialog.tableWidth + dialog.em : 0
            y: dialog.beside ? tableArea.y : chosenRow.y + chosenRow.height + dialog.em * 0.5
            readonly property real keyWidth: dialog.columnWidth("key")
            readonly property real abundanceWidth: dialog.columnWidth("abundance")
            readonly property real lengthWidth: dialog.columnWidth("length")
            readonly property real incoherentWidth: dialog.columnWidth("incoherent")
            readonly property real absorptionWidth: dialog.columnWidth("absorption")
            readonly property real tableWidth: isotopeTable.numberColumnWidthFor(99) + keyWidth + abundanceWidth + lengthWidth + incoherentWidth + absorptionWidth + 5 * EaStyle.Sizes.tableColumnSpacing + 2 * isotopeTable.rowPadding + 2 * EaStyle.Sizes.borderThickness
            // The line over the table: the chosen tile, the longest element name and whose values these are.
            readonly property real headingWidth: EaStyle.Sizes.comboBoxHeight + chosenRow.spacing + dialog.widestText(dialog.elements.filter(entry => dialog.typed[entry.symbol]).map(entry => entry.name), nameMetrics) + dialog.em + (valuesLabel.visible ? valuesLabel.implicitWidth : 0)
            width: Math.max(tableWidth, headingWidth)
            height: Math.min(dialog.tableHeight, isotopeTable.contentHeight)
            DataTable {
                id: isotopeTable
                objectName: "atomType.isotopes"
                anchors.fill: parent
                clickMarksRow: true
                defaultInfoText: ""
                sourceModel: isotopeModel
                currentIndex: dialog.rowOf(dialog.chosenKey)
                onCurrentIndexChanged: {
                    if (currentIndex >= 0 && currentIndex < isotopeModel.count)
                        dialog.chosenKey = isotopeModel.get(currentIndex).key;
                }
                columns: [numberColumnWidthFor(99), isotopeArea.keyWidth + isotopeArea.width - isotopeArea.tableWidth, isotopeArea.abundanceWidth, isotopeArea.lengthWidth, isotopeArea.incoherentWidth, isotopeArea.absorptionWidth]
                header: EaComponents.ListViewHeader {
                    EaComponents.ListViewLabel {
                        horizontalAlignment: Text.AlignHCenter
                    }
                    EaComponents.ListViewLabel {
                        horizontalAlignment: Text.AlignLeft
                        text: dialog.columnTitles.key
                    }
                    EaComponents.ListViewLabel {
                        horizontalAlignment: Text.AlignRight
                        text: dialog.columnTitles.abundance
                    }
                    EaComponents.ListViewLabel {
                        horizontalAlignment: Text.AlignRight
                        text: dialog.columnTitles.length
                    }
                    EaComponents.ListViewLabel {
                        horizontalAlignment: Text.AlignRight
                        text: dialog.columnTitles.incoherent
                    }
                    EaComponents.ListViewLabel {
                        horizontalAlignment: Text.AlignRight
                        text: dialog.columnTitles.absorption
                    }
                }
                delegate: TableRow {
                    id: isotopeRow
                    required property string key
                    required property string abundance
                    required property string length
                    required property string incoherent
                    required property string absorption
                    required property string papers
                    readonly property bool typedRow: dialog.search.trim() !== "" && dialog.rowOfTyped(dialog.search) === isotopeRow.index
                    objectName: `atomType.isotope.${key}`
                    EaComponents.ListViewLabel {
                        horizontalAlignment: Text.AlignHCenter
                        marksCurrentRow: true
                        text: isotopeRow.index + 1
                    }
                    CellLabel {
                        horizontalAlignment: Text.AlignLeft
                        font.bold: isotopeRow.typedRow
                        color: isotopeRow.typedRow ? EaStyle.Colors.themeAccent : EaStyle.Colors.textPrimary
                        text: isotopeRow.key
                    }
                    CellLabel {
                        horizontalAlignment: Text.AlignRight
                        text: isotopeRow.abundance
                    }
                    CellLabel {
                        objectName: `atomType.length.${isotopeRow.key}`
                        horizontalAlignment: Text.AlignRight
                        text: isotopeRow.length
                        // Where the row's numbers are not all the heading's: whose they are.
                        ToolTip.text: isotopeRow.papers === "" ? "" : qsTr("From %1").arg(isotopeRow.papers)
                    }
                    CellLabel {
                        horizontalAlignment: Text.AlignRight
                        text: isotopeRow.incoherent
                    }
                    CellLabel {
                        horizontalAlignment: Text.AlignRight
                        text: isotopeRow.absorption
                    }
                    // Over the row, not one of its cells: among them it would stop the row laying them out.
                    MouseArea {
                        parent: isotopeRow
                        anchors.fill: parent
                        z: 101
                        onClicked: dialog.chosenKey = isotopeRow.key
                        onDoubleClicked: {
                            dialog.chosenKey = isotopeRow.key;
                            dialog.accept();
                        }
                    }
                }
            }
        }
    }
}
