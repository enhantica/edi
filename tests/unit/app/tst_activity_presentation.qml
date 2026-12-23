// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest
import edi.app

// What a step of the assistant shows (ApplicationInfo.assistantActivityPresentation), asked by hand without a
// message row. Without an assistant every native action is named "Work on the current project".
TestCase {
    name: "ActivityPresentation"
    readonly property string unconfirmed: "The result could not be confirmed. Inspect the project before continuing."
    readonly property string applied: "Changes were made, but completion could not be confirmed."

    function shown(kind, status, payload) {
        return ApplicationInfo.assistantActivityPresentation(kind, status, payload, null);
    }
    function outcome(kind, status, payload, state, explanation, key) {
        const step = shown(kind, status, payload);
        const label = kind + " " + status + " " + JSON.stringify(payload);
        compare(step.state, state, label);
        compare(step.explanation, explanation, label);
        compare(step.outcomeKey, key, label);
    }

    function test_the_kind_of_a_row_names_it_before_its_payload() {
        const captions = {
            error: "Assistant error", plan: "Review work plan", question: "Assistant question",
            tool: "Project action", trial: "Review fit trial"
        };
        for (const kind in captions) {
            const step = shown(kind, "completed", {type: "commandExecution", commandCategory: "read"});
            compare(step.caption, captions[kind]);
            verify(!step.commandActivity && !step.decisionActivity && !step.summarizedActivity, kind);
        }
    }
    function test_the_type_of_a_step_names_it() {
        const captions = {
            dynamicToolCall: "Work on the current project", fileChange: "Update files",
            webSearch: "Search the web", mcpToolCall: "Use external tool",
            collabAgentToolCall: "Coordinate assistant task", plan: "Update work plan",
            ediOutcome: "Report project action"
        };
        for (const type in captions) {
            const step = shown("activity", "completed", {type: type});
            compare(step.caption, captions[type]);
            verify(step.summarizedActivity && !step.commandActivity && !step.decisionActivity, type);
        }
        const other = shown("activity", "completed", {type: "unknown"});
        compare(other.caption, "Perform assistant action");
        verify(!other.summarizedActivity);
    }
    function test_a_command_is_named_by_its_category() {
        const captions = {
            read: "Read files", listFiles: "Listed files", search: "Searched files", other: "Ran command"
        };
        for (const category in captions) {
            const step = shown("activity", "completed", {type: "commandExecution", commandCategory: category});
            compare(step.caption, captions[category]);
            verify(step.commandActivity && step.summarizedActivity, category);
        }
    }
    function test_a_requested_decision_is_named_before_the_command() {
        const payload = {type: "commandExecution", commandCategory: "read", decision: "deny", item_id: "item-1"};
        const step = shown("activity", "completed", payload);
        compare(step.caption, "Review requested action");
        verify(step.decisionActivity && step.commandActivity && step.summarizedActivity);
        payload.item_id = 1;
        compare(shown("activity", "completed", payload).caption, "Read files");
    }
    function test_repeated_reads_say_how_many_there_were() {
        const captions = ["Work on the current project", "Work on the current project",
                          "Work on the current project (2 times)", "Work on the current project (3 times)"];
        for (let steps = 0; steps < captions.length; ++steps) {
            const step = shown("activity", "completed", {type: "dynamicToolCall", steps: steps});
            compare(step.caption, captions[steps]);
            compare(step.nativeCaption, "Work on the current project");
        }
    }
    function test_the_status_of_a_row_is_its_state() {
        outcome("activity", "completed", {}, "completed", "Completed", "success");
        outcome("activity", "failed", {}, "failed", "Failed", "failed");
        outcome("activity", "refused", {}, "refused", "Refused", "refused");
        outcome("activity", "declined", {}, "declined", "Declined", "refused");
        outcome("activity", "interrupted", {}, "interrupted", "Stopped", "stopped");
        outcome("activity", "in_progress", {}, "in_progress", "In progress", "notConverged");
        outcome("activity", "inProgress", {}, "unconfirmed", unconfirmed, "notConverged");
        outcome("activity", "", {}, "unconfirmed", unconfirmed, "notConverged");
    }
    function test_a_command_needs_its_own_status_to_agree() {
        const command = status => ({type: "commandExecution", status: status});
        outcome("activity", "completed", command("completed"), "completed", "Completed", "success");
        outcome("activity", "failed", command("failed"), "failed", "Failed", "failed");
        outcome("activity", "declined", command("declined"), "declined", "Declined", "refused");
        outcome("activity", "interrupted", command("interrupted"), "interrupted", "Stopped", "stopped");
        outcome("activity", "in_progress", command("inProgress"), "in_progress", "In progress", "notConverged");
        outcome("activity", "completed", command("inProgress"), "unconfirmed", unconfirmed, "notConverged");
        outcome("activity", "completed", command("failed"), "unconfirmed", unconfirmed, "notConverged");
        outcome("activity", "refused", command("refused"), "unconfirmed", unconfirmed, "notConverged");
    }
    function test_an_unconfirmed_native_outcome_explains_the_step() {
        const native = status => ({nativeOutcome: {status: status}});
        outcome("activity", "completed", native("applied_unconfirmed"), "unconfirmed", applied, "notConverged");
        outcome("error", "failed", native("unconfirmed"), "unconfirmed", unconfirmed, "notConverged");
        outcome("activity", "failed", native("failed"), "failed", "Failed", "failed");
        // A command keeps the state its two statuses agree on; only the explanation follows the native outcome.
        const command = {type: "commandExecution", status: "completed", nativeOutcome: {status: "applied_unconfirmed"}};
        outcome("activity", "completed", command, "completed", applied, "success");
        command.nativeOutcome.status = "unconfirmed";
        outcome("activity", "completed", command, "completed", unconfirmed, "success");
    }
}
