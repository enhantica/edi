// SPDX-License-Identifier: BSD-3-Clause
#include <doctest/doctest.h>

#include <cstddef>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include "edi/assistant.hpp"
#include "edi/background_estimate.hpp"
#include "edi/edit.hpp"
#include "edi/io.hpp"
#include "edi/parameter_walk.hpp"
#include "json.hpp"

// The refusal codes pin today's protocol: "edi.assistant." and the word of the refusal.

namespace {
using J = edi::json::Value;
using A = edi::json::Array;
using O = edi::json::Object;
using edi::assistant::Reply;
namespace fs = std::filesystem;

fs::path repo() {
    return fs::path(__FILE__).parent_path().parent_path().parent_path().parent_path();
}

edi::Project powder_project() {
    auto project = edi::load_project(
        (repo() / "tests/fixtures/background_estimate/projects/fitted-auto-polynomial").string());
    edi::set_background_estimate_mode(project.experiment(), "auto");
    return project;
}

std::string cell_a_path(edi::Project& project) {
    std::string path;
    for (const auto& entry : edi::parameter_entries(project))
        if (entry.parameter == &project.structure().cell.length_a) path = entry.path;
    REQUIRE_FALSE_MESSAGE(path.empty(), "The fixture must list the cell length a");
    return path;
}

// Plays the window and the provider around one controller. No project is open unless a test
// attaches one.
struct Conversation {
    std::vector<J> requests;
    std::vector<J> events;
    unsigned applies = 0;
    std::string connection_id = "first-connection";
    edi::work::Worker worker{[](edi::work::Delivery delivery) { delivery(); }};
    edi::assistant::Controller controller;

    Conversation()
        : controller(worker,
                     edi::assistant::Hooks{[&](const std::string& event) {
                                               events.push_back(edi::json::parse(event));
                                           },
                                           [&](const std::string& request) {
                                               requests.push_back(edi::json::parse(request));
                                           },
                                           [&](const edi::Edit& edit, bool) {
                                               try {
                                                   edit();
                                                   ++applies;
                                                   return std::string{};
                                               } catch (const std::exception& error) {
                                                   return std::string(error.what());
                                               }
                                           },
                                           [] { return std::uint64_t{100}; },
                                           {}}) {}

    static J model(const std::string& id, const std::string& effort) {
        return O{{"id", id},
                 {"display_name", "Test model"},
                 {"efforts", A{effort}},
                 {"attachment_types", A{}}};
    }

    Reply connect(const std::string& id, const std::string& status, A models) {
        return controller.provider_event(edi::json::write(O{{"schema", "edi.assistant/1"},
                                                            {"type", "connection"},
                                                            {"connection_id", id},
                                                            {"status", status},
                                                            {"capabilities", std::move(models)}}));
    }

    Reply command(const std::string& type, O fields = {}) {
        fields.emplace_back("schema", "edi.assistant/1");
        fields.emplace_back("type", type);
        return controller.user_command(edi::json::write(fields));
    }

    Reply send(const std::string& text, const std::string& effort = "high") {
        return command("message", O{{"text", text},
                                    {"connection_id", connection_id},
                                    {"model", "gpt-6.1-sol"},
                                    {"effort", effort}});
    }

    // Connects a provider and sends one message: a turn is open.
    void start() {
        REQUIRE_MESSAGE(connect(connection_id, "ready", A{model("gpt-6.1-sol", "high")}).ok,
                        "The provider must connect");
        REQUIRE_MESSAGE(send("First message").ok, "The first message must open a turn");
        REQUIRE_MESSAGE(requests.size() == 1, "The first message must send one request");
    }

    // An event of the provider that belongs to the last request.
    Reply answer_request(const std::string& type, O fields) {
        fields.emplace_back("schema", "edi.assistant/1");
        fields.emplace_back("type", type);
        fields.emplace_back("connection_id", connection_id);
        fields.emplace_back("turn_id", requests.back().at("turn_id"));
        fields.emplace_back("request_id", requests.back().at("request_id"));
        return controller.provider_event(edi::json::write(fields));
    }

    Reply delta(const std::string& text) {
        return answer_request("text_delta", O{{"text", text}});
    }

    Reply finish(const std::string& status) {
        return answer_request("turn_finished", O{{"status", status}});
    }

    Reply call(const std::string& id, const std::string& name, J arguments, std::uint64_t revision,
               const std::string& plan = {}) {
        O fields{{"call_id", id},
                 {"name", name},
                 {"project_id", controller.revision().project_id},
                 {"revision", std::to_string(revision)},
                 {"arguments", std::move(arguments)}};
        if (!plan.empty()) fields.emplace_back("plan_id", plan);
        return answer_request("tool_call", std::move(fields));
    }

    static J choice(const std::string& text) {
        return O{{"text", text},
                 {"options", A{O{{"id", "a"}, {"label", "A"}, {"description", "The first"}},
                               O{{"id", "b"}, {"label", "B"}, {"description", "The second"}}}},
                 {"recommended", "a"},
                 {"allow_free_text", false}};
    }

    // Asks a question of two options and returns the question's id.
    std::string ask() {
        const auto asked = call("call-1", "ask_question", choice("Which one?"), 0);
        REQUIRE_MESSAGE(asked.ok, "A question of two options must be accepted");
        return edi::json::parse(asked.value).at("question_id").string("question_id");
    }

    Reply reply_to(const std::string& question, const std::string& text) {
        return command("answer", O{{"question_id", question}, {"answer", text}});
    }

    std::size_t count(const std::string& type) const {
        std::size_t found = 0;
        for (const auto& event : events)
            if (event.at("type").string("type") == type) ++found;
        return found;
    }
};

bool refused(const Reply& reply, const std::string& word) {
    return !reply.ok && reply.code == "edi.assistant." + word;
}

J plan_over(const std::string& path) {
    return O{{"summary", "One value"},
             {"groups", A{O{{"id", "values"}, {"paths", A{path}}}}},
             {"budget", O{{"max_trials", 1}, {"max_iterations", 1}, {"max_elapsed_ms", 1000}}},
             {"objective", O{{"absolute_tolerance", 0.0}, {"relative_tolerance", 0.0}}}};
}
}  // namespace

TEST_CASE("Assistant answer picks an offered option and continues the turn") {
    Conversation chat;
    chat.start();
    const auto question = chat.ask();
    REQUIRE_MESSAGE(chat.finish("completed").ok, "The response with the question must end");
    CHECK_MESSAGE(refused(chat.delta("late"), "interrupted"),
                  "Text after the end of the response must be refused");
    CHECK_MESSAGE(refused(chat.reply_to(question, "c"), "invalid_argument"),
                  "An option that was not offered must be refused");
    CHECK_MESSAGE(chat.requests.size() == 1, "The turn must wait for the answer");

    const auto answered = chat.reply_to(question, "b");
    REQUIRE_MESSAGE(answered.ok, "An offered option must be accepted");
    const auto value = edi::json::parse(answered.value);
    CHECK(value.at("question_id").string("question_id") == question);
    CHECK(value.at("answer").string("answer") == "b");
    CHECK(value.at("selected_option_id").string("selected_option_id") == "b");
    REQUIRE_MESSAGE(chat.requests.size() == 2, "The answer must continue the turn");
    CHECK_MESSAGE(chat.requests[1].at("turn_id").string("turn_id") ==
                      chat.requests[0].at("turn_id").string("turn_id"),
                  "The answer must stay in the same turn");

    const auto repeated = chat.reply_to(question, "b");
    CHECK_MESSAGE((repeated.ok && repeated.value == answered.value),
                  "The same answer again must give the same reply");
    CHECK_MESSAGE(refused(chat.reply_to(question, "a"), "invalid_argument"),
                  "A different second answer must be refused");
    CHECK_MESSAGE(chat.requests.size() == 2, "A repeated answer must send nothing");
}

TEST_CASE("Assistant answer takes free text where the question allows it") {
    Conversation chat;
    chat.start();
    const auto asked = chat.call("call-1", "ask_question",
                                 O{{"text", "What is the sample?"},
                                   {"options", A{}},
                                   {"recommended", J(nullptr)},
                                   {"allow_free_text", true}},
                                 0);
    REQUIRE_MESSAGE(asked.ok, "A question of free text must be accepted");
    const auto question = edi::json::parse(asked.value).at("question_id").string("question_id");
    CHECK_MESSAGE(refused(chat.reply_to(question, "  "), "invalid_argument"),
                  "A blank answer must be refused");
    const auto answered = chat.reply_to(question, "Two phases");
    REQUIRE_MESSAGE(answered.ok, "Free text must be accepted");
    CHECK_MESSAGE(edi::json::parse(answered.value).at("selected_option_id").is_null(),
                  "Free text selects no option");
}

TEST_CASE("Assistant tool call with a known call ID is answered from the first call") {
    Conversation chat;
    chat.start();
    const auto question = chat.ask();
    const auto results = chat.count("tool_result");
    const auto repeated =
        chat.call("call-1", "ask_question", Conversation::choice("Which one?"), 0);
    REQUIRE_MESSAGE(repeated.ok, "The same call again must give the first reply");
    CHECK(edi::json::parse(repeated.value).at("question_id").string("question_id") == question);
    CHECK_MESSAGE(chat.count("tool_result") == results, "A repeated call must publish nothing");
    CHECK_MESSAGE(
        refused(chat.call("call-1", "ask_question", Conversation::choice("Another?"), 0),
                "invalid_argument"),
        "A known call ID with other content must be refused");
    CHECK_MESSAGE(refused(chat.call("call-2", "inspect_project", O{}, 0), "busy"),
                  "Another tool must wait for the answer");
}

TEST_CASE("Assistant text parts of one response make one history row") {
    Conversation chat;
    chat.start();
    REQUIRE_MESSAGE(chat.delta("Hel").ok, "The first part must be accepted");
    REQUIRE_MESSAGE(chat.delta("lo").ok, "The second part must be accepted");
    CHECK_MESSAGE(chat.count("message_delta") == 2, "Each part must be shown as it comes");
    REQUIRE_MESSAGE(chat.finish("completed").ok, "The response must end");
    REQUIRE_MESSAGE(chat.send("Second message").ok, "The next message must be accepted");
    const auto& history = chat.requests.back().at("history").array("history");
    REQUIRE_MESSAGE(history.size() == 3, "Message, response, message");
    CHECK(history[0].at("text").string("text") == "First message");
    CHECK(history[1].at("role").string("role") == "assistant");
    CHECK(history[1].at("text").string("text") == "Hello");
    CHECK(history[2].at("text").string("text") == "Second message");
}

TEST_CASE("Assistant provider events of another request are refused") {
    Conversation chat;
    chat.start();
    const auto event = [&](const std::string& type, const std::string& connection, O fields) {
        fields.emplace_back("schema", "edi.assistant/1");
        fields.emplace_back("type", type);
        fields.emplace_back("connection_id", connection);
        fields.emplace_back("turn_id", "another-turn");
        fields.emplace_back("request_id", "another-request");
        return chat.controller.provider_event(edi::json::write(fields));
    };
    const O text{{"text", "Hello"}};
    CHECK_MESSAGE(refused(event("text", chat.connection_id, text), "invalid_argument"),
                  "An unknown event must be refused before its fields are read");
    CHECK_MESSAGE(refused(event("text_delta", "another-connection", text), "connection_required"),
                  "The connection must be checked before the turn");
    CHECK_MESSAGE(refused(event("text_delta", chat.connection_id, text), "interrupted"),
                  "Text of another turn must be refused");
    const O call{{"call_id", "call-1"},
                 {"name", "inspect_project"},
                 {"project_id", ""},
                 {"revision", "0"},
                 {"arguments", O{}}};
    CHECK_MESSAGE(refused(event("tool_call", chat.connection_id, call), "invalid_argument"),
                  "A tool call of another turn must be refused");
    CHECK_MESSAGE(chat.delta("Hello").ok, "The open turn must still take its own text");
}

TEST_CASE("Assistant turn that fails is closed with the provider's message") {
    Conversation chat;
    chat.start();
    CHECK_MESSAGE(refused(chat.finish("other"), "invalid_argument"),
                  "An unknown end of a turn must be refused");
    const auto failed = chat.answer_request(
        "turn_finished", O{{"status", "failed"}, {"message", "The quota is used up"}});
    CHECK_MESSAGE(refused(failed, "interrupted"), "A failed turn must be reported");
    CHECK(edi::json::parse(failed.value).at("message").string("message") ==
          "The quota is used up");
    CHECK_MESSAGE(edi::json::parse(chat.controller.state())
                      .at("active_turn_id")
                      .string("active_turn_id")
                      .empty(),
                  "No turn must stay open");
}

TEST_CASE("Assistant connection checks the models before it replaces the old connection") {
    Conversation chat;
    chat.start();
    REQUIRE_MESSAGE(chat.finish("completed").ok, "The response must end");
    const auto good = Conversation::model("gpt-6.1-sol", "high");
    CHECK_MESSAGE(refused(chat.connect("second-connection", "waiting", A{good}),
                          "invalid_argument"),
                  "An unknown connection status must be refused");
    CHECK_MESSAGE(refused(chat.connect("second-connection", "ready", A{good, good}),
                          "invalid_argument"),
                  "A model listed twice must be refused");
    CHECK_MESSAGE(refused(chat.connect("second-connection", "ready",
                                       A{Conversation::model("gpt-6.1-sol", "huge")}),
                          "invalid_argument"),
                  "An unknown effort must be refused");
    REQUIRE_MESSAGE(chat.send("Second message").ok, "The old connection must still work");
    CHECK_MESSAGE(chat.requests[1].at("history").array("history").size() == 2,
                  "The old conversation must go on");
    REQUIRE_MESSAGE(chat.finish("completed").ok, "The second response must end");

    REQUIRE_MESSAGE(chat.connect("second-connection", "ready", A{good}).ok,
                    "A new connection must be accepted");
    chat.connection_id = "second-connection";
    REQUIRE_MESSAGE(chat.send("Third message").ok, "The new connection must take a message");
    CHECK_MESSAGE(chat.requests[2].at("history").array("history").size() == 1,
                  "A new connection must start with an empty history");
    CHECK_MESSAGE(chat.requests[2].at("conversation_id").string("conversation_id") !=
                      chat.requests[1].at("conversation_id").string("conversation_id"),
                  "A new connection must start a new conversation");

    REQUIRE_MESSAGE(chat.connect("second-connection", "disconnected", A{}).ok,
                    "The end of a connection must be accepted");
    CHECK_MESSAGE(refused(chat.send("Fourth message"), "connection_required"),
                  "A message needs a connection");
}

TEST_CASE("Assistant message is refused before anything is sent") {
    Conversation chat;
    REQUIRE_MESSAGE(chat.connect(chat.connection_id, "ready",
                                 A{Conversation::model("gpt-6.1-sol", "high")})
                        .ok,
                    "The provider must connect");
    CHECK_MESSAGE(refused(chat.command("messages"), "invalid_argument"),
                  "An unknown command must be refused");
    CHECK_MESSAGE(refused(chat.send("Hello", "low"), "invalid_argument"),
                  "An effort the connection does not offer must be refused");
    CHECK_MESSAGE(refused(chat.send(""), "invalid_argument"),
                  "An empty message without files must be refused");
    const O with_file{{"text", "Hello"},
                      {"connection_id", chat.connection_id},
                      {"model", "gpt-6.1-sol"},
                      {"attachments", A{"file"}}};
    CHECK_MESSAGE(refused(chat.command("message", with_file), "out_of_scope"),
                  "A message must not carry files itself");
    CHECK_MESSAGE(chat.requests.empty(), "A refused message must send nothing");

    REQUIRE_MESSAGE(chat.send("Hello").ok, "A complete message must be accepted");
    CHECK_MESSAGE(refused(chat.send("Hello again"), "busy"),
                  "A second message must wait for the open turn");
    chat.connection_id = "another-connection";
    CHECK_MESSAGE(refused(chat.send("Hello again"), "connection_required"),
                  "The connection must be checked before the open turn");
    CHECK_MESSAGE(chat.requests.size() == 1, "Only the accepted message must be sent");
}

TEST_CASE("Assistant workflow is selected only between turns") {
    Conversation chat;
    const auto selected = [&] {
        const auto catalog = chat.command("skill_catalog");
        REQUIRE_MESSAGE(catalog.ok, "The list of workflows must be given");
        return edi::json::parse(catalog.value).at("selected_id").string("selected_id");
    };
    const O strategy{{"id", "refinement-strategy"}};
    CHECK(selected() == "project-assistance");
    chat.start();
    CHECK_MESSAGE(refused(chat.command("select_skill", strategy), "busy"),
                  "The workflow must not change in an open turn");
    REQUIRE_MESSAGE(chat.finish("completed").ok, "The response must end");
    CHECK_MESSAGE(refused(chat.command("select_skill", O{{"id", "no-such-workflow"}}),
                          "invalid_argument"),
                  "An unknown workflow must be refused");
    CHECK(selected() == "project-assistance");
    REQUIRE_MESSAGE(chat.command("select_skill", strategy).ok, "A known workflow must be taken");
    CHECK(selected() == "refinement-strategy");
}

TEST_CASE("Assistant cancel closes the open question") {
    Conversation chat;
    chat.start();
    const auto question = chat.ask();
    REQUIRE_MESSAGE(chat.command("cancel").ok, "The user must be able to stop the turn");
    const auto state = edi::json::parse(chat.controller.state());
    CHECK(state.at("state").string("state") == "idle");
    CHECK(state.at("active_turn_id").string("active_turn_id").empty());
    CHECK(state.at("pending_question_id").string("pending_question_id").empty());
    CHECK_MESSAGE(refused(chat.reply_to(question, "a"), "invalid_argument"),
                  "A closed question must take no answer");
    CHECK_MESSAGE(chat.requests.size() == 1, "A stopped turn must send nothing more");
}

TEST_CASE("Assistant approval checks project, then revision, then plan") {
    auto project = powder_project();
    Conversation chat;
    REQUIRE_MESSAGE(chat.controller.attach(&project, "project-1").ok, "The project must open");
    chat.start();
    const auto proposed = chat.call("call-1", "propose_plan", plan_over(cell_a_path(project)), 0);
    REQUIRE_MESSAGE(proposed.ok, "The plan over one shown path must be accepted");
    const auto plan = edi::json::parse(proposed.value).at("plan_id").string("plan_id");
    const auto approve = [&](const std::string& id, const std::string& opened,
                             const std::string& revision) {
        return chat.command("approve_plan",
                            O{{"plan_id", id}, {"project_id", opened}, {"revision", revision}});
    };
    CHECK_MESSAGE(refused(approve("other-plan", "project-2", "1"), "stale_project"),
                  "Another project must be named first");
    CHECK_MESSAGE(refused(approve("other-plan", "project-1", "1"), "stale_revision"),
                  "Another revision must be named second");
    CHECK_MESSAGE(refused(approve("other-plan", "project-1", "0"), "approval_required"),
                  "Another plan must be named last");
    CHECK_MESSAGE(chat.count("plan_approved") == 0, "A refused approval must approve nothing");
    CHECK_MESSAGE(approve(plan, "project-1", "0").ok, "The proposed plan must be approved");
    CHECK_MESSAGE(approve(plan, "project-1", "0").ok, "A second approval must be accepted");
    CHECK_MESSAGE(chat.count("plan_approved") == 1, "A plan must be approved once");
}

TEST_CASE("Assistant tool call after an edit of the same response is refused and recorded") {
    auto project = powder_project();
    Conversation chat;
    REQUIRE_MESSAGE(chat.controller.attach(&project, "project-1").ok, "The project must open");
    chat.start();
    const auto path = cell_a_path(project);
    const auto proposed = chat.call("call-1", "propose_plan", plan_over(path), 0);
    REQUIRE_MESSAGE(proposed.ok, "The plan over one shown path must be accepted");
    const auto plan = edi::json::parse(proposed.value).at("plan_id").string("plan_id");
    REQUIRE_MESSAGE(
        chat.command("approve_plan",
                     O{{"plan_id", plan}, {"project_id", "project-1"}, {"revision", "0"}})
            .ok,
        "The proposed plan must be approved");
    const double before = project.structure().cell.length_a.value.get();
    const auto edit = [&](double value) {
        return O{{"values", A{O{{"path", path}, {"value", value}}}}};
    };
    REQUIRE_MESSAGE(chat.call("call-2", "set_parameters", edit(before + 0.01), 0, plan).ok,
                    "The first edit must be accepted");
    REQUIRE_MESSAGE(chat.controller.revision().revision == 1, "An edit must raise the revision");

    const auto results = chat.count("tool_result");
    CHECK_MESSAGE(refused(chat.call("call-3", "set_parameters", edit(before + 0.02), 0, plan),
                          "stale_revision"),
                  "A call made before the first edit must be refused");
    CHECK_MESSAGE(chat.count("tool_result") == results + 1,
                  "The provider must learn that its call was refused");
    CHECK_MESSAGE(refused(chat.call("call-4", "set_parameters", edit(before + 0.02), 7, plan),
                          "stale_revision"),
                  "A revision that never was must be refused");
    CHECK_MESSAGE(chat.count("tool_result") == results + 1,
                  "A call with such a revision must not be recorded");
    CHECK_MESSAGE(chat.applies == 1, "Only the first edit must reach the project");
    CHECK(project.structure().cell.length_a.value.get() == doctest::Approx(before + 0.01));
}
