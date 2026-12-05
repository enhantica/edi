// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Globals as EaGlobals
import EasyApplication.Gui.Elements as EaElements
import EasyApplication.Gui.Components as EaComponents

import edi.app

// The About window (easydiffractionbeta Pages/Home/AboutDialog.qml), filled from ApplicationInfo, without tabs: the
// wordmark with the version, the description, two links, then the copyright (the owner, 2026-10-21). The first link
// names edi's own licences by their identifiers, each opening its text; the second opens the third-party components
// this build bundles (ADR-0015 §6). The links have the space around them that the description and the copyright had
// between them.
AppDialog {
    id: dialog

    objectName: "about"
    visible: EaGlobals.Vars.showAppAboutDialog
    // As soon as closing starts: a close before the opening has finished emits no closed(), and the flag would show
    // the window again.
    onAboutToHide: EaGlobals.Vars.showAppAboutDialog = false
    // A window closed with About open does not leave it open for the next window.
    Component.onDestruction: EaGlobals.Vars.showAppAboutDialog = false

    title: qsTr("About")
    standardButtons: Dialog.Ok

    // Only as wide as its content, with a margin of the base's font size either side (the owner, 2026-10-21).
    contentWidth: aboutColumn.implicitWidth

    Column {
        id: aboutColumn

        width: implicitWidth
        leftPadding: EaStyle.Sizes.fontPixelSize
        rightPadding: EaStyle.Sizes.fontPixelSize
        spacing: EaStyle.Sizes.fontPixelSize * 2.0
        topPadding: EaStyle.Sizes.fontPixelSize

        WordmarkWithVersion {
            anchors.horizontalCenter: parent.horizontalCenter
            link: ApplicationInfo.homepageUrl
            versionObjectName: "about.version"
        }
        // The description, wrapped to about three lines of similar width: a third of its one-line width, with room for
        // the words to break.
        EaElements.Label {
            id: descriptionLabel

            objectName: "about.description"
            anchors.horizontalCenter: parent.horizontalCenter
            width: Math.ceil(descriptionMetrics.advanceWidth / 3 * 1.15)
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.WordWrap
            text: ApplicationInfo.description

            TextMetrics {
                id: descriptionMetrics

                font: descriptionLabel.font
                text: descriptionLabel.text
            }
        }
        // The licence links, light links with the licence icon as Home's are: edi's own licences side by side, the
        // third-party licences under them.
        Column {
            objectName: "about.links"
            anchors.horizontalCenter: parent.horizontalCenter
            spacing: EaStyle.Sizes.fontPixelSize * 0.5

            Row {
                objectName: "about.licences"
                anchors.horizontalCenter: parent.horizontalCenter
                spacing: EaStyle.Sizes.fontPixelSize * 1.5

                Repeater {
                    model: ApplicationInfo.appLicenceIds

                    IconLink {
                        id: licenceEntry

                        required property string modelData
                        required property int index

                        objectName: "about.licence." + modelData
                        fontIcon: "ed:open-licence-information"
                        text: modelData
                        onClicked: ApplicationInfo.aboutOpenLicence()
                    }
                }
            }
            IconLink {
                objectName: "about.thirdParty"
                anchors.horizontalCenter: parent.horizontalCenter
                fontIcon: "ed:open-licence-information"
                text: qsTr("Third-party licences")
                onClicked: thirdPartyPopup.open()
            }
        }
        EaElements.Label {
            objectName: "about.copyright"
            anchors.horizontalCenter: parent.horizontalCenter
            text: "© %1-%2 %3".arg(ApplicationInfo.developerYearsFrom).arg(ApplicationInfo.developerYearsTo).arg(ApplicationInfo.copyrightHolder)
        }
    }

    // One of edi's own licences as plain text (LICENSE, COPYING), an information window (InfoDialog).
    InfoDialog {
        id: licencePopup

        property string licence: ""

        objectName: "about.licencePopup"
        parent: Overlay.overlay
        standardButtons: Dialog.Ok
        contentWidth: AppSizes.aboutWidth
        maximumTextHeight: AppSizes.aboutHeight
        monospace: true
        textObjectName: "about.licence.text"
        text: licence
    }

    // The third-party components this build bundles: component, version and licence. The table is as wide as its
    // columns, each cell keeps a cell's margins, and the rows look enabled and select nothing.
    AppDialog {
        id: thirdPartyPopup

        objectName: "about.thirdPartyPopup"
        parent: Overlay.overlay
        // The table's columns are measured once as the popup opens: a binding measured every row again on every
        // change while the popup was closed, a GUI-thread stall on unrelated pages.
        onAboutToShow: components.measure()
        title: qsTr("Third-party licences")
        standardButtons: Dialog.Ok
        // The table sets its size, not an implicit one, so the popup is told how large its content is. The width is
        // set, not implicit: the OK button's box takes the popup's width, and an implicit width read it back.
        contentWidth: components.width
        contentHeight: components.height
        width: contentWidth + leftPadding + rightPadding

        ListModel {
            id: componentRows

            Component.onCompleted: ApplicationInfo.aboutPopulateComponents()
        }
        DataTable {
            id: components

            objectName: "about.components"
            // Measured from its rows, not sized by column types (ADR-0103 rule 4 is for tables in a panel): the popup takes
            // its width from these columns, so a type's width left a surplus or cut a licence name.
            readonly property real cellInset: AppSizes.tableCellMargin + autoColumnPadding / 2
            property var naturalWidths: [1, 1, 1]
            function measure(): void {
                // Natural widths already include the cell's insets; the shared column margin is extra (ADR-0029).
                naturalWidths = [naturalTextColumnWidth("component", qsTr("Component")), naturalTextColumnWidth("version", qsTr("Version")), naturalTextColumnWidth("licence", qsTr("Licence"))].map(width => width + autoColumnPadding);
            }

            width: ApplicationInfo.aboutComponentsWidth()
            // As many rows as fit in the window with the popup's title and OK button, so the popup is never taller than
            // the window and stays centred in it; the rest scroll.
            maxRowCountShow: Math.max(3, Math.floor(((thirdPartyPopup.parent ? thirdPartyPopup.parent.height : 0) - EaStyle.Sizes.fontPixelSize * 14) / tableRowHeight) - 1)
            defaultInfoText: ""
            // Its rows are read, not chosen: a click marks the row, as every dialog table's (edi ADR-0017 §11).
            clickMarksRow: true
            sourceModel: componentRows

            columns: naturalWidths

            header: EaComponents.ListViewHeader {
                EaComponents.ListViewLabel {
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignLeft
                    leftPadding: components.cellInset
                    rightPadding: leftPadding
                    text: qsTr("Component")
                }
                EaComponents.ListViewLabel {
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignLeft
                    leftPadding: components.cellInset
                    rightPadding: leftPadding
                    text: qsTr("Version")
                }
                EaComponents.ListViewLabel {
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignLeft
                    leftPadding: components.cellInset
                    rightPadding: leftPadding
                    text: qsTr("Licence")
                }
            }

            delegate: TableRow {
                id: row

                highlightsHover: false

                required property string component
                required property string version
                required property string licence

                EaComponents.ListViewLabel {
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignLeft
                    leftPadding: components.cellInset
                    rightPadding: leftPadding
                    text: row.component
                }
                EaComponents.ListViewLabel {
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignLeft
                    leftPadding: components.cellInset
                    rightPadding: leftPadding
                    color: EaStyle.Colors.themeForegroundMinor
                    text: row.version
                }
                EaComponents.ListViewLabel {
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignLeft
                    leftPadding: components.cellInset
                    rightPadding: leftPadding
                    text: row.licence
                }
            }
        }
    }
}
