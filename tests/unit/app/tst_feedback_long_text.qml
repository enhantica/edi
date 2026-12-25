// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest

import edi.app

// A message over the feedback service's limit is never cut: the form names the limit and keeps Send off (ADR-0063).
Item {
    id: root

    width: 1200
    height: 900

    property var sent: []

    FeedbackDialog {
        id: form

        roomWidth: root.width
        parent: root
        endpoint: "https://feedback.invalid/feedback"
        transport: (url, payload, completed) => {
            root.sent.push(payload.text);
            completed(201, "", "{\"number\":1}");
        }
    }

    TestCase {
        name: "FeedbackLongText"
        when: windowShown

        function cleanup() {
            form.close();
            tryVerify(() => !form.visible, 5000, "The form closes");
            findChild(form, "feedback.text").text = "";
            root.sent = [];
        }
        function test_a_text_over_the_limit_is_refused_and_kept() {
            const text = "a".repeat(20000) + "z";
            form.openAs("feedback", "", text);
            tryVerify(() => form.opened, 5000, "The form opens");
            compare(findChild(form, "feedback.send").enabled, false, "A text over the limit cannot be sent");
            const error = findChild(form, "feedback.text.error");
            verify(error !== null && error.visible, "The form shows why");
            verify(error.text.includes("20000"), "The reason names the limit");
            mouseClick(findChild(form, "feedback.send"));
            compare(root.sent.length, 0, "Nothing is sent");
            compare(findChild(form, "feedback.text").text, text, "The whole text is kept");
            findChild(form, "feedback.text").text = text.slice(1);
            compare(error.visible, false, "The reason goes once the text fits");
            compare(findChild(form, "feedback.send").enabled, true, "A text that fits can be sent");
        }
        function test_a_text_at_the_limit_is_sent_whole() {
            const text = "a".repeat(19999) + "z";
            form.openAs("feedback", "", text);
            tryVerify(() => form.opened, 5000, "The form opens");
            mouseClick(findChild(form, "feedback.send"));
            tryVerify(() => form.sent, 5000, "A text at the limit is sent");
            compare(root.sent, [text], "It is sent whole");
        }
    }
}
