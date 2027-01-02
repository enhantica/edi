// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_SYMMETRY_HPP
#define EDI_SYMMETRY_HPP

// ADR-0019: what the space group leaves of a structure's cell and coordinates. A parameter is
// INDEPENDENT (a fit can vary it), FOLLOWS another (a cubic `b` follows `a`; the `y` of a site on
// `x,x,x` follows its `x`) or is FIXED to a constant (a cubic angle is 90, a coordinate on a mirror
// plane is 0). The rule is crysta's own — `crysta::cell_freedom` for the cell and
// `crysta::Structure::positional_constraints` for the coordinates, the two calls the symmetric
// completion (io.hpp) already reads — so what a page offers to vary is what a fit accepts.
// Implemented in the adapter (the one crysta-touching TU; edi-only signature, ADR-0003).

#include <array>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "edi/model.hpp"

namespace edi {

enum class TieKind { Independent, Follows, Fixed };

struct ParameterTie {
    const Parameter* parameter = nullptr;
    TieKind kind = TieKind::Independent;
    const Parameter* leader = nullptr;  // Follows: the independent parameter it tracks
    std::optional<double> fixed_value{};  // Fixed: the constant symmetry gives it
};

// One row per cell parameter (a, b, c, alpha, beta, gamma), then one per atom site's fract_x,
// fract_y and fract_z, in the structure's own order, then, for each anisotropic site, one per
// tensor component and one for its adp_iso. A tensor component the site symmetry ties to others
// FOLLOWS the first of them (its value is a sum over them, crysta::adp_ties), and an anisotropic
// site's adp_iso FOLLOWS its tensor's adp_11 (it is the tensor's equivalent value). Occupancy and an
// isotropic ADP are not symmetry quantities and have no row. A setting crysta cannot resolve, or a
// site it cannot place, reports that part independent: the calculation refuses such a structure
// with its own message, and a page that could not edit the offending field could not repair it.
std::vector<ParameterTie> structure_ties(const Structure& structure);

// An edit of one component of a site's moment in a display form (edi ADR-0078): `form` is
// "crystal_axes", "cartesian" or "spherical", component `k` takes `value` and the other two keep
// theirs. The edit is tried on a copy of `project` (which holds `structure` and its `moment`): the
// independent inputs of the moment's stored form are written, every relation of the project is
// applied, and the moment in the final cell must equal the requested one. On success `writes`
// indexes the row's moment_inputs() in order. Otherwise `refusal` explains the rejection: a
// direction the site symmetry or a declared constraint does not allow, a component they set, a
// negative modulus or a polar angle outside 0 to 180 degrees.
// Every magnetic operation and centring vector of the structure read by crysta's one grammar for
// them (the triplet and its time-reversal sign), so a malformed one refuses where the file is read
// rather than at its first calculation. Throws std::invalid_argument naming `where` and the
// operation. The group's closure and the rest of its checks stay with the calculation.
void check_magnetic_operations(const Structure& structure, const std::string& where);

struct MomentEdit {
    std::vector<std::pair<std::size_t, double>> writes;
    std::string refusal;
};
MomentEdit moment_edit(const Project& project, const Structure& structure,
                       const AtomSiteMoment& moment, const std::string& form, std::size_t k,
                       double value);

// One Wyckoff position of a structure's space group, from crysta's table: its letter, its multiplicity, its
// representative coordinates as the table spells them ("0,0,0", "1/2,y,z") and the coordinates it gives with x, y and
// z at 0, a point on the position.
struct WyckoffOption {
    std::string letter;
    int multiplicity = 0;
    std::string coordinates;
    std::array<double, 3> origin{};
};
// The structure's Wyckoff positions, a to z then the capital letters; none when crysta cannot resolve its space
// group.
std::vector<WyckoffOption> wyckoff_positions(const Structure& structure);

// Whether a site of `structure` takes a Wyckoff letter, from the table or, for type IV, crysta's derived one: false
// when crysta decides its symmetry comes from magnetic operators that form no table setting (edi ADR-0078); then
// there is no letter to show or choose. Only a table letter is a choice (letter_source).
bool takes_wyckoff_letter(const Structure& structure);

// Where a site's Wyckoff letter comes from: the ordinary table (editable), crysta's type IV
// derivation (read-only; `.` until the group verifies), or none (a type I-III structure whose
// operators form no table setting).
enum class LetterSource { Table, Magnetic, None };
LetterSource letter_source(const Structure& structure);

// crysta's one acceptance rule for a magnetic structure, on `structure` as it is (the signed group,
// the exact family, k, the moment ties, the anisotropic refusal, the metric). Throws
// std::invalid_argument naming what refuses; changes nothing.
void check_magnetic_acceptance(const Structure& structure);
// Checks a read structure's symmetry-mode family once against the file's moments, as crysta's read
// does, and records the verdict: an accepted family is the mode basis from then on. Returns why a
// refused family was refused.
std::optional<std::string> check_mode_family(Structure& structure);
// Whether the accepted magnetic modes can follow `structure` to the cell and the coordinates it has now: why not, or
// nothing when they can or when it has no such modes. Changes nothing.
std::optional<std::string> modes_refuse(const Structure& structure);
// Whether every moment and mode amplitude is one a fit may reach.
bool moments_admissible(const Structure& structure);

// The moments as crysta's load completes them (its acceptance rule): each component the site
// symmetry ties or fixes set from the free ones, and the symmetry form crysta derives; crysta
// reports each value it replaces.
// `restore`: a load, or an edit that changes no symmetry: each type IV site whose letter is stated keeps it and is
// restored from it, and only a site without one is detected.
void complete_atom_site_moments(Structure& structure, bool restore = false);

// The covariance of moment `site`'s crystal-axis components and its structure's cell that every
// displayed form's s.u. comes from: crysta's mapping of the fit's seeds through the project's
// relation graph (crysta's rule for an undefined s.u.; edi ADR-0078). Before a fit, the s.u. the
// file gives, uncorrelated.
std::array<double, 81> moment_input_covariance(const Project& model, std::size_t structure,
                                               const std::string& site);

// Every dependent's s.u. again from its relation and the held fit's seeds and correlations, as a
// load of a project holding a fit restores them (crysta's rule), and what follows from a value changed since the
// fit from what that value has now, none where somebody typed it; without a held fit from what sets it, and with `keep_stated` only where
// it has none.
void restore_dependent_uncertainties(Project& project, bool keep_stated = false);
// The same for an open project that takes what its files hold: what a symmetry tie sets has its source's uncertainty,
// whatever it held before.
void follow_dependent_uncertainties(Project& project);

// Whether a constraint may read `changed`, or a member of its shared group, by the fit's list: a fit is held, the
// parameter has no uncertainty now and an alias names it, or names a follower. The constraint counts it while it is
// fixed at its fitted value (ADR-0152).
bool counts_by_fit_list(Project& project, const Parameter& changed);

// The free flags of `changed` are others now: the uncertainties that follow from one the fit's list speaks for are
// asked again, once for all.
void follow_free_flags(Project& project, const std::vector<const Parameter*>& changed);
// After a load, before the call above: which values the file writes without a number have an unknown uncertainty.
void settle_read_uncertainties(Project& project);
// Whether `parameter` still has the value the fit's list gives it, `row`, in the digits a file has.
bool holds_fitted_value(const Project& project, const Parameter& parameter, const FittedParameter& row);
// The parameters of the fit's list, by unique name, that have another value now: the result is from before the change.
std::vector<std::string> changed_since_fit(const Project& project);
// The experiments of the fit, by index, whose points are others now than it used: a region or reflection was excluded or
// taken back, or the measured data are new. A saved fit is known by its number of points alone.
std::vector<std::size_t> fit_points_changed(const Project& project);
// After a fit, and after a load where the saved number of points is that of the data: what the points were.
void know_fitted_points(const Project& project, ExperimentBase& experiment);
void know_saved_fit_points(Project& project);
// The experiments of a joint fit whose weight is another than in that fit.
std::vector<std::size_t> fit_weights_changed(const Project& project);
// Whether the model lost something the fit used: its mark (FitResultRecord::lost_part), or a parameter of its list gone since.
bool fit_lost_part(const Project& project);
// What the fit's result depended on, remembered where it ends, for the two below.
void know_fit_inputs(Project& project);
// What the result depends on beside the fit's list and points, and is another now, while the project is open: the
// parameters by unique name, fixed ones first of all, and whether the model itself is another. A name, a Free box or a
// limit is no part of it, and what a relation sets is named only where nothing it could follow from is.
struct FitInputsChanged {
    std::vector<std::string> values;
    bool model = false;
    bool any() const { return model || !values.empty(); }
};
FitInputsChanged fit_inputs_changed(const Project& project);
// Whether the fit's result is of other values, points or parts than the project has now ("Outdated").
bool fit_outdated(const Project& project);
// Whether the result is known to be of what the project has now, which a save asks before it works its figures out again.
// Not so of a file that does not say which points and weights its fit had, though nothing calls that result outdated.
bool fit_known_current(const Project& project);

// A new atom site for `structure` (the owner, 2026-10-11): an element crysta computes for neutrons and for X-rays,
// preferring one the structure does not hold yet, labelled by its element and the next free number; on the space
// group's general position (its highest-multiplicity letter) at random fractional coordinates rounded to three
// decimals, drawn again while a symmetry operation other than the identity maps them onto themselves. `random`
// returns numbers in [0, 1): the caller's random source, so a test can fix it. A space group crysta cannot resolve
// leaves the site without a letter.
AtomSite new_atom_site(const Structure& structure, const std::function<double()>& random);

// The atom types a site of `structure` may take: the types crysta's scattering table holds for the probe and source of
// each experiment linking it (isotopes with neutrons, ions and deuterium with X-rays), sorted and without repeats.
// With no experiment linking it, the elements a new atom may take, and D and 2H.
std::vector<std::string> atom_types(const Project& project, const Structure& structure);
// Whether a site of `structure` may take `type` when it is typed rather than picked from atom_types: every experiment
// linking the structure computes with it in its selected source, by crysta's rules (an isotope scatters X-rays as its
// element; a neutron length is found as a calculation finds it, so an ion takes its element's and D and 2H are one
// atom). With no experiment linking it, both default tables must compute with it.
bool atom_type_computes(const Project& project, const Structure& structure, const std::string& type);
// Fills the tables' type lists atom_types reads, for the default sources: called once off the GUI thread at start.
void warm_atom_types();

// One type of an element in a neutron table (ADR-0151 §4): the key the table spells it by ("Fe", "57Fe", "D"),
// its mass number (0 for the natural mixture), b_c in fm with an absorber's published imaginary part, and the incoherent and
// absorption cross-sections in barn.
struct IsotopeRow {
    std::string key;
    int mass_number = 0;
    // The neutron numbers shown, NaN where the table shown has none (an X-ray ion, a length the structure declares).
    double b_real_fm = 0.0;
    double b_imag_fm = 0.0;
    double incoherent_xs = 0.0;
    double absorption_xs = 0.0;
    // Whose numbers they are: a neutron source's name, "structure" for the structure's own lengths, empty for none.
    std::string source;
    std::vector<std::string> papers{};  // the publications of its numbers other than that source's own table
};
// The types of `element` a site of `structure` may take, as atom_type_computes admits them for every experiment
// linking the structure: the natural mixture first, then the isotopes by mass number, then the ions, with the numbers
// of the one neutron table the structure reads — its own lengths when a neutron experiment selects no source and the
// structure declares them, else the first linked neutron experiment's source, else the default neutron table for a
// structure no experiment links; a structure X-ray experiments alone link lists its ions without numbers. D stands for
// 2H. Empty for an element no table holds.
std::vector<IsotopeRow> atom_type_isotopes(const Project& project, const Structure& structure, const std::string& element);

// The atom types, each with the share of |b|² left out in whole percent, whose neutron scattering length has an imaginary part that the
// calculation leaves out and that matters: 1 % of |b|² or more, as |b|² is the atom's own intensity. In practice the
// strong absorbers (Sm, Gd, Eu, Cd) and some isotopes. Of the structures `experiment` links, or of every neutron
// experiment's; not of one whose intensities are extracted (Le Bail, Pawley), which uses a scattering length only for its start values.
std::map<std::string, long> incomplete_neutron_lengths(const Project& project, const ExperimentBase* experiment = nullptr);

// What they mean for the results, in words; empty without such an atom.
std::string incomplete_neutron_lengths_note(const Project& project);

// Whether `note` is said of this project for the first time; its loading and its calculations share the answer.
bool first_told(const Project& project, const std::string& note);

// What the time-of-flight calibration's term in 1/d, which the calculation leaves out, means for each experiment that
// has one: only for the values not named yet in this project, which are then named. `ended` takes the earlier notes that no
// longer hold.
std::vector<std::string> new_reciprocal_notes(const Project& project, std::vector<std::string>* ended = nullptr);

// The atom types of sites with a moment whose europium names no ion: crysta takes them as Eu2+, where an older project
// or another program may mean Eu3+.
std::vector<std::string> assumed_europium(const Structure& structure);

// Sets a site's ADP type and converts its values, through crysta's conversion (ADR-0027):
// to an isotropic type the site keeps its equivalent isotropic value; to an anisotropic one it
// gets a tensor row holding the tensor of its current values, and a row it no longer needs is
// removed. Throws std::invalid_argument for a type that is not Biso, Uiso, Bani, Uani or beta.
void change_adp_type(Structure& structure, AtomSite& site, const std::string& adp_type);
// The structure's propagation vectors replaced by `rows` (id, `kx,ky,kz`), each id given and
// unique, once crysta's rule admits them all (I7: a vector the cell and the signed group can carry,
// no two alike); a refusal throws its reason and leaves the vectors as they were (edi ADR-0078).
void set_propagation_vectors(Structure& structure, std::vector<std::pair<std::string, std::string>> rows);
// The structure's magnetic operators and centring vectors replaced by `operations` and `centerings` (id, triplet with
// its sign) and, when given, its group names, once crysta's rule admits the signed group and the propagation vectors
// with it; a refusal throws its reason and leaves the structure as it was.
void set_magnetic_symmetry(Structure& structure, std::vector<std::pair<std::string, std::string>> operations,
                           std::vector<std::pair<std::string, std::string>> centerings,
                           const std::optional<crysta::MagneticGroupName>& group = std::nullopt);
// Whether the parent space group holds the child's operations and lattice, tested as a declared one.
bool magnetic_parent_holds(const Structure& structure);
// A declared parent space group that does not hold the new operations is replaced by the group's own in the same edit.
// This says so by name, comparing the description before the edit with the structure after it; empty when it was kept.
std::string replaced_magnetic_parent(const MagneticDescription& before, const Structure& after);
// The same with a group from crysta's table of the 1651 magnetic space groups, by BNS number, in its BNS setting.
void set_magnetic_space_group(Structure& structure, const std::string& number_bns);
// A magnetic structure read without `_space_group` (edi ADR-0078, site symmetry from the magnetic group): for types
// I-III the family group (the operations with time reversal ignored) is a table setting of the IT number its parent or
// its BNS number names. That setting becomes the structure's space group, so Wyckoff letters, multiplicities and
// coordinate ties come from the table and the cell and positions stay fittable. False, and nothing changed, when no
// setting matches (a type IV group, a setting the table does not hold): the symmetry then comes from the operators.
bool adopt_magnetic_family_setting(Structure& structure, bool after_edit = false);
// States the settings an older file leaves out: files used to mean origin choice 1 by the parent's number alone and in
// the BNS transform. The choice the operations fit is kept, choice 2 when both do, so a save names it.
void state_older_settings(MagneticDescription& magnetic);
// Whether the structure's BNS transform, when it parses and the family is a table setting, maps the BNS standard onto
// its operations (edi ADR-0078). A transform that does not parse is descriptive text and claims nothing.
bool bns_transform_consistent(const MagneticDescription& magnetic);
// Crystal or Magnetic (edi ADR-0078). Magnetic: a structure whose symmetry is a magnetic space group.
bool structure_magnetic(const Structure& structure);
// A magnetic phase that scatters only magnetically: every scattering length of its atom types is 0, as a magnetic-only
// phase beside its nuclear one, or a difference pattern's, declares them.
bool magnetic_only(const Structure& structure);
// Whether the structure is described by symmetry modes: crysta admitted a magnetic, displacive, occupancy or strain
// mode family, so the structure holds its amplitude rows. A family crysta refuses stays text and leaves the
// structure atom-based.
bool structure_mode_based(const Structure& structure);
// The amplitude rows made to match the families the structure's `_iso_` text holds: one per mode, a magnetic mode's
// valued as its moments give it, a displacive, occupancy or strain mode's as the text gives it. A file read calls it.
void sync_mode_amplitudes(Structure& structure);
// The moments, coordinates, occupancies and cell set to what the amplitudes give, and the family text rewritten to
// match, so the structure shows what a calculation uses. Returns whether anything changed.
bool follow_mode_amplitudes(Structure& structure);
// The fields in an ISODISTORT label. An unrecognised label stays whole in mode.
struct ModeLabelParts {
    std::string parent, k, irrep, direction, site, wyckoff, mode;
};
ModeLabelParts split_mode_label(std::string_view label);

// One mode of a Mode-based structure, in mode order: its row id, type, number and ISODISTORT label, the label's
// parts (the irrep, its order-parameter direction, the short name after the site), the sites it moves (empty for
// strain) and its amplitude parameter.
struct DistortionModeRow {
    std::string id;
    std::string type;
    std::string number;
    std::string label;
    std::string irrep;
    std::string direction;
    std::string short_name;
    std::vector<std::string> sites;
    const Parameter* amplitude = nullptr;
};
std::vector<DistortionModeRow> distortion_mode_rows(const Structure& structure);
// The mode types crysta can describe a structure by and convert: `displacive`, `occupancy`, `strain`.
const std::vector<std::string>& distortion_mode_types();
// Set the selected families (displ, occ, strain, mag), using the structure's own parent record. A refusal leaves the structure
// and its fit history unchanged. Clearing a family keeps the physical values its amplitudes gave.
void set_structure_mode_families(Structure& structure, const std::vector<std::string>& families,
                                 std::vector<std::string>* changed_references = nullptr);
// Makes a Crystal structure Magnetic with the grey group of its space group (every moment zero by symmetry until a
// magnetic subgroup is chosen), or a Magnetic one the Crystal its atoms form, its moments and other magnetic data
// dropped: in the present cell when a table setting has that space group there, else in the group's standard setting,
// with the linked experiments' scales, uniaxial size axes, Stephens terms and special reflections following the cell.
// A refusal throws its reason and leaves the structure as it was.
void set_structure_magnetic(Structure& structure, bool magnetic);
// A site's element (the owner, 2026-11-19): a moment the new element has no magnetic ion for goes, and a magnetic
// form-factor row for an element no site has any more goes, so no ion of the former element stays offered or saved.
void set_site_type(Structure& structure, AtomSite& site, const std::string& type_symbol);
// A form-factor coefficient the type's approximation does not use, or whose term its ion's table (or its given
// coefficients) does not carry, keeps its value and is fixed: a fit cannot vary it (the owner, 2026-11-19).
void fix_unusable_coefficients(Structure& structure, const std::string& type_symbol);
// A magnetic structure read with a declared `_space_group` and no BNS number: its group is named from that declared
// family setting (not from a parent), so a save, which writes no `_space_group`, keeps the family.
void identify_declared_magnetic_family(Structure& structure);
// The tabulated settings of a Magnetic structure's own space group (time reversal ignored), each as its transform from
// the BNS standard, `a,b,c;0,0,0` first (the owner, 2026-11-19).
std::vector<std::string> magnetic_setting_transforms(const Structure& structure);
// What crysta's table gives for a magnetic group a file may leave out: the OG number and symbol, the transform from the
// BNS to the OG setting, and the point group's UNI symbol. All empty for a BNS number the table does not have.
struct TableMagneticSymbols {
    std::string number_og, name_og, og_setting, point_group_name_uni;
};
TableMagneticSymbols table_magnetic_symbols(const std::string& number_bns);
// The UNI symbol of a magnetic structure's point group from its operators, where its BNS number names none: the point
// group of crysta's table groups with the same elements, counted by kind (each rotation's determinant and trace, and
// whether it reverses time, none of which a setting changes). Empty where no table group, or table groups of more than
// one point-group symbol, match.
std::string point_group_from_operators(const Structure& structure);
// The setting the Setting field shows: the BNS transform a file or an edit gave, else the held table setting's own
// transform; empty for an operators-only structure without one.
std::string held_magnetic_setting(const Structure& structure);
// One of those settings: the BNS table group's operations in it, the transform kept as the transforms loop's BNS row. A
// setting not in the list is refused.
void set_magnetic_setting(Structure& structure, const std::string& transform);

// Why a type IV setting change of `structure` would leave fit state or a linked experiment's indexed input in the old
// axes, or empty when nothing does. `project` is the structure's own (null for a detached one, whose fit state is still
// checked). set_magnetic_setting refuses with it for a type IV structure, and set_structure_magnetic, with `to_crystal`
// (the moments' own fit state goes with them), when the crystal needs other axes.
std::string setting_change_refusal(const Project* project, const Structure& structure, bool to_crystal = false);

// One tensor row for each anisotropic site and none for any other (diffraction-lib's
// _sync_atom_site_aniso): a missing row holds the tensor of the site's isotropic value, through
// crysta's conversion; a row no anisotropic site names is removed. Each tensor is then completed
// (complete_atom_site_aniso).
void sync_atom_site_aniso(Structure& structure);

// Each anisotropic site's tensor as its site symmetry ties it, through crysta (a fixed component 0, a tied one its
// expression over the free ones), and its adp_iso the tensor's equivalent value. Only values that change are
// written. Every public edit of a tensor or a site, a load and sync_atom_site_aniso end with it, so a read never
// sees followers or an equivalent from an earlier tensor.
void complete_atom_site_aniso(Structure& structure);

// The part of sync_atom_site_aniso that adds a tensor row for each anisotropic site without one,
// leaving every other row and each site's adp_iso as they are. A component that comes out exactly
// 0 carries no uncertainty.
void add_missing_aniso_rows(Structure& structure);

// An anisotropic site's tensor as U* (the CIF U scaled by the reciprocal lengths)
// at the structure's symmetry-completed cell, or nullopt for an isotropic site, a site with no
// tensor row or a cell crysta refuses.
std::optional<std::array<double, 6>> site_u_star(const Structure& structure, const AtomSite& site);

}  // namespace edi

#endif  // EDI_SYMMETRY_HPP
