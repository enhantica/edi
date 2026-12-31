// SPDX-License-Identifier: BSD-3-Clause
#include "program_export.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <fstream>
#include <limits>
#include <locale>
#include <numbers>
#include <stdexcept>
#include <tuple>

#include "edi/ascii_text.hpp"
#include "edi/background_estimate.hpp"
#include "edi/data_load.hpp"
#include "edi/fit_reading.hpp"
#include "edi/io.hpp"
#include "edi/parameter_walk.hpp"
#include "edi/project_archive.hpp"
#include "edi/project_import.hpp"
#include "edi/su_text.hpp"
#include "identity_bridge.hpp"
#include "joined_text.hpp"

namespace edi::program_export {
namespace fs = std::filesystem;

std::ofstream text_file(const fs::path& path) {
    // Binary, so a line ends in LF on every platform.
    std::ofstream out(path, std::ios::binary);
    if (!out) throw IoError("cannot write " + path.string());
    out.imbue(std::locale::classic());
    out.exceptions(std::ios::badbit | std::ios::failbit);
    return out;
}

namespace {

std::string title(const Project& project) {
    return project.metadata.title.empty() ? project.metadata.name : project.metadata.title;
}

// Refuses an export that holds a file of a kind its list, and so the menu, does not name.
void require_listed_kinds(const std::string& tag, const fs::path& folder) {
    const auto& kinds = file_kinds(tag);
    for (const auto& entry : fs::directory_iterator(folder)) {
        const std::string name = entry.path().filename().string();
        if (name == "export_notes.txt" || name == "fit_results.txt") continue;
        if (std::find(kinds.begin(), kinds.end(), ascii_lower(entry.path().extension().string())) == kinds.end()) {
            throw std::logic_error(detail::joined({tag, " export: the file kind of ", name, " is not listed"}));
        }
    }
}

}  // namespace

const std::vector<std::string>& file_kinds(const std::string& tag) {
    static const std::map<std::string, std::vector<std::string>> kinds{
        {"cryspy", {".rcif"}},
        // .int holds single-crystal intensities, .hkl the reflections of a magnetic group.
        {"fullprof", {".pcr", ".dat", ".irf", ".int", ".hkl"}},
        {"gsas-ii", {".gpx"}},
        {"maud", {".par"}},
        {"jana", {".m40", ".m41", ".m50", ".m90"}},
        {"topas", {".inp", ".xye"}},
    };
    return kinds.at(tag);
}

std::string publish(const Project& project, const std::string& tag, const std::string& directory,
                    const std::string& main_file, const std::function<void(const fs::path& folder)>& write) {
    if (std::any_of(project.experiments.begin(), project.experiments.end(),
                    [&project](const auto& experiment) { return fit_not_physical(project, *experiment); }))
        throw IoError(tag + " export: the values are not physical: their fit has a negative surface roughness factor. "
                            "Correct the surface roughness, fit again and save");
    const auto destination = fs::absolute(directory).lexically_normal();
    if (destination.filename().empty()) throw IoError(tag + " export: choose a new output directory");
    // An export is a copy: it never writes into a folder that is already there.
    if (fs::exists(destination)) {
        throw IoError(tag + " export: " + destination.string() + " already exists; choose a new folder");
    }
    const auto stage = detail::fresh_archive_directory_at(tag, destination.parent_path().string());
    try {
        const auto output = fs::path(stage) / "export";
        fs::create_directory(output);
        write(output);
        require_listed_kinds(tag, output);
        detail::set_new_folder_access(output.string(), detail::own_project_folder(project),
                                      destination.parent_path().string());
        detail::publish_fresh_project_path(output.string(), destination.string());
        remove_archive_directory(stage);
    } catch (...) {
        remove_archive_directory(stage);
        throw;
    }
    return (destination / main_file).string();
}

void write_fit_results(const Project& source, const fs::path& folder, const std::string& main_file,
                       const std::string& program) {
    const FitReading fit = recorded_fit(source);
    // A scan's results are its datasets': the values exported are the ones it started from.
    if (fit.of != FitReading::Of::own_values) {
        return;
    }
    auto project = source;  // parameter_entries hands out pointers into the project it walks
    auto out = text_file(folder / "fit_results.txt");
    const auto number = [](double x) { return std::format("{:.6g}", x); };
    const auto percent = [](double x) { return std::format("{:.2f} %", 100. * x); };
    out << "EasyDiffraction fit results: " << title(project) << "\n"
        << "The fitted values are in " << main_file << "; " << program << " does not read this file.\n\n"
        << "Fit: " << (fit.exit_reason.empty() ? std::string(fit.status == FitStatus::DONE ? "done" : "not converged")
                                                    : fit.exit_reason)
        << ", " << fit.iterations.value_or(0) << " iterations, " << fit.n_free_parameters.value_or(0) << " free parameters, "
        << fit.n_data_points.value_or(0) << " points\n";
    if (fit.reduced_chi_square) out << "Reduced chi-square: " << number(*fit.reduced_chi_square) << "\n";
    if (fit.prof_wr_factor) out << "Rwp: " << percent(*fit.prof_wr_factor) << "\n";
    if (fit.prof_r_factor) out << "Rp: " << percent(*fit.prof_r_factor) << "\n";
    if (fit.prof_wr_expected) out << "Rexp: " << percent(*fit.prof_wr_expected) << "\n";
    for (std::size_t i = 0; i < source.experiments.size(); ++i) {
        const FitReading bank = recorded_share(source, i);
        if (!bank.held() || !bank.of_experiment) {
            continue;
        }
        out << "Experiment " << source.experiments[i]->name.value() << ":";
        if (bank.prof_wr_factor) out << " Rwp " << percent(*bank.prof_wr_factor);
        if (bank.prof_r_factor) out << ", Rp " << percent(*bank.prof_r_factor);
        if (bank.n_data_points) out << ", " << *bank.n_data_points << " points";
        out << "\n";
    }
    out << "\nFree parameters, value(s.u.):\n";
    for (const auto& entry : parameter_entries(project)) {
        const auto& parameter = *entry.parameter;
        if (!parameter.free.get()) {
            continue;
        }
        const Uncertainty su = parameter.uncertainty.get();
        const double value = parameter.value.get();
        out << entry.block_name << " " << entry.path << " "
            << (su.is_known() && *su > 0. && std::isfinite(value) ? value_su_text(value, *su, project.su_rule)
                                                                              : number(value))
            << "\n";
    }
}

void Notes::write(const fs::path& folder, const std::string& program, const Project& project) const {
    auto out = text_file(folder / "export_notes.txt");
    out << "EasyDiffraction export to " << program << ": " << title(project) << "\n";
    const auto section = [&](const char* heading, const std::vector<std::string>& lines) {
        out << "\n" << heading << "\n";
        if (lines.empty()) out << "- nothing\n";
        for (const auto& line : lines) out << "- " << line << "\n";
    };
    section("Converted:", converted);
    section(("Calculated differently in " + program + ":").c_str(), differences);
    section("Not checked:", unchecked);
}

Project all_fixed(const Project& source) {
    auto project = source;
    for (const auto& entry : parameter_entries(project)) {
        if (entry.parameter->free.get()) entry.parameter->free = false;
    }
    return project;
}

Project up_to_date(const Project& source, const std::string& program) {
    Project project = source;
    // A value that follows another is brought up to date by the next calculation; the copy must not wait for one, or
    // the old value would read as an offset of the constraint.
    if (!project.constraints.empty()) {
        if (!apply_relations(project)) {
            throw IoError(program + " export: the constraints cannot be applied: " + relation_problem(project));
        }
        refresh_relations(project);
    }
    // An automatic background whose data or settings changed is estimated again before a calculation (ADR-0040); the
    // copy for the other program gets the same curve.
    try {
        if (background_estimates_due(source)) refresh_background_estimates(project);
    } catch (const std::exception& error) {
        throw IoError(program + " export: the automatic background could not be estimated again (" + error.what() +
                      "); set it to manual or calculate the project first");
    }
    drop_unmeasured_points(project);
    return project;
}

void drop_unmeasured_points(Project& project) {
    for (const auto& experiment : project.experiments) {
        if (!experiment->data || experiment->calculation_only) continue;
        const PdDataBase& data = *experiment->data;
        const std::vector<double>& x = data.axis();
        const std::vector<double>& su = data.intensity_meas_su.get();
        const std::vector<double>& y = data.intensity_meas.get();
        if (x.empty() || y.size() != x.size() || su.size() != x.size()) continue;
        const std::vector<PointExclusion> rows = point_exclusions(*experiment);
        const bool tof = experiment->effective_beam_mode() == BeamModeEnum::TIME_OF_FLIGHT;
        // By the readers' own rule for a time of flight; an angle needs 0 < 2θ < 180°.
        const auto unplaced = [&](double at) {
            return tof ? !detail::tof_domain_problem(*experiment, true, at, at).empty() : !(at > 0. && at < 180.);
        };
        std::vector<double> kept_x, kept_y, kept_su;
        for (std::size_t row = 0; row < x.size(); ++row) {
            if (rows[row].unmeasured && (!rows[row].region || unplaced(x[row]))) continue;
            kept_x.push_back(x[row]);
            kept_y.push_back(y[row]);
            kept_su.push_back(su[row]);
        }
        if (kept_x.size() == x.size()) continue;
        PdDataBase kept;
        (tof ? kept.time_of_flight : kept.two_theta) = std::move(kept_x);
        kept.intensity_meas = std::move(kept_y);
        kept.intensity_meas_su = std::move(kept_su);
        experiment->data = std::move(kept);
    }
}

void beta_tensors_to_u(Project& project, const std::string& program, bool active_structures_only, Notes& notes) {
    const auto takes_part = [&](const Structure& one) { return !active_structures_only || active(project, one); };
    const auto beta = [](const auto& site) { return site->adp_type.value() == "beta"; };
    if (std::none_of(project.structures.begin(), project.structures.end(), [&](const auto& structure) {
            return takes_part(*structure) &&
                   std::any_of(structure->atom_sites.begin(), structure->atom_sites.end(), beta);
        })) {
        return;
    }
    const Ties ties(project, program, true, active_structures_only);
    const Ties constraints(project, program, false, active_structures_only);
    for (const auto& structure : project.structures) {
        if (!takes_part(*structure)) continue;
        auto& cell = structure->cell;
        const std::array<const Parameter*, 6> cell_values{&cell.length_a,    &cell.length_b,   &cell.length_c,
                                                          &cell.angle_alpha, &cell.angle_beta, &cell.angle_gamma};
        const bool cell_moves = std::any_of(cell_values.begin(), cell_values.end(),
                                            [&](const Parameter* p) { return ties.moves(*p); });
        const std::array<double, 3> length{cell.length_a.value.get(), cell.length_b.value.get(),
                                           cell.length_c.value.get()};
        std::array<double, 3> cosine{}, reciprocal{};
        const double volume = detail::cell_volume(*structure);
        for (std::size_t i = 0; i < 3; ++i) {
            const double angle = cell_values[i + 3]->value.get() * std::numbers::pi / 180.;
            cosine[i] = std::cos(angle);
            reciprocal[i] = length[(i + 1) % 3] * length[(i + 2) % 3] * std::sin(angle) / volume;
        }
        for (const auto& site : structure->atom_sites) {
            if (!beta(site)) continue;
            const std::string where = program + " export: " + structure->name.value() + ": " + site->id.value() + ": ";
            const auto row = std::find_if(structure->atom_site_aniso.begin(), structure->atom_site_aniso.end(),
                                          [&](const auto& one) { return one->id.value() == site->id.value(); });
            if (row == structure->atom_site_aniso.end()) {
                throw IoError(where + "the anisotropic displacements are missing");
            }
            double equivalent = 0.;
            auto& beta_row = **row;
            for (const auto& [parameter, i, j] :
                 {std::tuple{&beta_row.adp_11, 0U, 0U}, std::tuple{&beta_row.adp_22, 1U, 1U},
                  std::tuple{&beta_row.adp_33, 2U, 2U}, std::tuple{&beta_row.adp_12, 0U, 1U},
                  std::tuple{&beta_row.adp_13, 0U, 2U}, std::tuple{&beta_row.adp_23, 1U, 2U}}) {
                const double value = parameter->value.get();
                if (constraints.tied(*parameter)) {
                    throw IoError(detail::joined({where, "a constraint uses its β tensor, which ", program,
                        " holds as U; use U tensors in the project to export it"}));
                }
                if (cell_moves && value != 0. && !ties.moves(*parameter)) {
                    throw IoError(detail::joined({where, "its β tensor is fixed while the cell is free, and ",
                        program, " holds U, which would then change the β; free the tensor, or fix the cell"}));
                }
                equivalent += (i == j ? 1. : 2. * cosine[3 - i - j]) * length[i] * length[j] * value;
                parameter->value = value / (2. * std::numbers::pi * std::numbers::pi * reciprocal[i] * reciprocal[j]);
            }
            site->adp_iso.value = equivalent / (6. * std::numbers::pi * std::numbers::pi);
            site->adp_type = "Uani";
        }
    }
    notes.converted.push_back("The β tensors are written from U = β/(2π² a*ᵢ a*ⱼ).");
}

const LinkedStructure* link_for(const BraggPdExperiment& experiment, const Structure& structure) {
    for (const auto& link : experiment.linked_structures) {
        if (link->enabled.get() && link->structure_id.value() == structure.name.value()) return link.get();
    }
    return nullptr;
}

bool active(const Project& project, const Structure& structure) {
    return std::any_of(project.experiments.begin(), project.experiments.end(),
                       [&](const auto& experiment) { return link_for(*experiment, structure) != nullptr; });
}

namespace {

bool linked(const BraggPdExperiment& experiment, const std::string& structure) {
    return std::any_of(experiment.linked_structures.begin(), experiment.linked_structures.end(), [&](const auto& link) {
        return link->enabled.get() && link->structure_id.value() == structure;
    });
}

// The values that take no part in the export: the rows an experiment holds for a phase it does not use, and with
// `structures` those of a structure no experiment uses.
std::set<const Parameter*> idle_values(Project& project, bool structures) {
    std::set<std::string> idle_structures;
    for (const auto& structure : project.structures) {
        if (structures && !active(project, *structure)) idle_structures.insert(structure->name.value());
    }
    std::map<std::string, const BraggPdExperiment*> experiments;
    for (const auto& experiment : project.experiments) experiments.emplace(experiment->name.value(), experiment.get());
    std::set<const Parameter*> out;
    for (const auto& entry : parameter_entries(project)) {
        bool idle = false;
        if (entry.block_kind == "structure") {
            idle = idle_structures.contains(entry.block_name);
        } else if (!entry.row_label.empty() && entry.category != "background" &&
                   entry.category != "special_reflection") {
            // Every other loop row of an experiment is named by its structure.
            idle = !linked(*experiments.at(entry.block_name), entry.row_label);
        }
        if (idle) out.insert(entry.parameter);
    }
    return out;
}

}  // namespace

bool textured(const BraggPdExperiment& experiment) {
    return std::any_of(experiment.preferred_orientation.begin(), experiment.preferred_orientation.end(),
                       [&](const auto& row) { return linked(experiment, row->structure_id.value()); });
}

void refuse_own_profile(const BraggPdExperiment& experiment, const LinkedStructure& link, const std::string& program,
                        const std::string& reason) {
    const auto& own = link.fixed_peak_profile.get();
    if (own.empty()) return;
    std::string keys;
    for (const auto& [key, value] : detail::parse_fixed_peak_profile(own)) keys += (keys.empty() ? "" : ", ") + key;
    throw IoError(program + " export: " + experiment.name.value() + ": " + link.structure_id.value() +
                  ": the phase has its own peak profile (" + keys + "), and " + reason);
}

std::string setting_mark(const Structure& structure) {
    const auto& group = structure.space_group;
    const std::string code = group.coord_system_code.value();
    if (code.empty()) return {};
    if (code == "h" || code == "H") return "H";
    if (code == "r" || code == "R") return "R";
    if (code.front() != '1' && code.front() != '2') return {};
    // An origin choice is a digit before the axes (`2abc`), and the group then has the other origin as well.
    const std::string other = (code.front() == '1' ? "2" : "1") + code.substr(1);
    const auto settings = space_group_settings();
    const bool choice = std::any_of(settings.begin(), settings.end(), [&](const auto& setting) {
        return setting.coord_system_code == other && same_space_group_name(setting.name_h_m, group.name_h_m.value());
    });
    return choice ? code.substr(0, 1) : std::string();
}

Ties::Ties(Project& project, std::string program, bool symmetry, bool active_structures_only)
    : program_(std::move(program)), idle_(idle_values(project, active_structures_only)) {
    relations_ = detail::relation_directions(project, program_, symmetry, idle_);
    for (std::size_t i = 0; i < relations_.size(); ++i) {
        index_.emplace(relations_[i].target, i);
        leads_.insert(relations_[i].source);
    }
}

double Ties::offset(const detail::RelationDirection& relation) {
    const double value = relation.target->value.get(), led = relation.slope * relation.source->value.get();
    const double offset = value - led;
    return std::abs(offset) <= 1e-12 * std::max(std::abs(value), std::abs(led)) ? 0. : offset;
}

void Ties::require_placed(Project& project, const std::string& where,
                          const std::function<bool(const Parameter&)>& placed) const {
    for (const auto& entry : parameter_entries(project)) {
        const Parameter& p = *entry.parameter;
        if (idle_.contains(&p) || !moves(p) || placed(p)) continue;
        throw IoError(program_ + " export: " + entry.path +
                      (tie(p) ? " follows a free value" : " is free") + " and has no place in " + where +
                      "; fix it to export");
    }
}

std::vector<bool> excluded_points(const std::vector<double>& x, const BraggPdExperiment& experiment) {
    std::vector<bool> out(x.size(), false);
    const std::vector<PointExclusion> rows = point_exclusions(experiment);
    for (std::size_t i = 0; i < x.size() && i < rows.size(); ++i) out[i] = rows[i].out();
    return out;
}

std::vector<double> written_sigma(const std::vector<double>& x, const BraggPdExperiment& experiment) {
    // NOLINTNEXTLINE(bugprone-unchecked-optional-access): x is its axis
    std::vector<double> sigma = experiment.data->intensity_meas_su.get();
    if (sigma.size() != x.size()) return sigma;
    const std::vector<bool> out = excluded_points(x, experiment);
    for (std::size_t i = 0; i < x.size(); ++i)
        if (out[i] && sigma[i] == 0.) sigma[i] = 1.;
    return sigma;
}

FittedRange fitted_range(const std::vector<double>& x, const BraggPdExperiment& experiment,
                         const std::string& program) {
    const std::vector<bool> out = excluded_points(x, experiment);
    const auto kept = std::find(out.begin(), out.end(), false);
    if (kept == out.end()) throw IoError(program + " export: " + experiment.name.value() + ": every point is excluded");
    FittedRange range;
    range.first = static_cast<std::size_t>(kept - out.begin());
    range.last = x.size() - 1 - static_cast<std::size_t>(std::find(out.rbegin(), out.rend(), false) - out.rbegin());
    range.low = range.first == 0 ? x.front() : 0.5 * (x[range.first - 1] + x[range.first]);
    range.high = range.last + 1 == x.size() ? x.back() : 0.5 * (x[range.last] + x[range.last + 1]);
    for (std::size_t i = range.first; i <= range.last; ++i) {
        if (!out[i]) continue;
        std::size_t j = i;
        while (j + 1 <= range.last && out[j + 1]) ++j;
        range.excluded.emplace_back(0.5 * (x[i - 1] + x[i]), 0.5 * (x[j] + x[j + 1]));
        i = j;
    }
    return range;
}

namespace {

// A polynomial in t on [-1, 1] as Chebyshev coefficients, and back: both through the power basis, which is exact at
// the low degrees a background has.
std::vector<double> chebyshev_to_power(const std::vector<double>& c) {
    std::vector<double> power(c.size(), 0.);
    std::vector<double> previous{1.};
    std::vector<double> current{0., 1.};
    for (std::size_t k = 0; k < c.size(); ++k) {
        const auto& term = k == 0 ? previous : current;
        for (std::size_t j = 0; j < term.size() && j < power.size(); ++j) power[j] += c[k] * term[j];
        if (k >= 1) {
            std::vector<double> next(current.size() + 1, 0.);
            for (std::size_t j = 0; j < current.size(); ++j) next[j + 1] += 2 * current[j];
            for (std::size_t j = 0; j < previous.size(); ++j) next[j] -= previous[j];
            previous = std::move(current);
            current = std::move(next);
        }
    }
    return power;
}

std::vector<double> power_to_chebyshev(std::vector<double> power) {
    std::vector<double> c(power.size(), 0.);
    for (std::size_t k = power.size(); k-- > 0;) {
        std::vector<double> unit(k + 1, 0.);
        unit[k] = 1.;
        const auto basis = chebyshev_to_power(unit);
        c[k] = power[k] / basis[k];
        for (std::size_t j = 0; j <= k; ++j) power[j] -= c[k] * basis[j];
    }
    return c;
}

// A power series in u expressed in t, where u = alpha t + beta.
std::vector<double> substitute(const std::vector<double>& power, double alpha, double beta) {
    std::vector<double> out(power.size(), 0.);
    std::vector<double> term{1.};  // (alpha t + beta)^k
    for (std::size_t k = 0; k < power.size(); ++k) {
        for (std::size_t j = 0; j < term.size(); ++j) out[j] += power[k] * term[j];
        std::vector<double> next(term.size() + 1, 0.);
        for (std::size_t j = 0; j < term.size(); ++j) {
            next[j] += beta * term[j];
            next[j + 1] += alpha * term[j];
        }
        term = std::move(next);
    }
    return out;
}

}  // namespace

ChebyshevSeries chebyshev_background(const BraggPdExperiment& experiment, double a, double b, const Ties& ties,
                                     const std::string& program) {
    const auto unsupported = [&](const std::string& message) {
        throw IoError(program + " export: " + experiment.name.value() + ": " + message);
    };
    if (experiment.background_terms.empty()) unsupported("the background has no terms");
    int top = 0;
    std::size_t free_terms = 0;
    for (const auto& term : experiment.background_terms) {
        top = std::max(top, term->order.get());
        if (term->order.get() < 0) unsupported("a background term has a negative order");
        if (ties.tied(term->coef)) {
            unsupported("a background term follows another value or leads one, and " + program +
                        "'s series mixes the terms; fix it, or remove the constraint, to export");
        }
        if (term->coef.free.get()) ++free_terms;
    }
    std::vector<double> coefficients(static_cast<std::size_t>(top) + 1, 0.);
    for (const auto& term : experiment.background_terms) {
        coefficients[static_cast<std::size_t>(term->order.get())] += term->coef.value.get();
    }
    if (free_terms != 0 && free_terms != coefficients.size()) {
        unsupported(program + " refines every background term or none; free all of them, orders 0 to " +
                    std::to_string(top) + ", or none");
    }
    if (!(b > a)) unsupported("the fitted range holds one point");
    const bool chebyshev = experiment.background_type == "chebyshev";
    double alpha = 1., beta = 0.;  // the series' own variable is u = alpha t + beta, with x = (a + b)/2 + (b - a) t/2
    if (chebyshev) {
        const double low = experiment.background_x_min.value_or(a);
        const double high = experiment.background_x_max.value_or(b);
        if (!(high > low)) unsupported("the Chebyshev interval is empty");
        // u = (2x - low - high)/(high - low)
        if (low == a && high == b) {
            const std::size_t terms = coefficients.size();
            return {std::move(coefficients), std::vector<double>(terms, 0.), free_terms != 0};
        }
        alpha = (b - a) / (high - low);
        beta = (a + b - low - high) / (high - low);
    } else if (experiment.background_type == "polynomial") {
        const double origin = experiment.background_origin.value_or(0.);
        if (origin == 0.) unsupported("the polynomial background has no origin");
        // u = x/origin - 1
        alpha = (b - a) / (2 * origin);
        beta = (a + b) / (2 * origin) - 1;
    } else {
        unsupported("background " + experiment.background_type);
    }
    const auto own_power = [&](const std::vector<double>& c) { return chebyshev ? chebyshev_to_power(c) : c; };
    const auto converted = [&](const std::vector<double>& c) {
        return power_to_chebyshev(substitute(own_power(c), alpha, beta));
    };
    std::vector<double> rounding(coefficients.size(), 0.);
    for (std::size_t k = 1; k < coefficients.size(); ++k) {
        std::vector<double> unit(coefficients.size(), 0.);
        unit[k] = 1.;
        const auto power = own_power(unit), column = converted(unit);
        double size = 0.;
        for (std::size_t j = power.size(); j-- > 0;) {
            size = size * (std::abs(alpha) + std::abs(beta)) + std::abs(power[j]);
        }
        size *= 4. * static_cast<double>(k + 1) * std::numeric_limits<double>::epsilon() * std::abs(coefficients[k]);
        for (std::size_t n = 0; n < k; ++n) {
            if (column[n] != 0.) rounding[n] += size;
        }
    }
    return {converted(coefficients), std::move(rounding), free_terms != 0};
}

std::vector<double> chebyshev_as_power(const std::vector<double>& coefficients, double a, double b) {
    // t = (2x - a - b)/(b - a)
    return substitute(chebyshev_to_power(coefficients), 2 / (b - a), -(a + b) / (b - a));
}

std::vector<double> segment_curve(const BraggPdExperiment& experiment, const std::vector<double>& x,
                                  const std::string& program) {
    const auto unsupported = [&](const std::string& message) {
        throw IoError(program + " export: " + experiment.name.value() + ": " + message);
    };
    std::vector<std::pair<double, double>> anchors;
    for (const auto& point : experiment.background) {
        anchors.emplace_back(point->position.get(), point->intensity.value.get());
    }
    if (anchors.empty()) unsupported("the background has no points");
    std::sort(anchors.begin(), anchors.end());
    for (std::size_t i = 1; i < anchors.size(); ++i) {
        if (anchors[i].first == anchors[i - 1].first) unsupported("two background points share one position");
    }
    std::vector<double> y;
    for (const double at : x) {
        const auto next = std::lower_bound(anchors.begin(), anchors.end(), std::pair{at, -INFINITY});
        if (next == anchors.begin()) {
            y.push_back(anchors.front().second);
        } else if (next == anchors.end()) {
            y.push_back(anchors.back().second);
        } else {
            const auto& [x0, y0] = *(next - 1);
            const auto& [x1, y1] = *next;
            y.push_back(y0 + (y1 - y0) * (at - x0) / (x1 - x0));
        }
    }
    return y;
}

std::vector<double> chebyshev_fit(const std::vector<double>& x, const std::vector<double>& y,
                                  const std::vector<double>& sigma, const std::vector<bool>& kept, double a, double b,
                                  std::size_t terms) {
    // Householder QR of the weighted Chebyshev design matrix, which stays well conditioned at the degrees used here.
    std::vector<std::vector<double>> rows;
    std::vector<double> rhs;
    for (std::size_t i = 0; i < x.size(); ++i) {
        if (!kept[i]) continue;
        const double t = (2 * x[i] - a - b) / (b - a);
        std::vector<double> row(terms);
        for (std::size_t k = 0; k < terms; ++k) {
            row[k] = k == 0 ? 1. : k == 1 ? t : 2 * t * row[k - 1] - row[k - 2];
        }
        for (double& term : row) term /= sigma[i];
        rows.push_back(std::move(row));
        rhs.push_back(y[i] / sigma[i]);
    }
    const std::size_t m = rows.size();
    if (m < terms) return {};
    for (std::size_t k = 0; k < terms; ++k) {
        double norm = 0.;
        for (std::size_t i = k; i < m; ++i) norm += rows[i][k] * rows[i][k];
        norm = std::sqrt(norm);
        if (norm == 0.) return {};
        const double alpha = rows[k][k] > 0 ? -norm : norm;
        std::vector<double> v(m, 0.);
        for (std::size_t i = k; i < m; ++i) v[i] = rows[i][k];
        v[k] -= alpha;
        double vv = 0.;
        for (std::size_t i = k; i < m; ++i) vv += v[i] * v[i];
        if (vv == 0.) continue;
        for (std::size_t j = k; j < terms; ++j) {
            double dot = 0.;
            for (std::size_t i = k; i < m; ++i) dot += v[i] * rows[i][j];
            for (std::size_t i = k; i < m; ++i) rows[i][j] -= 2 * dot / vv * v[i];
        }
        double dot = 0.;
        for (std::size_t i = k; i < m; ++i) dot += v[i] * rhs[i];
        for (std::size_t i = k; i < m; ++i) rhs[i] -= 2 * dot / vv * v[i];
    }
    std::vector<double> c(terms, 0.);
    for (std::size_t k = terms; k-- > 0;) {
        double sum = rhs[k];
        for (std::size_t j = k + 1; j < terms; ++j) sum -= rows[k][j] * c[j];
        if (rows[k][k] == 0.) return {};
        c[k] = sum / rows[k][k];
    }
    return c;
}

SegmentSeries segment_series(const BraggPdExperiment& experiment, const std::vector<double>& x,
                             const std::vector<double>& sigma, const std::vector<bool>& kept, const Ties& ties,
                             const std::string& program, bool fixed_export,
                             const std::function<Curve(const std::vector<double>&)>& as_written) {
    constexpr std::size_t most_terms = 24;
    constexpr double rms_limit = 0.5, point_limit = 3.;
    const auto refuse = [&](const std::string& what) {
        throw IoError(program + " export: " + experiment.name.value() + ": " + what);
    };
    for (const auto& point : experiment.background) {
        if (ties.tied(point->intensity)) {
            refuse("a background height that follows or leads another value is not written to " + program);
        }
    }
    for (const auto& point : experiment.background) {
        if (point->intensity.free.get()) {
            refuse("free line-segment heights are not written to " + program + ", whose polynomial would refine along "
                   "other directions; fix the background first" + (fixed_export ? ", or export with --fixed" : ""));
        }
    }
    const auto curve = segment_curve(experiment, x, program);
    for (std::size_t terms = 1; terms <= most_terms; ++terms) {
        auto coefficients = chebyshev_fit(x, curve, sigma, kept, x.front(), x.back(), terms);
        if (coefficients.empty()) break;
        const auto written = as_written(coefficients);
        double squares = 0., worst = 0.;
        std::size_t count = 0;
        for (std::size_t i = 0; i < x.size(); ++i) {
            if (!kept[i]) continue;
            const double d = std::abs(written(x[i]) - curve[i]) / sigma[i];
            squares += d * d;
            worst = std::max(worst, d);
            ++count;
        }
        const double rms = std::sqrt(squares / static_cast<double>(count));
        if (std::isfinite(rms) && rms <= rms_limit && worst <= point_limit) {
            return {std::move(coefficients), std::format("{} σ rms and at most {} σ", rms, worst)};
        }
    }
    refuse("the fixed line-segment background has no " + program + " polynomial of up to " +
           std::to_string(most_terms) + " terms within 0.5 σ rms and 3 σ at every point");
    return {};
}

void require_site_count(const Structure& structure, const AtomSite& site, int counted, const std::string& program) {
    const auto own = detail::site_count(structure, site);
    if (own.atoms == 0 || own.atoms == counted) return;
    throw IoError(detail::joined({program, " export: ", structure.name.value(), ": atom ", site.id.value(),
                                  " is on Wyckoff position ", own.position, ", but ", program, " counts ",
                                  std::to_string(counted), " atoms at its coordinates; the letter and the coordinates must agree"}));
}

void require_counted_sites(const Structure& structure, const std::string& program,
                           const std::vector<double>& tolerances,
                           const std::function<std::array<double, 3>(const AtomSite&)>& as_read) {
    for (const auto& site : structure.atom_sites) {
        if (detail::site_count(structure, *site).atoms == 0) return;
        const auto fract = as_read ? as_read(*site)
                                   : std::array<double, 3>{site->fract_x.value.get(), site->fract_y.value.get(),
                                                           site->fract_z.value.get()};
        for (const double tolerance : tolerances) {
            require_site_count(structure, *site, detail::image_count(structure, fract, tolerance), program);
        }
    }
}

std::string ion_name(const std::string& symbol) {
    const auto charge = symbol.find_first_of("0123456789+-");
    if (charge == std::string::npos) return symbol;
    const auto digits = symbol.substr(charge);
    if (digits.empty() || (digits.back() != '+' && digits.back() != '-')) return symbol;
    return symbol.substr(0, charge) + digits.back() + digits.substr(0, digits.size() - 1);
}

}  // namespace edi::program_export
