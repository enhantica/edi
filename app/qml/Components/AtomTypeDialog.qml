// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements
import EasyApplication.Gui.Components as EaComponents
import edi.app

// The atom type picker (edi ADR-0149; the owner's design in edi #490): a search field over the periodic table at the
// left, and at the right the chosen element with its isotopes as the linked neutron experiments' table holds them, with
// each isotope's natural abundance (IUPAC) and the table's scattering values. A tile is dimmed while the typed text
// matches neither its symbol nor its name, and disabled when the table has no value for the element. A typed isotope
// highlights its row, and Enter takes it. OK sets the site's type.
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
    // The tiles fit the window: 18 across, at most 2.75 em each.
    readonly property real tile: Math.floor(Math.min(em * 2.75, (Math.min(parent ? parent.width * 0.95 : 1200, em * 90) - isotopeArea.width - 3 * em - 17 * gap) / 18))
    readonly property real tableWidth: 18 * tile + 17 * gap
    readonly property real tableHeight: 9 * tile + 8 * gap + gap * 2
    function openFor(row, type) {
        siteRow = row;
        openedType = type;
        chosenKey = rowKeyOf(type);
        element = elementOf(type);
        search = "";
        searchField.text = "";
        open();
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
    function fillIsotopes() {
        isotopeModel.clear();
        dialog.valuesSource = "";
        if (dialog.structure === null || dialog.element === "")
            return;
        const abundances = ApplicationInfo.isotopeAbundances(dialog.element);
        const rows = dialog.structure.isotopes(dialog.element);
        for (const row of rows) {
            const abundance = row.massNumber > 0 ? abundances[String(row.massNumber)] : undefined;
            isotopeModel.append({
                "key": row.key,
                "abundance": abundance === undefined ? "" : dialog.shown(abundance),
                "length": dialog.lengthText(row.bReal, row.bImag),
                "incoherent": dialog.shown(row.incoherent),
                "absorption": dialog.shown(row.absorption)
            });
            if (row.source !== "" && isFinite(row.bReal))
                dialog.valuesSource = row.source;
        }
        if (dialog.rowOf(dialog.chosenKey) < 0 && isotopeModel.count > 0)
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
    // A scattering length, complex for an absorber.
    function lengthText(real, imag) {
        if (!isFinite(real))
            return "";
        return isFinite(imag) && imag !== 0 ? `${real.toFixed(2)} ${imag < 0 ? "−" : "+"} ${Math.abs(imag).toFixed(2)}i` : real.toFixed(2);
    }
    onElementChanged: fillIsotopes()
    onStructureChanged: fillIsotopes()
    // Enter takes the typed isotope, else the one element the text leaves.
    function takeTyped() {
        const text = dialog.search.trim();
        const row = dialog.rowOfTyped(text);
        if (row >= 0) {
            dialog.chosenKey = isotopeModel.get(row).key;
            dialog.accept();
            return;
        }
        // A mass number asks for that isotope of its element, whatever element the table shows: the element is
        // chosen and the row taken when its table has it; the natural mixture never stands in for a missing one.
        if (/^\d/.test(text)) {
            const typedElement = dialog.typedElementOf(text);
            if (typedElement !== "" && dialog.typed[typedElement]) {
                dialog.choose(typedElement);
                const isotope = dialog.rowOfTyped(text);
                if (isotope >= 0) {
                    dialog.chosenKey = isotopeModel.get(isotope).key;
                    dialog.accept();
                }
            }
            return;
        }
        if (dialog.matching.length === 1) {
            dialog.choose(dialog.matching[0].symbol);
            dialog.accept();
        }
    }
    onAccepted: {
        if (dialog.chosenKey !== "")
            dialog.chosen(dialog.siteRow, dialog.chosenKey === dialog.rowKeyOf(dialog.openedType) ? dialog.openedType : dialog.chosenKey);
    }
    contentWidth: tableArea.x + tableArea.width
    contentHeight: tableArea.y + tableArea.height
    leftPadding: em
    rightPadding: em
    implicitWidth: contentWidth + leftPadding + rightPadding

    EaElements.TextField {
        id: searchField
        objectName: "atomType.search"
        width: dialog.tableWidth
        height: EaStyle.Sizes.comboBoxHeight
        placeholderText: qsTr("Search")
        onTextChanged: dialog.search = text
        onAccepted: dialog.takeTyped()
    }
    // The chosen element, as its tile and its name, over the isotope table.
    Row {
        id: chosenRow
        x: isotopeArea.x
        anchors.verticalCenter: searchField.verticalCenter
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
            objectName: "atomType.elementName"
            anchors.verticalCenter: parent.verticalCenter
            font.pixelSize: dialog.em * 1.2
            text: dialog.chosenEntry ? dialog.chosenEntry.name : ""
        }
    }
    // Whose numbers the b_c and cross-section columns hold, at the heading's right: nothing is written under the
    // table (ADR-0149 §3).
    EaElements.Label {
        objectName: "atomType.valuesSource"
        x: isotopeArea.x + isotopeArea.width - width
        anchors.verticalCenter: searchField.verticalCenter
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
                objectName: `atomType.tile.${modelData.symbol}`
                x: (modelData.column - 1) * (dialog.tile + dialog.gap)
                y: (modelData.row - 1) * (dialog.tile + dialog.gap) + (modelData.row > 7 ? dialog.gap * 2 : 0)
                width: dialog.tile
                height: dialog.tile
                radius: dialog.gap
                color: chosen ? EaStyle.Colors.themeAccent : held ? EaStyle.Colors.themeBackgroundHovered2 : "transparent"
                border.width: EaStyle.Sizes.borderThickness
                border.color: chosen ? EaStyle.Colors.themeAccent : tileMouse.containsMouse && held ? EaStyle.Colors.themeAccent : EaStyle.Colors.appBorder
                opacity: dimmed ? 0.3 : 1
                EaElements.Label {
                    anchors.centerIn: parent
                    font.bold: true
                    font.pixelSize: dialog.tile >= dialog.em * 2.4 ? dialog.em : EaStyle.Sizes.textMinorPixelSize
                    color: tileItem.chosen ? EaStyle.Colors.textOnAccent : tileItem.held ? EaStyle.Colors.textPrimary : EaStyle.Colors.textDisabled
                    text: tileItem.modelData.symbol
                }
                EaElements.Label {
                    x: dialog.gap
                    y: 1
                    font.pixelSize: Math.round(EaStyle.Sizes.textMinorPixelSize * 0.75)
                    color: tileItem.chosen ? EaStyle.Colors.textOnAccent : EaStyle.Colors.textDisabled
                    text: tileItem.modelData.z
                }
                EaElements.Label {
                    readonly property int count: tileItem.held && dialog.structure ? dialog.structure.isotopes(tileItem.modelData.symbol).length : 0
                    anchors.right: parent.right
                    anchors.rightMargin: dialog.gap
                    anchors.bottom: parent.bottom
                    font.pixelSize: Math.round(EaStyle.Sizes.textMinorPixelSize * 0.75)
                    color: tileItem.chosen ? EaStyle.Colors.textOnAccent : EaStyle.Colors.textDisabled
                    text: count > 1 ? count : ""
                }
                MouseArea {
                    id: tileMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: tileItem.held ? Qt.PointingHandCursor : Qt.ArrowCursor
                    onClicked: dialog.choose(tileItem.modelData.symbol)
                    onDoubleClicked: {
                        dialog.choose(tileItem.modelData.symbol);
                        dialog.accept();
                    }
                }
                EaElements.ToolTip {
                    visible: tileMouse.containsMouse
                    text: tileItem.held ? tileItem.modelData.name : qsTr("%1: not in the scattering table").arg(tileItem.modelData.name)
                }
            }
        }
    }
    // The isotopes: a numbered table whose header sits level with the first row of tiles.
    Item {
        id: isotopeArea
        x: dialog.tableWidth + dialog.em
        y: tableArea.y
        readonly property real keyWidth: dialog.em * 5
        readonly property real valueWidth: dialog.em * 5.5
        readonly property real lengthWidth: dialog.em * 7.5
        width: isotopeTable.numberColumnWidth + keyWidth + valueWidth + lengthWidth + 2 * valueWidth + 5 * EaStyle.Sizes.tableColumnSpacing + 2 * isotopeTable.rowPadding + 2 * EaStyle.Sizes.borderThickness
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
            columns: [numberColumnWidth, isotopeArea.keyWidth, isotopeArea.valueWidth, isotopeArea.lengthWidth, isotopeArea.valueWidth, isotopeArea.valueWidth]
            header: EaComponents.ListViewHeader {
                EaComponents.ListViewLabel {
                    horizontalAlignment: Text.AlignHCenter
                }
                EaComponents.ListViewLabel {
                    horizontalAlignment: Text.AlignLeft
                    text: qsTr("Isotope")
                }
                EaComponents.ListViewLabel {
                    horizontalAlignment: Text.AlignRight
                    text: qsTr("Abundance %")
                }
                EaComponents.ListViewLabel {
                    horizontalAlignment: Text.AlignRight
                    text: qsTr("b_c (fm)")
                }
                EaComponents.ListViewLabel {
                    horizontalAlignment: Text.AlignRight
                    text: qsTr("σ_inc (barn)")
                }
                EaComponents.ListViewLabel {
                    horizontalAlignment: Text.AlignRight
                    text: qsTr("σ_abs (barn)")
                }
            }
            delegate: TableRow {
                id: isotopeRow
                required property string key
                required property string abundance
                required property string length
                required property string incoherent
                required property string absorption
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
                    horizontalAlignment: Text.AlignRight
                    text: isotopeRow.length
                }
                CellLabel {
                    horizontalAlignment: Text.AlignRight
                    text: isotopeRow.incoherent
                }
                CellLabel {
                    horizontalAlignment: Text.AlignRight
                    text: isotopeRow.absorption
                }
                MouseArea {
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
