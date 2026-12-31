// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements
import EasyApplication.Gui.Components as EaComponents
import edi.app

// The atom type picker (edi ADR-0151; the owner's design in edi #490): a search field over the periodic table at the
// left, its tiles tinted by element family, and at the right the chosen element with its isotopes as the linked neutron
// experiments' table holds them, with each isotope's natural abundance (IUPAC) and the table's scattering values. A tile
// is dimmed while the typed text matches neither its symbol nor its name, and disabled when the table has no value for
// the element. A typed isotope highlights its row. A click on a row, or Enter after a typed symbol or isotope, sets the
// site's type.
AppDialog {
    id: dialog
    objectName: "atomType.dialog"
    property StructureViewModel structure: null
    // The site whose type is chosen, wherever its row moves (RowTableModel.keptRow). Undo makes the rows anew: the site is
    // then the one with its label. The dialog closes when the site is gone or another structure is shown.
    property var site: null
    property string siteLabel: ""
    function leaveSite() {
        site = null;
        close();
    }
    function followSite() {
        const sites = structure?.atomSites ?? null;
        if (site === null || sites === null)
            return;
        if (!site.valid)
            for (let row = 0; row < sites.count; ++row)
                if (sites.text(row, "label") === siteLabel)
                    site = sites.keptRow(row);
        if (site.valid)
            siteLabel = sites.text(site.row, "label");
        else
            leaveSite();
    }
    Connections {
        target: dialog.structure?.atomSites ?? null
        function onRowsRemoved() {
            Qt.callLater(dialog.followSite);
        }
        function onDataChanged() {
            Qt.callLater(dialog.followSite);
        }
    }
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
    standardButtons: Dialog.Cancel
    readonly property real em: EaStyle.Sizes.fontPixelSize
    readonly property real gap: Math.round(em * 0.2)
    // The element families and their colours, chosen so that neighbours in the table stay apart for a colour-blind reader.
    readonly property var families: [
        {
            "key": "alkali",
            "colour": "#DB7A12",
            "title": qsTr("Alkali metals")
        },
        {
            "key": "alkaline",
            "colour": "#D6AE07",
            "title": qsTr("Alkaline earth metals")
        },
        {
            "key": "transition",
            "colour": "#618EC8",
            "title": qsTr("Transition metals")
        },
        {
            "key": "post",
            "colour": "#2E8F8A",
            "title": qsTr("Post-transition metals")
        },
        {
            "key": "metalloid",
            "colour": "#ADBB92",
            "title": qsTr("Metalloids")
        },
        {
            "key": "nonmetal",
            "colour": "#3F7F4F",
            "title": qsTr("Nonmetals")
        },
        {
            "key": "halogen",
            "colour": "#8ACCEB",
            "title": qsTr("Halogens")
        },
        {
            "key": "noble",
            "colour": "#9B82E9",
            "title": qsTr("Noble gases")
        },
        {
            "key": "lanthanide",
            "colour": "#C877B7",
            "title": qsTr("Lanthanides")
        },
        {
            "key": "actinide",
            "colour": "#8B5A2B",
            "title": qsTr("Actinides")
        }
    ]
    readonly property var familyColours: {
        const colours = {};
        for (const family of families)
            colours[family.key] = family.colour;
        return colours;
    }
    // A tile's background: 30 % of its family's colour over the theme's tile colour.
    function tinted(colour) {
        return Qt.tint(EaStyle.Colors.themeBackgroundHovered2, Qt.alpha(colour, 0.3));
    }
    readonly property var elements: ApplicationInfo.periodicTable()
    // The elements the structure's tables hold a type for, by symbol, so a tile without one is disabled.
    readonly property var typed: {
        const held = {};
        const types = structure ? structure.atomTypes : [];
        for (const type of types)
            held[dialog.elementOf(type)] = true;
        return held;
    }
    // An isotope as printed: its mass number raised (superscript digits, which every label draws).
    function raised(key) {
        return key.replace(/^\d+/, digits => digits.split("").map(digit => "⁰¹²³⁴⁵⁶⁷⁸⁹"[digit]).join(""));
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
        return 18 * tile + 17 * spacing + em + isotopeArea.fullWidth;
    }
    // The tiles stand closer where the isotopes would not fit beside them otherwise.
    readonly property bool compact: besideWidth(tileFor(gap), gap) > roomWidth
    readonly property real tileMargin: gap
    readonly property real tileSpacing: compact ? Math.round(em * 0.15) : gap
    // The tiles fit the window: 18 across, at most 2.75 em wide each. Where the window is narrow a tile gets narrower
    // than high, down to its symbol or its two numbers.
    readonly property real smallestTileWidth: Math.ceil(Math.max(dialog.widestText(dialog.elements.map(entry => entry.symbol), smallSymbolMetrics), dialog.widestText(["118", "50+10"], digitMetrics) + 1) + 2 * tileMargin)
    readonly property real tileWidth: Math.max(smallestTileWidth, Math.floor(Math.min(em * 2.75, (roomWidth - em - isotopeArea.fullWidth - 17 * tileSpacing) / 18)))
    // A row of tiles is as high as a row of the isotope table, so the two stay level.
    readonly property real tile: EaStyle.Sizes.tableRowHeight - tileSpacing
    readonly property real tableWidth: 18 * tileWidth + 17 * tileSpacing
    readonly property real tableHeight: 9 * tile + 8 * tileSpacing + gap * 2
    // The tile last under the pointer. One tooltip serves them all, so two are never open at once.
    property var hoveredTile: null
    function openFor(row, type) {
        site = structure?.atomSites.keptRow(row) ?? null;
        siteLabel = structure?.atomSites.text(row, "label") ?? "";
        openedType = type;
        chosenKey = rowKeyOf(type);
        element = elementOf(type);
        isotopeTable.positionViewAtBeginning();
        search = "";
        searchField.text = "";
        open();
        if (dialog.chosenIndex >= 0)
            isotopeTable.positionViewAtIndex(dialog.chosenIndex, ListView.Contain);
        area.show(dialog.chosenEntry);
        searchField.forceActiveFocus();
    }
    function choose(symbol) {
        if (!dialog.typed[symbol])
            return;
        if (symbol !== dialog.element) {
            dialog.element = symbol;
            dialog.chosenKey = isotopeModel.count > 0 ? isotopeModel.get(0).key : symbol;
            isotopeTable.positionViewAtBeginning();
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
                "abundance": abundance === undefined ? "—" : String(abundance),
                "length": dialog.lengthText(row.bReal, row.bImag),
                "incoherent": dialog.shown(row.incoherent),
                "absorption": dialog.shown(row.absorption),
                "source": isFinite(row.bReal) ? row.source : "",
                "papers": row.papers.join("; ")
            };
        });
    }
    // The rows change in place, and only the difference in their number is added or removed, so the table never empties
    // while another element is chosen.
    function fillIsotopes() {
        const rows = dialog.element === "" ? [] : dialog.rowsOf(dialog.element);
        const source = rows.reduce((last, row) => row.source !== "" ? row.source : last, "");
        for (const row of rows)
            delete row.source;
        const shared = Math.min(rows.length, isotopeModel.count);
        for (let i = 0; i < shared; ++i)
            isotopeModel.set(i, rows[i]);
        if (rows.length > shared)
            isotopeModel.append(rows.slice(shared));
        else if (isotopeModel.count > shared)
            isotopeModel.remove(shared, isotopeModel.count - shared);
        dialog.valuesSource = source;
        // A type of this element that no row shows, such as 13C with X-rays, stays the choice.
        if (dialog.elementOf(dialog.chosenKey) !== dialog.element && isotopeModel.count > 0)
            dialog.chosenKey = isotopeModel.get(0).key;
        dialog.markChosen();
    }
    // The publication of a neutron table in full; empty for a table it does not know.
    function publicationOf(source: string): string {
        return source === "rauch2003ext" ? qsTr("H. Rauch & W. Waschkowski, Neutron Scattering Lengths, ILL Neutron Data Booklet, 2nd ed. (2003), with newer measurements for nine elements") : source === "sears1992" ? qsTr("V. F. Sears, Neutron scattering lengths and cross sections, Neutron News 3(3), 26–37 (1992)") : "";
    }
    // Which table the values come from and where it is changed: the help of the b_c column's title (ADR-0151 §3).
    readonly property string valuesHelp: {
        if (valuesSource === "")
            return "";
        if (valuesSource === "structure")
            return qsTr("This structure's own scattering lengths") + "\n" + qsTr("Change them in Structure, Extra, Scattering lengths");
        const publication = publicationOf(valuesSource);
        const name = Session.optionLabel("scattering_source.neutron_scattering_length", valuesSource);
        return (publication === "" ? name : publication) + "\n" + qsTr("Change it in Experiment, Extra, Scattering source");
    }
    // The chosen type's row, set with the rows.
    property int chosenIndex: -1
    function markChosen() {
        dialog.chosenIndex = dialog.rowOf(dialog.chosenKey);
    }
    onChosenKeyChanged: markChosen()
    function rowOf(key) {
        for (let i = 0; i < isotopeModel.count; ++i)
            if (isotopeModel.get(i).key === key)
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
    // A scattering length, complex for an absorber; an imaginary part that rounds to 0.00 is left out.
    function lengthText(real, imag) {
        if (!isFinite(real))
            return "";
        return isFinite(imag) && Math.abs(imag) >= 0.005 ? `${lengthPart(real)} ${imag < 0 ? "−" : "+"} ${lengthPart(Math.abs(imag))}i` : lengthPart(real);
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
            "abundance": qsTr("Abundance, %"),
            "length": "b<sub>c</sub>, fm",
            "incoherent": "σ<sub>inc</sub>, barn",
            "absorption": "σ<sub>abs</sub>, barn"
        })
    // A column as wide as its widest text or its title, with a cell's margins.
    function columnWidth(role) {
        const title = dialog.widestText([dialog.columnTitles[role].replace(/<.?sub>/g, "")], titleMetrics);
        const content = role === "key" ? dialog.widestText(dialog.columnTexts.key.filter(key => !/^\d/.test(key)), cellMetrics) + naturalLine.implicitWidth : dialog.widestText(dialog.columnTexts[role], cellMetrics);
        return Math.max(content, title) + 2 * AppSizes.tableCellMargin;
    }
    // What the icon and the word natural add to an element's symbol: the widest name of the isotope column.
    IconLine {
        id: naturalLine
        opacity: 0
        segments: dialog.nameSegments("", false, true)
    }
    // An isotope's name: the element's icon, the name with its mass number raised, and natural for the mixture. Always
    // three pieces, so a row given to another isotope keeps them.
    function nameSegments(key, typed, natural) {
        return [
            {
                "icon": "ed:atom-sites",
                "color": AppColors.element(dialog.element)
            },
            {
                "text": dialog.raised(key),
                "bold": typed,
                "color": typed ? EaStyle.Colors.themeAccent : EaStyle.Colors.textPrimary
            },
            {
                "text": natural ? qsTr("natural") : "",
                "color": EaStyle.Colors.themeForegroundMinor
            }
        ];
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
        font.pixelSize: EaStyle.Sizes.fontPixelSize * 0.6
    }
    FontMetrics {
        id: smallSymbolMetrics
        font.family: EaStyle.Fonts.fontFamily
        font.pixelSize: EaStyle.Sizes.textMinorPixelSize
        font.bold: true
    }
    readonly property real digitHeight: digitMetrics.height > 0 ? -digitMetrics.tightBoundingRect("0").y : 0 // read with the height, as in tileFor
    onElementChanged: fillIsotopes()
    onStructureChanged: {
        leaveSite();
        fillIsotopes();
    }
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
        if (dialog.chosenKey !== "" && dialog.site?.valid)
            dialog.chosen(dialog.site.row, dialog.chosenKey === dialog.rowKeyOf(dialog.openedType) ? dialog.openedType : dialog.chosenKey);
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
        contentWidth: isotopeArea.x + isotopeArea.width
        contentHeight: tableArea.y + tableArea.height
        roomWidth: dialog.roomWidth
        roomHeight: dialog.roomHeight
        // Scrolled so an element's tile is in view.
        function show(entry) {
            const left = entry ? (entry.column - 1) * (dialog.tileWidth + dialog.tileSpacing) : 0;
            contentX = Math.max(0, Math.min(left - (width - dialog.tileWidth) / 2, contentWidth - width));
            contentY = 0;
        }

        SearchField {
            id: searchField
            objectName: "atomType.search"
            // In view however far the table is scrolled sideways.
            x: area.contentX
            width: Math.min(dialog.tableWidth, area.width)
            height: EaStyle.Sizes.comboBoxHeight
            horizontalAlignment: TextInput.AlignLeft
            placeholderText: qsTr("Search an element or isotope: Gd, 157Gd, gadolinium")
            onTextChanged: dialog.search = text
            onAccepted: dialog.takeTyped()
        }
        // The chosen element, as its tile and its name, over the isotope table.
        Row {
            id: chosenRow
            x: isotopeArea.x
            y: (searchField.height - height) / 2
            spacing: dialog.em * 0.5
            Rectangle {
                width: EaStyle.Sizes.comboBoxHeight
                height: width
                radius: dialog.gap
                color: EaStyle.Colors.themeAccent
                visible: dialog.element !== ""
                EaElements.Label {
                    x: 3
                    y: 1
                    font: digitMetrics.font
                    color: EaStyle.Colors.textOnAccent
                    text: dialog.chosenEntry ? dialog.chosenEntry.z : ""
                }
                EaElements.Label {
                    anchors.centerIn: parent
                    anchors.verticalCenterOffset: parent.height * 0.08
                    color: EaStyle.Colors.textOnAccent
                    font.pixelSize: dialog.em * 1.1
                    font.bold: true
                    text: dialog.element
                }
            }
            EaElements.Label {
                id: elementName
                objectName: "atomType.elementName"
                anchors.verticalCenter: parent.verticalCenter
                font.pixelSize: dialog.em * 1.2
                font.bold: true
                text: dialog.chosenEntry ? dialog.chosenEntry.name.toLowerCase() : ""
            }
        }
        Item {
            id: tableArea
            y: searchField.height + dialog.em
            width: dialog.tableWidth
            height: dialog.tableHeight
            // Where the lanthanides and actinides sit in their periods.
            Repeater {
                model: ["57–71", "89–103"]
                EaElements.Label {
                    required property string modelData
                    required property int index
                    x: 2 * (dialog.tileWidth + dialog.tileSpacing)
                    y: (5 + index) * (dialog.tile + dialog.tileSpacing)
                    width: dialog.tileWidth
                    height: dialog.tile
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                    font.pixelSize: dialog.em * (dialog.compact ? 0.6 : 0.7)
                    color: EaStyle.Colors.themeForegroundMinor
                    text: modelData
                }
            }
            Repeater {
                model: dialog.elements
                delegate: Rectangle {
                    id: tileItem
                    required property var modelData
                    readonly property bool held: dialog.typed[modelData.symbol] === true
                    readonly property bool chosen: modelData.symbol === dialog.element
                    readonly property bool dimmed: !dialog.matches(modelData)
                    readonly property color familyColour: dialog.familyColours[modelData.family]
                    readonly property bool hovered: tileMouse.containsMouse && dialog.hoveredTile === tileItem
                    readonly property string toolTipText: held ? modelData.name : qsTr("%1: not in the scattering table").arg(modelData.name)
                    objectName: `atomType.tile.${modelData.symbol}`
                    x: (modelData.column - 1) * (dialog.tileWidth + dialog.tileSpacing)
                    y: (modelData.row - 1) * (dialog.tile + dialog.tileSpacing) + (modelData.row > 7 ? dialog.gap * 2 : 0)
                    width: dialog.tileWidth
                    height: dialog.tile
                    radius: dialog.gap
                    color: chosen ? EaStyle.Colors.themeAccent : held ? dialog.tinted(familyColour) : EaStyle.Colors.contentBackground
                    border.width: EaStyle.Sizes.borderThickness
                    border.color: chosen || hovered && held ? EaStyle.Colors.themeAccent : held ? Qt.alpha(familyColour, 0.55) : EaStyle.Colors.themeBackgroundDisabled
                    opacity: dimmed ? 0.3 : 1
                    EaElements.Label {
                        anchors.centerIn: parent
                        anchors.verticalCenterOffset: dialog.tile * 0.08
                        colourFades: false
                        font.bold: tileItem.held
                        font.pixelSize: dialog.compact ? dialog.em : dialog.em * 1.1
                        color: tileItem.chosen ? EaStyle.Colors.textOnAccent : tileItem.held ? EaStyle.Colors.textPrimary : EaStyle.Colors.textDisabled
                        text: tileItem.modelData.symbol
                    }
                    EaElements.Label {
                        objectName: `atomType.number.${tileItem.modelData.symbol}`
                        x: dialog.tileMargin
                        y: dialog.tileMargin + dialog.digitHeight - baselineOffset
                        colourFades: false
                        font: digitMetrics.font
                        color: tileItem.chosen ? EaStyle.Colors.textOnAccent : tileItem.held ? EaStyle.Colors.textReadOnly : EaStyle.Colors.textDisabled
                        text: tileItem.modelData.z
                    }
                    EaElements.Label {
                        readonly property int count: tileItem.held && dialog.structure ? dialog.structure.isotopes(tileItem.modelData.symbol).length : 0
                        objectName: `atomType.count.${tileItem.modelData.symbol}`
                        anchors.right: parent.right
                        anchors.rightMargin: dialog.tileMargin
                        y: dialog.tileMargin + dialog.digitHeight - baselineOffset
                        colourFades: false
                        font: digitMetrics.font
                        color: tileItem.chosen ? EaStyle.Colors.textOnAccent : tileItem.held ? EaStyle.Colors.textReadOnly : EaStyle.Colors.textDisabled
                        text: count > 1 ? `+${count - 1}` : ""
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
        // What the tints mean, in the empty place between Be and B over the transition metals.
        Grid {
            id: legendGrid
            readonly property real step: dialog.tileWidth + dialog.tileSpacing
            readonly property real room: 10 * step - dialog.tileSpacing - dialog.em * 0.5
            readonly property real swatch: dialog.em
            // Three to a column where the room holds three columns, else five.
            function widthOf(rows) {
                let width = -columnSpacing;
                for (let i = 0; i < dialog.families.length; i += rows)
                    width += swatch + dialog.em * 0.4 + dialog.widestText(dialog.families.slice(i, i + rows).map(item => item.title), titleMetrics) + columnSpacing;
                return width;
            }
            readonly property bool wide: widthOf(3) <= room
            rows: wide ? 3 : 5
            columns: Math.ceil(dialog.families.length / rows)
            flow: Grid.TopToBottom
            columnSpacing: dialog.em
            rowSpacing: wide ? dialog.em * 0.6 : dialog.em * 0.15
            x: Math.round(2 * step + (10 * step - dialog.tileSpacing - width) / 2)
            y: Math.round(tableArea.y + (3 * dialog.tile + 2 * dialog.tileSpacing - height) / 2)
            Repeater {
                model: dialog.families
                Item {
                    id: legendItem
                    required property var modelData
                    width: legendText.x + legendText.implicitWidth
                    height: legendText.implicitHeight
                    Rectangle {
                        width: legendGrid.swatch
                        height: width
                        radius: 2
                        anchors.verticalCenter: parent.verticalCenter
                        color: dialog.tinted(legendItem.modelData.colour)
                        border.width: EaStyle.Sizes.borderThickness
                        border.color: Qt.alpha(legendItem.modelData.colour, 0.55)
                    }
                    EaElements.Label {
                        id: legendText
                        x: legendGrid.swatch + dialog.em * 0.4
                        font.pixelSize: EaStyle.Sizes.textMinorPixelSize
                        color: EaStyle.Colors.textSecondary
                        text: legendItem.modelData.title
                    }
                }
            }
        }
        // The isotopes: a numbered table whose header and rows sit level with the rows of tiles, one height for every
        // element.
        Item {
            id: isotopeArea
            x: dialog.tableWidth + dialog.em
            y: tableArea.y
            height: dialog.tableHeight
            readonly property real keyWidth: dialog.columnWidth("key")
            readonly property real abundanceWidth: dialog.columnWidth("abundance")
            readonly property real lengthWidth: dialog.columnWidth("length")
            readonly property real incoherentWidth: dialog.columnWidth("incoherent")
            readonly property real absorptionWidth: dialog.columnWidth("absorption")
            readonly property real tableWidth: isotopeTable.numberColumnWidthFor(99) + keyWidth + abundanceWidth + lengthWidth + incoherentWidth + absorptionWidth + 5 * EaStyle.Sizes.tableColumnSpacing + 2 * isotopeTable.rowPadding + 2 * EaStyle.Sizes.borderThickness
            // The line over the table: the chosen tile, and the longest element name.
            readonly property real headingWidth: EaStyle.Sizes.comboBoxHeight + chosenRow.spacing + dialog.widestText(dialog.elements.filter(entry => dialog.typed[entry.symbol]).map(entry => entry.name), nameMetrics)
            readonly property real fullWidth: Math.max(tableWidth, headingWidth)
            // What the window leaves beside the smallest tiles, where a wider table scrolls sideways; where that would
            // not show a name with its abundance, the whole content scrolls instead.
            readonly property real leftWidth: dialog.roomWidth - x
            width: leftWidth < isotopeTable.numberColumnWidthFor(99) + keyWidth + abundanceWidth ? fullWidth : Math.min(fullWidth, leftWidth)
            readonly property bool scrolls: width < fullWidth - 0.5
            Flickable {
                anchors.fill: parent
                contentWidth: isotopeArea.fullWidth
                contentHeight: height
                interactive: isotopeArea.scrolls
                clip: isotopeArea.scrolls
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.horizontal: EaElements.ScrollBar {
                    parent: isotopeArea
                    y: isotopeArea.height + Math.round(dialog.em * 0.25)
                    width: isotopeArea.width
                    policy: isotopeArea.scrolls ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff
                }
                DataTable {
                    id: isotopeTable
                    objectName: "atomType.isotopes"
                    width: isotopeArea.fullWidth
                    height: isotopeArea.height
                    selectable: false
                    // The rows that fit under the header; more scroll.
                    maxRowCountShow: 8
                    defaultInfoText: ""
                    sourceModel: isotopeModel
                    currentRow: dialog.chosenIndex
                    // The marker goes to its row at once: the rows change in the same step.
                    onMarkerMovesChanged: if (markerMoves)
                        markerMoves = false
                    columns: [numberColumnWidthFor(99), isotopeArea.keyWidth + isotopeArea.fullWidth - isotopeArea.tableWidth, isotopeArea.abundanceWidth, isotopeArea.lengthWidth, isotopeArea.incoherentWidth, isotopeArea.absorptionWidth]
                    // The numbers and their titles stand in the middle of their columns, as drawn (keepsAlignment).
                    header: EaComponents.ListViewHeader {
                        EaComponents.ListViewLabel {
                            horizontalAlignment: Text.AlignHCenter
                        }
                        EaComponents.ListViewLabel {
                            horizontalAlignment: Text.AlignLeft
                            text: dialog.columnTitles.key
                        }
                        EaComponents.ListViewLabel {
                            readonly property bool keepsAlignment: true
                            horizontalAlignment: Text.AlignHCenter
                            textFormat: Text.RichText
                            text: dialog.columnTitles.abundance
                        }
                        EaComponents.ListViewLabel {
                            readonly property bool keepsAlignment: true
                            horizontalAlignment: Text.AlignHCenter
                            textFormat: Text.RichText
                            objectName: "atomType.header.length"
                            text: dialog.columnTitles.length
                            ToolTip.text: dialog.valuesHelp
                        }
                        EaComponents.ListViewLabel {
                            readonly property bool keepsAlignment: true
                            horizontalAlignment: Text.AlignHCenter
                            textFormat: Text.RichText
                            text: dialog.columnTitles.incoherent
                        }
                        EaComponents.ListViewLabel {
                            readonly property bool keepsAlignment: true
                            horizontalAlignment: Text.AlignHCenter
                            textFormat: Text.RichText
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
                        // The row the typed text names, whatever its case (57fe is 57Fe) or spelling (2H is D).
                        readonly property bool typedRow: dialog.rowKeyOf(dialog.search.trim()).toLowerCase() === isotopeRow.key.toLowerCase()
                        objectName: `atomType.isotope.${key}`
                        // A chosen row made again (the window resized) takes its marker back.
                        Component.onCompleted: if (index === isotopeTable.currentRow)
                            Qt.callLater(isotopeTable.refreshMarker)
                        EaComponents.ListViewLabel {
                            horizontalAlignment: Text.AlignHCenter
                            marksCurrentRow: true
                            colourFades: false
                            text: isotopeRow.index + 1
                        }
                        Item {
                            height: parent ? parent.height : 0
                            IconLine {
                                x: AppSizes.tableCellMargin
                                anchors.verticalCenter: parent.verticalCenter
                                colourFades: false
                                segments: dialog.nameSegments(isotopeRow.key, isotopeRow.typedRow, isotopeRow.key === dialog.element)
                            }
                        }
                        CellLabel {
                            readonly property bool keepsAlignment: true
                            horizontalAlignment: Text.AlignHCenter
                            text: isotopeRow.abundance
                        }
                        CellLabel {
                            readonly property bool keepsAlignment: true
                            objectName: `atomType.length.${isotopeRow.key}`
                            horizontalAlignment: Text.AlignHCenter
                            text: isotopeRow.length
                            // Where the row's numbers are not all the heading's: whose they are.
                            ToolTip.text: isotopeRow.papers === "" ? "" : qsTr("From %1").arg(isotopeRow.papers)
                        }
                        CellLabel {
                            readonly property bool keepsAlignment: true
                            horizontalAlignment: Text.AlignHCenter
                            text: isotopeRow.incoherent
                        }
                        CellLabel {
                            readonly property bool keepsAlignment: true
                            horizontalAlignment: Text.AlignHCenter
                            text: isotopeRow.absorption
                        }
                        // Over the row, not one of its cells: among them it would stop the row laying them out.
                        MouseArea {
                            parent: isotopeRow
                            anchors.fill: parent
                            z: 101
                            onClicked: {
                                dialog.chosenKey = isotopeRow.key;
                                dialog.accept();
                            }
                        }
                    }
                }
            }
        }
    }
}
