// SPDX-License-Identifier: BSD-3-Clause
// Preparing one background point's addition, change or removal: what is refused, in which order
// the rows come out, and what the preparation remembers. The bank is written by hand: points a, b
// and c at 10, 20 and 30 with intensities 100, 200 and 300, under a pattern measured at 5, 15, 25
// and 35.
#include <doctest/doctest.h>

#include <cstddef>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "edi/edit.hpp"
#include "edi/model.hpp"

namespace {

using Action = edi::BackgroundPointInput::Action;
using Values = std::vector<double>;

constexpr double kNan = std::numeric_limits<double>::quiet_NaN();
constexpr double kInfinity = std::numeric_limits<double>::infinity();

edi::PdDataBase pattern(Values axis, Values counts) {
    edi::PdDataBase data;
    data.two_theta = std::move(axis);
    data.intensity_meas = std::move(counts);
    return data;
}

edi::LineSegment row(const std::string& id, double position, double intensity) {
    edi::LineSegment result;
    result.id = id;
    result.position = position;
    result.intensity.value = intensity;
    return result;
}

edi::Project measured_bank() {
    edi::BraggPdExperiment bank;
    bank.name = "bank";
    bank.experiment_type.beam_mode = edi::BeamModeEnum::CONSTANT_WAVELENGTH;
    bank.background.push_back(row("a", 10, 100));
    bank.background.push_back(row("b", 20, 200));
    bank.background.push_back(row("c", 30, 300));
    bank.data = pattern({5, 15, 25, 35}, {1, 2, 3, 4});
    edi::Project project;
    project.experiments.clear();  // a new project holds an empty experiment
    project.experiments.push_back(bank);
    return project;
}

void name_intensity_of(edi::Project& project, const std::string& point) {
    edi::ParameterAlias alias;
    alias.id = "level";
    alias.parameter_unique_name = "bank.background." + point + ".intensity";
    project.aliases.push_back(alias);
}

struct Limits {
    std::size_t points = 10, text = 100, samples = 10, aliases = 10;
};

std::shared_ptr<edi::BackgroundPointChange> prepare(edi::Project& project,
                                                    const edi::BackgroundPointInput& input,
                                                    bool measured, Limits limits = {}) {
    return edi::prepare_background_point(project, project.experiment(), input, limits.points,
                                         limits.text, limits.samples, limits.aliases, measured);
}

// The rows in order, as "<id> <position> <intensity>" in whole numbers.
std::vector<std::string> listed(const std::vector<edi::ItemVec<edi::LineSegment>::Ptr>& rows) {
    std::vector<std::string> result;
    for (const auto& point : rows)
        result.push_back(point->id.value() + " " +
                         std::to_string(static_cast<int>(point->position.get())) + " " +
                         std::to_string(static_cast<int>(point->intensity.value.get())));
    return result;
}

using Rows = std::vector<std::string>;

const edi::BackgroundPointInput kChange{Action::Update, "b", 21, 210, false};

}  // namespace

TEST_CASE("A background point that cannot be placed is refused") {
    auto project = measured_bank();
    const std::vector<edi::BackgroundPointInput> refused_always{
        {static_cast<Action>(7), "b", 21, 210, false},  // no such operation
        {Action::Add, "", 25, 250, false},              // no id
        {Action::Add, "b", 25, 250, false},             // the id is taken
        {Action::Update, "d", 25, 250, false},          // no such point
        {Action::Remove, "d", 0, 0, false},
        {Action::Add, "d", kNan, 250, false},
        {Action::Update, "b", 21, kInfinity, false},
    };
    for (const auto& input : refused_always) {
        CAPTURE(input.id);
        CAPTURE(input.position);
        CHECK_THROWS_AS(prepare(project, input, true), std::invalid_argument);
        CHECK_THROWS_AS(prepare(project, input, false), std::invalid_argument);
    }
    const std::vector<edi::BackgroundPointInput> refused_on_a_measured_axis{
        {Action::Add, "d", 4, 40, false},       // before the first measured position, 5
        {Action::Add, "d", 36, 360, false},     // after the last one, 35
        {Action::Add, "d", 20, 250, false},     // where b stands
        {Action::Update, "b", 30, 200, false},  // where c stands
    };
    for (const auto& input : refused_on_a_measured_axis) {
        CAPTURE(input.position);
        CHECK_THROWS_AS(prepare(project, input, true), std::invalid_argument);
        CHECK_NOTHROW(prepare(project, input, false));
    }
    const auto& rows = project.experiment().background;
    CHECK(listed({rows.begin(), rows.end()}) == Rows{"a 10 100", "b 20 200", "c 30 300"});
}

TEST_CASE("A background point needs line-segment points of the project's own bank") {
    auto project = measured_bank();
    auto other = measured_bank();
    CHECK_THROWS_AS(
        edi::prepare_background_point(project, other.experiment(), kChange, 10, 100, 10, 10, true),
        std::invalid_argument);
    project.experiment().background_type = "chebyshev";
    CHECK_THROWS_AS(prepare(project, kChange, false), std::invalid_argument);
    project.experiment().background_type = "line-segment";
    CHECK_NOTHROW(prepare(project, kChange, false));

    project.experiment().background[0]->position = kNan;
    CHECK_THROWS_AS(prepare(project, kChange, false), std::invalid_argument);
}

TEST_CASE("A measured background edit needs a whole pattern in the bank's own mode") {
    struct Pattern {
        Values axis, counts;
    };
    const std::vector<Pattern> unusable{
        {{}, {}},                           // no point
        {{5, 15, 25, 35}, {1, 2, 3}},       // one count missing
        {{5, 15, kNan, 35}, {1, 2, 3, 4}},  // no position
    };
    for (const Pattern& measured : unusable) {
        CAPTURE(measured.axis.size());
        auto project = measured_bank();
        project.experiment().data = pattern(measured.axis, measured.counts);
        CHECK_THROWS_AS(prepare(project, kChange, true), std::invalid_argument);
        CHECK_NOTHROW(prepare(project, kChange, false));
    }
    // A pattern from 15 to 25, with a at 10 and c at 30 beyond its ends: only the point written must lie in it.
    auto narrow = measured_bank();
    narrow.experiment().data = pattern({15, 20, 25}, {1, 2, 3});
    CHECK(listed(prepare(narrow, kChange, true)->after) == Rows{"a 10 100", "b 21 210", "c 30 300"});
    for (const double outside : {14., 26.}) {
        CAPTURE(outside);
        CHECK_THROWS_AS(prepare(narrow, {Action::Update, "b", outside, 210, false}, true), std::invalid_argument);
    }

    auto simulated = measured_bank();
    simulated.experiment().calculation_only = true;
    CHECK_THROWS_AS(prepare(simulated, kChange, true), std::invalid_argument);
    CHECK_NOTHROW(prepare(simulated, kChange, false));

    auto empty = measured_bank();
    empty.experiment().data.reset();
    CHECK_THROWS_AS(prepare(empty, kChange, true), std::invalid_argument);
    CHECK_NOTHROW(prepare(empty, kChange, false));

    auto time_of_flight = measured_bank();
    time_of_flight.experiment().experiment_type.beam_mode = edi::BeamModeEnum::TIME_OF_FLIGHT;
    CHECK_THROWS_AS(prepare(time_of_flight, kChange, true), std::invalid_argument);
}

TEST_CASE("A background edit keeps to the sizes its caller admits") {
    auto project = measured_bank();
    const edi::BackgroundPointInput add{Action::Add, "d", 25, 250, false};
    // Three points stand; an addition makes four.
    CHECK_THROWS_AS(prepare(project, add, true, {.points = 3}), std::length_error);
    CHECK_NOTHROW(prepare(project, add, true, {.points = 4}));
    CHECK_THROWS_AS(prepare(project, kChange, true, {.points = 2}), std::length_error);
    CHECK_NOTHROW(prepare(project, kChange, true, {.points = 3}));
    // Four measured positions, counted only when the measured axis is read.
    CHECK_THROWS_AS(prepare(project, kChange, true, {.samples = 3}), std::length_error);
    CHECK_NOTHROW(prepare(project, kChange, true, {.samples = 4}));
    CHECK_NOTHROW(prepare(project, kChange, false, {.samples = 0}));
    // The bank's name, "bank", has four letters, and the added id five.
    CHECK_THROWS_AS(prepare(project, kChange, true, {.text = 3}), std::length_error);
    CHECK_NOTHROW(prepare(project, kChange, true, {.text = 4}));
    const edi::BackgroundPointInput longer{Action::Add, "extra", 25, 250, false};
    CHECK_THROWS_AS(prepare(project, longer, true, {.text = 4}), std::length_error);
    CHECK_NOTHROW(prepare(project, longer, true, {.text = 5}));
    // One alias, whose target "bank.background.c.intensity" has 27 characters.
    name_intensity_of(project, "c");
    CHECK_THROWS_AS(prepare(project, kChange, true, {.aliases = 0}), std::length_error);
    CHECK_THROWS_AS(prepare(project, kChange, true, {.text = 26}), std::length_error);
    CHECK_NOTHROW(prepare(project, kChange, true, {.text = 27, .aliases = 1}));
}

TEST_CASE("A background point that a relation uses keeps what the relation owns") {
    auto project = measured_bank();
    name_intensity_of(project, "b");
    CHECK_THROWS_AS(prepare(project, {Action::Remove, "b", 0, 0, false}, true),
                    std::invalid_argument);
    CHECK_NOTHROW(prepare(project, {Action::Remove, "c", 0, 0, false}, true));

    project.experiment().background[1]->intensity.dependence = edi::Dependence::Constrained;
    CHECK_THROWS_AS(prepare(project, {Action::Update, "b", 21, 201, false}, true),
                    std::invalid_argument);
    CHECK_THROWS_AS(prepare(project, {Action::Update, "b", 21, 200, true}, true),
                    std::invalid_argument);
    CHECK_NOTHROW(prepare(project, {Action::Update, "b", 21, 200, false}, true));
}

TEST_CASE("The prepared background rows are in order on a measured axis, as stored without one") {
    auto project = measured_bank();
    const edi::BackgroundPointInput add{Action::Add, "d", 15, 150, false};
    CHECK(listed(prepare(project, add, true)->after) ==
          Rows{"a 10 100", "d 15 150", "b 20 200", "c 30 300"});
    CHECK(listed(prepare(project, add, false)->after) ==
          Rows{"a 10 100", "b 20 200", "c 30 300", "d 15 150"});

    const edi::BackgroundPointInput move{Action::Update, "b", 6, 60, false};
    CHECK(listed(prepare(project, move, true)->after) == Rows{"b 6 60", "a 10 100", "c 30 300"});
    CHECK(listed(prepare(project, move, false)->after) == Rows{"a 10 100", "b 6 60", "c 30 300"});

    const edi::BackgroundPointInput remove{Action::Remove, "b", 0, 0, false};
    CHECK(listed(prepare(project, remove, true)->after) == Rows{"a 10 100", "c 30 300"});
    CHECK(listed(prepare(project, remove, false)->after) == Rows{"a 10 100", "c 30 300"});
}

TEST_CASE("A prepared background change remembers the rows and the pattern it was made for") {
    auto project = measured_bank();
    auto& bank = project.experiment();
    const auto prepared = prepare(project, {Action::Update, "b", 21, 210, true}, true);
    CHECK(prepared->experiment == &bank);
    CHECK(prepared->same_source(bank));
    CHECK(prepared->stamp == bank.background.category_stamp());
    CHECK(prepared->alias_stamp == project.aliases.category_stamp());
    CHECK(prepared->constraint_stamp == project.constraints.category_stamp());
    REQUIRE(prepared->data != nullptr);
    CHECK(prepared->data == &*bank.data);
    CHECK(prepared->data->axis().front() == 5);
    CHECK(prepared->data->axis().back() == 35);
    CHECK(listed(prepared->before) == Rows{"a 10 100", "b 20 200", "c 30 300"});
    REQUIRE(prepared->after.size() == 3);
    // The other rows are the bank's own; the changed one is a copy.
    CHECK(prepared->after[0].get() == prepared->before[0].get());
    CHECK(prepared->after[1].get() != prepared->before[1].get());
    CHECK(prepared->after[2].get() == prepared->before[2].get());
    REQUIRE(prepared->original.has_value());
    CHECK(prepared->original->position.get() == 20);
    CHECK_FALSE(prepared->original->intensity.free.get());
    REQUIRE(prepared->replacement.has_value());
    CHECK(prepared->replacement->position.get() == 21);
    CHECK(prepared->replacement->intensity.value.get() == 210);
    CHECK(prepared->replacement->intensity.free.get());

    const auto added = prepare(project, {Action::Add, "d", 25, 250, false}, true);
    CHECK_FALSE(added->original.has_value());
    CHECK(added->replacement.has_value());
    const auto removed = prepare(project, {Action::Remove, "c", 0, 0, false}, true);
    CHECK(removed->original.has_value());
    CHECK_FALSE(removed->replacement.has_value());

    bank.data->intensity_meas = Values{1, 2, 3, 5};
    CHECK_FALSE(prepared->same_source(bank));
}
