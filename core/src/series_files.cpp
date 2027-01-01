// SPDX-License-Identifier: BSD-3-Clause
// ADR-0088 point 1: grouping a selection of data files into a series of joint fits by their names alone.
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <functional>
#include <limits>
#include <locale>
#include <filesystem>
#include <map>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "crysta/project_output.hpp"
#include "edi/ascii_text.hpp"
#include "edi/data_load.hpp"
#include "edi/gsas_data.hpp"
#include "edi/instrument_file.hpp"
#include "edi/io.hpp"
#include "edi/scan.hpp"
#include "gsas_records.hpp"

namespace edi {

namespace {

// A name cut into runs, digit runs and the text between them, in order.
struct Runs {
    std::vector<std::string> parts;
    std::vector<std::size_t> digits;  // the places of the digit runs in `parts`
};

Runs runs_of(const std::string& name) {
    Runs out;
    for (std::size_t i = 0; i < name.size();) {
        const bool digit = std::isdigit(static_cast<unsigned char>(name[i])) != 0;
        std::size_t j = i;
        while (j < name.size() && (std::isdigit(static_cast<unsigned char>(name[j])) != 0) == digit) {
            ++j;
        }
        if (digit) {
            out.digits.push_back(out.parts.size());
        }
        out.parts.push_back(name.substr(i, j - i));
        i = j;
    }
    return out;
}

}  // namespace

std::vector<SeriesGroup> group_series_files(const std::vector<std::string>& names) {
    std::vector<SeriesGroup> groups;
    const auto each_alone = [&names] {
        std::vector<SeriesGroup> alone;
        alone.reserve(names.size());
        for (const std::string& name : names) {
            alone.push_back({name, {name}});
        }
        return alone;
    };
    if (names.size() < 2) {
        return each_alone();
    }
    std::vector<Runs> cut;
    cut.reserve(names.size());
    for (const std::string& name : names) {
        cut.push_back(runs_of(name));
    }
    // The first digit run, counted from the left, whose text differs between the names.
    const std::size_t count = cut.front().digits.size();
    for (const Runs& runs : cut) {
        if (runs.digits.size() != count) {
            return each_alone();
        }
    }
    std::size_t varying = count;
    for (std::size_t k = 0; k < count && varying == count; ++k) {
        for (const Runs& runs : cut) {
            if (runs.parts[runs.digits[k]] != cut.front().parts[cut.front().digits[k]]) {
                varying = k;
                break;
            }
        }
    }
    if (varying == count) {
        return each_alone();
    }
    std::map<std::string, std::size_t> place;
    for (std::size_t n = 0; n < names.size(); ++n) {
        std::string pattern;
        for (std::size_t i = 0; i < cut[n].parts.size(); ++i) {
            pattern += i == cut[n].digits[varying] ? std::string("*") : cut[n].parts[i];
        }
        // The case of the extension makes no group of its own; the first file's spelling is the pattern's.
        std::string key = pattern;
        for (std::size_t i = std::min(key.rfind('.'), key.size()); i < key.size(); ++i)
            key[i] = ascii_lower(key[i]);
        const auto [it, fresh] = place.try_emplace(key, groups.size());
        if (fresh) {
            groups.push_back({pattern, {}});
        }
        groups[it->second].files.push_back(names[n]);
    }
    return groups;
}

namespace {

// The series itself, on a project already checked; the caller undoes it on a throw.
void set_series_files(Project& project, const std::string& data_dir, const std::vector<SeriesGroup>& groups,
                      const std::function<std::string(std::size_t)>& experiment) {
    project.sequential_fit.data_dir = data_dir;
    // The one-experiment declaration's pattern and template file belong to the scan this replaces.
    project.sequential_fit.file_pattern = "*";
    project.sequential_fit.template_file.clear();
    project.sequential_fit.experiments.clear();
    for (std::size_t g = 0; g < groups.size(); ++g) {
        SequentialFitExperiment member;
        member.experiment_id = experiment(g);
        member.file_pattern = groups[g].pattern;
        project.sequential_fit.experiments.push_back(member);
    }
}

std::vector<std::string> declare_series_unchecked(Project& project, BraggPdExperiment& source,
                                                  const std::string& data_dir, const std::vector<SeriesGroup>& groups,
                                                  const std::string& set_id,
                                                  const std::function<std::string(const std::string&)>& name_of) {
    std::vector<std::string> names{source.name};
    const BraggPdExperiment template_copy(source);
    for (std::size_t g = 1; g < groups.size(); ++g) {
        BraggPdExperiment copy = experiment_copy(project, template_copy);
        const std::string wanted = name_of(groups[g].pattern);
        bool taken = wanted.empty();
        for (const auto& held : project.experiments) {
            taken = taken || datablock_key(held->name, "experiment") == wanted;
        }
        if (!taken) {
            copy.name = wanted;
        }
        names.push_back(copy.name);
        project.experiments.push_back(std::move(copy));
    }
    set_series_files(project, data_dir, groups, [&names](std::size_t g) { return names[g]; });
    ExperimentSet set;
    set.id = set_id;
    set.template_experiment_id = names.front();
    project.experiment_sets.push_back(set);
    for (const std::string& name : names) {
        ExperimentSetMember member;
        member.experiment_id = name;
        member.set_id = set_id;
        project.experiment_set_members.push_back(member);
    }
    return names;
}

}  // namespace

BankSeries group_series_by_bank(const std::vector<SeriesBank>& banks, const std::string& folder,
                                const std::vector<std::string>& names) {
    std::vector<SeriesGroup> found = group_series_files(names);
    std::vector<std::optional<double>> angles;
    for (const SeriesGroup& group : found) {
        std::optional<double> angle;
        for (const std::string& file : group.files) {
            std::optional<double> own;
            try {
                const GsasHeader header = read_gsas_header((std::filesystem::path(folder) / file).string());
                if (header.banks.size() == 1) own = header.banks.front().twotheta;
            } catch (const IoError&) {
                own.reset();  // not a GSAS file: it states no angle
            }
            if (&file == &group.files.front()) {
                angle = own;
            } else if (own.has_value() != angle.has_value() ||
                       (own && std::abs(*own - *angle) > detector_angle_tolerance)) {
                throw std::invalid_argument(file + " and " + group.files.front() +
                                            " are named alike but state different detector angles");
            }
        }
        angles.push_back(angle);
    }
    std::vector<std::optional<double>> wanted;
    wanted.reserve(banks.size());
    for (const SeriesBank& bank : banks) wanted.push_back(bank.angle);
    const std::vector<BankMatch> matches = match_detector_banks(wanted, angles);
    BankSeries out;
    std::vector<bool> used(found.size(), false);
    for (std::size_t i = 0; i < banks.size(); ++i) {
        const BankMatch& match = matches[i];
        if (!match.source) {
            throw std::invalid_argument(
                match.unclear
                    ? "more than one group of files, or of banks, is at the detector angle of " + banks[i].experiment
                    : "no file states the detector angle of " + banks[i].experiment);
        }
        out.groups.push_back(found[*match.source]);
        used[*match.source] = true;
    }
    for (std::size_t g = 0; g < found.size(); ++g) {
        if (!used[g]) out.left_out.push_back({found[g], angles[g]});
    }
    return out;
}

void declare_series_on_banks(Project& project, const std::string& data_dir, const std::vector<SeriesGroup>& groups) {
    if (groups.size() != project.experiments.size()) {
        throw std::invalid_argument("a series needs one group of files for each experiment");
    }
    set_series_files(project, data_dir, groups, [&project](std::size_t g) { return project.experiments[g]->name.value(); });
    SequentialExtractRule rule = temperature_rule("temperature");
    const auto& rules = project.sequential_fit.extract;
    if (std::none_of(rules.begin(), rules.end(), [&rule](const auto& held) { return held->target.value() == rule.target.value(); })) {
        project.sequential_fit.extract.push_back(std::make_shared<SequentialExtractRule>(std::move(rule)));
    }
}

SequentialExtractRule temperature_rule(const std::string& id) {
    SequentialExtractRule rule;
    rule.id = id;
    rule.target = "diffrn.ambient_temperature";
    rule.pattern = "^TEMP\\s+([0-9.]+)";
    rule.required = false;
    return rule;
}

namespace detail {

void write_plain_copy(const std::string& path, const GsasHeader& header, const std::vector<std::string>& comments,
                      const std::vector<double>& x, const std::vector<double>& y, const std::vector<double>& sigma,
                      const std::string& name, const std::vector<std::string>& x_text) {
    std::ostringstream text;
    text.imbue(std::locale::classic());
    text.precision(std::numeric_limits<double>::max_digits10);
    text << "# " << header.title << '\n';
    for (const std::string& comment : comments) text << comment << '\n';
    // In one form whatever the source's. The temperature's is the one a new extraction rule of a scan looks for; the scan's
    // reader passes over a line with a word in it.
    const auto plain = [&text](const char* label, std::optional<double> value) {
        if (!value) return;
        const auto digits = text.precision(10);
        text << label << *value << '\n';
        text.precision(digits);
    };
    plain("TEMP ", header.temperature);
    plain("# detector_twotheta=", header.banks.front().twotheta);
    const bool spelled = x_text.size() == x.size();
    for (std::size_t i = 0; i < x.size(); ++i) {
        if (spelled) text << x_text[i];
        else text << x[i];
        text << ' ' << y[i] << ' ' << sigma[i] << '\n';
    }
    // A scan's copies are project output (ADR-0039): a new file, never written into what stands at its name.
    const int file = crysta::output::open_new_file(path);
    if (file < 0 || !crysta::output::write_and_close(file, text.str()))
        throw IoError(name + " could not be copied into the project");
}

}  // namespace detail

std::string copy_gsas_point(const std::string& from, const std::string& directory, bool whole_name, const std::string& as) {
    const std::string name = std::filesystem::path(from).filename().string();
    const std::size_t banks = read_gsas_header(from).banks.size();
    if (banks != 1)
        throw IoError(name + " holds " + std::to_string(banks) + " detector banks, and a series reads one from each file");
    // The scan's writer, so every series admits the rows and uncertainties a direct load does (ADR-0136).
    return copy_scan_file(from, directory, BeamModeEnum::TIME_OF_FLIGHT, whole_name, as);
}

bool follow_intensity_unit(BraggPdExperiment& experiment, const PdDataBase& before) {
    // The areas over the range both cover: a pattern per ms has 1000 times the area of one per µs.
    constexpr double fullprof = 1000.;
    // The count of a point that was not measured can be anything, and leaving such points out can make a hole, which the
    // area would bridge. The old data do not say which reader they come from, and each kept other points, so every set
    // has to say the same.
    using Kept = bool (*)(double y, bool measured);
    constexpr Kept gsas = [](double y, bool measured) { return y > 0. && measured; };
    constexpr std::array<Kept, 6> readers{
        [](double, bool) { return true; },                              // a saved project
        [](double y, bool) { return y >= 0.; },                         // a file of a series
        [](double y, bool) { return y > 0.; },                          // plain columns, NeXus
        gsas,                                                           // a GSAS file, and its copy
        [](double y, bool measured) { return y <= 0. || measured; },    // a GSAS experiment
        [](double, bool measured) { return measured; }};                // a FullProf project
    using Points = std::pair<std::vector<double>, std::vector<double>>;
    const auto points_of = [](const PdDataBase& data, Kept kept) {
        Points points;
        const std::vector<double> x = data.time_of_flight.get().value_or(std::vector<double>{});
        const std::vector<PointExclusion> rows = point_exclusions(x, data.intensity_meas_su.get());
        const std::vector<double>& counts = data.intensity_meas.get();  // none in an experiment that waits for its data
        for (std::size_t i = 0; i < std::min(x.size(), counts.size()); ++i) {
            const double y = counts[i];
            if (!kept(y, !rows[i].unmeasured)) continue;
            points.first.push_back(x[i]);
            points.second.push_back(y);
        }
        return points;
    };
    if (!experiment.data) return false;
    const Points loaded = points_of(*experiment.data, gsas);  // a series on banks reads the copies of GSAS files
    const auto per_ms = [&loaded](const Points& held) {
        if (held.first.size() < 2 || loaded.first.size() < 2) return false;
        const double low = std::max(held.first.front(), loaded.first.front());
        const double high = std::min(held.first.back(), loaded.first.back());
        const auto area = [low, high](const Points& points) {
            const auto& [x, y] = points;
            double sum = 0.;
            for (std::size_t i = 1; i < x.size(); ++i) {
                if (x[i - 1] >= low && x[i] <= high) sum += .5 * (y[i] + y[i - 1]) * (x[i] - x[i - 1]);
            }
            return sum;
        };
        const double before_area = area(held), after_area = area(loaded);
        return before_area > 0. && after_area > 0. && std::abs(std::log10(before_area / after_area / fullprof)) <= .5;
    };
    if (!std::ranges::all_of(readers, [&](Kept kept) { return per_ms(points_of(before, kept)); })) return false;
    const auto divide = [](Parameter& parameter) {
        parameter.value = parameter.value.get() / fullprof;
        if (const auto su = parameter.uncertainty.get(); su.is_known()) parameter.uncertainty = *su / fullprof;
    };
    for (const auto& link : experiment.linked_structures) divide(link->scale);
    for (const auto& point : experiment.background) divide(point->intensity);
    for (const auto& term : experiment.background_terms) divide(term->coef);
    return true;
}

std::vector<std::string> declare_series_of_joint_fits(Project& project, const std::string& template_experiment,
                                                      const std::string& data_dir,
                                                      const std::vector<SeriesGroup>& groups,
                                                      const std::string& set_id) {
    if (groups.empty()) {
        throw std::invalid_argument("a series of joint fits needs at least one group of files");
    }
    BraggPdExperiment* source = nullptr;
    for (const auto& experiment : project.experiments) {
        if (datablock_key(experiment->name, "experiment") == datablock_key(template_experiment, "experiment")) {
            source = experiment.get();
        }
    }
    if (source == nullptr) {
        throw std::invalid_argument("no experiment '" + template_experiment + "' to make the series from");
    }
    const auto name_of = [](const std::string& pattern) {
        std::string name = pattern.substr(0, pattern.rfind('.'));
        name.erase(std::remove(name.begin(), name.end(), '*'), name.end());
        while (!name.empty() && (name.front() == '_' || name.front() == '-')) {
            name.erase(name.begin());
        }
        while (!name.empty() && (name.back() == '_' || name.back() == '-')) {
            name.pop_back();
        }
        // A saved name holds letters, digits, '_' and '-' only, as a loaded data file's name is made.
        for (char& c : name) {
            const bool keep = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
            if (!keep) c = '_';
        }
        return persistable_name(name) ? name : std::string();
    };
    // Every experiment of a series reads one file pattern, so the template must be the project's
    // only experiment, and the set must be new; checked before anything changes.
    if (project.experiments.size() != 1) {
        throw std::invalid_argument("a series of joint fits is made from a project of one experiment; this one has " +
                                    std::to_string(project.experiments.size()));
    }
    for (const auto& set : project.experiment_sets) {
        if (set->id.value() == set_id) {
            throw std::invalid_argument("experiment set '" + set_id + "' already exists");
        }
    }
    for (const auto& member : project.experiment_set_members) {
        if (member->experiment_id.value() == source->name.value()) {
            throw std::invalid_argument("experiment '" + source->name.value() + "' is already in set '" +
                                        member->set_id.value() + "'");
        }
    }
    // Whatever fails below puts every collection and the declaration back as they were.
    const std::vector<ItemVec<BraggPdExperiment>::Ptr> experiments_before(project.experiments.begin(),
                                                                          project.experiments.end());
    const std::vector<ItemVec<SequentialFitExperiment>::Ptr> declared_before(
        project.sequential_fit.experiments.begin(), project.sequential_fit.experiments.end());
    const std::vector<ItemVec<ExperimentSet>::Ptr> sets_before(project.experiment_sets.begin(),
                                                               project.experiment_sets.end());
    const std::vector<ItemVec<ExperimentSetMember>::Ptr> members_before(project.experiment_set_members.begin(),
                                                                        project.experiment_set_members.end());
    const std::string data_dir_before = project.sequential_fit.data_dir;
    const std::string pattern_before = project.sequential_fit.file_pattern;
    const std::string template_file_before = project.sequential_fit.template_file;
    try {
        return declare_series_unchecked(project, *source, data_dir, groups, set_id, name_of);
    } catch (...) {
        project.experiments.assign(experiments_before);
        project.sequential_fit.experiments.assign(declared_before);
        project.experiment_sets.assign(sets_before);
        project.experiment_set_members.assign(members_before);
        project.sequential_fit.data_dir = data_dir_before;
        project.sequential_fit.file_pattern = pattern_before;
        project.sequential_fit.template_file = template_file_before;
        throw;
    }
}

}  // namespace edi
