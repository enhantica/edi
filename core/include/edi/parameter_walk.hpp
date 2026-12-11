// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_PARAMETER_WALK_HPP
#define EDI_PARAMETER_WALK_HPP

// Every parameter the pages show, in page order — the rows of the app's parameter table — each with its
// identity path in edi's path grammar (the one fit results are keyed by: `structure.cell.length_a`,
// `structure.atom_sites[<id>].<field>`, `experiment.<category>.<field>` for a one-experiment project,
// `experiments[<name>].<category>.<field>` for several).

#include <string>
#include <vector>

#include "edi/model.hpp"

namespace edi {

struct ParameterEntry {
    Parameter* parameter = nullptr;
    std::string path;        // the identity path
    std::string block_kind;  // "structure" or "experiment"
    std::string block_name;  // the datablock name
    std::string category;    // the `.edi` category id
    std::string row_label;   // an atom id or a row index for loop categories; empty otherwise
    std::string name;        // the `.edi` item name
    bool refinable = true;   // false: symmetry fixes or ties it (categories.hpp); its value is shown, not typed
    std::string coefficient_label{};  // the basis label of a size or strain coefficient
};

// The entry's name in the .edi files, which an alias refers to it by: cosio.atom_site.Co1.adp_iso.
std::string edi_name_of(const ParameterEntry& entry);

// Every parameter the project's model carries (the union of the categories' shown fields, §2b (iv), I15, and a
// time-of-flight experiment's coefficients its profile does not use) in page order: structures, then experiments. The app's Analysis table lists every entry, with what keeps a fit from
// varying it (fittability.hpp, ADR-0053). Paths come from the fit surface's own grammar
// functions (core/src/parameter_paths.cpp), so fit results map onto these rows by path.
std::vector<ParameterEntry> parameter_entries(Project& project);

// A numerical model input that is no Parameter (crysta's dictionary `model_input`, ADR-0053): a background point's
// position, a polynomial term's order, the polynomial origin and the Chebyshev domain, the peak cutoff, a texture
// direction's indices, a scattering length. A descriptor, never fitted; the Analysis table lists it read-only.
struct DescriptorEntry {
    std::string uid;         // its dictionary entry, `category.name`
    std::string path;        // the identity path, in the grammar of parameter_entries
    std::string block_kind;  // "structure" or "experiment"
    std::string block_name;  // the datablock name
    std::string category;    // the `.edi` category id
    std::string row_label;   // the row's id for a loop category; empty otherwise
    std::string name;        // the `.edi` item name
    double value = 0.0;
};

// Every descriptor of the project that is no Parameter, in page order: structures, then experiments.
std::vector<DescriptorEntry> model_descriptors(Project& project);

// What a fit or an undo worked out on a copy, written onto the project it was copied from. The extracted
// intensities first (edi ADR-0114 §1), each experiment's rows as `from` holds them; then every parameter's value,
// uncertainty and fit start is written from `from` onto `to` where they differ — a value as an admitted write is.
// Both projects must hold the same experiments and both walks name the same parameters in the same order:
// otherwise nothing is written and the answer is false.
bool copy_parameter_states(Project& to, Project& from);

// An experiment's extracted rows made those of `from`: in place while both hold the same rows (structure and indices,
// in order), else replaced by copies. A row's value, free flag, s.u. and fit start follow.
void copy_extracted_intensities(ExperimentBase& to, const ExperimentBase& from);
// The same from rows held by value (a scan point's, scan_point_intensities).
void copy_extracted_intensities(ExperimentBase& to, const std::vector<ExtractedIntensity>& from);

// The path a fit result and the Analysis table name an extracted row's |F|² by, in the grammar of
// parameter_entries: `<prefix>extracted_intensities[<structure> <h> <k> <l>].f_squared`.
std::string extracted_intensity_path(const ExtractedIntensity& row, const std::string& prefix);

// One warning per anisotropic site whose tensor has a negative eigenvalue, by crysta's rule (a zero or
// semi-definite tensor is allowed): the site's tensor row and the message. A structure that does not
// convert gives none.
struct AdpDefinitenessWarning {
    const AtomSiteAniso* tensor = nullptr;
    std::string message;
};
std::vector<AdpDefinitenessWarning> adp_definiteness_warnings(const Project& project);

// The warnings that hold for the project's current values, one each: a value outside its admissible range,
// set or derived by a constraint (an anisotropic site's equivalent isotropic displacement), and an anisotropic
// tensor with a negative eigenvalue. Such values are kept, saved and loaded; the app posts these after a fit,
// and after a load those the loader does not report itself (`ranges` false: the tensors), and marks the values
// red; the user decides (the owner, 2026-10-23).
std::vector<std::string> standing_warnings(Project& project, bool ranges = true);

}  // namespace edi

#endif  // EDI_PARAMETER_WALK_HPP
