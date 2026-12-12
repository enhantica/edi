// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest

import edi.app

// What's new and the feedback form keep the scroll bar's room right of their text: a line never ends under the bar
// (the owner, 2026-12-12: What's new's first item had "undo" cut by it).
Item {
    id: root

    width: 1200
    height: 900

    WhatsNewDialog {
        id: dialog
    }

    // A short window, so the feedback form scrolls.
    Item {
        id: shortRoom

        width: 1200
        height: 420

        FeedbackDialog {
            id: form

            roomWidth: shortRoom.width
            parent: shortRoom
        }
    }

    TestCase {
        name: "WhatsNewScrollRoom"
        when: windowShown

        function test_text_ends_left_of_the_scroll_bar() {
            dialog.open();
            tryVerify(() => dialog.opened, 10000);
            verify(dialog.days.length > 0, "the app's release notes are read");
            // The test build carries one short day, so six copies of it make the list taller than the window.
            const day = dialog.days[0];
            dialog.days = [1, 2, 3, 4, 5, 6].map(n => Object.assign({}, day, { date: `2026-12-0${n}` }));
            dialog.showAll = true;
            const bar = findChild(dialog.contentItem, "whatsNew.scrollBar");
            const notes = findChild(dialog.contentItem, "whatsNew.notes");
            verify(bar && notes, "the scroll bar and the notes exist");
            tryVerify(() => bar.visible && bar.width > 0, 5000, "all changes scroll, so the bar shows");
            const notesRight = notes.mapToItem(root, notes.width, 0).x;
            const barLeft = bar.mapToItem(root, 0, 0).x;
            verify(notesRight <= barLeft, `the text ends at ${notesRight}, left of the bar at ${barLeft}`);
            dialog.close();
            tryVerify(() => !dialog.visible, 10000);
        }

        function test_feedback_fields_end_left_of_the_scroll_bar() {
            form.open();
            tryVerify(() => form.opened, 10000);
            const bar = findChild(form.contentItem, "feedback.scrollBar");
            const body = findChild(form.contentItem, "feedback.body");
            verify(bar && body, "the scroll bar and the form's body exist");
            tryVerify(() => bar.visible && bar.width > 0, 5000, "the short window scrolls the form, so the bar shows");
            const bodyRight = body.mapToItem(root, body.width, 0).x;
            const barLeft = bar.mapToItem(root, 0, 0).x;
            verify(bodyRight <= barLeft, `the fields end at ${bodyRight}, left of the bar at ${barLeft}`);
            form.close();
            tryVerify(() => !form.visible, 10000);
        }
    }
}
