// SPDX-License-Identifier: BSD-3-Clause
#include "gsas_project.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <limits>
#include <filesystem>
#include <format>
#include <fstream>
#include <map>
#include <numbers>
#include <numeric>
#include <optional>
#include <set>

#include "crysta/cell_symmetry.hpp"
#include "crysta/magnetic.hpp"
#include "crysta/symmetry.hpp"
#include "edi/ascii_text.hpp"
#include "edi/categories.hpp"
#include "edi/io.hpp"
#include "edi/project_import.hpp"
#include "edi/selectors.hpp"
#include "edi/symmetry.hpp"
#include "gpx_project.hpp"
#include "gpx_records.hpp"
#include "identity_bridge.hpp"
#include "import_symmetry.hpp"
#include "joined_text.hpp"

namespace edi {
namespace {
using gpx::refuse;
using gpx::require;
using json::Value;
namespace fs = std::filesystem;

// The import's notes about items it converts with a different calculation (ADR-0097), set for one load.
thread_local const WarningSink* conversion_notes = nullptr;

void note(const std::string& message) {
    if (conversion_notes != nullptr && *conversion_notes) {
        (*conversion_notes)(message);
    }
}
constexpr std::size_t max_gsas_bytes = std::size_t{16} * 1024U * 1024U;

std::string lowercase_filename(const std::string& path) {
    auto filename = fs::path(path).filename().string();
    return ascii_lower(std::move(filename));
}

std::string bounded_file(const std::string& path) {
    require(fs::is_regular_file(path), "expected a regular file");
    const auto size = fs::file_size(path);
    require(size > 0 && size <= max_gsas_bytes, "unsupported GSAS-II project size");
    std::ifstream in(path, std::ios::binary);
    require(in.is_open(), "cannot read project file");
    std::string bytes(static_cast<std::size_t>(size), '\0');
    require(static_cast<bool>(in.read(bytes.data(), static_cast<std::streamsize>(size))) &&
                in.peek() == std::char_traits<char>::eof() && !in.bad(),
            "GSAS-II project file changed or could not be read");
    return bytes;
}

void shape(const Value& value, std::initializer_list<std::string_view> required,
           std::initializer_list<std::string_view> optional = {}) {
    std::set<std::string_view> remaining(required);
    std::set<std::string_view> optional_keys(optional);
    for (const auto& [key, field] : value.object("GSAS-II bundle object")) {
        if (remaining.erase(key) == 0 && optional_keys.erase(key) == 0) {
            gpx::refuse("unexpected or duplicate GSAS-II bundle field " + key);
        }
        static_cast<void>(field);
    }
    require(remaining.empty(),
            remaining.empty() ? ""
                              : "missing GSAS-II bundle field " + std::string(*remaining.begin()));
}

double finite(const Value& item, const char* name) {
    const double numeric = item.number(name);
    require(std::isfinite(numeric), std::string(name) + " must be finite");
    return numeric;
}

Parameter parameter(const Value& item, const char* name) {
    const auto& pair = item.array(name);
    require(pair.size() == 2, std::string("expected value and refine flag for ") + name);
    Parameter out(0., {}, pair[1].boolean(name));
    take_value(out, finite(pair[0], name));
    return out;
}

Parameter with_spec(Parameter value, const ParameterSpec& spec) {
    value.spec = &spec;
    return value;
}

void assign_parameter(Parameter& target, const Parameter& value) {
    target.value = value.value.get();
    target.given = value.given;
    target.free = value.free.get();
    target.uncertainty = value.uncertainty.get();
}

using detail::SymmetryRow;

std::optional<int> ticks_of(double shift) {
    const double folded = shift - std::floor(shift);
    const auto ticks = std::lround(24 * folded);
    if (std::abs(folded - static_cast<double>(ticks) / 24) >= 1e-6) return std::nullopt;
    return static_cast<int>(ticks % 24);
}

void set_shift(SymmetryRow& row, std::size_t axis, double fraction) {
    const auto ticks = ticks_of(fraction);
    require(ticks.has_value(), "unsupported fractional GPX symmetry translation");
    row[axis + 9] = *ticks;  // NOLINT(bugprone-unchecked-optional-access): required above
}

crysta::SpaceGroup standard_group(const Value& phase) {
    const auto& name = phase.at("space_group").string("space group");
    const auto& operators = phase.get("operators");
    if (operators.is_null()) {
        return crysta::resolve_space_group_by_hm(name);
    }
    std::set<SymmetryRow> source;
    for (const auto& op : operators.array("operators")) {
        const auto& values = op.array("operator");
        require(values.size() == 12, "invalid symmetry operator width");
        SymmetryRow row{};
        for (std::size_t i = 0; i < 9; ++i) {
            const double value = finite(values[i], "rotation entry");
            require(value == -1 || value == 0 || value == 1, "invalid symmetry rotation");
            row[i] = static_cast<int>(value);
        }
        for (std::size_t i = 0; i < 3; ++i)
            set_shift(row, i, finite(values[i + 9], "translation entry"));
        source.insert(row);
    }
    for (auto& candidate : crysta::space_groups_named(name)) {
        if (detail::symmetry_rows(candidate) == source) return candidate;
    }
    gpx::refuse("No EasyDiffraction space-group setting matches GPX operators for " + name);
}


void apply_magnetic_model(Structure& structure, const crysta::SpaceGroup& group,
                          const Value& model) {
    if (model.is_null()) return;
    shape(model, {"operations", "moments", "group"}, {"paired", "d_min", "site_flags"});
    const auto& rows = model.at("operations").array("magnetic operations");
    std::map<SymmetryRow, int> signs;
    for (const auto& op : rows) {
        if (const auto* text = std::get_if<std::string>(&op.data)) {
            const auto parsed = crysta::parse_magnetic_operation(*text);
            SymmetryRow row{};
            std::copy(parsed.rotation.begin(), parsed.rotation.end(), row.begin());
            for (std::size_t i = 0; i < 3; ++i) set_shift(row, i, parsed.translation[i]);
            require(signs.emplace(row, parsed.theta).second, "duplicated magnetic operator");
            continue;
        }
        const auto& values = op.array("magnetic operator");
        require(values.size() == 13, "invalid magnetic operator width");
        SymmetryRow row{};
        for (std::size_t i = 0; i < 9; ++i) {
            const double value = finite(values[i], "magnetic rotation");
            require(value == -1 || value == 0 || value == 1, "invalid magnetic rotation");
            row[i] = static_cast<int>(value);
        }
        for (std::size_t i = 0; i < 3; ++i)
            set_shift(row, i, finite(values[i + 9], "magnetic translation"));
        const double sign = finite(values.back(), "magnetic spin");
        require((sign == 1 || sign == -1) && signs.emplace(row, static_cast<int>(sign)).second,
                "invalid or duplicated magnetic operator");
    }

    MagneticDescription magnetism;
    magnetism.group.name_bns = model.at("group").string("magnetic group");
    const auto group_operations = crysta::symmetry_operations(group);
    require(group_operations.size() == signs.size(), "magnetic and nuclear symmetries differ");
    for (const auto& op : group_operations) {
        SymmetryRow row{};
        std::copy(op.rotation.begin(), op.rotation.end(), row.begin());
        for (std::size_t i = 0; i < 3; ++i) set_shift(row, i, op.translation[i]);
        const auto sign = signs.find(row);
        require(sign != signs.end(), "magnetic and nuclear spatial operators differ");
        magnetism.operations.emplace_back(std::to_string(op.id),
                                          op.xyz + (sign->second > 0 ? ",+1" : ",-1"));
    }
    structure.magnetic = std::move(magnetism);

    for (const auto& record : model.at("moments").array("magnetic moments")) {
        const auto& values = record.array("magnetic moment");
        require(values.size() == 6, "invalid magnetic moment width");
        const auto& id = values[0].string("magnetic atom");
        const auto site = std::find_if(structure.atom_sites.begin(), structure.atom_sites.end(),
                                       [&](const auto& item) { return item->id.value() == id; });
        require(site != structure.atom_sites.end(), "magnetic moment has no nuclear site");
        AtomSiteMoment moment;
        moment.id = id;
        auto axes = moment.parameters();
        const auto& flags = values[5].array("moment refine flags");
        require(flags.size() == 3, "invalid magnetic refine flags");
        for (std::size_t i = 0; i < axes.size(); ++i) {
            axes[i]->value = finite(values[i + 2], "moment component");
            axes[i]->free = flags[i].boolean("moment refine flag");
        }
        structure.atom_site_moment.push_back(moment);
        const auto type = detail::gsas_ion_symbol(values[1].string("magnetic ion"));
        const auto& element = (*site)->type_symbol.value();
        MagneticFormFactor factor;
        factor.id = element;
        factor.ion = type;
        const bool known = std::any_of(
            structure.magnetic_form_factors.begin(), structure.magnetic_form_factors.end(),
            [&](const auto& prior) {
                if (prior->id.value() != element) return false;
                require(prior->ion.value() == type, "one element has distinct magnetic ions");
                return true;
            });
        if (!known) structure.magnetic_form_factors.push_back(factor);
    }
    complete_atom_site_moments(structure, true);  // an import: restored where lettered, else detected once
}

Structure structure_model(const Value& phase, bool nuclear_neutron_only) {
    shape(phase, {"name", "space_group", "cell", "atoms"},
          {"operators", "cell_refine", "atom_flags", "site_codes", "magnetic", "laue", "unique_axis"});
    Structure structure;
    structure.name = "phase";
    const auto group = standard_group(phase);
    structure.space_group.name_h_m = group.name_h_m;
    if (!phase.get("operators").is_null() && group.name_h_m != "P n m a")
        structure.space_group.coord_system_code = group.coord_system_code;
    const auto freedom = crysta::cell_freedom(group);
    const auto& cell_flag = phase.get("cell_refine");
    const auto& cell = phase.at("cell").array("cell");
    const auto parameters = structure.cell.parameters();
    require(cell.size() == parameters.size(), "expected six cell parameters");
    for (std::size_t i = 0; i < cell.size(); ++i) {
        const double value = finite(cell[i], "cell parameter");
        require(value > 0 && (i < 3 || value < 180), "invalid unit cell");
        take_value(*parameters[i], value);
        parameters[i]->free = !cell_flag.is_null() && cell_flag.boolean("cell refine") &&
                              freedom.follows[i] == static_cast<int>(i);
    }
    const auto& atoms = phase.at("atoms").array("atoms");
    require(!atoms.empty() && atoms.size() <= 10'000, "unsupported atom count");
    const auto& atom_flags = phase.get("atom_flags");
    if (!atom_flags.is_null())
        require(atom_flags.array("atom flags").size() == atoms.size(), "invalid atom flags");
    for (std::size_t index = 0; index < atoms.size(); ++index) {
        const auto& row = atoms[index].array("atom");
        require(row.size() == 7 || row.size() == 13,
                "expected isotropic or anisotropic atom fields");
        AtomSite site;
        const auto& id = row[0].string("atom id");
        const auto& element = row[1].string("atom element");
        require(!id.empty() && id.size() <= 64 &&
                    std::all_of(id.begin(), id.end(),
                                [](unsigned char ch) {
                                    return std::isalnum(ch) || ch == '_' || ch == '-' || ch == '.';
                                }),
                "invalid GPX atom id");
        require(!element.empty() && element.size() <= 8 &&
                    std::all_of(element.begin(), element.end(),
                                [](unsigned char ch) {
                                    return std::isalnum(ch) || ch == '+' || ch == '-';
                                }),
                "invalid GPX atom type");
        site.id = id;
        site.type_symbol = nuclear_neutron_only ? element.substr(0, element.find_first_of("+-"))
                                                : detail::gsas_ion_symbol(element);
        site.adp_type = row.size() == 7 ? "Uiso" : "Uani";
        const auto atomic = site.parameters();
        for (std::size_t i = 0; i < atomic.size(); ++i) {
            take_value(*atomic[i], finite(row[i + 2], "atom parameter"));
        }
        require(site.occupancy.value.get() >= 0 && site.occupancy.value.get() <= 1 &&
                    site.adp_iso.value.get() >= 0,
                "GPX occupancy or Uiso is outside the EasyDiffraction model domain");
        site.wyckoff_letter = detail::inferred_wyckoff_letter(structure, site);
        if (!atom_flags.is_null()) {
            const auto& flags = atom_flags.array("atom flags")[index].string("atom flags");
            require(std::all_of(flags.begin(), flags.end(),
                                [](char flag) {
                                    return flag == 'X' || flag == 'U' || flag == 'F' ||
                                           flag == ' ';
                                }),
                    "unsupported GPX site refine flag " + flags);
            site.fract_x.free = site.fract_y.free = site.fract_z.free =
                flags.find('X') != std::string::npos;
            site.occupancy.free = flags.find('F') != std::string::npos;
            site.adp_iso.free = flags.find('U') != std::string::npos;
        }
        if (row.size() == 13) {
            AtomSiteAniso tensor;
            tensor.id = site.id.value();
            const auto components = tensor.parameters();
            for (std::size_t i = 0; i < components.size(); ++i) {
                take_value(*components[i], finite(row[i + 7], "anisotropic displacement"));
                components[i]->free = site.adp_iso.free.get();
            }
            site.adp_iso.free = false;
            structure.atom_site_aniso.push_back(tensor);
        }
        structure.atom_sites.push_back(site);
    }
    if (!structure.atom_site_aniso.empty()) complete_atom_site_aniso(structure);
    apply_magnetic_model(structure, group, phase.get("magnetic"));
    detail::assign_letters(structure);
    return structure;
}

// GSAS-II changed what two numbers mean: from revision 4919 on the scale no longer includes the step of a
// constant-wavelength pattern, and from 5777 on a Debye-Scherrer displacement moves a peak twice as far (ADR-0097).
constexpr int kScaleRevision = 4919;
constexpr int kDisplacementRevision = 5777;

// The factors that turn a histogram's saved numbers into those of the revision this import follows.
struct SavedRules {
    double scale = 1.;
    double displacement = 1.;
};

// The number that starts GSAS-II's LastSavedUsing: "3438", "5849 git 1dd43114 script", "#5849, v5.11.0 git 1dd43114".
std::optional<int> saved_revision(const Value& saved) {
    if (saved.is_null()) return std::nullopt;
    std::string_view text = saved.string("GSAS-II revision");
    if (text.starts_with('#')) text.remove_prefix(1);
    const std::string number(text.substr(0, text.find_first_not_of("0123456789")));
    if (number.empty() || number.size() > 9) return std::nullopt;
    return std::stoi(number);
}

// The step in degrees of up to ten equal parts of a pattern. A gap, where points were left out, is not a step.
std::vector<double> pattern_steps(const json::Array& rows) {
    std::vector<double> steps;
    for (std::size_t i = 1; i < rows.size(); ++i) {
        steps.push_back(finite(rows[i].array("observation").at(0), "two-theta") -
                        finite(rows[i - 1].array("observation").at(0), "two-theta"));
        require(steps.back() > 0, "expected ascending observation coordinates");
    }
    require(!steps.empty(), "expected at least two observations");
    const std::size_t parts = std::clamp<std::size_t>(steps.size() / 20, 1, 10);
    std::vector<double> out;
    for (std::size_t part = 0; part < parts; ++part) {
        const auto at = [&](std::size_t k) {
            return steps.begin() + static_cast<std::ptrdiff_t>(k * steps.size() / parts);
        };
        std::vector<double> own(at(part), at(part + 1));
        if (own.empty()) continue;
        const auto middle = own.begin() + static_cast<std::ptrdiff_t>(own.size() / 2);
        std::nth_element(own.begin(), middle, own.end());
        const double widest = 1.5 * *middle;
        std::erase_if(own, [&](double step) { return step > widest; });
        out.push_back(std::accumulate(own.begin(), own.end(), 0.) / static_cast<double>(own.size()));
    }
    return out;
}

// Whether a stored calculated pattern has the older scale: the points of its peaks add up to the intensities, and by
// the present rule to the intensities over the step. None when they do neither, or when the step is near 0.01 degrees.
std::optional<bool> older_scale(const Value& peak_sum, double step) {
    if (peak_sum.is_null()) return std::nullopt;
    const double sum = finite(peak_sum, "stored peak sum");
    const bool older = std::abs(sum - 1) < 0.1, present = std::abs(sum * step - 1) < 0.1;
    return older == present ? std::nullopt : std::optional(older);
}

// The revision names who saved the file, not who fitted it, so the scale's rule comes from the stored pattern first.
std::vector<SavedRules> saved_rules(const Value& source, const json::Array& histograms) {
    std::vector<SavedRules> out(histograms.size());
    const auto revision = saved_revision(source.get("last_saved_using"));
    const bool older_revision = revision && *revision < kScaleRevision;
    bool unknown = false, shifted = false, scales = false, displacements = false;
    std::optional<bool> overruled;  // a stored pattern says otherwise than the revision: whether it is the older scale
    for (std::size_t i = 0; i < histograms.size(); ++i) {
        const auto& histogram = histograms[i];
        if (histogram.at("type").string("histogram type") == "PNT") continue;
        bool moved = false;
        if (!histogram.at("sample").get("radius_mm").is_null()) {
            for (const char* key : {"displace_x", "displace_y"}) {
                const auto shift = parameter(histogram.at("sample").at(key), key);
                moved = moved || shift.free.get() || shift.value.get() != 0;
            }
            shifted = shifted || moved;
            if (revision && *revision < kDisplacementRevision) {
                out[i].displacement = 0.5;
                displacements = displacements || moved;
            }
        }
        const auto& peak_sum = histogram.get("peak_sum");
        if (peak_sum.is_null() && !older_revision) {
            unknown = unknown || !revision;
            continue;
        }
        const auto steps = pattern_steps(histogram.at("observations").array("observations"));
        const double step =
            100 * std::accumulate(steps.begin(), steps.end(), 0.) / static_cast<double>(steps.size());
        const auto stored = older_scale(peak_sum, step);
        unknown = unknown || (!revision && !(stored && (*stored || !moved)));
        if (stored && *stored != older_revision) overruled = stored;
        if (!stored.value_or(older_revision)) continue;
        // The points of a peak added up to its intensity; now its area in hundredths of a degree is the intensity.
        out[i].scale = step;
        scales = true;
        const auto [least, most] = std::minmax_element(steps.begin(), steps.end());
        if (*most > 1.02 * *least) {
            note("the step of " + histogram.at("name").string("histogram name") +
                 " varies, and the older meaning of the scale makes it part of every peak's height; fit the scale "
                 "again");
        }
    }
    if (unknown) {
        note("the file does not say which GSAS-II revision saved it and is read by the present rules; if it was "
             "last fitted before June 2021, fit the scale again, and if before April 2024, the sample displacement "
             "too");
    }
    if (overruled || scales || displacements) {
        const std::string what = !displacements ? "scale"
                                 : !scales      ? "sample displacement"
                                                : "scale and sample displacement";
        std::string text = revision ? "GSAS-II revision " + std::to_string(*revision) + " saved this file"
                                    : "the file does not say which GSAS-II revision saved it";
        text += !overruled   ? " with an older meaning of the " + what
                : *overruled ? ", but its stored pattern has the older meaning of the scale"
                             : ", but its stored pattern has the present meaning of the scale";
        if (scales || displacements) {
            text += "; the import converts the " + what +
                    " to the present one, so the numbers differ from those in the file";
        }
        // A pattern with the older scale is from before the displacement changed too, so halving it was right.
        if (overruled && shifted && !(*overruled && displacements)) {
            text += "; the sample displacement may need a new fit";
        }
        note(text);
    }
    return out;
}

void cw_profile(BraggPdExperiment& experiment, const Value& instrument, const Value& sample,
                const SavedRules& rules) {
    shape(instrument, {"Lam", "Zero", "U", "V", "W", "X", "Y", "SH/L"},
          {"Lam2", "ratio", "polarization", "azimuth", "Z"});
    const auto lam = parameter(instrument.at("Lam"), "Lam");
    const auto axial = parameter(instrument.at("SH/L"), "SH/L");
    require(lam.value.get() > 0, "expected a positive wavelength");
    require(!axial.free.get() || axial.value.get() >= 0.002,
            "unsupported free SH/L below the floor");
    experiment.instrument.setup_wavelength = with_spec(lam, spec::instrument_wavelength);
    experiment.instrument.calib_twotheta_offset =
        with_spec(parameter(instrument.at("Zero"), "Zero"), spec::instrument_twotheta_offset);
    const auto& radius = sample.get("radius_mm");
    if (!radius.is_null()) {
        const double mm = finite(radius, "goniometer radius");
        require(mm > 0, "invalid goniometer radius");
        const auto shift = [&](const char* key) {
            auto value = parameter(sample.at(key), key);
            value.value = value.value.get() * rules.displacement * -0.18 / (std::numbers::pi * mm);
            return value;
        };
        experiment.instrument.calib_sample_displacement =
            with_spec(shift("displace_x"), spec::instrument_sample_displacement);
        experiment.instrument.calib_sample_transparency =
            with_spec(shift("displace_y"), spec::instrument_sample_transparency);
    }
    const auto& lam2 = instrument.get("Lam2");
    const bool xray = experiment.experiment_type.effective_radiation_probe() == RadiationProbeEnum::XRAY;
    if (!lam2.is_null()) {
        experiment.instrument.setup_wavelength_2 =
            with_spec(parameter(lam2, "Lam2"), spec::instrument_wavelength_2);
        experiment.instrument.setup_wavelength_2_to_1_ratio = with_spec(
            parameter(instrument.at("ratio"), "ratio"), spec::instrument_wavelength_2_to_1_ratio);
    } else if (xray) {
        experiment.instrument.setup_wavelength_2 =
            with_spec(Parameter(0., {}), spec::instrument_wavelength_2);
        experiment.instrument.setup_wavelength_2_to_1_ratio =
            with_spec(Parameter(0., {}), spec::instrument_wavelength_2_to_1_ratio);
    }
    if (!instrument.get("polarization").is_null()) {
        const auto azimuth = parameter(instrument.at("azimuth"), "azimuth");
        require(!azimuth.free.get(), "cannot refine GPX polarization azimuth in EasyDiffraction");
        const double angle = azimuth.value.get() * std::numbers::pi / 180;
        const double cosine = std::cos(angle) * std::cos(angle);
        const auto polarization = parameter(instrument.at("polarization"), "polarization");
        const double effective = cosine + (1 - 2 * cosine) * polarization.value.get();
        experiment.instrument.setup_polarization_coefficient =
            with_spec(Parameter(effective, {}, polarization.free.get()),
                      spec::instrument_polarization_coefficient);
        experiment.instrument.setup_monochromator_twotheta =
            with_spec(Parameter(0.), spec::instrument_monochromator_twotheta);
        experiment.xray_form_factor = "it1992";
    } else if (xray) {
        experiment.instrument.setup_polarization_coefficient =
            with_spec(Parameter(0., {}), spec::instrument_polarization_coefficient);
        experiment.instrument.setup_monochromator_twotheta =
            with_spec(Parameter(0., {}), spec::instrument_monochromator_twotheta);
    }
    auto& peak = experiment.peak;
    peak.type = "cwl_tch_pseudo_voigt_fcj";
    peak.cutoff_fwhm = 50.;
    const auto aperture = std::max(axial.value.get(), 0.002) / 2;
    peak.asym_fcj_1 = Parameter(aperture, {}, axial.free.get());
    peak.asym_fcj_2 = Parameter(aperture);

    // Gaussian variance, combined Lorentzian widths, and the axial apertures
    // have different units and names in the two profiles. See edi ADR-0097.
    const auto gaussian = [&](const char* name) {
        auto value = parameter(instrument.at(name), name);
        value.value = value.value.get() * (8 * std::numbers::ln2 / 10'000.);
        return value;
    };
    const auto lorentzian = [&](const char* name) {
        auto value = parameter(instrument.at(name), name);
        value.value = value.value.get() / 100.;
        return value;
    };
    peak.broad_gauss_u = gaussian("U");
    peak.broad_gauss_v = gaussian("V");
    peak.broad_gauss_w = gaussian("W");
    peak.broad_lorentz_x = lorentzian("Y");
    peak.broad_lorentz_y = lorentzian("X");
    // GSAS-II's Lorentzian constant Z, the instrument's own term like X and Y.
    if (!instrument.get("Z").is_null()) peak.broad_lorentz_z = lorentzian("Z");
    canonicalize_peak_specs(peak);
}

void tof_profile(BraggPdExperiment& experiment, const Value& instrument) {
    shape(instrument, {"Zero", "difC", "difA", "2-theta", "alpha", "beta-0", "beta-1", "sig-0",
                       "sig-1", "sig-2", "Z", "X", "Y"});
    const auto value = [&](const char* key) { return parameter(instrument.at(key), key); };
    const auto linear = value("difC");
    assign_parameter(experiment.instrument.calib_d_to_tof_offset, value("Zero"));
    assign_parameter(experiment.instrument.calib_d_to_tof_linear, linear);
    assign_parameter(experiment.instrument.calib_d_to_tof_quadratic, value("difA"));
    auto angle = value("2-theta");
    angle.value = std::abs(angle.value.get());
    assign_parameter(experiment.instrument.setup_twotheta_bank, angle);

    auto& peak = experiment.peak;
    peak.type = "tof_jorgensen_von_dreele";
    peak.cutoff_fwhm = 50.;
    assign_parameter(peak.rise_alpha_1, value("alpha"));
    assign_parameter(peak.decay_beta_0, value("beta-0"));
    assign_parameter(peak.decay_beta_1, value("beta-1"));
    assign_parameter(peak.broad_gauss_sigma_0, value("sig-0"));
    assign_parameter(peak.broad_gauss_sigma_1, value("sig-1"));
    assign_parameter(peak.broad_gauss_sigma_2, value("sig-2"));
    assign_parameter(peak.broad_lorentz_gamma_0, value("Z"));
    assign_parameter(peak.broad_lorentz_gamma_1, value("X"));
    assign_parameter(peak.broad_lorentz_gamma_2, value("Y"));
}

// GSAS-II's generalized mustrain terms for its Laue symbol, each a form in (h, k, l), as
// GSASIIspc.MustrainNames and MustrainCoeff give them (factors 3, 2 and 4 included).
std::vector<std::pair<std::string, std::vector<detail::HklTerm>>> mustrain_terms(const std::string& laue,
                                                                                 const std::string& unique) {
    using Terms = std::vector<detail::HklTerm>;
    const auto m = [](double c, int h, int k, int l) { return detail::HklTerm{{h, k, l}, c}; };
    const Terms hexagonal{m(1, 4, 0, 0), m(1, 0, 4, 0), m(2, 3, 1, 0), m(2, 1, 3, 0), m(3, 2, 2, 0)};
    const Terms mixed_l{m(3, 2, 0, 2), m(3, 0, 2, 2), m(3, 1, 1, 2)};
    const std::vector<std::pair<std::string, Terms>> axes{
        {"S400", {m(1, 4, 0, 0)}}, {"S040", {m(1, 0, 4, 0)}}, {"S004", {m(1, 0, 0, 4)}},
        {"S220", {m(3, 2, 2, 0)}}, {"S202", {m(3, 2, 0, 2)}}, {"S022", {m(3, 0, 2, 2)}}};
    if (laue == "m3" || laue == "m3m")
        return {{"S400", {m(1, 4, 0, 0), m(1, 0, 4, 0), m(1, 0, 0, 4)}},
                {"S220", {m(3, 2, 2, 0), m(3, 2, 0, 2), m(3, 0, 2, 2)}}};
    if (laue == "6/m" || laue == "6/mmm" || laue == "3m1" || laue == "3")
        return {{"S400", hexagonal}, {"S004", {m(1, 0, 0, 4)}}, {"S202", mixed_l}};
    if (laue == "31m")
        return {{"S400", hexagonal}, {"S004", {m(1, 0, 0, 4)}}, {"S202", mixed_l}, {"S301", {m(4, 3, 0, 1)}}};
    if (laue == "3R" || laue == "3mR")
        // GSAS-II's third term counts l k^3 twice and has no h k^3; it is read as written.
        return {{"S400", {m(1, 4, 0, 0), m(1, 0, 4, 0), m(1, 0, 0, 4)}},
                {"S220", {m(3, 2, 2, 0), m(3, 2, 0, 2), m(3, 0, 2, 2)}},
                {"S310", {m(2, 1, 0, 3), m(4, 0, 3, 1), m(2, 3, 1, 0), m(2, 3, 0, 1), m(2, 0, 1, 3)}},
                {"S211", {m(4, 2, 1, 1), m(4, 1, 2, 1), m(4, 1, 1, 2)}}};
    if (laue == "4/m" || laue == "4/mmm")
        return {{"S400", {m(1, 4, 0, 0), m(1, 0, 4, 0)}},
                {"S004", {m(1, 0, 0, 4)}},
                {"S220", {m(3, 2, 2, 0)}},
                {"S022", {m(3, 2, 0, 2), m(3, 0, 2, 2)}}};
    std::vector<std::pair<std::string, Terms>> out = axes;
    if (laue == "mmm") return out;
    if (laue == "2/m") {
        if (unique == "a") {
            out.insert(out.end(), {{"S013", {m(2, 0, 1, 3)}}, {"S031", {m(2, 0, 3, 1)}}, {"S211", {m(4, 2, 1, 1)}}});
        } else if (unique == "b") {
            out.insert(out.end(), {{"S301", {m(2, 3, 0, 1)}}, {"S103", {m(2, 1, 0, 3)}}, {"S121", {m(4, 1, 2, 1)}}});
        } else {
            require(unique == "c", "invalid GSAS-II monoclinic unique axis");
            out.insert(out.end(), {{"S130", {m(2, 1, 3, 0)}}, {"S310", {m(2, 3, 1, 0)}}, {"S112", {m(4, 1, 1, 2)}}});
        }
        return out;
    }
    require(laue == "-1", "unsupported GSAS-II Laue class '" + laue + "'");
    out.insert(out.end(), {{"S310", {m(2, 3, 1, 0)}}, {"S103", {m(2, 1, 0, 3)}}, {"S031", {m(2, 0, 3, 1)}},
                           {"S130", {m(2, 1, 3, 0)}}, {"S301", {m(2, 3, 0, 1)}}, {"S013", {m(2, 0, 1, 3)}},
                           {"S211", {m(4, 2, 1, 1)}}, {"S121", {m(4, 1, 2, 1)}}, {"S112", {m(4, 1, 1, 2)}}});
    return out;
}

// One phase's GSAS-II size and mustrain as its broadening row (ADR-0129): the Isotropic, Uniaxial or
// Ellipsoid size model and the isotropic or Stephens strain model, mx as each part's Lorentzian fraction.
void phase_broadening(BraggPdExperiment& experiment, const Structure& structure, const Value& phase,
                      const Value& link, bool tof) {
    const auto model_of = [&](const char* key, const char* value_key, const char* refine_key) {
        const auto& model = link.get(key);
        if (!model.is_null()) return model;
        // A bundle written before the models were kept: isotropic and Lorentzian.
        const auto& refine = link.get(refine_key);
        const bool free = !refine.is_null() && refine.boolean("phase broadening refine flag");
        return Value(json::Object{{"model", "isotropic"},
                                  {"values", json::Array{link.at(value_key), 0., 1.}},
                                  {"refine", json::Array{free, false, false}},
                                  {"axis", json::Array{0., 0., 1.}},
                                  {"terms", json::Array{}},
                                  {"terms_refine", json::Array{}}});
    };
    const Value size = model_of("size", "size_um", "size_refine");
    const Value strain = model_of("mustrain", "microstrain_ppm", "strain_refine");
    const auto numbers = [](const Value& model, const char* key) {
        std::vector<double> out;
        for (const auto& item : model.at(key).array(key)) out.push_back(finite(item, key));
        return out;
    };
    const auto flags = [](const Value& model, const char* key) {
        std::vector<bool> out;
        for (const auto& item : model.at(key).array(key)) out.push_back(item.boolean(key));
        return out;
    };
    const std::string id = structure.name.value();
    const std::string where = "GSAS-II phase '" + id + "'";
    auto row = std::make_shared<SampleBroadening>();
    row->structure_id = id;
    const auto mixing = [&](Parameter& target, const Value& model) {
        const auto values = numbers(model, "values");
        const auto refine = flags(model, "refine");
        require(values.size() == 3 && refine.size() == 3, "invalid GSAS-II broadening values");
        require(values[2] >= 0 && values[2] <= 1, where + ": mx outside [0, 1]");
        take_value(target, values[2]);
        target.free = refine[2];
    };
    const auto refusal = [&](const char* what, const detail::NativeForm& form) {
        const auto hkl = [](const std::array<int, 3>& h) {
            return "(" + std::to_string(h[0]) + " " + std::to_string(h[1]) + " " + std::to_string(h[2]) + ")";
        };
        refuse(where + ": the " + what + " term " + form.outside + " is not kept by the Laue class " +
               form.laue_class + "; the equivalent reflections " + hkl(form.reflection) + " and " +
               hkl(form.equivalent) + " would differ in width");
    };
    // Size: GSAS-II's isotropic size is the phase's Isotropic terms; its uniaxial and general ellipsoids are a
    // Uniaxial and an Ellipsoid on GSAS-II's law, so each reproduces GSAS-II (ADR-0129).
    {
        const std::string model = size.at("model").string("size model");
        const auto values = numbers(size, "values");
        const auto refine = flags(size, "refine");
        mixing(row->size_mixing, size);
        if (model == "isotropic") {
            require(values[0] > 0, where + ": crystallite size must be positive");
            // As the strain's: one free value (the size or mx alone) moves both terms along one curve.
            const double xi = row->size_mixing.value.get();
            const bool size_free = refine[0], xi_free = refine[2];
            if ((size_free && !xi_free && xi > 0 && xi < 1) || (xi_free && !size_free))
                refuse(where + ": GSAS-II refines only one of the crystallite size and its mx, which the isotropic "
                               "Gaussian and Lorentzian size terms cannot repeat; refine both or neither in GSAS-II");
            const double wavelength =
                experiment.instrument.setup_wavelength ? experiment.instrument.setup_wavelength->value.get() : 0.;
            // A fixed size of 10⁶ µm is how an export writes no size width, since GSAS-II has no zero.
            const bool none = values[0] >= 1.e6 && !size_free && !xi_free;
            const auto terms = none ? std::array<double, 2>{0., 0.}
                                    : detail::isotropic_size_terms(values[0], xi, tof,
                                                                   tof ? experiment.instrument.calib_d_to_tof_linear
                                                                             .value.get()
                                                                       : 0.,
                                                                   wavelength);
            const bool free = size_free || xi_free;
            row->size_model = "isotropic";
            row->broad_gauss_size.value = terms[0];
            row->broad_gauss_size.free = free && (xi_free || xi < 1);
            row->broad_lorentz_size.value = terms[1];
            row->broad_lorentz_size.free = free && (xi_free || xi > 0);
            row->size_mixing.value = 1.;
            row->size_mixing.free = false;
        } else if (model == "uniaxial") {
            row->size_model = "uniaxial";
            row->axial_form = "spheroid";
            const auto axis = numbers(size, "axis");
            require(axis.size() == 3, "invalid GSAS-II size axis");
            // The axis admission every entry point shares: a non-integral GSAS-II direction is refused, not truncated.
            std::array<int, 3> admitted{};
            try {
                admitted = edi::admit_structure_axis(structure, {axis[0], axis[1], axis[2]});
            } catch (const std::invalid_argument& error) {
                require(false, where + ": GSAS-II size axis: " + error.what());
            }
            row->axis_h = admitted[0];
            row->axis_k = admitted[1];
            row->axis_l = admitted[2];
            const std::array<std::pair<const char*, std::size_t>, 2> items{{{"D_perp", 0}, {"D_par", 1}}};
            for (const auto& [label, index] : items) {
                require(values[index] > 0, where + ": crystallite size must be positive");
                auto coefficient = std::make_shared<SizeCoefficient>(id, label, values[index]);
                coefficient->value.free = refine[index];
                experiment.size_coefficients.push_back(coefficient);
            }
        } else {
            require(model == "ellipsoidal", where + ": unsupported GSAS-II size model '" + model + "'");
            row->size_model = "ellipsoid";
            row->ellipsoid_basis = "inverse_direct";
            const auto terms = numbers(size, "terms");
            const auto terms_refine = flags(size, "terms_refine");
            require(terms.size() == 6 && terms_refine.size() == 6, "invalid GSAS-II size ellipsoid");
            const auto form = detail::native_broadening_tensor(
                structure, {terms[0], terms[1], terms[2], terms[3], terms[4], terms[5]});
            if (!form.invariant) refusal("size ellipsoid", form);
            static const std::array<const char*, 6> kNames{"S11", "S22", "S33", "S12", "S13", "S23"};
            // The fit varies what GSAS-II's did: each source entry against the class's basis tensors.
            std::vector<std::vector<double>> source(6, std::vector<double>(6, 0.0));
            for (std::size_t j = 0; j < 6; ++j) source[j][j] = 1.0;
            std::vector<std::vector<double>> native;
            for (const auto& tensor : detail::native_broadening_tensor_basis(structure))
                native.emplace_back(tensor.begin(), tensor.end());
            const std::vector<bool> free = detail::native_free_set(
                source, {terms_refine.begin(), terms_refine.end()}, native, [&](std::size_t j) {
                    refuse(where + ": GSAS-II refines the size ellipsoid's " +
                           std::string(kNames[j]) +
                           " in a way the Laue class " + form.laue_class +
                           " cannot repeat (it ties that entry to others or holds it at zero); refine the tied "
                           "entries together, or fix it, in GSAS-II");
                }).free;
            for (std::size_t i = 0; i < form.labels.size(); ++i) {
                auto coefficient = std::make_shared<SizeCoefficient>(id, form.labels[i], form.coefficients[i]);
                coefficient->value.free = free[i];
                experiment.size_coefficients.push_back(coefficient);
            }
        }
    }
    // Strain: GSAS-II's CW microstrain is twice crysta's; its TOF one is the same (B24, B7).
    {
        const std::string model = strain.at("model").string("mustrain model");
        const auto values = numbers(strain, "values");
        const auto refine = flags(strain, "refine");
        const double scale = tof ? 1. : 0.25;
        mixing(row->strain_mixing, strain);
        if (model == "isotropic") {
            // The phase's two isotropic strain terms. One free value (the microstrain or mx alone)
            // moves both along one curve, which two free terms cannot repeat.
            const double xi = row->strain_mixing.value.get();
            const bool mu_free = refine[0], xi_free = refine[2];
            if ((mu_free && !xi_free && xi > 0 && xi < 1) || (xi_free && !mu_free))
                refuse(where + ": GSAS-II refines only one of the microstrain and its mx, which the isotropic "
                               "Gaussian and Lorentzian strain terms cannot repeat; refine both or neither in GSAS-II");
            const auto terms = detail::isotropic_strain_terms(
                tof ? values[0] : values[0] / 2, xi, tof,
                tof ? experiment.instrument.calib_d_to_tof_linear.value.get() : 0.);
            const bool free = mu_free || xi_free;
            row->strain_model = "isotropic";
            row->broad_gauss_strain.value = terms[0];
            row->broad_gauss_strain.free = free && (xi_free || xi < 1);
            row->broad_lorentz_strain.value = terms[1];
            row->broad_lorentz_strain.free = free && (xi_free || xi > 0);
            row->strain_mixing.value = 0.;
            row->strain_mixing.free = false;
        } else {
            require(model == "generalized", where + ": GSAS-II " + model + " mustrain has no EasyDiffraction model");
            row->strain_model = "stephens";
            const auto& laue = phase.get("laue");
            require(!laue.is_null(), where + ": the GSAS-II Laue class is not recorded");
            const auto& unique = phase.get("unique_axis");
            const auto names = mustrain_terms(laue.string("Laue class"),
                                              unique.is_null() ? std::string() : unique.string("unique axis"));
            const auto terms = numbers(strain, "terms");
            const auto terms_refine = flags(strain, "terms_refine");
            require(terms.size() == names.size() && terms_refine.size() == names.size(),
                    where + ": the generalized mustrain does not match its Laue class");
            std::vector<detail::HklTerm> polynomial;
            for (std::size_t i = 0; i < names.size(); ++i) {
                for (detail::HklTerm term : names[i].second) {
                    term.coefficient *= terms[i] * scale;
                    polynomial.push_back(term);
                }
            }
            const auto form = detail::native_broadening_form(structure, 4, polynomial);
            if (!form.invariant) {
                // Name GSAS-II's own term: the first non-zero one holding the stray monomial.
                for (std::size_t i = 0; i < names.size(); ++i) {
                    if (terms[i] == 0.) continue;
                    for (const auto& term : names[i].second) {
                        if (detail::monomial_label(term.powers, 4) == form.outside) {
                            auto named = form;
                            named.outside = names[i].first;
                            refusal("mustrain", named);
                        }
                    }
                }
                refusal("mustrain", form);
            }
            // The fit varies what GSAS-II's did: each GSAS-II term and each native coefficient as a quartic form.
            std::vector<std::vector<double>> source;
            source.reserve(names.size());
            for (const auto& entry : names) source.push_back(detail::monomial_vector(4, entry.second));
            std::vector<std::vector<double>> native;
            for (std::size_t i = 0; i < form.labels.size(); ++i) {
                std::vector<double> unit(form.labels.size(), 0.0);
                unit[i] = 1.0;
                native.push_back(detail::monomial_vector(4, detail::engine_broadening_form(structure, 4, unit)));
            }
            const std::vector<bool> free = detail::native_free_set(
                source, {terms_refine.begin(), terms_refine.end()}, native, [&](std::size_t j) {
                    refuse(where + ": GSAS-II refines the mustrain term " +
                           names[j].first + " in a way the Laue class " +
                           form.laue_class + " cannot repeat in its own terms; refine the terms it combines with "
                           "together, or fix it, in GSAS-II");
                }).free;
            for (std::size_t i = 0; i < form.labels.size(); ++i) {
                // GSAS-II's terms are in the scaled units of a microstrain in 10^-6.
                const auto plain = detail::coefficient_unit_change(detail::strain_coefficient_category(), form.labels[i]);
                auto coefficient = std::make_shared<StrainCoefficient>(id, form.labels[i], plain(form.coefficients[i]));
                coefficient->value.free = free[i];
                experiment.strain_coefficients.push_back(coefficient);
            }
        }
    }
    experiment.sample_broadening.push_back(row);
}

// A fixed background pattern with a zero series, as edi writes a line-segment background (edi ADR-0146): its corners
// are the segment points, and points on a straight line between them add nothing.
void line_segment_background(BraggPdExperiment& experiment, const Value& background) {
    const auto& coefficients = background.at("coefficients").array("background coefficients");
    require(!background.at("refine").boolean("background refine flag") &&
                std::all_of(coefficients.begin(), coefficients.end(),
                            [](const Value& c) { return finite(c, "background coefficient") == 0.; }),
            "a background pattern beside a Chebyshev series is not read");
    const double multiplier = finite(background.at("pattern_multiplier"), "background pattern multiplier");
    std::vector<double> x, y;
    for (const auto& row : background.at("pattern_observations").array("background pattern")) {
        const auto& columns = row.array("background point");
        require(columns.size() == 3, "a masked background pattern point is not read");
        x.push_back(finite(columns[0], "background position"));
        y.push_back(multiplier * finite(columns[1], "background height"));
        require(x.size() == 1 || x.back() > x[x.size() - 2], "background pattern positions must increase");
    }
    require(x.size() >= 2, "a background pattern needs two points");
    double largest = 1.;
    for (const double v : y) largest = std::max(largest, std::abs(v));
    std::vector<std::size_t> kept{0};
    for (std::size_t i = 1; i + 1 < x.size(); ++i) {
        const auto a = kept.back();
        const double along = y[a] + (y[i] - y[a]) * (x[i + 1] - x[a]) / (x[i] - x[a]);
        if (std::abs(y[i + 1] - along) > 1e-9 * largest) kept.push_back(i);
    }
    kept.push_back(x.size() - 1);
    experiment.background_type = "line-segment";
    for (const auto i : kept) {
        LineSegment point;
        point.id = std::to_string(experiment.background.size() + 1);
        point.position = x[i];
        assign_parameter(point.intensity, {y[i], {}, false});
        experiment.background.push_back(point);
    }
}

void background_model(BraggPdExperiment& experiment, const Value& background, double lo,
                      double hi) {
    shape(background, {"refine", "coefficients"},
          {"basis", "pattern", "pattern_multiplier", "pattern_observations"});
    const auto& coefficients = background.at("coefficients").array("background coefficients");
    if (!background.get("pattern").is_null()) {
        line_segment_background(experiment, background);
        return;
    }
    require(!coefficients.empty() && coefficients.size() <= 24,
            "invalid Chebyshev background order");
    experiment.background_type = "chebyshev";
    experiment.background_x_min = lo;
    experiment.background_x_max = hi;
    const bool free = background.at("refine").boolean("background refine flag");
    std::vector<double> terms(coefficients.size());
    const auto& basis = background.get("basis");
    if (!basis.is_null() && basis.string("background basis") == "chebyschev") {
        // Expand powers of the normalised coordinate in the Chebyshev basis.
        std::vector<double> power(terms.size());
        power.at(0) = 1;
        for (std::size_t i = 0; i < terms.size(); ++i) {
            const auto coefficient = finite(coefficients[i], "background coefficient");
            for (std::size_t j = 0; j <= i; ++j) terms[j] += coefficient * power[j];
            if (i + 1 == terms.size()) break;
            std::vector<double> next(terms.size());
            next[1] = power[0];
            for (std::size_t j = 1; j <= i; ++j) {
                next[j - 1] += power[j] / 2;
                next[j + 1] += power[j] / 2;
            }
            power = std::move(next);
        }
    } else {
        require(basis.is_null() || basis.string("background basis") == "chebyschev-1",
                "unsupported GSAS-II background basis");
        for (std::size_t i = 0; i < terms.size(); ++i)
            terms[i] = finite(coefficients[i], "background coefficient");
    }
    for (std::size_t i = 0; i < terms.size(); ++i) {
        PolynomialTerm term;
        term.id = std::to_string(i + 1);
        term.order = static_cast<int>(i);
        assign_parameter(term.coef, {terms[i], {}, free});
        if (terms[i] == finite(coefficients[i], "background coefficient")) take_value(term.coef, terms[i]);
        experiment.background_terms.push_back(term);
    }
}

std::pair<double, double> apply_fit_limits(BraggPdExperiment& experiment, const Value& limits,
                                           const std::vector<double>& x) {
    if (limits.is_null()) return {x.front(), x.back()};
    const auto& ranges = limits.array("fit limits");
    require(!ranges.empty(), "missing GPX active fit range");
    const auto range = [](const Value& input) {
        const auto& endpoints = input.array("fit region");
        require(endpoints.size() == 2, "expected two fit region endpoints");
        const auto low = finite(endpoints.front(), "low fit limit");
        const auto high = finite(endpoints.back(), "high fit limit");
        require(low < high, "invalid fit region");
        return std::pair{low, high};
    };
    const auto [low, high] = range(ranges.front());
    const auto first = std::lower_bound(x.begin(), x.end(), low);
    const auto end = std::upper_bound(x.begin(), x.end(), high);
    require(end - first >= 2, "GPX fit range contains fewer than two observations");
    if (first != x.begin())
        experiment.excluded_regions.push_back(
            ExcludedRegion{x.front(), std::midpoint(*(first - 1), *first)});
    if (end != x.end())
        experiment.excluded_regions.push_back(
            ExcludedRegion{std::midpoint(*(end - 1), *end), x.back()});
    for (std::size_t i = 1; i < ranges.size(); ++i) {
        const auto [start, finish] = range(ranges[i]);
        experiment.excluded_regions.push_back(ExcludedRegion{start, finish});
    }
    return {*first, *(end - 1)};
}

void set_observations(BraggPdExperiment& experiment, const Value& histogram) {
    const auto& rows = histogram.at("observations").array("observations");
    require(rows.size() >= 2 && rows.size() <= 200'000, "unsupported observation count");
    std::vector<double> x, intensity, sigma;
    std::vector<bool> disabled, masks;
    x.reserve(rows.size());
    intensity.reserve(rows.size());
    sigma.reserve(rows.size());
    const bool tof = experiment.effective_beam_mode() == BeamModeEnum::TIME_OF_FLIGHT;
    // A flight time can start at 0: with a negative offset that channel has a d-spacing.
    double previous = tof ? std::numeric_limits<double>::lowest() : 0.;
    for (const auto& row : rows) {
        const auto& columns = row.array("observation");
        require(columns.size() == 3 || columns.size() == 4, "expected measurement columns");
        masks.push_back(columns.size() == 4 && columns.back().boolean("observation mask"));
        const double position = finite(columns[0], "two-theta");
        const double weight = finite(columns[2], "weight");
        require(position > previous && (tof || position < 180) && weight >= 0,
                "expected ascending physical observation coordinates and nonnegative weights");
        require(weight != 0 || !histogram.get("fit_limits").is_null(),
                "expected positive weights when no fit limits are supplied");
        previous = position;
        x.push_back(position);
        intensity.push_back(finite(columns[1], "observed intensity"));
        disabled.push_back(weight == 0);
        sigma.push_back(weight == 0 ? 1 : 1. / std::sqrt(weight));
    }
    const auto [low, high] = apply_fit_limits(experiment, histogram.get("fit_limits"), x);
    // Edi requires positive uncertainties. Keep zero-weight measurements on their
    // original grid, and give their excluded runs reversible region identifiers.
    const auto exclude = [&](const std::vector<bool>& omitted, const std::string& prefix) {
        for (std::size_t i = 0; i < x.size(); ++i) {
            if (!omitted[i]) continue;
            const std::size_t first = i;
            while (i + 1 < x.size() && omitted[i + 1]) ++i;
            const double start = first == 0 ? x.front() : std::midpoint(x[first - 1], x[first]);
            const double finish = i + 1 == x.size() ? x.back() : std::midpoint(x[i], x[i + 1]);
            ExcludedRegion excluded{start, finish};
            excluded.id = prefix + std::to_string(first + 1);
            experiment.excluded_regions.push_back(excluded);
        }
    };
    exclude(disabled, "gsas-zero-weight-");
    exclude(masks, "gsas-mask-");
    background_model(experiment, histogram.at("background"), low, high);
    PdDataBase observations;
    if (tof)
        observations.time_of_flight = std::move(x);
    else
        observations.two_theta = std::move(x);
    observations.intensity_meas = std::move(intensity);
    observations.intensity_meas_su = std::move(sigma);
    experiment.data = std::move(observations);
}

BraggPdExperiment experiment_model(const Value& histogram, const std::vector<Structure>& structures,
                                   const json::Array& phases, const SavedRules& rules) {
    shape(histogram, {"name", "type", "instrument", "sample", "background", "observations"},
          {"fit_limits", "links", "peak_sum"});
    const auto& mode = histogram.at("type").string("histogram type");
    require(mode == "PNC" || mode == "PXC" || mode == "PNT", "unsupported powder mode");
    const bool tof = mode == "PNT";
    const auto& sample = histogram.at("sample");
    shape(sample, {"scale"},
          {"size_um", "microstrain_ppm", "phase_scale", "radius_mm", "displace_x", "displace_y",
           "geometry"});
    const auto& linked = histogram.get("links");
    const json::Array legacy{json::Object{{"phase_index", 0},
                                          {"phase_scale", sample.get("phase_scale")},
                                          {"size_um", sample.get("size_um")},
                                          {"microstrain_ppm", sample.get("microstrain_ppm")}}};
    const auto& links = linked.is_null() ? legacy : linked.array("phase links");
    require(links.size() <= structures.size(), "invalid GPX phase link count");

    BraggPdExperiment experiment;
    experiment.name = "powder";
    experiment.experiment_type.sample_form = SampleFormEnum::POWDER;
    experiment.experiment_type.beam_mode =
        tof ? BeamModeEnum::TIME_OF_FLIGHT : BeamModeEnum::CONSTANT_WAVELENGTH;
    experiment.experiment_type.radiation_probe =
        mode == "PXC" ? RadiationProbeEnum::XRAY : RadiationProbeEnum::NEUTRON;
    experiment.experiment_type.scattering_type = ScatteringTypeEnum::BRAGG;
    if (mode != "PXC") experiment.neutron_scattering_length = "sears1992";
    const auto& instrument = histogram.at("instrument");
    if (tof)
        tof_profile(experiment, instrument);
    else
        cw_profile(experiment, instrument, sample, rules);
    if (tof) {
        note("time-of-flight peaks with a Lorentzian width follow the published formula, as in FullProf, and not "
             "GSAS-II's own: their centre lies up to 2 d/alpha microseconds earlier and their top is lower, by half "
             "at most; areas agree");
    } else {
        note("GSAS-II SH/L is split into two equal FCJ apertures and calculated with EasyDiffraction's FCJ model; "
             "low-angle peaks differ");
    }
    const auto scale = parameter(sample.at("scale"), "histogram scale");
    experiment.linked_structures.clear();
    for (const auto& entry : links) {
        shape(entry, {"phase_index", "phase_scale", "size_um", "microstrain_ppm"},
              {"size_refine", "strain_refine", "size", "mustrain"});
        const double index = finite(entry.at("phase_index"), "phase index");
        require(index >= 0 && index < static_cast<double>(structures.size()) &&
                    std::floor(index) == index,
                "invalid GPX phase index");
        const auto& structure = structures[static_cast<std::size_t>(index)];
        const auto phase_scale = parameter(entry.at("phase_scale"), "phase scale");
        require(std::min(scale.value.get(), phase_scale.value.get()) >= 1e-12 &&
                    !(scale.free.get() && phase_scale.free.get()),
                "unsupported GSAS-II scale state");
        const double combined =
            detail::gsas_phase_scale(scale.value.get() * rules.scale, phase_scale.value.get(), structure, tof);
        require(std::isfinite(combined) && combined > 0, "invalid converted scale");
        LinkedStructure link;
        link.structure_id = structure.name.value();
        assign_parameter(link.scale,
                         {combined, {}, scale.free.get() || phase_scale.free.get()});
        experiment.linked_structures.push_back(link);
        phase_broadening(experiment, structure, phases[static_cast<std::size_t>(index)], entry, tof);
    }
    set_observations(experiment, histogram);
    return experiment;
}

void tie_axial_apertures(Project& project, const BraggPdExperiment& experiment,
                         std::size_t index) {
    if (!experiment.peak.asym_fcj_1 || !experiment.peak.asym_fcj_1.value().free.get()) return;
    const auto prefix = "gsas_fcj_" + std::to_string(index) + "_";
    for (int aperture : {1, 2}) {
        ParameterAlias alias;
        const char* item = aperture == 1 ? "asym_fcj_sl" : "asym_fcj_dl";
        alias.id = prefix + std::to_string(aperture);
        alias.parameter_unique_name = experiment.name.value() + ".instrument_profile." + item;
        project.aliases.push_back(alias);
    }
    ParameterConstraint relation;
    relation.id = prefix + "2";
    relation.expression = prefix + "2 = " + prefix + "1";
    project.constraints.push_back(relation);
}

void apply_adp_ties(Project& project, const Value& ties) {
    if (ties.is_null()) return;
    std::size_t ordinal = 0;
    for (const auto& group : ties.array("ADP ties")) {
        const auto& targets = group.array("ADP tie");
        require(targets.size() >= 2, "invalid GSAS-II ADP tie");
        std::string leader;
        Parameter* initial = nullptr;
        for (const auto& target : targets) {
            const auto& pair = target.array("ADP target");
            require(pair.size() == 2, "invalid GSAS-II ADP target");
            const auto index = finite(pair[0], "phase index");
            require(index >= 0 && index < static_cast<double>(project.structures.size()) &&
                        std::floor(index) == index,
                    "invalid GSAS-II ADP phase");
            const auto& structure = project.structures[static_cast<std::size_t>(index)];
            const auto& label = pair[1].string("ADP atom");
            const auto atom =
                std::find_if(structure->atom_sites.begin(), structure->atom_sites.end(),
                             [&](const auto& site) { return site->id.value() == label; });
            require(atom != structure->atom_sites.end() && (*atom)->adp_type == "Uiso",
                    "missing isotropic site for GSAS-II ADP tie");
            ParameterAlias alias;
            const auto id = "gsas_adp_" + std::to_string(++ordinal);
            alias.id = id;
            alias.parameter_unique_name =
                structure->name.value() + ".atom_site." + label + ".adp_iso";
            project.aliases.push_back(alias);
            if (leader.empty()) {
                leader = id;
                initial = &(*atom)->adp_iso;
            } else {
                require(std::abs((*atom)->adp_iso.value.get() - initial->value.get()) < 1e-8,
                        "GSAS-II ADP tie has inconsistent site values");
                initial->free = initial->free.get() || (*atom)->adp_iso.free.get();
                (*atom)->adp_iso.free = false;
                ParameterConstraint relation;
                relation.id = id;
                std::string expression = id;
                expression += " = ";
                expression += leader;
                relation.expression = expression;
                project.constraints.push_back(relation);
            }
        }
    }
}

// GSAS-II's equivalences as edi constraints (edi ADR-0146). An equivalence sets each dependent from the first
// value: dependent = m0 / m * first, in GSAS-II's units. Each GSAS-II value is edi's times a factor, the inverse of
// what this import converts, so the edi relation has the slope m0 / m * f0 / f. GSAS-II refines a position as a
// shift, so a position keeps its own start value and follows only the change of its source. The reader has already
// decided which equivalences GSAS-II applies and cleared the flags of the values it holds.
void apply_relations(Project& project, const Value& relations, const json::Array& histograms,
                     const std::vector<SavedRules>& rules) {
    struct Resolved {
        Parameter* parameter = nullptr;
        double factor = 1.;
        bool shift = false;
    };
    const auto resolve = [&](const Value& variable) {
        const auto& name = variable.at("name").string("constraint variable");
        const auto& phase = variable.at("phase");
        const auto& histogram = variable.at("histogram");
        const auto& atom = variable.at("atom");
        const auto index = [](const Value& v, std::size_t size, const char* what) {
            const double i = finite(v, what);
            require(i >= 0 && std::floor(i) == i && i < static_cast<double>(size), std::string("invalid ") + what);
            return static_cast<std::size_t>(i);
        };
        Resolved out;
        const auto refused = [&]() -> Resolved {
            refuse("a GSAS-II constraint on " + name + " is not read: EasyDiffraction holds that value differently");
        };
        if (!phase.is_null() && histogram.is_null()) {
            // A moment is marked by a negative phase, -1 for the first structure's.
            const double marked = finite(phase, "constraint phase");
            const bool moment = marked < 0;
            auto& structure = *project.structures[moment ? index(json::Value(-marked - 1), project.structures.size(),
                                                                 "phase")
                                                         : index(phase, project.structures.size(), "phase")];
            // A cell term: edi ties a cell only to its magnetic phase's copy, which the reader joins to one value.
            if (atom.is_null()) {
                refuse("a GSAS-II equivalence on the cell term " + name +
                       " between phases is not read: EasyDiffraction does not tie two phases' cells");
            }
            const auto& label = atom.string("constraint site");
            if (moment) {
                const auto row = std::find_if(structure.atom_site_moment.begin(), structure.atom_site_moment.end(),
                                              [&](const auto& m) { return m->id.value() == label; });
                require(row != structure.atom_site_moment.end(), "a GSAS-II constraint names a missing moment");
                const auto axes = (*row)->parameters();
                out.parameter = axes.at(static_cast<std::size_t>(name.back() - 'x'));
                return out;
            }
            const auto site = std::find_if(structure.atom_sites.begin(), structure.atom_sites.end(),
                                           [&](const auto& item) { return item->id.value() == label; });
            require(site != structure.atom_sites.end(), "a GSAS-II constraint names a missing site");
            if (name == "dAx" || name == "dAy" || name == "dAz") {
                out.parameter = name == "dAx" ? &(*site)->fract_x : name == "dAy" ? &(*site)->fract_y
                                                                                    : &(*site)->fract_z;
                out.shift = true;
            } else if (name == "Afrac") {
                out.parameter = &(*site)->occupancy;
            } else if (name == "AUiso") {
                require((*site)->adp_type == "Uiso", "a GSAS-II Uiso constraint names an anisotropic site");
                out.parameter = &(*site)->adp_iso;
            } else if (name.size() == 4 && name.starts_with("AU")) {
                static const std::array<std::string_view, 6> keys{"AU11", "AU22", "AU33", "AU12", "AU13", "AU23"};
                const auto key = std::find(keys.begin(), keys.end(), name);
                const auto tensor =
                    std::find_if(structure.atom_site_aniso.begin(), structure.atom_site_aniso.end(),
                                 [&](const auto& t) { return t->id.value() == label; });
                require(key != keys.end() && tensor != structure.atom_site_aniso.end(),
                        "a GSAS-II constraint names a missing anisotropic displacement");
                out.parameter = (*tensor)->parameters().at(static_cast<std::size_t>(key - keys.begin()));
            } else {
                return refused();
            }
            return out;
        }
        require(!histogram.is_null(), "a GSAS-II constraint names neither a phase nor a histogram");
        const auto h = index(histogram, project.experiments.size(), "histogram");
        auto& experiment = *project.experiments[h];
        const auto& source = histograms[h];
        const bool tof = experiment.effective_beam_mode() == BeamModeEnum::TIME_OF_FLIGHT;
        const auto& linked = source.get("links");
        const json::Array no_links;
        const auto& links = linked.is_null() ? no_links : linked.array("phase links");
        if (name == "Scale") {
            // edi's scale = histogram scale × phase scale / (V × 100 at CW): each GSAS-II scale's factor holds the
            // other one and the volume.
            std::size_t p = 0;
            double other = 1.;
            if (phase.is_null()) {
                require(links.size() == 1, "a GSAS-II histogram scale tie with several phases is not read");
                p = static_cast<std::size_t>(finite(links.front().at("phase_index"), "phase index"));
                other = parameter(links.front().at("phase_scale"), "phase scale").value.get();
            } else {
                p = index(phase, project.structures.size(), "phase");
                other = parameter(source.at("sample").at("scale"), "scale").value.get();
            }
            const auto link = std::find_if(experiment.linked_structures.begin(), experiment.linked_structures.end(),
                                           [&](const auto& l) {
                                               return l->structure_id.value() == project.structures[p]->name.value();
                                           });
            require(link != experiment.linked_structures.end() && other != 0.,
                    "a GSAS-II scale constraint names a missing phase link");
            out.parameter = &(*link)->scale;
            out.factor = detail::cell_volume(*project.structures[p]) * (tof ? 1. : 100.) / (other * rules[h].scale);
            return out;
        }
        require(phase.is_null(), "a GSAS-II constraint on " + name + " in one phase is not read");
        auto& peak = experiment.peak;
        auto& instrument = experiment.instrument;
        const auto optional = [&](OptionalParameter& p, double factor) {
            require(static_cast<bool>(p), "a GSAS-II constraint names an absent " + name);
            out.parameter = &*p;
            out.factor = factor;
            return out;
        };
        const auto plain = [&](Parameter& p, double factor) {
            out.parameter = &p;
            out.factor = factor;
            return out;
        };
        if (tof) {
            if (name == "Zero") return plain(instrument.calib_d_to_tof_offset, 1.);
            if (name == "difC") return plain(instrument.calib_d_to_tof_linear, 1.);
            if (name == "difA") return plain(instrument.calib_d_to_tof_quadratic, 1.);
            if (name == "2-theta") {
                const double bank = parameter(source.at("instrument").at("2-theta"), "2-theta").value.get();
                return plain(instrument.setup_twotheta_bank, bank < 0 ? -1. : 1.);
            }
            if (name == "alpha") return plain(peak.rise_alpha_1, 1.);
            if (name == "beta-0") return plain(peak.decay_beta_0, 1.);
            if (name == "beta-1") return plain(peak.decay_beta_1, 1.);
            if (name == "sig-0") return plain(peak.broad_gauss_sigma_0, 1.);
            if (name == "sig-1") return plain(peak.broad_gauss_sigma_1, 1.);
            if (name == "sig-2") return plain(peak.broad_gauss_sigma_2, 1.);
            if (name == "Z") return plain(peak.broad_lorentz_gamma_0, 1.);
            if (name == "X") return plain(peak.broad_lorentz_gamma_1, 1.);
            if (name == "Y") return plain(peak.broad_lorentz_gamma_2, 1.);
            return refused();
        }
        const double gaussian = 10'000. / (8 * std::numbers::ln2);
        if (name == "Zero") return optional(instrument.calib_twotheta_offset, 1.);
        if (name == "Lam" || name == "Lam1") return optional(instrument.setup_wavelength, 1.);
        if (name == "Lam2") return optional(instrument.setup_wavelength_2, 1.);
        if (name == "I(L2)/I(L1)") return optional(instrument.setup_wavelength_2_to_1_ratio, 1.);
        if (name == "U") return optional(peak.broad_gauss_u, gaussian);
        if (name == "V") return optional(peak.broad_gauss_v, gaussian);
        if (name == "W") return optional(peak.broad_gauss_w, gaussian);
        if (name == "X") return optional(peak.broad_lorentz_y, 100.);
        if (name == "Y") return optional(peak.broad_lorentz_x, 100.);
        if (name == "Z") return optional(peak.broad_lorentz_z, 100.);
        if (name == "SH/L") return optional(peak.asym_fcj_1, 2.);
        if (name == "DisplaceX" || name == "DisplaceY") {
            const double mm = finite(source.at("sample").at("radius_mm"), "goniometer radius");
            return optional(name == "DisplaceX" ? instrument.calib_sample_displacement
                                                : instrument.calib_sample_transparency,
                            -std::numbers::pi * mm / (0.18 * rules[h].displacement));
        }
        return refused();
    };
    std::map<const Parameter*, std::string> names;
    for (const auto& slot : named_slots(project)) names.emplace(slot.parameter, slot.unique_name);
    const auto alias = [&](const Parameter* p) {
        const auto found = names.find(p);
        require(found != names.end(), "a GSAS-II constraint names a value EasyDiffraction does not name");
        ParameterAlias row;
        row.id = "gsas_rel_" + std::to_string(project.aliases.size() + 1);
        row.parameter_unique_name = found->second;
        project.aliases.push_back(row);
        return row.id.value();
    };
    const auto number = [](double v) { return std::format("{:.17g}", v); };
    if (relations.is_null()) return;
    for (const auto& relation : relations.array("GSAS-II relations")) {
        const auto& items = relation.at("terms").array("GSAS-II relation terms");
        require(items.size() >= 2, "invalid GSAS-II relation");
        std::vector<std::pair<double, Resolved>> resolved;
        for (const auto& item : items) {
            const auto& pair = item.array("GSAS-II relation term");
            require(pair.size() == 2, "invalid GSAS-II relation term");
            resolved.emplace_back(finite(pair[0], "constraint multiplier"), resolve(pair[1]));
        }
        const auto terms_size = resolved.size();
        const auto& [first_multiplier, first] = resolved.at(0);
        const auto source = alias(first.parameter);
        for (std::size_t i = 1; i < terms_size; ++i) {
            const auto& [multiplier, follower] = resolved.at(i);
            require(follower.shift == first.shift,
                    "a GSAS-II constraint ties a position to a value that is not a position");
            const double slope = first_multiplier / multiplier * first.factor / follower.factor;
            const auto target = alias(follower.parameter);
            ParameterConstraint row;
            row.id = target;
            if (follower.shift) {
                row.expression = detail::joined({target, " = ", number(follower.parameter->value.get()), " + ", number(slope),
                    " * (", source, " - (", number(first.parameter->value.get()), "))"});
            } else {
                row.expression = detail::joined({target, " = ", number(slope), " * ", source});
                follower.parameter->value = slope * first.parameter->value.get();
            }
            follower.parameter->free = false;
            project.constraints.push_back(row);
        }
    }
}

// A paired magnetic site holds the nuclear site's position, occupancy and displacement, which edi keeps once. Each
// of them GSAS-II refines (its X, F and U flags, which the reader has required equal on both sites) needs an
// equivalence holding the magnetic copy to the nuclear value, or the two would move apart in GSAS-II. Symmetry
// decides which coordinates X refines. The magnetic phase's d limit becomes the links' manual limit, 0 none.
void check_magnetic_pairs(Project& project, const json::Array& phases) {
    for (std::size_t p = 0; p < phases.size(); ++p) {
        const auto& model = phases[p].get("magnetic");
        if (model.is_null()) continue;
        auto& structure = *project.structures[p];
        std::set<std::pair<std::string, std::string>> paired;
        const auto& rows = model.get("paired");
        if (!rows.is_null()) {
            for (const auto& row : rows.array("magnetic pairings")) {
                const auto& pair = row.array("magnetic pairing");
                require(pair.size() == 3, "invalid magnetic pairing");
                if (pair[1].is_null()) continue;  // a cell or pattern term, which the reader checked
                paired.emplace(pair[0].string("paired variable"), pair[1].string("paired site"));
            }
        }
        const auto& site_flags = model.get("site_flags");
        const json::Array no_flags;
        for (const auto& entry : site_flags.is_null() ? no_flags : site_flags.array("magnetic site flags")) {
            const auto& row = entry.array("magnetic site flags");
            require(row.size() == 2, "invalid magnetic site flags");
            const auto& label = row[0].string("magnetic site");
            const auto& flags = row[1].string("magnetic site flags");
            const auto site = std::find_if(structure.atom_sites.begin(), structure.atom_sites.end(),
                                           [&](const auto& item) { return item->id.value() == label; });
            require(site != structure.atom_sites.end(), "magnetic site has no nuclear site");
            const auto need = [&](const char* name) {
                require(paired.contains({name, label}), "the magnetic site " + label + " refines " + name +
                                                            " without an equivalence to its nuclear site");
            };
            if (flags.find('X') != std::string::npos) {
                const std::array<std::pair<const char*, const Parameter*>, 3> axes{{
                    {"dAx", &(*site)->fract_x}, {"dAy", &(*site)->fract_y}, {"dAz", &(*site)->fract_z}}};
                for (const auto& [name, parameter] : axes) {
                    if (parameter->dependence != Dependence::SymmetryFixed &&
                        parameter->dependence != Dependence::SymmetryTied) {
                        need(name);
                    }
                }
            }
            if (flags.find('F') != std::string::npos) need("Afrac");
            if (flags.find('U') != std::string::npos) need("AUiso");
        }
        const auto& d_min = model.get("d_min");
        if (d_min.is_null()) continue;
        const double limit = finite(d_min, "magnetic d limit");
        require(limit >= 0, "invalid magnetic d limit");
        for (auto& experiment : project.experiments) {
            for (auto& link : experiment->linked_structures) {
                if (link->structure_id.value() != structure.name.value()) continue;
                link->magnetic_d_min_mode = limit > 0 ? "manual" : "full";
                if (limit > 0) link->magnetic_d_min = limit;
            }
        }
    }
}

Project convert(const Value& bundle) {
    const auto& format = bundle.at("format").string("format");
    const bool legacy = format == "gsas-ii-pnc-v1";
    const json::Array one_phase{legacy ? bundle.at("phase") : Value{}};
    const json::Array one_histogram{legacy ? bundle.at("histogram") : Value{}};
    if (legacy) {
        shape(bundle, {"format", "source", "phase", "histogram"}, {"reference"});
    } else {
        require(format == "gsas-ii-powder-v2", "unsupported GSAS-II bundle format");
        shape(bundle, {"format", "source", "phases", "histograms"},
              {"reference", "adp_ties", "relations"});
    }
    const auto& phases = legacy ? one_phase : bundle.at("phases").array("phases");
    const auto& histograms = legacy ? one_histogram : bundle.at("histograms").array("histograms");
    require(
        !phases.empty() && phases.size() <= 128 && !histograms.empty() && histograms.size() <= 128,
        "invalid GSAS-II phase or histogram count");
    const bool xray =
        std::any_of(histograms.begin(), histograms.end(), [](const Value& histogram) {
            return histogram.at("type").string("histogram mode") == "PXC";
        });
    const auto& source = bundle.at("source");
    shape(source, {"filename"}, {"sha256", "last_saved_using"});
    const auto& filename = source.at("filename").string("source filename");
    Project project = empty_project("gsas_ii_import", "Imported from GSAS-II: " + filename);  // the import base names it
    project.metadata.title = phases.front().at("name").string("phase name") + " / " +
                             histograms.front().at("name").string("histogram name");
    project.fitting_mode = histograms.size() == 1 ? "single" : "joint";
    std::vector<Structure> structures;
    for (const auto& phase : phases) {
        auto structure = structure_model(phase, !xray);
        if (phases.size() > 1) structure.name = "phase-" + std::to_string(structures.size() + 1);
        add_loaded_structure(project, structure);
        structures.push_back(std::move(structure));
    }
    const auto rules = saved_rules(source, histograms);
    for (std::size_t i = 0; i < histograms.size(); ++i) {
        auto experiment = experiment_model(histograms[i], structures, phases, rules[i]);
        if (histograms.size() > 1) experiment.name = "powder-" + std::to_string(i + 1);
        tie_axial_apertures(project, experiment, i + 1);
        // GSAS-II's X and Y are instrument terms (its instrument parameters), so they stay on the instrument.
        add_loaded_experiment(project, std::move(experiment));
    }
    apply_adp_ties(project, bundle.get("adp_ties"));
    apply_relations(project, bundle.get("relations"), histograms, rules);
    detail::place_sites(project);
    // Symmetry's ties and the relations above, as every other import ends.
    refresh_relations(project);
    check_magnetic_pairs(project, phases);
    return project;
}

}  // namespace

namespace detail {
std::optional<SymmetryRow> symmetry_row(const std::array<int, 9>& rotation, const std::array<double, 3>& translation) {
    SymmetryRow row{};
    std::copy(rotation.begin(), rotation.end(), row.begin());
    for (std::size_t i = 0; i < 3; ++i) {
        const auto ticks = ticks_of(translation[i]);
        if (!ticks) return std::nullopt;
        row[i + 9] = *ticks;
    }
    return row;
}

std::set<SymmetryRow> symmetry_rows(const crysta::SpaceGroup& group) {
    std::set<SymmetryRow> rows;
    for (const auto& op : crysta::symmetry_operations(group)) {
        const auto row = symmetry_row(op.rotation, op.translation);
        require(row.has_value(), "unsupported translation in the symmetry of " + group.name_h_m);
        rows.insert(*row);  // NOLINT(bugprone-unchecked-optional-access): required above
    }
    return rows;
}

std::string gsas_ion_symbol(const std::string& type) {
    const auto charge = type.find_first_of("+-");
    if (charge == std::string::npos || charge + 1 == type.size()) return type;
    return type.substr(0, charge) + type.substr(charge + 1) + type[charge];
}

double gsas_phase_scale(double histogram, double phase, const Structure& structure, bool tof) {
    return histogram * phase / (cell_volume(structure) * (tof ? 1 : 100));
}
}  // namespace detail

Project load_gsas_project(const std::string& path, const WarningSink& on_warning) {
    struct NotesScope {
        const WarningSink* previous;
        explicit NotesScope(const WarningSink* sink) : previous(conversion_notes) { conversion_notes = sink; }
        ~NotesScope() { conversion_notes = previous; }
        NotesScope(const NotesScope&) = delete;
        NotesScope& operator=(const NotesScope&) = delete;
    } scope(&on_warning);
    return reading_file(path, [&] {
        try {
            const auto bytes = bounded_file(path);
            if (lowercase_filename(path).ends_with(".gpx")) {
                return convert(gpx::decode_project(bytes, fs::path(path).filename().string()));
            }
            return convert(json::parse(bytes));
        } catch (const std::exception& error) {
            throw IoError("Cannot import GSAS-II project '" + path + "': " + error.what());
        }
    });
}
}  // namespace edi
