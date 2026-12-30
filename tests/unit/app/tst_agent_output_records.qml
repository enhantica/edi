// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest
import AgentOutputReading 1.0

// The runtime prints one JSON object per line. A line with a method and an id is a request to edi, one with a method
// alone is an event, and one with an id and either a result or an error answers a request of edi. The expected
// signals follow from these rules; the failure texts are pins of what edi says today.
TestCase {
    name: "AgentOutputRecords"

    readonly property string ended: "failed The official agent process ended. Unfinished work was interrupted."
    readonly property string unreadable: "failed The official agent response is not a valid protocol object."
    readonly property string shape: "failed The official agent event has an invalid shape."
    readonly property string nesting: "failed The official agent response has unsupported JSON nesting."
    readonly property string identity: "failed The official agent request identity is invalid or duplicated."
    readonly property string unasked: "failed The official agent reply does not match an outstanding request."

    Component {
        id: peers

        AgentOutputPeer {}
    }

    function expectSignals(records, ending, firstAction, expected) {
        const peer = createTemporaryObject(peers, this);
        verify(peer);
        verify(peer.start(records, ending, firstAction), "The stand-in starts" + peer.processEnd);
        tryCompare(peer, "done", true, 20000);
        compare(peer.log, expected, "The stand-in produces the expected signals" + peer.processEnd);
    }

    // An event whose own object and params are the first two levels, with `levels` lists inside each other below them.
    function nested(levels) {
        return "{\"method\":\"deep\",\"params\":{\"a\":" + "[".repeat(levels) + "]".repeat(levels) + "}}\n";
    }

    function test_records_data() {
        return [
            {
                tag: "in order",
                records: "{\"method\":\"one\",\"params\":{\"a\":1}}\n{\"method\":\"two\"}\n{\"id\":\"@account\",\"result\":{\"b\":2}}\n",
                shown: "event one {\"a\":1}\nevent two {}\nreply account/read {\"result\":{\"b\":2}}\n" + ended
            },
            {
                tag: "error reply",
                records: "{\"id\":\"@account\",\"error\":{\"code\":5}}\n",
                shown: "reply account/read {\"error\":{\"code\":5}}\n" + ended
            },
            {
                tag: "requests",
                records: "{\"id\":\"7\",\"method\":\"ask\",\"params\":{\"a\":1}}\n{\"id\":7,\"method\":\"ask\"}\n",
                shown: "request \"7\" ask {\"a\":1}\nrequest 7 ask {}\n" + ended
            },
            {
                tag: "blank lines",
                records: "\n \t\r\n{\"method\":\"one\"}\n\n",
                shown: "event one {}\n" + ended
            },
            {
                tag: "line without an end",
                records: "{\"method\":\"one\"}\n{\"method\":\"two\"}",
                shown: "event one {}\n" + ended
            },
            {
                // Longer than one read of 65536 bytes. The params are {"text":"..."}: 11 characters and the text.
                tag: "long line",
                records: "{\"method\":\"long\",\"params\":{\"text\":\"" + "x".repeat(200000) + "\"}}\n{\"method\":\"two\"}\n",
                shown: "event long 200011 characters\nevent two {}\n" + ended
            },
            {
                // The limit is 64 levels.
                tag: "64 levels",
                records: nested(62),
                shown: "event deep {\"a\":" + "[".repeat(62) + "]".repeat(62) + "}\n" + ended
            },
            {
                tag: "65 levels",
                records: nested(63) + "{\"method\":\"two\"}\n",
                shown: nesting
            },
            {
                // Brackets in a text are no levels, also after an escaped quotation mark.
                tag: "brackets in a text",
                records: "{\"method\":\"one\",\"params\":{\"a\":\"\\\"" + "[".repeat(70) + "\"}}\n",
                shown: "event one {\"a\":\"\\\"" + "[".repeat(70) + "\"}\n" + ended
            },
            {
                tag: "no JSON",
                records: "{\"method\":\"one\"}\nhello\n{\"method\":\"two\"}\n",
                shown: "event one {}\n" + unreadable
            },
            {
                tag: "a list",
                records: "[1]\n",
                shown: unreadable
            },
            {
                tag: "method is a number",
                records: "{\"method\":1}\n",
                shown: shape
            },
            {
                tag: "params are a list",
                records: "{\"method\":\"one\",\"params\":[]}\n",
                shown: shape
            },
            {
                tag: "request without a name",
                records: "{\"id\":\"\",\"method\":\"ask\"}\n",
                shown: identity
            },
            {
                tag: "request with a fraction",
                records: "{\"id\":1.5,\"method\":\"ask\"}\n",
                shown: identity
            },
            {
                tag: "same request twice",
                records: "{\"id\":7,\"method\":\"ask\"}\n{\"id\":7,\"method\":\"ask\"}\n",
                shown: "request 7 ask {}\n" + identity
            },
            {
                tag: "reply to nothing",
                records: "{\"id\":\"another\",\"result\":{}}\n",
                shown: unasked
            },
            {
                tag: "reply twice",
                records: "{\"id\":\"@account\",\"result\":{}}\n{\"id\":\"@account\",\"result\":{}}\n",
                shown: "reply account/read {\"result\":{}}\n" + unasked
            },
            {
                tag: "reply with both",
                records: "{\"id\":\"@account\",\"result\":{},\"error\":{}}\n",
                shown: unasked
            },
            {
                tag: "reply with neither",
                records: "{\"id\":\"@account\"}\n",
                shown: unasked
            },
            {
                // edi gave the usage up when it asked for the account: its answer is read once and shows nothing.
                tag: "late usage",
                records: "{\"id\":\"@usage\",\"result\":{}}\n{\"id\":\"@account\",\"result\":{}}\n{\"id\":\"@usage\",\"result\":{}}\n",
                shown: "reply account/read {\"result\":{}}\n" + unasked
            },
            {
                tag: "late usage with neither",
                records: "{\"id\":\"@usage\"}\n",
                shown: "failed The official agent late optional reply is malformed."
            }
        ];
    }
    function test_records(data) {
        if (Qt.platform.os === "windows")
            skip("The program is a shell script");
        expectSignals(data.records, "exit 0", "", data.shown);
    }

    // The guard passes on how the program ended; what it printed before is still read first.
    function test_end_data() {
        return [
            {
                tag: "exit code",
                ending: "exit 3",
                shown: "event one {}\nfailed The official agent process ended with exit code 3. Unfinished work was interrupted."
            },
            {
                tag: "signal",
                ending: "kill -9 $$",
                shown: "event one {}\nfailed The official agent was stopped by the system (signal 9)."
            },
            {
                tag: "missing program",
                ending: "",
                shown: "failed The official agent could not be started by the system."
            }
        ];
    }
    function test_end(data) {
        if (Qt.platform.os === "windows")
            skip("The program is a shell script");
        expectSignals("{\"method\":\"one\"}\n", data.ending, "", data.shown);
    }

    function test_ended_by_a_receiver_data() {
        const kinds = [
            {
                tag: "event",
                record: "{\"method\":\"one\"}\n",
                shown: "event one {}"
            },
            {
                tag: "request",
                record: "{\"id\":7,\"method\":\"ask\"}\n",
                shown: "request 7 ask {}"
            },
            {
                tag: "reply",
                record: "{\"id\":\"@account\",\"result\":{}}\n",
                shown: "reply account/read {\"result\":{}}"
            },
            {
                tag: "failure",
                record: "hello\n",
                shown: unreadable
            },
            {
                tag: "end",
                record: "",
                shown: ended
            }
        ];
        const rows = [];
        for (const action of ["delete", "retire"])
            for (const kind of kinds)
                rows.push({
                    tag: action + " in " + kind.tag,
                    action: action,
                    records: kind.record + (kind.record === "" ? "" : "{\"method\":\"two\"}\n"),
                    shown: kind.shown
                });
        return rows;
    }
    // A receiver may delete or retire the connection inside a signal: nothing is reported after that.
    function test_ended_by_a_receiver(data) {
        if (Qt.platform.os === "windows")
            skip("The program is a shell script");
        expectSignals(data.records, "exit 0", data.action, data.shown);
    }
}
