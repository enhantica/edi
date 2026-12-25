#include <doctest/doctest.h>

#include <algorithm>
#include <filesystem>
#include <map>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "edi/edit.hpp"
#include "edi/fit_sequence.hpp"
#include "edi/io.hpp"
#include "edi/model.hpp"
#include "edi/parameter_walk.hpp"

// The expected stages follow the rules of docs/dev/adrs/0124 ("Stages per experiment family"), applied by hand to
// the parameters each example's files free. Planning starts no fit and writes nothing.
namespace {
using Paths = std::vector<std::string>;

const std::string linear = "experiment.instrument.calib_d_to_tof_linear";
const std::string quadratic = "experiment.instrument.calib_d_to_tof_quadratic";
const std::string wavelength = "experiment.instrument.setup_wavelength";
const std::string cell = "structure.cell.length_a";

edi::Project example(const std::string& name) {
    const auto directory = std::filesystem::path(__FILE__).parent_path() / "../../../docs/user/cli" / name / "project";
    return edi::load_project(directory.string());
}

void set_free(edi::Project& project, const std::string& path, bool free) {
    for (auto& entry : edi::parameter_entries(project))
        if (entry.path == path && entry.parameter) {
            entry.parameter->free = free;
            return;
        }
    FAIL("The example has no parameter " << path);
}

std::vector<edi::FitSequenceStage> stages_named(const edi::FitSequencePlan& plan, const std::string& name) {
    std::vector<edi::FitSequenceStage> found;
    for (const auto& stage : plan.stages)
        if (stage.name == name) found.push_back(stage);
    return found;
}

std::map<std::string, std::pair<std::string, double>> held_of(const edi::FitSequencePlan& plan) {
    std::map<std::string, std::pair<std::string, double>> held;
    for (const auto& row : plan.held) held[row.path] = {row.rule, row.value};
    return held;
}

// The parameters an instrument file gives, of the experiment `bank`. The zero offset is left out: it belongs to each
// measurement, and whether a fit frees it beside a file is not decided.
Paths instrument_terms(edi::Project& project, const edi::FitSequencePlan& plan, const std::string& bank) {
    std::map<std::string, edi::ParameterEntry> known;
    for (const auto& entry : edi::parameter_entries(project)) known.emplace(entry.path, entry);
    Paths found;
    for (const auto& stage : plan.stages)
        for (const auto& path : stage.paths) {
            const auto& entry = known.at(path);
            const bool instrument = entry.category == "instrument" || entry.category == "instrument_profile" ||
                                    entry.category == "peak_profile";
            if (instrument && entry.block_name == bank && !edi::is_zero_offset_tag("_" + entry.category + "." + entry.name))
                found.push_back(path);
        }
    return found;
}

// Every value of the project stands: the standard fit chooses what to free.
void fix_all(edi::Project& project) {
    for (auto& entry : edi::parameter_entries(project))
        if (entry.parameter) entry.parameter->free = false;
}

}  // namespace

TEST_CASE("A fit sequence plan refuses a given that names nothing in the fit") {
    auto project = example("pd-neut-cwl_lbco-hrpt");
    edi::FitSequenceOptions fixed, subset;
    fixed.fixed = {"no.such.parameter"};
    subset.subset = {"no.such.parameter"};
    for (const auto& options : {fixed, subset})
        CHECK_THROWS_WITH_AS_MESSAGE(edi::plan_fit_sequence(project, options), doctest::Contains("no.such.parameter"),
                                     std::invalid_argument, "An unknown parameter must be refused by its name");
    // An anchor is a dataset and one of the stages that need an anchor; a single dataset takes the bare stage too.
    for (const std::string anchor : {"other.wavelength_ratio", "hrpt.profile", "profile"}) {
        edi::FitSequenceOptions options;
        options.anchors = {anchor};
        CHECK_THROWS_WITH_AS_MESSAGE(edi::plan_fit_sequence(project, options), doctest::Contains(anchor.c_str()),
                                     std::invalid_argument, "A wrong anchor must be refused by its name");
    }
    for (const std::string anchor : {"hrpt.wavelength_ratio", "wavelength_ratio"}) {
        edi::FitSequenceOptions options;
        options.anchors = {anchor};
        CHECK_NOTHROW_MESSAGE(edi::plan_fit_sequence(project, options), "An anchor of the fitted dataset is taken");
    }
}

TEST_CASE("A fit sequence plan frees the time-of-flight calibration only on an anchored axis") {
    auto project = example("pd-neut-tof_si-sepd");
    set_free(project, linear, true);
    set_free(project, quadratic, true);

    // Nothing anchors the axis: the cell is free as well.
    const auto unanchored = edi::plan_fit_sequence(project, {});
    const auto skipped = stages_named(unanchored, "calibration");
    REQUIRE_MESSAGE(skipped.size() == 1, "The skipped calibration must stay one stage");
    CHECK_MESSAGE((skipped[0].paths.empty() && skipped[0].skipped == "no_anchor"),
                  "The calibration must name the missing anchor");
    const std::map<std::string, std::pair<std::string, double>> both{
        {linear, {"calibration:no_anchor", 7476.91}}, {quadratic, {"calibration:no_anchor", -1.54}}};
    CHECK_MESSAGE(held_of(unanchored) == both, "Both terms must be listed at the values of the example's file");

    // The user's anchor, or a cell the user fixes: one stage a term, the lower order first.
    edi::FitSequenceOptions given, standard;
    given.anchors = {"calibration"};
    standard.fixed = {cell};
    for (const auto& options : {given, standard}) {
        const auto plan = edi::plan_fit_sequence(project, options);
        const auto terms = stages_named(plan, "calibration");
        REQUIRE_MESSAGE(terms.size() == 2, "Each calibration term must have a stage of its own");
        CHECK_MESSAGE(terms[0].paths == Paths{linear}, "The linear term must come first");
        CHECK_MESSAGE(terms[1].paths == Paths{quadratic}, "The quadratic term must follow the linear one");
        CHECK_MESSAGE(plan.held.empty(), "An anchored calibration must leave no term held");
    }

    // A linear term the project holds fixes the axis for the quadratic one.
    set_free(project, linear, false);
    const auto plan = edi::plan_fit_sequence(project, {});
    const auto terms = stages_named(plan, "calibration");
    REQUIRE_MESSAGE(terms.size() == 1, "Only the free term must have a stage");
    CHECK_MESSAGE(terms[0].paths == Paths{quadratic}, "The held linear term must anchor the quadratic one");
}

TEST_CASE("A fit sequence plan frees the wavelength last and only beside a fixed cell") {
    auto project = example("pd-neut-cwl_lbco-hrpt");
    set_free(project, wavelength, true);

    const auto unanchored = edi::plan_fit_sequence(project, {});
    const std::map<std::string, std::pair<std::string, double>> held{{wavelength, {"wavelength:no_anchor", 1.494}}};
    CHECK_MESSAGE(held_of(unanchored) == held, "A wavelength beside a free cell must be held at the file's value");
    CHECK_MESSAGE(stages_named(unanchored, "closing").empty(), "Nothing is left for a closing stage");

    set_free(project, cell, false);
    const auto anchored = edi::plan_fit_sequence(project, {});
    CHECK_MESSAGE(anchored.held.empty(), "The fixed cell must anchor the wavelength");
    REQUIRE_MESSAGE(!anchored.stages.empty(), "The plan must have stages");
    CHECK_MESSAGE((anchored.stages.back().name == "closing" && anchored.stages.back().paths == Paths{wavelength}),
                  "The wavelength must be freed in the closing stage, after all others");
}

TEST_CASE("A joint fit sequence plan fits a shared cell on one anchored dataset first") {
    auto project = example("pd-neut-tof_ferrite-austenite-beer_joint");
    const std::string ferrite = "structures[ferrite].cell.length_a";
    set_free(project, ferrite, true);

    const auto plan = edi::plan_fit_sequence(project, {});
    REQUIRE_MESSAGE(!plan.stages.empty(), "The plan must have stages");
    const auto& scale = plan.stages.front();
    CHECK_MESSAGE((scale.name == "scale" && scale.scope.empty()), "The shared scale stage must open the plan");
    REQUIRE_MESSAGE(scale.cell_anchors.size() == 1, "Only the ferrite cell is free");
    // Both datasets hold their linear term at a positive value, so the first of them in the file serves.
    CHECK_MESSAGE((scale.cell_anchors[0].bank == "expt_n2" && scale.cell_anchors[0].paths == Paths{ferrite}),
                  "The free cell must be fitted on the first anchored dataset");
    CHECK_MESSAGE((!scale.paths.empty() && scale.paths.back() == ferrite), "The cell must follow the scales");
    Paths scopes;
    for (const auto& stage : stages_named(plan, "background")) scopes.push_back(stage.scope);
    CHECK_MESSAGE((scopes == Paths{"expt_n2", "expt_s2"}),
                  "Each dataset must have its background, in the file's order");
}

// The owner, 2026-12-25: with a loaded instrument file the standard fit frees no instrument parameter, whether or not a
// size or strain model is chosen. Only what the user frees by hand is fitted.
TEST_CASE("A fit sequence plan leaves the parameters of a loaded instrument file as they are") {
    for (const std::string name : {"pd-neut-cwl_lbco-hrpt", "pd-neut-tof_si-sepd", "pd-xray-cwl_pbso4-lab"}) {
        CAPTURE(name);
        for (const bool model : {false, true}) {
            CAPTURE(model);
            auto project = example(name);
            fix_all(project);
            auto& bank = *project.experiments.front();
            const std::string id(bank.name.value());
            if (model)
                for (const auto& phase : project.structures) {
                    edi::Edit::size_model(bank, *phase, "isotropic")();
                    edi::Edit::strain_model(bank, *phase, "isotropic")();
                }
            CHECK_MESSAGE(!instrument_terms(project, edi::plan_fit_sequence(project, {}), id).empty(),
                          "Without a file the standard fit frees the instrument's own terms");
            bank.instrument_file_name = "standard.irf";
            const auto plan = edi::plan_fit_sequence(project, {});
            CHECK_MESSAGE(instrument_terms(project, plan, id) == Paths{},
                          "The standard fit must leave every parameter of the file as it is");
            CHECK_MESSAGE(std::any_of(plan.stages.begin(), plan.stages.end(),
                                      [](const auto& stage) { return !stage.paths.empty(); }),
                          "The rest of the standard fit stays");
        }
    }
}

TEST_CASE("A fit sequence plan fits what the user freed of a loaded instrument file") {
    const std::vector<std::pair<std::string, std::string>> examples{
        {"pd-neut-cwl_lbco-hrpt", "broad_gauss_w"}, {"pd-neut-tof_si-sepd", "broad_gauss_sigma_1"}};
    for (const auto& [name, term] : examples) {
        CAPTURE(name);
        auto project = example(name);
        fix_all(project);
        auto& bank = *project.experiments.front();
        bank.instrument_file_name = "standard.irf";
        Paths freed;
        for (auto& entry : edi::parameter_entries(project))
            if (entry.parameter && (entry.name == term || entry.category == "background")) {
                entry.parameter->free = true;
                if (entry.name == term) freed.push_back(entry.path);
            }
        REQUIRE_MESSAGE(freed.size() == 1, "The example has the term " << term);
        CHECK_MESSAGE(instrument_terms(project, edi::plan_fit_sequence(project, {}), std::string(bank.name.value())) == freed,
                      "Exactly the term the user freed must be fitted");
    }
}

TEST_CASE("In a joint fit the instrument file of one experiment holds that experiment's parameters alone") {
    auto project = example("pd-neut-tof_ferrite-austenite-beer_joint");
    fix_all(project);
    REQUIRE_MESSAGE(project.experiments.size() == 2, "The example has two experiments");
    for (const std::size_t with_file : {0U, 1U}) {
        CAPTURE(with_file);
        project.experiments[with_file]->instrument_file_name = "standard.irf";
        project.experiments[1 - with_file]->instrument_file_name.clear();
        const auto plan = edi::plan_fit_sequence(project, {});
        CHECK_MESSAGE(instrument_terms(project, plan, std::string(project.experiments[with_file]->name.value())).empty(),
                      "The experiment with the file must keep its parameters");
        CHECK_MESSAGE(!instrument_terms(project, plan, std::string(project.experiments[1 - with_file]->name.value())).empty(),
                      "The other experiment must be fitted as before");
    }
}
