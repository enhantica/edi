// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest
import AssistantOutputReading 1.0

// What the app reads from an assistant: one JSON object per line, and how the program ended. A shell script stands in
// for the assistant. The expected records are the lines each script prints; the texts are the ones shown today.
TestCase {
    name: "AssistantProcessOutput"

    readonly property string ended: "The assistant process ended. Unfinished work was interrupted."
    readonly property string overLimit: "The assistant sent a record over the size limit."

    AssistantOutputReader { id: reader }

    function exitCode(code) {
        return "The assistant process ended with exit code " + code + ". Unfinished work was interrupted.";
    }
    function runOne(script, recordBytes) {
        const result = reader.run("/bin/sh", [script], recordBytes)[0];
        verify(result.started, "The script is started" + result.processEnd);
        return result;
    }

    function test_each_whole_line_is_one_record_data() {
        return [
            {tag: "two lines", script: "printf '{\"a\":1}\\n{\"b\":2}\\n'", records: "{\"a\":1}|{\"b\":2}"},
            {tag: "blank lines between", script: "printf '{\"a\":1}\\n\\n \\t\\r\\n{\"b\":2}\\n'",
             records: "{\"a\":1}|{\"b\":2}"},
            {tag: "a line in two parts", script: "printf '{\"a\":'; sleep 0.3; printf '1}\\n'", records: "{\"a\":1}"},
            {tag: "a last line without its end", script: "printf '{\"a\":1}\\n{\"b\":2}'", records: "{\"a\":1}"},
            {tag: "no line", script: "exit 0", records: ""}
        ];
    }
    function test_each_whole_line_is_one_record(row) {
        const result = runOne(row.script, 1000);
        compare(result.records, row.records, "Every whole line that is not blank is one record, in order" + result.processEnd);
        compare(result.end, ended, "The end of the program is told once" + result.processEnd);
        verify(!result.overLimit, "No record was over the limit" + result.processEnd);
    }

    // The limit is 8 bytes without the line end: {"a":12} has 8 and {"b":123} has 9.
    function test_a_record_over_the_limit_ends_the_reading_data() {
        return [
            {tag: "at the limit", script: "printf '{\"a\":12}\\n{\"c\":12}\\n'", records: "{\"a\":12}|{\"c\":12}", over: false},
            {tag: "over the limit", script: "printf '{\"a\":12}\\n{\"b\":123}\\n{\"c\":12}\\n'", records: "{\"a\":12}", over: true},
            {tag: "over the limit without its end", script: "printf '{\"a\":12}\\n{\"b\":1234'", records: "{\"a\":12}", over: true}
        ];
    }
    function test_a_record_over_the_limit_ends_the_reading(row) {
        const result = runOne(row.script, 8);
        compare(result.records, row.records, "Nothing is read from the first record over the limit on" + result.processEnd);
        compare(result.end, row.over ? overLimit : ended, "The cause is told once" + result.processEnd);
        compare(result.overLimit, row.over, "A record over the limit is a limit of the app" + result.processEnd);
    }

    // 15 is the number of the TERM signal.
    function test_the_end_names_its_cause_data() {
        return [
            {tag: "exit code", program: "/bin/sh", script: "exit 3", end: exitCode(3)},
            {tag: "signal", program: "/bin/sh", script: "kill -TERM $$",
             end: "The assistant was stopped by the system (signal 15)."},
            {tag: "missing program", program: "/nonexistent/assistant", script: "",
             end: "The assistant could not be started by the system."}
        ];
    }
    function test_the_end_names_its_cause(row) {
        const result = reader.run(row.program, [row.script], 1000)[0];
        verify(result.started, "The start is attempted" + result.processEnd);
        compare(result.end, row.end, "The end names its cause" + result.processEnd);
        compare(result.records, "", "Nothing was read" + result.processEnd);
    }

    function test_diagnostics_are_no_records() {
        const result = runOne("printf 'one\\ntwo' >&2; printf '{\"a\":1}\\n'", 1000);
        // Qt may add a warning of its own about the locale before them.
        verify(result.notes.endsWith("one|two"), "Each diagnostic line is passed on, the last one without its end too" + result.processEnd);
        compare(result.records, "{\"a\":1}", "The diagnostics are not read as records" + result.processEnd);
    }

    function test_a_second_start_begins_afresh() {
        const results = reader.run("/bin/sh", ["printf 'left'; printf 'over' >&2; exit 3", "printf '{\"a\":1}\\n'; exit 4"], 1000);
        compare(results.length, 2, "Both scripts were run");
        compare(results[0].records, "", "The first script ends no line" + results[0].processEnd);
        compare(results[0].end, exitCode(3), "The first end has the first exit code" + results[0].processEnd);
        verify(results[1].started, "The second script is started after the first has ended" + results[1].processEnd);
        compare(results[1].records, "{\"a\":1}", "Nothing is left of the first script's output" + results[1].processEnd);
        verify(!results[1].notes.includes("over"), "Nothing is left of the first script's diagnostics" + results[1].processEnd);
        compare(results[1].end, exitCode(4), "The second end has the second exit code" + results[1].processEnd);
    }
}
