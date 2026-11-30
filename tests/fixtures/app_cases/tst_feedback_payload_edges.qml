// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest

import "../../../app/feedback/Payload.js" as Payload

// The payload builder's edges: text that is not UTF-8, the whole log beside its preview.
TestCase {
    name: "FeedbackPayloadEdges"

    function base64Of(bytes) {
        return Payload.bytesBase64(bytes);
    }
    function textOf(file) {
        return Payload.utf8Text(Payload.base64Bytes(file.data));
    }

    function test_where_a_message_comes_from_is_always_sent() {
        const report = {
            "version": "26.18",
            "commit": "abc",
            "crysta": "def",
            "qt": "6.10",
            "os": "Linux 6",
            "graphics": "opengl"
        };
        const short = Payload.appLines(report, "linux", false);
        compare(JSON.stringify(short), JSON.stringify({
            "source": "desktop app",
            "version": "26.18",
            "platform": "Linux"
        }), "the short lines");
        const unticked = Payload.buildPayload("problem", "x", false, short, "# app: 1\nlog\n", "", "", null, "", []);
        compare(JSON.stringify(unticked.app), JSON.stringify(short), "sent with the box unticked");
        verify(unticked.log === undefined, "the log stays behind the box");
        const full = Payload.appLines(report, "wasm", true);
        compare(full.source, "web app");
        compare(full.platform, "WebAssembly");
        compare(Object.keys(full).join(","), "source,version,platform,commit,crysta,qt,os,graphics", "the system lines follow");
        const ticked = Payload.buildPayload("problem", "x", true, full, "# app: 1\nlog\n", "", "", null, "", []);
        compare(ticked.app.os, "Linux 6");
        verify(ticked.log !== undefined, "the log goes with the box");
        compare(Payload.appLines(report, "osx", false).platform, "macOS");
        compare(Payload.appLines(report, "windows", false).platform, "Windows");
    }
    function test_a_user_named_like_a_label_keeps_the_labels() {
        const report = {
            "version": "26.18",
            "commit": "abc",
            "crysta": "def",
            "qt": "6.10",
            "os": "Linux 6 at /home/linux",
            "graphics": "opengl"
        };
        for (const user of ["desktop", "linux", "app"]) {
            const lines = Payload.appLines(report, "linux", true);
            const sent = Payload.buildPayload("problem", "x", false, lines, "", "/home/" + user, user, null, "", []).app;
            compare(sent.source, "desktop app", `${user}: the source`);
            compare(sent.platform, "Linux", `${user}: the platform`);
            compare(sent.version, "26.18", `${user}: the version`);
            const likes = Payload.likesPayload("yes", "", "/home/" + user, user, lines).app;
            compare(likes.source, "desktop app", `${user}: the likes source`);
            compare(likes.platform, "Linux", `${user}: the likes platform`);
        }
        const scrubbed = Payload.buildPayload("problem", "x", true, Payload.appLines(report, "linux", true), "", "/home/linux", "linux", null, "", []).app;
        verify(scrubbed.os.indexOf("/home/linux") < 0, `the system line is still scrubbed: ${scrubbed.os}`);
    }
    function test_bytes_that_are_not_utf8_become_replacement_characters() {
        const cases = [[[0x61, 0xf4, 0xbf, 0xbf, 0xbf, 0x62], "past U+10FFFF"], [[0x61, 0xed, 0xa0, 0x80, 0x62], "a surrogate"], [[0x61, 0xe0, 0x80, 0xaf, 0x62], "an overlong form"], [[0x61, 0xe2, 0x82], "cut short at the end"]];
        for (const [bytes, what] of cases) {
            const payload = Payload.buildPayload("problem", "x", false, null, "", "", "", null, "", [
                {
                    "name": "a.txt",
                    "type": "text/plain",
                    "size": bytes.length,
                    "data": base64Of(bytes)
                }
            ]);
            const text = textOf(payload.attachments[0]);
            verify(text.startsWith("a�"), `${what}: ${JSON.stringify(text)}`);
            verify(text.indexOf("�") > 0, what);
        }
        compare(Payload.utf8Text([0xf0, 0x9f, 0x98, 0x80]), "\u{1F600}", "a valid four-byte character stays");
    }
    function test_a_cut_log_preview_goes_with_the_whole_log() {
        const log = "# app: 1\n" + "a line of the run\n".repeat(5000);
        const payload = Payload.buildPayload("problem", "x", true, {}, log, "", "", null, "", []);
        verify(payload.log.length <= Payload.maxLogCharacters, "the preview fits the body");
        compare(payload.fullLog, log, "the whole log beside it");
        verify(Payload.wireText(payload, true).indexOf("attached as log.txt") > 0, "the preview names it");
        verify(Payload.wireText(payload, true).length < log.length, "and does not show it twice");
        const short = Payload.buildPayload("problem", "x", true, {}, "# app: 1\nshort\n", "", "", null, "", []);
        compare(short.fullLog, undefined, "a log that fits needs no copy");
    }
    function test_a_201_without_the_whole_log_is_named() {
        verify(Payload.logUnconfirmed('{"number":7,"logAttached":false}'));
        verify(!Payload.logUnconfirmed('{"number":7}'));
    }
    // A screenshot: typing rebuilds the payload on every letter, so the same files are encoded once and the
    // preview names their bytes instead of printing them.
    function test_attached_bytes_are_encoded_once_and_named_in_the_preview() {
        const bytes = [];
        for (let i = 0; i < 300000; ++i)
            bytes.push(i % 251);
        const files = [
            {
                "name": "screen.png",
                "type": "image/png",
                "size": bytes.length,
                "data": base64Of(bytes)
            }
        ];
        const first = Payload.buildPayload("problem", "a", false, null, "", "", "", null, "", files);
        const second = Payload.buildPayload("problem", "ab", false, null, "", "", "", null, "", files);
        verify(first.attachments === second.attachments, "the same files are not encoded again");
        compare(second.attachments[0].data, files[0].data);
        const preview = Payload.wireText(second, true);
        verify(preview.indexOf(files[0].data.slice(0, 64)) < 0, "the preview does not print the bytes");
        verify(preview.indexOf("300000 bytes") > 0, "it names them");
        verify(Payload.wireText(second, false).indexOf(files[0].data) > 0, "the wire text carries them");
        const other = files.slice();
        verify(Payload.buildPayload("problem", "a", false, null, "", "", "", null, "", other).attachments !== first.attachments, "another list is encoded");
    }
}
