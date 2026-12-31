// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements
import EasyApplication.Gui.Components as EaComponents

import edi.app

// The fit has finished: diffraction-lib's "Least-squares fit results" table — numbered rows of an icon, the
// metric and its value (FitResultListModel), down to the reduced χ² — as the Messages dialog's framed table, as tall
// as its rows, and below it the agreement factors, one column per factor and one row per dataset (edi ADR-0045). The
// Overall status row shows the outcome as the status bar does (FitOutcomes): its icon, word and colour.
// Opened when a fit ends with a result the project holds: finished, cancelled or stopped early; a refusal
// opens the error dialog instead.
AppDialog {
    id: dialog

    readonly property FitResultListModel results: Session.project ? Session.project.fit.results : null
    // After a scan the table is the run's summary, with a button to the Evolution tab (edi ADR-0017 §19).
    readonly property bool scan: Session.project !== null && Session.project.fit.scanSummary
    // Results the template has changed since: an amber note above them says so (the owner, 2026-10-26).
    // So does a result of fitted values that were changed since, naming them (edi ADR-0152).
    readonly property var changedSince: Session.project?.fit.changedSinceFit ?? []
    readonly property bool outdated: changedSince.length > 0 || Session.project !== null && Session.project.fit.outOfDate

    objectName: "fit.results"
    // During a tutorial a press outside, such as the status bar's Next on a card that reads the results, keeps the
    // dialog open: the step that closes it is its OK (as OnlineLoadDialog).
    closePolicy: AppState.tutorialRunning ? Popup.CloseOnEscape : Popup.CloseOnEscape | Popup.CloseOnPressOutside
    title: qsTr("Least-squares fit results")
    standardButtons: Dialog.Ok
    // Its OK, by name, for the tutorial step that closes it.
    onAboutToShow: {
        AppState.fitResultsOpen = true;
        ++AppState.fitResultsShown;
    }
    onClosed: AppState.fitResultsOpen = false

    Connections {
        target: AppState
        function onFitResultsCloseRequested() {
            if (dialog.visible)
                dialog.accept();
        }
    }
    onOpened: {
        const ok = standardButton(Dialog.Ok);
        if (ok)
            ok.objectName = "fit.results.ok";
    }
    contentWidth: Math.max(listArea.width, agreementArea.width)
    // As wide as its tables and an em on each side (D1).
    leftPadding: EaStyle.Sizes.fontPixelSize
    rightPadding: leftPadding
    // From the content alone. The base also takes the title's and the buttons' widths, which follow the dialog's own
    // width, so a content width that changes as results arrive was a binding loop. Both are narrower than the tables.
    implicitWidth: contentWidth + leftPadding + rightPadding
    contentHeight: noteArea.visible ? noteArea.y + noteArea.height : agreementArea.y + agreementArea.height

    // The agreement factors (edi ADR-0045), below the summary: one column per factor, one row per dataset.
    readonly property FitAgreementModel agreement: dialog.results ? dialog.results.agreement : null
    readonly property var factorColumns: dialog.agreement ? dialog.agreement.columns : []
    property int valuesRevision: 0
    // Every factor column one width, the widest of their headers (the factor, after a phase factor's structure icon)
    // and values, with the cell margins (the owner, 2026-12-12).
    readonly property real naturalFactorWidth: {
        const plain = text => valueMetrics.advanceWidth(String(text).replace(/<[^>]*>/g, ""));
        let widest = EaStyle.Sizes.fontPixelSize * 3;
        dialog.factorColumns.forEach((column, index) => {
            widest = Math.max(widest, plain(column.factor) + (column.structure !== "" ? dialog.structureIconWidth + dialog.structureIconSpacing : 0));
            for (let row = 0; dialog.valuesRevision >= 0 && row < factorValues.count; ++row) {
                const texts = factorValues.objectAt(row) as FactorTexts;
                if (texts && index < texts.values.length)
                    widest = Math.max(widest, plain(texts.values[index]));
            }
        });
        return Math.ceil(widest + 2 * AppSizes.tableCellMargin);
    }
    readonly property var columnWidths: dialog.factorColumns.map(() => agreementArea.factorWidth)
    // A phase factor's header: its structure's icon and the gap before the factor.
    readonly property real structureIconWidth: EaStyle.Sizes.mediumIconPixelSize
    readonly property real structureIconSpacing: EaStyle.Sizes.fontPixelSize * 0.25
    function columnWidth(index) {
        return index >= 0 && index < columnWidths.length ? columnWidths[index] : 0;
    }

    component FactorTexts: QtObject {
        required property var values
    }
    Instantiator {
        id: factorValues
        model: dialog.agreement
        delegate: FactorTexts {}
        onObjectAdded: ++dialog.valuesRevision
        onObjectRemoved: ++dialog.valuesRevision
    }
    FontMetrics {
        id: valueMetrics
        font.family: EaStyle.Fonts.fontFamily
        font.pixelSize: EaStyle.Sizes.fontPixelSize
    }

    // The summary table is as wide as its content (the owner, 2026-10-21): each text column its widest entry.
    property int resultsRevision: 0
    Connections {
        target: dialog.results
        function onDataChanged() {
            ApplicationInfo.fitResultsRevisionChanged();
        }
        function onCountChanged() {
            ApplicationInfo.fitResultsRevisionChanged();
        }
    }
    // The summary's few rows are measured, so every metric name and value shows in full, a range included (the owner,
    // 2026-11-21); a results dialog is not a table of data, whose columns come from their types.
    function widestSummaryText(title, cell) {
        return ApplicationInfo.fitResultsSummaryWidth(title, cell);
    }
    readonly property real metricColumnWidth: ApplicationInfo.fitResultsColumnWidth(false)
    readonly property real valueColumnWidth: ApplicationInfo.fitResultsColumnWidth(true)
    // Without the outcome's word, which can wrap: a number stays whole on one line.
    readonly property real numbersColumnWidth: widestSummaryText(qsTr("Value"), row => results.text(row, "outcome") === "" ? results.text(row, "value") : "") + EaStyle.Sizes.fontPixelSize

    // Show evolution, a background-less button of the bottom row left of OK, as the information windows' buttons are
    // (InfoDialog; the owner, 2026-11-10).
    // Made only while they are shown: a hidden button keeps its room and pushes OK out of a narrow dialog.
    footer: EaElements.DialogButtonBox {
        Repeater {
            model: dialog.scan ? 1 : 0
            EaElements.Button {
                objectName: "fit.results.evolution"
                fontIcon: "ed:evolution"
                text: qsTr("Show evolution")
                DialogButtonBox.buttonRole: DialogButtonBox.ActionRole
                onClicked: ApplicationInfo.fitResultsShowEvolution()
            }
        }
        // What Auto fit did, step by step (edi ADR-0045); another fit has no steps.
        Repeater {
            model: !dialog.scan && (dialog.results?.steps.length ?? 0) > 0 ? 1 : 0
            EaElements.Button {
                objectName: "fit.results.steps"
                fontIcon: "list-ol"
                text: qsTr("Show steps")
                DialogButtonBox.buttonRole: DialogButtonBox.ActionRole
                onClicked: stepsDialog.open()
            }
        }
    }

    FitStepsDialog {
        id: stepsDialog
        parent: dialog.parent
        steps: dialog.results?.steps ?? []
    }

    Rectangle {
        id: outdatedNote

        objectName: "fit.results.outdated"
        visible: dialog.outdated
        width: dialog.contentWidth
        height: outdatedText.implicitHeight + EaStyle.Sizes.fontPixelSize
        radius: 2
        color: Qt.rgba(EaStyle.Colors.orange.r, EaStyle.Colors.orange.g, EaStyle.Colors.orange.b, 0.12)
        border.color: EaStyle.Colors.orange

        Row {
            anchors.verticalCenter: parent.verticalCenter
            x: EaStyle.Sizes.fontPixelSize * 0.5
            spacing: EaStyle.Sizes.fontPixelSize * 0.5

            EaElements.Label {
                id: outdatedIcon
                anchors.verticalCenter: parent.verticalCenter
                readonly property var resolvedIcon: EaStyle.Fonts.icon("ed:outdated-fit-result")
                font.family: resolvedIcon.family
                font.styleName: resolvedIcon.style
                font.pixelSize: EaStyle.Sizes.smallIconPixelSize
                color: EaStyle.Colors.orange
                text: resolvedIcon.text
            }
            EaElements.Label {
                id: outdatedText
                anchors.verticalCenter: parent.verticalCenter
                width: outdatedNote.width - outdatedIcon.width - EaStyle.Sizes.fontPixelSize * 1.5
                wrapMode: Text.Wrap
                color: EaStyle.Colors.orange
                text: dialog.changedSince.length > 0 ? qsTr("Changed since the fit: %1. These are the results before the change; fit again to update them.").arg(dialog.changedSince.join(", ")) : qsTr("These results are from before your parameter changes. Fit again to update them.")
            }
        }
    }

    Item {
        id: listArea

        y: outdatedNote.visible ? outdatedNote.height + EaStyle.Sizes.fontPixelSize : 0

        // As the table measures its rows (DataTable.rowsWidth), its border included, so it never scrolls sideways (the
        // owner, 2026-11-16).
        readonly property real naturalWidth: table.numberColumnWidth + AppSizes.iconOnlyColumnWidth + dialog.metricColumnWidth + dialog.valueColumnWidth + 3 * EaStyle.Sizes.tableColumnSpacing + 2 * table.rowPadding + 2 * EaStyle.Sizes.borderThickness
        // As wide as the Dataset table below it, the Metric column taking the room (the owner, 2026-11-29: both tables
        // one width). In a narrower window that column gives the room first, then the
        // outcome's word: both wrap (the owner, 2026-12-31), and the numbers stay whole.
        width: Math.max(Math.min(naturalWidth, Window.window ? Window.window.width - dialog.leftPadding - dialog.rightPadding : naturalWidth), agreementArea.width)
        height: table.contentHeight
        readonly property real missing: Math.max(0, naturalWidth - width)
        readonly property real valueWidth: dialog.valueColumnWidth - Math.max(0, Math.min(dialog.valueColumnWidth - dialog.numbersColumnWidth, missing - Math.max(0, dialog.metricColumnWidth - 6 * EaStyle.Sizes.fontPixelSize)))

        DataTable {
            id: table
            clickMarksRow: true

            objectName: "fit.results.list"
            anchors.fill: parent
            interactive: false
            defaultInfoText: ""
            sourceModel: dialog.results

            columns: [numberColumnWidth, AppSizes.iconOnlyColumnWidth, dialog.metricColumnWidth + listArea.width - listArea.naturalWidth + dialog.valueColumnWidth - listArea.valueWidth, listArea.valueWidth]

            header: EaComponents.ListViewHeader {
                EaComponents.ListViewLabel {
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignHCenter
                }
                EaComponents.ListViewLabel {
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignHCenter
                }
                EaComponents.ListViewLabel {
                    objectName: "fit.results.header.metric"
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignLeft
                    text: qsTr("Metric")
                }
                // The value column is padded on the right as the metric column is on the left (the owner,
                // 2026-10-02), as diffraction-lib's table is.
                EaComponents.ListViewLabel {
                    objectName: "fit.results.header.value"
                    elide: Text.ElideRight
                    rightPadding: EaStyle.Sizes.fontPixelSize
                    horizontalAlignment: Text.AlignRight
                    text: qsTr("Value")
                }
            }

            delegate: TableRow {
                id: row

                required property string icon
                required property string metric
                required property string value
                required property string outcome

                // Read-only (the owner, 2026-10-21): no hover; a click only marks the row.
                highlightsHover: false
                implicitHeight: Math.max(table.tableRowHeight, metricLabel.contentHeight + EaStyle.Sizes.fontPixelSize, outcomeLabel.contentHeight + EaStyle.Sizes.fontPixelSize)

                EaComponents.ListViewLabel {
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignHCenter
                    marksCurrentRow: true
                    text: row.index + 1
                }
                IconCell {
                    horizontalAlignment: Text.AlignHCenter
                    icon: row.outcome !== "" ? FitOutcomes.icon(row.outcome) : row.icon
                    iconColor: String(row.outcome !== "" ? FitOutcomes.color(row.outcome) : EaStyle.Colors.themeForegroundMinor)
                }
                EaComponents.ListViewLabel {
                    id: metricLabel
                    elide: Text.ElideNone
                    wrapMode: Text.Wrap
                    objectName: `fit.results.metric.${row.index}`
                    horizontalAlignment: Text.AlignLeft
                    color: EaStyle.Colors.themeForeground
                    text: row.metric
                }
                // A value fitted to its column (NumberLabel); an outcome word is not a number and shows as it is.
                NumberLabel {
                    id: outcomeLabel
                    objectName: `fit.results.value.${row.index}`
                    wrapMode: row.outcome !== "" ? Text.Wrap : Text.NoWrap
                    rightPadding: EaStyle.Sizes.fontPixelSize
                    horizontalAlignment: Text.AlignRight
                    color: row.outcome !== "" ? FitOutcomes.textColor(row.outcome) : EaStyle.Colors.themeForeground
                    number: row.outcome !== "" ? FitOutcomes.word(row.outcome) : row.value
                }
            }
        }
    }

    Item {
        id: agreementArea

        readonly property bool shown: agreementTable.sourceModel !== null && agreementTable.sourceModel.count > 0
        // A long dataset list scrolls inside the table, so the dialog stays on the screen.
        readonly property int maxRows: 8
        readonly property real tableHeight: Math.min(agreementTable.contentHeight, agreementTable.headerItem ? agreementTable.headerItem.height + EaStyle.Sizes.tableRowHeight * maxRows : agreementTable.contentHeight)

        // The table at its full width: the dataset column as wide as its title or longest name, every factor column
        // one width (the owner, 2026-12-12).
        readonly property real datasetWidth: dialog.valuesRevision >= 0 ? agreementTable.naturalTextColumnWidth("label", qsTr("Dataset")) : 0
        readonly property real datasetColumnWidth: datasetWidth
        // Any room beyond the natural table width is shared by the factor columns, which stay one width.
        readonly property real factorWidth: dialog.naturalFactorWidth + (dialog.factorColumns.length > 0 ? Math.floor(Math.max(0, width - naturalWidth) / dialog.factorColumns.length) : 0)
        readonly property real naturalWidth: AppSizes.iconOnlyColumnWidth + datasetWidth + dialog.factorColumns.length * dialog.naturalFactorWidth + (dialog.factorColumns.length + 1) * EaStyle.Sizes.tableColumnSpacing + 2 * agreementTable.rowPadding + 2 * EaStyle.Sizes.borderThickness
        // Scroll wider agreement tables.
        readonly property real widthCap: {
            if (!Window.window)
                return naturalWidth;
            const em = EaStyle.Sizes.fontPixelSize;
            const available = Window.window.width - dialog.leftPadding - dialog.rightPadding;
            return Math.max(0, available - 4 * em);
        }
        readonly property bool scrolls: naturalWidth > widthCap

        y: listArea.y + listArea.height + (shown ? EaStyle.Sizes.fontPixelSize : 0)
        // As wide as the table needs, within the window: the dialog takes the width of its tables (owner, 2026-11-27),
        // and as wide as the summary table above it (the owner, 2026-11-29: both tables one width).
        width: shown ? Math.max(Math.min(naturalWidth, widthCap), Math.min(listArea.naturalWidth, widthCap)) : 0
        height: shown ? agreementScroll.height + unitNote.height + EaStyle.Sizes.fontPixelSize * 0.5 : 0
        visible: shown

        Flickable {
            id: agreementScroll

            width: parent.width
            height: agreementArea.tableHeight + (agreementArea.scrolls ? agreementBar.height : 0)
            contentWidth: agreementTable.width
            contentHeight: agreementArea.tableHeight
            flickableDirection: Flickable.HorizontalFlick
            boundsBehavior: Flickable.StopAtBounds
            interactive: agreementArea.scrolls
            clip: agreementArea.scrolls
            ScrollBar.horizontal: EaElements.ScrollBar {
                id: agreementBar
                policy: agreementArea.scrolls ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff
            }

            DataTable {
                id: agreementTable
                clickMarksRow: true

                objectName: "fit.results.agreement"
                width: Math.max(agreementArea.width, agreementArea.naturalWidth)
                height: agreementArea.tableHeight
                interactive: contentHeight > height
                defaultInfoText: ""
                sourceModel: dialog.agreement

                // The icon, the dataset, then one real column per factor.
                columns: [AppSizes.iconOnlyColumnWidth, agreementArea.datasetColumnWidth].concat(dialog.columnWidths)

                header: EaComponents.ListViewHeader {
                    height: EaStyle.Sizes.tableRowHeight

                    EaComponents.ListViewLabel {
                        elide: Text.ElideRight
                        horizontalAlignment: Text.AlignHCenter
                    }
                    EaComponents.ListViewLabel {
                        id: datasetHeader
                        elide: Text.ElideRight

                        horizontalAlignment: Text.AlignLeft
                        text: qsTr("Dataset")
                    }
                    // The factor headers join the row as its own cells, after the dataset's (an Instantiator adds no
                    // item of its own, so each header is the row's cell of its column).
                    Instantiator {
                        model: dialog.factorColumns
                        onObjectAdded: (index, object) => object.parent = datasetHeader.parent
                        delegate: Item {
                            id: factorHeader

                            required property var modelData
                            required property int index
                            // A phase factor's structure by its coloured icon before the factor, its name in the
                            // tooltip, so the header is one line (the owner, 2026-12-11); with why the column's cells
                            // show "—" where a Le Bail or Pawley structure has no R factor (edi ADR-0114). The rows take
                            // no hover, so the header carries it.
                            readonly property string reason: modelData.reason ?? ""
                            readonly property string toolTip: [modelData.structure, reason].filter(text => text !== "").join("\n")

                            width: dialog.columnWidth(factorHeader.index)
                            height: datasetHeader.height

                            HoverHandler {
                                id: factorHover
                                enabled: factorHeader.toolTip !== ""
                            }
                            Loader {
                                active: factorHover.hovered && factorHeader.toolTip !== ""
                                sourceComponent: EaElements.ToolTip {
                                    parent: factorHeader
                                    text: factorHeader.toolTip
                                    requested: factorHover.hovered
                                }
                            }

                            // A number column's header to the right, as its values (owner, 2026-11-27).
                            Row {
                                anchors.right: parent.right
                                height: EaStyle.Sizes.tableRowHeight
                                spacing: dialog.structureIconSpacing

                                IconCell {
                                    objectName: `fit.results.agreement.structure.${factorHeader.index}`
                                    visible: factorHeader.modelData.structure !== ""
                                    width: dialog.structureIconWidth
                                    icon: ParameterNames.blockIcon("structure", factorHeader.modelData.place)
                                    // The structure's chart colour (the owner, 2026-10-21).
                                    iconColor: factorHeader.modelData.place >= 0 ? AppColors.structure(factorHeader.modelData.place) : ""
                                }
                                EaComponents.ListViewLabel {
                                    objectName: `fit.results.agreement.header.${factorHeader.index}`
                                    height: parent.height
                                    width: implicitWidth
                                    horizontalAlignment: Text.AlignRight
                                    rightPadding: AppSizes.tableCellMargin
                                    textFormat: Text.RichText
                                    text: factorHeader.modelData.factor
                                }
                            }
                        }
                    }
                }

                delegate: TableRow {
                    id: datasetRow

                    required property string label
                    required property int place
                    required property var values

                    // Read-only, as the summary.
                    highlightsHover: false

                    // The global row keeps an empty icon cell, so its cells stay in the dataset rows' columns.
                    IconCell {
                        horizontalAlignment: Text.AlignHCenter
                        icon: datasetRow.place >= 0 ? "ed:experiment" : ""
                        iconColor: datasetRow.place >= 0 ? String(AppColors.dataset(datasetRow.place, Session.project)) : ""
                    }
                    EaComponents.ListViewLabel {
                        id: datasetName

                        objectName: `fit.results.agreement.dataset.${datasetRow.index}`
                        horizontalAlignment: Text.AlignLeft
                        elide: Text.ElideRight
                        color: EaStyle.Colors.themeForeground
                        text: datasetRow.label
                    }
                    Instantiator {
                        model: datasetRow.values
                        onObjectAdded: (index, object) => object.parent = datasetName.parent
                        delegate: NumberLabel {
                            required property string modelData
                            required property int index

                            objectName: `fit.results.agreement.value.${datasetRow.index}.${index}`
                            width: dialog.columnWidth(index)
                            height: datasetName.height
                            horizontalAlignment: Text.AlignRight
                            rightPadding: AppSizes.tableCellMargin
                            color: EaStyle.Colors.themeForeground
                            number: modelData
                        }
                    }
                }
            }
        }
        EaElements.Label {
            id: unitNote

            objectName: "fit.results.agreement.note"
            y: agreementScroll.height + EaStyle.Sizes.fontPixelSize * 0.5
            color: EaStyle.Colors.themeForegroundMinor
            text: qsTr("All R values are in %.")
        }
    }

    // What the numbers alone do not say (edi::fit_notes): a value that cannot be true in red, one that Auto fit held or
    // that the data do not tell in amber. No line when there is nothing to say.
    Column {
        id: noteArea

        readonly property var notes: dialog.results?.notes ?? []

        objectName: "fit.results.notes"
        visible: notes.length > 0
        y: (agreementArea.shown ? agreementArea.y + agreementArea.height : listArea.y + listArea.height) + EaStyle.Sizes.fontPixelSize
        width: dialog.contentWidth
        spacing: EaStyle.Sizes.fontPixelSize * 0.5

        Repeater {
            model: noteArea.notes
            delegate: Row {
                id: note

                required property var modelData
                required property int index
                readonly property color tint: modelData.serious ? EaStyle.Colors.red : EaStyle.Colors.orange

                spacing: EaStyle.Sizes.fontPixelSize * 0.5

                EaElements.Label {
                    id: noteIcon
                    readonly property var resolvedIcon: EaStyle.Fonts.icon("exclamation-triangle")
                    font.family: resolvedIcon.family
                    font.styleName: resolvedIcon.style
                    font.pixelSize: EaStyle.Sizes.smallIconPixelSize
                    height: noteMetrics.height
                    verticalAlignment: Text.AlignVCenter
                    color: note.tint
                    text: resolvedIcon.text
                }
                EaElements.Label {
                    objectName: `fit.results.note.${note.index}`
                    width: noteArea.width - noteIcon.width - note.spacing
                    wrapMode: Text.Wrap
                    textFormat: Text.StyledText
                    text: `<font color="${note.tint}">${note.modelData.styledTitle}:</font> ${note.modelData.styledText}`
                }
            }
        }
        EaElements.Label {
            objectName: "fit.results.note.more"
            visible: text !== ""
            leftPadding: EaStyle.Sizes.smallIconPixelSize + EaStyle.Sizes.fontPixelSize * 0.5
            color: EaStyle.Colors.themeForegroundMinor
            text: dialog.results?.moreNotes ?? ""
        }
    }
    FontMetrics {
        id: noteMetrics
        font.family: EaStyle.Fonts.fontFamily
        font.pixelSize: EaStyle.Sizes.fontPixelSize
    }
}
