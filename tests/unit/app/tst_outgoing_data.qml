// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest
import OutgoingDataReference 1.0

// What the assistant is sent of a result. The expected values are written by hand: a listed member is sent
// unchanged, any other is left out, and a result that contradicts itself is refused.
TestCase {
    name: "OutgoingData"

    function changed(source, changes) {
        return Object.assign({}, source, changes);
    }
    function without(source, member) {
        const copy = Object.assign({}, source);
        delete copy[member];
        return copy;
    }
    function actionRefusal() {
        return {status: "refused", action_error: "project_required", action_field: "project", complete: false};
    }
    function recipeRefusal() {
        return {status: "refused", refusal_field: "wavelength", refusal_reason: "finite_number_required"};
    }
    function structureRefusal() {
        return {status: "refused", refusal_field: "mapped_structure", refusal_reason: "object_required",
                refusal_guidance: OutgoingData.guidance()};
    }
    function stoppedFit() {
        return {status: "error", adopted: false, converged: false, fit_reason: "unanchored_cw_dilation"};
    }
    function plainValues() {
        return {status: "complete", message: "Größe \"a\"", points: 12, reduced_chi_square: 1.5, saved: false,
                shown: true, native_actions: ["fit", "undo"], project: {id: "p"}, files: [{id: "f", bytes: 3}, {id: "g"}],
                misfit: [{worst_peaks: [{positions: [1.5, 2]}]}]};
    }

    function test_listed_members_are_sent_unchanged_data() {
        return [
            {tag: "plain values", source: plainValues(), code: ""},
            {tag: "empty lists", source: {status: "complete", files: [], native_actions: []}, code: ""},
            {tag: "null values", source: {status: "complete", message: null, points: null, saved: null, project: null,
                                          files: null, native_actions: null}, code: ""},
            {tag: "action refusal", source: actionRefusal(), code: "refused"},
            {tag: "superseded action of completed work",
             source: {status: "complete", action_error: "operation_superseded", action_field: "fit", complete: true}, code: ""},
            {tag: "unconfirmed control of unfinished work",
             source: {status: "unconfirmed", action_error: "control_commit_unconfirmed", action_field: "parameter",
                      complete: false}, code: "uncertain"},
            {tag: "recipe refusal", source: recipeRefusal(), code: "refused"},
            {tag: "mapped structure refusal", source: structureRefusal(), code: "refused"},
            {tag: "stopped fit", source: stoppedFit(), code: "unavailable"}
        ];
    }
    function test_listed_members_are_sent_unchanged(row) {
        const expected = changed(row.source, {schema: "edi.assistant.outgoing/1"});
        if (row.code !== "")
            expected.code = row.code;
        const sent = OutgoingData.sent(row.source);
        verify(!sent.refused, "The result is sent");
        compare(sent.data, expected, "Every listed member is sent with its value");
        compare(sent.size, sent.wire, "The announced size is the length of the JSON text");
    }

    function test_other_members_are_left_out() {
        const sent = OutgoingData.sent({status: "complete", folder: "/data", files: [{id: "f", folder: "/data"}],
                                        project: {id: "p", folder: "/data"}});
        verify(!sent.refused, "The result is sent");
        compare(sent.data, {schema: "edi.assistant.outgoing/1", status: "complete", files: [{id: "f"}], project: {id: "p"}},
                "A member that is not listed is left out at every depth");
        compare(sent.size, sent.wire, "The announced size does not count what is left out");
    }

    function test_auto_fit_report_keeps_only_the_declared_fields() {
        const note = {title: "Held at 0", text: "Peak broadening X", serious: false, paths: ["bank.x"]};
        const step = {number: 1, mark: "held", text: "Peak broadening", chi_square: "1.20", reason: "X held"};
        const sent = OutgoingData.sent({status: "complete", report: {
            fitting_mode: "joint", debug: "report only",
            notes: [changed(note, {debug: "note only"})],
            steps: [changed(step, {debug: "step only"})]
        }});
        verify(!sent.refused, "The typed Auto fit report can be sent");
        compare(sent.data.report, {fitting_mode: "joint", notes: [note], steps: [step]},
                "Auto fit sends the mode, notes and steps without unknown fields at any of their levels");
        compare(sent.size, sent.wire, "Report size counts exactly the fields sent");
    }

    function test_result_code_data() {
        return [
            {tag: "refused", source: {status: "refused"}, code: "refused"},
            {tag: "unavailable", source: {status: "unavailable"}, code: "unavailable"},
            {tag: "error", source: {status: "error"}, code: "unavailable"},
            {tag: "cancelled", source: {status: "cancelled"}, code: "cancelled"},
            {tag: "interrupted", source: {status: "interrupted"}, code: "cancelled"},
            {tag: "superseded", source: {status: "superseded"}, code: "cancelled"},
            {tag: "unconfirmed", source: {status: "unconfirmed"}, code: "uncertain"},
            {tag: "applied unconfirmed", source: {status: "applied_unconfirmed"}, code: "uncertain"},
            {tag: "uncertain", source: {status: "complete", uncertain: true}, code: "uncertain"},
            {tag: "complete", source: {status: "complete"}, code: undefined},
            {tag: "no status", source: {}, code: undefined},
            {tag: "too large", source: {status: "refused", code: "input_capacity"}, code: "resource_exhausted"},
            {tag: "changed source", source: {status: "refused", code: "source_changed"}, code: "input_changed"},
            {tag: "other policy", source: {status: "refused", code: "policy_mismatch"}, code: "policy_mismatch"},
            {tag: "listed reason", source: {status: "refused", code: "request_stale"}, code: "request_stale"},
            {tag: "last listed reason", source: {status: "unavailable", code: "input_staging"}, code: "input_staging"},
            {tag: "busy", source: {status: "busy", code: "calculation_busy"}, code: "calculation_busy"},
            {tag: "busy without a listed reason", source: {status: "busy", code: "my own words"}, code: undefined},
            {tag: "refused without a listed reason", source: {status: "refused", code: "my own words"}, code: "refused"},
            {tag: "listed reason of an uncertain result",
             source: {status: "refused", code: "request_stale", uncertain: true}, code: "refused"}
        ];
    }
    function test_result_code(row) {
        const sent = OutgoingData.sent(row.source);
        verify(!sent.refused, "The result is sent");
        compare(sent.data.code, row.code, "The code follows from the status and the listed reason");
        compare(sent.size, sent.wire, "The announced size counts the code once");
    }

    function test_unlisted_words_and_wrong_kinds_are_refused_data() {
        const action = actionRefusal(), recipe = recipeRefusal(), structure = structureRefusal(), fit = stoppedFit();
        const plain = plainValues(), other = "my own words";
        return [
            {tag: "action error", source: changed(action, {action_error: other})},
            {tag: "action error of another list", source: changed(action, {action_error: "project"})},
            {tag: "action error as a number", source: changed(action, {action_error: 1})},
            {tag: "action error null", source: changed(action, {action_error: null})},
            {tag: "action field", source: changed(action, {action_field: other})},
            {tag: "action field of another list", source: changed(action, {action_field: "project_required"})},
            {tag: "action field null", source: changed(action, {action_field: null})},
            {tag: "recipe field", source: changed(recipe, {refusal_field: other})},
            {tag: "recipe field of another list", source: changed(recipe, {refusal_field: "finite_number_required"})},
            {tag: "recipe field as a number", source: changed(recipe, {refusal_field: 1})},
            {tag: "recipe field null", source: changed(recipe, {refusal_field: null})},
            {tag: "recipe reason", source: changed(recipe, {refusal_reason: other})},
            {tag: "recipe reason of another list", source: changed(recipe, {refusal_reason: "wavelength"})},
            {tag: "recipe reason null", source: changed(recipe, {refusal_reason: null})},
            {tag: "guidance", source: changed(structure, {refusal_guidance: other})},
            {tag: "guidance with one more letter",
             source: changed(structure, {refusal_guidance: OutgoingData.guidance() + "."})},
            {tag: "guidance null", source: changed(structure, {refusal_guidance: null})},
            {tag: "fit reason", source: changed(fit, {fit_reason: other})},
            {tag: "fit reason null", source: changed(fit, {fit_reason: null})},
            {tag: "selected text null", source: changed(plain, {selected_text: null})},
            {tag: "text as a number", source: changed(plain, {message: 1})},
            {tag: "number as text", source: changed(plain, {points: "12"})},
            {tag: "yes or no as a number", source: changed(plain, {saved: 0})},
            {tag: "object as a list", source: changed(plain, {project: []})},
            {tag: "list as an object", source: changed(plain, {files: {}})},
            {tag: "list with a text for an object", source: changed(plain, {files: ["f"]})},
            {tag: "list of texts with a number", source: changed(plain, {native_actions: ["fit", 1]})},
            {tag: "list of numbers with a text",
             source: changed(plain, {misfit: [{worst_peaks: [{positions: [1.5, "2"]}]}]})}
        ];
    }
    function test_unlisted_words_and_wrong_kinds_are_refused(row) {
        verify(OutgoingData.sent(row.source).refused, "Nothing of the result is sent");
    }

    function test_contradictions_are_refused_data() {
        const action = actionRefusal(), recipe = recipeRefusal(), structure = structureRefusal(), fit = stoppedFit();
        const rows = [
            {tag: "action error alone", source: without(action, "action_field")},
            {tag: "action field alone", source: without(action, "action_error")},
            {tag: "recipe field alone", source: without(recipe, "refusal_reason")},
            {tag: "recipe reason alone", source: without(recipe, "refusal_field")},
            {tag: "guidance alone", source: {status: "refused", refusal_guidance: OutgoingData.guidance()}},
            {tag: "guidance on another field", source: changed(structure, {refusal_field: "wavelength"})},
            {tag: "guidance without a refusal", source: changed(structure, {status: "error"})},
            {tag: "guidance after a step", source: changed(structure, {steps_completed: 1})},
            {tag: "fit reason without an error", source: changed(fit, {status: "refused"})},
            {tag: "fit reason of an adopted fit", source: changed(fit, {adopted: true})},
            {tag: "fit reason of a converged fit", source: changed(fit, {converged: true})},
            {tag: "fit reason without adopted", source: without(fit, "adopted")},
            {tag: "fit reason without converged", source: without(fit, "converged")}
        ];
        for (const done of ["applied", "published", "adopted", "committed", "saved", "reopened", "active", "removed",
                            "complete", "presentation_complete", "converged", "uncertain"]) {
            const change = {};
            change[done] = true;
            rows.push({tag: "guidance with " + done, source: changed(structure, change)});
        }
        for (const error of ["workflow_page_unavailable", "main_sidebar_unavailable", "extra_sidebar_unavailable",
                             "control_delivery_unconfirmed", "control_commit_unconfirmed", "manual_input_pending"])
            rows.push({tag: error + " of completed work", source: changed(action, {action_error: error, complete: true})});
        return rows;
    }
    function test_contradictions_are_refused(row) {
        verify(OutgoingData.sent(row.source).refused, "Nothing of the result is sent");
    }
}
