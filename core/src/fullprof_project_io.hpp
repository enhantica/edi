// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_FULLPROF_PROJECT_IO_HPP
#define EDI_FULLPROF_PROJECT_IO_HPP

#include "edi/io.hpp"

#include <set>
#include <string_view>

namespace edi::detail {
std::optional<SpaceGroupSettingName> fullprof_default_space_group(const std::string& symbol);
// The standard setting of a group FullProf names by its number (1 to 230), else nothing.
std::optional<SpaceGroupSettingName> fullprof_numbered_space_group(const std::string& symbol);
Project import_fullprof_project(const std::string& path, const WarningSink& on_warning = {});
double fullprof_range_tolerance(double value);
double native_tof_cutoff_from_fullprof(double cutoff);
double fullprof_tof_cutoff_from_native(double cutoff);
double fullprof_powder_scale_in_native_units(const Structure& structure);

inline std::string_view fullprof_phase_peak_key(const ParameterSpec& spec) {
    return std::string_view(spec.category) == "peak_correction" ? spec.edi_names.front() : spec.name;
}

// A parameter that follows one free parameter linearly: target = offset + slope × source, the offset left to the
// values. The user's constraints, and with `symmetry` also the ties symmetry makes (cell, positions, displacements).
// A tie on several free parameters, or a nonlinear one, is refused in `program`'s name. The `idle` targets are left out.
struct RelationDirection {
    const Parameter* target = nullptr;
    const Parameter* source = nullptr;
    double slope = 0.;
    std::string name;
};
std::vector<RelationDirection> relation_directions(Project& model, const std::string& program = "FullProf",
                                                   bool symmetry = false,
                                                   const std::set<const Parameter*>& idle = {});
std::optional<double> fullprof_default_neutron_length(const std::string& type);
// An atom type's f0 at one 2θ (degrees), f' and f'' at one wavelength (Å), from the tables the FullProf import and
// export use (it1992, sasaki1989); nothing for a type or wavelength outside them.
struct XrayScattering {
    double f0 = 0.;
    double real = 0.;
    double imaginary = 0.;
};
std::optional<XrayScattering> fullprof_xray_scattering(const std::string& type, double wavelength,
                                                       double two_theta = 0.);
// How far another program's f' and f'' of an atom type are from those EDI takes from its table at the pattern's
// wavelength, as a share of the atom's intensity at one 2θ.
struct DispersionDifference {
    double share = 0.;
    std::string text;  // the atom type and the values of both
};
std::optional<DispersionDifference> dispersion_difference(const std::string& type, double wavelength, double two_theta,
                                                          std::optional<double> real, std::optional<double> imaginary,
                                                          const std::string& program);
// EDI holds no f' and f'' of the user's own. A file that gives others is refused from 1 % at zero angle on, with
// the first sentence; below that EDI's own replace them, with the second from 0.1 % at the pattern's highest angle on.
std::string unread_dispersion(const std::string& file, const std::string& record, const DispersionDifference& held);
std::string replaced_dispersion(const std::string& file, const std::string& record, const DispersionDifference& held);
std::string fullprof_scattering_type(const std::string& type);
std::optional<crysta::MagneticRadialCoefficients> fullprof_magnetic_radial(const std::string& label);
std::string fullprof_signed_operator(const std::string& spatial, const std::string& moment);
std::string fullprof_inverted_operator(const std::string& operation);
struct FullProfSiteGeometry {
    std::string letter;
    std::array<double, 3> representative{};
    std::array<int, 9> rotation{};
    int general_multiplicity = 0;
    int site_multiplicity = 0;
};
FullProfSiteGeometry fullprof_site_geometry(const Structure& structure, const AtomSite& site);
// How many atoms the calculation takes for a site, and its position ("4c"). No atoms for a structure whose sites have no
// letters from the tables.
struct SiteCount {
    int atoms = 0;
    std::string position;
};
SiteCount site_count(const Structure& structure, const AtomSite& site);
// The images of a point that differ, two within `tolerance` in every coordinate being one, as other programs count.
int image_count(const Structure& structure, const std::array<double, 3>& fract, double tolerance);
std::array<double, 6> fullprof_rotated_beta(const std::array<double, 6>& beta, const std::array<int, 9>& rotation);
struct FullProfEnumeratedMoment {
    std::string ion;
    std::array<double, 3> position{};
    std::array<double, 3> moment{};
    std::array<double, 3> codes{};
    double occupancy = 0.;
    double b_iso = 0.;
    double b_iso_code = 0.;
};
std::optional<MagneticDescription> fullprof_magnetic_overlay_group(
    const Structure& structure, const std::vector<FullProfEnumeratedMoment>& moments);
struct FullProfMagneticOperators {
    std::vector<std::string> operators;
    std::vector<std::array<double, 3>> centerings;
    std::vector<std::array<double, 3>> anti_centerings;
    bool centrosymmetric = false;
};
FullProfMagneticOperators fullprof_magnetic_operators(const Structure& structure);
// The size of each reflection's Laue orbit, {±hR} over the rotations of the structure's magnetic operations, counting
// only the members crysta files under the same extracted-intensity key: FullProf's multiplicity for a reflection list.
std::vector<int> fullprof_orbit_multiplicities(const Structure& structure, const std::vector<std::array<int, 3>>& hkls);
// Leads the comment lines that carry a magnetic Le Bail phase's magnetic group beside its
// reflection list (Irf=1). FullProf skips them; the import rebuilds the group from them.
inline constexpr std::string_view fullprof_wave_marker = "Edi propagation vector ";
inline constexpr std::string_view fullprof_parent_transform_marker = "Edi parent setting transform ";
inline constexpr std::string_view fullprof_parent_record_marker = "Edi parent record ";
inline constexpr std::string_view fullprof_native_type_marker = "Edi scattering type ";
enum class FullProfIonDeclaration { Explicit, Defaulted, Omitted };
inline constexpr std::string_view fullprof_listed_group_marker =
    "Magnetic group of the reflection list:";
crysta::MagneticGroupName fullprof_magnetic_group(const std::string& bns);
// A phase with Jbt=-6 takes its operators from FullProf's group database: table group `bns`, every signed operation
// carried into the setting `pp_abc` names (x_current = P x_standard + p, the "Transform to standard" line).
std::vector<std::string> fullprof_magnetic_operations(const std::string& bns, const std::string& pp_abc);
// The propagation vector of a phase's non-Gamma modes, in the parent's reciprocal axes: the one point with halves
// whose phase the child cell `child_transform` makes whole. Empty when there is not exactly one.
std::string fullprof_mode_k(const std::string& child_transform);
}

#endif
