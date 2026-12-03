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
    readonly property bool outdated: Session.project !== null && Session.project.fit.outOfDate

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
    rightPadding: tutorialTrailingContentAtEdge ? EaStyle.Sizes.fontPixelSize / 2 : EaStyle.Sizes.fontPixelSize
    // From the content alone. The base also takes the title's and the buttons' widths, which follow the dialog's own
    // width, so a content width that changes as results arrive was a binding loop. Both are narrower than the tables.
    implicitWidth: contentWidth + leftPadding + rightPadding
    contentHeight: agreementArea.y + agreementArea.height

    function makeTutorialSpace(target: Item, space: real): bool {
        if (dialog.tutorialTrailingContentAtEdge || !target?.objectName.startsWith("fit.results.value."))
            return false;
        dialog.tutorialTrailingContentAtEdge = true;
        return true;
    }

    // The agreement factors (edi ADR-0045), below the summary: one column per factor, one row per dataset.
    readonly property FitAgreementModel agreement: dialog.results ? dialog.results.agreement : null
    readonly property var factorColumns: dialog.agreement ? dialog.agreement.columns : []
    property int valuesRevision: 0
    // Each factor column as wide as its own header (the factor, and under a phase factor its structure with the icon)
    // and its widest value, with the cell margins (owner, 2026-11-27): no column takes another's width.
    readonly property var columnWidths: {
        const plain = text => valueMetrics.advanceWidth(String(text).replace(/<[^>]*>/g, ""));
        return dialog.factorColumns.map((column, index) => {
            let widest = plain(column.factor);
            if (column.structure !== "")
                widest = Math.max(widest, dialog.structureIconWidth + dialog.structureIconSpacing + plain(column.structure));
            for (let row = 0; dialog.valuesRevision >= 0 && row < factorValues.count; ++row) {
                const texts = factorValues.objectAt(row) as FactorTexts;
                if (texts && index < texts.values.length)
                    widest = Math.max(widest, plain(texts.values[index]));
            }
            return Math.ceil(Math.max(EaStyle.Sizes.fontPixelSize * 3, widest) + 2 * AppSizes.tableCellMargin);
        });
    }
    // A phase factor's structure header: its icon and the gap before the name.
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

    readonly property bool structureHeaders: ApplicationInfo.fitResultProjection(1)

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
    // A read-only row takes no hover: the base row tints itself from its own hover handler, which a disabled row keeps.
    function passive(row) {
        ApplicationInfo.fitResultsPassive(row);
    }
    // The summary's few rows are measured, so every metric name and value shows in full, a range included (the owner,
    // 2026-11-21); a results dialog is not a table of data, whose columns come from their types.
    function widestSummaryText(title, cell) {
        return ApplicationInfo.fitResultsSummaryWidth(title, cell);
    }
    readonly property real metricColumnWidth: ApplicationInfo.fitResultsColumnWidth(false)
    readonly property real valueColumnWidth: ApplicationInfo.fitResultsColumnWidth(true)

    // Show evolution, a background-less button of the bottom row left of OK, as the information windows' buttons are
    // (InfoDialog; the owner, 2026-11-10).
    footer: EaElements.DialogButtonBox {
        EaElements.Button {
            objectName: "fit.results.evolution"
            visible: dialog.scan
            fontIcon: "ed:evolution"
            text: qsTr("Show evolution")
            DialogButtonBox.buttonRole: DialogButtonBox.ActionRole
            onClicked: ApplicationInfo.fitResultsShowEvolution()
        }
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
                font.pixelSize: EaStyle.Sizes.mediumIconPixelSize
                color: EaStyle.Colors.orange
                text: resolvedIcon.text
            }
            EaElements.Label {
                id: outdatedText
                anchors.verticalCenter: parent.verticalCenter
                width: outdatedNote.width - outdatedIcon.width - EaStyle.Sizes.fontPixelSize * 1.5
                wrapMode: Text.Wrap
                color: EaStyle.Colors.orange
                text: qsTr("These results are from before your parameter changes. Fit again to update them.")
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
        // one width).
        width: Math.max(naturalWidth, agreementArea.width)
        height: table.contentHeight

        DataTable {
            id: table
            clickMarksRow: true

            objectName: "fit.results.list"
            anchors.fill: parent
            interactive: false
            defaultInfoText: ""
            // Read-only: no row is ever current (the owner, 2026-10-22).
            selectable: false
            sourceModel: dialog.results

            columns: [numberColumnWidth, AppSizes.iconOnlyColumnWidth, dialog.metricColumnWidth + listArea.width - listArea.naturalWidth, dialog.valueColumnWidth]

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

                // Read-only (the owner, 2026-10-21): no hover, no selection, no click; the colours are set, not the
                // disabled ones.
                enabled: false
                Component.onCompleted: dialog.passive(row)

                EaComponents.ListViewLabel {
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignHCenter
                    color: EaStyle.Colors.themeForegroundMinor
                    text: row.index + 1
                }
                IconCell {
                    horizontalAlignment: Text.AlignHCenter
                    icon: row.outcome !== "" ? FitOutcomes.icon(row.outcome) : row.icon
                    iconColor: String(row.outcome !== "" ? FitOutcomes.color(row.outcome) : EaStyle.Colors.themeForegroundMinor)
                }
                EaComponents.ListViewLabel {
                    elide: Text.ElideRight
                    objectName: `fit.results.metric.${row.index}`
                    horizontalAlignment: Text.AlignLeft
                    color: EaStyle.Colors.themeForeground
                    text: row.metric
                }
                // A value fitted to its column (NumberLabel); an outcome word is not a number and shows as it is.
                NumberLabel {
                    objectName: `fit.results.value.${row.index}`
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
        // Leave the summary and OK above the status bar when many banks fill a short window.
        readonly property int maxRows: AppState.tutorialRunning && Window.window && Window.window.height <= 50 * EaStyle.Sizes.fontPixelSize && (dialog.agreement?.count ?? 0) >= 6 ? 3 : 8
        readonly property real tableHeight: Math.min(agreementTable.contentHeight, agreementTable.headerItem ? agreementTable.headerItem.height + EaStyle.Sizes.tableRowHeight * maxRows : agreementTable.contentHeight)

        // The table at its full width: the dataset column sized as a text (ADR-0103 rule 4), each factor its own
        // width.
        readonly property real datasetWidth: Math.max(EaStyle.Sizes.fontPixelSize * 6, agreementTable.typeColumnWidth("text", qsTr("Dataset")) + agreementTable.autoColumnPadding)
        // Any room beyond the natural table width belongs to the dataset column.
        readonly property real datasetColumnWidth: datasetWidth + Math.max(0, width - naturalWidth)
        readonly property real naturalWidth: AppSizes.iconOnlyColumnWidth + datasetWidth + dialog.columnWidths.reduce((sum, w) => sum + w, 0) + (dialog.factorColumns.length + 1) * EaStyle.Sizes.tableColumnSpacing + 2 * agreementTable.rowPadding + 2 * EaStyle.Sizes.borderThickness
        // Scroll wider agreement tables. During a tutorial leave a side rail for the 12 em card and its arrow.
        // Keep the summary table at its natural width so its labels and values remain visible.
        readonly property real widthCap: {
            if (!Window.window)
                return naturalWidth;
            const em = EaStyle.Sizes.fontPixelSize;
            const available = Window.window.width - dialog.leftPadding - dialog.rightPadding;
            const normal = Math.max(0, available - 4 * em);
            return AppState.tutorialRunning ? Math.min(normal, Math.max(listArea.naturalWidth, available - 15 * em)) : normal;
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
                // Read-only: no row is ever current (the owner, 2026-10-22).
                selectable: false
                sourceModel: dialog.agreement

                // The icon, the dataset, then one real column per factor.
                columns: [AppSizes.iconOnlyColumnWidth, agreementArea.datasetColumnWidth].concat(dialog.columnWidths)

                header: EaComponents.ListViewHeader {
                    height: (dialog.structureHeaders ? 2 : 1) * EaStyle.Sizes.tableRowHeight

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
                            // Why the column's cells show "—": a Le Bail or Pawley structure has no R factor (edi
                            // ADR-0114). The rows take no hover, so the header carries it.
                            readonly property string reason: modelData.reason ?? ""

                            width: dialog.columnWidth(factorHeader.index)
                            height: datasetHeader.height

                            HoverHandler {
                                id: factorHover
                                enabled: factorHeader.reason !== ""
                            }
                            Loader {
                                active: factorHover.hovered && factorHeader.reason !== ""
                                sourceComponent: EaElements.ToolTip {
                                    parent: factorHeader
                                    text: factorHeader.reason
                                    requested: factorHover.hovered
                                }
                            }

                            EaComponents.ListViewLabel {
                                elide: Text.ElideRight
                                objectName: `fit.results.agreement.header.${factorHeader.index}`
                                width: parent.width
                                height: EaStyle.Sizes.tableRowHeight
                                // A number column's header to the right, as its values (owner, 2026-11-27).
                                horizontalAlignment: Text.AlignRight
                                rightPadding: AppSizes.tableCellMargin
                                textFormat: Text.RichText
                                text: factorHeader.modelData.factor
                            }
                            // The structure a phase factor belongs to, under its header, with its coloured icon.
                            Row {
                                visible: factorHeader.modelData.structure !== ""
                                y: EaStyle.Sizes.tableRowHeight
                                anchors.right: parent.right
                                anchors.rightMargin: AppSizes.tableCellMargin
                                height: EaStyle.Sizes.tableRowHeight
                                spacing: dialog.structureIconSpacing

                                IconCell {
                                    width: dialog.structureIconWidth
                                    icon: "ed:structure"
                                    mediumIcons: true
                                    iconColor: factorHeader.modelData.place >= 0 ? AppColors.structure(factorHeader.modelData.place) : ""
                                }
                                EaComponents.ListViewLabel {
                                    objectName: `fit.results.agreement.structure.${factorHeader.index}`
                                    height: parent.height
                                    width: implicitWidth  // its column is as wide as the name, so it is never cut
                                    // The structure's chart colour, as its icon (the owner, 2026-10-21).
                                    color: factorHeader.modelData.place >= 0 ? AppColors.structure(factorHeader.modelData.place) : EaStyle.Colors.themeForeground
                                    text: factorHeader.modelData.structure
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

                    // Read-only, as the summary (no hover, no selection, no click).
                    enabled: false
                    Component.onCompleted: dialog.passive(datasetRow)

                    // The global row keeps an empty icon cell, so its cells stay in the dataset rows' columns.
                    IconCell {
                        horizontalAlignment: Text.AlignHCenter
                        icon: datasetRow.place >= 0 ? "ed:experiment" : ""
                        mediumIcons: true
                        iconColor: datasetRow.place >= 0 ? AppColors.experiment(datasetRow.place) : ""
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
}
