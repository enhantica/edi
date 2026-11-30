// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtTest

import edi.app

// Attach files is a short link at the right of the log box's row, its detail in a tooltip, inside the form; a 201 that
// does not confirm the attached files says they were not attached, never a plain success.
Item {
    id: root

    width: 1200
    height: 900

    property string answerText: "{}"

    FeedbackDialog {
        id: form

        roomWidth: root.width
        parent: root
        endpoint: "https://feedback.invalid/feedback"
        transport: (url, payload, completed) => completed(201, "", root.answerText)
    }

    TestCase {
        name: "FeedbackAttachRow"
        when: windowShown

        function file(name) {
            return {
                "name": name,
                "type": "text/plain",
                "size": 4,
                "data": "ZGF0YQ=="
            };
        }
        function status() {
            return findChild(form, "feedback.status").text;
        }
        // The test app's session holds other cases' conversations, so each case states its own work report: none here.
        function open(files) {
            form.openAs("problem", "", "not a project directory", files);
            tryVerify(() => form.opened);
            form.takeWorkReport("");
        }
        function cleanup() {
            form.close();
            tryVerify(() => !form.visible);
        }

        function test_attach_link_shares_the_log_row_and_fits() {
            open([]);
            const link = findChild(form, "feedback.files.add");
            const include = findChild(form, "feedback.include");
            verify(link.visible);
            compare(link.text, "Attach files");
            verify(link.ToolTip.text.indexOf("up to 5 files, 5 MB each, 10 MB in total") >= 0, link.ToolTip.text);
            verify(link.ToolTip.text.indexOf("dropped on the form") >= 0);
            const linkAt = link.mapToItem(form.contentItem, 0, 0);
            const includeAt = include.mapToItem(form.contentItem, 0, 0);
            verify(Math.abs((linkAt.y + link.height / 2) - (includeAt.y + include.height / 2)) <= 2, "the same row");
            verify(linkAt.x > includeAt.x + include.width, "at the right");
            verify(linkAt.x + link.width <= form.contentItem.width + 1, "not cut off");
        }
        // Attach AI work report is a check box directly below the log box, in the same style (owner, 2026-11-29).
        function test_work_report_box_below_the_log_box() {
            open([]);
            const report = findChild(form, "feedback.workReport");
            const include = findChild(form, "feedback.include");
            verify(findChild(form, "feedback.files.workReport") === null, "the old link is gone");
            compare(report.visible, ApplicationInfo.assistantBuilt);
            if (!report.visible)
                return;
            compare(report.text, "Attach AI work report");
            const reportAt = report.mapToItem(form.contentItem, 0, 0);
            const includeAt = include.mapToItem(form.contentItem, 0, 0);
            verify(Math.abs(reportAt.x - includeAt.x) <= 1, "the same left edge");
            verify(reportAt.y >= includeAt.y + include.height - 1, "below the log box");
        }
        // No report in this run: unchecked and disabled, nothing extra sent.
        function test_no_work_report_unchecked_and_disabled() {
            open([]);
            form.takeWorkReport("");
            const report = findChild(form, "feedback.workReport");
            verify(!report.checked && !report.enabled);
            compare(form.sentFiles.length, 0);
            verify(findChild(form, "feedback.note").text.indexOf("AI work report") < 0);
        }
        // A report: checked and enabled, sent as work-report.json, named in the note and in what will be sent, and no
        // attached-file line of its own.
        function test_work_report_checked_and_sent() {
            open([]);
            form.takeWorkReport("{\"report\": 1}");
            const report = findChild(form, "feedback.workReport");
            verify(report.checked && report.enabled);
            compare(form.sentFiles.map(file => file.name), ["work-report.json"]);
            compare(form.attachedFiles.length, 0);
            verify(findChild(form, "feedback.note").text.indexOf("the AI work report are sent") >= 0);
            verify(form.payloadText.indexOf("work-report.json") >= 0, form.payloadText.slice(0, 400));
            mouseClick(report);
            verify(!report.checked);
            compare(form.sentFiles.length, 0);
            verify(form.payloadText.indexOf("work-report.json") < 0);
        }
        // The text attachment the box sends: the name, the UTF-8 size and base64 data; nothing for empty text.
        function test_text_attachment_is_a_file() {
            const file = ApplicationInfo.textAttachment("work-report.json", "{\"a\":\"\u00e9\"}");
            compare(file.name, "work-report.json");
            compare(file.type, "application/json");
            compare(file.size, 10);
            compare(file.data, "eyJhIjoiw6kifQ==");  // base64 of the UTF-8 bytes, computed outside the app
            compare(ApplicationInfo.textAttachment("work-report.json", "").name, "");
        }
        function test_unconfirmed_files_are_said_not_attached() {
            root.answerText = JSON.stringify({
                "number": 55
            });
            open([file("hrpt.xye"), file("lbco.cif")]);
            mouseClick(findChild(form, "feedback.send"));
            tryVerify(() => form.sent);
            verify(status().indexOf("hrpt.xye, lbco.cif were not attached") >= 0, status());
        }
        function test_partly_confirmed_files_name_the_missing_one() {
            root.answerText = JSON.stringify({
                "number": 56,
                "attached": ["lbco.cif"]
            });
            open([file("hrpt.xye"), file("lbco.cif")]);
            mouseClick(findChild(form, "feedback.send"));
            tryVerify(() => form.sent);
            verify(status().indexOf("hrpt.xye was not attached") >= 0, status());
        }
        function test_confirmed_files_are_a_plain_success() {
            root.answerText = JSON.stringify({
                "number": 57,
                "attached": ["hrpt.xye", "lbco.cif"]
            });
            open([file("hrpt.xye"), file("lbco.cif")]);
            mouseClick(findChild(form, "feedback.send"));
            tryVerify(() => form.sent);
            compare(status(), "Your message was sent. Thank you!");
        }
        function test_no_files_needs_no_confirmation() {
            root.answerText = JSON.stringify({
                "number": 58
            });
            open([]);
            mouseClick(findChild(form, "feedback.send"));
            tryVerify(() => form.sent);
            compare(status(), "Your message was sent. Thank you!");
        }
    }
}
