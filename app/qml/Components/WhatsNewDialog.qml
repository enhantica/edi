// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements

import edi.app

// Show release notes, or dated changes for builds without a release history.
AppDialog {
    id: dialog

    property bool updateMode: false
    signal updateRequested

    // Every day of changes, newest first, read as the dialog opens.
    property var days: []
    // The last date the user saw when the dialog opened; the days after it are new.
    property string seen: ""
    property bool showAll: false
    readonly property bool releaseHistory: days.length > 0 && !!days[0].version
    readonly property bool previewHistory: releaseHistory && !!days[0].preview
    readonly property string lastSeen: previewHistory ? Preferences.whatsNewPreviewSeen : releaseHistory ? Preferences.whatsNewReleaseSeen : Preferences.whatsNewSeen
    // The new days, or the newest one when nothing is new, so the dialog never opens empty.
    readonly property var newDays: {
        const unseen = days.filter(day => releaseHistory ? (seen === "" || DesktopUpdates.newerVersion(day.version, seen)) : day.date > seen);
        return unseen.length > 0 ? unseen : days.slice(0, 1);
    }
    readonly property var shownDays: updateMode || showAll ? days : newDays
    readonly property var releaseSections: [
        {
            name: "Added",
            icon: "fa-solid:plus-circle"
        },
        {
            name: "Changed",
            icon: "fa-solid:sync"
        },
        {
            name: "Fixed",
            icon: "fa-solid:bug"
        }
    ]

    function noteSections(text) {
        const blocks = text.split(/^#{2,3} /m);
        if (blocks.length === 1)
            return null;
        const sections = [];
        for (const block of blocks.slice(1)) {
            const newline = block.indexOf("\n");
            if (newline < 0)
                continue;
            const heading = block.slice(0, newline).trim();
            // A heading is the section's name, after the emoji the notes give it ("## ➕ Added"): the dialog draws its own icon.
            const name = heading.slice(heading.lastIndexOf(" ") + 1);
            const section = releaseSections.find(item => name === item.name);
            if (section)
                sections.push({
                    name: section.name,
                    icon: section.icon,
                    notes: block.slice(newline + 1).trim()
                });
        }
        return sections;
    }

    // The releases with a change for this app.
    function withNotes(all) {
        return Array.from(all).filter(day => day.text !== "" || !day.version);
    }

    // A release's notes, "- " and a title in HTML on each line (release_changes), as a list. They never pass through a
    // Markdown reader, which would turn an address into a link and more of the text into formatting.
    function notesList(lines) {
        const code = `<span style="font-family:'${EaStyle.Fonts.monoFontFamily}'">`;
        const gap = Math.round(EaStyle.Sizes.fontPixelSize * 0.45);
        const items = lines.split("\n").map((line, i) => `<li style="white-space:pre-wrap;margin-top:${i > 0 ? gap : 0}px">${line.slice(2)}</li>`);
        return `<ul>${items.join("")}</ul>`.replace(/<code>/g, code).replace(/<\/code>/g, "</span>");
    }

    // Keeps the newest date as seen, written to the settings file at once.
    function markSeen(date) {
        if (releaseHistory) {
            if (previewHistory) {
                Preferences.whatsNewPreviewSeen = date;
                Preferences.whatsNewSettings.setValue("previewSeen", date);
            } else {
                Preferences.whatsNewReleaseSeen = date;
                Preferences.whatsNewSettings.setValue("releaseSeen", date);
            }
            Preferences.whatsNewSettings.sync();
            return;
        }
        Preferences.whatsNewSeen = date;
        // The settings store a changed property on a timer; the value goes to the file now.
        Preferences.whatsNewSettings.setValue("seen", date);
        Preferences.whatsNewSettings.sync();
    }

    // At the first start after an update, once; a first start with no date stored yet takes the newest as seen.
    function showIfUpdated() {
        const all = withNotes(ApplicationInfo.changes());
        if (all.length === 0)
            return;
        days = all;
        const latest = releaseHistory ? all[0].version : all[0].date;
        const previous = lastSeen;
        if (previous === "") {
            if (releaseHistory && (Preferences.whatsNewSeen !== "" || previewHistory && Preferences.whatsNewReleaseSeen !== ""))
                dialog.open();
            else
                dialog.markSeen(latest);
        } else if (releaseHistory ? DesktopUpdates.newerVersion(latest, previous) : latest > previous)
            dialog.open();
    }

    objectName: "whatsNew"
    title: updateMode ? (DesktopUpdates.availableTestBuild ? qsTr("Test build %1 is available") : qsTr("EasyDiffraction %1 is available")).arg(DesktopUpdates.availableVersion) : qsTr("What's new")
    standardButtons: Dialog.Close
    footer: EaElements.DialogButtonBox {
        buttonLayout: DialogButtonBox.WinLayout

        EaElements.Button {
            objectName: dialog.updateMode ? "whatsNew.update" : "whatsNew.showAll"
            fontIcon: dialog.updateMode ? "ed:download" : "ed:magnetic-list"
            enabled: dialog.updateMode ? !DesktopUpdates.toolOpen : !dialog.showAll && dialog.days.length > dialog.newDays.length
            text: dialog.updateMode ? (DesktopUpdates.toolOpen ? qsTr("Updater open") : qsTr("Update")) : qsTr("Show all changes")
            // In this layout an apply role comes after Close, so Update is the rightmost; Show all changes stays left.
            DialogButtonBox.buttonRole: dialog.updateMode ? DialogButtonBox.ApplyRole : DialogButtonBox.ActionRole
            onClicked: {
                if (dialog.updateMode) {
                    dialog.close();
                    dialog.updateRequested();
                } else {
                    dialog.showAll = true;
                }
            }
        }
    }
    contentWidth: AppSizes.messagesDialogContentWidth
    contentHeight: Math.min(column.implicitHeight, EaStyle.Sizes.fontPixelSize * 30)

    onAboutToShow: {
        days = withNotes(updateMode ? DesktopUpdates.availableChanges : ApplicationInfo.changes());
        seen = lastSeen;
        showAll = false;
    }
    // As soon as closing starts, which a close before the opening has finished also does.
    onAboutToHide: {
        if (!updateMode && days.length > 0)
            dialog.markSeen(releaseHistory ? days[0].version : days[0].date);
    }

    component NotesText: Text {
        width: parent.width
        wrapMode: Text.WordWrap
        textFormat: Text.MarkdownText
        font.family: EaStyle.Fonts.fontFamily
        font.pixelSize: EaStyle.Sizes.fontPixelSize
        color: EaStyle.Colors.themeForeground
        linkColor: EaStyle.Colors.themeAccent
        onLinkActivated: link => {
            if (/^https?:\/\//.test(link))
                Qt.openUrlExternally(link);
        }
    }

    Flickable {
        id: changesView

        anchors.fill: parent
        contentHeight: column.implicitHeight
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        // The app's scroll bar, as the feedback form's: shown while the list is taller than the window once it has
        // opened, and while scrolling.
        ScrollBar.vertical: EaElements.ScrollBar {
            id: notesBar

            objectName: "whatsNew.scrollBar"
            policy: dialog.opened && changesView.contentHeight > changesView.height + 1 ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff
        }

        Column {
            id: column

            objectName: "whatsNew.notes"
            // The scroll bar's room is kept right of the text, shown or not: a line never ends under the bar, and
            // the text does not rewrap when the bar appears.
            width: dialog.contentWidth - notesBar.width - EaStyle.Sizes.fontPixelSize * 0.5
            spacing: EaStyle.Sizes.fontPixelSize

            Repeater {
                model: dialog.shownDays

                // The rows stand in their order at once, not only at the next frame.
                onItemAdded: column.forceLayout()
                onItemRemoved: column.forceLayout()

                Column {
                    id: day

                    required property var modelData
                    readonly property var sections: dialog.noteSections(modelData.text)

                    objectName: `whatsNew.day.${modelData.date}`
                    width: column.width
                    spacing: column.spacing

                    EaElements.Label {
                        readonly property var parts: day.modelData.date.split("-").map(Number)
                        readonly property string displayDate: Qt.formatDate(new Date(parts[0], parts[1] - 1, parts[2]), "d MMM yyyy")

                        font.bold: true
                        text: day.modelData.version ? qsTr("%1 · %2").arg(day.modelData.version).arg(displayDate) : displayDate
                    }

                    NotesText {
                        visible: !day.modelData.version && day.sections === null
                        text: visible ? day.modelData.text : ""
                    }

                    Repeater {
                        model: day.sections || []

                        Column {
                            id: section

                            required property var modelData

                            width: day.width
                            spacing: EaStyle.Sizes.fontPixelSize * 0.5

                            Row {
                                spacing: EaStyle.Sizes.fontPixelSize * 0.5

                                EaElements.Label {
                                    readonly property var resolvedIcon: EaStyle.Fonts.icon(section.modelData.icon)

                                    anchors.verticalCenter: parent.verticalCenter
                                    font.family: resolvedIcon.family
                                    font.styleName: resolvedIcon.style
                                    font.pixelSize: EaStyle.Sizes.mediumIconPixelSize
                                    text: resolvedIcon.text
                                }

                                EaElements.Label {
                                    anchors.verticalCenter: parent.verticalCenter
                                    font.bold: true
                                    text: section.modelData.name
                                }
                            }

                            NotesText {
                                textFormat: day.modelData.version ? Text.RichText : Text.MarkdownText
                                text: day.modelData.version ? dialog.notesList(section.modelData.notes) : section.modelData.notes
                            }
                        }
                    }
                }
            }
            IconLink {
                objectName: "whatsNew.page"
                fontIcon: "ed:external-link"
                text: qsTr("The full page on the website")
                onClicked: Qt.openUrlExternally(ApplicationInfo.changesUrl)
            }
        }
    }
}
