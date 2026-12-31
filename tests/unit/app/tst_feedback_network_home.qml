// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest

import "../../../app/feedback/Payload.js" as Payload

// A home folder on a network share (\\server\share\Users\name) leaves the text whole, however it is written.
TestCase {
    name: "FeedbackNetworkHome"

    readonly property string home: "\\\\FileServer\\staff\\Users\\anna"

    function test_the_server_and_share_do_not_stay_data() {
        return [
            {"tag": "backslashes", "text": "open \\\\fileserver\\staff\\Users\\anna\\data\\a.cif", "sent": "open ~\\data\\a.cif"},
            {"tag": "slashes", "text": "open //fileserver/staff/Users/" + "anna/data/a.cif", "sent": "open ~/data/a.cif"},
            {"tag": "mixed", "text": "open \\/fileserver/staff\\Users/anna\\data", "sent": "open ~\\data"},
            {"tag": "capitals", "text": "OPEN \\\\FILESERVER\\STAFF\\USERS\\ANNA\\D", "sent": "OPEN ~\\D"},
            {"tag": "percent", "text": "p=%5C%5Cfileserver%5Cstaff%5CUsers%5Canna%5Cx", "sent": "p=~%5Cx"},
            {"tag": "percent small", "text": "p=%5c%5cfileserver%5cstaff%5cusers%5canna%5cx", "sent": "p=~%5cx"},
            {"tag": "percent twice", "text": "p=%255C%255Cfileserver%255Cstaff%255CUsers%255Canna%255Cx", "sent": "p=~%255Cx"},
            {"tag": "json", "text": "{\"p\":\"\\\\\\\\fileserver\\\\staff\\\\Users\\\\anna\\\\d\"}", "sent": "{\"p\":\"~\\\\d\"}"},
            {"tag": "file url", "text": "file://fileserver/staff/Users/" + "anna/d.cif", "sent": "file:~/d.cif"},
            {"tag": "file url five", "text": "file://///fileserver/staff/Users/" + "anna/d.cif", "sent": "file:~/d.cif"},
            {"tag": "long form", "text": "\\\\?\\UNC\\fileserver\\staff\\Users\\anna\\d", "sent": "\\\\?\\UNC~\\d"},
            {"tag": "alone", "text": "home is \\\\fileserver\\staff\\Users\\anna", "sent": "home is ~"}
        ];
    }
    function test_the_server_and_share_do_not_stay(data) {
        compare(Payload.redact(data.text, home, "anna"), data.sent);
    }
    function test_other_paths_stay() {
        const kept = "see \\\\fileserver\\staff\\Users\\bob\\d and \\\\fileserver\\other\\x and a//b";
        compare(Payload.redact(kept, home, "anna"), kept);
        compare(Payload.redact("file:///home/" + "anna/x", "/home/anna", ""), "file:///~/x", "a local home as before");
        compare(Payload.redact("C:\\\\Users\\\\anna\\\\x", "C:\\Users\\anna", ""), "~\\\\x", "a drive home as before");
    }
    // A long row of slashes or backslashes is scanned once, not once per character.
    function test_a_long_row_of_separators_is_quick() {
        const row = "/".repeat(160000);
        const start = Date.now();
        compare(Payload.redact(row, home, "anna"), row);
        verify(Date.now() - start < 2000, `took ${Date.now() - start} ms`);
    }
}
