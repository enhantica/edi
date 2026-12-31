// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest

import edi.app

// Closing the form while a message is on its way does not stop it: the form says later what became of it, an unchanged
// draft is neither kept as unsent nor sent twice, and nothing the user has written since is lost (ADR-0063).
Item {
    id: root

    width: 1200
    height: 900

    // What was handed to the service, each `payload` and `completed`, answered by the test.
    property var posts: []

    FeedbackDialog {
        id: form

        roomWidth: root.width
        parent: root
        endpoint: "https://feedback.invalid/feedback"
        transport: (url, payload, completed) => root.posts.push({
                "payload": payload,
                "completed": completed
            })
    }

    TestCase {
        name: "FeedbackCloseWhileSending"
        when: windowShown

        function file(name, data) {
            return {
                "name": name,
                "type": "text/plain",
                "size": 4,
                "data": data
            };
        }
        function button(name) {
            return findChild(form, `feedback.${name}`);
        }
        function text() {
            return findChild(form, "feedback.text").text;
        }
        function close() {
            mouseClick(button("cancel"));
            tryVerify(() => !form.visible, 5000, "The form closes");
        }
        function reopen() {
            form.openAs("feedback", "");
            tryVerify(() => form.opened, 5000, "The form opens");
        }
        function answer(post, status) {
            post.completed(status, "", JSON.stringify({
                "number": 1,
                "attached": (post.payload.attachments ?? []).map(sent => sent.name)
            }));
        }
        // A message sent, and its form closed before the answer.
        function sendAndClose() {
            form.openAs("feedback", "", "the message", [file("lbco.cif", "ZGF0YQ==")]);
            tryVerify(() => form.opened, 5000, "The form opens");
            mouseClick(button("send"));
            compare(root.posts.length, 1, "One message is on its way");
            compare(findChild(form, "feedback.status").text, "Sending...", "The form says that it is sending");
            close();
        }
        function late() {
            const label = findChild(form, "feedback.late");
            return label !== null && label.visible ? label.text : "";
        }

        function cleanup() {
            for (const post of root.posts)
                answer(post, 500);
            root.posts = [];
            form.close();
            tryVerify(() => !form.visible, 5000, "The form closes");
            reopen();
            form.close();
            tryVerify(() => !form.visible, 5000, "The form closes");
            form.attachedFiles = [];
            findChild(form, "feedback.text").text = "";
        }

        function test_sent_after_closing() {
            sendAndClose();
            answer(root.posts.pop(), 201);
            reopen();
            compare(text(), "", "the sent message is no draft any more");
            compare(form.attachedFiles.length, 0, "The files that were sent leave the draft");
            compare(late(), "Your last message was sent. Thank you!", "The form says that the message was sent");
            compare(button("send").visible, true, "A new message can be written");
            // Said once.
            close();
            reopen();
            compare(late(), "", "The result is said once");
        }
        function test_the_same_message_is_not_sent_twice() {
            sendAndClose();
            reopen();
            compare(text(), "the message", "The text stays while it is being sent");
            compare(button("send").enabled, false, "The same message cannot be sent twice");
            compare(findChild(form, "feedback.status").text, "Sending...", "The form still says that it is sending");
            mouseClick(button("send"));
            compare(root.posts.length, 1, "No second message leaves");
            answer(root.posts.pop(), 201);
            compare(text(), "", "The sent text leaves the draft");
            compare(late(), "Your last message was sent. Thank you!", "The form says that the message was sent");
            verify(form.visible, "The reopened form stays open");
        }
        function test_a_changed_draft_is_kept() {
            sendAndClose();
            reopen();
            verify(findChild(form, "feedback.text").enabled, "The draft can be edited while the message is on its way");
            findChild(form, "feedback.text").text = "the message, and more";
            compare(button("send").enabled, true, "A changed draft can be sent");
            answer(root.posts.pop(), 201);
            compare(text(), "the message, and more", "The changed text is kept");
            compare(form.attachedFiles.length, 1, "The changed draft keeps its file");
            compare(late(), "Your last message was sent. Thank you!", "The form says that the first message was sent");
        }
        function test_another_file_of_the_same_name_is_kept() {
            sendAndClose();
            reopen();
            form.attachedFiles = [file("lbco.cif", "ZWxzZQ==")];
            answer(root.posts.pop(), 201);
            compare(text(), "the message", "A draft with another file keeps its text");
            compare(form.attachedFiles.map(kept => kept.data), ["ZWxzZQ=="], "The new file is kept");
        }
        function test_not_sent_after_closing_data() {
            return [
                {
                    tag: "refused",
                    status: 500,
                    said: "Your last message was not sent: 500."
                },
                {
                    tag: "no connection",
                    status: 0,
                    said: "Your last message was not sent: no connection to the feedback service."
                }
            ];
        }
        function test_not_sent_after_closing(data) {
            sendAndClose();
            answer(root.posts.pop(), data.status);
            reopen();
            compare(text(), "the message", "A message that was not sent keeps its text");
            compare(form.attachedFiles.length, 1, "A message that was not sent keeps its file");
            compare(late(), data.said, "The form says why it was not sent");
            compare(button("copyReport").visible, true, "The report can be copied");
            compare(button("send").enabled, true, "The message can be sent again");
        }
        function test_a_second_message_while_the_first_is_on_its_way() {
            sendAndClose();
            reopen();
            findChild(form, "feedback.text").text = "another message";
            mouseClick(button("send"));
            compare(root.posts.map(post => post.payload.text), ["the message", "another message"], "Both messages leave, each with its own text");
            answer(root.posts.shift(), 500);
            compare(text(), "another message", "The first answer leaves the second message alone");
            compare(button("send").enabled, false, "The second message is still on its way");
            answer(root.posts.shift(), 201);
            compare(form.sent, true, "The second message is sent");
            compare(late(), "Your last message was not sent: 500.", "The form still says that the first was not sent");
            compare(button("copyReport").visible, true, "The first report can be copied");
        }
    }
}
