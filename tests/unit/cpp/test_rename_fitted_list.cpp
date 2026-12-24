// A rename reaches what the last fit recorded: the list of what it varied, and those the data
// could not tell apart.
#include <doctest/doctest.h>

#include <string>
#include <vector>

#include "edi/model.hpp"

TEST_CASE("a fit's list of what it varied follows a structure and a site rename") {
    using Names = std::vector<std::string>;
    edi::Project project;
    project.structures.clear();  // a new project holds an unnamed one
    edi::Structure structure;
    structure.name = "ncaf";
    edi::AtomSite site;
    site.id = "Fe";
    site.type_symbol = "Fe";
    structure.atom_sites.push_back(site);
    project.structures.push_back(structure);
    // The first row is left from a structure that is gone.
    project.fit_result.set_members({edi::fitted_parameter("garnet.atom_site.Fe.adp_iso", 0.5, {}),
                                    edi::fitted_parameter("ncaf.atom_site.Fe.adp_iso", 0.7, {})});
    project.fit_result.rank_undetermined = {"ncaf.atom_site.Fe.adp_iso"};

    project.structures.front()->name = "garnet";
    REQUIRE(project.fit_result.members.size() == 1);
    CHECK(project.fit_result.members[0]->unique_name.value() == "garnet.atom_site.Fe.adp_iso");
    CHECK(project.fit_result.members[0]->value.get() == 0.7);
    CHECK(project.fit_result.rank_undetermined == Names{"garnet.atom_site.Fe.adp_iso"});

    project.structures.front()->atom_sites.front()->id = "Fe1";
    CHECK(project.fit_result.members[0]->unique_name.value() == "garnet.atom_site.Fe1.adp_iso");
    CHECK(project.fit_result.rank_undetermined == Names{"garnet.atom_site.Fe1.adp_iso"});
}

TEST_CASE("the names a scan dataset shows as fitted follow every rename") {
    using Names = std::vector<std::string>;
    edi::Project project;
    project.structures.clear();  // a new project holds an unnamed one of each
    project.experiments.clear();
    edi::Structure structure;
    structure.name = "ncaf";
    edi::AtomSite site;
    site.id = "Fe";
    site.type_symbol = "Fe";
    structure.atom_sites.push_back(site);
    project.structures.push_back(structure);
    edi::BraggPdExperiment experiment;
    experiment.name = "wish";
    experiment.linked_structures.front()->structure_id = "ncaf";
    edi::LineSegment point;
    point.id = "7";
    experiment.background.push_back(point);
    project.experiments.push_back(experiment);
    // The dataset's stored fit keeps names only, so the record's own list stays empty.
    Names& shown = project.fit_result.shown_fitted_names;
    shown = {"ncaf.atom_site.Fe.adp_iso", "wish.linked_structure.ncaf.scale",
             "wish.background.7.intensity"};

    project.structures.front()->name = "garnet";
    CHECK(shown == Names{"garnet.atom_site.Fe.adp_iso", "wish.linked_structure.garnet.scale",
                         "wish.background.7.intensity"});
    project.structures.front()->atom_sites.front()->id = "Fe1";
    CHECK(shown[0] == "garnet.atom_site.Fe1.adp_iso");
    project.experiments.front()->name = "hrpt";
    project.experiments.front()->background.front()->id = "8";
    CHECK(shown == Names{"garnet.atom_site.Fe1.adp_iso", "hrpt.linked_structure.garnet.scale",
                         "hrpt.background.8.intensity"});
    CHECK(project.fit_result.members.empty());
}
