// SPDX-License-Identifier: BSD-3-Clause
#include <doctest/doctest.h>

#include <string>
#include <unordered_set>

#include "edi/categories.hpp"
#include "edi/sharing.hpp"

namespace {

void add_phase(edi::BraggPdExperiment& experiment, const std::string& name, double size,
               double strain) {
    edi::LinkedStructure link;
    link.structure_id = name;
    experiment.linked_structures.push_back(link);
    edi::SampleBroadening phase;
    phase.structure_id = name;
    phase.size_model = "isotropic";
    phase.strain_model = "isotropic";
    phase.broad_gauss_size.value = size;
    phase.broad_gauss_strain.value = strain;
    experiment.sample_broadening.push_back(phase);
}

}  // namespace

TEST_CASE("The Parameters table gives the same sharing refusal as a single parameter check") {
    edi::Project project;
    project.fitting_mode = "joint";
    project.structures[0]->name = "alpha";
    edi::Structure beta;
    beta.name = "beta";
    project.structures.push_back(beta);
    project.experiments[0]->name = "north";
    edi::BraggPdExperiment experiment;
    experiment.name = "south";
    project.experiments.push_back(experiment);
    auto& north = *project.experiments[0];
    auto& south = *project.experiments[1];
    for (auto* experiment : {&north, &south}) {
        experiment->experiment_type.beam_mode = edi::BeamModeEnum::TIME_OF_FLIGHT;
        experiment->peak.type = "tof_jorgensen_von_dreele";
        experiment->linked_structures.clear();
    }
    add_phase(north, "alpha", 6.0, 0.02);
    add_phase(north, "beta", 9.0, 0.03);
    add_phase(south, "alpha", 12.0, 0.04);

    auto& north_alpha = *north.sample_broadening[0];
    auto& north_beta = *north.sample_broadening[1];
    const auto& south_alpha = *south.sample_broadening[0];
    north_beta.broad_gauss_strain.dependence = edi::Dependence::Constrained;
    edi::ParameterAlias alias;
    alias.id = "beta_strain";
    alias.parameter_unique_name = "north.microstructure.beta.strain_gauss";
    project.aliases.push_back(alias);
    edi::ParameterConstraint constraint;
    constraint.id = "hold_beta_strain";
    constraint.expression = "beta_strain = 0.03";
    project.constraints.push_back(constraint);

    const auto table = edi::share_refusals(project);
    std::unordered_set<const edi::Parameter*> covered;
    for (const edi::NamedSlot& slot : edi::named_slots(project)) {
        INFO(slot.unique_name);
        covered.insert(slot.parameter);
        const auto row = table.find(slot.parameter);
        REQUIRE_MESSAGE(row != table.end(), "The table gives every named parameter and dependent a row");
        CHECK_MESSAGE(row->second == edi::share_refusal(project, *slot.parameter),
                      "The table and single parameter check agree on the exact refusal text");
    }
    CHECK_MESSAGE(table.size() == covered.size(), "The table covers exactly the parameters named by the project");

    CHECK_MESSAGE(table.at(&north_alpha.broad_gauss_size).empty(),
                  "Two independent size terms in the same experiment may share");
    CHECK_MESSAGE(table.at(&north_beta.broad_gauss_size).empty(),
                  "A phase term may share even without a copy of that phase in the other experiment");
    CHECK_MESSAGE(table.at(&south_alpha.broad_gauss_size) == "already one value for the experiment's phases",
                  "An isolated size term cannot share merely because another bank has an alpha phase");
    const std::string refusal = "set by the constraint 'hold_beta_strain'";
    CHECK_MESSAGE(table.at(&north_alpha.broad_gauss_strain) == refusal,
                  "The independent strain term reports the constraint on the other phase");
    CHECK_MESSAGE(table.at(&north_beta.broad_gauss_strain) == refusal,
                  "The constrained strain term reports its own named constraint");
}
