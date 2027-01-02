// SPDX-License-Identifier: BSD-3-Clause
#include "fullprof_wavelength.hpp"

#include "fullprof_project_io.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cmath>
#include <filesystem>
#include <format>
#include <fstream>
#include <iomanip>
#include <limits>
#include <locale>
#include <map>
#include <numbers>
#include <numeric>
#include <optional>
#include <set>
#include <sstream>
#include <string_view>

#include "crysta/broadening_bases.hpp"
#include "crysta/magnetic.hpp"
#include "edi/ascii_text.hpp"
#include "edi/data_load.hpp"
#include "edi/display.hpp"
#include "edi/magnetic_cell.hpp"
#include "edi/categories.hpp"
#include "edi/edit.hpp"
#include "edi/fullprof_irf.hpp"
#include "edi/instrument_file.hpp"
#include "edi/parameter_walk.hpp"
#include "edi/project_import.hpp"
#include "edi/project_archive.hpp"
#include "edi/selectors.hpp"
#include "edi/structure_scene.hpp"
#include "edi/symmetry.hpp"
#include "fullprof_broadening.hpp"
#include "fullprof_data.hpp"
#include "gsas_records.hpp"
#include "identity_bridge.hpp"
#include "import_symmetry.hpp"

namespace edi::detail {
namespace {

namespace fs = std::filesystem;

// The import's notes about items it converts with a different calculation (ADR-0096, "Calculated differently"),
// set for one import_fullprof_project call.
thread_local const WarningSink* conversion_notes = nullptr;

void note(const std::string& message) {
    if (conversion_notes != nullptr && *conversion_notes) {
        (*conversion_notes)(message);
    }
}
// The text fields and the ILL layouts are shared with the measured-data route.
using fullprof_text::Data;
using fullprof_text::Grid;
using fullprof_text::Words;
using fullprof_text::data_line;
using fullprof_text::grid_from_line;
using fullprof_text::input;
using fullprof_text::integer;
using fullprof_text::number;
using fullprof_text::packed_columns;
using fullprof_text::trim;
using fullprof_text::uniform_grid;
using fullprof_text::words;

std::string lower(std::string text) {
    return ascii_lower(std::move(text));
}

std::string heading(const std::string& comment) {
    auto fields = words(lower(comment));
    if (!fields.empty() && fields.front() == "------->") {
        fields.erase(fields.begin());
    }
    if (!fields.empty() && fields.front() == "sig-2") {
        fields.front() = "sigma-2";
    }
    if (!fields.empty() && fields.front() == "gam-2") {
        fields.front() = "gamma-2";
    }
    std::string result;
    for (const auto& field : fields) {
        if (!result.empty()) {
            result += ' ';
        }
        result += field;
    }
    return result;
}

// A number of the control file. One taken over unchanged stays `given`; arithmetic gives a plain double, which is not.
struct Number {
    double value = 0.;
    bool given = false;
    Number() = default;
    explicit Number(double number, bool from_file = false) : value(number), given(from_file) {}
    Number& operator=(double number) { return *this = Number(number); }
    operator double() const { return value; }
};

// A parameter's value, with whether it still is the number it was given.
Number number_of(const Parameter& parameter) { return Number(parameter.value.get(), holds_given(parameter)); }

// a + b; beside a zero the other one stays the number it was.
Number added(Number a, Number b) { return b.value == 0. ? a : a.value == 0. ? b : Number(a.value + b.value); }
using Row = std::vector<Number>;

Row numbers(const Words& fields, const std::string& where) {
    Row result;
    result.reserve(fields.size());
    for (const auto& field : fields) result.emplace_back(number(field, where), true);
    return result;
}

struct Line {
    std::string text;
    std::string comment;
    std::string original_comment;
    std::size_t number{};
};

struct PCR {
    fs::path path;
    std::vector<Line> lines;
    bool refinement_enabled = false;

    explicit PCR(const std::string& source) : path(source) {
        auto file = input(path);
        std::size_t i = 0;
        for (std::string line; std::getline(file, line);) {
            add(line, ++i);
        }
        if (file.bad()) {
            fail("Could not finish reading the control file");
        }
    }

    // Lines found elsewhere in the file, each keeping its own line number for messages.
    PCR(fs::path source, const std::vector<std::pair<std::string, std::size_t>>& raw)
        : path(std::move(source)) {
        for (const auto& [line, i] : raw) {
            add(line, i);
        }
    }

    void add(const std::string& line, std::size_t i) {
        const auto bang = line.find('!');
        std::string comment =
            bang == line.npos ? "" : trim(std::string_view(line).substr(bang + 1));
        const auto end = std::min({bang, line.find('#'), line.find("<-")});
        auto text = trim(std::string_view(line).substr(0, end));
        if (!text.empty() || !comment.empty()) {
            lines.push_back({std::move(text), heading(comment), std::move(comment), i});
        }
    }

    [[noreturn]] void fail(const std::string& reason, std::size_t i = std::string::npos) const {
        throw IoError(path.string() + (i < lines.size() ? ":" + std::to_string(lines[i].number) : "") + ": " + reason);
    }

    std::size_t header(std::string_view prefix, std::size_t start, std::size_t end) const {
        for (std::size_t i = start; i < end; ++i) {
            if (lines[i].comment.starts_with(prefix)) {
                return i;
            }
        }
        return end;
    }

    std::size_t require(std::string_view prefix, std::size_t start, std::size_t end) const {
        const auto found = header(prefix, start, end);
        if (found == end) {
            fail("Missing FullProf " + std::string(prefix) + " block", start);
        }
        return found;
    }

    std::size_t next(std::size_t start, std::size_t end) const {
        while (start < end && lines[start].text.empty()) {
            ++start;
        }
        if (start == end) {
            fail("Incomplete FullProf block", start);
        }
        return start;
    }

    Row row(std::size_t i, std::size_t count) const {
        const auto fields = words(lines.at(i).text);
        if (fields.size() < count) {
            fail("Incomplete numeric row", i);
        }
        return numbers(fields, path.string() + ":" + std::to_string(lines[i].number));
    }

    Row after(std::size_t i, std::size_t end, std::size_t count) const { return row(next(i + 1, end), count); }

    void zero(const Row& row, std::size_t from, std::size_t to, const std::string& field) const {
        if (from > to || to > row.size()) {
            fail("Incomplete FullProf " + field + " row");
        }
        if (std::any_of(row.begin() + static_cast<std::ptrdiff_t>(from), row.begin() + static_cast<std::ptrdiff_t>(to),
                        [](double value) { return value != 0.; })) {
            fail("Unsupported FullProf " + field);
        }
    }
};

struct Coded {
    Number value;
    double code = 0.;
    double multiplier = 1.;
    double unit = 1.;  // of the parameter: its shift is the multiplier times this
    Coded() = default;
    Coded(Number number, double codeword = 0., double factor = 1.) : value(number), code(codeword), multiplier(factor) {}
    Coded(double number, double codeword = 0., double factor = 1.) : Coded(Number(number), codeword, factor) {}
};

// A phase's own width written as a sample term: `term` is that width, refined under its own codeword, less `shared`.
struct WidthBeside {
    Parameter* term = nullptr;
    Parameter* shared = nullptr;
    Coded width;
};

// A codeword is 10 × the number of its fitted parameter plus the shift it applies, with the sign of the shift.
double codeword_group(double code) { return std::floor(std::abs(code) / 10.); }
double codeword_direction(double code) { return std::copysign(std::abs(code) - 10. * codeword_group(code), code); }
// Whether two refined values vary on their own: a code without a number is a direction of its own.
bool independent_codewords(double a, double b) {
    return codeword_group(a) == 0. || codeword_group(a) != codeword_group(b);
}

struct SampleTerm : Coded {
    Parameter* shared = nullptr;  // the refined width the term is a difference from, if it is one
};

struct Refinement {
    std::map<Parameter*, Coded> codes;
    std::vector<WidthBeside> widths_beside;
    std::vector<std::pair<double, double>> transformed_independent_pairs;
    int converted_automatic_groups = 0;

    double shared_code(double code) {
        if (code == 0. || std::abs(code) >= 10.) {
            return code;
        }
        // One automatically assigned source direction can drive several native fields.
        const double group = 1.e10 + 10. * ++converted_automatic_groups;
        return std::copysign(group + std::abs(code), code);
    }

    void set(Parameter& parameter, Coded coded) {
        parameter.value = coded.value;
        if (coded.value.given) take_value(parameter, coded.value);
        else parameter.given.clear();
        if (coded.code != 0.) {
            codes.emplace(&parameter, coded);
        }
    }

    // A size or strain coefficient, `coded` in FullProf's scaled units (10^-3 1/Å, 10^-12 1/Å⁴).
    template <class Coefficient>
    void set_scaled(Coefficient& row, const std::string& category, Coded coded) {
        coded.value = detail::coefficient_unit_change(category, row.label.value())(coded.value);
        coded.unit = detail::coefficient_unit(category, row.label.value());
        set(row.value, coded);
    }

    void set(OptionalParameter& parameter, const Coded& coded) {
        set(parameter.value(), coded);
    }

    void set_sample(Parameter& parameter, const SampleTerm& term) {
        if (term.shared == nullptr) return set(parameter, static_cast<const Coded&>(term));
        parameter.value = term.value;
        widths_beside.push_back({&parameter, term.shared, term});
    }

    void set(OptionalParameter& parameter, const ParameterSpec& spec, const Coded& coded) {
        Parameter field;
        field.spec = &spec;
        parameter = field;
        set(parameter, coded);
    }

    void set(const std::vector<Parameter*>& targets, const Row& values, const Row& codewords) {
        for (std::size_t i = 0; i < targets.size(); ++i) {
            set(*targets[i], {values[i], codewords[i]});
        }
    }
};

struct Pattern {
    std::shared_ptr<BraggPdExperiment> model = std::make_shared<BraggPdExperiment>();
    std::string file;
    int job = 0;
    int profile = 0;
    int background = 0;
    int exclusions = 0;
    int format = 0;
    int scattering_count = 0;
    int resolution_format = 0;
    // The resolution file (Res), one bank: its part is the instrument resolution (ADR-0129).
    std::optional<InstrumentFile> resolution;
    std::map<std::string, double> neutron_lengths;
    std::map<std::string, std::array<double, 2>> xray_dispersion;  // f' and f'' the PCR gives
    int absorption = 0;
    int orientation = 0;
    int polarization_model = 0;
    int point_step = 0;
    bool default_companion = false;
    bool enabled = true;
    double background_origin = 0.;
    Number asymmetry_limit{180.};
    double lo = 0.;
    double hi = 0.;
    double step = 0.;
    double scale_factor = 1.;
    std::vector<Row> instrument_profile_rows;
    Row tof_absorption;
    std::map<std::string, std::vector<Row>> cw_source_profiles;
    // The phase whose Y and LorSiz beside a quadratic size went into this pattern's TCH Y (quadratic_size).
    std::string instrument_y_phase;
    std::map<std::string, Coded> overall_displacements;
    std::vector<Coded> reflection_scales;
    std::vector<Coded> reflection_extinction;
    int reflection_extinction_model = 0;

    bool tof() const { return job < 0; }
    const InstrumentBank* resolution_bank() const { return resolution ? &resolution->banks.front() : nullptr; }
    bool resolution_supplies(const std::string& tag) const {
        const InstrumentBank* bank = resolution_bank();
        return bank != nullptr && bank->supplied && bank->supplied->contains(tag);
    }
    bool xray() const { return job == 0 || job == 2; }
    bool single_crystal() const { return model->reflections.has_value(); }
    bool simulation() const { return !single_crystal() && std::abs(job) > 1; }
};

fs::path sibling_input(const PCR& pcr, const fs::path& name) {
    return detail::sibling_file(pcr.path, name, [&] { pcr.fail("Multiple FullProf companions match " + name.string()); });
}

std::string companion_basename(const std::string& reference) {
    // Old FullProf files retain workstation paths. Resolve their basename
    // beside the control, as a portable project, without inspecting that path.
    return detail::referenced_basename(reference);
}

fs::path companion(const PCR& pcr, const Pattern& pattern) {
    const auto conventional = pcr.path.stem().string() + (pattern.single_crystal() ? ".int" : ".dat");
    if (pattern.default_companion) {
        if (const auto path = sibling_input(pcr, conventional); !path.empty()) {
            return path;
        }
    }
    if (!pattern.file.empty()) {
        const auto portable = companion_basename(pattern.file);
        const fs::path named(portable);
        if (portable.empty() || named == "." || named == ".." || portable.find(':') != std::string::npos) {
            pcr.fail("Companion data must be beside the PCR file: " + pattern.file);
        }
        if (pattern.single_crystal()) {
            const auto stem = named.has_extension() ? named.stem().string() : portable;
            const auto name = lower(named.extension().string()) == ".int" ? portable : stem + ".int";
            if (const auto path = sibling_input(pcr, name); !path.empty()) {
                return path;
            }
        } else if (named.has_extension()) {
            if (const auto path = sibling_input(pcr, named); !path.empty()) {
                return path;
            }
        } else {
            for (const auto* suffix : {".dat", ".uxd", ".acq"}) {
                if (const auto path = sibling_input(pcr, portable + suffix); !path.empty()) {
                    return path;
                }
            }
        }
        // A relative path, as FullProf's own examples give one (`..\Data-D1B\hog_14.dat`), is read from the
        // control's folder when the file is not beside it.
        if (!pattern.single_crystal() && named.has_extension()) {
            auto relative = pattern.file;
            std::replace(relative.begin(), relative.end(), '\\', '/');
            if (!relative.empty() && relative.front() != '/' && relative.find(':') == std::string::npos) {
                const auto path = pcr.path.parent_path() / fs::path(relative);
                std::error_code error;
                if (fs::is_regular_file(path, error)) {
                    return path;
                }
            }
        }
        pcr.fail("Missing FullProf companion " + named.string());
    }
    if (const auto path = sibling_input(pcr, conventional); !path.empty()) {
        return path;
    }
    if (!pattern.single_crystal()) {
        for (const auto* suffix : {".uxd", ".acq"}) {
            if (const auto path = sibling_input(pcr, pcr.path.stem().string() + suffix); !path.empty()) {
                return path;
            }
        }
    }
    if (pattern.default_companion) {
        // Legacy controls can be written before a companion filename is set.
        // A single file of the conventional type gives an unambiguous pairing.
        const auto folder = pcr.path.parent_path();
        const auto extension = pattern.single_crystal() ? ".int" : ".dat";
        fs::path candidate;
        for (const auto& row : fs::directory_iterator(folder.empty() ? fs::path(".") : folder)) {
            if (row.is_regular_file() && lower(row.path().extension().string()) == extension) {
                if (!candidate.empty()) {
                    pcr.fail("FullProf companion is ambiguous; expected " + conventional);
                }
                candidate = row.path();
            }
        }
        if (!candidate.empty()) {
            return candidate;
        }
    }
    pcr.fail("Missing FullProf companion " + conventional);
}

fs::path resolution_path(const PCR& pcr, std::size_t declaration) {
    auto name = pcr.lines[declaration].text;
    if (name.size() >= 2 && (name.front() == '\'' || name.front() == '"') && name.back() == name.front()) {
        name = name.substr(1, name.size() - 2);
    }
    const auto portable = companion_basename(name);
    const fs::path relative(portable);
    if (relative.empty() || relative == "." || relative == ".." || portable.find(':') != std::string::npos) {
        pcr.fail("FullProf resolution file must be beside the PCR file: " + name, declaration);
    }
    if (const auto found = sibling_input(pcr, relative); !found.empty()) {
        return found;
    }
    pcr.fail("Missing FullProf resolution companion " + portable, declaration);
}

Data stepped_data(const fs::path& path) {
    auto file = input(path);
    std::string line;
    std::optional<Grid> grid;
    for (int i = 0; i <= 7 && std::getline(file, line); ++i) {
        const auto fields = words(line);
        if (fields.size() >= 3 && fields[0].find_first_of("0123456789+-.") == 0) {
            grid = grid_from_line(line, path.string());
            break;
        }
    }
    if (!grid) {
        throw IoError(path.string() + ": expected the FullProf start, step and end header");
    }
    Data result;
    for (std::string field; result.x.size() < grid->count && file >> field;) {
        const double y = number(field, path.string());
        result.push(grid->first + static_cast<double>(result.x.size()) * grid->step, y, std::sqrt(std::max(1., y)));
    }
    if (result.x.size() != grid->count) {
        throw IoError(path.string() + ": intensity count disagrees with the FullProf data header");
    }
    return result;
}

Data dmc_data(const fs::path& path) {
    auto file = input(path);
    data_line(file, path.string());
    data_line(file, path.string());
    const auto grid = grid_from_line(data_line(file, path.string()), path.string());
    const auto y = packed_columns(file, path.string(), grid.count, 8);
    const auto sigma = packed_columns(file, path.string(), grid.count, 8);
    Data result;
    result.supplied = true;
    for (std::size_t i = 0; i < grid.count; ++i) {
        result.push(grid.first + static_cast<double>(i) * grid.step, y[i], std::abs(sigma[i]));
    }
    return result;
}

Data gsas_data(const fs::path& path, bool isis) {
    auto file = input(path, std::ios::binary);  // a Ctrl-Z in the title would end a text file on Windows
    const GsasFileRecords records = gsas_records(file, path.string());
    const auto header = records.banks.size() == 1 ? words(records.banks.front().record) : Words{};
    // FullProf takes comments before an ISIS bank, and the bank straight after the title in the other form.
    const bool bank_expected = std::all_of(records.preamble.begin(), records.preamble.end(), [isis](const std::string& line) {
        const auto text = trim(line);
        return isis && (text.empty() || text.starts_with('#'));
    });
    if (!bank_expected || header.size() < 9 || header[0] != "BANK" ||
        (isis ? (header[4] != "RALF" || header.back() != "FXYE")
              : ((header[4] != "CONST" && header[4] != "RALF") || header.back() != "ALT"))) {
        throw IoError(path.string() + (isis ? ": expected a single ISIS GSAS RALF/FXYE bank"
                                            : ": expected a single GSAS CONST/ALT or RALF/ALT bank"));
    }
    const GsasBankRecords& bank = records.banks.front();
    const auto count = bank.channels;
    const bool ralf = header[4] == "RALF";
    GsasColumns raw;
    if (ralf) {
        raw = isis ? gsas_free_columns(bank, true, path.string()) : gsas_alt_columns(bank, path.string());
    } else {
        // FullProf reads this form as a run of numbers, not in GSAS's columns.
        Row run;
        for (const auto& line : bank.lines) {
            for (const auto value : numbers(words(line), path.string())) {
                run.push_back(value);
            }
        }
        if (run.size() % 3 != 0) throw IoError(path.string() + ": incomplete GSAS X Y sigma row");
        for (std::size_t i = 0; i < run.size(); i += 3) {
            raw.x.push_back(run[i]);
            raw.y.push_back(run[i + 1]);
            raw.sigma.push_back(run[i + 2]);
        }
    }
    if (count < (ralf ? 2U : 1U) || raw.x.size() != count || !records.trailing.empty()) {
        throw IoError(path.string() + ": truncated or additional GSAS bank data");
    }
    Data result;
    result.supplied = true;
    const auto points = raw.x.size() - (ralf ? 1U : 0U);
    for (std::size_t i = 0; i < points; ++i) {
        // Both RALF forms use the forward bin width and omit the final edge.
        // FullProf normalizes ISIS FXYE counts per millisecond, while ALT
        // stores edges in 1/32 microsecond units and counts per 0.1 microsecond.
        double factor = 1.;
        if (ralf) {
            if (isis) {
                const float width = static_cast<float>(raw.x[i + 1]) - static_cast<float>(raw.x[i]);
                factor = 1000. / static_cast<double>(width);
            } else {
                factor = 3.2 / (raw.x[i + 1] - raw.x[i]);
            }
        }
        if (!std::isfinite(factor) || factor <= 0.) {
            throw IoError(path.string() + ": invalid GSAS RALF bin width");
        }
        result.push(isis ? raw.x[i] : raw.x[i] / 32., raw.y[i] * factor, raw.sigma[i] * factor);
    }
    return result;
}

void drop_last(Data& data, std::size_t count) {
    const auto kept = data.x.size() - std::min(count, data.x.size());
    data.x.resize(kept);
    data.y.resize(kept);
    data.sigma.resize(kept);
}
Data xy_data(const fs::path& path) {
    auto file = input(path);
    Data result;
    double x_factor = 1.;
    double y_factor = 1.;
    bool xy_header = false;
    bool boundary = false;  // Earlier EDI exports close the file with a record that is no observation.
    int heading = 6;        // FullProf reads no point from the first six lines, whatever they hold (fp2k 8.50).
    for (std::string line; std::getline(file, line); --heading) {
        boundary = boundary || line.starts_with("! Final record is an unmeasured grid boundary");
        const auto fields = words(std::string_view(line).substr(0, line.find_first_of("!#")));
        if (fields.empty()) {
            continue;
        }
        if (result.x.empty()) {
            if (lower(fields.front()) == "xydata") {
                xy_header = true;
                continue;
            }
            if (xy_header && lower(fields.front()) == "inter") {
                const auto controls = numbers(Words(fields.begin() + 1, fields.end()), path.string());
                if (controls.size() != 4 || controls[0] <= 0. || controls[1] <= 0. ||
                    (controls[2] != 0. && controls[2] != 2.)) {
                    throw IoError(path.string() + ": unsupported FullProf XYDATA INTER control");
                }
                x_factor = controls[0];
                y_factor = controls[1];
                continue;
            }
            if (heading > 0 || fields.front().find_first_of("0123456789+-.") != 0) {
                continue;
            }
        }
        if (fields.size() != 2 && fields.size() != 3) {
            throw IoError(path.string() + ": expected FullProf X Y [sigma] rows");
        }
        const auto row = numbers(fields, path.string());
        const double y = row[1] * y_factor;
        const double sigma = row.size() == 3 ? row[2] * y_factor : std::sqrt(std::max(1., y));
        result.push(row[0] * x_factor, y, sigma);
    }
    if (file.bad()) {
        throw IoError(path.string() + ": incomplete FullProf XY data read");
    }
    // The record is 0 with an uncertainty of 1, one step after the last point; it may have been taken out by hand.
    if (const auto n = result.x.size(); boundary && n > 2 && result.y[n - 1] == 0. && result.sigma[n - 1] == 1.) {
        const double step = result.x[n - 2] - result.x[n - 3];
        if (std::abs(result.x[n - 1] - result.x[n - 2] - step) < 1.e-3 * step) {
            drop_last(result, 1);
        }
    }
    result.supplied = true;  // one made from the counts is at least 1, so a zero is the file's own
    return result;
}

PlainDataLoad fullprof_reflections(const BraggPdExperiment& experiment, const fs::path& path,
                                    bool classical, bool independent_twin_layout) {
    auto source = input(path);
    std::string text;
    bool changed = false;
    std::size_t row = 0;
    std::size_t replaced = 0;
    for (std::string line; std::getline(source, line);) {
        if (++row > 3) {
            if (trim(line).starts_with('!')) {
                changed = true;
                continue;  // FullProf permits comment-only lines between reflections.
            }
            const auto annotation = line.find("<- Dubious reflection");
            if (annotation != std::string::npos) {
                line.resize(annotation);
                changed = true;
            }
            const auto fields = words(line);
            if (classical && fields.size() >= 5 && !fields[0].starts_with('#')) {
                if (independent_twin_layout &&
                    (number(fields[3], path.string()) < 0. ||
                     (fields.size() > 5 && number(fields[5], path.string()) != 1.))) {
                    throw IoError(path.string() +
                                  ": FullProf overlapped or multi-domain twin reflections require a twin observation model");
                }
                if (number(fields[4], path.string()) <= 0.) {
                    // Classical FullProf substitutes sigma=2 before using the measurement.
                    line.clear();
                    for (std::size_t i = 0; i < fields.size(); ++i) {
                        if (i != 0) {
                            line += ' ';
                        }
                        line += i == 4 ? "2" : fields[i];
                    }
                    changed = true;
                    ++replaced;
                }
            }
        }
        text += line + '\n';
    }
    if (source.bad()) {
        throw IoError(path.string() + ": incomplete FullProf reflection data read");
    }
    if (replaced > 0) {
        note("FullProf reads an uncertainty of zero or below as 2, and so does the import, for " +
             std::to_string(replaced) + (replaced == 1 ? " reflection of " : " reflections of ") +
             path.filename().string());
    }
    if (!changed) {
        return experiment_with_plain_data(experiment, path.string(), false);
    }
    // Normalize source-reader rules in a private copy. The ordinary INT reader
    // still validates the observations and owns the native data representation.
    struct Capture {
        std::string directory = fresh_archive_directory("fullprof-int");
        ~Capture() { remove_archive_directory(directory); }
    } capture;
    const auto copy = fs::path(capture.directory) / path.filename();
    try {
        std::ofstream normalized(copy, std::ios::binary);  // the text as read, line endings included
        normalized.exceptions(std::ios::badbit | std::ios::failbit);
        normalized << text;
        normalized.close();
        return experiment_with_plain_data(experiment, copy.string(), path.string(), false);
    } catch (const std::ios_base::failure&) {
        throw IoError(path.string() + ": unable to normalize FullProf reflection measurements");
    } catch (const IoError& issue) {
        std::string diagnostic = issue.what();
        if (const auto marker = diagnostic.find(copy.string()); marker != std::string::npos) {
            diagnostic.replace(marker, copy.string().size(), path.string());
        }
        throw IoError(diagnostic);
    }
}

void reflection_data(const PCR& pcr, Pattern& pattern, Refinement& refine, Project& project) {
    const auto path = companion(pcr, pattern);
    auto file = input(path);
    std::string header;
    if (!std::getline(file, header) || !std::getline(file, header) || !std::getline(file, header)) {
        pcr.fail("Incomplete FullProf reflection data header in " + path.filename().string());
    }
    const auto controls = words(header);
    const auto geometry = controls.size() >= 3 ? number(controls[2], path.string()) : 0.;
    if (geometry == 2.) {
        pcr.fail("FullProf clustered powder reflections need a powder integrated-intensity model");
    }
    if (controls.empty() || (!pattern.tof() && controls.size() < 3) ||
        (geometry != 0. && (geometry != 1. || pattern.tof()))) {
        pcr.fail("Unsupported FullProf reflection geometry (Ipow) in " + path.filename().string());
    }
    const auto intensity_type = controls.size() > 1 ? number(controls[1], path.string()) : 0.;
    if (intensity_type != 0. && (intensity_type != 1. || pattern.tof())) {
        pcr.fail("Unsupported FullProf reflection intensity selector in " + path.filename().string());
    }
    auto loaded = fullprof_reflections(*pattern.model, path, !pattern.tof(), geometry == 1.);
    if (loaded.experiment.calculation_only || loaded.dataset_codes.size() != loaded.more.size() + 1) {
        pcr.fail("FullProf reflection datasets require observed data and one scale per dataset");
    }
    const auto add_dataset = [&](const std::shared_ptr<BraggPdExperiment>& exp, BraggPdExperiment& data,
                                 std::int32_t code) {
        if (code < 1 || static_cast<std::size_t>(code) > pattern.reflection_scales.size()) {
            pcr.fail("FullProf INT dataset code has no matching scale: " + std::to_string(code));
        }
        if (intensity_type == 1.) {
            auto& rows = data.reflections.value();
            auto f_squared = rows.intensity_meas.get();
            auto sigma = rows.intensity_meas_su.get();
            for (std::size_t i = 0; i < f_squared.size(); ++i) {
                const auto amplitude = f_squared[i];
                if (amplitude <= 0.) {
                    pcr.fail("Nonpositive FullProf F amplitude needs reflection exclusion");
                }
                f_squared[i] = amplitude * amplitude;
                sigma[i] *= 2. * amplitude;
            }
            rows.intensity_meas = std::move(f_squared);
            rows.intensity_meas_su = std::move(sigma);
        }
        exp->reflections = std::move(data.reflections);
        exp->name = data.name.value();
        exp->data_file = loaded.file_name;
        exp->calculation_only = false;
        if (!pattern.tof()) {
            const auto& wavelength = data.instrument.setup_wavelength;
            if (!wavelength || !std::isfinite(wavelength->value.get()) || wavelength->value <= 0.) {
                pcr.fail("Missing positive wavelength in FullProf reflection data " + path.filename().string());
            }
            exp->instrument.setup_wavelength->value = wavelength->value.get();
            exp->instrument.setup_wavelength->placeholder = false;
        }
        auto link = exp->linked_structures[0];
        refine.set(link->scale, pattern.reflection_scales[static_cast<std::size_t>(code - 1)]);
        if (pattern.reflection_extinction_model == 1) {
            select_extinction(*exp, "larson-isotropic");
            refine.set(exp->extinction.coefficient, pattern.reflection_extinction.front());
        } else if (pattern.reflection_extinction_model == 4) {
            select_extinction(*exp, "larson-anisotropic");
            auto& extinction = exp->extinction;
            const std::array<OptionalParameter*, 6> fields{
                &extinction.coefficient_11, &extinction.coefficient_22, &extinction.coefficient_33,
                &extinction.coefficient_12, &extinction.coefficient_13, &extinction.coefficient_23};
            for (std::size_t i = 0; i < fields.size(); ++i) {
                refine.set(*fields[i], pattern.reflection_extinction[i]);
            }
        }
        project.experiments.push_back(exp);
    };
    add_dataset(pattern.model, loaded.experiment, loaded.dataset_codes.front());
    for (std::size_t i = 0; i < loaded.more.size(); ++i) {
        auto model = std::make_shared<BraggPdExperiment>(*pattern.model);
        add_dataset(model, loaded.more[i], loaded.dataset_codes[i + 1]);
    }
    if (pattern.model->reflns_threshold_sigma) {
        project.refine_ls_threshold_sigma = pattern.model->reflns_threshold_sigma;
    }
    if (!loaded.more.empty()) {
        project.fitting_mode = "joint";
    }
}

void powder_data(const PCR& pcr, Pattern& pattern) {
    const auto path = companion(pcr, pattern);
    Data source;
    switch (pattern.format) {
        case 0: source = stepped_data(path); break;
        case 1: source = fullprof_text::weighted_counts(path, path.string(), false); break;
        case 3: source = fullprof_text::weighted_counts(path, path.string(), true); break;
        case 5:
            source = fullprof_text::two_axis_data(path, path.string());
            // FullProf fits an intensity at or below zero as 0.0001 (fp2k 8.40).
            if (source.supplied)
                for (double& y : source.y) y = std::max(y, 0.0001);
            break;
        case 6:
            source = fullprof_text::ial_data(path, path.string());
            // FullProf fits all but the last line of ten counts (manual, Ins=6; the same in fp2k 8.50).
            drop_last(source, source.x.empty() ? 0 : (source.x.size() - 1) % 10 + 1);
            break;
        case 8: source = dmc_data(path); break;
        case 10: source = xy_data(path); break;
        case 12: source = gsas_data(path, false); break;
        case 14: source = gsas_data(path, true); break;
        default: pcr.fail("Unsupported FullProf data format Ins=" + std::to_string(pattern.format));
    }
    if (source.x.empty()) {
        pcr.fail("No observations in " + path.filename().string());
    }
    // A measured pattern is fitted over its whole file; Thmin and Thmax serve calculated ones only (fp2k 8.50, every
    // format). The interval of a Chebyshev background is the file's too.
    const auto first_x = source.x.front();
    const auto last_x = source.x.back();
    // FullProf saves the file's range with four decimals; a PCR that names that range names no other.
    const auto same = [](double named) { return std::max(fullprof_range_tolerance(named), 0.51e-4); };
    if (first_x < pattern.lo - same(pattern.lo) || last_x > pattern.hi + same(pattern.hi)) {
        const char* axis = pattern.tof() ? "data.time_of_flight" : "data.two_theta";
        note(std::format("FullProf fits every point of {}, {} to {}, whatever range the PCR names, and so does "
                         "the import; use an excluded region to leave points out",
                         path.filename().string(), display_text(axis, first_x), display_text(axis, last_x)));
    }
    pattern.lo = first_x;
    pattern.hi = last_x;
    if (pattern.model->background_x_min) {
        pattern.model->background_x_min = first_x;
        pattern.model->background_x_max = last_x;
    }
    Data data;
    // The coordinates of the points Ste leaves, for the edges of the exclusions.
    std::vector<double> channels;
    const auto excluded = excluded_region_ranges(pattern.model->excluded_regions);
    // Ste > 1 fits every Ste-th point of the file, counted from its first (fp2k 8.50).
    const auto every = static_cast<std::size_t>(std::max(pattern.point_step, 1));
    if (every > 1) {
        note("FullProf reads one point in " + std::to_string(every) + " of " + path.filename().string() +
             " (Ste), and so does the import");
    }
    for (std::size_t i = 0; i < source.x.size() / every * every; i += every) {
        const auto x = source.x[i];
        channels.push_back(x);
        // A zero uncertainty the file gives says that the point was not measured, and the point is kept. One made from a
        // zero count says nothing: FullProf reads such a point only where an exclusion leaves it out.
        const bool no_uncertainty = !source.supplied && source.sigma[i] == 0.;
        if (no_uncertainty && in_excluded_ranges(excluded, x)) {
            continue;
        }
        if ((!data.x.empty() && data.x.back() >= x) || !std::isfinite(x) || !std::isfinite(source.y[i]) ||
            !std::isfinite(source.sigma[i]) || source.sigma[i] < 0. || no_uncertainty) {
            pcr.fail("Invalid FullProf data row in " + path.filename().string());
        }
        data.push(x, source.y[i], source.sigma[i]);
    }
    if (std::ranges::none_of(data.sigma, [](double sigma) { return sigma > 0.; })) {
        pcr.fail("No observations in the FullProf calculation range: " + path.filename().string());
    }
    std::sort(channels.begin(), channels.end());
    auto& exp = *pattern.model;
    // FullProf can exclude a channel even when a narrow interval lies entirely between its
    // recorded coordinate and the edge of its bin. Carry that observation mask into EDI.
    for (const auto& region : exp.excluded_regions) {
        const auto first = region->first.get();
        const auto second = region->second.get();
        if (first == second) {
            // One point: the channel nearest to it, which the file's rounding can miss.
            const auto next = std::lower_bound(channels.begin(), channels.end(), first);
            const auto nearest = next == channels.end()     ? std::prev(next)
                                 : next == channels.begin() ? next
                                 : first - *std::prev(next) < *next - first ? std::prev(next)
                                                                             : next;
            region->first = *nearest;
            region->second = *nearest;
            continue;
        }
        if (pattern.format == 10 || (pattern.format == 3 && !pattern.tof())) {
            const auto bound = [&](double edge) {
                // D20 uses a rounded channel index from the regular grid.
                // XYDATA locates the first coordinate at or after the edge
                // and uses the preceding channel on each side of the mask
                // (measured with fp2k for time of flight too).
                const auto after = std::lower_bound(channels.begin(), channels.end(), static_cast<float>(edge),
                    [](double x, float limit) { return static_cast<float>(x) < limit; });
                if (after == channels.begin()) {
                    // No channel precedes the edge, so the mask holds none on this side; D1B's
                    // exclusion up to its first point at 10 degrees keeps that point.
                    return std::min(edge, std::nextafter(channels.front(), -std::numeric_limits<double>::infinity()));
                }
                if (after == channels.end()) {
                    return edge;
                }
                const auto before = *std::prev(after);
                return pattern.format == 3 && edge >= std::midpoint(before, *after) ? *after : before;
            };
            region->first = bound(first);
            region->second = bound(second);
            continue;
        }
        const auto after = std::lower_bound(channels.begin(), channels.end(), first);
        if (after == channels.begin() || after == channels.end() || *after <= second) {
            continue;
        }
        const auto before = *std::prev(after);
        const auto boundary = (before + *after) / 2.;
        if (second <= boundary) {
            region->first = before;
        } else if (first >= boundary) {
            region->second = *after;
        }
    }
    exp.data_file = path.filename().string();
    exp.data.emplace();
    (pattern.tof() ? exp.data->time_of_flight : exp.data->two_theta) = std::move(data.x);
    exp.data->intensity_meas = std::move(data.y);
    exp.data->intensity_meas_su = std::move(data.sigma);
    exp.calculation_only = false;
}

struct CodedRow {
    Row values, codes;
    Coded at(std::size_t i, double factor = 1.) const { return {factor == 1. ? values.at(i) : Number(values.at(i) * factor), codes.at(i), factor}; }
};

Coded rotated_code(const PCR& pcr, double value, const std::vector<double>& codes, const std::vector<double>& factors,
                   std::size_t line) {
    double direction = 0.;
    double code = 0.;
    for (std::size_t i = 0; i < factors.size(); ++i) {
        if (factors[i] == 0. || codes[i] == 0.) {
            continue;
        }
        if (code != 0. && independent_codewords(code, codes[i])) {
            pcr.fail("A FullProf symmetry image mixes independent refinement directions", line);
        }
        code = codes[i];
        const auto step = codeword_direction(code);
        if (step == 0.) {
            pcr.fail("A FullProf refinement codeword has a zero shift", line);
        }
        direction += factors[i] * step;
    }
    if (direction == 0.) {
        return {value, 0.};
    }
    return {value, code, direction / codeword_direction(code)};
}

// (plus, minus) turned by `angle`: plus' = c plus - s minus, minus' = s plus + c minus. Two independent directions
// still span the pair; one direction drives both.
std::array<Coded, 2> turned_pair(const PCR& pcr, Refinement& refine, Coded plus, Coded minus, double angle,
                                 std::size_t line) {
    const double c = std::cos(angle), s = std::sin(angle);
    const double plus_value = c * plus.value - s * minus.value;
    const double minus_value = s * plus.value + c * minus.value;
    if (plus.code != 0. && minus.code != 0. && independent_codewords(plus.code, minus.code)) {
        refine.transformed_independent_pairs.emplace_back(plus.code, minus.code);
        return {Coded{plus_value, plus.code, plus.multiplier}, Coded{minus_value, minus.code, minus.multiplier}};
    }
    if (plus.code == 0.) minus.code = refine.shared_code(minus.code);
    if (minus.code == 0.) plus.code = refine.shared_code(plus.code);
    return {rotated_code(pcr, plus_value, {plus.code, minus.code}, {c * plus.multiplier, -s * minus.multiplier}, line),
            rotated_code(pcr, minus_value, {plus.code, minus.code}, {s * plus.multiplier, c * minus.multiplier}, line)};
}

std::array<Coded, 2> profile_pair(const PCR& pcr, Refinement& refine, Coded a, Coded b,
                                  double first, double coupled, double second) {
    if (a.code == 0.) {
        b.code = refine.shared_code(b.code);
    }
    Coded out_a{first * a.value + coupled * b.value, 0.};
    Coded out_b{second == 1. ? b.value : Number(second * b.value), b.code, second * b.multiplier};
    if (a.code != 0. && b.code != 0. && independent_codewords(a.code, b.code)) {
        // Two independent directions span the two output parameters. Their
        // interchange is valid only when neither group also moves another field.
        refine.transformed_independent_pairs.emplace_back(a.code, b.code);
        out_a.code = a.code;
        out_a.multiplier = first * a.multiplier;
    } else {
        out_a = rotated_code(pcr, out_a.value, {a.code, b.code},
                             {first * a.multiplier, coupled * b.multiplier}, pcr.lines.size());
    }
    return {out_a, out_b};
}

CodedRow pair_after(const PCR& pcr, std::size_t header, std::size_t end, std::size_t count,
                    std::size_t minimum_codes = 0) {
    const auto first = pcr.next(header + 1, end);
    auto codewords = pcr.after(first, end, minimum_codes == 0 ? count : minimum_codes);
    if (codewords.size() < count) {
        codewords.resize(count);
    }
    if (!pcr.refinement_enabled) {
        std::fill(codewords.begin(), codewords.end(), 0.);
    }
    return {pcr.row(first, count), std::move(codewords)};
}

std::vector<std::size_t> headers(const PCR& pcr, std::string_view prefix, std::size_t start, std::size_t end) {
    std::vector<std::size_t> result;
    for (auto i = pcr.header(prefix, start, end); i < end; i = pcr.header(prefix, i + 1, end)) {
        result.push_back(i);
    }
    return result;
}

std::string number_text(double value) { return detail::relation_number(value); }

struct CodedMember {
    ParameterEntry entry;
    double direction = 0.;
    double unit = 1.;
    // The shift of the parameter itself.
    double moves() const { return direction * unit; }
};
using CodedGroups = std::map<int, std::vector<CodedMember>>;

std::pair<int, double> codeword_shift(const PCR& pcr, const Coded& coded) {
    const int group = integer(codeword_group(coded.code), pcr.path.string());
    const double direction = codeword_direction(coded.code) * coded.multiplier;
    if (direction == 0.) pcr.fail("Invalid FullProf refinement codeword " + number_text(coded.code));
    return {group, direction};
}

// A phase's own refined width kept as a sample term beside the shared width. The term varies by itself when nothing
// else has the width's codeword; otherwise it is the difference of the two widths, each following its own codeword.
void relate_widths_beside(const PCR& pcr, Project& project, const Refinement& refinement, const CodedGroups& groups,
                          const std::function<void(const std::string& path)>& refuse) {
    std::set<int> alone;
    int count = 0;
    for (const auto& width : refinement.widths_beside) {
        const auto [group, direction] = codeword_shift(pcr, width.width);
        const auto members = groups.find(group);
        width.term->uncertainty = crysta::Uncertainty::none();
        if (group == 0 || members == groups.end() || members->second.empty()) {
            if (group != 0 && !alone.insert(group).second) {
                pcr.fail("FullProf phases share a refined peak width that the first phase of the pattern does not have");
            }
            width.term->free = true;
            continue;
        }
        // The first parameter of a codeword moves the others, as in the shared groups.
        const auto& own = members->second.front();
        const auto [shared_group, shared_direction] = codeword_shift(pcr, refinement.codes.at(width.shared));
        CodedMember leader;
        leader.entry.parameter = width.shared;
        leader.direction = shared_direction;  // a width, whose unit is 1
        if (shared_group != 0) leader = groups.at(shared_group).front();
        const std::string id = "fpw" + std::to_string(++count);
        const std::string path = "the peak width of a phase";
        detail::add_followed_shifts(project, width.term, id + "_0", path,
                                    {{own.entry.parameter, direction / own.moves(), id + "_1", path},
                                     {leader.entry.parameter, -shared_direction / leader.moves(), id + "_2", path}},
                                    refuse);
    }
}

void refinement_flags(const PCR& pcr, Project& project, const Refinement& refinement, bool active) {
    if (!active) {
        return;
    }
    CodedGroups groups;
    for (const auto& entry : parameter_entries(project)) {
        const auto it = refinement.codes.find(entry.parameter);
        if (it == refinement.codes.end() || !entry.refinable ||
            entry.parameter->dependence != Dependence::Independent) {
            continue;
        }
        const auto [group, direction] = codeword_shift(pcr, it->second);
        entry.parameter->free = true;
        entry.parameter->uncertainty = crysta::Uncertainty::none();
        if (group != 0) {
            groups[group].push_back({entry, direction, it->second.unit});
        }
    }
    for (const auto& [a, b] : refinement.transformed_independent_pairs) {
        const auto group_a = integer(codeword_group(a), pcr.path.string());
        const auto group_b = integer(codeword_group(b), pcr.path.string());
        if ((group_a != 0 && groups[group_a].size() != 1) || (group_b != 0 && groups[group_b].size() != 1)) {
            pcr.fail("Shared FullProf codewords combine two profile terms in one EDI parameter");
        }
    }
    std::vector<detail::SharedShiftGroup> shared;
    for (const auto& [code, members] : groups) {
        if (members.size() == 1) {
            continue;
        }
        detail::SharedShiftGroup group{"fp" + std::to_string(code), {}};
        // Coefficients of one unit keep FullProf's own shifts, so that 2 stays 2 in the constraint.
        const bool one_unit = std::ranges::all_of(
            members, [&](const CodedMember& member) { return member.unit == members.front().unit; });
        for (const auto& member : members) {
            group.members.push_back(
                {member.entry.parameter, one_unit ? member.direction : member.moves(), member.entry.path});
        }
        shared.push_back(std::move(group));
    }
    const auto refuse = [&](const std::string& path) {
        pcr.fail("Cannot name a FullProf refinement relation member: " + path);
    };
    detail::add_shared_shift_relations(project, shared, refuse);
    relate_widths_beside(pcr, project, refinement, groups, refuse);
    if (!project.constraints.empty() && !apply_relations(project)) {
        pcr.fail("The FullProf refinement relations could not be represented in EDI: " + relation_problem(project));
    }
    refresh_relations(project);
}

void read_background(const PCR& pcr, Pattern& pattern, Refinement& refine,
                     std::size_t points, std::size_t coeffs, std::size_t end) {
    auto& exp = *pattern.model;
    if (pattern.background >= 2) {
        if (points == end) {
            pcr.fail("Missing interpolated background points");
        }
        struct Knot {
            double position = 0.;
            Coded intensity{};
            bool used = false;
        };
        std::vector<Knot> knots;
        std::set<double> positions;
        auto pos = points;
        for (int i = 0; i < pattern.background; ++i) {
            pos = pcr.next(pos + 1, end);
            const auto values = pcr.row(pos, 3);
            if (!positions.insert(values[0]).second) {
                pcr.fail("FullProf background positions must be distinct", points);
            }
            knots.push_back({values[0], {values[1], pcr.refinement_enabled ? values[2] : 0.}});
        }
        if (knots.back().position != *positions.rbegin()) {
            pcr.fail("A decreasing terminal FullProf background needs manual conversion", points);
        }
        const auto add = [&](double x, const Coded& intensity) {
            auto point = std::make_shared<LineSegment>();
            point->position = x;
            exp.background.push_back(point);
            refine.set(point->intensity, intensity);
        };
        double covered = knots.front().position;
        knots.front().used = true;
        add(covered, knots.front().intensity);
        for (std::size_t i = 1; i < knots.size(); ++i) {
            auto& end_knot = knots[i];
            if (end_knot.position <= covered) {
                continue;
            }
            auto& previous = knots[i - 1];
            if (previous.position < covered) {
                // FullProf walks the source order. A backward segment adds no
                // coverage, and the next rising segment can jump at the boundary.
                const auto restart = static_cast<double>(std::nextafter(static_cast<float>(covered),
                                                        std::numeric_limits<float>::infinity()));
                if (restart >= end_knot.position) {
                    pcr.fail("FullProf background break is closer than the coordinate precision", points);
                }
                const auto fraction = (restart - previous.position) / (end_knot.position - previous.position);
                const auto mapped = profile_pair(pcr, refine, previous.intensity, end_knot.intensity,
                                                 1. - fraction, fraction, 1.);
                add(restart, mapped[0]);
                end_knot.intensity = mapped[1];
                previous.used = true;
            }
            covered = end_knot.position;
            end_knot.used = true;
            add(covered, end_knot.intensity);
        }
        if (std::any_of(knots.begin(), knots.end(), [](const auto& knot) {
                return !knot.used && knot.intensity.code != 0.;
            })) {
            pcr.fail("An active FullProf background point is hidden by an earlier segment", points);
        }
        return;
    }
    if (pattern.background != 0 && pattern.background != -3 && pattern.background != -5) {
        pcr.fail("Unsupported FullProf background Nba=" + std::to_string(pattern.background));
    }
    if (coeffs == end) {
        pcr.fail("Missing FullProf background coefficients");
    }
    const bool chebyshev = pattern.background == -5;
    exp.background_type = chebyshev ? "chebyshev" : "polynomial";
    if (chebyshev) {
        exp.background_x_min = pattern.lo;
        exp.background_x_max = pattern.hi;
    } else {
        exp.background_origin = pattern.background_origin;
    }
    auto pos = coeffs;
    const int groups = chebyshev ? 4 : pattern.background == -3 ? 2 : 1;
    for (int group = 0; group < groups; ++group) {
        pos = pcr.next(pos + 1, end);
        const auto values = pcr.row(pos, 6);
        pos = pcr.next(pos + 1, end);
        const auto codes = pcr.row(pos, 6);
        for (int i = 0; i < 6; ++i) {
            const auto k = static_cast<std::size_t>(i);
            auto term = std::make_shared<PolynomialTerm>();
            term->order = group * 6 + i;
            exp.background_terms.push_back(term);
            refine.set(term->coef, {values[k], codes[k]});
        }
    }
}

// Engages a correction family whole, as the `.edi` reader does, then sets one of its items: the pcr's own instrument
// term beside a resolution file (ADR-0129). A zero, fixed term adds nothing and engages nothing.
void correct(ExperimentBase& experiment, Refinement& refine, OptionalParameter& field, const Coded& coded) {
    if (coded.value == 0. && coded.code == 0.) return;
    const auto engage = [](auto& owner, const auto& slots, const OptionalParameter& wanted) {
        std::optional<detail::ResolutionFamily> family;
        for (const auto& slot : slots) {
            if (&(owner.*slot.field) == &wanted) family = slot.family;
        }
        if (!family) return false;
        for (const auto& slot : slots) {
            if (slot.family != *family || owner.*slot.field) continue;
            Parameter zero;
            zero.spec = slot.spec;
            zero.value = 0.;
            owner.*slot.field = zero;
        }
        return true;
    };
    if (!engage(experiment.peak, detail::peak_resolution_slots(), field) &&
        !engage(experiment.instrument, detail::instrument_resolution_slots(), field)) {
        throw std::logic_error("not a correction item");
    }
    refine.set(field, coded);
}

// A five-term row with its codes, in either of FullProf's spellings: value-code pairs on one line, or the values on
// one line and the codes on the next.
CodedRow crossover_row(const PCR& pcr, std::size_t header, std::size_t end) {
    const auto first = pcr.next(header + 1, end);
    const auto fields = words(pcr.lines[first].text);
    if (fields.size() >= 10) {
        const Row row = pcr.row(first, 10);
        CodedRow out;
        for (std::size_t i = 0; i < 5; ++i) {
            out.values.push_back(row[2 * i]);
            out.codes.push_back(pcr.refinement_enabled ? row[2 * i + 1] : Number());
        }
        return out;
    }
    return pair_after(pcr, header, end, 5);
}

// Whether FullProf's geometry Ilo gives the intensities EDI calculates for this constant-wavelength pattern. fp2k 8.50:
// 0, 3 and -2 share the Lorentz factor and the cylinder absorption; 1 (flat detector) differs in its PSD angle and has
// no muR; 2 (transmission) differs in its monochromator and absorption terms; -1 has no Lorentz-polarization factor.
bool reads_geometry(const Pattern& pattern, double cthm, double mu_r, double psd) {
    switch (pattern.polarization_model) {
        case 0:
        case 3:
        case -2: return true;
        case 1: return mu_r == 0. && psd == 0.;
        case 2: return mu_r == 0. && (cthm == 0. || !pattern.xray());
        default: return false;
    }
}

void configure_pattern(const PCR& pcr, Pattern& pattern, Refinement& refine,
                       std::size_t setup, std::size_t range, std::size_t calibration, std::size_t end,
                       bool combined_range) {
    auto& exp = *pattern.model;
    auto& instrument = exp.instrument;
    exp.experiment_type.sample_form = pattern.single_crystal() ? SampleFormEnum::SINGLE_CRYSTAL : SampleFormEnum::POWDER;
    exp.experiment_type.beam_mode = pattern.tof() ? BeamModeEnum::TIME_OF_FLIGHT : BeamModeEnum::CONSTANT_WAVELENGTH;
    exp.experiment_type.radiation_probe = pattern.xray() ? RadiationProbeEnum::XRAY : RadiationProbeEnum::NEUTRON;
    exp.experiment_type.scattering_type = ScatteringTypeEnum::BRAGG;
    if (pattern.xray()) {
        exp.xray_form_factor = "it1992";
        exp.xray_dispersion = "sasaki1989";
    } else {
        exp.neutron_scattering_length = "sears1992";
    }
    if (pattern.single_crystal()) {
        if (!pattern.tof()) {
            refine.set(instrument.setup_wavelength, spec::instrument_wavelength, {0., 0.});
        }
        return;
    }
    const auto limits = pcr.after(range, end, combined_range ? 9 : 3);
    const std::size_t offset = combined_range ? 6 : 0;
    pattern.lo = limits[offset];
    pattern.step = limits[offset + 1];
    pattern.hi = limits[offset + 2];
    if (pattern.lo >= pattern.hi) {
        pcr.fail("Invalid FullProf calculation range", range);
    }
    // fp2k 8.50 weakens the lines below Sent0 for an X-ray pattern with Ilo 0, and for no other.
    if (pattern.xray() && pattern.polarization_model == 0 && limits.size() > offset + 4 && limits[offset + 4] != 0.) {
        pcr.fail("Unsupported FullProf correction for a beam wider than the sample (Sent0)", range);
    }
    auto values = pcr.after(setup, end, pattern.tof() ? 3 : 8);
    if (!pattern.tof()) {
        if (const char* problem = detail::fullprof_wavelength_problem(values[0], values[1], values[2])) {
            pcr.fail(std::string("FullProf PCR: ") + problem, setup);
        }
        if (!pattern.xray() && detail::fullprof_doublet(values[0], values[1], values[2])) {
            pcr.fail("EDI supports one constant wavelength for neutron patterns", setup);
        }
    }
    // The file's wavelengths and monochromator stand for the pcr's, as FullProf reads them.
    if (const InstrumentBank* file = pattern.resolution_bank(); file != nullptr && !pattern.tof()) {
        const InstrumentBase& source = file->experiment.instrument;
        if (pattern.resolution_supplies("_instrument.setup_wavelength")) {
            const Number first = number_of(*source.setup_wavelength);
            const bool doublet = pattern.resolution_supplies("_instrument.setup_wavelength_2");
            values[0] = first;
            values[1] = doublet ? number_of(*source.setup_wavelength_2) : first;
            values[2] = doublet ? number_of(*source.setup_wavelength_2_to_1_ratio) : Number();
        }
        if (pattern.resolution_supplies("_instrument.setup_monochromator_twotheta")) {
            const double c = std::cos(source.setup_monochromator_twotheta->value.get() * std::numbers::pi / 180.);
            values[5] = c * c;
        }
    }
    auto zero = pcr.after(calibration, end, pattern.tof() ? 7 : 9);
    if (!pcr.refinement_enabled) {
        // With no refined parameters the codes, every second number of this line, count for nothing.
        for (std::size_t i = 1; i < std::min<std::size_t>(zero.size(), 8); i += 2) zero[i] = 0.;
    }
    if (pattern.tof()) {
        pattern.background_origin = values[0];
        exp.peak.cutoff_fwhm = native_tof_cutoff_from_fullprof(values[1]);
        pattern.absorption = integer(values[2], pcr.path.string());
        if (zero.size() != 7 && zero.size() != 9) {
            pcr.fail("Unexpected FullProf TOF calibration columns", calibration);
        }
        const Coded reciprocal{zero.size() == 9 ? zero[6] : Number(), zero.size() == 9 ? zero[7] : Number()};
        if (pattern.profile == 10) {
            // FullProf's Npr 10 (TOF manual Panels 9-10): Zero and Dtt1 are the epithermal line, LINE 16 the thermal
            // line and the crossover. Dtt2 and Dtt_1overD have no place in that law.
            // Its line has seven fields (FullProf's `gabriela.pcr`): a ninth would put the bank angle elsewhere.
            if (zero.size() != 7) pcr.fail("FullProf Npr 10's calibration line is Zero, Dtt1, Dtt2 and 2ThetaBank", calibration);
            if (zero[4] != 0. || zero[5] != 0.) pcr.fail("FullProf Npr 10 takes no Dtt2", calibration);
            const auto cross = crossover_row(pcr, pcr.require("zerot", calibration + 1, end), end);
            instrument.calib_d_to_tof_law = "crossover";
            refine.set(instrument.calib_d_to_tof_thermal_offset, spec::instrument_calib_d_to_tof_thermal_offset,
                       cross.at(0));
            if (pattern.resolution_bank() != nullptr) {
                // FullProf adds the pcr's thermal line and crossover to the Res=6 file's (fp2k 8.50: a change of
                // Dtt1t, x-cross or width in either file moves the pattern alike), so the pcr's are the corrections.
                correct(exp, refine, instrument.correction_calib_d_to_tof_thermal_linear, cross.at(1));
                correct(exp, refine, instrument.correction_calib_d_to_tof_thermal_reciprocal, cross.at(2));
                correct(exp, refine, instrument.correction_calib_crossover_position, cross.at(3));
                correct(exp, refine, instrument.correction_calib_crossover_width, cross.at(4));
            } else {
                refine.set(instrument.calib_d_to_tof_thermal_linear, spec::instrument_calib_d_to_tof_thermal_linear,
                           cross.at(1));
                refine.set(instrument.calib_d_to_tof_thermal_reciprocal,
                           spec::instrument_calib_d_to_tof_thermal_reciprocal, cross.at(2));
                refine.set(instrument.calib_crossover_position, spec::instrument_calib_crossover_position, cross.at(3));
                refine.set(instrument.calib_crossover_width, spec::instrument_calib_crossover_width, cross.at(4));
            }
        }
        if (const InstrumentBank* file = pattern.resolution_bank()) {
            // FullProf adds the pcr's calibration to the file's. The zero is never the instrument's, so the two zeros
            // add; the file's Dtt1 and Dtt2 stay as they are and the pcr's are the correction (ADR-0129).
            refine.set(instrument.calib_d_to_tof_offset,
                       {added(zero[0], number_of(file->experiment.instrument.calib_d_to_tof_offset)), zero[1]});
            // FullProf 8.50 ignores a Res=6 file's epithermal Dtt1 (measured with fp2k), so Npr 10's pcr Dtt1 is the
            // whole value and the correction is what it adds to the file's.
            const double file_linear = file->experiment.instrument.calib_d_to_tof_linear.value.get();
            correct(exp, refine, instrument.correction_calib_d_to_tof_linear,
                    {pattern.profile == 10 ? Number(zero[2] - file_linear) : zero[2], zero[3]});
            correct(exp, refine, instrument.correction_calib_d_to_tof_quadratic, {zero[4], zero[5]});
            if (reciprocal.value != 0. || reciprocal.code != 0.) {
                pcr.fail("FullProf Dtt_1overD beside a resolution file has no correction in EDI", calibration);
            }
            if (file->tof_range) {
                pattern.lo = (*file->tof_range)[0];
                pattern.step = (*file->tof_range)[1];
                pattern.hi = (*file->tof_range)[2];
            }
        } else {
            refine.set(instrument.calib_d_to_tof_offset, {zero[0], zero[1]});
            refine.set(instrument.calib_d_to_tof_linear, {zero[2], zero[3]});
            refine.set(instrument.calib_d_to_tof_quadratic, {zero[4], zero[5]});
            refine.set(instrument.calib_d_to_tof_reciprocal, reciprocal);
            if (reciprocal.value != 0.) {
                note(std::format("The PCR gives experiment '{}' the time-of-flight term Dtt_1overD = {}. EasyDiffraction "
                                 "keeps the value but does not use it: each peak is calculated {}/d µs {} than in "
                                 "FullProf (d in Å). Check the peak positions at small d",
                                 exp.name.value(), number_text(reciprocal.value), number_text(std::abs(reciprocal.value)),
                                 reciprocal.value > 0. ? "earlier" : "later"));
            }
            take_value(instrument.setup_twotheta_bank, zero.back());
        }
    } else {
        pattern.background_origin = values[3];
        exp.peak.cutoff_fwhm = values[4];
        pattern.asymmetry_limit = values[7];
        if (!std::isfinite(zero[6]) || zero[6] < 0.) {
            pcr.fail("FullProf PCR Lambda must be finite and non-negative (0 leaves the setup wavelength)", calibration);
        }
        if (zero[8] != 0. ||
            (values.size() >= 10 && values[9] != 0. && values[9] != values[6])) {
            pcr.fail("Unsupported FullProf wavelength, secondary absorption or additional CW instrument terms", setup);
        }
        refine.set(instrument.setup_wavelength, spec::instrument_wavelength, {zero[6] > 0. && !pattern.resolution_supplies("_instrument.setup_wavelength")
                                                                         ? zero[6] : values[0], zero[7]});
        refine.set(instrument.calib_twotheta_offset, spec::instrument_twotheta_offset, {zero[0], zero[1]});
        // FullProf takes an X-ray pattern for Bragg-Brentano unless Ilo is 3 (synchrotron) or -2 (Debye-Scherrer), and
        // SyCos then moves a line by cos θ (FullProf News, July 2011). Elsewhere it is cos 2θ, as EasyDiffraction's.
        if (pattern.xray() && pattern.polarization_model != 3 && pattern.polarization_model != -2 &&
            (zero[2] != 0. || (zero[3] != 0. && pcr.refinement_enabled))) {
            pcr.fail("Unsupported FullProf SyCos of an X-ray pattern with Ilo " +
                         std::to_string(pattern.polarization_model) +
                         ": it moves a line by cos θ, EasyDiffraction's sample displacement by cos 2θ",
                     calibration);
        }
        if (zero[2] != 0. || zero[3] != 0.) {
            refine.set(instrument.calib_sample_displacement, spec::instrument_sample_displacement, {zero[2], zero[3]});
        }
        if (zero[4] != 0. || zero[5] != 0.) {
            refine.set(instrument.calib_sample_transparency, spec::instrument_sample_transparency, {zero[4], zero[5]});
        }
        if (!reads_geometry(pattern, values[5], values[6], limits.size() > offset + 3 ? limits[offset + 3] : 0.)) {
            pcr.fail(std::string("Unsupported FullProf ") + (pattern.xray() ? "X-ray " : "") +
                         "polarization geometry (Ilo=" + std::to_string(pattern.polarization_model) + ")",
                     setup);
        }
        if (pattern.xray()) {
            const auto cthm = values[5];
            const auto polarization = values.size() > 8 ? values[8] : Number();
            if (values[2] < 0. || cthm < 0. || cthm > 1. || polarization < 0. || polarization > 1.) {
                pcr.fail("Unsupported FullProf X-ray doublet or polarization coefficients", setup);
            }
            const bool doublet = detail::fullprof_doublet(values[0], values[1], values[2]);
            refine.set(instrument.setup_wavelength_2, spec::instrument_wavelength_2, {doublet ? values[1] : Number(), 0.});
            refine.set(instrument.setup_wavelength_2_to_1_ratio, spec::instrument_wavelength_2_to_1_ratio,
                       {doublet ? values[2] : Number(), 0.});
            if (!doublet) {
                // Match the optional slots of a native single-wavelength
                // X-ray experiment, including its omitted uncertainties.
                instrument.setup_wavelength_2->uncertainty = crysta::Uncertainty::none();
                instrument.setup_wavelength_2_to_1_ratio->uncertainty = crysta::Uncertainty::none();
            }
            if (pattern.polarization_model == 3 || pattern.polarization_model == -2) {
                // Rpolarz is the polarized fraction, and FullProf leaves Cthm out.
                refine.set(instrument.setup_polarization_coefficient, spec::instrument_polarization_coefficient, {polarization, 0.});
                refine.set(instrument.setup_monochromator_twotheta, spec::instrument_monochromator_twotheta, {0., 0.});
            } else if (cthm != 0. || polarization != 0.) {
                refine.set(instrument.setup_polarization_coefficient, spec::instrument_polarization_coefficient, {0.5, 0.});
                refine.set(instrument.setup_monochromator_twotheta, spec::instrument_monochromator_twotheta, {std::acos(std::sqrt(cthm)) * 180. / std::numbers::pi, 0.});
                pattern.scale_factor = 2.;
            } else {
                refine.set(instrument.setup_polarization_coefficient, spec::instrument_polarization_coefficient, {0., 0.});
                refine.set(instrument.setup_monochromator_twotheta, spec::instrument_monochromator_twotheta, {0., 0.});
            }
        }
        if (values[6] != 0.) {
            select_absorption(exp, "cylinder-hewat");
            refine.set(exp.absorption.mu_r, {values[6], 0.});
        }
    }
    if (exp.peak.cutoff_fwhm <= 0.) {
        pcr.fail("Invalid FullProf profile cutoff", setup);
    }
}

// The resolution file's part becomes the experiment's instrument resolution, fixed and named (ADR-0129). FullProf
// refining a term the file supplies has nothing to refine in EDI: the file's term is fixed and the pcr's is the
// correction, so a code on the file's own item is refused.
void apply_resolution(const PCR& pcr, const Pattern& pattern, BraggPdExperiment& exp, Refinement& refine) {
    if (!pattern.resolution) return;
    // The pcr's own corrections to the file's terms, read before the file is applied, which clears any it finds. A
    // restored correction is a new cell, so the refinement code read for the old one moves with it.
    std::vector<OptionalParameter> corrections;
    std::vector<Parameter*> cells;
    for (OptionalParameter* correction : instrument_corrections(exp)) {
        corrections.push_back(*correction);
        cells.push_back(*correction ? &correction->value() : nullptr);
    }
    try {
        apply_instrument_file(exp, *pattern.resolution);
        const auto targets = instrument_corrections(exp);
        for (std::size_t i = 0; i < targets.size(); ++i) {
            *targets[i] = corrections[i];
            const auto code = cells[i] == nullptr ? refine.codes.end() : refine.codes.find(cells[i]);
            if (code == refine.codes.end() || !*targets[i]) continue;
            const Coded coded = code->second;
            refine.codes.erase(code);
            refine.codes.emplace(&targets[i]->value(), coded);
        }
    } catch (const std::invalid_argument& error) {
        pcr.fail(error.what());
    }
    std::set<std::string> supplied;
    for (const auto& row : exp.instrument_file_items) supplied.insert(row->tag.value());
    for (const auto& [parameter, coded] : refine.codes) {
        if (parameter->spec != nullptr && supplied.contains(parameter->spec->edi_names[0])) {
            pcr.fail("FullProf refines " + std::string(parameter->spec->edi_names[0]) + ", which the resolution file " +
                     pattern.resolution->name + " supplies");
        }
    }
}

void cw_profile(const PCR& pcr, const Pattern& pattern, BraggPdExperiment& exp,
                Refinement& refine, const CodedRow& scale, const CodedRow& width, const CodedRow& shape) {
    auto& peak = exp.peak;
    const auto nonzero = [&](std::size_t i) { return shape.values[i] != 0. || shape.codes[i] != 0.; };
    const bool beba = nonzero(2) || nonzero(3) || nonzero(4) || nonzero(5);
    const InstrumentBank* file = pattern.resolution_bank();
    const auto& source_peak = file != nullptr ? file->experiment.peak : PeakBase{};
    const bool file_fcj = file != nullptr && source_peak.asym_fcj_1 &&
                          (source_peak.asym_fcj_1->value.get() != 0. || source_peak.asym_fcj_2->value.get() != 0.);
    const bool fcj_from_pcr = shape.values.size() >= 8 && shape.codes.size() >= 8 && (nonzero(6) || nonzero(7));
    if (file_fcj && fcj_from_pcr) {
        // NOLINTNEXTLINE(bugprone-unchecked-optional-access): file_fcj needs the resolution file's bank
        pcr.fail("FullProf FCJ asymmetry in both the pcr and the resolution file " + pattern.resolution->name);
    }
    const bool fcj = fcj_from_pcr || file_fcj;
    if (beba && (pattern.profile != 5 || fcj)) {
        pcr.fail("Unsupported FullProf combination of CW peak profile and Bérar–Baldinozzi asymmetry");
    }
    std::string profile;
    switch (pattern.profile) {
        case 0: profile = "cwl_gaussian"; break;
        case 1: profile = "cwl_lorentzian"; break;
        case 5: profile = beba ? "cwl_pseudo_voigt_berar_baldinozzi" : "cwl_pseudo_voigt"; break;
        case 7: profile = fcj ? "cwl_tch_pseudo_voigt_fcj" : "cwl_tch_pseudo_voigt"; break;
        default: pcr.fail("Unsupported FullProf CW profile Npr=" + std::to_string(pattern.profile));
    }
    if (fcj && pattern.profile != 7) {
        pcr.fail("Unsupported FullProf FCJ profile");
    }
    select_peak_profile(exp, profile);
    if (file != nullptr) {
        // A table file supplies no law items, yet a TCH experiment carries them (zero, unused under a table).
        refine.set(peak.broad_gauss_u, spec::peak_broad_gauss_u, Coded{});
        refine.set(peak.broad_gauss_v, spec::peak_broad_gauss_v, Coded{});
        refine.set(peak.broad_gauss_w, spec::peak_broad_gauss_w, Coded{});
        refine.set(peak.broad_lorentz_x, spec::peak_broad_lorentz_x, Coded{});
        refine.set(peak.broad_lorentz_y, spec::peak_broad_lorentz_y, Coded{});
        apply_resolution(pcr, pattern, exp, refine);
        if (fcj && !file_fcj) {
            peak.type = profile;
            conform_peak_slots(peak, profile);
        }
    }
    // FullProf's pcr widths are on the tan basis of the sample terms: U tan²θ is the Gaussian strain, X tanθ the
    // Lorentzian strain and Y/cosθ the Lorentzian size. X and Y are each phase's own, read with the phase; so is U
    // beside a resolution file, where V and W are the instrument's corrections (ADR-0129).
    if (pattern.profile == 7) {
        if (file != nullptr) {
            correct(exp, refine, peak.correction_broad_gauss_v, width.at(1));
            correct(exp, refine, peak.correction_broad_gauss_w, width.at(2));
        } else {
            refine.set(peak.broad_gauss_u, spec::peak_broad_gauss_u, width.at(0));
            refine.set(peak.broad_gauss_v, spec::peak_broad_gauss_v, width.at(1));
            refine.set(peak.broad_gauss_w, spec::peak_broad_gauss_w, width.at(2));
            refine.set(peak.broad_lorentz_x, Coded{});
            refine.set(peak.broad_lorentz_y, Coded{});
        }
    } else {
        const auto width_at = [&](std::size_t column) { return width.at(column); };
        refine.set(peak.broad_gauss_u, spec::peak_broad_gauss_u, width_at(0));
        refine.set(peak.broad_gauss_v, spec::peak_broad_gauss_v, width_at(1));
        refine.set(peak.broad_gauss_w, spec::peak_broad_gauss_w, width_at(2));
        if (peak.broad_lorentz_x) {
            refine.set(peak.broad_lorentz_x, width_at(3));
            refine.set(peak.broad_lorentz_y, width_at(4));
        } else {
            // FullProf Npr 5 uses X for the angular slope of the mixing coefficient.
            if (peak.mixing_eta_0) {
                refine.set(peak.mixing_eta_0, scale.at(1));
                refine.set(peak.mixing_eta_1, width_at(3));
                // FullProf's Npr 5 width law does not use Y (manual, eq. 3.20).
                if (width.values.size() > 4 && width.values[4] != 0.) {
                    note("FullProf width Y of experiment '" + exp.name.value() +
                         "' is not used by its pseudo-Voigt profile (Npr=5) and is left out");
                }
                pcr.zero(width.codes, 4, 5, "CWL width Y code");
            } else {
                pcr.zero(width.values, 3, 5, "CWL width X/Y");
                pcr.zero(width.codes, 3, 5, "CWL width X/Y code");
            }
        }
    }
    if (fcj_from_pcr) {
        note("FullProf FCJ asymmetry of experiment '" + exp.name.value() +
             "' is calculated with EasyDiffraction's FCJ model and without AsyLim; low-angle peaks differ");
        std::array<Coded, 2> apertures{};
        for (std::size_t column = 0; column < apertures.size(); ++column) {
            apertures[column] = shape.values.size() > 6 + column && shape.codes.size() > 6 + column
                ? shape.at(6 + column) : Coded{0., 0.};
        }
        if ((apertures[0].value == 0.) != (apertures[1].value == 0.)) {
            const auto present = apertures[0].value != 0. ? 0U : 1U;
            if (apertures[1U - present].code != 0.) {
                pcr.fail("An active zero FullProf FCJ aperture changes the parameterization");
            }
            // FullProf uses the retained aperture as the sum of equal physical
            // apertures in its one-parameter mode.
            auto shared = apertures[present];
            shared.value = shared.value / 2.;
            shared.multiplier /= 2.;
            shared.code = refine.shared_code(shared.code);
            apertures.fill(shared);
        }
        refine.set(peak.asym_fcj_1, apertures[0]);
        refine.set(peak.asym_fcj_2, apertures[1]);
    }
    if (beba) {
        const auto transform = [&](OptionalParameter& a, OptionalParameter& b, std::size_t i) {
            const auto mapped = profile_pair(pcr, refine, shape.at(i), shape.at(i + 1), -1., -3., -1.);
            refine.set(a, mapped[0]);
            refine.set(b, mapped[1]);
        };
        transform(peak.asym_beba_a0, peak.asym_beba_b0, 2);
        transform(peak.asym_beba_a1, peak.asym_beba_b1, 4);
        refine.set(peak.asym_beba_limit, pattern.asymmetry_limit);
        note("FullProf Bérar–Baldinozzi asymmetry P1-P4 of experiment '" + exp.name.value() +
             "' is evaluated at each reflection by EasyDiffraction; low-angle peak shapes differ");
    }
}

void tof_profile(const PCR& pcr, const Pattern& pattern, BraggPdExperiment& exp, Refinement& refine,
                 const CodedRow& sigma, const CodedRow& gamma, const CodedRow& shape,
                 const CodedRow& thermal, const CodedRow& absorption) {
    std::string profile;
    switch (pattern.profile) {
        case 7: profile = "tof_pseudo_voigt"; break;
        // Npr 10 is the same profile with the thermal/epithermal crossover law (FullProf TOF manual, Panels 9-10).
        case 9:
        case 10: profile = "tof_jorgensen_von_dreele"; break;
        case 13: profile = "tof_ikeda_carpenter"; break;
        default: pcr.fail("Unsupported FullProf TOF profile Npr=" + std::to_string(pattern.profile));
    }
    select_peak_profile(exp, profile);
    auto& peak = exp.peak;
    pcr.zero(sigma.values, 3, 4, "TOF Sigma-Q");
    pcr.zero(sigma.codes, 3, 4, "TOF Sigma-Q code");
    // FullProf adds each isotropic size and strain column to the width row on the same power of d (fp2k 8.50: Iso-GStrain
    // 12 draws as Sigma-1 + 12, likewise Iso-GSize, Iso-LorStrain and Iso-LorSize), so the rows are the instrument's and
    // the columns the sample's. Beside a resolution file the file's terms are fixed and the pcr's rows are the
    // corrections, never added to them (ADR-0129).
    const InstrumentBank* file = pattern.resolution_bank();
    if (file != nullptr) apply_resolution(pcr, pattern, exp, refine);
    const auto instrument_term = [&](OptionalParameter& correction, Parameter& own, const Coded& coded) {
        if (file != nullptr) {
            correct(exp, refine, correction, coded);
        } else {
            refine.set(own, coded);
        }
    };
    instrument_term(peak.correction_broad_gauss_sigma_2, peak.broad_gauss_sigma_2, sigma.at(0));
    instrument_term(peak.correction_broad_gauss_sigma_1, peak.broad_gauss_sigma_1, sigma.at(1));
    instrument_term(peak.correction_broad_gauss_sigma_0, peak.broad_gauss_sigma_0, sigma.at(2));
    instrument_term(peak.correction_broad_lorentz_gamma_2, peak.broad_lorentz_gamma_2, gamma.at(0));
    instrument_term(peak.correction_broad_lorentz_gamma_1, peak.broad_lorentz_gamma_1, gamma.at(1));
    instrument_term(peak.correction_broad_lorentz_gamma_0, peak.broad_lorentz_gamma_0, gamma.at(2));
    if (pattern.profile == 10) {
        // Times, reciprocal to Npr 9's rates: the crossover items, never the rate items (ADR-0129).
        const auto rate = [&](OptionalParameter& correction, OptionalParameter& own, const ParameterSpec& spec,
                              const Coded& coded) {
            if (file != nullptr) {
                correct(exp, refine, correction, coded);
            } else {
                refine.set(own, spec, coded);
            }
        };
        rate(peak.correction_rise_time_epithermal_0, peak.rise_time_epithermal_0, spec::peak_rise_time_epithermal_0, shape.at(2));
        rate(peak.correction_decay_time_epithermal_0, peak.decay_time_epithermal_0, spec::peak_decay_time_epithermal_0, shape.at(3));
        rate(peak.correction_rise_time_epithermal_1, peak.rise_time_epithermal_1, spec::peak_rise_time_epithermal_1, shape.at(4));
        rate(peak.correction_decay_time_epithermal_1, peak.decay_time_epithermal_1, spec::peak_decay_time_epithermal_1, shape.at(5));
        rate(peak.correction_rise_time_thermal_0, peak.rise_time_thermal_0, spec::peak_rise_time_thermal_0, thermal.at(0));
        rate(peak.correction_decay_time_thermal_0, peak.decay_time_thermal_0, spec::peak_decay_time_thermal_0, thermal.at(1));
        rate(peak.correction_rise_time_thermal_1, peak.rise_time_thermal_1, spec::peak_rise_time_thermal_1, thermal.at(2));
        rate(peak.correction_decay_time_thermal_1, peak.decay_time_thermal_1, spec::peak_decay_time_thermal_1, thermal.at(3));
        pcr.zero(shape.values, 6, shape.values.size(), "TOF wavelength-dependent shape terms");
        pcr.zero(shape.codes, 6, shape.codes.size(), "TOF wavelength-dependent shape code");
    } else if (pattern.profile != 7) {
        instrument_term(peak.correction_rise_alpha_0, peak.rise_alpha_0, shape.at(2));
        instrument_term(peak.correction_decay_beta_0, peak.decay_beta_0, shape.at(3));
        instrument_term(peak.correction_rise_alpha_1, peak.rise_alpha_1, shape.at(4));
        if (pattern.profile == 13) {
            refine.set(peak.storage_kappa, spec::peak_storage_kappa, shape.at(5));
        } else {
            instrument_term(peak.correction_decay_beta_1, peak.decay_beta_1, shape.at(5));
        }
        pcr.zero(shape.values, 6, shape.values.size(), "TOF wavelength-dependent shape terms");
        pcr.zero(shape.codes, 6, shape.codes.size(), "TOF wavelength-dependent shape code");
    }
    if (!absorption.values.empty()) {
        if (absorption.values[2] != 0. || absorption.values[3] != 0.) {
            pcr.fail("Unsupported FullProf TOF absorption ABSCOR2");
        }
        if (absorption.values[0] != 0. || absorption.values[1] != 0.) {
            if (pattern.absorption != 2) {
                pcr.fail("Unsupported FullProf TOF absorption model");
            }
            select_absorption(exp, "cylinder");
            refine.set(exp.absorption.abscor1, {absorption.values[0], absorption.values[1]});
        }
    }
}

std::string element(std::string type) {
    auto first = std::find_if(type.begin(), type.end(), [](unsigned char c) { return std::isalpha(c); });
    if (first != type.end()) {
        *first++ = ascii_upper(*first);
        for (; first != type.end() && std::isalpha(static_cast<unsigned char>(*first)); ++first) {
            *first = ascii_lower(*first);
        }
    }
    const auto charge = type.find_first_of("+-");
    if (charge != std::string::npos && charge > 0 && charge + 1 < type.size() &&
        type.find_first_not_of("0123456789", charge + 1) == std::string::npos) {
        return type.substr(0, charge) + type.substr(charge + 1) + type[charge];
    }
    const auto isotope_at = type.find_first_of("0123456789");
    if (isotope_at != std::string::npos && isotope_at > 0 &&
        type.find_first_not_of("0123456789", isotope_at) == std::string::npos) {
        const auto isotope = type.substr(isotope_at) + type.substr(0, isotope_at);
        if (import_atomic_mass(isotope)) {
            return isotope;
        }
    }
    return type;
}

// A TOF phase's own isotropic size and strain terms, in edi's order (Gaussian size, strain, Lorentzian size, strain):
// FullProf's Iso-GSize, Iso-GStrain, Iso-LorSize and Iso-LorStrain, which it adds to the width rows.
std::array<SampleTerm, 4> tof_sample_terms(const CodedRow& sigma, const CodedRow& gamma) {
    return {SampleTerm{sigma.at(5)}, SampleTerm{sigma.at(4)}, SampleTerm{gamma.at(4)}, SampleTerm{gamma.at(3)}};
}

// The place in tof_sample_terms of the sample term with the same power of d as an instrument width, if there is one.
std::optional<std::size_t> tof_sample_term_of(std::string_view instrument_width) {
    static const std::array<std::string_view, 4> widths{
        spec::peak_broad_gauss_sigma_2.name, spec::peak_broad_gauss_sigma_1.name,
        spec::peak_broad_lorentz_gamma_2.name, spec::peak_broad_lorentz_gamma_1.name};
    const auto found = std::ranges::find(widths, instrument_width);
    if (found == widths.end()) return std::nullopt;
    return static_cast<std::size_t>(found - widths.begin());
}

// The TOF width rows without the phase's own size and strain columns (ADR-0129): what the phases share.
void tof_instrument_part(CodedRow& sigma, CodedRow& gamma) {
    const auto clear = [](CodedRow& row, std::size_t from) {
        for (std::size_t column = from; column < row.values.size(); ++column) row.values[column] = 0.;
        for (std::size_t column = from; column < row.codes.size(); ++column) row.codes[column] = 0.;
    };
    clear(sigma, 4);
    clear(gamma, 3);
}

// The CW width row without GauSiz, LorSiz and Size-Model, which are the phase's own (ADR-0129).
CodedRow cw_instrument_part(CodedRow width) {
    for (std::size_t column = 5; column < width.values.size(); ++column) width.values[column] = 0.;
    for (std::size_t column = 5; column < width.codes.size(); ++column) width.codes[column] = 0.;
    return width;
}

// The phase's broadening row in a pattern, made when it has none.
SampleBroadening& broadening_row(Pattern& pattern, const Structure& structure) {
    const auto key = datablock_key(structure.name.value(), "structure");
    for (const auto& row : pattern.model->sample_broadening) {
        if (datablock_key(row->structure_id.value(), "structure") == key) return *row;
    }
    auto row = std::make_shared<SampleBroadening>();
    row->structure_id = structure.name.value();
    pattern.model->sample_broadening.push_back(row);
    return *row;
}

Row fullprof_size_axis(const PCR& pcr, std::size_t begin, std::size_t limit) {
    // LINE 36, Sz1 Sz2 Sz3: under a "platelet" heading, or a line naming it after its three numbers (FullProf
    // reads it by position, so both forms occur).
    Row axis;
    if (const auto line = pcr.header("platelet", begin, limit); line != limit) {
        axis = pcr.after(line, limit, 3);
    } else {
        for (std::size_t i = begin; i < limit && axis.empty(); ++i) {
            const Words tokens = words(pcr.lines[i].text);
            if (tokens.size() > 3 && lower(pcr.lines[i].text).find("platelet") != std::string::npos) {
                axis = numbers(Words(tokens.begin(), tokens.begin() + 3), pcr.path.string());
            }
        }
        if (axis.empty()) pcr.fail("Missing FullProf platelet or needle vector (LINE 36)", begin);
    }
    return axis;
}

CodedRow fullprof_size_harmonic_row(const PCR& pcr, std::size_t begin, std::size_t limit,
                                  const std::vector<std::string>& names) {
    // The heading's first word is the line's first harmonic; a line may hold a single one (Size-Model 16's Y66+).
    std::size_t heading = limit;
    for (std::size_t i = begin; i < limit && heading == limit; ++i) {
        const Words heading_words = words(pcr.lines[i].comment);
        if (!heading_words.empty() && heading_words.front() == lower(names.front())) heading = i;
    }
    if (heading == limit) pcr.fail("Missing FullProf " + names.front() + " heading (LINE 36)", begin);
    return pair_after(pcr, heading, limit, names.size());
}

// FullProf's anisotropic size of one phase (Size-Model, LINE 36) as crysta's harmonic or axial
// model (ADR-0129). `lorentz_size` is CW LorSiz or TOF Ani-LSize, the platelet's SZ.
// Returns whether it took `lorentz_size`, which is then not the phase's isotropic term.
bool anisotropic_size(const PCR& pcr, Pattern& pattern, Refinement& refine, const Structure& structure,
                      std::size_t begin, std::size_t limit, double model, const Coded& lorentz_size) {
    if (model == 0.) return false;
    const int size_model = integer(model, pcr.path.string());
    const bool tof = pattern.tof();
    SampleBroadening& row = broadening_row(pattern, structure);
    if (size_model == 1 || size_model == -1) {
        const auto axis = fullprof_size_axis(pcr, begin, limit);
        row.size_model = "uniaxial";
        row.axial_form = size_model == 1 ? "platelet" : "needle";
        // The axis admission every entry point shares, with the structure's Laue class.
        std::array<int, 3> admitted{};
        try {
            admitted = edi::admit_structure_axis(structure, {axis[0], axis[1], axis[2]});
        } catch (const std::invalid_argument& error) {
            pcr.fail(std::string("FullProf platelet or needle vector: ") + error.what(), begin);
        }
        row.axis_h = admitted[0];
        row.axis_k = admitted[1];
        row.axis_l = admitted[2];
        // FullProf's axial width is wholly Lorentzian, and SZ carries the ks scale as the harmonic coefficients do
        // (checked against fp2k), so p is SZ in 10^-3 1/Å.
        row.size_mixing.value = 1.;
        auto coefficient = std::make_shared<SizeCoefficient>(structure.name.value(), "p");
        pattern.model->size_coefficients.push_back(coefficient);
        refine.set_scaled(*coefficient, detail::size_coefficient_category(), lorentz_size);
        return true;
    }
    const auto lines = fullprof_broadening::harmonic_lines(size_model);
    if (lines.empty()) {
        pcr.fail("Unsupported FullProf Size-Model " + std::to_string(size_model) +
                     ": EasyDiffraction reads the harmonic models 15-22 and the platelet and needle models 1 and -1",
                 begin);
    }
    if ((tof || pattern.profile != 7) && (lorentz_size.value != 0. || lorentz_size.code != 0.)) {
        pcr.fail("FullProf " + std::string(tof ? "Ani-LSize" : "LorSiz") + " beside the harmonic Size-Model " +
                     std::to_string(size_model) + " is not read",
                 begin);
    }
    row.size_model = "harmonic";
    row.size_mixing.value = 1.;
    const auto labels = detail::sample_broadening_size_labels(structure, row);
    const auto applied = fullprof_broadening::applied_harmonics(size_model);
    std::vector<std::pair<std::string, Coded>> read;
    for (std::size_t line = 0; line < lines.size(); ++line) {
        const auto& names = lines[line];
        const auto values = fullprof_size_harmonic_row(pcr, begin, limit, names);
        for (std::size_t i = 0; i < names.size(); ++i) read.emplace_back(applied[line][i], values.at(i));
    }
    // A monoclinic pair (Ym+, Ym-) in FullProf's frame is the native pair turned by m times the frames' angle.
    double turn = 0.;
    try {
        turn = detail::fullprof_harmonic_turn(structure);
    } catch (const std::invalid_argument& error) {
        pcr.fail(std::string("FullProf Size-Model ") + std::to_string(size_model) + ": " + error.what(), begin);
    }
    for (auto& [plus_name, plus] : read) {
        if (turn == 0. || plus_name.back() != '+') continue;
        const std::string minus_name = plus_name.substr(0, plus_name.size() - 1) + "-";
        const auto minus = std::find_if(read.begin(), read.end(), [&](const auto& entry) { return entry.first == minus_name; });
        if (minus == read.end()) continue;
        const double angle = (plus_name[2] - '0') * turn;
        const auto turned = turned_pair(pcr, refine, plus, minus->second, angle, begin);
        plus = turned[0];
        minus->second = turned[1];
    }
    for (const auto& [name, coded] : read) {
        if (std::find(labels.begin(), labels.end(), name) == labels.end()) {
            if (coded.value != 0. || coded.code != 0.) {
                pcr.fail("FullProf size harmonic " + name + " of phase '" + structure.name.value() +
                             "' is not invariant in its Laue class",
                         begin);
            }
            continue;
        }
        auto coefficient = std::make_shared<SizeCoefficient>(structure.name.value(), name);
        pattern.model->size_coefficients.push_back(coefficient);
        refine.set_scaled(*coefficient, detail::size_coefficient_category(), coded);
    }
    return true;
}

// A phase's Stephens strain (Str=1), on constant wavelength or time of flight: the S_HKL lines, named by their
// headers, and the Lorentzian fraction. FullProf's Gaussian width is (1 - xi) sqrt(8 ln 2) 10^-4 d^2 sqrt(sum S_HKL
// h^H k^K l^L) / 2 as a fraction of d on both, measured with fp2k. As (1 - xi) 10^-6 d^2 sqrt(sum) that scales each S
// by 2 ln 2 10^4, and set_scaled turns the terms into plain 1/Å⁴. The form is read into the phase's native basis; a term the Laue class does not keep is
// refused, and the codewords' directions become the native coefficients' (native_free_set).
void stephens_strain(const PCR& pcr, Pattern& pattern, Refinement& refine, const Structure& structure,
                     std::size_t begin, std::size_t limit) {
    const double scale = fullprof_broadening::stephens_scale();
    const std::string laue = detail::laue_class_name_of(structure);
    // The S_HKL lines (two for the monoclinic and triclinic classes), each a heading, values and codes.
    const auto xi_header = pcr.require("lorentzian strain", begin, limit);
    // The S_HKL headings, spelled S_400 (FullProf's own) or S400.
    const auto shkl = [](const std::string& word) {
        const std::string w = lower(word);
        const std::string digits = w.rfind("s_", 0) == 0 ? w.substr(2) : w.rfind('s', 0) == 0 ? w.substr(1) : "";
        return digits.size() == 3 && std::all_of(digits.begin(), digits.end(), [](char c) { return c >= '0' && c <= '4'; })
                   ? digits
                   : std::string();
    };
    std::vector<std::size_t> heading_lines;
    for (std::size_t i = begin; i < xi_header; ++i) {
        const Words heading = words(pcr.lines[i].original_comment);
        if (!heading.empty() && !shkl(heading.front()).empty()) heading_lines.push_back(i);
    }
    if (heading_lines.empty()) pcr.fail("Missing FullProf S_HKL block", begin);
    const auto header = heading_lines.front();
    std::vector<std::string> names;
    std::vector<detail::HklTerm> form;
    std::vector<Coded> values;
    for (const auto line : heading_lines) {
        std::vector<std::string> here;
        for (const auto& word : words(pcr.lines[line].original_comment)) {
            const std::string digits = shkl(word);
            if (digits.empty()) pcr.fail("Unexpected FullProf S_HKL heading '" + word + "'", line);
            detail::HklTerm term;
            for (std::size_t i = 0; i < 3; ++i) term.powers[i] = digits[i] - '0';
            here.push_back("S" + digits);
            form.push_back(term);
        }
        const auto row = pair_after(pcr, line, xi_header, here.size());
        for (std::size_t i = 0; i < here.size(); ++i) {
            names.push_back(here[i]);
            values.push_back(row.at(i));
        }
    }
    // Each S_HKL is CrysFML's sum over the class's index permutations (h and k in the tetragonal classes, all three
    // in the cubic ones), one plain monomial in the others.
    const auto term_of = [&](std::size_t i, double coefficient) {
        std::vector<detail::HklTerm> out;
        for (const auto& powers : fullprof_broadening::stephens_monomials(laue, names[i])) {
            out.push_back({powers, coefficient});
        }
        return out;
    };
    form.clear();
    for (std::size_t i = 0; i < names.size(); ++i) {
        for (const auto& term : term_of(i, values[i].value * scale)) form.push_back(term);
    }
    const detail::NativeForm native = detail::native_broadening_form(structure, 4, form);
    if (!native.invariant) {
        pcr.fail("FullProf strain term " + native.outside + " of phase '" + structure.name.value() +
                     "' is not invariant in its Laue class " + native.laue_class,
                 header);
    }
    SampleBroadening& row = broadening_row(pattern, structure);
    row.strain_model = "stephens";
    // FullProf's fit varies one direction per codeword parameter number (terms sharing it move together, by their
    // shifts); a free term with no number is a direction of its own. The native coefficients take those directions.
    std::vector<int> groups;
    std::vector<std::vector<double>> source;
    std::vector<std::string> named;
    for (std::size_t i = 0; i < names.size(); ++i) {
        const double code = values[i].code;
        if (code == 0.) continue;
        const int group = static_cast<int>(codeword_group(code));
        const double shift = codeword_direction(code);
        if (shift == 0.) pcr.fail("Invalid FullProf refinement codeword " + number_text(code), header);
        auto at = std::find(groups.begin(), groups.end(), group);
        if (group == 0 || at == groups.end()) {
            groups.push_back(group);
            source.emplace_back(15, 0.);
            named.push_back(names[i]);
            at = groups.end() - 1;
        }
        const auto add = detail::monomial_vector(4, term_of(i, shift * scale));
        auto& direction = source[static_cast<std::size_t>(at - groups.begin())];
        for (std::size_t k = 0; k < direction.size(); ++k) direction[k] += add[k];
    }
    std::vector<std::vector<double>> basis;
    for (std::size_t t = 0; t < native.labels.size(); ++t) {
        std::vector<double> unit(native.labels.size(), 0.);
        unit[t] = 1.;
        basis.push_back(detail::monomial_vector(4, detail::engine_broadening_form(structure, 4, unit)));
    }
    const auto mapped = detail::native_free_set(source, std::vector<bool>(source.size(), true), basis, [&](std::size_t j) {
        pcr.fail("Free FullProf strain term " + named[j] + " of phase '" + structure.name.value() +
                     "' varies a direction its Laue class " + native.laue_class +
                     " cannot repeat; fix it or free its class terms with shared codewords",
                 header);
    });
    for (std::size_t t = 0; t < native.labels.size(); ++t) {
        Coded coded{native.coefficients[t], 0., 1.};
        for (std::size_t j = 0; j < source.size(); ++j) {
            const double weight = mapped.weights[j][t];
            if (weight == 0.) continue;
            if (coded.code != 0. && (groups[j] == 0 ? codeword_group(coded.code) != 0. : true)) {
                pcr.fail("FullProf strain coefficient " + native.labels[t] + " of phase '" + structure.name.value() +
                             "' takes two independent FullProf codewords; give its class terms one codeword",
                         header);
            }
            coded.code = groups[j] == 0 ? 1. : 10. * groups[j] + 1.;
            coded.multiplier = weight;
        }
        auto coefficient = std::make_shared<StrainCoefficient>(structure.name.value(), native.labels[t]);
        pattern.model->strain_coefficients.push_back(coefficient);
        refine.set_scaled(*coefficient, detail::strain_coefficient_category(), coded);
    }
    const auto xi = pcr.after(xi_header, limit, 2);
    refine.set(row.strain_mixing, {xi[0], pcr.refinement_enabled ? xi[1] : 0.});
}

// FullProf's quadratic size form (Str=2 or -1; LINE 37 SZ1-SZ6): H_L = ks d² (SZ1 h² + SZ2 k² + SZ3 l² + 2 SZ4 kl +
// 2 SZ5 hl + 2 SZ6 hk) / cos θ (2θ) or d² times it (TOF), ks = 360/π² λ 10⁻³ or 2/π Dtt1 10⁻³. The manual writes the
// cross terms without the 2; fp2k applies it. That is crysta's quadratic model, b = (2/π) d² Σ (ADR-0129), its terms in Å⁻³,
// read into the phase's native basis as Stephens' terms are. `isotropic`, a Lorentzian size in the pattern's width
// units (Y + LorSiz), is a width over cos θ that does not depend on the cell. Folded into the quadratic form it would
// keep the import's metric and wavelength through a later cell or wavelength fit, so it is kept as the pattern's TCH
// Y, which holds it for every cell; a pattern with another phase is refused where the patterns are finished.
void quadratic_size(const PCR& pcr, Pattern& pattern, Refinement& refine, const Structure& structure, std::size_t begin,
                    std::size_t limit, const Coded& isotropic) {
    const auto header = pcr.require("sz1", begin, limit);
    const auto values = pair_after(pcr, header, limit, 6);
    const bool tof = pattern.tof();
    const auto& instrument = pattern.model->instrument;
    const auto& scale = tof ? instrument.calib_d_to_tof_linear : instrument.setup_wavelength;
    if (!scale || !(scale->value.get() > 0.)) {
        pcr.fail("FullProf quadratic size needs the pattern's " + std::string(tof ? "Dtt1" : "wavelength"), begin);
    }
    static const std::array<std::array<int, 3>, 6> kPowers{{{2, 0, 0}, {0, 2, 0}, {0, 0, 2}, {0, 1, 1}, {1, 0, 1}, {1, 1, 0}}};
    std::vector<std::string> names;
    std::vector<std::vector<detail::HklTerm>> unit;  // each source term's form per unit of its value
    std::vector<Coded> coded;
    for (std::size_t i = 0; i < 6; ++i) {
        names.push_back("SZ" + std::to_string(i + 1));
        // fp2k doubles the cross terms (checked on a monoclinic cell), as a metric's off-diagonal entries are.
        unit.push_back({{kPowers[i], i < 3 ? 1. : 2.}});
        coded.push_back(values.at(i));
    }
    if (isotropic.value != 0. || isotropic.code != 0.) {
        auto& y = pattern.model->peak.broad_lorentz_y;
        if (tof || !y) {
            pcr.fail("FullProf phase '" + structure.name.value() + "' has " +
                         (tof ? "an isotropic Lorentzian size" : "LorSiz") +
                         " beside its quadratic size, which EDI keeps only as the TCH Y of a CW pattern",
                     begin);
        }
        if (!pattern.instrument_y_phase.empty()) {
            pcr.fail("FullProf phases '" + pattern.instrument_y_phase + "' and '" + structure.name.value() +
                         "' each have Y or LorSiz beside a quadratic size; EDI keeps that width as the pattern's one "
                         "TCH Y",
                     begin);
        }
        refine.set(y, Coded{added(number_of(*y), isotropic.value), isotropic.code, isotropic.multiplier});
        pattern.instrument_y_phase = structure.name.value();
    }
    std::vector<detail::HklTerm> form;
    for (std::size_t i = 0; i < names.size(); ++i) {
        for (auto term : unit[i]) {
            term.coefficient *= coded[i].value;
            form.push_back(term);
        }
    }
    const detail::NativeForm native = detail::native_broadening_form(structure, 2, form);
    if (!native.invariant) {
        pcr.fail("FullProf size term " + native.outside + " of phase '" + structure.name.value() +
                     "' is not invariant in its Laue class " + native.laue_class,
                 header);
    }
    SampleBroadening& row = broadening_row(pattern, structure);
    // FullProf's quadratic form is an Ellipsoid on FullProf's law, linear in the direction's quadratic form, so the
    // imported pattern is FullProf's (ADR-0129).
    row.size_model = "ellipsoid";
    row.ellipsoid_basis = "quadratic_hkl";
    row.size_mixing.value = 1.;  // FullProf's quadratic size is Lorentzian
    // As for Stephens' terms: one fitted direction per codeword parameter number, taken by the native coefficients.
    std::vector<int> groups;
    std::vector<std::vector<double>> source;
    std::vector<std::string> named;
    for (std::size_t i = 0; i < names.size(); ++i) {
        const double code = coded[i].code;
        if (code == 0.) continue;
        const int group = static_cast<int>(codeword_group(code));
        const double shift = codeword_direction(code);
        if (shift == 0.) pcr.fail("Invalid FullProf refinement codeword " + number_text(code), header);
        auto at = std::find(groups.begin(), groups.end(), group);
        if (group == 0 || at == groups.end()) {
            groups.push_back(group);
            source.emplace_back(6, 0.);
            named.push_back(names[i]);
            at = groups.end() - 1;
        }
        std::vector<detail::HklTerm> step = unit[i];
        for (auto& term : step) term.coefficient *= shift;
        const auto add = detail::monomial_vector(2, step);
        auto& direction = source[static_cast<std::size_t>(at - groups.begin())];
        for (std::size_t k = 0; k < direction.size(); ++k) direction[k] += add[k];
    }
    std::vector<std::vector<double>> basis;
    for (std::size_t t = 0; t < native.labels.size(); ++t) {
        std::vector<double> one(native.labels.size(), 0.);
        one[t] = 1.;
        basis.push_back(detail::monomial_vector(2, detail::engine_broadening_form(structure, 2, one)));
    }
    const auto mapped = detail::native_free_set(source, std::vector<bool>(source.size(), true), basis, [&](std::size_t j) {
        pcr.fail("Free FullProf size term " + named[j] + " of phase '" + structure.name.value() +
                     "' varies a direction its Laue class " + native.laue_class +
                     " cannot repeat; fix it or free its class terms with shared codewords",
                 header);
    });
    for (std::size_t t = 0; t < native.labels.size(); ++t) {
        Coded out{native.coefficients[t], 0., 1.};
        for (std::size_t j = 0; j < source.size(); ++j) {
            const double weight = mapped.weights[j][t];
            if (weight == 0.) continue;
            if (out.code != 0. && (groups[j] == 0 ? codeword_group(out.code) != 0. : true)) {
                pcr.fail("FullProf size coefficient " + native.labels[t] + " of phase '" + structure.name.value() +
                             "' takes two independent FullProf codewords; give its class terms one codeword",
                         header);
            }
            out.code = groups[j] == 0 ? 1. : 10. * groups[j] + 1.;
            out.multiplier = weight;
        }
        auto coefficient = std::make_shared<SizeCoefficient>(structure.name.value(), native.labels[t]);
        pattern.model->size_coefficients.push_back(coefficient);
        refine.set_scaled(*coefficient, detail::size_coefficient_category(), out);
    }
}

// A Lorentzian size in the pattern's width units (Y + LorSiz) beside FullProf's harmonic size: the harmonic form's
// isotropic term (K00 or Y00, constant 1) takes it, b = (2/π) Σ, as LorSiz would be read.
void isotropic_into_harmonic(const PCR& pcr, Pattern& pattern, Refinement& refine, const Structure& structure,
                             std::size_t begin, const Coded& isotropic) {
    const bool tof = pattern.tof();
    const auto& instrument = pattern.model->instrument;
    const auto& scale = tof ? instrument.calib_d_to_tof_linear : instrument.setup_wavelength;
    const auto key = datablock_key(structure.name.value(), "structure");
    SizeCoefficient* constant = nullptr;
    for (const auto& row : pattern.model->size_coefficients) {
        if (datablock_key(row->structure_id.value(), "structure") == key &&
            (row->label.value() == "K00" || row->label.value() == "Y00")) {
            constant = row.get();
        }
    }
    if (constant == nullptr || !scale || !(scale->value.get() > 0.)) {
        pcr.fail("FullProf Y and LorSiz beside the harmonic size of phase '" + structure.name.value() +
                     "' need its K00 or Y00 term and the pattern's wavelength",
                 begin);
    }
    // FullProf's platelet SZ is a Lorentzian width per unit breadth; crysta reads the breadth.
    const double factor = 1. / crysta::size_width_per_breadth(tof, scale->value.get());
    Parameter& parameter = constant->value;
    const auto held = refine.codes.find(&parameter);
    if (held != refine.codes.end() && isotropic.code != 0.) {
        pcr.fail("FullProf varies both " + constant->label.value() + " and Y or LorSiz of phase '" +
                     structure.name.value() + "', which are one isotropic size term in EDI",
                 begin);
    }
    const Number value = added(number_of(parameter), Number(isotropic.value * factor));
    if (held != refine.codes.end()) {
        Coded kept = held->second;
        kept.value = value;
        refine.codes.erase(held);
        refine.set(parameter, kept);
    } else {
        refine.set(parameter, {value, isotropic.code, factor});
    }
}

// CW Bérar–Baldinozzi A coefficients undo a coupled sum.
bool same_profile_value(const ParameterSpec* parameter, double a, double b) {
    if (a == b) return true;
    const bool coupled = parameter == &spec::peak_asym_beba_a0 || parameter == &spec::peak_asym_beba_a1;
    return coupled && std::abs(a - b) <= 1e-9 * std::max({1., std::abs(a), std::abs(b)});
}

std::vector<Row> profile_signature(const CodedRow& width, const CodedRow& shape, const CodedRow& gamma) {
    // Preferred orientation and absorption are handled separately.
    return {width.values, width.codes, Row(shape.values.begin() + 2, shape.values.end()),
            Row(shape.codes.begin() + 2, shape.codes.end()), gamma.values, gamma.codes};
}

template <typename ReadPeak>
void import_phase_peak(const PCR& pcr, Pattern& pattern, LinkedStructure& link, Refinement& refine,
                       std::vector<Row> signature, std::size_t line, const ReadPeak& read_peak,
                       std::array<SampleTerm, 4>* sample = nullptr) {
    auto& experiment = *pattern.model;
    if (pattern.instrument_profile_rows.empty()) {
        read_peak(experiment, refine);
        pattern.instrument_profile_rows = std::move(signature);
        return;
    }
    if (pattern.instrument_profile_rows == signature) {
        link.fixed_peak_profile = experiment.linked_structures.front()->fixed_peak_profile;
        return;
    }

    BraggPdExperiment phase;
    phase.name = experiment.name.value();
    phase.experiment_type = experiment.experiment_type;
    phase.instrument = experiment.instrument;
    Refinement phase_refine;
    phase_refine.converted_automatic_groups = refine.converted_automatic_groups;
    read_peak(phase, phase_refine);
    if (phase.peak.type != experiment.peak.type) {
        pcr.fail("FullProf phases in one pattern use different peak profile families", line);
    }
    // A correction family is optional until a phase first uses it. Its missing values are fixed zero.
    for (const auto& slot : peak_resolution_slots()) {
        auto& common = experiment.peak.*slot.field;
        auto& specific = phase.peak.*slot.field;
        if (std::string_view(slot.spec->category) != "peak_correction" || bool(common) == bool(specific)) {
            continue;
        }
        auto& missing = common ? specific : common;
        Parameter zero;
        zero.spec = slot.spec;
        zero.value = 0.;
        missing = zero;
    }
    const auto source_code = [](const Refinement& source, Parameter* parameter) {
        const auto found = source.codes.find(parameter);
        return found == source.codes.end() ? Coded{parameter->value.get()} : found->second;
    };
    std::map<std::string_view, Parameter*> shared;
    for (auto* parameter : experiment.peak.parameters()) {
        shared.emplace(fullprof_phase_peak_key(*parameter->spec), parameter);
    }
    FixedPeakProfile overrides;
    for (auto* parameter : phase.peak.parameters()) {
        const auto name = fullprof_phase_peak_key(*parameter->spec);
        auto* shared_parameter = shared.at(name);
        const auto common = source_code(refine, shared_parameter);
        const auto specific = source_code(phase_refine, parameter);
        if (specific.code == common.code && specific.multiplier == common.multiplier &&
            same_profile_value(parameter->spec, specific.value, common.value)) {
            continue;
        }
        if (specific.code == 0.) {
            overrides.emplace(name, specific.value);
        } else if (common.code == 0.) {
            for (const auto& earlier : experiment.linked_structures) {
                if (earlier.get() != &link) {
                    auto profile = parse_fixed_peak_profile(earlier->fixed_peak_profile.get());
                    profile.try_emplace(std::string(name), common.value);
                    earlier->fixed_peak_profile = format_fixed_peak_profile(profile);
                }
            }
            refine.set(*shared_parameter, specific);
        } else if (const auto term = tof_sample_term_of(name);
                   sample && term && (*sample)[*term].code == 0. && independent_codewords(specific.code, common.code)) {
            // FullProf adds the sample column to this width, so the phase's own width is the shared one plus a varying
            // sample term (ADR-0096 decision 3).
            SampleTerm& own = (*sample)[*term];
            own = {{own.value + specific.value - common.value, specific.code, specific.multiplier}, shared_parameter};
        } else {
            pcr.fail("FullProf phases vary the same peak coefficient independently", line);
        }
    }
    link.fixed_peak_profile = format_fixed_peak_profile(overrides);
    refine.converted_automatic_groups = phase_refine.converted_automatic_groups;
    refine.transformed_independent_pairs.insert(refine.transformed_independent_pairs.end(),
                                                phase_refine.transformed_independent_pairs.begin(),
                                                phase_refine.transformed_independent_pairs.end());
}

std::vector<Row> cw_profile_signature(const CodedRow& width, const CodedRow& shape, const CodedRow& scale) {
    return {width.values, width.codes, shape.values, shape.codes, {scale.values[1], scale.codes[1]}};
}

std::vector<Row> classic_cw_source_signature(const PCR& pcr, std::size_t begin, std::size_t end,
                                             const CodedRow& width, const CodedRow& shape, const CodedRow& scale,
                                             double strain_model) {
    auto signature = cw_profile_signature(width, shape, scale);
    signature.push_back({Number(strain_model)});
    const int size_model = width.values.size() > 7 ? integer(width.values[7], pcr.path.string()) : 0;
    if (size_model == 1 || size_model == -1) {
        signature.push_back(fullprof_size_axis(pcr, begin, end));
    } else {
        for (const auto& names : fullprof_broadening::harmonic_lines(size_model)) {
            auto row = fullprof_size_harmonic_row(pcr, begin, end, names);
            signature.push_back(std::move(row.values));
            signature.push_back(std::move(row.codes));
        }
    }
    return signature;
}

struct MagneticType {
    std::string element;
    std::string ion;
    std::optional<crysta::MagneticRadialCoefficients> radial;
};

MagneticType magnetic_type(const PCR& pcr, const std::string& label, std::size_t source) {
    const char family = label.empty() ? '\0' : ascii_upper(label.front());
    const auto radial = family == 'J' ? fullprof_magnetic_radial(label) : std::nullopt;
    if (family != 'M' && !radial) {
        pcr.fail("Unsupported FullProf magnetic form factor " + label, source);
    }
    const std::string symbol = element(label.substr(1, label.size() - 2));
    const char charge = label.back();
    if (symbol.empty() || symbol.size() > 2 || !std::isdigit(static_cast<unsigned char>(charge)) ||
        !std::ranges::all_of(symbol, [](unsigned char c) { return std::isalpha(c); })) {
        pcr.fail("Expected a FullProf magnetic ion charge in " + label, source);
    }
    return {symbol, charge == '0' ? symbol : symbol + charge + "+", radial};
}

struct NativeMagneticType {
    std::string symbol;
    FullProfIonDeclaration ion_declaration = FullProfIonDeclaration::Explicit;
};

std::optional<NativeMagneticType> native_magnetic_type(const PCR& pcr, std::size_t line) {
    const std::string_view comment = pcr.lines[line].original_comment;
    if (!comment.starts_with(fullprof_native_type_marker)) {
        return std::nullopt;
    }
    std::istringstream input{std::string(comment.substr(fullprof_native_type_marker.size()))};
    NativeMagneticType type;
    if (!(input >> std::quoted(type.symbol)) || type.symbol.empty() ||
        type.symbol.find_first_of(" \t\n\r!#") != std::string::npos) {
        pcr.fail("Invalid native scattering type for the magnetic site", line);
    }
    std::string suffix;
    if (input >> suffix) {
        std::string extra;
        if ((suffix != "default" && suffix != "default-ion") || input >> extra) {
            pcr.fail("Invalid native scattering type for the magnetic site", line);
        }
        type.ion_declaration = suffix == "default" ? FullProfIonDeclaration::Omitted
                                                    : FullProfIonDeclaration::Defaulted;
    }
    return type;
}

void magnetic_moment(const PCR& pcr, Structure& phase, const AtomSite& site, const MagneticType& type,
                     Refinement& refine, const Row& values, const Row& codes, bool spherical, std::size_t source) {
    const auto existing = std::find_if(phase.magnetic_form_factors.begin(), phase.magnetic_form_factors.end(),
                                       [&](const auto& row) { return row->id.value() == site.type_symbol.value(); });
    const auto& magnetic = phase.magnetic.get();
    const auto prior = std::find_if(magnetic.radial_coefficients.begin(), magnetic.radial_coefficients.end(),
                                    [&](const auto& row) { return row.first == site.type_symbol.value(); });
    if (existing == phase.magnetic_form_factors.end()) {
        auto factor = std::make_shared<MagneticFormFactor>();
        factor->id = site.type_symbol.value();
        factor->ion = type.ion;
        phase.magnetic_form_factors.push_back(factor);
        if (type.radial) {
            phase.magnetic.modify([&](MagneticDescription& update) {
                update.radial_coefficients.emplace_back(site.type_symbol.value(), *type.radial);
            });
        }
    } else if ((*existing)->ion.value() != type.ion ||
               (type.radial && (prior == magnetic.radial_coefficients.end() || prior->second != *type.radial)) ||
               (!type.radial && prior != magnetic.radial_coefficients.end())) {
        pcr.fail("Magnetic ions sharing a native type must use the same form factor", source);
    }
    auto moment = std::make_shared<AtomSiteMoment>();
    moment->id = site.id.value();
    if (spherical) {
        pcr.zero(codes, 0, 3, "refinement in spherical magnetic coordinates");
        const bool along_b = values[2] == 90. && (values[1] == 90. || values[1] == 270.);
        const bool b_is_orthogonal = phase.cell.angle_alpha.value.get() == 90. &&
                                     phase.cell.angle_gamma.value.get() == 90.;
        if (along_b && b_is_orthogonal) {
            refine.set(moment->crystalaxis_y, values[1] == 90. ? values[0] : Number(-values[0]));
        } else if (!b_is_orthogonal || phase.cell.angle_beta.value.get() != 90.) {
            pcr.fail("Spherical FullProf moments require an orthogonal cell for this conversion", source);
        } else {
            const auto azimuth = values[1] * std::numbers::pi / 180.;
            const auto polar = values[2] * std::numbers::pi / 180.;
            moment->crystalaxis_x.value = values[0] * std::sin(polar) * std::cos(azimuth);
            moment->crystalaxis_y.value = values[0] * std::sin(polar) * std::sin(azimuth);
            moment->crystalaxis_z.value = values[0] * std::cos(polar);
        }
    } else {
        refine.set(moment->parameters(), values, codes);
    }
    phase.atom_site_moment.push_back(moment);
}

void add_magnetic_operation(MagneticDescription& magnetic, const std::string& operation, bool centrosymmetric) {
    magnetic.operations.emplace_back(std::to_string(magnetic.operations.size() + 1), operation);
    if (centrosymmetric) {
        magnetic.operations.emplace_back(std::to_string(magnetic.operations.size() + 1),
                                         fullprof_inverted_operator(operation));
    }
}

// The lattice points beside the origin, by the first letter of a space-group symbol (R: obverse, hexagonal axes).
const std::map<char, std::vector<std::string>>& magnetic_lattice_points() {
    static const std::map<char, std::vector<std::string>> points{
        {'P', {}},
        {'I', {"x+1/2,y+1/2,z+1/2,+1"}},
        {'F', {"x,y+1/2,z+1/2,+1", "x+1/2,y,z+1/2,+1", "x+1/2,y+1/2,z,+1"}},
        {'A', {"x,y+1/2,z+1/2,+1"}},
        {'B', {"x+1/2,y,z+1/2,+1"}},
        {'C', {"x+1/2,y+1/2,z,+1"}},
        {'R', {"x+2/3,y+1/3,z+1/3,+1", "x+1/3,y+2/3,z+2/3,+1"}}};
    return points;
}

// The lattice of a classical magnetic phase, named by the space-group symbol above its operator counts.
char classic_magnetic_lattice(const PCR& pcr, std::size_t start, std::size_t count_line) {
    auto line = count_line;
    while (line > start) {
        --line;
        if (!pcr.lines[line].text.empty()) break;
    }
    const auto& symbol = pcr.lines[line].text;
    const auto numbered = fullprof_numbered_space_group(symbol);
    const std::string& name = numbered ? numbered->name_h_m : symbol;
    const char lattice = name.empty() ? '\0' : ascii_upper(name.front());
    if (!magnetic_lattice_points().contains(lattice) || (lattice == 'R' && symbol.find(':') != std::string::npos)) {
        pcr.fail("Unsupported lattice of the magnetic phase '" + symbol +
                     "'; EDI reads P, I, F, A, B, C and R on hexagonal axes",
                 line);
    }
    return lattice;
}

// The signed operators of a classical magnetic phase and its lattice, by which FullProf repeats the listed atoms.
MagneticDescription classic_magnetic_operators(const PCR& pcr, std::size_t start, std::size_t count_line,
                                               std::size_t end) {
    const auto counts = pcr.after(count_line, end, 4);
    const int operations = integer(counts[0], pcr.path.string());
    if (operations < 1 || operations > 192 || (counts[1] != 1. && counts[1] != 2.) || counts[3] != 1.) {
        pcr.fail("Unsupported FullProf magnetic operator counts", count_line);
    }
    MagneticDescription magnetic;
    magnetic.centerings.emplace_back("1", "x,y,z,+1");
    for (const auto& point : magnetic_lattice_points().at(classic_magnetic_lattice(pcr, start, count_line))) {
        magnetic.centerings.emplace_back(std::to_string(magnetic.centerings.size() + 1), point);
    }
    auto row = pcr.next(count_line + 1, end);
    for (int operation = 0; operation < operations; ++operation) {
        row = pcr.next(row + 1, end);
        const auto spatial = words(pcr.lines[row].text);
        row = pcr.next(row + 1, end);
        const auto moment = words(pcr.lines[row].text);
        if (spatial.size() != 2 || lower(spatial[0]) != "symm" ||
            moment.size() != 2 || lower(moment[0]) != "msym") {
            pcr.fail("Expected a FullProf SYMM/MSYM operator pair", row);
        }
        const auto last_comma = moment[1].rfind(',');
        if (last_comma == std::string::npos || number(moment[1].substr(last_comma + 1), pcr.path.string()) != 0.) {
            pcr.fail("Unsupported FullProf magnetic operator phase", row);
        }
        add_magnetic_operation(magnetic,
            fullprof_signed_operator(lower(spatial[1]), lower(moment[1].substr(0, last_comma))), counts[1] == 2.);
    }
    return magnetic;
}

void classic_combined_magnetic_symmetry(const PCR& pcr, Structure& structure, std::size_t start,
                                        std::size_t end) {
    const auto counts = pcr.require("nsym cen laue magmat", start + 1, end);
    auto declaration = counts;
    while (declaration > start) {
        --declaration;
        if (!pcr.lines[declaration].text.empty()) break;
    }
    const auto& group = pcr.lines[declaration].text;
    const auto setting = fullprof_default_space_group(group);
    if (!setting || (group.front() != 'P' && group.front() != 'I')) {
        pcr.fail("Unsupported FullProf classical magnetic lattice " + group, declaration);
    }
    auto magnetic = classic_magnetic_operators(pcr, start, counts, end);
    magnetic.parent.name_h_m_alt = setting->name_h_m;
    magnetic.parent.it_number = std::to_string(setting->it_number);
    if (!setting->coord_system_code.empty())
        magnetic.parent.reference_setting = std::to_string(setting->it_number) + ":" + setting->coord_system_code;
    assign_space_group_setting(structure.space_group, *setting, true);
    structure.magnetic = std::move(magnetic);
}

std::optional<SpaceGroupSettingName> fullprof_space_group(std::string& symbol) {
    std::string origin;
    if (const auto suffix = symbol.find(':'); suffix != std::string::npos) {
        origin = lower(trim(std::string_view(symbol).substr(suffix + 1)));
        symbol = trim(std::string_view(symbol).substr(0, suffix));
    }
    // FullProf also takes the group's number, which names its standard setting (fp2k 8.50 reports the number).
    auto setting = fullprof_numbered_space_group(symbol);
    if (!setting) setting = fullprof_default_space_group(symbol);
    if (setting && !origin.empty()) {
        auto code = setting->coord_system_code;
        if ((origin == "1" || origin == "2") && (code.starts_with('1') || code.starts_with('2'))) {
            code.front() = origin.front();
        } else {
            code = origin;
        }
        setting = space_group_setting_for_code(setting->it_number, code);
    }
    return setting;
}

// The lines naming a magnetic phase's group: its BNS number, the transform to the BNS standard and the parent group.
struct MagneticGroupLines {
    std::string bns;
    std::string bns_transform = "a,b,c;0,0,0";
    crysta::ParentSpaceGroup parent;
    std::vector<std::pair<std::string, std::string>> waves;
};

MagneticGroupLines magnetic_group_lines(const PCR& pcr, std::size_t start, std::size_t end) {
    MagneticGroupLines out;
    std::string& bns = out.bns;
    std::string& bns_transform = out.bns_transform;
    crysta::ParentSpaceGroup& parent = out.parent;
    bool record_started = false;
    bool transform_seen = false;
    for (std::size_t i = start; i < end; ++i) {
        const std::string_view comment = pcr.lines[i].original_comment;
        if (comment.starts_with(fullprof_parent_record_marker)) {
            std::istringstream input{std::string(comment.substr(fullprof_parent_record_marker.size()))};
            std::string line;
            if (!(input >> std::quoted(line)) || !(input >> std::ws).eof()) {
                pcr.fail("Invalid Edi magnetic parent record", i);
            }
            if (record_started) {
                parent.reference_structure += '\n';
            }
            record_started = true;
            parent.reference_structure += line;
        } else if (comment.starts_with(fullprof_parent_transform_marker)) {
            std::istringstream input{std::string(comment.substr(fullprof_parent_transform_marker.size()))};
            if (transform_seen || !(input >> std::quoted(parent.transform_pp_abc)) ||
                !(input >> std::ws).eof()) {
                pcr.fail("Invalid or repeated Edi parent setting transform", i);
            }
            transform_seen = true;
        } else if (comment.starts_with(fullprof_wave_marker)) {
            std::istringstream input{std::string(comment.substr(fullprof_wave_marker.size()))};
            std::string id, wave;
            if (!(input >> std::quoted(id) >> std::quoted(wave)) || id.empty() ||
                !(input >> std::ws).eof() ||
                std::ranges::any_of(out.waves, [&](const auto& row) { return row.first == id; })) {
                pcr.fail("Invalid or repeated Edi propagation vector", i);
            }
            try {
                (void)crysta::read_propagation_vector(wave, id);
            } catch (const std::invalid_argument& error) {
                pcr.fail(error.what(), i);
            }
            out.waves.emplace_back(std::move(id), std::move(wave));
        }
        const auto& line = pcr.lines[i].text;
        const auto marker = lower(line).find("number:");
        if (marker != std::string::npos && !lower(line).starts_with("parent")) {
            const auto fields = words(std::string_view(line).substr(marker + 7));
            if (!fields.empty()) {
                bns = fields[0];
            }
        }
        const auto transform = line.find(':');
        if (lower(line).starts_with("transform to standard:") && transform != std::string::npos) {
            bns_transform = trim(std::string_view(line).substr(transform + 1));
        } else if (lower(line).starts_with("transform from parent:") && transform != std::string::npos) {
            parent.child_transform_pp_abc = trim(std::string_view(line).substr(transform + 1));
        } else if (lower(line).starts_with("parent space group:")) {
            const auto number_at = lower(line).find("it_number:");
            if (number_at != std::string::npos) {
                parent.name_h_m_alt = trim(std::string_view(line).substr(transform + 1, number_at - transform - 1));
                parent.it_number = trim(std::string_view(line).substr(number_at + 10));
                const bool qualified = parent.name_h_m_alt.find(':') != std::string::npos;
                const auto setting = fullprof_space_group(parent.name_h_m_alt);
                if (qualified && (!setting || std::to_string(setting->it_number) != parent.it_number)) {
                    pcr.fail("Unsupported FullProf parent space-group setting", i);
                }
                // A name without its origin choice is read by the operations below, not by today's default.
                const bool two_origins = setting && (setting->coord_system_code.starts_with('1') ||
                                                     setting->coord_system_code.starts_with('2'));
                const bool told = qualified || !two_origins;
                if (told && setting && std::to_string(setting->it_number) == parent.it_number &&
                    !setting->coord_system_code.empty()) {
                    parent.reference_setting = parent.it_number + ":" + setting->coord_system_code;
                }
            }
        }
    }
    if (record_started) {
        if (parent.reference_structure.empty()) {
            pcr.fail("Empty Edi magnetic parent record", start);
        }
        try {
            crysta::validate_magnetic_parent_reference(parent);
        } catch (const std::invalid_argument& error) {
            pcr.fail(error.what(), start);
        }
    }
    return out;
}

// The family setting of BNS number `bns` as the structure's space group and the table's names as its group's, or the
// group left undeclared (P 1) for a number of 0.
void declare_magnetic_group(const PCR& pcr, Structure& structure, MagneticDescription& magnetic, const std::string& bns,
                            std::size_t line) {
    if (bns.empty() || bns == "0.0") {
        structure.space_group.name_h_m = "P 1";
        magnetic.space_group_declared = false;
        return;
    }
    const auto separator = bns.find('.');
    if (separator == std::string::npos) {
        pcr.fail("Invalid FullProf magnetic BNS number", line);
    }
    const auto family = integer(number(bns.substr(0, separator), pcr.path.string()), pcr.path.string());
    const auto setting = space_group_setting_for_number(family);
    if (!setting) {
        pcr.fail("Unknown FullProf magnetic family " + bns, line);
    }
    assign_space_group_setting(structure.space_group, *setting, true);
    magnetic.group = fullprof_magnetic_group(bns);
    // A .pcr gives the BNS number only: its names come from the table (edi ADR-0118).
    magnetic.derived.set_names(magnetic.group);
    magnetic.derived.number_bns.clear();
}

// A phase with Jbt=-6 names its group and setting only; FullProf takes the operators from its database, and so does
// the import, from crysta's table (FullProf news, 9 January 2017).
void database_magnetic_symmetry(const PCR& pcr, Structure& structure, std::size_t start, std::size_t end) {
    const MagneticGroupLines lines = magnetic_group_lines(pcr, start, end);
    if (lines.bns.empty() || lines.bns == "0.0") {
        pcr.fail("A FullProf phase with Jbt=-6 needs its magnetic space group's BNS number", start);
    }
    MagneticDescription magnetic;
    declare_magnetic_group(pcr, structure, magnetic, lines.bns, start);
    magnetic.transforms.push_back({"1", {lines.bns_transform, "BNS"}});
    magnetic.parent = lines.parent;
    magnetic.propagation_vectors = lines.waves;
    magnetic.centerings.emplace_back("1", "x,y,z,+1");
    try {
        for (const std::string& operation : fullprof_magnetic_operations(lines.bns, lines.bns_transform)) {
            add_magnetic_operation(magnetic, operation, false);
        }
    } catch (const std::invalid_argument& error) {
        pcr.fail("FullProf magnetic group " + lines.bns + " in setting " + lines.bns_transform + ": " + error.what(),
                 start);
    }
    state_older_settings(magnetic);
    structure.magnetic = std::move(magnetic);
}

void combined_magnetic_symmetry(const PCR& pcr, Structure& structure, std::size_t start, std::size_t end) {
    const auto counts_line = pcr.require("nsym cen n_clat n_ant", start, end);
    const auto counts = pcr.after(counts_line, end, 4);
    const auto count = integer(counts[0], pcr.path.string());
    const int centering = integer(counts[2], pcr.path.string());
    const int anti_centering = integer(counts[3], pcr.path.string());
    if (count < 1 || count > 192 || (counts[1] != 0. && counts[1] != 1. && counts[1] != 2.) ||
        centering < 0 || centering > 4 || anti_centering < 0 || anti_centering > 4) {
        pcr.fail("Unsupported FullProf magnetic centring or inversion layout", counts_line);
    }
    const MagneticGroupLines lines = magnetic_group_lines(pcr, start, counts_line);
    const std::string& bns_transform = lines.bns_transform;
    MagneticDescription magnetic;
    declare_magnetic_group(pcr, structure, magnetic, lines.bns, start);
    magnetic.transforms.push_back({"1", {bns_transform, "BNS"}});
    magnetic.parent = lines.parent;
    magnetic.propagation_vectors = lines.waves;
    magnetic.centerings.emplace_back("1", "x,y,z,+1");
    auto row = pcr.next(counts_line + 1, end);
    for (int i = 0; i < centering + anti_centering; ++i) {
        row = pcr.next(row + 1, end);
        const auto coordinates = pcr.row(row, 3);
        std::string operation;
        for (std::size_t coordinate = 0; coordinate < 3; ++coordinate) {
            if (!operation.empty()) {
                operation += ',';
            }
            operation += "xyz"[coordinate];
            const double translation = coordinates[coordinate] - std::floor(coordinates[coordinate]);
            if (translation != 0.) {
                operation += '+' + number_text(translation);
            }
        }
        magnetic.centerings.emplace_back(std::to_string(magnetic.centerings.size() + 1),
                                         operation + (i < centering ? ",+1" : ",-1"));
    }
    for (int i = 0; i < count; ++i) {
        row = pcr.next(row + 1, end);
        const auto fields = words(pcr.lines[row].text);
        if (fields.size() != 2 || fields[1].find(',') == std::string::npos) {
            pcr.fail("Invalid FullProf signed magnetic operation", row);
        }
        add_magnetic_operation(magnetic, fields[1], counts[1] == 2.);
    }
    state_older_settings(magnetic);
    if (!bns_transform_consistent(magnetic)) {
        pcr.fail("FullProf magnetic group operators disagree with its BNS setting", counts_line);
    }
    structure.magnetic = std::move(magnetic);
}

// One reflection list (Irf=1) of a magnetic Le Bail phase: h, k, l and multiplicity per line, for
// one pattern.
struct ReflectionList {
    std::string structure;
    std::size_t pattern = 0;
    fs::path file;
    std::size_t line = 0;
    std::vector<std::array<int, 4>> rows;
};

// The CODFILn.hkl layout for Irf=1 (FullProf manual): two title lines, then h k l m in free
// format.
std::vector<std::array<int, 4>> reflection_rows(const PCR& pcr, const fs::path& file,
                                                const std::string& phase, std::size_t line) {
    std::error_code error;
    if (!fs::is_regular_file(file, error)) {
        pcr.fail("Missing FullProf reflection list " + file.filename().string() + " of phase '" +
                     phase + "' (Irf=1)",
                 line);
    }
    std::ifstream in(file);
    in.imbue(std::locale::classic());
    std::vector<std::array<int, 4>> rows;
    std::size_t number = 0;
    for (std::string text; std::getline(in, text);) {
        if (++number <= 2 || trim(text).empty()) {
            continue;
        }
        const auto fields = words(text);
        const auto where = file.string() + ":" + std::to_string(number);
        std::array<int, 4> row{};
        bool valid = fields.size() >= 4;
        for (std::size_t i = 0; valid && i < row.size(); ++i) {
            const auto value = detail::fullprof_integer(fields[i]);
            valid = value.has_value();
            if (valid) row[i] = *value;
        }
        if (!valid || row[3] < 1 || (row[0] == 0 && row[1] == 0 && row[2] == 0)) {
            throw IoError(
                where +
                ": expected h k l and a positive multiplicity in a FullProf reflection list");
        }
        rows.push_back(row);
    }
    if (in.bad()) {
        throw IoError("Could not finish reading the FullProf reflection list " + file.string());
    }
    if (rows.empty()) {
        pcr.fail("The FullProf reflection list " + file.filename().string() + " of phase '" +
                     phase + "' lists no reflections",
                 line);
    }
    return rows;
}

// The intensity file of a Jbt=3 phase (Irf=2): two title lines, then h k l, multiplicity and the
// integrated intensity per reflection. FullProf's integrated intensity carries the multiplicity and
// the Lorentz-polarisation factor (its manual, eq. 3.2), 1 / (2 sin^2(theta) cos(theta)) for a
// neutron pattern without a monochromator term (eq. 3.26). EDI's held row is |F|^2 with those
// factors divided out, at the reflection's angle in the phase's starting cell. Each row is keyed by
// its orbit.
void held_intensities(const PCR& pcr, const fs::path& file, const Structure& structure,
                      const Pattern& pattern, std::size_t line) {
    const auto& name = structure.name.value();
    BraggPdExperiment& experiment = *pattern.model;
    const auto& wavelength = experiment.instrument.setup_wavelength;
    if (pattern.tof() || pattern.xray() || pattern.polarization_model != 0 || !wavelength ||
        !(wavelength->value.get() > 0.)) {
        pcr.fail("FullProf profile matching with constant relative intensities (Jbt=3) is read for a "
                 "constant-wavelength neutron pattern with Ilo=0",
                 line);
    }
    const double lambda = wavelength->value.get();
    const auto& cell = structure.cell;
    const double degree = std::numbers::pi / 180.;
    const std::array<double, 3> lengths{cell.length_a.value.get(), cell.length_b.value.get(),
                                        cell.length_c.value.get()};
    const std::array<double, 3> cosines{std::cos(cell.angle_alpha.value.get() * degree),
                                        std::cos(cell.angle_beta.value.get() * degree),
                                        std::cos(cell.angle_gamma.value.get() * degree)};
    // 1/d^2 from the inverse of the direct metric tensor.
    const double g11 = lengths[0] * lengths[0], g22 = lengths[1] * lengths[1], g33 = lengths[2] * lengths[2];
    const double g12 = lengths[0] * lengths[1] * cosines[2], g13 = lengths[0] * lengths[2] * cosines[1],
                 g23 = lengths[1] * lengths[2] * cosines[0];
    const double det = g11 * (g22 * g33 - g23 * g23) - g12 * (g12 * g33 - g23 * g13) + g13 * (g12 * g23 - g22 * g13);
    const auto inverse_d_squared = [&](const std::array<int, 3>& hkl) {
        const std::array<double, 3> h{static_cast<double>(hkl[0]), static_cast<double>(hkl[1]),
                                      static_cast<double>(hkl[2])};
        const double i11 = g22 * g33 - g23 * g23, i22 = g11 * g33 - g13 * g13, i33 = g11 * g22 - g12 * g12;
        const double i12 = g13 * g23 - g12 * g33, i13 = g12 * g23 - g13 * g22, i23 = g12 * g13 - g11 * g23;
        return (i11 * h[0] * h[0] + i22 * h[1] * h[1] + i33 * h[2] * h[2] + 2. * i12 * h[0] * h[1] +
                2. * i13 * h[0] * h[2] + 2. * i23 * h[1] * h[2]) / det;
    };
    std::error_code error;
    if (!fs::is_regular_file(file, error)) {
        pcr.fail("Missing FullProf intensity file " + file.filename().string() + " of phase '" + name + "' (Irf=2)",
                 line);
    }
    std::ifstream in(file);
    in.imbue(std::locale::classic());
    std::vector<std::array<int, 3>> hkls;
    std::vector<double> values;
    std::size_t number_of_line = 0;
    for (std::string text; std::getline(in, text);) {
        if (++number_of_line <= 2 || trim(text).empty()) {
            continue;
        }
        const auto fields = words(text);
        const auto where = file.string() + ":" + std::to_string(number_of_line);
        std::array<int, 4> row{};
        bool valid = fields.size() >= 5;
        for (std::size_t i = 0; valid && i < row.size(); ++i) {
            const auto [end, result] = std::from_chars(fields[i].data(), fields[i].data() + fields[i].size(), row[i]);
            valid = result == std::errc{} && end == fields[i].data() + fields[i].size();
        }
        if (!valid || row[3] < 1 || (row[0] == 0 && row[1] == 0 && row[2] == 0)) {
            throw IoError(where + ": expected h k l, a positive multiplicity and an intensity in a FullProf intensity file");
        }
        const double f_squared = number(std::string(fields[4]), where);
        if (!std::isfinite(f_squared) || f_squared < 0.) {
            throw IoError(where + ": expected an intensity of at least 0 in a FullProf intensity file");
        }
        const std::array<int, 3> hkl{row[0], row[1], row[2]};
        const double sin_theta = lambda * std::sqrt(inverse_d_squared(hkl)) / 2.;
        if (!(det > 0.) || !(sin_theta > 0.) || sin_theta >= 1.) {
            throw IoError(where + ": the reflection has no diffraction angle in the phase's cell at the pattern's wavelength");
        }
        const double cos_theta = std::sqrt(1. - sin_theta * sin_theta);
        hkls.push_back(hkl);
        values.push_back(f_squared * 2. * sin_theta * sin_theta * cos_theta / row[3]);
    }
    if (in.bad()) {
        throw IoError("Could not finish reading the FullProf intensity file " + file.string());
    }
    if (hkls.empty()) {
        pcr.fail("The FullProf intensity file " + file.filename().string() + " of phase '" + name +
                     "' lists no reflections",
                 line);
    }
    const auto keys = extracted_intensity_keys(structure, hkls);
    std::vector<std::shared_ptr<ExtractedIntensity>> rows;
    for (const auto& held : experiment.extracted_intensities) {
        rows.push_back(held);
    }
    for (std::size_t i = 0; i < keys.size(); ++i) {
        if (std::find(keys.begin(), keys.begin() + static_cast<std::ptrdiff_t>(i), keys[i]) !=
            keys.begin() + static_cast<std::ptrdiff_t>(i)) {
            pcr.fail("The FullProf intensity file " + file.filename().string() + " of phase '" + name +
                         "' lists one reflection orbit twice",
                     line);
        }
        auto row = std::make_shared<ExtractedIntensity>();
        row->structure_id = name;
        row->index_h = keys[i][0];
        row->index_k = keys[i][1];
        row->index_l = keys[i][2];
        row->f_squared.value = values[i];
        rows.push_back(std::move(row));
    }
    experiment.extracted_intensities.assign(std::move(rows));
}

// The magnetic group EDI writes as comment lines beside a reflection list, read as the magnetic
// Rietveld block is.
void listed_magnetic_group(const PCR& pcr, Structure& structure, std::size_t start,
                           std::size_t end) {
    std::vector<std::pair<std::string, std::size_t>> raw;
    for (std::size_t i = start; i < end; ++i) {
        const auto& comment = pcr.lines[i].original_comment;
        if (pcr.lines[i].text.empty() && comment.starts_with(fullprof_listed_group_marker)) {
            raw.emplace_back(comment.substr(fullprof_listed_group_marker.size()),
                             pcr.lines[i].number);
        }
    }
    if (raw.empty()) {
        // Without it the list could hold reflections no group EDI can build gives, which a fit
        // would drop.
        pcr.fail("FullProf reflection list (Irf=1) of phase '" + structure.name.value() +
                     "' without the magnetic group EDI writes beside it: EDI generates "
                     "reflections from symmetry",
                 start);
    }
    const auto family = structure.space_group;
    combined_magnetic_symmetry(PCR(pcr.path, raw), structure, 0, raw.size());
    if (!structure.magnetic->group.number_bns.empty() &&
        space_group_it_number(structure.space_group) != space_group_it_number(family)) {
        pcr.fail("The magnetic group of phase '" + structure.name.value() +
                     "' disagrees with its space group",
                 start);
    }
}

// A listed phase is rebuilt from its magnetic group, so crysta's reflections for it in each
// pattern must be the listed ones with the same multiplicities; an edited list, or one for another
// group, is refused rather than replaced.
void check_reflection_lists(const PCR& pcr, const Project& project,
                            const std::vector<Pattern>& patterns,
                            const std::vector<ReflectionList>& lists) {
    if (lists.empty()) {
        return;
    }
    auto probe = project;
    probe.calculate(DueEstimates::Defer);
    for (const auto& list : lists) {
        const auto key = datablock_key(list.structure, "structure");
        std::size_t index = 0;
        while (index < project.experiments.size() &&
               project.experiments[index] != patterns[list.pattern].model) {
            ++index;
        }
        const auto held = std::find_if(
            probe.structures.begin(), probe.structures.end(), [&](const auto& structure) {
                return datablock_key(structure->name.value(), "structure") == key;
            });
        if (index == project.experiments.size() || held == probe.structures.end()) {
            continue;
        }
        const auto& refln = probe.experiments[index]->refln;
        std::set<std::array<int, 3>> generated;
        for (std::size_t row = 0; row < refln.size(); ++row) {
            if (datablock_key(refln.structure_id[row], "structure") == key) {
                generated.insert({refln.index_h[row], refln.index_k[row], refln.index_l[row]});
            }
        }
        std::vector<std::array<int, 3>> hkls;
        hkls.reserve(list.rows.size());
        for (const auto& row : list.rows) {
            hkls.push_back({row[0], row[1], row[2]});
        }
        const std::set<std::array<int, 3>> listed(hkls.begin(), hkls.end());
        const auto text = [](const std::array<int, 3>& hkl) {
            return std::to_string(hkl[0]) + " " + std::to_string(hkl[1]) + " " +
                   std::to_string(hkl[2]);
        };
        const auto where = list.file.filename().string() + " of phase '" + list.structure + "'";
        if (listed.size() != hkls.size()) {
            pcr.fail("The FullProf reflection list " + where + " gives a reflection twice",
                     list.line);
        }
        for (const auto& hkl : listed) {
            if (!generated.contains(hkl)) {
                pcr.fail("The FullProf reflection list " + where + " gives " + text(hkl) +
                             ", which its magnetic group does not generate in the pattern's range",
                         list.line);
            }
        }
        for (const auto& hkl : generated) {
            if (!listed.contains(hkl)) {
                pcr.fail("The FullProf reflection list " + where + " leaves out " + text(hkl) +
                             ", which its magnetic group generates in the pattern's range",
                         list.line);
            }
        }
        const auto multiplicities = fullprof_orbit_multiplicities(**held, hkls);
        for (std::size_t i = 0; i < hkls.size(); ++i) {
            if (multiplicities[i] != list.rows[i][3]) {
                pcr.fail("The FullProf reflection list " + where + " gives " + text(hkls[i]) +
                             " the multiplicity " + std::to_string(list.rows[i][3]) +
                             " where its magnetic group gives " +
                             std::to_string(multiplicities[i]),
                         list.line);
            }
        }
    }
}

// One mode of a FullProf mode phase (Jbt=6 or -6, FullProf news 2008 and 2017): its amplitude line and the vector it
// gives each listed atom, Coeff times (Vx, Vy, Vz) or (Mx, My, Mz).
struct FullProfMode {
    std::string name;
    std::string irrep;
    Coded amplitude;
    std::vector<std::pair<std::string, std::array<double, 3>>> vectors;
};

std::vector<FullProfMode> fullprof_modes(const PCR& pcr, std::string_view vectors_key, std::string_view amplitudes_key,
                                         std::size_t start, std::size_t end) {
    const auto section = [&](std::string_view key) {
        for (std::size_t i = start; i < end; ++i) {
            const auto fields = words(pcr.lines[i].text);
            if (!fields.empty() && lower(fields[0]) == lower(std::string(key))) {
                if (fields.size() < 2) {
                    pcr.fail("Missing FullProf " + std::string(key) + " count", i);
                }
                return std::pair{i, integer(number(fields[1], pcr.path.string()), pcr.path.string())};
            }
        }
        return std::pair{end, 0};
    };
    const auto [vector_line, vector_count] = section(vectors_key);
    const auto [amplitude_line, amplitude_count] = section(amplitudes_key);
    if ((vector_line == end) != (amplitude_line == end)) {
        pcr.fail("FullProf " + std::string(vectors_key) + " and " + std::string(amplitudes_key) + " come together",
                 std::min(vector_line, amplitude_line));
    }
    std::vector<FullProfMode> modes;
    if (vector_line == end) {
        return modes;
    }
    if (amplitude_count < 1 || vector_count < amplitude_count) {
        pcr.fail("Invalid FullProf mode counts", amplitude_line);
    }
    modes.resize(static_cast<std::size_t>(amplitude_count));
    auto row = vector_line;
    for (int i = 0; i < vector_count; ++i) {
        row = pcr.next(row + 1, end);
        const auto fields = words(pcr.lines[row].text);
        if (fields.size() < 7) {
            pcr.fail("Incomplete FullProf mode vector", row);
        }
        const auto values = numbers(Words(fields.begin() + 3, fields.begin() + 7), pcr.path.string());
        const int mode = integer(number(fields[0], pcr.path.string()), pcr.path.string());
        if (mode < 1 || mode > amplitude_count) {
            pcr.fail("FullProf mode vector names mode " + fields[0], row);
        }
        auto& target = modes[static_cast<std::size_t>(mode - 1)];
        if (!target.irrep.empty() && target.irrep != fields[2]) {
            pcr.fail("FullProf mode " + fields[0] + " lists two irreps", row);
        }
        target.irrep = fields[2];
        target.vectors.emplace_back(fields[1], std::array{values[3] * values[0], values[3] * values[1],
                                                          values[3] * values[2]});
    }
    row = amplitude_line;
    for (auto& mode : modes) {
        row = pcr.next(row + 1, end);
        auto fields = words(pcr.lines[row].text);
        if (!fields.empty() && lower(fields[0]) == "max_amplitude") {
            row = pcr.next(row + 1, end);
            fields = words(pcr.lines[row].text);
        }
        if (fields.size() < 3) {
            pcr.fail("Incomplete FullProf mode amplitude", row);
        }
        const auto values = numbers(Words(fields.begin() + 1, fields.begin() + 3), pcr.path.string());
        mode.name = fields[0];
        mode.amplitude = {values[0], pcr.refinement_enabled ? values[1] : 0.};
        if (mode.vectors.empty()) {
            pcr.fail("FullProf mode " + mode.name + " has no vectors", row);
        }
    }
    return modes;
}

// A FullProf mode phase's families as ISODISTORT writes them, so crysta reads them as it does an ISODISTORT file. A
// mode's amplitude is FullProf's times the Cartesian length its vectors give over every site of the cell, ISODISTORT's
// normalisation; its norm and matrix give the same coordinate or moment shift per FullProf amplitude. A magnetic mode's
// vectors are FullProf's unitary ones, each atom's (Coeff Mx a_ref, Coeff My b_ref, Coeff Mz c_ref) made unit length,
// and its moment scales with the cell, as FullProf's own output prints it.
struct ModeFamilies {
    std::string text;
    std::vector<std::pair<std::string, Coded>> amplitudes;  // the row id and its amplitude
};

// The site a mode vector names.
AtomSite& mode_atom_site(const PCR& pcr, const Structure& structure, const std::string& id, std::size_t line) {
    for (const auto& site : structure.atom_sites) {
        if (site->id.value() == id) {
            return *site;
        }
    }
    pcr.fail("FullProf mode vector names unknown atom " + id, line);
}

// The k point a mode's label names; one away from Gamma becomes the structure's propagation vector.
std::string mode_k_point(const PCR& pcr, Structure& structure, const FullProfMode& mode, bool letter_names,
                         const std::string& point_k, std::size_t start) {
    const std::string bare = mode.irrep.starts_with('m') ? mode.irrep.substr(1) : mode.irrep;
    std::string k = bare.starts_with("GM") ? "0,0,0" : point_k;
    if (k.empty() && letter_names) {
        // A nuclear mode phase gives no parent or transform: its labels name the k point by the irrep's letter.
        for (const char c : bare) {
            if (std::isalpha(static_cast<unsigned char>(c)) == 0) break;
            k += c;
        }
    }
    if (k.empty()) {
        pcr.fail("FullProf mode " + mode.name + " needs a propagation vector the parent transform does not give",
                 start);
    }
    // A mode away from Gamma gives the structure its propagation vector, as an ISODISTORT file declares it (a
    // k named by its letter alone is no vector).
    if (k != "0,0,0" && k.find(',') != std::string::npos && structure.magnetic->propagation_vectors.empty()) {
        structure.magnetic.modify([&k](MagneticDescription& held) { held.propagation_vectors.emplace_back("1", k); });
    }
    return k;
}

// The vector a mode gives an atom at the place the structure holds it, a moment's made unit length.
std::array<double, 3> placed_mode_vector(const PCR& pcr, const FullProfMode& mode, const std::string& id,
                                         const std::array<double, 3>& listed, bool moments,
                                         const std::array<double, 3>& reference_cell,
                                         const std::map<std::string, std::array<int, 9>>& site_rotations,
                                         std::size_t start) {
    constexpr std::array<int, 9> identity{1, 0, 0, 0, 1, 0, 0, 0, 1};
    // A site placed at its Wyckoff representative R x + t moves by R times FullProf's vector.
    std::array<double, 3> raw = listed;
    const auto rotation = site_rotations.find(id);
    if (rotation != site_rotations.end() && rotation->second != identity) {
        if (moments) {
            pcr.fail("FullProf magnetic mode site image changes the moment's axes", start);
        }
        for (std::size_t axis = 0; axis < 3; ++axis) {
            raw[axis] = 0.;
            for (std::size_t j = 0; j < 3; ++j) {
                raw[axis] += rotation->second[axis * 3 + j] * listed[j];
            }
        }
    }
    std::array<double, 3> vector = raw;
    if (moments) {
        double unit = 0.;
        for (std::size_t axis = 0; axis < 3; ++axis) unit += std::pow(raw[axis] * reference_cell[axis], 2);
        unit = std::sqrt(unit);
        if (unit == 0.) {
            pcr.fail("FullProf magnetic mode " + mode.name + " has a zero vector", start);
        }
        for (std::size_t axis = 0; axis < 3; ++axis) vector[axis] = raw[axis] / unit;
    }
    return vector;
}

// A mode as ISODISTORT's column.
struct ModeColumn {
    double amplitude = 0.;
    double norm = 0.;
    std::vector<std::pair<std::size_t, double>> entries;  // (delta row, matrix value)
};

// Adds what a mode shifts, the deltas it is the first to move, and its matrix entries.
void add_mode_entries(const FullProfMode& mode,
                      const std::vector<std::pair<std::string, std::array<double, 3>>>& lattice, double scale,
                      bool moments, std::vector<std::string>& deltas,
                      std::map<std::string, std::array<double, 3>>& shifts, ModeColumn& column) {
    for (const auto& [id, vector] : lattice) {
        auto& shift = shifts[id];
        for (std::size_t axis = 0; axis < 3; ++axis) {
            if (vector[axis] == 0.) continue;
            shift[axis] += mode.amplitude.value * vector[axis];
            const std::string delta = id + "_" + (moments ? "dm" : "d") + "xyz"[axis];
            auto found = std::find(deltas.begin(), deltas.end(), delta);
            if (found == deltas.end()) found = deltas.insert(deltas.end(), delta);
            column.entries.emplace_back(static_cast<std::size_t>(found - deltas.begin()), vector[axis] * scale);
        }
    }
}

void write_mode_deltas(std::ostream& text, const std::vector<std::string>& deltas,
                       const std::map<std::string, std::array<double, 3>>& shifts, bool moments) {
    const std::string delta_kind = moments ? "deltamoment" : "deltacoordinate";
    text << "loop_\n_iso_" << delta_kind << "_ID\n_iso_" << delta_kind << "_label\n_iso_" << delta_kind
         << "_value\n";
    for (std::size_t row = 0; row < deltas.size(); ++row) {
        const auto& delta = deltas[row];
        const auto axis = static_cast<std::size_t>(delta.back() - 'x');
        const std::string id = delta.substr(0, delta.rfind('_'));
        text << row + 1 << " " << delta << " " << number_text(shifts.at(id)[axis]) << "\n";
    }
}

// Each coordinate or moment as its reference value plus the delta that moves it.
void write_mode_references(std::ostream& text, const Structure& structure, const std::vector<std::string>& deltas,
                           bool moments) {
    text << "loop_\n_iso_" << (moments ? "moment" : "coordinate") << "_label\n_iso_"
         << (moments ? "moment" : "coordinate") << "_formula\n";
    for (const auto& site : structure.atom_sites) {
        const auto coordinates = site->parameters();
        for (std::size_t axis = 0; axis < 3; ++axis) {
            const std::string delta = site->id.value() + "_" + (moments ? "dm" : "d") + "xyz"[axis];
            const bool moved = std::find(deltas.begin(), deltas.end(), delta) != deltas.end();
            const std::string start_value = moments ? "0" : number_text(coordinates[axis]->value.get());
            text << site->id.value() << "_" << (moments ? "m" : "") << "xyz"[axis] << " \"" << start_value
                 << (moved ? " + " + delta : "") << "\"\n";
        }
    }
}

void write_mode_matrix(std::ostream& text, const std::vector<ModeColumn>& columns, const std::string& kind) {
    text << "loop_\n_iso_" << kind << "modematrix_row\n_iso_" << kind << "modematrix_col\n_iso_" << kind
         << "modematrix_value\n";
    for (std::size_t i = 0; i < columns.size(); ++i) {
        for (const auto& [row, value] : columns[i].entries) {
            text << row + 1 << " " << i + 1 << " " << number_text(value) << "\n";
        }
    }
}

// The structure shows what the amplitudes give: the reference coordinates shifted, the moments set.
void apply_mode_shifts(const PCR& pcr, Structure& structure, const std::map<std::string, std::array<double, 3>>& shifts,
                       bool moments, const std::array<double, 3>& cell, std::size_t start) {
    for (const auto& [id, shift] : shifts) {
        AtomSite& site = mode_atom_site(pcr, structure, id, start);
        if (moments) {
            const auto moment = std::find_if(structure.atom_site_moment.begin(), structure.atom_site_moment.end(),
                                             [&](const auto& row) { return row->id.value() == id; });
            if (moment == structure.atom_site_moment.end()) {
                pcr.fail("FullProf magnetic mode moves atom " + id + ", which carries no moment", start);
            }
            const auto components = (*moment)->parameters();
            for (std::size_t axis = 0; axis < 3; ++axis) components[axis]->value = shift[axis] * cell[axis];
        } else {
            const auto coordinates = site.parameters();
            for (std::size_t axis = 0; axis < 3; ++axis) {
                coordinates[axis]->value = coordinates[axis]->value.get() + shift[axis];
            }
        }
    }
}

ModeFamilies fullprof_mode_families(const PCR& pcr, Structure& structure, std::size_t start, std::size_t end,
                                    const std::array<double, 3>& reference_cell,
                                    const std::map<std::string, std::array<int, 9>>& site_rotations) {
    const auto displacive = fullprof_modes(pcr, "V_MODES", "A_MODES", start, end);
    const auto magnetic = fullprof_modes(pcr, "M_MODES", "MA_MODES", start, end);
    ModeFamilies out;
    if (displacive.empty() && magnetic.empty()) {
        return out;
    }
    const std::array<double, 3> cell{structure.cell.length_a.value.get(), structure.cell.length_b.value.get(),
                                     structure.cell.length_c.value.get()};
    if (structure.cell.angle_alpha.value.get() != 90. || structure.cell.angle_beta.value.get() != 90. ||
        structure.cell.angle_gamma.value.get() != 90.) {
        pcr.fail("EDI reads FullProf symmetry modes in an orthogonal cell", start);
    }
    const auto parent = magnetic_parent_setting(structure);
    std::string parent_name = parent ? parent->name_h_m : "P1";
    std::erase(parent_name, ' ');
    const std::string point_k = fullprof_mode_k(structure.magnetic->parent.child_transform_pp_abc);
    const auto label_of = [&](const FullProfMode& mode, const std::string& kind, std::size_t number) {
        std::string irrep = mode.irrep;
        const std::string k = mode_k_point(pcr, structure, mode, kind != "mag" && !parent, point_k, start);
        const std::string site = mode.vectors.front().first;
        const auto cut = site.rfind('_');
        const std::string orbit = cut == std::string::npos ? site : site.substr(0, cut);
        const AtomSite& first = mode_atom_site(pcr, structure, site, start);
        // The label is the parent's, so its letter is too: Pnma's 4c can be 8e of the magnetic group.
        const std::string letter = parent ? magnetic_parent_letter(structure, first) : first.wyckoff_letter.value();
        return parent_name + "[" + k + "]" + irrep + "(a)[" + orbit + ":" + letter + ":" + kind +
               "]" + (kind == "mag" ? "m" : "d") + std::to_string(number) + "(a)";
    };
    const auto multiplicity = [&](const std::string& id) {
        const auto geometry = fullprof_site_geometry(structure, mode_atom_site(pcr, structure, id, start));
        return static_cast<double>(geometry.site_multiplicity);
    };
    // The deltas a family moves, in first-listed order, and each mode as ISODISTORT's column.
    const auto family = [&](const std::vector<FullProfMode>& modes, bool moments, std::vector<std::string>& deltas,
                            std::map<std::string, std::array<double, 3>>& shifts) {
        std::vector<ModeColumn> columns;
        for (const auto& mode : modes) {
            ModeColumn column;
            double length = 0.;
            double scale = 0.;
            std::vector<std::pair<std::string, std::array<double, 3>>> lattice;
            for (const auto& [id, listed] : mode.vectors) {
                const auto vector =
                    placed_mode_vector(pcr, mode, id, listed, moments, reference_cell, site_rotations, start);
                double squared = 0.;
                for (std::size_t axis = 0; axis < 3; ++axis) squared += std::pow(vector[axis] * cell[axis], 2);
                length += multiplicity(id) * squared;
                // The first atom the mode moves sets the scale; one it leaves still (an LMO X5+ lists O1 at 0) cannot.
                const auto largest = std::max_element(vector.begin(), vector.end(), [](double a, double b) {
                    return std::abs(a) < std::abs(b);
                });
                if (scale == 0. && *largest != 0.) {
                    scale = 1. / std::abs(*largest);
                }
                lattice.emplace_back(id, vector);
            }
            length = std::sqrt(length);
            if (length == 0.) {
                pcr.fail("FullProf mode " + mode.name + " moves nothing", start);
            }
            column.amplitude = length;
            column.norm = 1. / (length * scale);
            add_mode_entries(mode, lattice, scale, moments, deltas, shifts, column);
            columns.push_back(std::move(column));
        }
        return columns;
    };
    std::ostringstream text;
    text.imbue(std::locale::classic());
    const auto write = [&](const std::vector<FullProfMode>& modes, bool moments) {
        if (modes.empty()) return;
        std::vector<std::string> deltas;
        std::map<std::string, std::array<double, 3>> shifts;
        const auto columns = family(modes, moments, deltas, shifts);
        const std::string kind = moments ? "magnetic" : "displacive";
        text << "_iso_" << kind << "mode_number " << modes.size() << "\nloop_\n_iso_" << kind << "mode_ID\n_iso_" << kind
             << "mode_label\n_iso_" << kind << "mode_value\n";
        for (std::size_t i = 0; i < modes.size(); ++i) {
            const double value = modes[i].amplitude.value * columns[i].amplitude;
            text << i + 1 << " " << label_of(modes[i], moments ? "mag" : "dsp", i + 1) << " " << number_text(value) << "\n";
            out.amplitudes.emplace_back(kind + "." + std::to_string(i + 1),
                                        Coded{value, modes[i].amplitude.code, columns[i].amplitude});
        }
        text << "loop_\n_iso_" << kind << "modenorm_ID\n_iso_" << kind << "modenorm_value\n";
        for (std::size_t i = 0; i < modes.size(); ++i) text << i + 1 << " " << number_text(columns[i].norm) << "\n";
        write_mode_deltas(text, deltas, shifts, moments);
        write_mode_references(text, structure, deltas, moments);
        write_mode_matrix(text, columns, kind);
        apply_mode_shifts(pcr, structure, shifts, moments, cell, start);
    };
    write(magnetic, true);
    write(displacive, false);
    out.text = text.str();
    return out;
}

// FullProf's fixed columns can touch: 0.75000-0.75000 is two numbers.
Words split_numbers(const Words& fields) {
    Words result;
    for (std::size_t i = 0; i < fields.size(); ++i) {
        std::string_view rest = fields[i];
        while (i >= 2 && !detail::fullprof_number(rest)) {
            auto cut = rest.find('-', 1);
            while (cut != rest.npos && ascii_lower(rest[cut - 1]) == 'e') {
                cut = rest.find('-', cut + 1);
            }
            if (cut == rest.npos || !detail::fullprof_number(rest.substr(0, cut))) {
                break;
            }
            result.emplace_back(rest.substr(0, cut));
            rest.remove_prefix(cut);
        }
        result.emplace_back(rest);
    }
    return result;
}

// A magnetic phase's propagation vectors, which must be zero: its cell is then the nuclear one.
void zero_propagation_vectors(const PCR& pcr, std::size_t phase, std::size_t end, int count) {
    if (count == 0) {
        return;
    }
    auto line = pcr.require("propagation vectors", phase, end);
    for (int i = 0; i < count; ++i) {
        line = pcr.next(line + 1, end);
        const auto fields = words(pcr.lines[line].text);
        const auto vector = numbers(Words(fields.begin(), fields.begin() + std::min<std::ptrdiff_t>(3, std::ssize(fields))),
                                    pcr.path.string());
        const auto codes_line = pcr.next(line + 1, end);
        if (vector.size() != 3 || std::ranges::any_of(vector, [](double x) { return x != 0.; })) {
            pcr.fail("A FullProf magnetic phase with a propagation vector other than 0 is not read", line);
        }
        if (pcr.refinement_enabled) {
            pcr.zero(pcr.row(codes_line, 3), 0, 3, "refined propagation vector");
        }
        line = codes_line;
    }
}

// A magnetic phase's DLIM <pattern> <d> pairs, on its name line or in its COMMANDS block: the lower d
// of its reflections in that pattern.
std::map<std::size_t, double> phase_d_limits(const PCR& pcr, std::size_t start, std::size_t phase) {
    std::map<std::size_t, double> limits;
    for (std::size_t i = start + 1; i < phase; ++i) {
        const auto fields = words(pcr.lines[i].text);
        for (std::size_t k = 0; k < fields.size(); ++k) {
            if (lower(fields[k]) != "dlim") continue;
            double pattern_number = 0.;
            double d = 0.;
            try {
                if (k + 2 < fields.size()) {
                    pattern_number = number(std::string(fields[k + 1]), pcr.path.string());
                    d = number(std::string(fields[k + 2]), pcr.path.string());
                }
            } catch (const IoError&) {
                d = 0.;
            }
            if (pattern_number < 1. || pattern_number != std::floor(pattern_number) || !(d > 0.) ||
                !std::isfinite(d)) {
                pcr.fail("FullProf DLIM needs a pattern number and a positive d", i);
            }
            limits[static_cast<std::size_t>(pattern_number)] = d;
            k += 2;
        }
    }
    return limits;
}

// The whole number a phase's occupancies are given in multiples of; 1 when they are given as they are.
double occupancy_scale(const PCR& pcr, std::size_t phase,
                       const std::map<std::array<long, 3>, double>& orbit_occupancies, double largest_site,
                       bool mass_known, double nominal_mass, double atz, double brindley) {
    double occupancy_factor = 1.;
    const auto largest =
        orbit_occupancies.empty()
            ? 0.
            : std::max_element(orbit_occupancies.begin(), orbit_occupancies.end(),
                               [](const auto& a, const auto& b) { return a.second < b.second; })
                  ->second;
    if (largest_site > 1.00015) {
        const auto matches = [](double candidate, double observed) {
            return std::abs(candidate - observed) <= 0.005 * std::max(candidate, observed);
        };
        const double integral_plateau = std::round(largest);
        const auto filled_orbits = std::count_if(orbit_occupancies.begin(), orbit_occupancies.end(),
                                                [integral_plateau, &matches](const auto& orbit) {
                                                    return matches(integral_plateau, orbit.second);
                                                });
        const bool has_mass = mass_known && nominal_mass > 0. && atz > 0. && brindley > 0.;
        const double atz_mass_ratio = has_mass ? atz * brindley / nominal_mass : 0.;
        const bool mass_matches = has_mass &&
            (matches(integral_plateau, atz_mass_ratio) || matches(integral_plateau, nominal_mass / atz));
        const bool plateau_matches = filled_orbits >= 2 &&
            (static_cast<std::size_t>(filled_orbits) == orbit_occupancies.size() || matches(1., atz_mass_ratio));
        if (integral_plateau >= 2. && matches(integral_plateau, largest) &&
            (mass_matches || plateau_matches)) {
            // An integer plateau across all orbits is independent of stale ATZ.
            // Some files store the mass of their raw atom table in ATZ. In
            // that convention two filled orbits establish the same plateau.
            occupancy_factor = integral_plateau;
        } else if (!(matches(1., atz_mass_ratio) && largest <= 1.05)) {
            pcr.fail("FullProf occupancy normalization conflicts with the phase mass", phase);
        }
    }
    return occupancy_factor;
}

// The scales, extinction and weights of a phase in a pattern of single-crystal intensities.
void single_crystal_phase(const PCR& pcr, Pattern& pattern, std::size_t begin, std::size_t limit, bool le_bail,
                          bool fixed_intensities, double occupancy_factor, bool multi, const Row& options,
                          std::size_t phase, std::size_t atom_header) {
    if (le_bail || fixed_intensities) {
        pcr.fail("FullProf profile matching (Jbt=2 or 3) needs a powder pattern", begin);
    }
    const auto harmonic = pcr.header("x-lambda/2", begin, limit);
    if (harmonic != limit) {
        const auto correction = pair_after(pcr, harmonic, limit, 1).at(0);
        if (correction.value != 0. || correction.code != 0.) {
            pcr.fail("FullProf single-crystal lambda/2 contamination needs a harmonic correction", harmonic);
        }
    }
    const auto scale = pair_after(pcr, pcr.require("sc1 ", begin, limit), limit, 6);
    const auto ext = pair_after(pcr, pcr.require("ext1 ", begin, limit), limit, 7);
    pcr.zero(ext.values, 6, 7, "seventh single-crystal extinction coefficient");
    pcr.zero(ext.codes, 6, 7, "seventh single-crystal extinction code");
    const auto nonzero = [](const Row& values) {
        return std::any_of(values.begin(), values.begin() + 6, [](double value) { return value != 0.; });
    };
    if (nonzero(ext.values) || nonzero(ext.codes)) {
        if (ext.values.size() < 8 || (ext.values[7] != 1. && ext.values[7] != 4.)) {
            pcr.fail("Unsupported FullProf single-crystal extinction law", begin);
        }
        pattern.reflection_extinction_model = static_cast<int>(ext.values[7]);
        const std::size_t size = pattern.reflection_extinction_model == 1 ? 1 : 6;
        // The isotropic Larson selector uses only Ext1. Older projects
        // can retain fixed coefficients from a prior anisotropic model.
        pcr.zero(ext.codes, size, 7, "extra single-crystal extinction codes");
        for (std::size_t coefficient = 0; coefficient < size; ++coefficient) {
            pattern.reflection_extinction.push_back(ext.at(coefficient, occupancy_factor * occupancy_factor));
        }
    }
    if (pattern.model->linked_structures.size() != 1) {
        pcr.fail("A FullProf INT dataset requires one linked structure", begin);
    }
    for (std::size_t r = 0; r < 6; ++r) {
        pattern.reflection_scales.push_back(scale.at(r, occupancy_factor * occupancy_factor));
    }
    if (!multi && options[14] != 0.) {
        const auto extra = pcr.header("jvi ", phase + 1, atom_header);
        if (extra != atom_header) {
            const auto values = pcr.after(extra, atom_header, 10);
            if (values[7] > 0.) {
                pattern.model->dataset_weight = values[7];
            }
            if (values[8] > 0.) {
                pattern.model->reflns_threshold_sigma = values[8];
            }
            if (values[9] > 0.9) {
                pcr.fail("Unsupported FullProf chi-squared weighting of single-crystal datasets", extra);
            }
        }
    }
}

// A phase's profile in a time-of-flight pattern: widths, absorption, special reflections, size and strain.
void tof_phase_profile(const PCR& pcr, Pattern& pattern, const std::shared_ptr<LinkedStructure>& link,
                       Refinement& refine, const std::shared_ptr<Structure>& structure, std::size_t begin,
                       std::size_t limit, const CodedRow& shape, const std::vector<int>& special_counts,
                       std::size_t i, bool quadratic, bool stephens) {
    const auto sigma = pair_after(pcr, pcr.require("sigma-2 ", begin, limit), limit, 7);
    const auto gamma = pair_after(pcr, pcr.require("gamma-2 ", begin, limit), limit, 5);
    CodedRow sigma_instrument = sigma;
    CodedRow gamma_instrument = gamma;
    tof_instrument_part(sigma_instrument, gamma_instrument);
    auto signature = profile_signature(sigma_instrument, shape, gamma_instrument);
    const auto shape_start = pcr.require("pref1 ", begin, limit);
    auto shape_codes = pcr.next(pcr.next(shape_start + 1, limit) + 1, limit);
    CodedRow thermal;
    if (pattern.profile == 10) {
        const auto thermal_start = pcr.require("alph0t", shape_codes + 1, limit);
        thermal = pair_after(pcr, thermal_start, limit, 4);
        shape_codes = pcr.next(pcr.next(thermal_start + 1, limit) + 1, limit);
        signature.push_back(thermal.values);
        signature.push_back(thermal.codes);
    }
    const auto last = pcr.lines.begin() + static_cast<std::ptrdiff_t>(limit);
    const auto absorption_line = std::find_if(
        pcr.lines.begin() + static_cast<std::ptrdiff_t>(shape_codes + 1), last,
        [](const auto& line) { return !line.text.empty(); });
    CodedRow absorption;
    if (absorption_line != last && lower(absorption_line->text).find("abs:") != std::string::npos) {
        const auto tokens = words(absorption_line->text);
        if (tokens.size() < 5) {
            pcr.fail("Incomplete FullProf TOF absorption row");
        }
        absorption.values = numbers(Words(tokens.begin(), tokens.begin() + 4), pcr.path.string());
        if (!pcr.refinement_enabled) {
            absorption.values[1] = 0.;
            absorption.values[3] = 0.;
        }
    }
    const bool first = pattern.instrument_profile_rows.empty();
    const auto absorption_values = absorption.values.empty() ? Row(4) : absorption.values;
    if (first) {
        pattern.tof_absorption = absorption_values;
    } else if (pattern.tof_absorption != absorption_values) {
        note("FullProf absorption of phase '" + structure->name.value() + "' in experiment '" +
             pattern.model->name.value() + "' differs from the first phase's absorption");
    }
    // The special reflections follow: h k l nvk, then D-HG^2, D-HL, Shift, Del_alpha and Del_beta, each with
    // its code. They add to sigma_0^2, gamma_0 and the zero of their reflection.
    auto special_line = absorption_line != last && !absorption.values.empty()
                            ? absorption_line + 1
                            : pcr.lines.begin() + static_cast<std::ptrdiff_t>(shape_codes + 1);
    // FullProf puts them last, so a size or strain block can stand before them.
    if (const auto own = pcr.header("h k l nvk", shape_codes + 1, limit); own != limit) {
        special_line = pcr.lines.begin() + static_cast<std::ptrdiff_t>(own);
    }
    for (int n = 0; n < special_counts[i]; ++n) {
        special_line = std::find_if(special_line, last, [](const auto& line) { return !line.text.empty(); });
        if (special_line == last) {
            pcr.fail("FullProf special reflections end before their count", begin);
        }
        const auto tokens = words(special_line->text);
        if (tokens.size() < 10) {
            pcr.fail("Incomplete FullProf special reflection row");
        }
        const auto field_count =
            static_cast<Words::difference_type>(std::min<Words::size_type>(tokens.size(), 14));
        const Row values = numbers(Words(tokens.begin(), tokens.begin() + field_count), pcr.path.string());
        if (values[3] != 0. || (values.size() > 10 && values[10] != 0.) ||
            (values.size() > 12 && values[12] != 0.)) {
            pcr.fail("Unsupported FullProf special reflection of a propagation vector or with Del_alpha or "
                     "Del_beta");
        }
        auto row = std::make_shared<SpecialReflection>();
        row->structure_id = structure->name.value();
        row->index_h = integer(values[0], pcr.path.string());
        row->index_k = integer(values[1], pcr.path.string());
        row->index_l = integer(values[2], pcr.path.string());
        refine.set(row->broad_gauss_sigma_0, Coded{values[4], pcr.refinement_enabled ? values[5] : 0.});
        refine.set(row->broad_lorentz_gamma_0, Coded{values[6], pcr.refinement_enabled ? values[7] : 0.});
        refine.set(row->calib_d_to_tof_offset, Coded{values[8], pcr.refinement_enabled ? values[9] : 0.});
        pattern.model->special_reflections.push_back(row);
        ++special_line;
    }
    auto terms = tof_sample_terms(sigma, gamma);
    import_phase_peak(pcr, pattern, *link, refine, std::move(signature), begin,
                      [&](BraggPdExperiment& experiment, Refinement& profile_refine) {
                          tof_profile(pcr, pattern, experiment, profile_refine, sigma, gamma, shape, thermal,
                                      first ? absorption : CodedRow{});
                      }, &terms);
    anisotropic_size(pcr, pattern, refine, *structure, begin, limit,
                     sigma.values.size() > 7 ? sigma.values[7] : 0., sigma.at(6));
    if (quadratic) {
        if (sigma.values.size() > 7 && sigma.values[7] != 0.) {
            pcr.fail("FullProf phase '" + structure->name.value() +
                         "' has both the quadratic size (Str) and a Size-Model; EDI reads one size model",
                     begin);
        }
        if ((terms[0].value != 0. || terms[0].code != 0. || terms[2].value != 0. || terms[2].code != 0.)) {
            pcr.fail("FullProf isotropic size of phase '" + structure->name.value() +
                         "' beside its quadratic size is not read on time of flight",
                     begin);
        }
        quadratic_size(pcr, pattern, refine, *structure, begin, limit, {});
    }
    // TOF Str=1 is the constant-wavelength form in d* (measured with fp2k), so the same reader serves.
    if (stephens) stephens_strain(pcr, pattern, refine, *structure, begin, limit);
    // The phase's own isotropic size and strain terms; a code two phases share ties them.
    if (std::any_of(terms.begin(), terms.end(),
                    [](const SampleTerm& term) { return term.value != 0. || term.code != 0.; })) {
        SampleBroadening& row = broadening_row(pattern, *structure);
        refine.set_sample(row.broad_gauss_size, terms[0]);
        refine.set_sample(row.broad_gauss_strain, terms[1]);
        refine.set_sample(row.broad_lorentz_size, terms[2]);
        refine.set_sample(row.broad_lorentz_strain, terms[3]);
    }
}

// A phase's profile in a constant-wavelength pattern: widths, size and strain.
void cw_phase_profile(const PCR& pcr, Pattern& pattern, const std::shared_ptr<LinkedStructure>& link,
                      Refinement& refine, const std::shared_ptr<Structure>& structure, std::size_t begin,
                      std::size_t limit, const CodedRow& scale, const CodedRow& shape, bool quadratic, bool stephens,
                      bool multi, bool magnetic, double str) {
    const auto width = pair_after(pcr, pcr.require("u ", begin, limit), limit, 7);
    pcr.zero(width.values, 8, width.values.size(), "CWL width row");
    if (pattern.profile != 7) {
        pcr.zero(width.values, 5, 7, "non-TCH size coefficients");
        pcr.zero(width.codes, 5, 6, "non-TCH size refinement");
    }
    CodedRow shared = cw_instrument_part(width);
    if (pattern.profile == 7) {
        // TCH X and Y are the phase's Lorentzian strain and size, so phases may differ in them.
        for (std::size_t column = 3; column < 5 && column < shared.values.size(); ++column) {
            shared.values[column] = 0.;
        }
        for (std::size_t column = 3; column < 5 && column < shared.codes.size(); ++column) {
            shared.codes[column] = 0.;
        }
        // Beside a resolution file U is the phase's Gaussian strain.
        if (pattern.resolution_bank() != nullptr) {
            shared.values[0] = 0.;
            if (!shared.codes.empty()) shared.codes[0] = 0.;
        }
    }
    auto signature = profile_signature(shared, shape, {});
    signature.push_back({scale.values[1], scale.codes[1]});
    import_phase_peak(pcr, pattern, *link, refine, std::move(signature), begin,
                      [&](BraggPdExperiment& experiment, Refinement& profile_refine) {
                          cw_profile(pcr, pattern, experiment, profile_refine, scale, width, shape);
                      });
    const Coded gauss_size = width.at(5);
    Coded lorentz_size = width.at(6);
    if (anisotropic_size(pcr, pattern, refine, *structure, begin, limit,
                         width.values.size() > 7 ? width.values[7] : 0., lorentz_size)) {
        lorentz_size = {};
    }
    const auto set = [](const Coded& term) { return term.value != 0. || term.code != 0.; };
    const double size_model = width.values.size() > 7 ? width.values[7] : 0.;
    if (quadratic && size_model != 0.) {
        pcr.fail("FullProf phase '" + structure->name.value() +
                     "' has both the quadratic size (Str) and a Size-Model; EDI reads one size model",
                 begin);
    }
    if (quadratic && pattern.profile != 7) {
        quadratic_size(pcr, pattern, refine, *structure, begin, limit, lorentz_size);
        lorentz_size = {};
    }
    if (pattern.profile == 7) {
        // FullProf's H_L = X tan θ + (Y + LorSiz) / cos θ: X is the phase's Lorentzian strain, and Y and
        // LorSiz add into its Lorentzian size, one of them at most varying. A harmonic or quadratic size,
        // Lorentzian too, takes that isotropic size into its own form.
        // Beside a resolution file U is the phase's Gaussian strain.
        const Coded x = width.at(3);
        const Coded y = width.at(4);
        const Coded u = pattern.resolution_bank() != nullptr ? width.at(0) : Coded{};
        if (stephens && set(x)) {
            pcr.fail("FullProf X of phase '" + structure->name.value() +
                         "' beside its Stephens strain is not read: X tan θ is an isotropic Lorentzian strain, "
                         "which EDI's Stephens model does not add; set X to 0 or Str to 0",
                     begin);
        }
        if (stephens && set(u)) {
            pcr.fail("FullProf U of phase '" + structure->name.value() +
                         "' beside a resolution file and its Stephens strain is not read: U tan²θ is an isotropic "
                         "Gaussian strain, which EDI's Stephens model does not add; set U to 0 or Str to 0",
                     begin);
        }
        if (y.code != 0. && lorentz_size.code != 0.) {
            pcr.fail("FullProf varies both Y and LorSiz of phase '" + structure->name.value() +
                         "', which are one Lorentzian size in EDI",
                     begin);
        }
        Coded size{added(y.value, lorentz_size.value), y.code != 0. ? y.code : lorentz_size.code,
                   y.code != 0. ? y.multiplier : lorentz_size.multiplier};
        const bool harmonic = size_model != 0. && size_model != 1. && size_model != -1.;
        if (quadratic || harmonic) {
            if (set(gauss_size)) {
                pcr.fail("FullProf GauSiz of phase '" + structure->name.value() + "' beside its " +
                             (quadratic ? "quadratic" : "harmonic") +
                             " size is not read: that size is Lorentzian",
                         begin);
            }
            if (quadratic) {
                quadratic_size(pcr, pattern, refine, *structure, begin, limit, size);
            } else if (set(size)) {
                isotropic_into_harmonic(pcr, pattern, refine, *structure, begin, size);
            }
            size = {};
        }
        if (set(gauss_size) || set(size) || set(x) || set(u)) {
            SampleBroadening& row = broadening_row(pattern, *structure);
            refine.set(row.broad_gauss_size, gauss_size);
            refine.set(row.broad_lorentz_size, size);
            refine.set(row.broad_lorentz_strain, x);
            if (set(u)) refine.set(row.broad_gauss_strain, u);
        }
    }
    if (stephens) stephens_strain(pcr, pattern, refine, *structure, begin, limit);
    if (!multi && !pattern.xray() && !magnetic) {
        // A classic magnetic overlay must match its nuclear phase's full source profile.
        pattern.cw_source_profiles.emplace(
            structure->name.value(), classic_cw_source_signature(pcr, begin, limit, width, shape, scale, str));
    }
}

struct PendingMoment {
    std::shared_ptr<AtomSite> site;
    MagneticType type;
    std::optional<NativeMagneticType> native;
    CodedRow observation;
    bool spherical = false;
    std::size_t line = 0;
};

// What the atom rows of a phase leave for its moments, occupancies and modes.
struct PhaseAtoms {
    std::vector<PendingMoment> moments;
    std::map<std::string, std::set<std::string>> external_ions;
    std::vector<std::pair<std::shared_ptr<AtomSite>, Coded>> occupancies;
    double nominal_mass = 0.;
    bool mass_known = true;
    double largest_site = 0.;
    std::map<std::array<long, 3>, double> orbit_occupancies;
    std::map<std::string, std::array<int, 9>> site_rotations;  // a site moved to its Wyckoff representative
};

// The atom rows of a phase: each site with its type, position, occupancy, displacement and moment row.
PhaseAtoms read_phase_atoms(const PCR& pcr, const std::shared_ptr<Structure>& structure, Refinement& refine,
                            std::size_t atom_header, std::size_t first_cell, int count, bool classic_magnetic,
                            bool magnetic, bool spherical) {
    PhaseAtoms atoms;
    auto& moments = atoms.moments;
    auto& external_ions = atoms.external_ions;
    auto atom_line = atom_header;
    auto& occupancies = atoms.occupancies;
    auto& nominal_mass = atoms.nominal_mass;
    auto& mass_known = atoms.mass_known;
    auto& largest_site = atoms.largest_site;
    auto& orbit_occupancies = atoms.orbit_occupancies;
    auto& site_rotations = atoms.site_rotations;
    for (int i = 0; i < count; ++i) {
        atom_line = pcr.next(atom_line + 1, first_cell);
        const auto atom_source = atom_line;
        const auto fields = split_numbers(words(pcr.lines[atom_line].text));
        if (fields.size() < (classic_magnetic ? 12U : magnetic ? 11U : 10U)) {
            pcr.fail("Incomplete FullProf atom row", atom_line);
        }
        const auto values = numbers(Words(fields.begin() + 2, fields.end()), pcr.path.string());
        atom_line = pcr.next(atom_line + 1, first_cell);
        auto codes = pcr.row(atom_line, classic_magnetic ? 8 : 5);
        if (!pcr.refinement_enabled) {
            std::fill(codes.begin(), codes.end(), 0.);
        }
        auto site = std::make_shared<AtomSite>();
        site->id = fields[0];
        for (unsigned suffix = 2; std::any_of(structure->atom_sites.begin(), structure->atom_sites.end(),
                        [&](const auto& held) { return lower(held->id.value()) == lower(site->id.value()); }); ++suffix) {
            site->id = fields[0] + "_" + std::to_string(suffix);
        }
        const std::size_t coordinate = magnetic ? 2 : 0;
        // A magnetic phase's atom gives its moment on its own row, with no atom model (N_t).
        const auto atom_model = classic_magnetic ? 1. : values[7];
        const bool moment_present = magnetic && (std::abs(atom_model) == 1. || std::abs(atom_model) == 3.);
        const bool tensor_present = atom_model == 2. || (magnetic && std::abs(atom_model) == 3.);
        if (classic_magnetic ? values[0] != 1. : magnetic && values[1] != 0.) {
            pcr.fail(classic_magnetic ? "Unsupported FullProf magnetic operator" : "Magnetic propagation vector needs a non-collinear conversion", atom_line);
        }
        MagneticType moment_type;
        std::optional<NativeMagneticType> native_type;
        if (moment_present) {
            moment_type = magnetic_type(pcr, fields[1], atom_source);
            native_type = native_magnetic_type(pcr, atom_source);
            if (!native_type) {
                external_ions[moment_type.element].insert(moment_type.ion);
            }
            site->type_symbol = native_type ? native_type->symbol : moment_type.element;
        } else {
            site->type_symbol = element(fields[1]);
        }
        structure->atom_sites.push_back(site);
        const auto coordinates = site->parameters();
        for (std::size_t axis = 0; axis < 3; ++axis) {
            coordinates[axis]->value = values[coordinate + axis];
        }
        const auto geometry = fullprof_site_geometry(*structure, *site);
        if (geometry.site_multiplicity <= 0 || geometry.general_multiplicity <= 0) {
            pcr.fail("Cannot establish FullProf site multiplicity for " + fields[0], atom_line);
        }
        constexpr std::array<int, 9> identity{1, 0, 0, 0, 1, 0, 0, 0, 1};
        if (moment_present && geometry.rotation != identity) {
            pcr.fail("FullProf magnetic site image changes the moment's axes", atom_line);
        }
        for (std::size_t axis = 0; axis < 3; ++axis) {
            const auto first = geometry.rotation.begin() + static_cast<std::ptrdiff_t>(axis * 3);
            auto coded = rotated_code(pcr, geometry.representative[axis], {codes.begin(), codes.end()},
                                      {first, first + 3}, atom_line);
            if (coded.value == values[coordinate + axis]) coded.value = values[coordinate + axis];  // not moved
            refine.set(*coordinates[axis], coded);
        }
        site->wyckoff_letter = geometry.letter;
        site_rotations[site->id.value()] = geometry.rotation;
        const auto factor = static_cast<double>(geometry.general_multiplicity) / geometry.site_multiplicity;
        const auto occupancy = values[coordinate + 4] * factor;
        if (occupancy < 0.) {
            pcr.fail("Negative FullProf site occupancy for " + site->id.value(), atom_line);
        }
        occupancies.emplace_back(site, Coded{factor == 1. ? values[coordinate + 4] : Number(occupancy), codes[4], factor});
        largest_site = std::max(largest_site, occupancy);
        std::array<long, 3> orbit{};
        std::transform(geometry.representative.begin(), geometry.representative.end(), orbit.begin(),
                       [](double x) { return std::lround(x * 1.e6); });
        orbit_occupancies[orbit] += occupancy;
        const auto mass = import_atomic_mass(site->type_symbol.value());
        if (mass) {
            nominal_mass += values[coordinate + 4] * geometry.general_multiplicity * *mass;
        } else {
            mass_known = false;
        }
        if (moment_present) {
            auto observation = pair_after(pcr, atom_line, first_cell, 7);
            const std::size_t imaginary = classic_magnetic ? 0 : 3;
            pcr.zero(observation.values, imaginary, 7, "imaginary magnetic moments or phase");
            pcr.zero(observation.codes, imaginary, 7, "imaginary magnetic moment code or phase");
            if (classic_magnetic) {
                std::copy_n(values.begin() + 7, 3, observation.values.begin());
                std::copy_n(codes.begin() + 5, 3, observation.codes.begin());
            }
            atom_line = pcr.next(pcr.next(atom_line + 1, first_cell) + 1, first_cell);
            moments.push_back({site, std::move(moment_type), std::move(native_type),
                               std::move(observation), spherical || atom_model < 0., atom_source});
        }
        if (tensor_present) {
            auto tensor = std::make_shared<AtomSiteAniso>();
            tensor->id = site->id.value();
            site->adp_type = "beta";
            structure->atom_site_aniso.push_back(tensor);
            const auto row = pair_after(pcr, atom_line, first_cell, 6);
            atom_line = pcr.next(pcr.next(atom_line + 1, first_cell) + 1, first_cell);
            std::array<double, 6> beta{};
            std::copy_n(row.values.begin(), beta.size(), beta.begin());
            const auto rotated = fullprof_rotated_beta(beta, geometry.rotation);
            std::array<std::vector<double>, 6> factors;
            for (std::size_t source = 0; source < beta.size(); ++source) {
                std::array<double, 6> unit{};
                unit[source] = 1.;
                const auto image = fullprof_rotated_beta(unit, geometry.rotation);
                for (std::size_t destination = 0; destination < image.size(); ++destination) {
                    factors[destination].push_back(image[destination]);
                }
            }
            const auto parameters = tensor->parameters();
            for (std::size_t column = 0; column < parameters.size(); ++column) {
                auto coded = rotated_code(pcr, rotated[column], {row.codes.begin(), row.codes.end()}, factors[column], atom_line);
                if (coded.value == row.values[column]) coded.value = row.values[column];  // not turned
                refine.set(*parameters[column], coded);
            }
        } else if (atom_model == 0. || moment_present) {
            refine.set(site->adp_iso, {values[coordinate + 3], codes[3]});
        } else {
            pcr.fail("Unsupported FullProf atom model N_t=" + number_text(atom_model), atom_line);
        }
    }
    return atoms;
}

// The moments of a phase's sites and the magnetic form factors of their ions.
void set_phase_moments(const PCR& pcr, const std::shared_ptr<Structure>& structure, Refinement& refine,
                       const std::vector<PendingMoment>& moments,
                       const std::map<std::string, std::set<std::string>>& external_ions) {
    std::map<std::string, FullProfIonDeclaration> ion_declarations;
    for (const auto& moment : moments) {
        if (!moment.native && external_ions.at(moment.type.element).size() > 1) {
            // Different FullProf ions need different native type keys.
            moment.site->type_symbol = moment.type.ion;
        }
        const auto& symbol = moment.site->type_symbol.value();
        const auto declaration = moment.native ? moment.native->ion_declaration
                                               : FullProfIonDeclaration::Explicit;
        const auto [prior, inserted] = ion_declarations.emplace(symbol, declaration);
        if ((!inserted && prior->second != declaration) ||
            (declaration != FullProfIonDeclaration::Explicit &&
             crysta::magnetic_type_ion(symbol) != moment.type.ion)) {
            pcr.fail("Conflicting default magnetic form factor for " + symbol, moment.line);
        }
        magnetic_moment(pcr, *structure, *moment.site, moment.type, refine,
                        moment.observation.values, moment.observation.codes, moment.spherical, moment.line);
    }
    for (std::size_t i = structure->magnetic_form_factors.size(); i > 0; --i) {
        auto& factor = *structure->magnetic_form_factors[i - 1];
        const auto declaration = ion_declarations.at(factor.id.value());
        if (declaration == FullProfIonDeclaration::Omitted) {
            structure->magnetic_form_factors.erase_at(i - 1);
        } else if (declaration == FullProfIonDeclaration::Defaulted) {
            factor.ion = "";
        }
    }
}

// What a phase says for each pattern.
struct PhasePatterns {
    std::vector<double> reflection_files;  // Irf
    Row contributions;
    std::vector<Row> axes;
    std::vector<int> special_counts;  // Nsp_Ref
    double brindley = 1.;
    bool listed = false;  // whether the phase comes with its list of reflections
};

PhasePatterns read_phase_patterns(const PCR& pcr, const std::vector<Pattern>& patterns,
                                  const std::shared_ptr<Structure>& structure, std::size_t phase, std::size_t end,
                                  bool multi, const Row& options, int count, bool le_bail, bool fixed_intensities,
                                  bool classic_magnetic) {
    // Irf=2 reads the intensities a previous Le Bail run left in its .hkl file. They are not read:
    // the fit starts them again. Irf=1 is the reflection list EDI writes for a magnetic Le Bail
    // phase.
    PhasePatterns out;
    auto& reflection_files = out.reflection_files;
    reflection_files.assign(patterns.size(), 0.);
    const auto reflection_file = [&](double irf, std::size_t pattern, std::size_t line) {
        if (fixed_intensities) {
            if (irf != 2.) {
                pcr.fail("FullProf profile matching with constant relative intensities (Jbt=3) needs its "
                         "intensity file (Irf=2)",
                         line);
            }
            reflection_files[pattern] = irf;
            return true;
        }
        if (!le_bail || irf == 0.) {
            return false;
        }
        if (irf != 1. && irf != 2.) {
            pcr.fail("Unsupported FullProf reflection file for a profile-matching phase", line);
        }
        if (irf == 2.) {
            note("The FullProf intensity file of phase '" + structure->name.value() +
                 "' is not read; its Le Bail intensities start again");
        }
        reflection_files[pattern] = irf;
        return true;
    };
    if (!multi) {
        (void)reflection_file(options[7], 0, phase);
    }
    if (options[1] != 0. || options[2] != 0.) {
        pcr.fail("FullProf restrained phases need manual conversion", phase);
    }
    auto& contributions = out.contributions;
    contributions.assign(patterns.size(), Number(1.));
    auto& axes = out.axes;
    axes.resize(patterns.size());
    auto& special_counts = out.special_counts;
    special_counts.assign(patterns.size(), 0);
    auto& brindley = out.brindley;
    if (!multi && options[14] != 0.) {
        const auto extra = pcr.header("jvi ", phase + 1, end);
        if (extra != end) {
            brindley = pcr.after(extra, end, 7)[6];
        }
    }
    if (multi) {
        const auto contribution = pcr.require("contributions", phase, end);
        contributions = pcr.after(contribution, end, patterns.size());
        auto options_line = contribution;
        for (std::size_t i = 0; i < patterns.size(); ++i) {
            if (contributions[i] == 1. && !patterns[i].enabled) {
                options_line = pcr.require("pr1 ", pcr.require("irf ", options_line + 1, end), end);
            } else if (contributions[i] == 1.) {
                const auto ref = pcr.require("irf ", options_line + 1, end);
                const auto pattern_flags = pcr.after(ref, end, 3);
                // Irf=-1 generates a magnetic phase's reflections, as Irf=0 does a nuclear one's.
                if ((pattern_flags[0] != 0. && !(classic_magnetic && pattern_flags[0] == -1.) && !reflection_file(pattern_flags[0], i, ref)) ||
                    (pattern_flags.size() > 4 && pattern_flags[4] != 0.)) {
                    pcr.fail("Unsupported FullProf phase-specific reflections", ref);
                }
                // Special reflections (Nsp_Ref), crysta's for a time-of-flight pattern (ADR-0148).
                if (pattern_flags.size() > 3 && pattern_flags[3] != 0.) {
                    if (!patterns[i].tof()) {
                        pcr.fail("Unsupported FullProf special reflections of a constant-wavelength pattern", ref);
                    }
                    special_counts[i] = integer(pattern_flags[3], pcr.path.string());
                }
                options_line = pcr.require("pr1 ", ref, end);
                axes[i] = pcr.after(options_line, end, 3);
                if (axes[i].size() > 3 && axes[i][3] != 1.) {
                    brindley = axes[i][3];
                }
            }
        }
    } else {
        axes[0] = {options[3], options[4], options[5]};
    }
    // A structure has one set of reflections, so a list read for one pattern holds for all of
    // them.
    const bool listed =
        std::find(reflection_files.begin(), reflection_files.end(), 1.) != reflection_files.end();
    for (std::size_t i = 0; listed && i < patterns.size(); ++i) {
        if (contributions[i] == 1. && patterns[i].enabled && reflection_files[i] != 1.) {
            pcr.fail("FullProf phase '" + structure->name.value() +
                         "' lists its reflections (Irf=1) for some patterns only",
                     phase);
        }
    }
    if (listed && count != 0) {
        pcr.fail("EDI reads a FullProf phase with a reflection list (Irf=1) without atoms", phase);
    }
    out.listed = listed;
    return out;
}

// The row of options of a phase and the kind of phase it declares.
struct PhaseKind {
    Row options;
    int count = 0;     // Nat
    unsigned nvk = 0;  // the place of Nvk in the options
    bool legacy_magnetic = false;
    bool mode_phase = false;
    bool nuclear_mode_phase = false;
    bool classic_magnetic = false;
    bool magnetic = false;
    bool magnetic_only = false;
    bool spherical = false;
    bool le_bail = false;
    bool fixed_intensities = false;
    bool stephens = false;
    bool quadratic = false;
    double str = 0.;  // Str
};

PhaseKind phase_kind(const PCR& pcr, std::size_t phase, std::size_t end, bool multi, const Words& labels) {
    const auto options = pcr.after(phase, end, multi ? 10 : 15);
    const int count = integer(options[0], pcr.path.string());
    const auto jbt = multi ? 3U : 6U;
    const auto isy = multi ? 4U : 8U;
    const auto nvk = multi ? 8U : 12U;
    const bool legacy_magnetic = !multi && std::abs(options[jbt]) == 10. && std::abs(options[isy]) == 1.;
    // Jbt=-6 with Isy=2: nuclear and magnetic symmetry modes, the group from FullProf's database.
    const bool mode_phase = options[jbt] == -6. && options[isy] == 2.;
    // Jbt=6 with Isy=0: displacive symmetry modes of a nuclear phase in its own space group, the atoms
    // listed at their reference positions.
    const bool nuclear_mode_phase = !multi && options[jbt] == 6. && options[isy] == 0.;
    // Jbt=1 or -1 with Isy=-1 among several patterns: a magnetic phase of its own, with its SYMM and MSYM operators.
    const bool classic_magnetic = multi && std::abs(options[jbt]) == 1. && options[isy] == -1.;
    const bool magnetic =
        classic_magnetic || legacy_magnetic || (std::abs(options[jbt]) == 10. && options[isy] == 2.) || mode_phase;
    const bool magnetic_only = classic_magnetic || std::any_of(labels.begin(), labels.end(),
                                           [](const auto& label) { return lower(label) == "mag_only"; });
    const bool spherical = options[jbt] < 0. && !mode_phase;
    // Profile matching with a constant scale (Jbt=2) is a Le Bail fit (ADR-0114). It needs no
    // atoms; atoms it has give the intensities FullProf starts from.
    const bool le_bail = options[jbt] == 2.;
    // Jbt=3 takes fixed relative intensities from the phase's .hkl file (Irf=2)
    // and refines the phase scale.
    const bool fixed_intensities = !magnetic && options[jbt] == 3.;
    // Str=3 is the quadratic size with FullProf's generalised strain (STR4-STR15), which EDI has no model for.
    const double str = options[isy + 1];
    if (str == 3.) {
        pcr.fail("FullProf's generalised strain (Str=3, STR4-STR15) is not read; EDI reads Stephens strain (Str=1 or "
                 "-1) and the quadratic size (Str=2 or -1)",
                 phase);
    }
    if (count < (le_bail || fixed_intensities ? 0 : 1) ||
        (!magnetic &&
         ((options[jbt] != 0. && !le_bail && !fixed_intensities && !nuclear_mode_phase) || options[isy] != 0.)) ||
        (str != 0. && str != 1. && str != 2. && str != -1.) || (options[nvk] != 0. && !classic_magnetic)) {
        pcr.fail("Unsupported FullProf phase type, symmetry operators or propagation vectors", phase);
    }
    // Str=1 or -1: the phase's strain is Stephens' quartic form (S_HKL); Str=2 or -1: its size is the quadratic form
    // (SZ1-SZ6). Both are read per pattern below.
    const bool stephens = str == 1. || str == -1.;
    const bool quadratic = str == 2. || str == -1.;
    PhaseKind kind;
    kind.options = options;
    kind.count = count;
    kind.nvk = nvk;
    kind.legacy_magnetic = legacy_magnetic;
    kind.mode_phase = mode_phase;
    kind.nuclear_mode_phase = nuclear_mode_phase;
    kind.classic_magnetic = classic_magnetic;
    kind.magnetic = magnetic;
    kind.magnetic_only = magnetic_only;
    kind.spherical = spherical;
    kind.le_bail = le_bail;
    kind.fixed_intensities = fixed_intensities;
    kind.stephens = stephens;
    kind.quadratic = quadratic;
    kind.str = str;
    return kind;
}

// The space group of a phase, or its magnetic symmetry in one of the ways a control file gives it.
void phase_symmetry(const PCR& pcr, const std::shared_ptr<Structure>& structure, std::size_t phase,
                    std::size_t atom_header, std::size_t end, bool classic_magnetic, bool legacy_magnetic,
                    bool mode_phase, bool magnetic, bool listed) {
    if (classic_magnetic) {
        structure->magnetic = classic_magnetic_operators(
            pcr, phase, pcr.require("nsym cen laue magmat", phase + 1, atom_header), atom_header);
        const auto p1 = space_group_setting_for_name("P 1");
        if (!p1) throw std::logic_error("the space group table has no P 1");
        assign_space_group_setting(structure->space_group, *p1, true);
    } else if (legacy_magnetic) {
        classic_combined_magnetic_symmetry(pcr, *structure, phase, atom_header);
    } else if (mode_phase) {
        database_magnetic_symmetry(pcr, *structure, phase, atom_header);
    } else if (magnetic) {
        combined_magnetic_symmetry(pcr, *structure, phase, atom_header);
    } else {
        auto group = atom_header;
        while (group > phase) {
            --group;
            if (!pcr.lines[group].text.empty()) break;
        }
        auto symbol = pcr.lines[group].text;
        auto setting = fullprof_space_group(symbol);
        if (!setting) {
            pcr.fail("Unsupported FullProf space group " + symbol, group);
        }
        assign_space_group_setting(structure->space_group, *setting, true);
        if (listed) {
            listed_magnetic_group(pcr, *structure, phase, end);
        }
    }
}

// The symmetry modes of a phase, the check of its magnetic structure, then the amplitudes of the modes.
void finish_phase_model(const PCR& pcr, const std::shared_ptr<Structure>& structure, Refinement& refine,
                        std::size_t start, std::size_t phase, std::size_t atom_header, std::size_t end,
                        bool mode_phase, bool nuclear_mode_phase, bool magnetic,
                        const std::map<std::string, std::array<int, 9>>& site_rotations) {
    ModeFamilies modes;
    if (mode_phase || nuclear_mode_phase) {
        // FullProf's reference_cell command gives the cell its mode vectors were made in; without it, the phase's.
        std::array<double, 3> reference{structure->cell.length_a.value.get(), structure->cell.length_b.value.get(),
                                        structure->cell.length_c.value.get()};
        for (std::size_t i = start + 1; i < phase; ++i) {
            const auto fields = words(pcr.lines[i].text);
            if (fields.size() >= 4 && lower(fields[0]) == "reference_cell") {
                const auto values = numbers(Words(fields.begin() + 1, fields.begin() + 4), pcr.path.string());
                std::copy_n(values.begin(), 3, reference.begin());
            }
        }
        modes = fullprof_mode_families(pcr, *structure, atom_header, end, reference, site_rotations);
    }
    if (magnetic) {
        check_magnetic_acceptance(*structure);
        complete_atom_site_moments(*structure, true);  // an import: restored where lettered, else detected once
    }
    if (!modes.text.empty()) {
        const auto kept = detail::kept_iso_declarations_of("data_modes\n" + modes.text);
        structure->magnetic.modify([&kept](MagneticDescription& description) { description.kept_iso = kept; });
        if (const auto why = check_mode_family(*structure)) {
            pcr.fail("FullProf symmetry modes: " + *why, phase);
        }
        sync_mode_amplitudes(*structure);
        for (const auto& [id, coded] : modes.amplitudes) {
            const auto row = std::find_if(structure->mode_amplitudes.begin(), structure->mode_amplitudes.end(),
                                          [&](const auto& held) { return held->id.value() == id; });
            if (row == structure->mode_amplitudes.end()) {
                pcr.fail("FullProf symmetry mode " + id + " has no amplitude", phase);
            }
            refine.set((*row)->value, coded);
        }
    }
}

// The .hkl files of a phase: the reflections it lists, or the intensities it holds fixed.
void read_phase_intensity_files(const PCR& pcr, const std::shared_ptr<Structure>& structure,
                                std::vector<Pattern>& patterns, const Row& contributions,
                                const std::vector<double>& reflection_files, bool listed, bool fixed_intensities,
                                bool multi, std::size_t ordinal, std::size_t phase,
                                std::vector<ReflectionList>& lists) {
    // FullProf's names: CODFILn.hkl (or hkln.hkl) for one pattern, CODFILn_p.hkl (or hkln_p.hkl)
    // for pattern p of several.
    const auto phase_file = [&](std::size_t i) {
        const auto suffix = std::to_string(ordinal) + (multi ? "_" + std::to_string(i + 1) : std::string()) + ".hkl";
        auto file = pcr.path.parent_path() / (pcr.path.stem().string() + suffix);
        std::error_code error;
        if (!fs::exists(file, error)) {
            const auto other = pcr.path.parent_path() / ("hkl" + suffix);
            if (fs::exists(other, error)) {
                file = other;
            }
        }
        return file;
    };
    for (std::size_t i = 0; listed && i < patterns.size(); ++i) {
        if (contributions[i] != 1. || !patterns[i].enabled) {
            continue;
        }
        const auto file = phase_file(i);
        lists.push_back({structure->name.value(), i, file, phase,
                         reflection_rows(pcr, file, structure->name.value(), phase)});
    }
    for (std::size_t i = 0; fixed_intensities && i < patterns.size(); ++i) {
        if (contributions[i] != 1. || !patterns[i].enabled) {
            continue;
        }
        if (reflection_files[i] != 2.) {
            pcr.fail("FullProf profile matching with constant relative intensities (Jbt=3) needs its "
                     "intensity file (Irf=2)",
                     phase);
        }
        held_intensities(pcr, phase_file(i), *structure, patterns[i], phase);
    }
}

void structure_block(const PCR& pcr, Project& project, std::vector<Pattern>& patterns,
                     Refinement& refine, std::size_t start, std::size_t end, bool multi,
                     std::size_t ordinal, std::vector<ReflectionList>& lists) {
    auto structure = std::make_shared<Structure>();
    const auto phase = pcr.require("nat ", start + 1, end);
    const auto name = std::find_if(pcr.lines.begin() + static_cast<std::ptrdiff_t>(start + 1),
                                   pcr.lines.begin() + static_cast<std::ptrdiff_t>(phase),
                                   [](const auto& line) { return !line.text.empty(); });
    auto title = name->text.empty() ? std::string("phase") : name->text;
    if (lower(title).starts_with("name:")) {
        title = trim(std::string_view(title).substr(5));
    }
    const auto labels = words(title);
    if (labels.empty()) {
        pcr.fail("Missing FullProf phase name", start);
    }
    const auto base = detail::imported_name(labels.front(), "phase");
    structure->name = base;
    for (unsigned i = 2; std::any_of(project.structures.begin(), project.structures.end(), [&](const auto& held) {
             return datablock_key(held->name.value(), "structure") == datablock_key(structure->name.value(), "structure");
         }); ++i) {
        const auto suffix = "_" + std::to_string(i);
        structure->name = base.substr(0, 31 - suffix.size()) + suffix;
    }
    const auto kind = phase_kind(pcr, phase, end, multi, labels);
    const auto& options = kind.options;
    const int count = kind.count;
    const auto nvk = kind.nvk;
    const bool legacy_magnetic = kind.legacy_magnetic;
    const bool mode_phase = kind.mode_phase;
    const bool nuclear_mode_phase = kind.nuclear_mode_phase;
    const bool classic_magnetic = kind.classic_magnetic;
    const bool magnetic = kind.magnetic;
    const bool magnetic_only = kind.magnetic_only;
    const bool spherical = kind.spherical;
    const bool le_bail = kind.le_bail;
    const bool fixed_intensities = kind.fixed_intensities;
    const bool stephens = kind.stephens;
    const bool quadratic = kind.quadratic;
    const double str = kind.str;
    if (classic_magnetic) {
        zero_propagation_vectors(pcr, phase, end, integer(std::abs(options[nvk]), pcr.path.string()));
    }
    const auto d_limits = magnetic ? phase_d_limits(pcr, start, phase) : std::map<std::size_t, double>{};
    if (le_bail) {
        structure->calc_method = "le_bail";
    } else if (fixed_intensities) {
        structure->calc_method = "pawley";
    }
    const auto per_pattern = read_phase_patterns(pcr, patterns, structure, phase, end, multi, options, count, le_bail,
                                                 fixed_intensities, classic_magnetic);
    const auto& reflection_files = per_pattern.reflection_files;
    const auto& contributions = per_pattern.contributions;
    const auto& axes = per_pattern.axes;
    const auto& special_counts = per_pattern.special_counts;
    const double brindley = per_pattern.brindley;
    const bool listed = per_pattern.listed;
    auto atom_header = pcr.header("atom ", phase, end);
    if (atom_header == end && (le_bail || fixed_intensities) && count == 0) {
        // A Le Bail phase without atoms may leave out the atom header; its space group then comes
        // before its first profile block.
        atom_header = pcr.require("profile parameters for pattern", phase, end);
    }
    if (atom_header == end) {
        atom_header = pcr.require("atom ", phase, end);
    }
    phase_symmetry(pcr, structure, phase, atom_header, end, classic_magnetic, legacy_magnetic, mode_phase, magnetic,
                   listed);

    auto first_cell = pcr.require("a ", atom_header, end);
    const auto cell = pair_after(pcr, first_cell, end, 6);
    refine.set(structure->cell.parameters(), cell.values, cell.codes);
    if (magnetic || listed) {
        (void)adopt_magnetic_family_setting(*structure);
    }
    read_phase_intensity_files(pcr, structure, patterns, contributions, reflection_files, listed, fixed_intensities,
                               multi, ordinal, phase, lists);
    PhaseAtoms atoms = read_phase_atoms(pcr, structure, refine, atom_header, first_cell, count, classic_magnetic,
                                        magnetic, spherical);
    auto& moments = atoms.moments;
    auto& external_ions = atoms.external_ions;
    auto& occupancies = atoms.occupancies;
    auto& nominal_mass = atoms.nominal_mass;
    auto& mass_known = atoms.mass_known;
    auto& largest_site = atoms.largest_site;
    auto& orbit_occupancies = atoms.orbit_occupancies;
    auto& site_rotations = atoms.site_rotations;
    set_phase_moments(pcr, structure, refine, moments, external_ions);
    const double occupancy_factor = occupancy_scale(pcr, phase, orbit_occupancies, largest_site, mass_known,
                                                    nominal_mass, options[multi ? 7 : 11], brindley);
    for (const auto& [site, occupancy] : occupancies) {
        refine.set(site->occupancy,
                   {occupancy_factor == 1. ? occupancy.value : Number(occupancy.value / occupancy_factor), occupancy.code, occupancy.multiplier / occupancy_factor});
    }
    if (magnetic_only) {
        if (!magnetic) {
            pcr.fail("FullProf MAG_ONLY requires a combined magnetic phase", phase);
        }
        std::map<std::string, double> nuclear_lengths;
        for (const auto& site : structure->atom_sites) {
            nuclear_lengths.emplace(site->type_symbol.value(), 0.);
        }
        structure->scattering_lengths_fm = std::move(nuclear_lengths);
    }
    finish_phase_model(pcr, structure, refine, start, phase, atom_header, end, mode_phase, nuclear_mode_phase, magnetic,
                       site_rotations);
    project.structures.push_back(structure);

    const auto prefix = patterns.front().single_crystal() ? "scale, extinction and cell parameters for pattern"
                                                          : "profile parameters for pattern";
    const auto profiles = headers(pcr, prefix, atom_header, end);
    std::size_t profile_number = 0;
    std::optional<Coded> overall_b;
    for (std::size_t i = 0; i < patterns.size(); ++i) {
        if (contributions[i] == 0.) {
            continue;
        }
        if (contributions[i] != 1. || profile_number >= profiles.size()) {
            pcr.fail("Invalid FullProf phase contributions", phase);
        }
        auto& pattern = patterns[i];
        if (!pattern.enabled) {
            ++profile_number;
            continue;
        }
        const auto begin = profiles[profile_number++];
        const auto limit = profile_number < profiles.size() ? profiles[profile_number] : end;
        const auto my_cell = pair_after(pcr, pcr.require("a ", begin, limit), limit, 6);
        if (my_cell.values != cell.values || my_cell.codes != cell.codes) {
            pcr.fail("EDI shares one cell across the experiments of a structure", begin);
        }
        auto link = std::make_shared<LinkedStructure>();
        link->structure_id = structure->name.value();
        // The limit is a powder pattern's: a single crystal lists its measured reflections.
        if (const auto limit_d = d_limits.find(i + 1); limit_d != d_limits.end() && !pattern.single_crystal()) {
            link->magnetic_d_min_mode = std::string("manual");
            link->magnetic_d_min = limit_d->second;
        }
        pattern.model->linked_structures.push_back(link);
        if (pattern.single_crystal()) {
            single_crystal_phase(pcr, pattern, begin, limit, le_bail, fixed_intensities, occupancy_factor, multi,
                                 options, phase, atom_header);
            continue;
        }
        const auto scale = pair_after(pcr, pcr.require("scale ", begin, limit), limit, 6, 5);
        const std::size_t strain_end = stephens ? std::min<std::size_t>(6, scale.values.size()) : scale.values.size();
        pcr.zero(scale.values, 3, strain_end, "phase strain");
        pcr.zero(scale.codes, 3, std::min(strain_end, scale.codes.size()), "phase strain code");
        const auto bov = scale.at(2);
        if (overall_b &&
            (overall_b->value != bov.value || overall_b->code != bov.code)) {
            pcr.fail("FullProf overall B factor differs across the experiments of a structure", begin);
        }
        overall_b = bov;
        pattern.overall_displacements.emplace(structure->name.value(), bov);
        // A time-of-flight phase's Extinc is crysta's Sabine extinction of its link (ADR-0147). It multiplies
        // FullProf's own F squared, so it changes with the occupancies and the amplitude as the scale does.
        const double intensity_units =
            occupancy_factor * occupancy_factor * fullprof_powder_scale_in_native_units(*structure);
        if (pattern.tof() && (scale.values[1] != 0. || scale.codes[1] != 0.)) {
            refine.set(link->extinction, scale.at(1, intensity_units));
        }
        refine.set(link->scale, scale.at(0, pattern.scale_factor * intensity_units));
        const auto shape = pair_after(pcr, pcr.require("pref1 ", begin, limit), limit, 6);
        const bool has_texture = (shape.values[0] != 0. && shape.values[0] != 1.) ||
                                 shape.values[1] != 0. || shape.codes[0] != 0. || shape.codes[1] != 0.;
        if (has_texture) {
            if (pattern.tof() || pattern.orientation != 1 || shape.values[0] <= 0. ||
                shape.values[1] < 0. || shape.values[1] > 1.) {
                pcr.fail("Unsupported FullProf preferred orientation", begin);
            }
            auto row = std::make_shared<PrefOrient>();
            row->structure_id = structure->name.value();
            row->index_h = integer(axes[i][0], pcr.path.string());
            row->index_k = integer(axes[i][1], pcr.path.string());
            row->index_l = integer(axes[i][2], pcr.path.string());
            if (row->index_h == 0 && row->index_k == 0 && row->index_l == 0) {
                pcr.fail("FullProf preferred orientation has a zero direction", begin);
            }
            pattern.model->preferred_orientation.push_back(row);
            refine.set(row->march_r, shape.at(0));
            refine.set(row->march_random_fract, shape.at(1));
        }
        if (pattern.tof()) {
            tof_phase_profile(pcr, pattern, link, refine, structure, begin, limit, shape, special_counts, i, quadratic,
                              stephens);
        } else {
            cw_phase_profile(pcr, pattern, link, refine, structure, begin, limit, scale, shape, quadratic, stephens,
                             multi, magnetic, str);
        }
    }
    if (profile_number != profiles.size()) {
        pcr.fail("Unexpected FullProf phase profile block", phase);
    }
    if (overall_b && (overall_b->value != 0. || overall_b->code != 0.)) {
        for (const auto& site : structure->atom_sites) {
            if (site->adp_type.value() != "Biso") {
                pcr.fail("FullProf overall B with anisotropic displacement needs a tensor conversion", phase);
            }
            auto& adp = site->adp_iso;
            if (overall_b->code != 0. && refine.codes.contains(&adp)) {
                pcr.fail("FullProf overall B and a site Biso both vary", phase);
            }
            refine.set(adp, {added(number_of(adp), overall_b->value), overall_b->code});
        }
    }
}

void classic_magnetic_overlay(const PCR& pcr, Project& project, Pattern& pattern, Refinement& refine,
                              std::size_t start, std::size_t phase, std::size_t end, const Row& options) {
    if (pattern.tof() || pattern.xray() || pattern.single_crystal() || options[7] != 0. ||
        options[8] != -1. || options[9] != 0. || options[12] != 0. ||
        options[1] != 0. || options[2] != 0.) {
        pcr.fail("FullProf magnetic phase requires a commensurate crystallographic overlay", phase);
    }
    const auto atom_header = pcr.require("atom ", phase + 1, end);
    const auto profile = pcr.require("profile parameters for pattern", atom_header + 1, end);
    const auto cell = pair_after(pcr, pcr.require("a ", profile, end), end, 6);
    const auto scale = pair_after(pcr, pcr.require("scale ", profile, end), end, 6, 5);
    const auto width = pair_after(pcr, pcr.require("u ", profile, end), end, 7);
    const auto shape = pair_after(pcr, pcr.require("pref1 ", profile, end), end, 6);
    pcr.zero(scale.values, 3, scale.values.size(), "magnetic overlay strain");
    pcr.zero(scale.codes, 3, scale.codes.size(), "magnetic overlay strain code");
    const auto bov = scale.at(2);
    const auto code_of = [&](Parameter& parameter) {
        const auto found = refine.codes.find(&parameter);
        return found == refine.codes.end() ? 0. : found->second.code;
    };
    Structure* matched = nullptr;
    for (const auto& structure : project.structures) {
        if (structure_magnetic(*structure)) {
            continue;
        }
        const auto link = std::find_if(pattern.model->linked_structures.begin(), pattern.model->linked_structures.end(),
                                       [&](const auto& held) { return held->structure_id.value() == structure->name.value(); });
        if (link == pattern.model->linked_structures.end() || (*link)->scale.value.get() != scale.values[0] ||
            code_of((*link)->scale) != scale.codes[0]) {
            continue;
        }
        const auto displacement = pattern.overall_displacements.find(structure->name.value());
        if (displacement == pattern.overall_displacements.end() ||
            displacement->second.value != bov.value || displacement->second.code != bov.code) {
            continue;
        }
        const auto parameters = structure->cell.parameters();
        bool equal = true;
        for (std::size_t i = 0; i < parameters.size(); ++i) {
            equal = equal && parameters[i]->value.get() == cell.values[i] && code_of(*parameters[i]) == cell.codes[i];
        }
        if (equal) {
            if (matched) {
                pcr.fail("Multiple nuclear phases match this FullProf magnetic overlay", phase);
            }
            matched = structure.get();
        }
    }
    if (!matched) {
        pcr.fail("FullProf magnetic overlay has no nuclear phase with matching scale, cell and overall B", phase);
    }
    auto& structure = *matched;
    // The overlay's DLIM for its one pattern limits the nuclear phase it joins there.
    if (const auto limits = phase_d_limits(pcr, start, phase); !limits.empty()) {
        const auto d = limits.find(1);
        if (d == limits.end() || limits.size() != 1) {
            pcr.fail("FullProf DLIM of a single-pattern magnetic overlay names a pattern other than 1", phase);
        }
        for (const auto& link : pattern.model->linked_structures) {
            if (link->structure_id.value() == structure.name.value()) {
                link->magnetic_d_min_mode = std::string("manual");
                link->magnetic_d_min = d->second;
            }
        }
    }
    const auto nuclear_profile = pattern.cw_source_profiles.find(structure.name.value());
    if (nuclear_profile == pattern.cw_source_profiles.end() ||
        nuclear_profile->second != classic_cw_source_signature(pcr, profile, end, width, shape, scale, options[9])) {
        pcr.fail("FullProf magnetic and nuclear overlays use different powder profiles", profile);
    }
    const auto count_line = pcr.require("nsym cen laue magmat", phase + 1, atom_header);
    auto magnetic = classic_magnetic_operators(pcr, phase, count_line, atom_header);
    struct SiteMoment {
        Row values;
        Row codes;
        MagneticType type;
        std::size_t line = 0;
    };
    std::vector<SiteMoment> sites;
    auto row = atom_header;
    const int atoms = integer(options[0], pcr.path.string());
    for (int i = 0; i < atoms; ++i) {
        row = pcr.next(row + 1, profile);
        const auto fields = words(pcr.lines[row].text);
        if (fields.size() != 12) {
            pcr.fail("Incomplete FullProf magnetic overlay site", row);
        }
        auto values = numbers(Words(fields.begin() + 2, fields.end()), pcr.path.string());
        if (values[0] != 1. || values[1] != 0.) {
            pcr.fail("Unsupported FullProf magnetic operator or propagation vector", row);
        }
        auto type = magnetic_type(pcr, fields[1], row);
        row = pcr.next(row + 1, profile);
        auto codes = pcr.row(row, 8);
        if (!pcr.refinement_enabled) {
            std::fill(codes.begin(), codes.end(), 0.);
        }
        if (bov.code != 0.) {
            if (codes[3] != 0.) {
                pcr.fail("FullProf magnetic overlay varies both Biso and overall B", row);
            }
            codes[3] = bov.code;
        }
        const auto imaginary = pair_after(pcr, row, profile, 7);
        pcr.zero(imaginary.values, 0, 7, "imaginary magnetic moment or phase");
        pcr.zero(imaginary.codes, 0, 7, "imaginary magnetic moment code or phase");
        sites.push_back({std::move(values), std::move(codes), std::move(type), row});
        row = pcr.next(pcr.next(row + 1, profile) + 1, profile);
    }
    const auto positions = wyckoff_positions(structure);
    const bool enumerated = options[6] > 0. && magnetic.operations.size() == 1 &&
                            magnetic.operations.front().second == "x,y,z,+1" && positions.size() > 1;
    if (enumerated && magnetic.centerings.size() > 1) {
        // FullProf repeats the listed atoms by the phase's lattice: write them out, each set with its atom's codes.
        std::vector<SiteMoment> repeated;
        for (auto item : sites) {
            for (std::size_t code = 5; code < 8; ++code) {
                item.codes[code] = refine.shared_code(item.codes[code]);
            }
            for (const auto& centring : magnetic.centerings) {
                const auto shift = crysta::parse_magnetic_operation(centring.second).translation;
                auto image = item;
                for (std::size_t axis = 0; axis < 3; ++axis) {
                    image.values[axis + 2] = added(image.values[axis + 2], Number(shift[axis]));
                }
                const auto listed = std::ranges::find_if(sites, [&](const SiteMoment& other) {
                    return shift != std::array<double, 3>{} && other.type.ion == item.type.ion &&
                           std::abs(std::remainder(other.values[2] - image.values[2], 1.)) < 1.e-5 &&
                           std::abs(std::remainder(other.values[3] - image.values[3], 1.)) < 1.e-5 &&
                           std::abs(std::remainder(other.values[4] - image.values[4], 1.)) < 1.e-5;
                });
                if (listed != sites.end()) {
                    pcr.fail(std::string("FullProf magnetic phase lists an atom that its lattice ") +
                                 classic_magnetic_lattice(pcr, phase, count_line) +
                                 " already repeats, so its moment would count more than once; write the symbol with P, "
                                 "or list one atom of each set",
                             listed->line);
                }
                repeated.push_back(std::move(image));
            }
        }
        sites = std::move(repeated);
    } else if (const char lattice = classic_magnetic_lattice(pcr, phase, count_line);
               magnetic.centerings.size() > 1 && structure.space_group.name_h_m.value().front() != lattice) {
        pcr.fail(std::string("FullProf magnetic phase repeats its atoms by lattice ") + lattice +
                     ", which its nuclear phase does not have; list every magnetic atom under a P symbol",
                 count_line);
    }
    if (enumerated) {
        std::vector<FullProfEnumeratedMoment> moments;
        for (const auto& item : sites) {
            pcr.zero(item.codes, 0, 3, "moving coordinates in an enumerated magnetic overlay");
            pcr.zero(item.codes, 4, 5, "varying occupancy in an enumerated magnetic overlay");
            const auto& v = item.values;
            const auto& c = item.codes;
            const auto ion = (item.type.radial ? "J" : "M") + item.type.ion;
            moments.push_back({ion, {v[2], v[3], v[4]}, {v[7], v[8], v[9]}, {c[5], c[6], c[7]}, v[6], v[5], c[3]});
        }
        const auto inferred = fullprof_magnetic_overlay_group(structure, moments);
        if (!inferred) {
            pcr.fail("Enumerated FullProf moments do not preserve the nuclear site's symmetry and directions", phase);
        }
        magnetic = *inferred;
    }
    if (positions.empty()) {
        pcr.fail("FullProf magnetic overlay does not resolve nuclear Wyckoff positions", phase);
    }
    const int general = std::max_element(positions.begin(), positions.end(), [](const auto& a, const auto& b) {
        return a.multiplicity < b.multiplicity;
    })->multiplicity;
    structure.magnetic = std::move(magnetic);
    identify_declared_magnetic_family(structure);
    if (wyckoff_positions(structure).empty()) {
        pcr.fail("FullProf magnetic overlay does not preserve the nuclear symmetry", phase);
    }
    std::size_t represented = 0;
    for (const auto& item : sites) {
        const auto& values = item.values;
        const auto& codes = item.codes;
        const auto match = [&](const auto& site) {
            return element_of(site->type_symbol.value()) == item.type.element &&
                std::abs(std::remainder(site->fract_x.value.get() - values[2], 1.)) < 1.e-5 &&
                std::abs(std::remainder(site->fract_y.value.get() - values[3], 1.)) < 1.e-5 &&
                std::abs(std::remainder(site->fract_z.value.get() - values[4], 1.)) < 1.e-5;
        };
        const auto site = std::find_if(structure.atom_sites.begin(), structure.atom_sites.end(), match);
        if (enumerated && site == structure.atom_sites.end()) {
            continue;  // Symmetry expansion of a representative supplies this observed moment.
        }
        if (site == structure.atom_sites.end() || std::count_if(structure.atom_sites.begin(), structure.atom_sites.end(), match) != 1 ||
            (*site)->adp_type.value() != "Biso" || (*site)->adp_iso.value.get() != values[5] + bov.value) {
            pcr.fail("FullProf magnetic overlay site does not match one nuclear site", item.line);
        }
        const auto wyckoff = std::find_if(positions.begin(), positions.end(), [&](const auto& position) {
            return position.letter == (*site)->wyckoff_letter.value();
        });
        if (wyckoff == positions.end()) {
            pcr.fail("FullProf magnetic overlay has an unknown nuclear Wyckoff position", item.line);
        }
        const auto chemical_occupancy = enumerated ? values[6] : values[6] * general / wyckoff->multiplicity;
        if (std::abs(chemical_occupancy - (*site)->occupancy.value.get()) > 1.e-5) {
            pcr.fail("FullProf magnetic overlay uses a different occupancy", item.line);
        }
        const std::array<Parameter*, 5> structural{&(*site)->fract_x, &(*site)->fract_y, &(*site)->fract_z,
                                                    &(*site)->adp_iso, &(*site)->occupancy};
        for (std::size_t field = 0; field < structural.size(); ++field) {
            if (codes[field] != code_of(*structural[field])) {
                pcr.fail("FullProf magnetic overlay refines a separate structural parameter", item.line);
            }
        }
        magnetic_moment(pcr, structure, **site, item.type, refine, Row(values.begin() + 7, values.end()),
                        Row(codes.begin() + 5, codes.end()), options[6] < 0., item.line);
        represented += enumerated ? static_cast<std::size_t>(wyckoff->multiplicity) : 1U;
    }
    if (represented != sites.size()) {
        pcr.fail("Enumerated FullProf magnetic orbits do not match the native sites", phase);
    }
    check_magnetic_acceptance(structure);
    complete_atom_site_moments(structure, true);  // an import: restored where lettered, else detected once
}

std::vector<std::size_t> phase_starts(const PCR& pcr) {
    std::vector<std::size_t> phases;
    std::size_t previous = pcr.lines.size();
    for (const auto i : headers(pcr, "data for phase", 0, pcr.lines.size())) {
        if (previous == pcr.lines.size() ||
            std::any_of(pcr.lines.begin() + static_cast<std::ptrdiff_t>(previous + 1),
                        pcr.lines.begin() + static_cast<std::ptrdiff_t>(i),
                        [](const Line& line) { return !line.text.empty(); })) {
            phases.push_back(i);
        }
        previous = i;
    }
    if (phases.empty()) {
        for (const auto declaration : headers(pcr, "nat ", 1, pcr.lines.size())) {
            auto title = declaration;
            while (title > 1) {
                --title;
                if (!pcr.lines[title].text.empty()) break;
            }
            const auto& text = pcr.lines[title].text;
            if (title > 1 && !text.empty() && std::isalpha(static_cast<unsigned char>(text.front())) &&
                pcr.lines[title - 1].text.empty()) {
                phases.push_back(title - 1);
            }
        }
    }
    if (phases.empty()) {
        pcr.fail("No labelled FullProf phase blocks");
    }
    return phases;
}

bool cw_resolution_file(const Pattern& pattern) {
    return !pattern.tof() && pattern.resolution_format >= 1 && pattern.resolution_format <= 4;
}

// The one place a pattern's profile is decided. A constant-wavelength resolution file sets the job's Npr to 7, and a
// phase's own Npr (the phase block's, in a multi-pattern pcr the per-pattern line's) replaces either (fp2k 8.50). The
// phases of one pattern must agree, since an experiment has one profile family.
void resolve_pattern_profiles(const PCR& pcr, const std::vector<std::size_t>& phases,
                              std::vector<Pattern>& patterns, bool multi) {
    for (auto& pattern : patterns) {
        if (cw_resolution_file(pattern)) pattern.profile = 7;
    }
    std::vector<std::optional<int>> profiles(patterns.size());
    const auto claim = [&](std::size_t bank, double npr, std::size_t line) {
        const int profile = npr == 0. ? patterns[bank].profile : integer(npr, pcr.path.string());
        if (cw_resolution_file(patterns[bank]) && profile != 7) {
            pcr.fail("FullProf draws this phase with its own peak shape (Npr=" + std::to_string(profile) +
                         ") beside the resolution file; EDI reads a resolution file with the phase's Npr 0 or 7",
                     line);
        }
        if (const auto& known = profiles[bank]; known && *known != profile) {
            pcr.fail("EDI requires a common profile family for the phases in a powder pattern", line);
        }
        profiles[bank] = profile;
    };
    for (std::size_t phase = 0; phase < phases.size(); ++phase) {
        const auto end = phase + 1 < phases.size() ? phases[phase + 1] : pcr.lines.size();
        if (!multi) {
            if (patterns.front().single_crystal()) break;
            const auto options = pcr.require("nat ", phases[phase], end);
            claim(0, pcr.after(options, end, 15)[13], options);
            continue;
        }
        auto line = pcr.require("contributions", phases[phase], end);
        const auto contributions = pcr.after(line, end, patterns.size());
        for (std::size_t bank = 0; bank < patterns.size(); ++bank) {
            if (contributions[bank] != 1.) {
                continue;
            }
            line = pcr.require("irf ", line + 1, end);
            if (!patterns[bank].enabled) {
                continue;
            }
            claim(bank, pcr.after(line, end, 3)[1], line);
        }
    }
    for (std::size_t bank = 0; bank < patterns.size(); ++bank) {
        patterns[bank].profile = profiles[bank].value_or(patterns[bank].profile);
    }
}

// The patterns a control file declares, on or off (NPATT), with their weights (W_PAT).
std::vector<Pattern> declared_patterns(const PCR& pcr, std::size_t job_header, bool multi) {
    std::size_t count = 1;
    Words npatt;
    Row weights;
    if (multi) {
        for (std::size_t i = 0; i < job_header; ++i) {
            auto fields = words(pcr.lines[i].text);
            if (!fields.empty() && lower(fields.front()) == "npatt") {
                npatt = std::move(fields);
            } else if (!fields.empty() && lower(fields.front()) == "w_pat") {
                weights = numbers(Words(fields.begin() + 1, fields.end()), pcr.path.string());
            }
        }
        if (npatt.size() < 2) {
            pcr.fail("Missing FullProf NPATT declaration");
        }
        const auto n = integer(number(npatt[1], pcr.path.string()), pcr.path.string());
        if (n < 1 || n > 99) {
            pcr.fail("Invalid FullProf pattern count");
        }
        count = static_cast<std::size_t>(n);
        if ((npatt.size() != 2 && npatt.size() < count + 2) || (!weights.empty() && weights.size() != count)) {
            pcr.fail("Invalid FullProf pattern flags or weights");
        }
    }
    std::vector<Pattern> patterns(count);
    for (std::size_t i = 0; i < count; ++i) {
        auto& pattern = patterns[i];
        pattern.model->name = count == 1 ? "pattern" : "pattern_" + std::to_string(i + 1);
        pattern.model->linked_structures.clear();
        if (multi) {
            const auto flag = npatt.size() == 2 ? std::string("1") : npatt[i + 2];
            if (flag != "0" && flag != "1") {
                pcr.fail("Invalid FullProf pattern flag");
            }
            pattern.enabled = flag == "1";
            if (!weights.empty() && weights[i] <= 0. && pattern.enabled) {
                pcr.fail("A FullProf weight must be positive for an active pattern");
            }
            if (!weights.empty()) {
                pattern.model->dataset_weight = weights[i];
            }
        }
    }
    return patterns;
}

// The rest of the job row of a pattern that is not switched off.
void read_active_job(const PCR& pcr, Pattern& pattern, const Row& job, std::size_t job_line, bool multi,
                     bool integrated) {
    const std::size_t uni = multi ? 10 : 15;
    if (pcr.refinement_enabled && job[multi ? 6 : 8] != 0.) {
        pcr.fail("FullProf refinement weighting (Iwg) needs an equivalent residual", job_line);
    }
    pattern.polarization_model = integer(job[multi ? 7 : 9], pcr.path.string());
    pattern.profile = integer(job[1], pcr.path.string());
    pattern.point_step = integer(job[multi ? 9 : 12], pcr.path.string());
    pattern.orientation = integer(job[multi ? 5 : 6], pcr.path.string());
    if (pattern.scattering_count < 0 || pattern.scattering_count > 99) {
        pcr.fail("Unsupported FullProf tabulated scattering factors", job_line);
    }
    if (!integrated && pattern.orientation != 0 && pattern.orientation != 1) {
        pcr.fail("Unsupported FullProf preferred orientation (Nor=" + std::to_string(pattern.orientation) + ")",
                 job_line);
    }
    if (pattern.job < -3 || pattern.job == -2 || pattern.job > 3 ||
        job[uni] != (pattern.tof() && !integrated ? 1. : 0.) ||
        pattern.exclusions < 0 || pattern.background > 10000) {
        pcr.fail("Unsupported FullProf Job or axis Uni, or invalid point count", job_line);
    }
}

// The job and output rows of every pattern. The two line numbers end at the last pattern's rows.
void read_job_rows(const PCR& pcr, std::vector<Pattern>& patterns, std::size_t output_header, std::size_t ncy,
                   bool multi, bool integrated, std::size_t& job_line, std::size_t& output_line) {
    for (auto& pattern : patterns) {
        job_line = pcr.next(job_line + 1, output_header);
        const auto job = pcr.row(job_line, multi ? 12 : 19);
        pattern.job = integer(job[0], pcr.path.string());
        pattern.background = integer(job[multi ? 2 : 3], pcr.path.string());
        pattern.exclusions = integer(job[multi ? 3 : 4], pcr.path.string());
        pattern.scattering_count = integer(job[multi ? 4 : 5], pcr.path.string());
        pattern.resolution_format = integer(job[multi ? 8 : 11], pcr.path.string());
        if (!pattern.enabled) {
            // Switched off (NPATT): only what finds the next pattern's lines is read.
            output_line = pcr.next(output_line + 1, ncy);
            continue;
        }
        read_active_job(pcr, pattern, job, job_line, multi, integrated);
        output_line = pcr.next(output_line + 1, ncy);
        const auto output = pcr.row(output_line, multi ? 11 : 17);
        pattern.format = integer(output[multi ? 7 : 10], pcr.path.string());
        if (!integrated && job[multi ? 11 : 16] != 0.) {
            pcr.fail("Unsupported FullProf intensity correction file (Cor)", job_line);
        }
        if (multi && job.size() > 13 && job[13] != 0.) {
            pcr.fail("FullProf joint powder and integrated-intensity refinement needs a mixed residual", job_line);
        }
        if (multi && job.size() > 12 && job[12] != 0.) {
            pcr.fail("Unsupported FullProf anomalous-scattering input", job_line);
        }
    }
}

// The data file of every pattern of several, named in the header.
void read_data_file_names(const PCR& pcr, std::vector<Pattern>& patterns, std::size_t job_line,
                          std::size_t output_header) {
    auto file = pcr.require("file names of data", job_line, output_header);
    const auto names_end = std::min(pcr.header("resolution file", file + 1, output_header),
                                    pcr.header("mat ", file + 1, output_header));
    const auto names = std::count_if(pcr.lines.begin() + static_cast<std::ptrdiff_t>(file + 1),
                                     pcr.lines.begin() + static_cast<std::ptrdiff_t>(names_end),
                                     [](const Line& line) { return !line.text.empty(); });
    // FullProf reads no name for a simulated constant-wavelength pattern, so a file may leave it out.
    const bool simulations_unnamed = static_cast<std::size_t>(names) < patterns.size();
    for (auto& pattern : patterns) {
        if (simulations_unnamed && pattern.simulation() && !pattern.tof()) {
            if (!pattern.enabled) {
                note("FullProf " + pattern.model->name.value() + " is switched off in NPATT and is not read");
            }
            continue;
        }
        file = pcr.next(file + 1, names_end);
        const auto& name = pcr.lines[file].text;
        if (name.size() > 1 && ((name.front() == '"' && name.back() == '"') ||
                                  (name.front() == '\'' && name.back() == '\''))) {
            pattern.file = name.substr(1, name.size() - 2);
        } else {
            pattern.file = name;
        }
        if (!pattern.enabled) {
            note("FullProf " + pattern.model->name.value() + " (" + pattern.file +
                 ") is switched off in NPATT and is not read");
        }
    }
}

// The data file of a single pattern, named in a comment above its job row.
void read_data_file_comment(const PCR& pcr, Pattern& pattern, std::size_t job_header) {
    for (std::size_t i = 0; i < job_header; ++i) {
        const auto comment = lower(pcr.lines[i].original_comment);
        const auto marker = comment.find("dat-file:");
        if (marker != std::string::npos) {
            const auto offset = marker + 9;
            // The single-pattern comment is saved by FullProf as a record of the last run.
            // Its basename is useful for the installed suite examples, which share data files.
            auto code = std::string_view(pcr.lines[i].original_comment)
                            .substr(offset, comment.find(',', offset) - offset);
            code = code.substr(0, code.find('\0'));
            pattern.file = trim(code);
        }
    }
}

// The resolution file (Res) of every pattern that has one.
void read_resolution_files(const PCR& pcr, std::vector<Pattern>& patterns, std::size_t job_line,
                           std::size_t output_header) {
    auto resolution_row = job_line;
    for (auto& pattern : patterns) {
        if (pattern.resolution_format == 0) {
            continue;
        }
        const auto header = pcr.require("resolution file", resolution_row + 1, output_header);
        resolution_row = pcr.next(header + 1, output_header);
        if (!pattern.enabled) {
            continue;
        }
        const int res = pattern.resolution_format;
        // Res=6 is FullProf's crossover, read with its own pcr profile (Npr 10).
        if (pattern.tof() ? (pattern.profile == 9 && res == 5) || (pattern.profile == 10 && res == 6)
                          : cw_resolution_file(pattern)) {
            pattern.resolution = read_irf(resolution_path(pcr, resolution_row).string(), res);
            if (pattern.resolution->banks.size() != 1) {
                pcr.fail("The FullProf resolution file " + pattern.resolution->name + " holds " +
                             std::to_string(pattern.resolution->banks.size()) + " banks; EDI reads a one-bank file here",
                         resolution_row);
            }
        } else {
            pcr.fail("Unsupported FullProf resolution model Res=" + std::to_string(pattern.resolution_format), header);
        }
    }
}

// The scattering lengths a pattern gives. The line number ends at the last of them, also for a pattern that is off.
void read_neutron_lengths(const PCR& pcr, Pattern& pattern, std::size_t end, std::size_t& scattering_row) {
    scattering_row = pcr.require("additional scattering factors", scattering_row + 1, end);
    for (int i = 0; i < pattern.scattering_count; ++i) {
        scattering_row = pcr.next(scattering_row + 1, end);
        if (!pattern.enabled) {
            continue;
        }
        const auto fields = words(pcr.lines[scattering_row].text);
        if (pattern.xray()) {
            if (fields.size() != 4 || number(fields[3], pcr.path.string()) != 2.) {
                pcr.fail("Unsupported FullProf X-ray form factor; EDI reads f' and f'' alone (ITY=2)",
                         scattering_row);
            }
            const std::array shift{number(fields[1], pcr.path.string()), number(fields[2], pcr.path.string())};
            if (!pattern.xray_dispersion.emplace(element(fields[0]), shift).second) {
                pcr.fail("Duplicate FullProf f' and f'' for " + fields[0], scattering_row);
            }
            continue;
        }
        if (fields.size() != 4 || number(fields[2], pcr.path.string()) != 0. ||
            number(fields[3], pcr.path.string()) != 0.) {
            pcr.fail("FullProf neutron overrides must be real constant scattering lengths", scattering_row);
        }
        const auto type = element(fields[0]);
        if (!pattern.neutron_lengths.emplace(type, 10. * number(fields[1], pcr.path.string())).second) {
            pcr.fail("Duplicate FullProf neutron scattering length for " + type, scattering_row);
        }
    }
}

// The excluded regions of a pattern, below the header row at `exclusions`.
void read_excluded_regions(const PCR& pcr, Pattern& pattern, std::size_t exclusions, std::size_t end) {
    auto row = exclusions;
    for (int i = 0; i < pattern.exclusions; ++i) {
        row = pcr.next(row + 1, end);
        const auto interval = pcr.row(row, 2);
        if (interval[0] == interval[1] &&
            (interval[0] == 0. || interval[0] < pattern.lo || interval[0] > pattern.hi)) {
            continue;  // A legacy unused exclusion row outside the fitted range.
        }
        if (!is_excluded_range(interval[0], interval[1])) {
            pcr.fail("FullProf exclusion ends before it starts", row);
        }
        pattern.model->excluded_regions.push_back(std::make_shared<ExcludedRegion>(interval[0], interval[1]));
    }
}

std::vector<Pattern> patterns_from_header(const PCR& pcr, const std::vector<std::size_t>& phases,
                                         bool multi, bool integrated,
                                         Project& project, Refinement& refine) {
    const auto end = phases.front();
    const auto job_header = pcr.require("job ", 0, end);
    const auto output_header = pcr.require("ipr ", job_header, end);
    const auto ncy = pcr.require("ncy ", output_header, end);
    const auto cycles = integer(pcr.after(ncy, end, 1)[0], pcr.path.string());
    if (cycles > 0) {
        project.minimizer_max_iterations = cycles;
    }
    auto patterns = declared_patterns(pcr, job_header, multi);
    if (std::ranges::count(patterns, true, &Pattern::enabled) > 1) {
        project.fitting_mode = "joint";
    }
    auto job_line = job_header;
    auto output_line = output_header;
    read_job_rows(pcr, patterns, output_header, ncy, multi, integrated, job_line, output_line);
    if (multi) {
        resolve_pattern_profiles(pcr, phases, patterns, true);
        read_data_file_names(pcr, patterns, job_line, output_header);
    } else {
        patterns.front().default_companion = true;
        read_data_file_comment(pcr, patterns.front(), job_header);
        const auto phase = pcr.require("nat ", end, pcr.lines.size());
        const auto phase_flags = pcr.after(phase, pcr.lines.size(), 15);
        if (phase_flags[7] == 4. && patterns.front().profile == 0) {
            patterns.front().model->reflections.emplace();
        } else if (phase_flags[7] != 0. &&
                   !(phase_flags[6] == 2. && (phase_flags[7] == 1. || phase_flags[7] == 2.))) {
            // A profile-matching phase's reflection or intensity file is read with the phase.
            pcr.fail("Unsupported FullProf external reflection model (Irf)", phase);
        }
        resolve_pattern_profiles(pcr, phases, patterns, false);
    }

    read_resolution_files(pcr, patterns, job_line, output_header);

    auto source_range = ncy;
    auto setup = output_line;
    auto calibration = ncy;
    auto points = ncy;
    auto exclusions = ncy;
    auto coeffs = ncy;
    auto scattering_row = ncy;
    for (auto& pattern : patterns) {
        if (pattern.scattering_count != 0) {
            read_neutron_lengths(pcr, pattern, end, scattering_row);
        }
        if (pattern.single_crystal()) {
            configure_pattern(pcr, pattern, refine, 0, 0, 0, end, false);
            continue;
        }
        setup = pcr.require(pattern.tof() ? "bkpos " : "lambda1 ", setup + 1, ncy);
        calibration = pcr.require("zero ", calibration + 1, end);
        if (multi) {
            const auto labelled = pcr.header(pattern.tof() ? "tof-min " : "thmin ", source_range + 1, end);
            source_range = std::min(labelled, pcr.header("range minimum step maximum", source_range + 1, end));
            if (source_range == end) {
                pcr.fail("Missing FullProf calculation range", ncy);
            }
        }
        if (pattern.background >= 2) {
            points = pcr.require("2theta/tof/e(kev)", points + 1, end);
        } else {
            coeffs = pcr.require("background coefficients", coeffs + 1, end);
        }
        if (!pattern.enabled) {
            if (pattern.exclusions > 0) {
                exclusions = pcr.require("excluded regions", exclusions + 1, end);
            }
            continue;
        }
        configure_pattern(pcr, pattern, refine, setup, source_range, calibration, end, !multi);
        read_background(pcr, pattern, refine, points, coeffs, end);
        if (pattern.exclusions > 0) {
            exclusions = pcr.require("excluded regions", exclusions + 1, end);
            read_excluded_regions(pcr, pattern, exclusions, end);
        }
    }
    return patterns;
}

void neutron_scattering_tables(const PCR& pcr, Project& project, const std::vector<Pattern>& patterns) {
    const bool phase_overrides = std::any_of(project.structures.begin(), project.structures.end(),
                                             [](const auto& phase) { return !phase->scattering_lengths_fm.empty(); });
    if (!phase_overrides && std::none_of(patterns.begin(), patterns.end(),
                                       [](const auto& pattern) { return pattern.enabled && !pattern.neutron_lengths.empty(); })) {
        return;
    }
    std::map<Structure*, std::map<std::string, double>> tables;
    bool overrides = phase_overrides;
    for (const auto& phase : project.structures) {
        if (!phase->scattering_lengths_fm.empty()) {
            continue;  // A MAG_ONLY phase already has a zero nuclear scattering table.
        }
        for (const auto& pattern : patterns) {
            if (!pattern.enabled || pattern.xray() ||
                std::none_of(pattern.model->linked_structures.begin(), pattern.model->linked_structures.end(),
                             [&](const auto& link) { return link->structure_id.value() == phase->name.value(); })) {
                continue;
            }
            std::map<std::string, double> lengths;
            for (const auto& site : phase->atom_sites) {
                const auto& type = site->type_symbol.value();
                const auto standard = fullprof_default_neutron_length(type);
                const auto supplied = pattern.neutron_lengths.find(type);
                if (supplied != pattern.neutron_lengths.end()) {
                    lengths.emplace(type, supplied->second);
                    overrides = overrides || !standard || std::abs(supplied->second - *standard) > 1.e-12;
                } else if (standard) {
                    lengths.emplace(type, *standard);
                } else {
                    pcr.fail("No neutron scattering length is available for " + type);
                }
            }
            if (const auto previous = tables.find(phase.get()); previous != tables.end()) {
                if (previous->second != lengths) {
                    pcr.fail("FullProf neutron scattering lengths for a phase differ by pattern");
                }
            } else {
                tables.emplace(phase.get(), std::move(lengths));
            }
        }
    }
    if (overrides) {
        for (const auto& [phase, lengths] : tables) {
            try {
                check_deuterium_lengths(lengths, "FullProf phase '" + phase->name.value() + "'");
            } catch (const std::invalid_argument& refusal) {
                pcr.fail(refusal.what());
            }
            phase->scattering_lengths_fm = lengths;
        }
        for (const auto& experiment : project.experiments) {
            experiment->neutron_scattering_length.reset();
        }
    }
}

struct TubeLine {
    std::string_view name;
    double wavelength = 0.0;
};

// The Kα1 line whose f' and f'' FullProf takes for X-rays of any wavelength, unless the PCR gives them: the longest
// that is no more than 0.1 Å longer than the wavelength (fp2k 8.50 from 0.1 to 4 Å; it has no Co line).
TubeLine fullprof_tube_line(double wavelength) {
    for (const TubeLine line : {TubeLine{"Cr", 2.28962}, {"Fe", 1.93597}, {"Cu", 1.54052}, {"Mo", 0.70927}}) {
        if (wavelength > line.wavelength - 0.1) {
            return line;
        }
    }
    return {"Ag", 0.5594};
}

// FullProf's own values at these lines are within 0.1 of Sasaki's, but for some beside an absorption edge: those are
// listed as fp2k 8.50 prints them.
std::optional<XrayScattering> fullprof_tube_scattering(const std::string& type, const TubeLine& line) {
    static const std::map<std::pair<std::string_view, std::string_view>, std::array<double, 2>> edges{
        {{"Mo", "Zr"}, {-2.965, 0.560}},   {{"Cu", "Ni"}, {-2.956, 0.509}},  {{"Cu", "Pr"}, {-2.939, 10.535}},
        {{"Cu", "Eu"}, {-7.718, 11.276}},  {{"Cu", "Tb"}, {-9.498, 9.242}},  {{"Cu", "Dy"}, {-10.423, 9.748}},
        {{"Cu", "Ho"}, {-12.255, 3.704}},  {{"Cu", "Er"}, {-9.733, 3.937}},  {{"Fe", "Mn"}, {-3.367, 0.481}},
        {{"Fe", "Pr"}, {-12.457, 6.285}},  {{"Fe", "Nd"}, {-11.016, 9.874}}, {{"Fe", "Pm"}, {-12.122, 3.627}},
        {{"Fe", "Sm"}, {-9.616, 3.883}},   {{"Cr", "V"}, {-3.841, 0.459}},   {{"Cr", "Xe"}, {-8.133, 11.933}},
        {{"Cr", "Ba"}, {-11.460, 9.981}},  {{"Cr", "La"}, {-12.135, 3.565}}, {{"Cr", "Pr"}, {-7.817, 4.130}}};
    auto held = fullprof_xray_scattering(type, line.wavelength);
    const auto edge = edges.find({line.name, std::string_view(type).substr(0, type.find_first_of("0123456789+-"))});
    if (held && edge != edges.end()) {
        held->real = edge->second[0];
        held->imaginary = edge->second[1];
    }
    return held;
}

// EDI takes f' and f'' from its table at the pattern's wavelength and holds no values of the user's own. Below 1 % of
// the intensity the two count as the same: at the tube lines themselves all but a few elements beside an edge do.
// f0 falls with the angle and f' and f'' do not, so FullProf's own are compared where the pattern ends.
void check_xray_dispersion(const PCR& pcr, const Project& project, const std::vector<Pattern>& patterns) {
    std::optional<DispersionDifference> replaced;
    for (const auto& pattern : patterns) {
        if (!pattern.enabled || !pattern.xray()) {
            continue;
        }
        const auto& exp = *pattern.model;
        const double wavelength = exp.instrument.setup_wavelength->value.get();
        const auto line = fullprof_tube_line(wavelength);
        const double end = exp.data->axis().back();
        double largest = 0.01;
        std::string warning;
        for (const auto& phase : project.structures) {
            if (std::none_of(exp.linked_structures.begin(), exp.linked_structures.end(),
                             [&](const auto& link) { return link->structure_id.value() == phase->name.value(); })) {
                continue;
            }
            for (const auto& site : phase->atom_sites) {
                const auto& type = site->type_symbol.value();
                if (const auto given = pattern.xray_dispersion.find(type); given != pattern.xray_dispersion.end()) {
                    const auto [real, imaginary] = given->second;
                    if (const auto held = dispersion_difference(type, wavelength, 0., real, imaginary, "FullProf");
                        held && held->share >= 0.01) {
                        pcr.fail(unread_dispersion("The PCR", "Nsc", *held));
                    }
                    const auto held = dispersion_difference(type, wavelength, end, real, imaginary, "FullProf");
                    if (held && held->share >= 0.001 && (!replaced || held->share > replaced->share)) {
                        replaced = held;
                    }
                    continue;
                }
                const auto theirs = fullprof_tube_scattering(type, line);
                if (!theirs) {
                    continue;
                }
                const auto held = dispersion_difference(type, wavelength, end, theirs->real, theirs->imaginary,
                                                        "FullProf");
                if (!held || held->share < largest) {
                    continue;
                }
                largest = held->share;
                warning = std::format("FullProf calculates experiment '{}' with the f' and f'' of {} Kα ({} Å), "
                                      "EasyDiffraction with those of its wavelength, {} Å; the largest difference "
                                      "is {}", exp.name.value(), line.name,
                                      display_text("instrument.setup_wavelength", line.wavelength),
                                      display_text("instrument.setup_wavelength", wavelength), held->text);
            }
        }
        if (!warning.empty()) {
            note(warning);
        }
    }
    if (replaced) {
        note(replaced_dispersion("The PCR", "Nsc", *replaced));
    }
}

bool refinements_active(const PCR& pcr, std::size_t end) {
    for (std::size_t i = 0; i < end; ++i) {
        if (pcr.lines[i].comment.starts_with("number of refined parameters")) {
            const auto count = pcr.row(i, 1);
            if (count[0] < 0. || std::trunc(count[0]) != count[0]) {
                pcr.fail("Invalid FullProf number of refined parameters", i);
            }
            return count[0] > 0.;
        }
    }
    pcr.fail("Missing FullProf number of refined parameters");
}

}  // namespace

std::optional<DispersionDifference> dispersion_difference(const std::string& type, double wavelength, double two_theta,
                                                          std::optional<double> real, std::optional<double> imaginary,
                                                          const std::string& program) {
    const auto used = fullprof_xray_scattering(type, wavelength, two_theta);
    if (!used) {
        return std::nullopt;
    }
    const double f1 = real.value_or(used->real);
    const double f2 = imaginary.value_or(used->imaginary);
    const auto intensity = [&](double a, double b) { return std::pow(used->f0 + a, 2) + b * b; };
    const double share = std::abs(intensity(f1, f2) / intensity(used->real, used->imaginary) - 1.);
    return DispersionDifference{
        share, std::format("for {} f' = {:.2f} and f'' = {:.2f} in {}, {:.2f} and {:.2f} in EasyDiffraction, "
                           "{:.{}f} % of its scattered intensity at 2θ = {}°",
                           type, f1, f2, program, used->real, used->imaginary, 100. * share, share < 0.01 ? 1 : 0,
                           display_text("data.two_theta", two_theta))};
}

std::string unread_dispersion(const std::string& file, const std::string& record, const DispersionDifference& held) {
    return std::format("{} gives f' and f'' ({}) other than EasyDiffraction's table (Sasaki, 1989), which cannot be "
                       "replaced: {}", file, record, held.text);
}

std::string replaced_dispersion(const std::string& file, const std::string& record, const DispersionDifference& held) {
    return std::format("{} gives f' and f'' of X-rays ({}), but EasyDiffraction calculates with those of its table "
                       "(Sasaki, 1989); the largest difference is {}", file, record, held.text);
}

std::optional<SpaceGroupSettingName> fullprof_numbered_space_group(const std::string& symbol) {
    const auto number = detail::fullprof_integer(trim(symbol));
    return number && *number >= 1 && *number <= 230 ? space_group_setting_for_number(*number) : std::nullopt;
}

std::optional<SpaceGroupSettingName> fullprof_default_space_group(const std::string& symbol) {
    auto normalized = lower(symbol);
    if (normalized.empty()) {
        return std::nullopt;
    }
    normalized.front() = ascii_upper(normalized.front());
    // Older editions of the International Tables write a centrosymmetric cubic group with a plain 3: I a 3 d is I a -3 d.
    // After a mirror or glide plane that 3 always means -3.
    static constexpr std::array<std::string_view, 7> planes{"Pm", "Pn", "Pa", "Fm", "Fd", "Im", "Ia"};
    std::string old = normalized;
    std::erase(old, ' ');
    if ((old.size() == 3 || old.size() == 4) && old[2] == '3' && std::ranges::find(planes, old.substr(0, 2)) != planes.end()) {
        normalized = old.substr(0, 1) + ' ' + old[1] + " -3";
        if (old.size() == 4) normalized = normalized + ' ' + old[3];
    }
    if (auto setting = space_group_setting_for_name(normalized)) {
        // FullProf's unsuffixed origin-choice symbols refer to the
        // inversion-centred setting. The bare Pmmn case in fp2k gives 2abc.
        if (setting->coord_system_code.starts_with('1')) {
            auto code = setting->coord_system_code;
            code.front() = '2';
            if (const auto inversion_center = space_group_setting_for_code(setting->it_number, code);
                inversion_center && same_space_group_name(inversion_center->name_h_m, setting->name_h_m)) {
                return inversion_center;
            }
        }
        return setting;
    }
    const auto fields = words(normalized);
    if (fields.size() == 2 && fields[0].size() == 1) {
        // The short monoclinic FullProf symbols use the conventional unique b axis.
        if (auto setting = space_group_setting_for_name(fields[0] + " 1 " + fields[1] + " 1")) {
            return setting;
        }
    }
    return unambiguous_space_group_alias(normalized);
}

std::string fullprof_scattering_type(const std::string& type) {
    const auto nuclide_end = type.find_first_not_of("0123456789");
    if (nuclide_end != 0 && nuclide_end != std::string::npos) {
        return type.substr(nuclide_end) + type.substr(0, nuclide_end);
    }
    if (type.size() >= 3 && (type.back() == '+' || type.back() == '-')) {
        const auto last_element = type.find_last_not_of("0123456789", type.size() - 2);
        if (last_element != std::string::npos && last_element + 2 < type.size()) {
            return type.substr(0, last_element + 1) + type.back() +
                   type.substr(last_element + 1, type.size() - last_element - 2);
        }
    }
    return type;
}

std::optional<crysta::MagneticRadialCoefficients> fullprof_magnetic_radial(const std::string& label) {
    // Individual fitted dipole curves printed by FullProf.2k 8.40 in
    // the magnetic form-factor section of its calculation output.
    static const std::map<std::string, std::array<std::string_view, 7>> table{
        {"jce3", {"0.0512", "6.1154", "0.2777", "7.9525", "0.6541", "2.2870", "0.0164"}},
        {"jdy2", {"0.1756", "5.9381", "0.2289", "11.4640", "0.5833", "2.1676", "0.0112"}},
        {"jdy3", {"0.1235", "13.2240", "0.4881", "4.6409", "0.3943", "1.7345", "-0.0060"}},
        {"jho2", {"0.0232", "0.7032", "0.2707", "9.9935", "0.6776", "2.5214", "0.0271"}},
        {"jho3", {"0.0432", "0.9101", "0.2794", "8.6834", "0.6685", "2.4175", "0.0082"}},
        {"jnd3", {"0.0733", "4.4124", "0.3715", "4.0196", "0.5395", "1.5580", "0.0173"}},
        {"jtb2", {"0.0498", "18.7342", "0.2774", "10.0841", "0.6612", "2.7456", "0.0108"}},
        {"jtb3", {"0.0498", "15.1122", "0.2706", "9.1583", "0.6794", "2.8803", "-0.0001"}},
    };
    const auto found = table.find(lower(label));
    if (found == table.end()) {
        return std::nullopt;
    }
    crysta::MagneticRadialCoefficients result;
    std::copy(found->second.begin(), found->second.end(), result.values.begin());
    result.source = "FullProf.2k 8.40 internal " + found->first + " magnetic form factor";
    return result;
}

double fullprof_range_tolerance(double value) {
    const float stored = static_cast<float>(value);
    const float representable = std::nextafter(stored, std::numeric_limits<float>::infinity());
    return std::isfinite(representable) ? std::max(1.e-6, static_cast<double>(representable - stored)) : 1.e-6;
}

static double tof_window_padding(double cutoff) {
    // Measure the Hann ramp's lost Lorentzian tail area as a width at the peak's unit height.
    // The ramp averages one half, and the unit-height, unit-FWHM Lorentzian integrates to atan(2x)/2.
    const double core = detail::peak_window_core(cutoff);
    return 0.25 * (std::atan(2.0 * cutoff) - std::atan(2.0 * core));
}

double native_tof_cutoff_from_fullprof(double cutoff) {
    double native = cutoff;
    for (int step = 0; step < 16; ++step) {
        native = cutoff + tof_window_padding(native);
    }
    return native;
}

double fullprof_tof_cutoff_from_native(double cutoff) {
    return cutoff - tof_window_padding(cutoff);
}

double fullprof_powder_scale_in_native_units(const Structure& structure) {
    // For nuclear diffraction in explicit rhombohedral axes, FullProf retains
    // the factor of three in its reflection amplitude. Native amplitudes on
    // the primitive cell omit it, so the powder intensity scales differ by nine.
    return !structure_magnetic(structure) && structure.space_group.coord_system_code.value() == "r" ? 9. : 1.;
}

// FullProf lists the members of an orbit it treats alike, as WISH's (1 2 1) and (1 -2 -1); crysta keys a special
// reflection by its orbit (ADR-0148), so the rows of one orbit become the first of them. Rows that disagree are noted.
void merge_special_orbits(Project& project, Refinement& refine) {
    for (const auto& exp : project.experiments) {
        if (exp->special_reflections.empty()) {
            continue;
        }
        std::vector<std::shared_ptr<SpecialReflection>> kept;
        std::vector<std::pair<std::string, std::array<int, 3>>> seen;
        for (const auto& row : exp->special_reflections) {
            const auto structure = std::find_if(project.structures.begin(), project.structures.end(), [&](const auto& s) {
                return s->name.value() == row->structure_id.value();
            });
            const std::array<int, 3> hkl{row->index_h.get(), row->index_k.get(), row->index_l.get()};
            const std::array<int, 3> key =
                structure == project.structures.end() ? hkl : extracted_intensity_keys(**structure, {hkl}).front();
            const auto twin = std::find(seen.begin(), seen.end(), std::make_pair(row->structure_id.value(), key));
            if (twin == seen.end()) {
                seen.emplace_back(row->structure_id.value(), key);
                kept.push_back(row);
                continue;
            }
            const auto& first = kept[static_cast<std::size_t>(twin - seen.begin())];
            if (first->broad_gauss_sigma_0.value.get() != row->broad_gauss_sigma_0.value.get() ||
                first->broad_lorentz_gamma_0.value.get() != row->broad_lorentz_gamma_0.value.get() ||
                first->calib_d_to_tof_offset.value.get() != row->calib_d_to_tof_offset.value.get()) {
                note("FullProf special reflections (" + std::to_string(hkl[0]) + " " + std::to_string(hkl[1]) + " " +
                     std::to_string(hkl[2]) + ") and (" + std::to_string(first->index_h.get()) + " " +
                     std::to_string(first->index_k.get()) + " " + std::to_string(first->index_l.get()) +
                     ") of experiment '" + exp->name.value() +
                     "' are one reflection with different values; the first row's are used");
            }
            for (Parameter* parameter : row->parameters()) {
                refine.codes.erase(parameter);
            }
        }
        exp->special_reflections.assign(std::move(kept));
    }
}

Project import_fullprof_project(const std::string& path, const WarningSink& on_warning) {
    struct NotesScope {
        const WarningSink* previous;
        explicit NotesScope(const WarningSink* sink) : previous(conversion_notes) { conversion_notes = sink; }
        ~NotesScope() { conversion_notes = previous; }
        NotesScope(const NotesScope&) = delete;
        NotesScope& operator=(const NotesScope&) = delete;
    } scope(&on_warning);
    PCR pcr(path);
    try {
        if (pcr.lines.empty() || pcr.lines.front().text.empty()) {
            pcr.fail("Expected a classic or multi-pattern FullProf PCR file");
        }
        for (std::size_t i = 0; i < pcr.lines.size(); ++i) {
            const auto command = lower(pcr.lines[i].text);
            if (command.starts_with("layer_c ")) {
                pcr.fail("Unsupported FullProf turbostratic layer calculation", i);
            }
        }
        const auto phases = phase_starts(pcr);
        const auto phase_end = phases.front();
        const bool multi = pcr.header("nph ", 0, phase_end) != phase_end;
        const auto phase_declaration = pcr.require(multi ? "nph " : "job ", 0, phase_end);
        const auto flags = pcr.after(phase_declaration, phase_end, multi ? 7 : 19);
        const auto phase_count = integer(flags[multi ? 0 : 2], path);
        const auto cry = flags[multi ? 4 : 14];
        if ((cry != 0. && cry != 1.) || (multi && cry != 0.)) {
            pcr.fail("Unsupported FullProf refinement geometry or search algorithm (Cry)", phase_declaration);
        }
        if (phase_count < 1 || static_cast<std::size_t>(phase_count) != phases.size()) {
            pcr.fail("FullProf phase count disagrees with the phase blocks", phase_declaration);
        }
        pcr.refinement_enabled = refinements_active(pcr, phase_end);
        if (pcr.refinement_enabled && flags[multi ? 3 : 13] != 0.) {
            pcr.fail("FullProf parameter limits (Nre) need manual conversion", phase_declaration);
        }
        auto project = empty_project("fullprof_import", "");  // the import base names it
        const auto& title = pcr.lines.front().text;
        project.metadata.title = title.starts_with("COMM ") ? trim(std::string_view(title).substr(5)) : title;
        Refinement refine;
        auto patterns = patterns_from_header(pcr, phases, multi, cry == 1., project, refine);
        if (patterns.front().single_crystal() != (cry == 1.)) {
            pcr.fail("FullProf integrated-intensity settings Cry and Irf disagree", phase_declaration);
        }
        std::vector<std::size_t> overlays;
        std::vector<ReflectionList> lists;
        for (std::size_t i = 0; i < phases.size(); ++i) {
            const auto end = i + 1 < phases.size() ? phases[i + 1] : pcr.lines.size();
            if (!multi) {
                const auto flags_line = pcr.require("nat ", phases[i] + 1, end);
                if (std::abs(pcr.after(flags_line, end, 7)[6]) == 1.) {
                    overlays.push_back(i);
                    continue;
                }
            }
            structure_block(pcr, project, patterns, refine, phases[i], end, multi, i + 1, lists);
        }
        for (const auto i : overlays) {
            const auto end = i + 1 < phases.size() ? phases[i + 1] : pcr.lines.size();
            const auto flags_line = pcr.require("nat ", phases[i] + 1, end);
            classic_magnetic_overlay(pcr, project, patterns.front(), refine, phases[i], flags_line, end,
                                     pcr.after(flags_line, end, 15));
        }
        for (auto& pattern : patterns) {
            if (!pattern.enabled) {
                continue;
            }
            auto& exp = *pattern.model;
            if (exp.linked_structures.empty()) {
                pcr.fail("No FullProf phase contributes to " + exp.name.value());
            }
            if (!pattern.instrument_y_phase.empty() && exp.linked_structures.size() > 1) {
                pcr.fail("FullProf phase '" + pattern.instrument_y_phase + "' has Y or LorSiz beside its quadratic "
                         "size, which EDI keeps as the TCH Y of " + exp.name.value() +
                         "; that Y would widen the pattern's other phases too");
            }
            if (pattern.single_crystal()) {
                reflection_data(pcr, pattern, refine, project);
            } else {
                if (pattern.simulation()) {
                    exp.calculation_only = true;
                    Edit::data_range(exp, pattern.lo, pattern.hi, pattern.step)();
                } else {
                    powder_data(pcr, pattern);
                }
                try {
                    settle_isotropic_models(*pattern.model);
                } catch (const std::invalid_argument& error) {
                    pcr.fail(std::string("FullProf adds isotropic and anisotropic broadening of one kind, which EDI "
                                         "keeps apart: ") +
                             error.what());
                }
                project.experiments.push_back(pattern.model);
            }
        }
        if (project.experiments.empty()) {
            pcr.fail("No active FullProf patterns");
        }
        merge_special_orbits(project, refine);
        neutron_scattering_tables(pcr, project, patterns);
        check_xray_dispersion(pcr, project, patterns);
        refresh_relations(project);
        refinement_flags(pcr, project, refine, pcr.refinement_enabled);
        check_reflection_lists(pcr, project, patterns, lists);
        (void)new_reciprocal_notes(project);  // named above, in FullProf's words
        return project;
    } catch (const IoError&) {
        throw;
    } catch (const std::exception& error) {
        pcr.fail(error.what());
    }
}

}  // namespace edi::detail
