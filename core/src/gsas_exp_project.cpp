// SPDX-License-Identifier: BSD-3-Clause
// GSAS's project file, `.EXP` (ADR-0142). Records are 80 columns keyed by their first 12 characters and read in the
// columns of the GSAS manual's record list. A histogram's instrument records are a `.prm`'s under another key, so they
// are read by the `.prm` reader (ADR-0129); its data file by the GSAS data reader (ADR-0136).
#include "gsas_project.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "edi/ascii_text.hpp"
#include "edi/gsas_data.hpp"
#include "edi/instrument_file.hpp"
#include "edi/io.hpp"
#include "edi/project_import.hpp"
#include "edi/symmetry.hpp"
#include "fullprof_project_io.hpp"
#include "gsas_fixed_records.hpp"
#include "gsas_records.hpp"
#include "identity_bridge.hpp"
#include "import_symmetry.hpp"
#include "instrument_text.hpp"
#include "joined_text.hpp"

namespace edi {
namespace {
using namespace instrument_text;
namespace fs = std::filesystem;

using Record = std::pair<std::string, std::size_t>;  // the text after the key, and its line

struct Exp {
    Source file;
    std::map<std::string, Record> records;

    Exp(const std::string& path, const WarningSink& warn) : file(path) {
        file.grammar = Grammar::fortran;
        // The keys of the manual's record list; the numbers in them differ from file to file. Published files also
        // hold CIF records, such as CIF AUTHOR.
        const bool cut_here = detail::cut_fixed_records(file, "     VERSION",
            {"     VERSION", "      DESCR", "    HSTRY", "  DSGL ", "  FNDP ", "  FOUR ", "  GNLS ", "  INGT ",
             " AFAC ", " EXPR ", " REFN ", "CIF ", "CRS", "HAP", "HKL", "HST ", "LEQV", "LNCN", "RGBD", "ZZZZZZZZZZZZ"});
        for (std::size_t i = 0; i < file.lines.size(); ++i) {
            const std::string& line = file.lines[i];
            if (line.size() < 12 || detail::blank_record(line)) continue;
            const std::string key = line.substr(0, 12);
            if (!records.emplace(key, Record{line.substr(12), i}).second) file.fail("the record " + key + " is given twice", i);
        }
        // `.exp` is a common suffix: a file without GSAS's VERSION record is not a GSAS project.
        if (!records.contains("     VERSION")) file.fail("not a GSAS project file: it has no VERSION record", 0);
        const auto version = words(records.at("     VERSION").first);
        if (version.empty() || version.front() != "6") {
            file.fail("GSAS project version " + (version.empty() ? std::string("(none)") : version.front()) +
                          " is not read (version 6 is)", 0);
        }
        if (cut_here && !records.contains("ZZZZZZZZZZZZ")) {
            file.fail("the file is cut short: GSAS's last record, ZZZZZZZZZZZZ, is missing", file.lines.size() - 1);
        }
        check_lengths(warn);
    }

    // A value is read by its columns, so a line of another length may hold it in the wrong ones. Text past column 80 is
    // another record or a moved value. Where GSAS's trailing blanks are kept, a longer or shorter line was edited.
    void check_lengths(const WarningSink& warn) const {
        const auto length = [](std::string_view text) {  // in characters, for a file saved again as UTF-8
            return static_cast<std::size_t>(
                std::count_if(text.begin(), text.end(), [](char c) { return (c & 0xC0) != 0x80; }));
        };
        std::size_t whole = 0, odd = 0, first = 0;
        for (std::size_t i = 0; i < file.lines.size(); ++i) {
            const std::string_view line = file.lines[i];
            if (detail::blank_record(line)) continue;
            const std::size_t text = length(line.substr(0, line.find_last_not_of(" \x1a") + 1));
            if (text > detail::gsas_record_length) {
                file.fail("the line holds " + std::to_string(text) + " characters and a GSAS record 80: a line end is "
                          "missing or characters were added", i);
            }
            if (length(line) == detail::gsas_record_length) ++whole;
            else if (i + 1 < file.lines.size() && odd++ == 0) first = i;
        }
        if (warn && odd > 0 && whole > odd) {
            warn("In " + file.path + ", " + std::to_string(odd) + (odd == 1 ? " record is" : " records are") +
                 " not 80 characters long (the first on line " + std::to_string(first + 1) +
                 "). GSAS values are read by their columns; check the values of " +
                 (odd == 1 ? "this record." : "these records."));
        }
    }

    const Record* find(const std::string& key) const {
        const auto found = records.find(key);
        return found == records.end() ? nullptr : &found->second;
    }
    const Record& at(const std::string& key, const std::string& what) const {
        const Record* record = find(key);
        if (record == nullptr) file.fail(what + ": the record " + key + " is missing", 0);
        return *record;
    }
    double number(const Record& record, std::size_t from, std::size_t to) const {
        const std::string text = cut(record.first, from, to);
        const auto value = parse_number(text, Grammar::fortran);
        if (!value) file.fail("'" + text + "' is not a number", record.second);
        return *value;
    }
    // A record GSAS wrote short ends in blanks, which Fortran reads as 0.
    double number_or_zero(const Record& record, std::size_t from, std::size_t to) const {
        return cut(record.first, from, to).empty() ? 0. : number(record, from, to);
    }
    int whole(const Record& record, std::size_t from, std::size_t to) const {
        const double value = number(record, from, to);
        if (value != std::floor(value)) file.fail("'" + cut(record.first, from, to) + "' is not a whole number", record.second);
        return static_cast<int>(value);
    }
    static std::string cut(const std::string& text, std::size_t from, std::size_t to) {
        if (from >= text.size()) return {};
        std::string part = text.substr(from, to - from);
        const auto first = part.find_first_not_of(' ');
        if (first == std::string::npos) return {};
        return part.substr(first, part.find_last_not_of(' ') - first + 1);
    }
    static bool flag(const std::string& text, std::size_t column, char set) {
        return column < text.size() && ascii_upper(text[column]) == set;
    }
    // Refuses a stated value edi has no place for: nonzero or refined.
    void refuse_set(const std::string& key, std::size_t value_to, std::size_t flag_at, const std::string& what) const {
        const Record* record = find(key);
        if (record == nullptr) return;
        if (number_or_zero(*record, 0, value_to) != 0. || flag(record->first, flag_at, 'Y')) {
            file.fail(what + " is not read", record->second);
        }
    }
};

std::string two(int n) {
    char text[8];
    std::snprintf(text, sizeof text, "%2d", n);
    return text;
}
std::string histogram_key(int h) { return "HST " + two(h); }
std::string pair_key(int p, int h) { return "HAP" + std::to_string(p) + two(h); }

// ---- phases -----------------------------------------------------------------------------------------------------

// GSAS writes an element in capitals with its charge after a sign (`CA+2`); edi writes `Ca2+`.
std::string atom_type(std::string type, bool keep_charge) {
    for (std::size_t i = 1; i < type.size(); ++i) type[i] = ascii_lower(type[i]);
    if (!keep_charge) return type.substr(0, type.find_first_of("+-"));
    return detail::gsas_ion_symbol(type);
}

Structure structure_model(const Exp& exp, int p, bool keep_charge) {
    const std::string key = "CRS" + std::to_string(p);
    const std::string where = "phase " + std::to_string(p);
    Structure structure;
    const Record* name = exp.find(key + "    PNAM");
    structure.name = detail::imported_name(name ? Exp::cut(name->first, 0, 80) : "phase" + std::to_string(p), "phase_");

    const Record& group = exp.at(key + "  SG SYM", where);
    const std::string symbol = Exp::cut(group.first, 0, 20);
    // GSAS puts a centrosymmetric group's origin on the centre of inversion (manual, EXPEDT), as FullProf's bare
    // symbols do.
    const auto setting = detail::fullprof_default_space_group(symbol);
    if (!setting) exp.file.fail("the space group '" + symbol + "' is not read", group.second);
    assign_space_group_setting(structure.space_group, *setting, true);

    const Record& abc = exp.at(key + "  ABC   ", where);
    const Record& angles = exp.at(key + "  ANGLES", where);
    const bool cell_free = Exp::flag(abc.first, 34, 'Y');
    const auto cell = structure.cell.parameters();
    for (std::size_t i = 0; i < 6; ++i) {
        const Record& record = i < 3 ? abc : angles;
        take_value(*cell[i], exp.number(record, 10 * (i % 3), 10 * (i % 3) + 10));
        cell[i]->free = cell_free;
    }

    for (const auto& [k, record] : exp.records) {
        if (k.starts_with(key + "  OD") && exp.number(record, 0, 5) != 0.) {
            exp.file.fail("spherical-harmonic texture (" + where + ") is not read", record.second);
        }
    }
    const int count = exp.whole(exp.at(key + "   NATOM", where), 0, 5);
    if (count == 0) exp.file.fail(where + " holds no atoms, so it has no calculated pattern", 0);
    if (count < 1 || count > 999) exp.file.fail(where + " holds " + std::to_string(count) + " atoms; 1 to 999 are read", 0);
    for (int n = 1; n <= count; ++n) {
        char number[16];
        std::snprintf(number, sizeof number, "%3d", n);
        const Record& a = exp.at(key + "  AT" + number + "A", where);
        const Record& b = exp.at(key + "  AT" + number + "B", where);
        AtomSite site;
        site.id = detail::imported_name(Exp::cut(a.first, 50, 58), "atom_");
        site.type_symbol = atom_type(Exp::cut(a.first, 2, 10), keep_charge);
        take_value(site.fract_x, exp.number(a, 10, 20));
        take_value(site.fract_y, exp.number(a, 20, 30));
        take_value(site.fract_z, exp.number(a, 30, 40));
        take_value(site.occupancy, exp.number(a, 40, 50));
        const bool positions = Exp::flag(b.first, 64, 'X');
        site.fract_x.free = site.fract_y.free = site.fract_z.free = positions;
        site.occupancy.free = Exp::flag(b.first, 63, 'F');
        const bool adp_free = Exp::flag(b.first, 65, 'U');
        const std::string kind = Exp::cut(b.first, 62, 63);
        if (kind == "I") {
            site.adp_type = "Uiso";
            take_value(site.adp_iso, exp.number(b, 0, 10));
            site.adp_iso.free = adp_free;
        } else if (kind == "A") {
            site.adp_type = "Uani";
            AtomSiteAniso tensor;
            tensor.id = site.id.value();
            // U11 U22 U33 U12 U13 U23, as the components are listed.
            const auto components = tensor.parameters();
            for (std::size_t i = 0; i < components.size(); ++i) {
                take_value(*components[i], exp.number(b, 10 * i, 10 * i + 10));
                components[i]->free = adp_free;
            }
            structure.atom_site_aniso.push_back(tensor);
        } else {
            exp.file.fail("atom " + site.id.value() + " has displacement type '" + kind + "' (I and A are read)", b.second);
        }
        site.wyckoff_letter = detail::inferred_wyckoff_letter(structure, site);
        structure.atom_sites.push_back(site);
    }
    detail::assign_letters(structure);
    if (!structure.atom_site_aniso.empty()) complete_atom_site_aniso(structure);
    // GSAS refines what the symmetry leaves free: a parameter that follows another or is fixed is not refined here.
    for (const auto& tie : structure_ties(structure)) {
        if (tie.kind != TieKind::Independent) const_cast<Parameter*>(tie.parameter)->free = false;
    }
    return structure;
}

// ---- histograms -------------------------------------------------------------------------------------------------

struct Histogram {
    int number = 0;
    std::string type;  // PXC, PNC or PNT
    std::size_t line = 0;
};

std::vector<Histogram> histograms(const Exp& exp) {
    const Record* stated = exp.find(" EXPR  NHST ");
    if (stated == nullptr) exp.file.fail("the project has no histogram", 0);
    const int count = exp.whole(*stated, 0, 5);
    std::vector<Histogram> out;
    for (int h = 1; h <= count; ++h) {
        const Record& record = exp.at(" EXPR  HTYP" + std::to_string((h + 11) / 12), "the project");
        const std::size_t at = 2 + 5 * static_cast<std::size_t>((h - 1) % 12);
        const std::string type = Exp::cut(record.first, at, at + 3);
        const std::string status = record.first.size() > at + 3 ? record.first.substr(at + 3, 1) : " ";
        const std::string name = "histogram " + std::to_string(h);
        if (type != "PXC" && type != "PNC" && type != "PNT") {
            exp.file.fail(detail::joined({name, " is of GSAS type '", type, "' (PXC, PNC and PNT are read)"}), record.second);
        }
        // R: read in, but not yet prepared by POWPREF for the refinement.
        if (status != " " && status != "R") {
            exp.file.fail(detail::joined({name, " is marked '", status,
                "', not used in the refinement; it is not read"}), record.second);
        }
        out.push_back({h, type, record.second});
    }
    if (out.empty()) exp.file.fail("the project has no histogram", 0);
    return out;
}

// The phases a histogram holds (`HST hh NPHAS`).
std::vector<int> histogram_phases(const Exp& exp, int h) {
    const Record& record = exp.at(histogram_key(h) + " NPHAS", "histogram " + std::to_string(h));
    std::vector<int> out;
    for (int p = 1; p <= 9; ++p) {
        const std::string text = Exp::cut(record.first, 5 * static_cast<std::size_t>(p - 1), 5 * static_cast<std::size_t>(p));
        if (text.empty() || text == "0") continue;
        if (text != "1") exp.file.fail("phase " + std::to_string(p) + " enters histogram " + std::to_string(h) + " as type " + text + " (1 is read)", record.second);
        out.push_back(p);
    }
    if (out.empty()) exp.file.fail("histogram " + std::to_string(h) + " holds no phase", record.second);
    return out;
}

// The GSAS manual's profile terms, by type, and where each goes in edi (null: nowhere, so it must stay at zero).
using Slot = Parameter* (*)(BraggPdExperiment&);
struct Term {
    const char* name;
    Slot slot;
};
Parameter* held(OptionalParameter& slot) { return slot ? &slot.value() : nullptr; }

const std::vector<Term>& profile_terms(bool tof, int type) {
    static const std::vector<Term> tof1{
        {"alp0", [](BraggPdExperiment& e) { return &e.peak.rise_alpha_0; }},
        {"alp1", [](BraggPdExperiment& e) { return &e.peak.rise_alpha_1; }},
        {"bet0", [](BraggPdExperiment& e) { return &e.peak.decay_beta_0; }},
        {"bet1", [](BraggPdExperiment& e) { return &e.peak.decay_beta_1; }},
        {"sig0", [](BraggPdExperiment& e) { return &e.peak.broad_gauss_sigma_0; }},
        {"sig1", [](BraggPdExperiment& e) { return &e.peak.broad_gauss_sigma_1; }},
        {"sig2", [](BraggPdExperiment& e) { return &e.peak.broad_gauss_sigma_2; }}};
    static const std::vector<Term> tof3{
        {"alp", [](BraggPdExperiment& e) { return &e.peak.rise_alpha_1; }},
        {"bet0", [](BraggPdExperiment& e) { return &e.peak.decay_beta_0; }},
        {"bet1", [](BraggPdExperiment& e) { return &e.peak.decay_beta_1; }},
        {"sig0", [](BraggPdExperiment& e) { return &e.peak.broad_gauss_sigma_0; }},
        {"sig1", [](BraggPdExperiment& e) { return &e.peak.broad_gauss_sigma_1; }},
        {"sig2", [](BraggPdExperiment& e) { return &e.peak.broad_gauss_sigma_2; }},
        {"gam0", [](BraggPdExperiment& e) { return &e.peak.broad_lorentz_gamma_0; }},
        {"gam1", [](BraggPdExperiment& e) { return &e.peak.broad_lorentz_gamma_1; }},
        {"gam2", [](BraggPdExperiment& e) { return &e.peak.broad_lorentz_gamma_2; }}};
    static const Slot gu = [](BraggPdExperiment& e) { return held(e.peak.broad_gauss_u); };
    static const Slot gv = [](BraggPdExperiment& e) { return held(e.peak.broad_gauss_v); };
    static const Slot gw = [](BraggPdExperiment& e) { return held(e.peak.broad_gauss_w); };
    // GSAS's LX (1/cos θ) and LY (tan θ) are edi's Lorentzian Y and X (ADR-0129).
    static const Slot lx = [](BraggPdExperiment& e) { return held(e.peak.broad_lorentz_y); };
    static const Slot ly = [](BraggPdExperiment& e) { return held(e.peak.broad_lorentz_x); };
    static const Slot trns = [](BraggPdExperiment& e) { return held(e.instrument.calib_sample_transparency); };
    static const std::vector<Term> cw2{{"GU", gu}, {"GV", gv}, {"GW", gw}, {"LX", lx}, {"LY", ly}, {"trns", trns},
                                       {"asym", nullptr}, {"shft", nullptr}};
    static const std::vector<Term> cw3{
        {"GU", gu}, {"GV", gv}, {"GW", gw}, {"GP", nullptr}, {"LX", lx}, {"LY", ly},
        {"S/L", [](BraggPdExperiment& e) { return held(e.peak.asym_fcj_1); }},
        {"H/L", [](BraggPdExperiment& e) { return held(e.peak.asym_fcj_2); }},
        {"trns", trns}, {"shft", nullptr}};
    if (tof) return type == 1 ? tof1 : tof3;
    return type == 2 ? cw2 : cw3;
}

// One histogram's instrument, with the profile one phase holds, read by the `.prm` reader: its records are given the
// key a `.prm` gives them, each on the line it has in the project, so a refusal names the project's own line.
struct PhaseProfile {  // NOLINT(bugprone-exception-escape): an experiment's move may throw, by the model's rule.
    BraggPdExperiment experiment;
    int type = 0;
    std::vector<bool> free;  // per profile term
    std::size_t line = 0;
};

// CW profile function 1 is a Gaussian of GU, GV and GW with the terms asym, F1 and F2. Without those three it is
// function 2 without its last terms, which stand in the same places.
void gaussian_only(const Exp& exp, const std::string& hap, const Record& head, int terms, const std::vector<bool>& free) {
    static constexpr std::array<const char*, 3> names{"asym", "F1", "F2"};
    if (terms != 6) exp.file.fail("CW profile function 1 has 6 terms, not " + std::to_string(terms), head.second);
    for (std::size_t t = 3; t < 6; ++t) {
        const Record& row = exp.at(hap + "PRCF " + std::to_string(t / 4 + 1), "the profile");
        if (exp.number(row, 15 * (t % 4), 15 * (t % 4) + 15) != 0. || free[t]) {
            exp.file.fail(detail::joined({"the term ", names[t - 3], " of CW profile function 1 is not read"}), row.second);
        }
    }
}

PhaseProfile phase_profile(const Exp& exp, const Histogram& histogram, int p) {
    const std::string hst = histogram_key(histogram.number), hap = pair_key(p, histogram.number);
    std::vector<std::string> lines(exp.file.lines.size());
    lines[histogram.line] = "INS   HTYPE   " + histogram.type;
    PhaseProfile out;
    for (const auto& [key, record] : exp.records) {
        const std::string rest = key.substr(6);
        if (key.starts_with(hst)) {
            if (rest.starts_with("PRCF")) continue;  // the instrument file's starting profiles; the phase's is used
            std::string value = record.first;
            // A TOF ICONS holds three constants. GSAS may leave a CW record's polarization behind them, which the
            // `.prm` reader takes for a fourth.
            if (rest == " ICONS" && histogram.type == "PNT") value.resize(std::min<std::size_t>(value.size(), 30));
            // ICONS columns 31 to 40 hold the refinement and damping flags, which the `.prm` reader does not take.
            if (rest == " ICONS" && value.size() > 30) value.replace(30, std::min<std::size_t>(10, value.size() - 30), std::min<std::size_t>(10, value.size() - 30), ' ');
            // GSAS takes 0.5 for the ratio of a second wavelength that states none.
            if (rest == " ICONS" && histogram.type == "PXC" && !Exp::cut(value, 10, 20).empty() && Exp::cut(value, 55, 65).empty()) {
                value.resize(std::max<std::size_t>(value.size(), 65), ' ');
                value.replace(55, 10, "       0.5");
            }
            lines[record.second] = detail::joined({"INS  1", rest, value});
        } else if (key.starts_with(hap) && rest.starts_with("PRCF")) {
            std::string value = record.first;
            if (rest == "PRCF  ") {
                // PTYP, NCOF, the cut-off, the damping flag and one refinement flag for each term (column 26 on).
                out.type = exp.whole(record, 0, 5);
                if (out.type < 0) {
                    exp.file.fail("profile function " + std::to_string(-out.type) + " with a table of peak shifts and shapes (" +
                                      std::to_string(out.type) + ") is not read", record.second);
                }
                const int terms = exp.whole(record, 5, 10);
                for (int t = 0; t < terms; ++t) out.free.push_back(Exp::flag(value, 25 + static_cast<std::size_t>(t), 'Y'));
                out.line = record.second;
                value.resize(std::min<std::size_t>(20, value.size()));
                if (histogram.type != "PNT" && out.type == 1) {
                    out.type = 2;
                    value.replace(0, 5, "    2");
                    gaussian_only(exp, hap, record, terms, out.free);
                }
            }
            lines[record.second] = detail::joined({"INS  1", rest, value});
        }
    }
    if (out.line == 0) exp.file.fail("phase " + std::to_string(p) + " has no profile in histogram " + std::to_string(histogram.number), histogram.line);
    std::string text;
    for (const auto& line : lines) text += line + "\n";
    const InstrumentFile file = detail::read_gsas_prm_text(exp.file.path, text);
    const RadiationProbeEnum probe = histogram.type == "PXC" ? RadiationProbeEnum::XRAY : RadiationProbeEnum::NEUTRON;
    out.experiment = detail::imported_cw_powder_experiment(probe);
    if (histogram.type == "PNT") {
        out.experiment.experiment_type.beam_mode = BeamModeEnum::TIME_OF_FLIGHT;
        out.experiment.instrument.calib_twotheta_offset.reset();
    }
    try {
        apply_instrument_file(out.experiment, file);
    } catch (const std::invalid_argument& error) {
        exp.file.fail(error.what(), out.line);
    }
    // The instrument is the project's own, not a file loaded into it.
    out.experiment.instrument_file_name.clear();
    out.experiment.instrument_file_format.clear();
    out.experiment.instrument_file_bank.clear();
    out.experiment.instrument_file_note.clear();
    out.experiment.instrument_file_items.clear();
    for (auto* parameter : out.experiment.parameters()) parameter->free = false;
    const auto& terms = profile_terms(histogram.type == "PNT", out.type);
    for (std::size_t t = 0; t < out.free.size(); ++t) {
        if (!out.free[t]) continue;
        Parameter* slot = t < terms.size() && terms[t].slot != nullptr ? terms[t].slot(out.experiment) : nullptr;
        if (slot == nullptr) {
            exp.file.fail("GSAS refines profile term " + std::to_string(t + 1) +
                              (t < terms.size() ? " (" + std::string(terms[t].name) + ")" : std::string()) +
                              ", which edi has no place for",
                          out.line);
        }
        slot->free = true;
    }
    return out;
}

// GSAS's background functions 1 (Chebyshev over the refined range), 7 and 8 (straight lines between points equally
// spaced in x or in 1/x) are edi's; the others have no edi form.
void background(const Exp& exp, const Histogram& histogram, BraggPdExperiment& experiment, double unit,
                std::pair<double, double> fitted, const WarningSink& warn) {
    const std::string hst = histogram_key(histogram.number);
    const Record& head = exp.at(hst + "BAKGD ", "histogram " + std::to_string(histogram.number));
    const int type = exp.whole(head, 0, 5), count = exp.whole(head, 5, 10);
    const bool free = Exp::flag(head.first, 14, 'Y');
    if (count < 1 || count > 36) exp.file.fail("a GSAS background has 1 to 36 terms", head.second);
    std::vector<double> terms;
    for (int row = 1; static_cast<int>(terms.size()) < count; ++row) {
        const Record& record = exp.at(hst + "BAKGD" + std::to_string(row), "the background");
        for (std::size_t i = 0; i < 4 && static_cast<int>(terms.size()) < count; ++i) {
            terms.push_back(exp.number_or_zero(record, 15 * i, 15 * i + 15));
        }
    }
    // The first term of functions 2, 4, 5 and 6 is a plain constant, so with the others at zero they are the Chebyshev
    // series with that constant.
    const bool constant = (type == 2 || type == 4 || type == 5 || type == 6) &&
                          std::all_of(terms.begin() + 1, terms.end(), [](double term) { return term == 0.; });
    if (type != 1 && type != 7 && type != 8 && !constant) {
        exp.file.fail("GSAS background function " + std::to_string(type) + " has no EasyDiffraction form (1, 7 and 8 do)", head.second);
    }
    if (constant && warn) {
        warn("In " + exp.file.path + ", the background of histogram " + std::to_string(histogram.number) + " is GSAS's function " +
             std::to_string(type) + ", which EasyDiffraction does not have. It holds only a constant, so the calculated pattern is "
             "the same; a refinement will use a Chebyshev series of as many terms.");
    }
    // POWPREF writes TRNGE, the range of the data it uses; before its first run that range is the fitted points'.
    auto [low, high] = fitted;
    const Record* range = exp.find(hst + " TRNGE");
    if (range != nullptr) {
        low = exp.number(*range, 0, 10) * unit;
        high = exp.number(*range, 10, 20) * unit;
    }
    if (!(low < high)) exp.file.fail("the refined range is empty", (range != nullptr ? *range : head).second);
    if (type == 1 || constant) {
        experiment.background_type = "chebyshev";
        experiment.background_x_min = low;
        experiment.background_x_max = high;
        for (int i = 0; i < count; ++i) {
            PolynomialTerm term;
            term.id = std::to_string(i + 1);
            term.order = i;
            take_value(term.coef, terms[static_cast<std::size_t>(i)]);
            term.coef.free = free;
            experiment.background_terms.push_back(term);
        }
        return;
    }
    if (count < 2) exp.file.fail("an interpolated GSAS background has at least 2 points", head.second);
    experiment.background_type = "line-segment";
    for (int i = 0; i < count; ++i) {
        const double f = static_cast<double>(i) / (count - 1);
        LineSegment point;
        point.id = std::to_string(i + 1);
        point.position = type == 7 ? low + f * (high - low) : 1. / (1. / low + f * (1. / high - 1. / low));
        take_value(point.intensity, terms[static_cast<std::size_t>(i)]);
        point.intensity.free = free;
        experiment.background.push_back(point);
    }
}

// The scale of one phase in one histogram: GSAS's histogram scale times the phase fraction, with the cell volume and
// the centidegree step taken out as edi's GSAS-II import does (ADR-0097).
Parameter phase_scale(const Exp& exp, const Histogram& histogram, int p, const Structure& structure) {
    const Record& hscale = exp.at(histogram_key(histogram.number) + "HSCALE", "the histogram scale");
    const Record& fraction = exp.at(pair_key(p, histogram.number) + "PHSFR ", "the phase fraction");
    const bool histogram_free = Exp::flag(hscale.first, 19, 'Y'), phase_free = Exp::flag(fraction.first, 19, 'Y');
    if (histogram_free && phase_free) {
        exp.file.fail("GSAS refines the histogram scale and a phase fraction together; edi has one scale for each phase", hscale.second);
    }
    const double value = detail::gsas_phase_scale(exp.number(hscale, 0, 15), exp.number(fraction, 0, 15), structure,
                                                  histogram.type == "PNT");
    if (!(std::isfinite(value) && value > 0.)) exp.file.fail("the phase scale is not positive", fraction.second);
    return Parameter(value, {}, histogram_free || phase_free);
}

// What GSAS holds per histogram and phase that edi has no place for refuses the import.
void refuse_unread(const Exp& exp, const Histogram& histogram, int p) {
    const std::string hap = pair_key(p, histogram.number);
    exp.refuse_set(hap + "EXTPOW", 15, 19, "powder extinction");
    exp.refuse_set(hap + "RADDAM", 15, 19, "radiation damage");
    if (const Record* zone = exp.find(hap + " ZONE ")) {
        if (Exp::cut(zone->first, 0, 20) != "0    0    0    0" && Exp::cut(zone->first, 0, 20) != "") {
            exp.file.fail("a zone restriction of the reflections is not read", zone->second);
        }
    }
}

void preferred_orientation(const Exp& exp, const Histogram& histogram, int p, BraggPdExperiment& experiment,
                           const std::string& structure) {
    const std::string hap = pair_key(p, histogram.number);
    const Record* axes = exp.find(hap + "NAXIS ");
    const int count = axes ? exp.whole(*axes, 0, 5) : 0;
    if (count == 0) return;
    const Record& record = exp.at(hap + "PREFO1", "the preferred orientation");
    const double ratio = exp.number(record, 0, 10);
    const bool free = Exp::flag(record.first, 53, 'Y');
    if (ratio == 1. && !free && count == 1) return;
    if (count > 1) exp.file.fail("March-Dollase texture along " + std::to_string(count) + " axes is not read (one is)", axes->second);
    if (Exp::flag(record.first, 54, 'Y')) exp.file.fail("a refined texture fraction is not read", record.second);
    if (histogram.type == "PNT") exp.file.fail("March-Dollase texture in a time-of-flight histogram is not read", record.second);
    PrefOrient row;
    row.structure_id = structure;
    take_value(row.march_r, ratio);
    row.march_r.free = free;
    int index[3];
    for (std::size_t i = 0; i < 3; ++i) {
        const double value = exp.number(record, 10 + 10 * i, 20 + 10 * i);
        if (value != std::round(value)) exp.file.fail("the texture axis is not a whole reflection", record.second);
        index[i] = static_cast<int>(std::lround(value));
    }
    row.index_h = index[0];
    row.index_k = index[1];
    row.index_l = index[2];
    experiment.preferred_orientation.push_back(row);
}

// The incident spectrum GSAS fitted to a vanadium run and divides the counts by (manual, "Incident spectrum"): its
// function, coefficients, their uncertainties and correlations. T is the time of flight in ms, or 2θ in degrees.
struct IncidentSpectrum {
    int type = 0;
    double low = 0., high = 0.;
    std::array<double, 12> coefficients{}, esds{};
    std::array<double, 78> correlations{};  // the upper triangle, row by row

    // The intensity at T and its variance.
    std::pair<double, double> at(double t) const {
        const auto& p = coefficients;
        double value = p[0];
        std::array<double, 12> slope{1.};
        const auto chebyshev = [&](std::size_t first, std::size_t order, double x) {
            for (std::size_t i = first; i < p.size(); ++i, ++order) {
                double now = 1., next = x;
                for (std::size_t k = 0; k < order; ++k) now = std::exchange(next, 2. * x * next - now);
                slope[i] = now;
                value += p[i] * now;
            }
        };
        if (type == 2 || type == 4) {
            slope[1] = std::exp(-p[2] / (t * t)) / std::pow(t, 5);
            slope[2] = -p[1] * slope[1] / (t * t);
            value += p[1] * slope[1];
        }
        if (type == 1 || type == 2) {
            for (std::size_t i = type == 1 ? 1 : 3; i < 11; i += 2) {
                const std::size_t half = (i + 1) / 2;  // i is odd
                const double power = std::pow(t, static_cast<double>(half));
                slope[i] = std::exp(-p[i + 1] * power);
                slope[i + 1] = -p[i] * power * slope[i];
                value += p[i] * slope[i];
            }
        }
        if (type == 3) chebyshev(1, 1, 2. / t - 1.);
        if (type == 4) chebyshev(3, 1, 2. / t - 1.);
        if (type == 5) chebyshev(1, 1, t / 10.);
        double variance = 0.;
        std::size_t k = 0;
        for (std::size_t i = 0; i < p.size(); ++i) {
            for (std::size_t j = i; j < p.size(); ++j) {
                variance += (i == j ? 1. : 2.) * correlations[k++] * esds[i] * esds[j] * slope[i] * slope[j];
            }
        }
        return {value, std::max(variance, 0.)};
    }
};

IncidentSpectrum incident_spectrum(const Exp& exp, const std::string& hst) {
    IncidentSpectrum out;
    const Record* head = exp.find(hst + "I ITYP");
    if (head == nullptr) return out;
    out.type = exp.whole(*head, 0, 5);
    if (out.type == 0) return out;
    if (out.type == 10) exp.file.fail("an incident spectrum measured point by point (type 10) is not read", head->second);
    if (out.type < 1 || out.type > 5) {
        exp.file.fail("incident spectrum function " + std::to_string(out.type) + " is not read (1 to 5 are)", head->second);
    }
    out.low = exp.number(*head, 5, 15);
    out.high = exp.number(*head, 15, 25);
    const auto fill = [&](const char* name, std::size_t per_row, std::size_t width, auto& values) {
        for (std::size_t i = 0; i < values.size(); ++i) {
            const Record& record = exp.at(hst + name + std::to_string(i / per_row + 1), "the incident spectrum");
            values[i] = exp.number(record, width * (i % per_row), width * (i % per_row) + width);
        }
    };
    fill("ICOFF", 4, 15, out.coefficients);
    fill("IECOF", 4, 15, out.esds);
    fill("IECOR", 10, 6, out.correlations);
    return out;
}

// Returns the first and the last fitted point.
std::pair<double, double> measured_data(const Exp& exp, const Histogram& histogram, BraggPdExperiment& experiment) {
    const std::string hst = histogram_key(histogram.number);
    const Record& name = exp.at(hst + "  HFIL", "histogram " + std::to_string(histogram.number));
    const std::string reference = Exp::cut(name.first, 0, 80);
    const fs::path file = detail::sibling_file(fs::path(exp.file.path), detail::referenced_basename(reference), [&] {
        exp.file.fail("several files beside the project match " + reference, name.second);
    });
    if (file.empty()) exp.file.fail("the data file " + reference + " is not beside the project", name.second);
    const int bank = exp.whole(exp.at(hst + " BANK ", "the data bank"), 0, 5);
    const bool tof = histogram.type == "PNT";
    GsasData data = read_gsas_data(file.string(), tof ? BeamModeEnum::TIME_OF_FLIGHT : BeamModeEnum::CONSTANT_WAVELENGTH);
    const auto pattern = std::find_if(data.patterns.begin(), data.patterns.end(), [&](const GsasPattern& item) { return item.bank.number == bank; });
    if (pattern == data.patterns.end()) exp.file.fail(reference + " has no bank " + std::to_string(bank), name.second);
    if (pattern->x.size() < 2) exp.file.fail(reference + " bank " + std::to_string(bank) + " holds fewer than two points", name.second);
    // The regions and the incident spectrum's range are in milliseconds or degrees.
    const double unit = tof ? 1000. : 1.;
    if (const IncidentSpectrum incident = incident_spectrum(exp, hst); incident.type != 0) {
        // Outside its range the function states no intensity, so a point there has no corrected value.
        std::vector<double> x, y, sigma;
        for (std::size_t i = 0; i < pattern->x.size(); ++i) {
            const double t = pattern->x[i] / unit;
            if (t < incident.low || t > incident.high) continue;
            const auto [intensity, variance] = incident.at(t);
            if (!(std::isfinite(intensity) && intensity > 0.)) {
                exp.file.fail("the incident spectrum is not positive at " + std::format("{:f}", t), exp.find(hst + "I ITYP")->second);
            }
            x.push_back(pattern->x[i]);
            y.push_back(pattern->y[i] / intensity);
            // A zero uncertainty says that the point was not measured (ADR-0126), so it stays zero.
            const double counted = pattern->sigma[i];
            sigma.push_back(counted == 0. ? 0. : std::hypot(counted, y.back() * std::sqrt(variance)) / intensity);
        }
        if (x.size() < 2) exp.file.fail("the incident spectrum covers fewer than two points of " + reference, name.second);
        pattern->x = std::move(x);
        pattern->y = std::move(y);
        pattern->sigma = std::move(sigma);
    }
    PdDataBase observations;
    if (tof) observations.time_of_flight = pattern->x;
    else observations.two_theta = pattern->x;
    if (!pattern->x_text.empty()) observations.axis_text = std::make_shared<const std::vector<std::string>>(pattern->x_text);
    observations.intensity_meas = pattern->y;
    observations.intensity_meas_su = pattern->sigma;
    experiment.data = std::move(observations);
    // The excluded regions, each dropping the points from its start to its end; one may start at the last point and run
    // past the scan (FAP.EXP's high-angle end).
    const Record* regions = exp.find(hst + " NEXC ");
    const int count = regions ? exp.whole(*regions, 0, 5) : 0;
    std::vector<bool> fitted(pattern->x.size(), true);
    for (int e = 1; e <= count; ++e) {
        char key[16];
        std::snprintf(key, sizeof key, "EXC%3d", e);
        const Record* found = exp.find(hst + key);
        if (found == nullptr) continue;  // an absent region states nothing
        const Record& record = *found;
        const double from = exp.number(record, 0, 10) * unit, to = exp.number(record, 10, 20) * unit;
        for (std::size_t i = 0; i < pattern->x.size(); ++i) {
            if (pattern->x[i] >= from && pattern->x[i] <= to) fitted[i] = false;
        }
    }
    if (!detail::exclude_unfitted(experiment, pattern->x, fitted)) {
        exp.file.fail("the excluded regions leave no point of " + reference + " to fit", name.second);
    }
    // GSAS takes every time of flight in a data file for the start of its bin, and TRNGE holds the positions it used. In
    // a file that holds the centres (Mantid's) its points, and so its calibration, are half a bin later than edi's.
    if (const Record* range = tof ? exp.find(hst + " TRNGE") : nullptr) {
        const double low = exp.number(*range, 0, 10) * unit;
        const auto after = std::ranges::lower_bound(pattern->x, low);
        if (after != pattern->x.begin() && after != pattern->x.end()) {
            const double before = *std::prev(after), width = *after - before;
            if (std::min(low - before, *after - low) > 0.25 * width) {
                exp.file.fail("GSAS used the points of " + reference + " half a bin later than the file has them, so its "
                              "calibration does not fit them; histogram " + std::to_string(histogram.number) + " is not read",
                              range->second);
            }
        }
    }
    const auto first = std::ranges::find(fitted, true) - fitted.begin();
    const auto last = std::find(fitted.rbegin(), fitted.rend(), true).base() - fitted.begin() - 1;
    return {pattern->x[static_cast<std::size_t>(first)], pattern->x[static_cast<std::size_t>(last)]};
}

// GSAS takes an X-ray histogram's f' and f'' for the tube its IRAD names, 1 to 9, from its table, which the project
// holds (`XF1`, `XF2`). For IRAD 0 they are the user's own (`FFANS`), 0 until the user gives some.
void check_xray_dispersion(const Exp& exp, const Histogram& histogram, const Structure& structure, double wavelength,
                           double end, const WarningSink& warn) {
    const std::string hst = histogram_key(histogram.number);
    const Record* irad = exp.find(hst + " IRAD ");
    if (irad == nullptr) return;
    const int tube = exp.whole(*irad, 0, 5);
    std::optional<detail::DispersionDifference> largest;
    std::optional<detail::DispersionDifference> replaced;
    const auto compare = [&](const std::string& type, double real, double imaginary, const Record* own) {
        if (std::none_of(structure.atom_sites.begin(), structure.atom_sites.end(),
                         [&](const auto& site) { return site->type_symbol.value() == type; })) return;
        if (own && (Exp::flag(own->first, 33, 'Y') || Exp::flag(own->first, 34, 'Y'))) {
            exp.file.fail("a refined f' or f'' of " + type + " is not read", own->second);
        }
        const bool given = own && (real != 0. || imaginary != 0.);
        if (given) {
            const auto held = detail::dispersion_difference(type, wavelength, 0., real, imaginary, "GSAS");
            if (held && held->share >= 0.01) exp.file.fail(detail::unread_dispersion("the project", "FFANS", *held), own->second);
        }
        const auto held = detail::dispersion_difference(type, wavelength, end, real, imaginary, "GSAS");
        if (!held || held->share < (given ? 0.001 : 0.01)) return;
        auto& most = given ? replaced : largest;
        if (!most || held->share > most->share) most = held;
    };
    if (tube == 0) {
        for (int c = 1; c <= 9; ++c) {
            const Record* own = exp.find(hst + "FFANS" + std::to_string(c));
            if (own == nullptr) continue;
            compare(atom_type(Exp::cut(own->first, 2, 10), true), exp.number_or_zero(*own, 10, 20),
                    exp.number_or_zero(*own, 20, 30), own);
        }
    } else if (tube > 0 && tube <= 9) {
        std::set<std::string> types;
        for (const auto& site : structure.atom_sites) types.insert(site->type_symbol.value());
        for (const std::string& type : types) {
            std::string element = type.substr(0, 1);
            if (type.size() > 1 && std::isalpha(static_cast<unsigned char>(type[1]))) {
                element += ascii_upper(type[1]);
            } else {
                element.insert(0, " ");
            }
            const Record* real = exp.find(" AFAC " + element + "_XF1");
            const Record* imaginary = exp.find(" AFAC " + element + "_XF2");
            const std::size_t at = 1 + 6 * static_cast<std::size_t>(tube - 1);
            if (real && imaginary) compare(type, exp.number_or_zero(*real, at, at + 6), exp.number_or_zero(*imaginary, at, at + 6), nullptr);
        }
    }
    if (warn && replaced) warn(detail::replaced_dispersion("The project", "FFANS", *replaced));
    if (warn && largest) {
        warn(detail::joined({"GSAS calculates histogram ", std::to_string(histogram.number),
                             tube == 0 ? " without f' and f'' (0 in the project's FFANS records)"
                                       : " with the f' and f'' of its X-ray tube (IRAD " + std::to_string(tube) + ")",
                             ", EasyDiffraction with those of the wavelength; the largest difference is ", largest->text}));
    }
}

BraggPdExperiment experiment_model(const Exp& exp, const Histogram& histogram, const std::map<int, Structure>& structures,
                                   const WarningSink& warn) {
    const std::string hst = histogram_key(histogram.number);
    const bool tof = histogram.type == "PNT";
    exp.refuse_set(hst + "ABSCOR", 15, 34, "absorption");
    if (const Record* fixed = exp.find(hst + " NFXB ")) {
        if (exp.whole(*fixed, 0, 5) != 0) exp.file.fail("fixed background points are not read", fixed->second);
    }
    if (const Record* diffuse = exp.find(hst + "DFUS  ")) {
        if (exp.whole(*diffuse, 0, 5) != 0) exp.file.fail("diffuse scattering terms are not read", diffuse->second);
    }
    const auto phases = histogram_phases(exp, histogram.number);
    PhaseProfile common = phase_profile(exp, histogram, phases.front());
    BraggPdExperiment experiment = std::move(common.experiment);
    // The zero, wavelength, polarization and d-to-TOF flags (ICONS columns 33 to 35, as EXPGUI reads them).
    const Record& icons = exp.at(hst + " ICONS", "the instrument");
    auto& instrument = experiment.instrument;
    const auto refine = [&](Parameter* parameter, bool free) { if (parameter) parameter->free = free; };
    if (tof) {
        refine(&instrument.calib_d_to_tof_linear, Exp::flag(icons.first, 32, 'C'));
        refine(&instrument.calib_d_to_tof_quadratic, Exp::flag(icons.first, 33, 'A'));
        refine(&instrument.calib_d_to_tof_offset, Exp::flag(icons.first, 34, 'Z'));
    } else {
        if (Exp::flag(icons.first, 32, 'L') || Exp::flag(icons.first, 32, 'R') || Exp::flag(icons.first, 32, 'T')) {
            exp.file.fail("a refined wavelength is not read", icons.second);
        }
        refine(held(instrument.setup_polarization_coefficient), Exp::flag(icons.first, 33, 'P'));
        refine(held(instrument.calib_twotheta_offset), Exp::flag(icons.first, 34, 'Z'));
        if (histogram.type == "PXC") experiment.xray_form_factor = "it1992";
    }
    if (histogram.type != "PXC") experiment.neutron_scattering_length = "sears1992";

    const auto fitted = measured_data(exp, histogram, experiment);
    background(exp, histogram, experiment, tof ? 1000. : 1., fitted, warn);
    for (const int p : phases) {
        const Structure& structure = structures.at(p);
        refuse_unread(exp, histogram, p);
        if (histogram.type == "PXC") check_xray_dispersion(exp, histogram, structure, instrument.setup_wavelength->value.get(), fitted.second, warn);
        LinkedStructure link;
        link.structure_id = structure.name.value();
        const Parameter scale = phase_scale(exp, histogram, p, structure);
        link.scale.value = scale.value.get();
        link.scale.free = scale.free.get();
        if (p != phases.front()) {
            // A phase whose profile differs holds its own values, fixed, as FullProf's import keeps them (ADR-0129).
            PhaseProfile own = phase_profile(exp, histogram, p);
            if (own.type != common.type) exp.file.fail("the phases of histogram " + std::to_string(histogram.number) + " use different profile functions", own.line);
            detail::FixedPeakProfile overrides;
            const auto& terms = profile_terms(tof, own.type);
            for (std::size_t t = 0; t < terms.size(); ++t) {
                if (terms[t].slot == nullptr) continue;
                Parameter* mine = terms[t].slot(own.experiment);
                Parameter* shared = terms[t].slot(experiment);
                if (mine == nullptr || shared == nullptr) continue;
                // GSAS flags each phase's terms on their own, so a later phase's refined term is its own parameter
                // even when it starts at the first phase's value. A fixed one stays fixed unless both are fixed at
                // one value.
                const bool own_free = t < own.free.size() && own.free[t];
                const bool sample = std::string(terms[t].name) == "trns";
                if (own_free) exp.file.fail("phase " + std::to_string(p) + " refines its own " + terms[t].name, own.line);
                if (!shared->free.get() && mine->value.get() == shared->value.get()) continue;
                if (sample) exp.file.fail("phase " + std::to_string(p) + " holds its own " + terms[t].name, own.line);
                overrides.emplace(detail::fullprof_phase_peak_key(*mine->spec), mine->value.get());
            }
            link.fixed_peak_profile = detail::format_fixed_peak_profile(overrides);
        }
        experiment.linked_structures.push_back(link);
        preferred_orientation(exp, histogram, p, experiment, structure.name.value());
    }
    return experiment;
}

// GSAS's atom constraints (`LNCN`): each ties the shifts of atom parameters, across phases too, each by its own
// factor. They become edi relations as FullProf's shared codewords do. A term names its phase, its atom (hexadecimal)
// and the parameter, then the factor (manual, LNCN; EXPGUI constrinfo).
std::vector<detail::SharedShiftGroup> atom_constraints(const Exp& exp, Project& project, const std::map<int, Structure>& structures) {
    std::map<int, std::vector<std::pair<const Record*, std::string>>> rows;  // constraint → its records, in order
    for (const auto& [key, record] : exp.records) {
        if (!key.starts_with("LNCN")) continue;
        const auto number = parse_number(key.substr(4, 4), Grammar::fortran);
        if (!number) exp.file.fail("'" + key + "' names no constraint", record.second);
        rows[static_cast<int>(*number)].emplace_back(&record, key);
    }
    std::vector<detail::SharedShiftGroup> groups;
    for (const auto& [number, records] : rows) {
        detail::SharedShiftGroup group{"gsas" + std::to_string(number), {}};
        for (const auto& [record, key] : records) {
            for (std::size_t at = 2; at + 8 <= record->first.size(); at += 16) {
                const std::string term = record->first.substr(at, std::min<std::size_t>(16, record->first.size() - at));
                if (Exp::cut(term, 0, 16).empty()) break;
                const std::string phase = Exp::cut(term, 0, 1), atom = Exp::cut(term, 1, 4), name = Exp::cut(term, 4, 8);
                const auto factor = parse_number(Exp::cut(term, 8, 16), Grammar::fortran);
                int phase_number = 0;  // no phase has number 0, so a term that names none is refused below
                std::from_chars(phase.data(), phase.data() + phase.size(), phase_number);
                const auto structure = structures.find(phase_number);
                char* rest = nullptr;
                const auto index = static_cast<std::size_t>(std::strtoull(atom.c_str(), &rest, 16));
                if (rest == atom.c_str() || structure == structures.end() || !factor || *factor == 0.) {
                    exp.file.fail("the constraint term '" + term + "' is not read", record->second);
                }
                auto& held = project.structures;
                const auto found = std::find_if(held.begin(), held.end(), [&](const auto& item) { return item->name.value() == structure->second.name.value(); });
                if (index < 1 || index > (*found)->atom_sites.size()) exp.file.fail("the constraint term '" + term + "' names no atom", record->second);
                AtomSite& site = *(*found)->atom_sites[index - 1];
                Parameter* parameter = name == "X" ? &site.fract_x : name == "Y" ? &site.fract_y : name == "Z" ? &site.fract_z
                                     : name == "FRAC" ? &site.occupancy : name == "UISO" ? &site.adp_iso : nullptr;
                if (parameter == nullptr) exp.file.fail("a constraint on " + name + " is not read (X, Y, Z, FRAC and UISO are)", record->second);
                if (!parameter->free.get()) {
                    exp.file.fail("the constraint ties " + name + " of atom " + site.id.value() + ", which GSAS does not refine (LNCN " + std::to_string(number) + ")", record->second);
                }
                group.members.push_back({parameter, *factor, structure->second.name.value() + "." + site.id.value() + "." + name});
            }
        }
        if (group.members.size() > 1) groups.push_back(std::move(group));
    }
    return groups;
}

// GSAS's intensity is the histogram scale times each phase's fraction over its cell volume (item 7), so a refined
// histogram scale moves every phase of the histogram at once and a refined cell moves its own phase's scale.
void histogram_scales(const Exp& exp, Project& project, const std::vector<Histogram>& list) {
    for (std::size_t k = 0; k < list.size(); ++k) {
        const Record& hscale = exp.at(histogram_key(list[k].number) + "HSCALE", "the histogram scale");
        auto& experiment = *project.experiments[k];
        std::vector<detail::VolumeScaleMember> members;
        for (const auto& link : experiment.linked_structures) {
            members.push_back({&link->scale, link->structure_id.value(), experiment.name.value() + "." + link->structure_id.value()});
        }
        const bool shared = Exp::flag(hscale.first, 19, 'Y') && members.size() > 1;
        detail::add_volume_scale_relations(project, "gsas_scale" + std::to_string(list[k].number), members, 1, shared,
                                           [&](const std::string& member) { exp.file.fail("the phase scale " + member + " has no name", 0); });
    }
}

Project convert(const std::string& path, const WarningSink& warn) {
    const Exp exp(path, warn);
    for (const auto& [key, record] : exp.records) {
        if (key.starts_with("LEQV")) exp.file.fail("GSAS's LEQV constraints are not read", record.second);
    }
    const Record& phase_types = exp.at(" EXPR NPHAS ", "the project");
    const auto list = histograms(exp);
    const bool keep_charge = std::any_of(list.begin(), list.end(), [](const Histogram& h) { return h.type == "PXC"; });
    std::map<int, Structure> structures;
    std::set<std::string> names;
    for (int p = 1; p <= 9; ++p) {
        const std::string type = Exp::cut(phase_types.first, 5 * static_cast<std::size_t>(p - 1), 5 * static_cast<std::size_t>(p));
        if (type.empty() || type == "0") continue;
        if (type != "1") {
            const char* kind = type == "2" || type == "3" ? "magnetic" : type == "4" ? "macromolecular" : type == "10" ? "Pawley" : "other";
            exp.file.fail("phase " + std::to_string(p) + " is a " + kind + " phase (type " + type + "); nuclear phases are read", phase_types.second);
        }
        Structure structure = structure_model(exp, p, keep_charge);
        std::string name = structure.name.value();
        for (int k = 2; names.contains(name); ++k) name = structure.name.value() + "_" + std::to_string(k);
        structure.name = name;
        names.insert(name);
        structures.emplace(p, std::move(structure));
    }
    if (structures.empty()) exp.file.fail("the project has no phase", phase_types.second);

    Project project = empty_project("gsas_import", {});
    if (const Record* title = exp.find("      DESCR ")) project.metadata.title = Exp::cut(title->first, 0, 80);
    project.fitting_mode = list.size() == 1 ? "single" : "joint";
    for (const auto& [p, structure] : structures) add_loaded_structure(project, structure);
    std::set<std::string> experiments;
    for (const auto& histogram : list) {
        auto experiment = experiment_model(exp, histogram, structures, warn);
        const Record& file = exp.at(histogram_key(histogram.number) + "  HFIL", "the histogram");
        std::string name = detail::imported_name(fs::path(detail::referenced_basename(Exp::cut(file.first, 0, 80))).stem().string(), "hist_");
        if (experiments.contains(name) || names.contains(name)) name = detail::imported_name(detail::joined({name,
            "_hist", std::to_string(histogram.number)}), "hist_");
        experiment.name = name;
        experiments.insert(name);
        add_loaded_experiment(project, std::move(experiment));
    }
    auto groups = atom_constraints(exp, project, structures);
    detail::add_shared_shift_relations(project, groups, [&](const std::string& member) {
        exp.file.fail("the constrained parameter " + member + " has no name", 0);
    });
    histogram_scales(exp, project, list);
    detail::place_sites(project);
    if (!project.constraints.empty()) {
        if (!apply_relations(project)) exp.file.fail("the GSAS constraints cannot be held as EasyDiffraction relations: " + relation_problem(project), 0);
        refresh_relations(project);
    }
    return project;
}

}  // namespace

namespace detail {
Project import_gsas_exp_project(const std::string& path, const WarningSink& on_warning) {
    return reading_file(path, [&] { return convert(path, on_warning); });
}
}  // namespace detail
}  // namespace edi
