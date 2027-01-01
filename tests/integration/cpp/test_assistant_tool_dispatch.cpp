// SPDX-License-Identifier: BSD-3-Clause
#include <doctest/doctest.h>

#include <algorithm>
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
#include "edi/report_model.hpp"
#include "json.hpp"

// The refusal codes pin today's protocol: "edi.assistant." and the word the tool refuses with.

namespace {
using J = edi::json::Value;
using A = edi::json::Array;
using O = edi::json::Object;
namespace fs = std::filesystem;

fs::path repo() {
    return fs::path(__FILE__).parent_path().parent_path().parent_path().parent_path();
}

edi::Project dispatch_project() {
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

struct DispatchHost {
    std::vector<J> requests;
    unsigned applies = 0;
    unsigned calls = 0;
    edi::work::Worker worker{[](edi::work::Delivery delivery) { delivery(); }};
    edi::assistant::Controller controller;

    explicit DispatchHost(edi::Project& project)
        : controller(worker,
                     edi::assistant::Hooks{[](const std::string&) {},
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
                                           {}}) {
        REQUIRE_MESSAGE(controller.attach(&project, "dispatch-owner").ok,
                        "The controller must accept the project");
    }

    // Connects a provider and sends one user message: a turn is open, without a plan.
    void start() {
        const J connection = O{{"schema", "edi.assistant/1"},
                               {"type", "connection"},
                               {"connection_id", "dispatch-connection"},
                               {"status", "ready"},
                               {"capabilities", A{O{{"id", "gpt-6.1-sol"},
                                                    {"display_name", "Dispatch fixture"},
                                                    {"efforts", A{"high"}},
                                                    {"attachment_types", A{}}}}}};
        REQUIRE_MESSAGE(controller.provider_event(edi::json::write(connection)).ok,
                        "The provider must connect");
        const J message = O{{"schema", "edi.assistant/1"},
                            {"type", "message"},
                            {"text", "Dispatch check"},
                            {"connection_id", "dispatch-connection"},
                            {"model", "gpt-6.1-sol"},
                            {"effort", "high"}};
        REQUIRE_MESSAGE(controller.user_command(edi::json::write(message)).ok,
                        "The user's message must open a turn");
    }

    edi::assistant::Reply tool(const std::string& name, J arguments,
                               const std::string& plan = {}) {
        REQUIRE_FALSE_MESSAGE(requests.empty(), "A tool call needs an open request");
        const auto& request = requests.back();
        const auto version = controller.revision();
        O event{{"schema", "edi.assistant/1"},
                {"type", "tool_call"},
                {"connection_id", "dispatch-connection"},
                {"turn_id", request.at("turn_id")},
                {"request_id", request.at("request_id")},
                {"call_id", "dispatch-call-" + std::to_string(++calls)},
                {"name", name},
                {"project_id", version.project_id},
                {"revision", std::to_string(version.revision)},
                {"arguments", std::move(arguments)}};
        if (!plan.empty()) event.emplace_back("plan_id", plan);
        return controller.provider_event(edi::json::write(event));
    }

    static J plan_arguments(const std::string& path) {
        return O{{"summary", "Dispatch scope"},
                 {"groups", A{O{{"id", "values"}, {"paths", A{path}}}}},
                 {"budget",
                  O{{"max_trials", 1}, {"max_iterations", 1}, {"max_elapsed_ms", 1000}}},
                 {"objective", O{{"absolute_tolerance", 0.0}, {"relative_tolerance", 0.0}}}};
    }

    // start(), a plan over one path and the user's approval. Returns the plan's id.
    std::string approve(const std::string& path) {
        start();
        const auto proposed = tool("propose_plan", plan_arguments(path));
        REQUIRE_MESSAGE(proposed.ok, "The plan over one shown path must be accepted");
        const auto id = edi::json::parse(proposed.value).at("plan_id").string("plan_id");
        const auto version = controller.revision();
        const J approval = O{{"schema", "edi.assistant/1"},
                             {"type", "approve_plan"},
                             {"plan_id", id},
                             {"project_id", version.project_id},
                             {"revision", std::to_string(version.revision)}};
        REQUIRE_MESSAGE(controller.user_command(edi::json::write(approval)).ok,
                        "The user's approval must be accepted");
        return id;
    }
};
}  // namespace

TEST_CASE("Assistant tool dispatch refuses a tool name it does not know") {
    auto project = dispatch_project();
    DispatchHost host(project);
    const auto plan = host.approve(cell_a_path(project));
    const auto result = host.tool("no_such_tool", O{}, plan);
    CHECK_FALSE_MESSAGE(result.ok, "An unknown tool must be refused");
    CHECK_MESSAGE(result.code == "edi.assistant.unknown_tool",
                  "The refusal must say that the tool is unknown");
    CHECK_MESSAGE(host.applies == 0, "A refused tool must not edit the project");
}

TEST_CASE("Assistant tool dispatch refuses a changing tool without the approved plan") {
    auto project = dispatch_project();
    DispatchHost host(project);
    host.approve(cell_a_path(project));
    const auto result = host.tool("begin_trial", O{{"group_id", "values"}});
    CHECK_FALSE_MESSAGE(result.ok, "A changing tool must name the approved plan");
    CHECK_MESSAGE(result.code == "edi.assistant.approval_required",
                  "The refusal must ask for an approved plan");
}

TEST_CASE("Assistant begin_trial refuses a group the plan does not hold") {
    auto project = dispatch_project();
    DispatchHost host(project);
    const auto plan = host.approve(cell_a_path(project));
    const auto result = host.tool("begin_trial", O{{"group_id", "other"}}, plan);
    CHECK_FALSE_MESSAGE(result.ok, "The plan holds the group 'values' only");
    CHECK_MESSAGE(result.code == "edi.assistant.out_of_scope",
                  "The refusal must say that the group is outside the plan");
}

TEST_CASE("Assistant ask_question refuses a single option") {
    auto project = dispatch_project();
    DispatchHost host(project);
    host.start();
    const O option{{"id", "a"}, {"label", "A"}, {"description", "The only one"}};
    const auto result = host.tool("ask_question", O{{"text", "Which one?"},
                                                    {"options", A{option}},
                                                    {"recommended", "a"},
                                                    {"allow_free_text", false}});
    CHECK_FALSE_MESSAGE(result.ok, "A question needs no option or at least two");
    CHECK_MESSAGE(result.code == "edi.assistant.invalid_argument",
                  "The refusal must name an invalid argument");
}

TEST_CASE("Assistant propose_plan refuses a path the project does not show") {
    auto project = dispatch_project();
    DispatchHost host(project);
    host.start();
    const auto result = host.tool("propose_plan", DispatchHost::plan_arguments("no.such.path"));
    CHECK_FALSE_MESSAGE(result.ok, "A plan must name shown parameters only");
    CHECK_MESSAGE(result.code == "edi.assistant.invalid_argument",
                  "The refusal must name an invalid argument");
}

TEST_CASE("Assistant reading tools refuse an argument") {
    auto project = dispatch_project();
    DispatchHost host(project);
    host.start();
    const auto result = host.tool("list_parameters", O{{"extra", 1}});
    CHECK_FALSE_MESSAGE(result.ok, "The reading tools take no argument");
    CHECK_MESSAGE(result.code == "edi.assistant.invalid_argument",
                  "The refusal must name an invalid argument");
}

TEST_CASE("Assistant list_parameters answers with the parameter rows") {
    auto project =
        edi::load_project((repo() / "tests/fixtures/projects/pd-neut-cwl_lamn-3t2/project").string());
    auto& coefficients = project.experiment().strain_coefficients;
    const auto coefficient = std::ranges::find_if(
        coefficients, [](const auto& row) { return row->label.value() == "S400"; });
    REQUIRE_MESSAGE(coefficient != coefficients.end(), "The witness has a Stephens S400 term");
    const double s400 = 1630 * 4e-12;
    (*coefficient)->value.value = s400;

    DispatchHost host(project);
    host.start();
    const auto result = host.tool("list_parameters", O{});
    REQUIRE_MESSAGE(result.ok, "Reading the parameters needs no plan");
    const auto reply = edi::json::parse(result.value);
    const auto& rows = reply.at("parameters").array("parameters");
    const auto spoken = std::ranges::find_if(
        rows, [](const auto& row) { return row.at("path").string("path").ends_with(".S400"); });
    REQUIRE_MESSAGE(spoken != rows.end(), "The assistant lists the actual Stephens S400 path");
    CHECK_MESSAGE(spoken->at("value").number("value") == doctest::Approx(s400).scale(0).epsilon(1e-10),
                  "The assistant reports the authored S400 in plain units");
    CHECK_MESSAGE(spoken->at("unit").string("unit") == "Å⁻⁴",
                  "The assistant gives the plain Stephens strain unit");

    const auto report = edi::build_report(project, {});
    const auto displayed = std::ranges::find_if(report.parameters, [&](const auto& row) {
        return row.unique_name == spoken->at("unique_name").string("unique_name");
    });
    REQUIRE_MESSAGE(displayed != report.parameters.end(),
                    "The structured report contains the same Stephens coefficient");
    CHECK_MESSAGE(displayed->value == doctest::Approx(s400).scale(0).epsilon(1e-10),
                  "The report gives the authored S400 in plain units");
    CHECK_MESSAGE(displayed->label == "S400", "The report names the coefficient by its basis");
    CHECK_MESSAGE(displayed->units == "Å⁻⁴", "The report gives the plain Stephens strain unit");
}
