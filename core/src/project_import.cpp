// SPDX-License-Identifier: BSD-3-Clause
// The shared part of importing another program's project (ADR-0098): the importer list, finding the importer for a
// file, and the steps every conversion goes through.

#include "edi/ascii_text.hpp"
#include "edi/background_estimate.hpp"
#include "edi/project_import.hpp"

#include <algorithm>
#include <numeric>
#include <numbers>
#include <cctype>
#include <charconv>
#include <cmath>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <limits>
#include <locale>
#include <map>
#include <mutex>
#include <set>
#include <sstream>

#include "edi/categories.hpp"
#include "edi/data_load.hpp"
#include "edi/edits.hpp"
#include "edi/io.hpp"
#include "edi/model.hpp"
#include "edi/parameter_walk.hpp"
#include "edi/display.hpp"
#include "cryspy_project.hpp"
#include "edi/fullprof.hpp"
#include "fullprof_project_io.hpp"
#include "gsas_export.hpp"
#include "identity_bridge.hpp"
#include "maud_export.hpp"
#include "topas_export.hpp"
#include "program_export.hpp"
#include "gsas_project.hpp"
#include "jana_export.hpp"
#include "jana_project.hpp"
#include "maud_objects.hpp"
#include "topas_project.hpp"
#include "joined_text.hpp"
#include "number_token.hpp"

namespace edi {
namespace fs = std::filesystem;

namespace {

std::string lowercase(std::string text) {
    return ascii_lower(std::move(text));
}

std::mutex& importers_mutex() {
    static std::mutex mutex;
    return mutex;
}

std::vector<ProjectImporter>& importers() {
    static std::vector<ProjectImporter> list{
        {"cryspy", {".rcif"}, [](const std::string& path, const WarningSink& on_warning) {
             return load_cryspy_project(path, on_warning);
         }},
        {"FullProf", {".pcr"}, [](const std::string& path, const WarningSink& on_warning) {
             return detail::import_fullprof_project(path, on_warning);
         }, true},
        {"GSAS-II", {".gpx", ".gsas.json"}, [](const std::string& path, const WarningSink& on_warning) {
             return load_gsas_project(path, on_warning);
         }},
        {"GSAS", {".exp"}, [](const std::string& path, const WarningSink& on_warning) {
             return detail::import_gsas_exp_project(path, on_warning);
         }},
        {"MAUD", {".par"}, [](const std::string& path, const WarningSink& on_warning) {
             return detail::import_maud_project(path, on_warning);
         }},
        {"TOPAS", {".inp"}, [](const std::string& path, const WarningSink& on_warning) {
             return detail::import_topas_project(path, on_warning);
         }},
        {"Jana", {".m50", ".m40", ".m41"}, [](const std::string& path, const WarningSink& on_warning) {
             return detail::import_jana_project(path, on_warning);
         }},
    };
    return list;
}

// The importer's suffix that ends the file name, longest first so ".gsas.json" wins over a shorter one.
std::optional<std::string> matching_suffix(const ProjectImporter& importer, const std::string& filename) {
    std::optional<std::string> found;
    for (const auto& suffix : importer.suffixes) {
        if (filename.ends_with(suffix) && filename.size() > suffix.size() && (!found || suffix.size() > found->size())) {
            found = suffix;
        }
    }
    return found;
}

std::string parameter_place(const Project& project, std::size_t index) {
    std::size_t at = 0;
    for (const auto& structure : project.structures) {
        const auto count = structure->parameters().size();
        if (index < at + count) return "structure '" + structure->name.value() + "'";
        at += count;
    }
    for (const auto& experiment : project.experiments) {
        const auto count = experiment->parameters().size();
        if (index < at + count) return "experiment '" + experiment->name.value() + "'";
        at += count;
    }
    return "the project";
}

std::string parameter_name(const Parameter& parameter) {
    return parameter.spec != nullptr ? std::string(parameter.spec->name) : std::string("a parameter");
}

}  // namespace

std::vector<ProjectImporter> project_importers() {
    const std::lock_guard lock(importers_mutex());
    return importers();
}

void register_project_importer(ProjectImporter importer) {
    if (importer.program.empty() || importer.suffixes.empty() || !importer.convert) {
        throw std::invalid_argument("a project importer needs a program name, at least one suffix and a conversion");
    }
    for (auto& suffix : importer.suffixes) {
        suffix = lowercase(suffix);
        if (suffix.size() < 2 || suffix.front() != '.') {
            throw std::invalid_argument("an importer's suffix starts with a dot: '" + suffix + "'");
        }
    }
    const std::lock_guard lock(importers_mutex());
    for (const auto& existing : importers()) {
        for (const auto& suffix : importer.suffixes) {
            if (std::find(existing.suffixes.begin(), existing.suffixes.end(), suffix) != existing.suffixes.end()) {
                throw std::invalid_argument("the " + existing.program + " importer already reads " + suffix + " files");
            }
        }
    }
    importers().push_back(std::move(importer));
}

std::optional<ProjectImporter> project_importer_for(const std::string& path) {
    const auto filename = lowercase(fs::path(path).filename().string());
    const std::lock_guard lock(importers_mutex());
    std::optional<ProjectImporter> best;
    std::size_t best_length = 0;
    for (const auto& importer : importers()) {
        if (const auto suffix = matching_suffix(importer, filename); suffix && suffix->size() > best_length) {
            best = importer;
            best_length = suffix->size();
        }
    }
    return best;
}

std::string imported_project_among(const std::string& program, const std::vector<std::string>& paths) {
    std::string found;
    for (const auto& path : paths) {
        const auto importer = project_importer_for(path);
        if (!importer || importer->program != program) continue;
        if (!found.empty()) {
            throw IoError("the chosen files hold more than one " + program + " project: " + fs::path(found).filename().string() +
                          " and " + fs::path(path).filename().string() + "; choose one, with its data files");
        }
        found = path;
    }
    if (!found.empty()) return found;
    std::string suffixes;
    for (const auto& importer : project_importers()) {
        if (importer.program != program) continue;
        for (const auto& suffix : importer.suffixes) suffixes += (suffixes.empty() ? "" : " or ") + suffix;
    }
    throw IoError("the chosen files hold no " + program + " project (" + suffixes + ")");
}

bool is_imported_project_path(const std::string& path) {
    std::error_code error;
    return project_importer_for(path).has_value() && !fs::is_directory(fs::path(path), error);
}

Project import_project(const std::string& path, const WarningSink& on_warning) {
    const auto importer = project_importer_for(path);
    if (!importer) {
        throw IoError("No importer reads '" + path + "'");
    }
    // With no sink the notes go to stderr, as the project loader's own warnings do.
    const WarningSink sink = on_warning ? on_warning : WarningSink([](const std::string& message) {
        std::cerr << "Warning: " << message << "\n";
    });
    Project project = importer->convert(path, sink);
    detail::finish_imported_project(project, *importer, path);
    return project;
}

std::vector<ProjectExporter> project_exporters() {
    return {
        {"cryspy", program_export::file_kinds("cryspy"),
         [](const Project& project, const std::string& directory, bool fixed) {
             return fixed ? export_cryspy_project(program_export::all_fixed(project), directory)
                          : export_cryspy_project(project, directory);
         }},
        {"FullProf", program_export::file_kinds("fullprof"),
         [](const Project& project, const std::string& directory, bool fixed) {
             return export_fullprof_project(project, directory, fixed);
         }},
        {"GSAS-II", program_export::file_kinds("gsas-ii"),
         [](const Project& project, const std::string& directory, bool fixed) {
             return export_gsas_ii_project(project, directory, fixed);
         }},
        {"MAUD", program_export::file_kinds("maud"),
         [](const Project& project, const std::string& directory, bool fixed) {
             return export_maud_project(project, directory, fixed);
         }},
        {"Jana2020", program_export::file_kinds("jana"),
         [](const Project& project, const std::string& directory, bool fixed) {
             return export_jana_project(project, directory, fixed);
         }},
        {"TOPAS", program_export::file_kinds("topas"),
         [](const Project& project, const std::string& directory, bool fixed) {
             return export_topas_project(project, directory, fixed);
         }},
    };
}

std::string export_project(const std::string& program, const Project& project, const std::string& directory,
                           bool fixed) {
    for (const auto& exporter : project_exporters()) {
        if (ascii_lower(exporter.program) != ascii_lower(program)) continue;
        return exporter.write(project, directory, fixed);
    }
    throw IoError("No exporter writes " + program + " projects");
}

void check_import_roundtrip(const Project& imported, const std::string& directory) {
    save_project(imported, directory);
    Project reopened = load_project(directory);
    auto& original = const_cast<Project&>(imported);  // parameter_entries hands out pointers; nothing is changed
    const auto key = [](const ParameterEntry& entry) { return entry.block_kind + ":" + entry.block_name + ":" + entry.path; };
    std::map<std::string, ParameterEntry> after;
    for (auto& entry : parameter_entries(reopened)) after.emplace(key(entry), entry);
    const auto before = parameter_entries(original);
    const auto spelling = save_spelling(imported);
    if (before.size() != after.size()) {
        throw IoError("the saved project reopens with " + std::to_string(after.size()) + " parameters instead of " +
                      std::to_string(before.size()));
    }
    for (const auto& entry : before) {
        const auto found = after.find(key(entry));
        if (found == after.end()) throw IoError("the saved project reopens without " + key(entry));
        const Parameter& a = *entry.parameter;
        const Parameter& b = *found->second.parameter;
        const std::string where = entry.path + " of " + entry.block_kind + " '" + entry.block_name + "'";
        if (a.spec != b.spec) {
            throw IoError("the saved project reopens " + where + " as " + parameter_name(b));
        }
        if (a.free.get() != b.free.get()) {
            throw IoError("the saved project reopens " + where + (b.free.get() ? " free" : " fixed"));
        }
        // A value symmetry fixes or a tie sets is worked out again when the project opens.
        if (!entry.refinable || !found->second.refinable) continue;
        const double x = a.value.get();
        const double y = b.value.get();
        const auto close = [&](double expected, double relative, double absolute) {
            return std::abs(expected - y) <= relative * std::max(std::abs(expected), std::abs(y)) + absolute;
        };
        // The value as the save spells it: rounded by its s.u. under the project's rule, or exactly where the writer
        // keeps a cell or every value exact (save_spelling).
        std::optional<double> spelled;
        if (a.spec != nullptr && std::isfinite(x)) {
            std::istringstream written(file_text(a, imported.su_rule, written_exactly(spelling, imported, a)).value);
            written.imbue(std::locale::classic());
            double parsed = 0;
            if (written >> parsed && (written >> std::ws).eof()) spelled = parsed;
        }
        const auto su = a.uncertainty.get();
        const bool rounded_by_su = a.free.get() && su.value_or(0.) > 0.;
        // A value the s.u. does not round is saved to at least six significant digits.
        const bool kept = (spelled && close(*spelled, 1e-12, 1e-15)) || (!rounded_by_su && close(x, 5e-6, 1e-12));
        if (!kept) {
            std::ostringstream text;
            text.imbue(std::locale::classic());
            text.precision(17);
            text << "the saved project reopens " << where << " at " << y << " instead of " << spelled.value_or(x);
            throw IoError(text.str());
        }
    }
}

namespace detail {

std::string imported_name(std::string name, std::string_view fallback) {
    for (char& c : name) {
        if (!std::isalnum(static_cast<unsigned char>(c)) && c != '_' && c != '-') {
            c = '_';
        }
    }
    if (!persistable_name(name) || !std::isalpha(static_cast<unsigned char>(name.front()))) {
        name = std::string(fallback) + name;
    }
    if (name.size() < 2) {
        name += '_';
    }
    name.resize(std::min<std::size_t>(name.size(), 31));
    return name;
}

void finish_imported_project(Project& project, const ProjectImporter& importer, const std::string& path) {
    const auto filename = fs::path(path).filename().string();
    const auto suffix = matching_suffix(importer, lowercase(filename));
    const auto stem = suffix ? filename.substr(0, filename.size() - suffix->size()) : fs::path(path).stem().string();
    project.metadata.name = validated_project_name(imported_name(stem, "project_"));
    if (project.metadata.description.empty()) {
        project.metadata.description = "Imported from " + importer.program + ": " + filename;
    }
    // A conversion that replaced a whole parameter instead of setting its value leaves it without the slot's metadata
    // (its name, units and limits); a peak slot takes its own back, anything else is the importer's mistake.
    for (const auto& experiment : project.experiments) {
        canonicalize_peak_specs(experiment->peak);
        require_peak_slots_fit_type(*experiment);
        // Every constant-wavelength powder instrument lists both sample shifts, as an .edi file loads them: a program
        // that has none gives crysta's default, 0 and fixed.
        const auto& type = experiment->experiment_type;
        if (type.effective_sample_form() == SampleFormEnum::POWDER &&
            type.effective_beam_mode() == BeamModeEnum::CONSTANT_WAVELENGTH) {
            for (auto [slot, spec] : {std::pair{&experiment->instrument.calib_sample_displacement, &spec::instrument_sample_displacement},
                                      std::pair{&experiment->instrument.calib_sample_transparency, &spec::instrument_sample_transparency}}) {
                if (!*slot) {
                    *slot = Parameter{};
                    (*slot)->spec = spec;
                }
            }
        }
        refuse_ikeda_carpenter_domain(*experiment, filename);
    }
    const auto parameters = project.parameters();
    for (std::size_t i = 0; i < parameters.size(); ++i) {
        if (parameters[i]->spec == nullptr) {
            throw IoError("The " + importer.program + " import left a parameter of " + parameter_place(project, i) +
                          " without its metadata");
        }
    }
}

std::optional<SpaceGroupSettingName> space_group_with_setting(const std::string& symbol) {
    const auto colon = symbol.find(':');
    auto setting = space_group_setting_for_name(symbol.substr(0, colon));
    if (!setting || colon == std::string::npos) return setting;
    return space_group_setting_for_code(setting->it_number, lowercase(symbol.substr(colon + 1)));
}

std::string relation_number(double value) {
    // The fewest digits that read back as the same double, in full unless a power of ten is clearly shorter: 100000,
    // 0.00001, 4.33e-08.
    char digits[400];
    const auto text = [&](std::chars_format format) {
        return std::string(digits, std::to_chars(digits, digits + sizeof digits, value, format).ptr);
    };
    std::string plain = text(std::chars_format::fixed);
    std::string scientific = text(std::chars_format::scientific);
    return plain.size() <= scientific.size() + 2 ? plain : scientific;
}

namespace {
// `value` to that many significant digits.
double rounded_to(double value, int digits) {
    char text[64];
    const auto end = std::to_chars(text, text + sizeof text, value, std::chars_format::scientific, digits - 1).ptr;
    double rounded = value;
    detail::read_number(std::string(text, end), rounded);
    return rounded;
}

// `text` with one more term, `factor × name`: the factor 1 is left out, and a negative one is subtracted.
void add_term(std::string& text, double factor, const std::string& name) {
    text += text.empty() ? (factor < 0. ? "-" : "") : factor < 0. ? " - " : " + ";
    if (std::abs(factor) != 1.) text += relation_number(std::abs(factor)) + (name.empty() ? "" : " * ");
    else if (name.empty()) text += "1";
    text += name;
}

// `value = start + Σ factor × (leader − leader start)` in the shortest text with the same factors that gives the start
// within one unit in its last place: `b`, `2 * b`, `b + 0.5`. Where no such text does, or it is longer, the starts are
// written out, which gives the start exactly.
std::string shift_expression(double start, const std::vector<FollowedShift>& shifts, const std::vector<std::string>& names) {
    std::string terms, shifted;
    std::map<std::string, double> values;
    double rest = start;
    if (start != 0.) shifted = relation_number(start);
    for (std::size_t i = 0; i < shifts.size(); ++i) {
        const double from = shifts[i].leader->value.get();
        values[names[i]] = from;
        if (shifts[i].factor == 0.) continue;
        rest -= shifts[i].factor * from;
        add_term(terms, shifts[i].factor, names[i]);
        add_term(shifted, shifts[i].factor,
                 from == 0. ? names[i] : "(" + names[i] + (from < 0. ? " + " : " - ") + relation_number(std::abs(from)) + ")");
    }
    if (terms.empty()) return relation_number(start);
    const auto gives_start = [&](const std::string& text) {
        const double value = constraint_value(text, values);
        return value == start || value == std::nextafter(start, value);
    };
    if (gives_start(terms)) return terms;
    // The fewest digits of the rest that give the start.
    for (int digits = 1; rest != 0. && digits <= std::numeric_limits<double>::max_digits10; ++digits) {
        const double shorter = rounded_to(rest, digits);
        // A positive rest leads where the first term begins with a minus.
        std::string text = shorter > 0. && terms.starts_with('-') ? relation_number(shorter) + " - " + terms.substr(1) : terms;
        if (text == terms) add_term(text, shorter, "");
        if (text.size() > shifted.size()) break;
        if (gives_start(text)) return text;
    }
    return shifted;
}

// The aliases and constraints that make parameters follow others' shifts. A parameter that has an alias keeps it.
class ShiftRelations {
public:
    ShiftRelations(Project& project, const std::function<void(const std::string& path)>& refuse)
        : project_(project), refuse_(refuse) {
        for (const auto& slot : named_slots(project)) names_.emplace(slot.parameter, slot.unique_name);
        for (const auto& row : project.aliases) aliased_.emplace(row->parameter_unique_name.value(), row->id.value());
    }

    std::string alias(Parameter* parameter, const std::string& id, const std::string& path) {
        const auto name = names_.find(parameter);
        if (name == names_.end()) refuse_(path);
        const auto [known, added] = aliased_.emplace(name->second, id);
        if (added) {
            auto row = std::make_shared<ParameterAlias>();
            row->id = id;
            row->parameter_unique_name = name->second;
            project_.aliases.push_back(row);
        }
        return known->second;
    }

    void follow(Parameter* parameter, const std::string& id, const std::string& path,
                const std::vector<FollowedShift>& shifts) {
        std::vector<std::string> names;
        names.reserve(shifts.size());
        for (const auto& shift : shifts) names.push_back(alias(shift.leader, shift.id, shift.path));
        auto constraint = std::make_shared<ParameterConstraint>();
        const std::string target = alias(parameter, id, path);
        constraint->id = target;
        constraint->expression = target + " = " + shift_expression(parameter->value.get(), shifts, names);
        parameter->free = false;
        parameter->uncertainty = Uncertainty::none();
        project_.constraints.push_back(constraint);
    }

private:
    Project& project_;
    const std::function<void(const std::string& path)>& refuse_;
    std::map<Parameter*, std::string> names_;
    std::map<std::string, std::string> aliased_;
};
}  // namespace

void add_shared_shift_relations(Project& project, const std::vector<SharedShiftGroup>& groups,
                                const std::function<void(const std::string& path)>& refuse) {
    ShiftRelations relations(project, refuse);
    for (const auto& group : groups) {
        if (group.members.empty()) continue;
        const auto& leader = group.members.front();
        relations.alias(leader.parameter, group.id + "_0", leader.path);
        for (std::size_t i = 1; i < group.members.size(); ++i) {
            const auto& member = group.members[i];
            relations.follow(member.parameter, group.id + "_" + std::to_string(i), member.path,
                             {{leader.parameter, member.direction / leader.direction, group.id + "_0", leader.path}});
        }
    }
}

void add_followed_shifts(Project& project, Parameter* parameter, const std::string& id, const std::string& path,
                         const std::vector<FollowedShift>& shifts,
                         const std::function<void(const std::string& path)>& refuse) {
    ShiftRelations(project, refuse).follow(parameter, id, path, shifts);
}

double cell_volume(const Structure& structure) {
    const auto& cell = structure.cell;
    const auto cosine = [](const Parameter& angle) { return std::cos(angle.value.get() * std::numbers::pi / 180); };
    const double a = cosine(cell.angle_alpha), b = cosine(cell.angle_beta), c = cosine(cell.angle_gamma);
    return cell.length_a.value.get() * cell.length_b.value.get() * cell.length_c.value.get() *
           std::sqrt(1 - a * a - b * b - c * c + 2 * a * b * c);
}

void add_volume_scale_relations(Project& project, const std::string& id, const std::vector<VolumeScaleMember>& members,
                                int power, bool shared, const std::function<void(const std::string& path)>& refuse) {
    std::map<Parameter*, std::string> names;
    for (const auto& slot : named_slots(project)) names.emplace(slot.parameter, slot.unique_name);
    const auto structure_of = [&](const std::string& name) -> Structure& {
        for (auto& structure : project.structures) {
            if (structure->name.value() == name) return *structure;
        }
        throw std::invalid_argument("no structure " + name);
    };
    // A cell moves when one of its values is refined or follows another value through a relation.
    std::map<std::string, std::string> aliased;
    for (const auto& row : project.aliases) aliased.emplace(row->id.value(), row->parameter_unique_name.value());
    std::set<std::string> followers;
    for (const auto& constraint : project.constraints) {
        const std::string& expression = constraint->expression.value();
        const auto lhs = aliased.find(expression.substr(0, expression.find(" =")));
        if (lhs != aliased.end()) followers.insert(lhs->second);
    }
    const auto moves = [&](Structure& structure) {
        for (Parameter* parameter : structure.cell.parameters()) {
            const auto name = names.find(parameter);
            if (parameter->free.get() || (name != names.end() && followers.contains(name->second))) return true;
        }
        return false;
    };
    int count = 0;
    const auto alias = [&](Parameter* parameter, const std::string& path) {
        const auto name = names.find(parameter);
        if (name == names.end()) refuse(path);
        auto row = std::make_shared<ParameterAlias>();
        row->id = id + "_" + std::to_string(count++);
        row->parameter_unique_name = name->second;
        project.aliases.push_back(row);
        return row->id.value();
    };
    // The volume as crysta's relations write it, the angles turned to radians.
    const auto volume = [&](Structure& structure, const std::string& path) {
        auto cell = structure.cell.parameters();
        std::string v[6];
        for (std::size_t i = 0; i < 6; ++i) v[i] = alias(cell[i], path);
        const std::string r = " * " + relation_number(std::numbers::pi / 180) + ")";
        const std::string ca = "cos(" + v[3] + r, cb = "cos(" + v[4] + r, cg = "cos(" + v[5] + r;
        return "(" + v[0] + " * " + v[1] + " * " + v[2] + " * sqrt(1 - " + ca + "**2 - " + cb + "**2 - " + cg +
               "**2 + 2 * " + ca + " * " + cb + " * " + cg + "))";
    };
    const auto relate = [&](Parameter* target, const std::string& path, const std::string& expression) {
        const std::string name = alias(target, path);
        auto constraint = std::make_shared<ParameterConstraint>();
        constraint->id = name;
        constraint->expression = name + " = " + expression;
        target->free = false;
        target->uncertainty = Uncertainty::none();
        project.constraints.push_back(constraint);
    };
    const std::string p = std::to_string(power);
    if (shared) {
        if (members.size() < 2) return;
        Structure& first = structure_of(members.front().structure);
        const double v0 = cell_volume(first), s0 = members.front().scale->value.get();
        const std::string leader = alias(members.front().scale, members.front().path);
        const std::string V0 = volume(first, members.front().path);
        for (std::size_t k = 1; k < members.size(); ++k) {
            Structure& own = structure_of(members[k].structure);
            const double c = members[k].scale->value.get() / s0 * std::pow(cell_volume(own) / v0, power);
            relate(members[k].scale, members[k].path,
                   detail::joined({relation_number(c), " * ", leader, " * (", V0, " / ", volume(own, members[k].path),
                       ")**", p}));
        }
        return;
    }
    for (const auto& member : members) {
        Structure& own = structure_of(member.structure);
        const auto name = names.find(member.scale);
        if (member.scale->free.get() || !moves(own) || (name != names.end() && followers.contains(name->second))) continue;
        const double c = member.scale->value.get() * std::pow(cell_volume(own), power);
        relate(member.scale, member.path, relation_number(c) + " / " + volume(own, member.path) + "**" + p);
    }
}

BraggPdExperiment imported_cw_powder_experiment(RadiationProbeEnum probe) {
    BraggPdExperiment experiment;
    experiment.experiment_type.sample_form = SampleFormEnum::POWDER;
    experiment.experiment_type.beam_mode = BeamModeEnum::CONSTANT_WAVELENGTH;
    experiment.experiment_type.radiation_probe = probe;
    experiment.experiment_type.scattering_type = ScatteringTypeEnum::BRAGG;
    experiment.linked_structures.clear();
    Parameter zero;
    zero.spec = &spec::instrument_twotheta_offset;
    experiment.instrument.calib_twotheta_offset = zero;
    return experiment;
}

bool exclude_unfitted(BraggPdExperiment& experiment, const std::vector<double>& x, const std::vector<bool>& fitted) {
    const std::size_t n = x.size();
    // With the data in, a point that was not measured is none to fit.
    const std::vector<double> none;
    const std::vector<double>& su = experiment.data ? experiment.data->intensity_meas_su.get() : none;
    bool some = false;
    for (std::size_t i = 0; i < n; ++i) some = some || (fitted[i] && !(su.size() == n && su[i] == 0.));
    if (!some) return false;
    for (std::size_t i = 0; i < n;) {
        if (fitted[i]) {
            ++i;
            continue;
        }
        std::size_t end = i;
        while (end < n && !fitted[end]) ++end;
        const double from = i == 0 ? x.front() : std::midpoint(x[i - 1], x[i]);
        const double to = end == n ? x.back() : std::midpoint(x[end - 1], x[end]);
        experiment.excluded_regions.push_back(ExcludedRegion{from, to});
        i = end;
    }
    return true;
}

fs::path sibling_file(const fs::path& project, const fs::path& name, const std::function<void()>& on_several) {
    const auto directory = project.parent_path();
    if (fs::is_regular_file(directory / name)) {
        return directory / name;
    }
    const auto key = lowercase(name.string());
    fs::path match;
    for (const auto& entry : fs::directory_iterator(directory.empty() ? fs::path(".") : directory)) {
        if (entry.is_regular_file() && lowercase(entry.path().filename().string()) == key) {
            if (!match.empty()) on_several();
            match = entry.path();
        }
    }
    return match;
}

std::string referenced_basename(const std::string& reference) {
    const auto separator = reference.find_last_of("/\\");
    return separator == std::string::npos ? reference : reference.substr(separator + 1);
}

}  // namespace detail
}  // namespace edi
