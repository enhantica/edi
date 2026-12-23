#include <doctest/doctest.h>

#include <string>
#include <utility>
#include <vector>

#include "edi/assistant.hpp"
#include "json.hpp"

// The events below are written by hand after the published lifecycle of a streamed response: an
// item is added at an output position, its content or arguments grow by deltas, the item is done,
// and one terminal event ends the response. The expected values follow from that text alone.

namespace {
using J = edi::json::Value;

struct Conversation {
    std::vector<J> published;
    edi::assistant::OpenAiStream stream{
        "turn-1", "request-1",
        [this](const std::string& text) { published.push_back(edi::json::parse(text)); }};

    edi::assistant::Reply send(const std::string& event) {
        return stream.feed("data: " + event + "\n\n");
    }
    std::string field(std::size_t index, const char* name) const {
        return published.at(index).at(name).string(name);
    }
};

const std::string kProviderError = R"({"type":"error"})";
const std::string kCallAdded =
    R"({"type":"response.output_item.added","output_index":0,"item":{"id":"fc_1",)"
    R"("type":"function_call","call_id":"call_1","name":"read","arguments":""}})";
const std::string kMessageAdded =
    R"({"type":"response.output_item.added","output_index":0,"item":{"id":"msg_1",)"
    R"("type":"message","role":"assistant","status":"in_progress","content":[]}})";
const std::string kEmptyMessageDone =
    R"({"type":"response.output_item.done","output_index":0,"item":{"id":"msg_1",)"
    R"("type":"message","role":"assistant","status":"completed","content":[]}})";

std::string part_added(const std::string& item, const std::string& part) {
    return R"({"type":"response.content_part.added","item_id":")" + item +
           R"(","output_index":0,"content_index":0,"part":)" + part + "}";
}

struct Refused {
    std::string reason;
    std::vector<std::string> accepted;
    std::string event;
};

void check_refused(const Refused& example, const std::string& code) {
    Conversation talk;
    for (const auto& event : example.accepted)
        REQUIRE_MESSAGE(talk.send(event).ok, example.reason << ": the events before it are valid");
    const auto reply = talk.send(example.event);
    CHECK_MESSAGE(!reply.ok, example.reason);
    CHECK_MESSAGE(reply.code == code, example.reason);
    CHECK_MESSAGE(!talk.send(kProviderError).ok,
                  example.reason << ": a refused stream stays refused");
    CHECK_MESSAGE(talk.published.empty(), example.reason << ": nothing is published");
}
}  // namespace

TEST_CASE("Streamed tool calls are published in output order after the response completes") {
    Conversation talk;
    const std::string first =
        R"({"id":"fc_2","type":"function_call","call_id":"call_2","name":"read",)"
        R"("arguments":"{\"plan_id\":\"plan-7\",\"rows\":3}","status":"completed"})";
    const std::string second =
        R"({"id":"fc_1","type":"function_call","call_id":"call_1","name":"plot",)"
        R"("arguments":"{}","status":"completed"})";
    const std::vector<std::string> events{
        R"({"type":"response.output_item.added","output_index":0,"item":{"id":"fc_2",)"
        R"("type":"function_call","call_id":"call_2","name":"read","arguments":""}})",
        R"({"type":"response.function_call_arguments.delta","item_id":"fc_2",)"
        R"("output_index":0,"delta":"{\"plan_id\":\"plan-7\","})",
        R"({"type":"response.function_call_arguments.delta","item_id":"fc_2",)"
        R"("output_index":0,"delta":"\"rows\":3}"})",
        R"({"type":"response.function_call_arguments.done","item_id":"fc_2",)"
        R"("output_index":0,"arguments":"{\"plan_id\":\"plan-7\",\"rows\":3}"})",
        R"({"type":"response.output_item.done","output_index":0,"item":)" + first + "}",
        R"({"type":"response.output_item.done","output_index":1,"item":)" + second + "}"};
    for (const auto& event : events) REQUIRE_MESSAGE(talk.send(event).ok, event);
    CHECK_MESSAGE(talk.published.empty(), "No call may run before the whole response is complete");

    const std::string completed =
        R"({"type":"response.completed","response":{"id":"resp_1",)"
        R"("status":"completed","output":[)" +
        first + "," + second + "]}}";
    REQUIRE_MESSAGE(talk.send(completed).ok, "The response completes with the items it streamed");
    REQUIRE_MESSAGE(talk.published.size() == 3, "Two calls and the end of the turn");
    CHECK_MESSAGE(talk.field(0, "type") == "tool_call", "The calls come before the end");
    CHECK_MESSAGE(talk.field(0, "call_id") == "call_2", "The call at position 0 comes first");
    CHECK_MESSAGE(talk.field(0, "name") == "read", "The call keeps its name");
    CHECK_MESSAGE(talk.field(0, "plan_id") == "plan-7", "The plan id stands beside the arguments");
    const auto& arguments = talk.published[0].at("arguments").object("arguments");
    REQUIRE_MESSAGE(arguments.size() == 1, "The plan id is not an argument of the tool");
    CHECK_MESSAGE(arguments[0].first == "rows", "The other argument keeps its name");
    CHECK_MESSAGE(arguments[0].second.number("rows") == 3.0, "The other argument keeps its value");
    CHECK_MESSAGE(talk.field(1, "call_id") == "call_1", "The call at position 1 comes second");
    CHECK_MESSAGE(talk.field(2, "type") == "turn_finished", "The end of the turn comes last");
    CHECK_MESSAGE(talk.field(2, "status") == "completed", "The turn is complete");
    CHECK_MESSAGE(talk.field(2, "turn_id") == "turn-1", "The end names the turn");
    CHECK_MESSAGE(talk.field(2, "request_id") == "request-1", "The end names the request");
    CHECK_MESSAGE(talk.stream.finish().ok, "The stream has ended");
}

TEST_CASE("Streamed refusal text is shown and ends the turn as failed") {
    Conversation talk;
    const std::string part = R"({"type":"refusal","refusal":"I cannot"})";
    const std::string item =
        R"({"id":"msg_1","type":"message","role":"assistant","status":"completed","content":[)" +
        part + "]}";
    const std::vector<std::string> events{
        kMessageAdded,
        part_added("msg_1", R"({"type":"refusal","refusal":""})"),
        R"({"type":"response.refusal.delta","item_id":"msg_1","output_index":0,)"
        R"("content_index":0,"delta":"I can"})",
        R"({"type":"response.refusal.delta","item_id":"msg_1","output_index":0,)"
        R"("content_index":0,"delta":"not"})",
        R"({"type":"response.refusal.done","item_id":"msg_1","output_index":0,)"
        R"("content_index":0,"refusal":"I cannot"})",
        R"({"type":"response.content_part.done","item_id":"msg_1","output_index":0,)"
        R"("content_index":0,"part":)" +
            part + "}",
        R"({"type":"response.output_item.done","output_index":0,"item":)" + item + "}",
        R"({"type":"response.completed","response":{"status":"completed","output":[)" + item +
            "]}}"};
    for (const auto& event : events) REQUIRE_MESSAGE(talk.send(event).ok, event);
    REQUIRE_MESSAGE(talk.published.size() == 3, "Two pieces of text and the end of the turn");
    CHECK_MESSAGE(talk.field(0, "text") == "I can", "The first piece is shown as it came");
    CHECK_MESSAGE(talk.field(1, "text") == "not", "The second piece is shown as it came");
    CHECK_MESSAGE(talk.field(2, "type") == "turn_finished", "The end of the turn comes last");
    CHECK_MESSAGE(talk.field(2, "status") == "failed", "A refusal is not a completed turn");
}

TEST_CASE("Streamed reasoning text is kept but not shown") {
    Conversation talk;
    const std::string item =
        R"({"id":"rs_1","type":"reasoning","summary":[],)"
        R"("content":[{"type":"reasoning_text","text":"Think"}]})";
    const std::vector<std::string> events{
        R"({"type":"response.output_item.added","output_index":0,)"
        R"("item":{"id":"rs_1","type":"reasoning","summary":[]}})",
        part_added("rs_1", R"({"type":"reasoning_text","text":""})"),
        R"({"type":"response.reasoning_text.delta","item_id":"rs_1","output_index":0,)"
        R"("content_index":0,"delta":"Think"})",
        R"({"type":"response.reasoning_text.done","item_id":"rs_1","output_index":0,)"
        R"("content_index":0,"text":"Think"})",
        R"({"type":"response.output_item.done","output_index":0,"item":)" + item + "}"};
    for (const auto& event : events) REQUIRE_MESSAGE(talk.send(event).ok, event);
    CHECK_MESSAGE(talk.published.empty(), "Reasoning is not part of the answer");
    const auto output = edi::json::parse(talk.stream.output()).array("output");
    REQUIRE_MESSAGE(output.size() == 1, "The reasoning item is kept for the next request");
    CHECK_MESSAGE(output[0].at("content").array("content").at(0).at("text").string("text") ==
                      "Think",
                  "The kept item holds its whole text");
}

TEST_CASE("A content part announced twice shows its first text once") {
    Conversation talk;
    const auto announced =
        part_added("msg_1", R"({"type":"output_text","text":"Hel","annotations":[]})");
    REQUIRE_MESSAGE(talk.send(kMessageAdded).ok, "The message starts");
    REQUIRE_MESSAGE(talk.send(announced).ok, "The part starts with text");
    REQUIRE_MESSAGE(talk.send(announced).ok, "The same announcement again is harmless");
    REQUIRE_MESSAGE(talk.published.size() == 1, "The text is shown once");
    CHECK_MESSAGE(talk.field(0, "type") == "text_delta", "The text is part of the answer");
    CHECK_MESSAGE(talk.field(0, "text") == "Hel", "The text is shown as it came");
    const auto changed =
        part_added("msg_1", R"({"type":"output_text","text":"Hal","annotations":[]})");
    CHECK_MESSAGE(talk.send(changed).code == "edi.assistant.invalid_argument",
                  "A different announcement of the same part is refused");
}

TEST_CASE("Each terminal event gives the turn its status") {
    const std::vector<std::pair<std::string, std::string>> endings{
        {R"({"type":"response.failed"})", "failed"},
        {kProviderError, "failed"},
        {R"({"type":"response.incomplete"})", "interrupted"},
        {R"({"type":"response.completed","response":{"status":"completed","output":[]}})",
         "completed"}};
    for (const auto& ending : endings) {
        const auto& event = ending.first;
        Conversation talk;
        REQUIRE_MESSAGE(talk.send(event).ok, event);
        REQUIRE_MESSAGE(talk.published.size() == 1, event);
        CHECK_MESSAGE(talk.field(0, "type") == "turn_finished", event);
        CHECK_MESSAGE(talk.field(0, "status") == ending.second, event);
        CHECK_MESSAGE(talk.send("[DONE]").ok, event << ": the closing marker may follow");
        CHECK_MESSAGE(talk.stream.finish().ok, event);
        CHECK_MESSAGE(!talk.send(event).ok, event << ": no second end is accepted");
        CHECK_MESSAGE(talk.published.size() == 1, event);
    }
}

TEST_CASE("A response that ends before its parts are complete is interrupted") {
    const std::string completed =
        R"({"type":"response.completed","response":{"status":"completed","output":[]}})";
    check_refused({"The closing marker before a terminal event", {}, "[DONE]"},
                  "edi.assistant.interrupted");
    check_refused({"A completed response without its output",
                   {},
                   R"({"type":"response.completed","response":{"status":"completed"}})"},
                  "edi.assistant.invalid_argument");
    check_refused({"A completed event whose response failed",
                   {},
                   R"({"type":"response.completed","response":{"status":"failed","output":[]}})"},
                  "edi.assistant.provider_error");
    check_refused({"A completed response that leaves out an unfinished call",
                   {kCallAdded},
                   completed},
                  "edi.assistant.invalid_argument");
    check_refused({"A completed response with an unfinished call",
                   {},
                   R"({"type":"response.completed","response":{"status":"completed","output":[)"
                   R"({"id":"fc_1","type":"function_call","call_id":"call_1","name":"read",)"
                   R"("arguments":"{}","status":"incomplete"}]}})"},
                  "edi.assistant.interrupted");
}

TEST_CASE("Streamed items that contradict earlier ones are refused") {
    const std::string done_call =
        R"({"type":"response.function_call_arguments.done","item_id":"fc_1",)"
        R"("output_index":0,"arguments":"{}"})";
    const std::vector<Refused> examples{
        {"Another item at a taken position",
         {kCallAdded},
         R"({"type":"response.output_item.added","output_index":0,"item":{"id":"fc_2",)"
         R"("type":"function_call","call_id":"call_2","name":"read","arguments":""}})"},
        {"An item that changes its type",
         {kMessageAdded},
         R"({"type":"response.output_item.added","output_index":0,)"
         R"("item":{"id":"msg_1","type":"reasoning","summary":[]}})"},
        {"An item that changes its position",
         {kEmptyMessageDone},
         R"({"type":"response.output_item.done","output_index":1,"item":{"id":"msg_1",)"
         R"("type":"message","role":"assistant","status":"completed","content":[]}})"},
        {"A finished item that changes",
         {kEmptyMessageDone},
         R"({"type":"response.output_item.done","output_index":0,"item":{"id":"msg_1",)"
         R"("type":"message","role":"assistant","status":"incomplete","content":[]}})"},
        {"A finished item that starts again", {kEmptyMessageDone}, kMessageAdded},
        {"A call id used by two items",
         {kCallAdded},
         R"({"type":"response.output_item.added","output_index":1,"item":{"id":"fc_2",)"
         R"("type":"function_call","call_id":"call_1","name":"read","arguments":""}})"},
        {"A call that changes its name",
         {kCallAdded},
         R"({"type":"response.output_item.added","output_index":0,"item":{"id":"fc_1",)"
         R"("type":"function_call","call_id":"call_1","name":"plot","arguments":""}})"},
        {"A call of another namespace",
         {},
         R"({"type":"response.output_item.added","output_index":0,"item":{"id":"fc_1",)"
         R"("type":"function_call","namespace":"other","call_id":"call_1","name":"read"}})"},
        {"A call that changes its first arguments",
         {kCallAdded},
         R"({"type":"response.output_item.added","output_index":0,"item":{"id":"fc_1",)"
         R"("type":"function_call","call_id":"call_1","name":"read","arguments":"{}"}})"},
        {"A finished message without its started part",
         {kMessageAdded,
          part_added("msg_1", R"({"type":"output_text","text":"","annotations":[]})")},
         kEmptyMessageDone},
        {"Arguments of an unknown call", {}, done_call},
        {"Arguments after the arguments are done",
         {kCallAdded, done_call},
         R"({"type":"response.function_call_arguments.delta","item_id":"fc_1",)"
         R"("output_index":0,"delta":" "})"},
        {"Text for a part that has not started",
         {kMessageAdded},
         R"({"type":"response.output_text.delta","item_id":"msg_1","output_index":0,)"
         R"("content_index":0,"delta":"Hello"})"}};
    for (const auto& example : examples) check_refused(example, "edi.assistant.invalid_argument");
}
