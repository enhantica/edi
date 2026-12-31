// SPDX-License-Identifier: BSD-3-Clause
// FullProf's `.irf` (ADR-0129). Each bank is written as `.edi` text and read by edi's own reader, so a bank meets every
// rule a project's experiment does. The file part keeps its own laws or table: nothing is added to anything.
#include "fullprof_wavelength.hpp"

#include "edi/fullprof_irf.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <locale>
#include <numbers>
#include <optional>
#include <regex>
#include <set>
#include <sstream>
#include <stdexcept>
#include <vector>

#include "edi/io.hpp"
#include "identity_bridge.hpp"
#include "instrument_text.hpp"

namespace edi {
namespace {

using namespace instrument_text;

int res_note(const std::string& text, const std::string& path) {
    static const std::regex note(
        R"(\b(?:ireso|res)(?:[ \t]*[=:][ \t]*|[ \t]+(?=[+.0-9-]))([^\s),;]+))", std::regex::icase);
    std::smatch found;
    if (!std::regex_search(text, found, note)) return 0;
    const auto res = detail::fullprof_integer(found[1].str());
    if (!res || *res < 1 || *res > 6) {
        throw IoError(path + ": invalid FullProf Res '" + found[1].str() + "'");
    }
    return *res;
}

// ---- the file's records -------------------------------------------------------------------------------------------

// FullProf reads its numeric records free-format: a Fortran list-directed read (`read(line,*)`, as CrysFML's IRF
// reader Pow_IRF.f90 reads THRG, TOFRG, ASYM and TWOTH). Values split by blanks, or by a comma or slash with blanks
// around it; `r*c` is r copies of c; a slash ends the values; a null value (`,,` or `r*`) is no number. Each value is a
// signed decimal with an optional exponent, with E, D or a sign alone. Rows and tables use the same grammar.
struct Values {
    Row numbers;
    std::vector<std::string> spelled;  // each value as written, for an integer field
    std::string error;
};

bool list_blank(char c) { return c == ' ' || c == '\t'; }

// Moves `at` past the blanks that stand there.
void skip_blanks(const std::string& text, std::size_t& at) {
    while (at < text.size() && list_blank(text[at])) ++at;
}

// Splits `r*c` into its count and its value; a token without a star leaves both as they are. False, with the reason
// in `error`, when the count is no count or no value follows it.
bool split_repeat(const std::string& token, std::size_t& count, std::string& constant, std::string& error) {
    if (const auto star = token.find('*'); star != std::string::npos) {
        const auto repeat = integer_word(token.substr(0, star), Grammar::fortran);
        if (!repeat || *repeat < 1 || token[0] == '+' || token[0] == '-' || *repeat > 1000) {
            error = "'" + token + "' is not a repeat count and a value";
            return false;
        }
        constant = token.substr(star + 1);
        if (constant.empty()) {
            error = "'" + token + "' gives null values, no numbers";
            return false;
        }
        count = static_cast<std::size_t>(*repeat);
    }
    return true;
}

// Adds the number `token` gives, as many times as it says. False, with the reason in `out.error`, when it gives none.
bool add_value(const std::string& token, Values& out) {
    std::size_t count = 1;
    std::string constant = token;
    if (!split_repeat(token, count, constant, out.error)) return false;
    const auto read = scan_number(constant, Grammar::fortran);
    if (!read) {
        out.error = "'" + constant + "' is not a number";
        return false;
    }
    for (std::size_t k = 0; k < count; ++k) {
        out.numbers.push_back(read->value);
        out.spelled.push_back(constant);
    }
    return true;
}

// Moves `at` past what separates two values. False when no value may follow: at a slash, at the record's end after a
// comma, and at a second comma, which `error` then names.
bool pass_separator(const std::string& text, std::size_t& at, std::string& error) {
    skip_blanks(text, at);
    if (at < text.size() && text[at] == '/') return false;
    if (at < text.size() && text[at] == ',') {
        ++at;
        skip_blanks(text, at);
        // A comma at the record's end separates nothing.
        if (at >= text.size()) return false;
        if (text[at] == ',') {
            error = "a null value (an empty field between commas) is no number";
            return false;
        }
    }
    return true;
}

Values list_directed(const std::string& text) {
    Values out;
    std::size_t at = 0;
    skip_blanks(text, at);
    bool expect = true;  // a value may begin here
    while (at < text.size() && expect) {
        std::size_t end = at;
        while (end < text.size() && !list_blank(text[end]) && text[end] != ',' && text[end] != '/') ++end;
        const std::string token = text.substr(at, end - at);
        if (token.empty()) {
            out.error = "a null value (an empty field between commas) is no number";
            return out;
        }
        if (!add_value(token, out)) return out;
        at = end;
        expect = pass_separator(text, at, out.error);
    }
    return out;
}

// One line of the file as FullProf reads it, its fields already read.
struct Record {
    std::size_t line = 0;
    std::string label;               // lower case; empty for a row of numbers
    std::string word;                // the label as written
    std::vector<std::string> words;  // the text after the label, by blanks (JOBT, GEOM)
    Values values;                   // the numbers after the label, or the row's
    bool known = true;               // a label edi reads (an unknown one is refused by the bank that holds it)

    bool is(const char* name) const { return label == name; }
};

const std::set<std::string>& text_labels() {
    static const std::set<std::string> labels{"jobt", "geom", "title", "irftype", "end", "d-spacing"};
    return labels;
}
const std::set<std::string>& number_labels() {
    static const std::set<std::string> labels{"wave",  "prof",  "cthm",   "thrg",  "asym",  "asymm", "uvwxyz", "uvwxyz1",
                                              "uvwxyz2", "nprof", "tofrg", "d2tof", "zd2tof", "d2tot", "twoth",
                                              "sigma", "gamma", "alfbe", "alfbt", "list_sig_gam_alf_bet_shift",
                                              "npoints", "n_points"};
    return labels;
}

// Every record of the file, read once, before anything looks at the file: what follows (the Res, the banks and each
// bank's items) reads these records only. A field that does not read is held on its record and refuses the bank
// that reads it, so a sibling bank stands.
std::vector<Record> records_of(const Source& file) {
    std::vector<Record> out;
    for (std::size_t i = 0; i < file.lines.size(); ++i) {
        const std::string& raw = file.lines[i];
        const std::string text = raw.substr(0, raw.find_first_of("!#"));
        const auto first = text.find_first_not_of(" \t");
        if (first == std::string::npos) continue;
        Record record;
        record.line = i;
        const char lead = text[first];
        if (std::isdigit(static_cast<unsigned char>(lead)) || lead == '.' || lead == '+' || lead == '-' || lead == ',') {
            record.values = list_directed(text);
        } else {
            const auto end = text.find_first_of(" \t", first);
            record.word = text.substr(first, end == std::string::npos ? std::string::npos : end - first);
            record.label = lower(record.word);
            // CrysFML reads ASYMM as ASYM, and UVWXYZ1 as UVWXYZ (the law of both wavelengths).
            if (record.label == "asymm") record.label = "asym";
            if (record.label == "uvwxyz1") record.label = "uvwxyz";
            const std::string rest = end == std::string::npos ? std::string() : text.substr(end);
            std::istringstream in(rest);
            for (std::string w; in >> w;) record.words.push_back(w);
            if (number_labels().contains(record.label)) record.values = list_directed(rest);
            else record.known = text_labels().contains(record.label);
        }
        out.push_back(std::move(record));
    }
    return out;
}

// JOBT is free text in FullProf ("XRAY", "NEUT", "CW Neutrons", "TOF Neutrons"): the words name the probe and the
// beam mode, in any order. A word that names neither is a comment.
struct Job {
    std::optional<std::string> probe;
    bool tof = false;
};

Job job(const Source& file, const Record& record) {
    Job job;
    bool cw = false;
    for (const std::string& raw : record.words) {
        const std::string word = lower(raw);
        std::optional<std::string> probe;
        if (word.starts_with("neut")) probe = "neutron";
        if (word.starts_with("xray") || word.starts_with("x-ray")) probe = "xray";
        if (probe && job.probe && probe != job.probe) file.fail("JOBT names both X-rays and neutrons", record.line);
        if (probe) job.probe = probe;
        job.tof = job.tof || word == "tof";
        cw = cw || word == "cw";
    }
    if (job.tof && cw) file.fail("JOBT names both CW and TOF", record.line);
    if (job.tof && job.probe == "xray") file.fail("JOBT names TOF X-rays", record.line);
    return job;
}

// A record's numbers, or the refusal its field holds.
const Row& numbers(const Source& file, const Record& record) {
    if (!record.values.error.empty()) file.fail(record.values.error, record.line);
    return record.values.numbers;
}

// A bank's records end at a bare END; each labelled record is given once in a bank (a second would leave which holds
// unsaid), FullProf's own D-spacing report heading apart.
bool ends(const Source& file, const Record& record) {
    if (!record.is("end")) return false;
    if (!record.words.empty()) file.fail("END stands alone, and this one is followed by " + record.words.front(), record.line);
    return true;
}

// D2TOF and ZD2TOF state one calibration (ZD2TOF puts the zero first): a bank gives it once, in either spelling.
void once(const Source& file, std::set<std::string>& given, const Record& record) {
    if (record.label.empty() || record.is("d-spacing")) return;
    const std::string identity = record.is("zd2tof") ? "d2tof" : record.label;
    if (!given.insert(identity).second) file.fail("the record " + record.word + " is given twice", record.line);
}

// The CW width law IRFTYPE names (CrysFML Pow_IRF): TCH_pV_IRF1 is Res=1's tan θ laws, TCH_pV_IRF2 Res=2's (a 2θ
// Lorentzian), TCH_pV_IRF3 Res=3's (both 2θ). pV_IRF is a pseudo-Voigt of free mixing, which no Res reads. Without
// IRFTYPE a keyed width row is TCH_pV_IRF1's, CrysFML's default.
std::optional<int> irf_law(const Source& file, const std::vector<Record>& records) {
    for (const Record& record : records) {
        if (!record.is("irftype")) continue;
        const std::string value = record.words.empty() ? "" : lower(record.words[0]);
        if (record.words.size() == 1) {
            if (value == "tch_pv_irf1") return 1;
            if (value == "tch_pv_irf2") return 2;
            if (value == "tch_pv_irf3") return 3;
        }
        file.fail("IRFTYPE '" + (record.words.empty() ? std::string() : record.words[0]) +
                      "' is not read (TCH_pV_IRF1, 2 and 3 are)",
                  record.line);
    }
    return std::nullopt;
}

// ---- constant wavelength, Res=1 to 4 ----------------------------------------------------------------------------

void write_cw_bank(Bank& bank, int res, const std::optional<std::string>& probe, const std::optional<Row>& wave,
                   const std::optional<Row>& asym, const std::optional<Row>& widths,
                   const std::optional<double>& polarization, const std::vector<Row>& table) {
    const bool fcj = asym && ((*asym)[0] != 0. || (*asym)[1] != 0.);
    bank.line("_experiment_type.sample_form powder");
    bank.line("_experiment_type.beam_mode 'constant wavelength'");
    if (probe) bank.line("_experiment_type.radiation_probe " + *probe);
    bank.line("_experiment_type.scattering_type bragg");
    bank.line(std::string("_peak_profile.function ") + (fcj ? "cwl_tch_pseudo_voigt_fcj" : "cwl_tch_pseudo_voigt"));
    // FullProf's 2θ polynomials are in 2θ in degrees, as edi's are (FullProf manual, Res; fp2k 8.50 computes them so).
    const bool gauss_2theta = res == 3, lorentz_2theta = res == 2 || res == 3;
    if (res != 4) {
        bank.line(std::string("_instrument_profile.broad_gauss_law ") + (gauss_2theta ? "two_theta" : "tan_theta"));
        bank.line(std::string("_instrument_profile.broad_lorentz_law ") + (lorentz_2theta ? "two_theta" : "tan_theta"));
        // NOLINTNEXTLINE(bugprone-unchecked-optional-access): cw_bank refused a law without widths
        const Row& w = *widths;
        bank.item("_instrument_profile.broad_gauss_u", w[0]);
        bank.item("_instrument_profile.broad_gauss_v", w[1]);
        bank.item("_instrument_profile.broad_gauss_w", w[2]);
        bank.item("_instrument_profile.broad_lorentz_x", w[3]);
        bank.item("_instrument_profile.broad_lorentz_y", w[4]);
        bank.item("_instrument_profile.broad_lorentz_z", w[5]);
    } else {
        for (const char* tag : {"_instrument_profile.broad_gauss_u", "_instrument_profile.broad_gauss_v", "_instrument_profile.broad_gauss_w",
                                "_instrument_profile.broad_lorentz_x", "_instrument_profile.broad_lorentz_y"}) {
            bank.item(tag, 0., false);
        }
        bank.line("_instrument_profile.kind table");
    }
    if (fcj) {
        // One zero aperture: FullProf takes the other as the sum of two equal apertures.
        double s = (*asym)[0], d = (*asym)[1];
        if ((s == 0.) != (d == 0.)) {
            s = d = (s + d) / 2.;
            bank.computed({"_instrument_profile.asym_fcj_sl", "_instrument_profile.asym_fcj_dl"});
        }
        bank.item("_instrument_profile.asym_fcj_sl", s);
        bank.item("_instrument_profile.asym_fcj_dl", d);
    }
    if (wave) {
        bank.item("_instrument.setup_wavelength", (*wave)[0]);
        if (probe == "xray" && (*wave)[2] != 0. && (*wave)[1] != (*wave)[0]) {
            bank.item("_instrument.setup_wavelength_2", (*wave)[1]);
            bank.item("_instrument.setup_wavelength_2_to_1_ratio", (*wave)[2]);
        }
    } else {
        bank.line("_instrument.setup_wavelength ?");
    }
    bank.line("_instrument.calib_twotheta_offset 0");
    if (polarization) {
        // FullProf's CTHM is cos²(2θ_m) of a monochromator with K = 0.5, as the pcr importer reads its own CTHM.
        bank.item("_instrument.setup_polarization_coefficient", 0.5);
        bank.item("_instrument.setup_monochromator_twotheta", std::acos(std::sqrt(*polarization)) * 180. / std::numbers::pi);
        bank.computed({"_instrument.setup_monochromator_twotheta"});
    }
    if (res == 4) {
        bank.line("loop_\n_instrument_profile_table.id\n_instrument_profile_table.two_theta\n_instrument_profile_table.broad_gauss_fwhm\n_instrument_profile_table.broad_lorentz_fwhm");
        for (std::size_t k = 0; k < table.size(); ++k) {
            const Row& r = table[k];
            bank.line(std::to_string(k + 1) + " " + number(r[0]) + " " + number(r[1]) + " " + number(r[2]));
        }
    }
}

void settle_cw_probe(const Source& file, const std::optional<Row>& wave, std::optional<std::string>& probe,
                     std::optional<double>& polarization) {
    const bool doublet = wave && detail::fullprof_doublet((*wave)[0], (*wave)[1], (*wave)[2]);
    if (probe == "neutron") {
        if (doublet) file.fail("a neutron file has one wavelength", file.lines.size() - 1);
        // FullProf applies CTHM to X-rays only; a neutron file may carry it as 0 (Studsvik.irf in CrysFML's examples).
        polarization.reset();
    }
    if (doublet || polarization) probe = "xray";
}

void check_cw_complete(const Source& file, int res, const std::optional<Row>& widths, const std::optional<Row>& second,
                       const std::optional<std::size_t>& count, const std::vector<Row>& table) {
    if (res != 4 && second && !widths) {
        file.fail("UVWXYZ2 gives the second wavelength's widths, and nothing gives the first's",
                  file.lines.empty() ? 0 : file.lines.size() - 1);
    }
    if (second && widths && *second != *widths) {
        file.fail("a second wavelength with its own width law is not read", file.lines.empty() ? 0 : file.lines.size() - 1);
    }
    if (res == 4 && (!count || table.size() != *count)) {
        file.fail("the Res=4 table holds " + std::to_string(table.size()) + " rows, not its stated " +
                      std::to_string(count.value_or(0)),
                  file.lines.empty() ? 0 : file.lines.size() - 1);
    }
    if (res != 4 && !widths) file.fail("no U V W X Y Z row", file.lines.empty() ? 0 : file.lines.size() - 1);
}

// A bare row of a Res=4 table: first its number of points, then the points.
void cw_table_row(const Source& file, const Record& record, const Row& values, bool crysfml_table,
                  std::optional<std::size_t>& count, std::vector<Row>& table) {
    const std::size_t i = record.line;
    if (!count) {
        if (values.size() != 1 || !integer_word(record.values.spelled[0], Grammar::fortran) || values[0] < 1.) {
            file.fail("a Res=4 table starts with its number of points", i);
        }
        // The bound before the conversion, so a count no size_t holds is refused, not converted.
        if (values[0] > 60.) file.fail("a Res=4 table holds at most 60 points", i);
        count = static_cast<std::size_t>(values[0]);
        return;
    }
    // FullProf reads the counted table in free format, three values a point (fp2k 8.50: a fourth column
    // is read as the next point's 2θ), so a row is exactly 2θ, Gaussian FWHM, Lorentzian FWHM.
    // CrysFML's N_POINTS table may add a peak shift and an intensity factor, which edi's table reads only
    // as none (0 and 1).
    if (crysfml_table && (values.size() == 4 || values.size() == 5)) {
        if (values[3] != 0. || (values.size() == 5 && values[4] != 1.)) {
            file.fail("a table row's shift or intensity factor is not read (0 and 1 are)", i);
        }
    } else if (values.size() != 3) {
        file.fail("a Res=4 row is 2θ, Gaussian FWHM and Lorentzian FWHM", i);
    }
    if (!table.empty() && values[0] <= table.back()[0]) file.fail("the Res=4 table is not in 2θ order", i);
    if (table.size() == count) file.fail("the table holds more rows than its stated " + std::to_string(*count), i);
    table.push_back(Row(values.begin(), values.begin() + 3));
}

void cw_n_points(const Source& file, const Record& record, int res, std::optional<std::size_t>& count) {
    const std::size_t i = record.line;
    const Row& values = numbers(file, record);
    if (res != 4) file.fail("N_POINTS starts a table, which only Res=4 reads", i);
    if (count) file.fail("the table's count is given twice", i);
    if (values.size() != 1 || !integer_word(record.values.spelled[0], Grammar::fortran) || values[0] < 1.) {
        file.fail("N_POINTS is the table's number of points", i);
    }
    // CrysFML sizes its table from this count, so FullProf's 60-point limit on its bare table is no bound
    // here; the bound only keeps the count a size.
    if (values[0] > 1e6) file.fail("N_POINTS " + record.values.spelled[0] + " is no table's size", i);
    count = static_cast<std::size_t>(values[0]);
}

// WAVE, PROF, CTHM, THRG or ASYM.
void cw_directive(const Source& file, const Record& record, std::optional<Row>& wave,
                  std::optional<double>& polarization, std::optional<Row>& asym) {
    const std::size_t i = record.line;
    const Row& values = numbers(file, record);
    if (record.is("wave") && values.size() == 3) {
        if (const char* problem = detail::fullprof_wavelength_problem(values[0], values[1], values[2])) {
            file.fail(std::string("WAVE: ") + problem, i);
        }
        wave = values;
    } else if (record.is("wave") && values.size() == 1) {
        // One wavelength (CrysFML's IRF reader takes it so).
        if (const char* problem = detail::fullprof_wavelength_problem(values[0], 0., 0.)) {
            file.fail(std::string("WAVE: ") + problem, i);
        }
        wave = Row{values[0], values[0], 0.};
    } else if (record.is("prof") && !values.empty()) {
        const std::string& spelled = record.values.spelled[0];
        if (integer_word(spelled, Grammar::fortran) != 7) file.fail("PROF " + spelled + ": only PROF 7 (TCH pseudo-Voigt) is read", i);
    } else if (record.is("cthm") && values.size() == 1 && values[0] >= 0. && values[0] <= 1.) {
        polarization = values[0];
    } else if (record.is("asym") && values.size() == 2) {
        asym = values;
    } else if (!record.is("thrg") || values.size() != 3) {
        file.fail("unsupported directive " + record.word, i);
    }
}

void check_cw_law(const Source& file, const std::vector<Record>& records, int res, bool keyed_rows) {
    // A keyed row is in CrysFML's basis, whose 2θ polynomials are in 2θ/100; edi's (and FullProf's bare rows) are
    // in degrees. The law IRFTYPE names must be the Res the file is read with.
    const std::optional<int> law = irf_law(file, records);
    // CrysFML's writer names the law before a table too, which reads the table and no law: a table file may name
    // one. Polynomial widths, keyed or bare, are the law's.
    if ((keyed_rows || (law && res != 4)) && law.value_or(1) != res) {
        const int named = law.value_or(1);
        const auto at = std::find_if(records.begin(), records.end(), [](const Record& r) {
            return r.is("irftype") || r.is("uvwxyz") || r.is("uvwxyz2");
        });
        file.fail("the widths are TCH_pV_IRF" + std::to_string(named) + "'s law (Res=" + std::to_string(named) +
                      "), and the file is read as Res=" + std::to_string(res),
                  at->line);
    }
}

Row crysfml_basis(Row row, int res) {
    if (res == 2 || res == 3) {
        row[3] /= 1e4;
        row[4] /= 1e2;
    }
    if (res == 3) {
        row[0] /= 1e4;
        row[1] /= 1e2;
    }
    return row;
}

Bank cw_bank(const Source& file, const std::vector<Record>& records, int res) {
    Bank bank;
    // The first wavelength's widths and the second's: CrysFML's UVWXYZ (or UVWXYZ1) sets both, UVWXYZ2 the second
    // only; FullProf's second bare row is the second wavelength's.
    std::optional<Row> widths, second, wave, asym;
    const bool keyed_rows = std::any_of(records.begin(), records.end(),
                                        [](const Record& r) { return r.is("uvwxyz") || r.is("uvwxyz2"); });
    check_cw_law(file, records, res, keyed_rows);
    bool crysfml_table = false;  // a table under N_POINTS, CrysFML's (2θ, HG, HL, and an optional shift and factor)
    std::optional<double> polarization;
    std::optional<std::string> probe;
    std::vector<Row> table;
    std::optional<std::size_t> count;
    std::set<std::string> given;
    for (const Record& record : records) {
        const std::size_t i = record.line;
        if (ends(file, record)) break;
        if (!record.known) file.fail("unsupported record " + record.word, i);
        once(file, given, record);
        if (record.is("jobt")) {
            const Job named = job(file, record);
            if (named.tof) file.fail("JOBT names TOF in a constant-wavelength file", i);
            probe = named.probe;
            continue;
        }
        if (record.is("title")) continue;
        if (record.is("irftype")) continue;  // read by irf_law
        if (record.is("geom")) {
            const std::string value = record.words.empty() ? "" : lower(record.words[0]);
            if (value != "deby" && value != "bragg") file.fail("GEOM '" + value + "' is not a supported geometry", i);
            continue;
        }
        if (record.is("wave") || record.is("prof") || record.is("cthm") || record.is("thrg") || record.is("asym")) {
            cw_directive(file, record, wave, polarization, asym);
            continue;
        }
        // The widths may carry their keyword: UVWXYZ or UVWXYZ1, and UVWXYZ2 for the second wavelength (CrysFML).
        const bool keyed = record.is("uvwxyz") || record.is("uvwxyz2");
        if (res != 4 && keyed) {
            const Row& values = numbers(file, record);
            if (values.size() != 6) file.fail("a width row is U V W X Y Z", i);
            std::optional<Row>& slot = record.is("uvwxyz") ? widths : second;
            if (slot) file.fail("a width row is given twice", i);
            slot = crysfml_basis(values, res);
            continue;
        }
        if (record.is("n_points")) {
            cw_n_points(file, record, res, count);
            crysfml_table = true;
            continue;
        }
        if (!record.label.empty()) file.fail("unsupported record " + record.word, i);
        const Row& values = numbers(file, record);
        if (res == 4) {
            cw_table_row(file, record, values, crysfml_table, count, table);
            continue;
        }
        if (values.size() != 6) file.fail("a width row is U V W X Y Z", i);
        // A second bare row is the second wavelength's.
        if (second || (widths && keyed_rows)) file.fail("a width row is given twice", i);
        (widths ? second : widths) = values;
    }
    check_cw_complete(file, res, widths, second, count, table);

    settle_cw_probe(file, wave, probe, polarization);
    write_cw_bank(bank, res, probe, wave, asym, widths, polarization, table);
    return bank;
}

// ---- time of flight, Res=5 and 6 ---------------------------------------------------------------------------------

// Two dialects share the LIST_SIG_GAM_ALF_BET_SHIFT record and differ in its first coordinate: FullProf's look-up
// file lists d in Å (its template heads the column "d-spacing"), CrysFML's IRF_TOF_Type lists TOF in µs. NPROF says
// neither: CrysFML's reader skips it. CrysFML's writer heads its list with N_POINTS, a mark of the µs table. A table
// without that mark is placed by the bank's own declarations: TOFRG is in µs and D2TOF maps d to µs, so knots that
// are d reach the pattern's TOF range through D2TOF, and knots that are µs reach it themselves. Only a d table
// becomes a bank; a table both or neither reading places is refused.
enum class TableAxis { d_spacing, time_of_flight, unstated };

std::optional<TableAxis> tof_heading_axis(std::string_view comment) {
    std::istringstream words{std::string(comment)};
    std::string first, sigma, gamma, alpha, beta, shift;
    if (!(words >> first >> sigma >> gamma >> alpha >> beta >> shift) || sigma != "sigma^2" ||
        gamma != "gamma" || alpha != "alpha" || beta != "beta" || shift != "shift") return std::nullopt;
    std::string suffix;
    if (words >> suffix) {
        std::string pattern, index, extra;
        char hash = '\0';
        if (suffix != "for" || !(words >> pattern >> hash >> index) || pattern != "pattern" || hash != '#' ||
            index.find_first_not_of("0123456789") != std::string::npos ||
            index.find_first_not_of('0') == std::string::npos || words >> extra) return std::nullopt;
    }
    if (first == "d-spacing" || first == "d" || first == "d-spacing(a)") return TableAxis::d_spacing;
    if (first == "tof" || first == "t.o.f." || first == "time" || first == "tof(microsecs)") {
        return TableAxis::time_of_flight;
    }
    return std::nullopt;
}

struct LookupTable {
    TableAxis axis = TableAxis::unstated;
    std::size_t marked_at = 0;  // the line of the record that named the axis
    std::vector<Row> rows;
    bool empty() const { return rows.empty(); }
};

LookupTable lookup_axis(const Source& file, const std::vector<Record>& records, std::size_t from, std::size_t to) {
    LookupTable table;
    for (std::size_t r = from; r < to && !ends(file, records[r]); ++r) {
        if (records[r].is("n_points")) return {TableAxis::time_of_flight, records[r].line, {}};
    }
    return table;
}

// TOF (µs) of a d by D2TOF: Dtt1 [Dtt2 [Zero]], or Dtt1 Dtt2 Dtt_1overD Zero (as the bank reads it below).
double tof_of(const Row& d2tof, double d) {
    const double dtt2 = d2tof.size() > 1 ? d2tof[1] : 0., reciprocal = d2tof.size() == 4 ? d2tof[2] : 0.;
    const double zero = d2tof.size() >= 3 ? d2tof.back() : 0.;
    return zero + d2tof[0] * d + dtt2 * d * d + reciprocal / d;
}

// What a TOF bank's records gave: each is unset until its record is read.
struct TofFields {
    std::optional<Row> d2tof, d2tot, sigma, gamma, alfbe, alfbt;
    std::optional<double> twoth;
};

void write_tof_table(Bank& bank, const LookupTable& table) {
    bank.line("_instrument_profile.kind table");
    bank.line("loop_\n_instrument_profile_table.id\n_instrument_profile_table.d_spacing\n_instrument_profile_table.broad_gauss_variance\n"
              "_instrument_profile_table.broad_lorentz_fwhm\n_instrument_profile_table.rise_alpha\n_instrument_profile_table.decay_beta\n_instrument_profile_table.centre_shift");
    for (std::size_t k = 0; k < table.rows.size(); ++k) {
        std::string row = std::to_string(k + 1);
        for (double value : table.rows[k]) row += " " + number(value);
        bank.line(row);
    }
}

std::optional<TableAxis> tof_table_heading(const Source& file, std::size_t list_line) {
    // The table's axis is declared by N_POINTS (CrysFML's writer, µs) or by a column heading among the comment
    // lines between the list and the bank's record before it, as FullProf's template and edi's writer head it
    // ("! d-spacing Sigma^2 Gamma Alpha Beta Shift", or TOF in the first column).
    std::optional<TableAxis> heading;
    for (std::size_t k = list_line; k-- > 0;) {
        const std::string text = lower(python_strip(file.lines[k]));
        if (text.empty()) continue;
        if (text.front() != '!' && text.front() != '#') break;
        const auto axis = tof_heading_axis(std::string_view(text).substr(1));
        if (!axis) continue;
        if (heading && *heading != *axis) file.fail("the look-up table has two column headings of different axes", k);
        heading = axis;
    }
    return heading;
}

// Settles which axis the table is listed by, and refuses all but d.
void tof_table_axis(const Source& file, const Bank& bank, const std::optional<Row>& d2tof,
                    const std::optional<TableAxis>& heading, std::size_t list_line, LookupTable& table) {
    if (heading && table.axis != TableAxis::unstated && *heading != table.axis) {
        file.fail("the look-up table's column heading and its N_POINTS state different axes", list_line);
    }
    if (heading && table.axis == TableAxis::unstated) table = {*heading, list_line, std::move(table.rows)};
    // Range overlap can infer an unstated axis. Declared d tables hold their end knots outside the table.
    if (table.axis == TableAxis::unstated && bank.range) {
        const double low = (*bank.range)[0], high = (*bank.range)[2];
        const double first = table.rows.front()[0], last = table.rows.back()[0];
        // NOLINTNEXTLINE(bugprone-unchecked-optional-access): tof_bank refused a bank without D2TOF
        const bool as_d = first > 0. && tof_of(*d2tof, first) <= high && tof_of(*d2tof, last) >= low;
        const bool as_tof = first <= high && last >= low;
        if (as_d != as_tof) {
            table.axis = as_d ? TableAxis::d_spacing : TableAxis::time_of_flight;
            table.marked_at = list_line;
        }
    }
    // Every axis is answered: only FullProf's d table is edi's.
    switch (table.axis) {
    case TableAxis::d_spacing:
        break;
    case TableAxis::time_of_flight:
        file.fail("the look-up table's knots are times of flight (µs), CrysFML's table; edi reads FullProf's, by d",
                  table.marked_at);
    case TableAxis::unstated:
        file.fail("the look-up table's first column may be d (FullProf) or time of flight (CrysFML): no column "
                  "heading or N_POINTS declares it, and its bank's TOFRG does not place it",
                  list_line);
    }
}

void write_tof_law(const Source& file, Bank& bank, const TofFields& fields, int res, std::size_t first_line) {
    const auto& [d2tof, d2tot, sigma, gamma, alfbe, alfbt, twoth] = fields;
    bank.line("_experiment_type.sample_form powder");
    bank.line("_experiment_type.beam_mode time-of-flight");
    bank.line("_experiment_type.radiation_probe neutron");
    bank.line("_experiment_type.scattering_type bragg");
    bank.line("_peak_profile.function tof_jorgensen_von_dreele");
    const auto put = [&](const char* tag, const std::optional<Row>& row, std::size_t i) {
        bank.item(tag, row ? (*row)[i] : 0., bool(row));
    };
    put("_instrument_profile.broad_gauss_sigma_2", sigma, 0);
    put("_instrument_profile.broad_gauss_sigma_1", sigma, 1);
    put("_instrument_profile.broad_gauss_sigma_0", sigma, 2);
    put("_instrument_profile.broad_lorentz_gamma_2", gamma, 0);
    put("_instrument_profile.broad_lorentz_gamma_1", gamma, 1);
    put("_instrument_profile.broad_lorentz_gamma_0", gamma, 2);
    // NOLINTNEXTLINE(bugprone-unchecked-optional-access): tof_bank refused a bank without it
    const Row& d = *d2tof;
    // D2TOF: Dtt1 [Dtt2 [Zero]] or Dtt1 Dtt2 Dtt_1overD Zero (FullProf's TOF manual).
    // NOLINTNEXTLINE(bugprone-unchecked-optional-access): tof_bank refused a bank without it
    bank.item("_instrument.setup_twotheta_bank", *twoth);
    bank.item("_instrument.calib_d_to_tof_linear", d[0]);
    if (res == 6) {
        if (d.size() > 1 && d[1] != 0.) file.fail("D2TOF Dtt2 is 0 under the crossover law", first_line);
        bank.line("_instrument.calib_d_to_tof_law crossover");
        bank.item("_instrument.calib_d_to_tof_quadratic", 0., false);
        // A four-field D2TOF states a reciprocal term, which the crossover law does not draw: it is carried so the
        // bank is refused for it (finish_instrument_bank), never read as 0.
        bank.item("_instrument.calib_d_to_tof_reciprocal", d.size() == 4 ? d[2] : 0., d.size() == 4);
        // The zero as for Res=5: never the instrument's, kept for the pcr importer, which adds it to the pcr's.
        bank.item("_instrument.calib_d_to_tof_offset", d.size() >= 3 ? d.back() : 0., false);
        for (const char* tag : {"_instrument_profile.rise_alpha_0", "_instrument_profile.rise_alpha_1", "_instrument_profile.decay_beta_0", "_instrument_profile.decay_beta_1"}) {
            bank.item(tag, 0., false);
        }
        // NOLINTNEXTLINE(bugprone-unchecked-optional-access): tof_bank refused a Res=6 bank without it
        const Row& t = *d2tot;
        bank.line("_instrument.calib_d_to_tof_thermal_offset 0");
        bank.item("_instrument.calib_d_to_tof_thermal_linear", t[0]);
        bank.item("_instrument.calib_d_to_tof_thermal_reciprocal", t[1]);
        bank.item("_instrument.calib_crossover_position", t[2]);
        bank.item("_instrument.calib_crossover_width", t[3]);
        // NOLINTNEXTLINE(bugprone-unchecked-optional-access): tof_bank refused a Res=6 bank without it
        const Row& e = *alfbe;
        // NOLINTNEXTLINE(bugprone-unchecked-optional-access): tof_bank refused a Res=6 bank without it
        const Row& th = *alfbt;
        bank.item("_instrument_profile.rise_time_epithermal_0", e[0]);
        bank.item("_instrument_profile.decay_time_epithermal_0", e[1]);
        bank.item("_instrument_profile.rise_time_epithermal_1", e[2]);
        bank.item("_instrument_profile.decay_time_epithermal_1", e[3]);
        bank.item("_instrument_profile.rise_time_thermal_0", th[0]);
        bank.item("_instrument_profile.decay_time_thermal_0", th[1]);
        bank.item("_instrument_profile.rise_time_thermal_1", th[2]);
        bank.item("_instrument_profile.decay_time_thermal_1", th[3]);
    } else {
        bank.item("_instrument.calib_d_to_tof_quadratic", d.size() > 1 ? d[1] : 0., d.size() > 1);
        bank.item("_instrument.calib_d_to_tof_reciprocal", d.size() == 4 ? d[2] : 0., d.size() == 4);
        // The zero is never an instrument item (FullProf: "the global zero-shift is not accepted as instrumental"); it
        // is kept for the pcr importer, which adds it to the pcr's zero as FullProf does.
        bank.item("_instrument.calib_d_to_tof_offset", d.size() >= 3 ? d.back() : 0., false);
        put("_instrument_profile.rise_alpha_0", alfbe, 0);
        put("_instrument_profile.decay_beta_0", alfbe, 1);
        put("_instrument_profile.rise_alpha_1", alfbe, 2);
        put("_instrument_profile.decay_beta_1", alfbe, 3);
    }
}

void check_tof_complete(const Source& file, const TofFields& fields, const LookupTable& table, int res,
                        std::size_t first_line) {
    const auto& [d2tof, d2tot, sigma, gamma, alfbe, alfbt, twoth] = fields;
    if (!d2tof || !twoth || (res == 6 && (!d2tot || !alfbe || !alfbt))) {
        file.fail("an incomplete TOF bank: it needs D2TOF and TWOTH" + std::string(res == 6 ? ", D2TOT, ALFBE and ALFBT" : ""),
                  first_line);
    }
    if (table.empty() && (!sigma || !gamma || (res == 5 && !alfbe))) {
        file.fail("an incomplete TOF bank: it needs SIGMA, GAMMA and ALFBE, or a LIST_SIG_GAM_ALF_BET_SHIFT table", first_line);
    }
}

void check_tof_table(const Source& file, const LookupTable& table, bool listed, bool interrupted,
                     const std::optional<double>& points, std::size_t list_line, std::size_t first_line) {
    if (listed && table.empty()) file.fail("the look-up table holds no rows", list_line);
    if (interrupted && !points) {
        file.fail("the look-up table is broken by a report (D-spacing) and states no count, so where it ends is not "
                  "stated",
                  list_line);
    }
    if (points && *points != double(table.rows.size())) {
        file.fail("the look-up table holds " + std::to_string(table.rows.size()) + " rows, not its stated " + number(*points),
                  first_line);
    }
}

// One labelled record of numbers: its values, or the refusal of a record no TOF bank reads.
void tof_directive(const Source& file, const Record& record, int res, Bank& bank, TofFields& fields) {
    const std::size_t i = record.line;
    auto& [d2tof, d2tot, sigma, gamma, alfbe, alfbt, twoth] = fields;
    const Row& values = numbers(file, record);
    const std::string& label = record.label;
    if (label == "nprof") {
        const long long want = res == 6 ? 10 : 9;
        const auto nprof = values.empty() ? std::nullopt : integer_word(record.values.spelled[0], Grammar::fortran);
        if (!nprof || (*nprof != want && !(res == 5 && *nprof == 13))) {
            file.fail("NPROF " + (values.empty() ? std::string("?") : record.values.spelled[0]) +
                          " is not read with Res=" + std::to_string(res),
                      i);
        }
    } else if (label == "tofrg" && values.size() == 3) {
        if (!(values[0] < values[2] && values[1] > 0.)) file.fail("TOFRG is not a minimum, a positive step and a maximum", i);
        bank.range = std::array{values[0], values[1], values[2]};
    } else if (label == "d2tof" && values.size() >= 1 && values.size() <= 4) {
        d2tof = values;
    } else if (label == "zd2tof" && values.size() == 3) {
        d2tof = Row{values[1], values[2], 0., values[0]};
    } else if (label == "d2tot" && values.size() == 4 && res == 6) {
        d2tot = values;
    } else if (label == "twoth" && values.size() == 1) {
        twoth = values[0];
    } else if (label == "sigma" && (values.size() == 3 || values.size() == 4)) {
        if (values.size() == 4 && values[3] != 0.) file.fail("a non-zero Sigma-Q is not read", i);
        sigma = values;
    } else if (label == "gamma" && values.size() == 3) {
        gamma = values;
    } else if (label == "alfbe" && (values.size() == 4 || values.size() == 6)) {
        if (values.size() == 6 && (values[4] != 0. || values[5] != 0.)) file.fail("non-zero alph-Q, beta-Q are not read", i);
        alfbe = values;
    } else if (label == "alfbt" && values.size() == 4 && res == 6) {
        alfbt = values;
    } else {
        file.fail("unsupported directive " + record.word, i);
    }
}

Bank tof_bank(const Source& file, const std::vector<Record>& records, std::size_t from, std::size_t to, int res) {
    Bank bank;
    TofFields fields;
    LookupTable table = lookup_axis(file, records, from, to);
    bool listing = false, listed = false, interrupted = false;
    std::optional<double> points;
    const std::size_t first_line = from < records.size() ? records[from].line : 0;
    std::size_t list_line = first_line;
    // A look-up count is stated once: a second one would leave which holds unsaid.
    const auto count = [&](const Record& record, const std::string& what) {
        const std::size_t i = record.line;
        if (points) file.fail("the look-up table states a second count", i);
        if (record.values.spelled.size() != 1 || !record.values.error.empty()) {
            file.fail(what + (record.words.empty() ? std::string() : " '" + record.words[0] + "'") +
                          " is not a whole number",
                      i);
        }
        const auto whole = integer_word(record.values.spelled[0], Grammar::fortran);
        if (!whole) file.fail(what + " '" + record.values.spelled[0] + "' is not a whole number", i);
        points = double(*whole);
    };
    std::set<std::string> given;
    for (std::size_t r = from; r < to; ++r) {
        const Record& record = records[r];
        const std::size_t i = record.line;
        if (ends(file, record)) break;
        once(file, given, record);
        if (record.label.empty()) {
            const Row& values = numbers(file, record);
            if (listing) {
                if (values.size() != 6) file.fail("a look-up row is d, σ², γ, α, β, shift", i);
                if (!table.empty() && values[0] <= table.rows.back()[0]) file.fail("the look-up table is not in d order", i);
                table.rows.push_back(values);
            }
            // Rows outside a LIST are FullProf's own report of the shape parameters (TOF_irf_ShapePar.irf); not read.
            continue;
        }
        // FullProf's own report of the shape parameters at each d (TOF_irf_ShapePar.irf): its rows are not read. A
        // report breaking into a look-up table leaves it short, which only a stated count would tell.
        if (record.is("d-spacing")) {
            interrupted = interrupted || listing;
            listing = false;
            continue;
        }
        listing = false;
        if (record.is("list_sig_gam_alf_bet_shift")) {
            if (listed) file.fail("a second look-up table", i);
            listing = listed = true;
            list_line = i;
            if (record.words.size() > 1) file.fail("LIST_SIG_GAM_ALF_BET_SHIFT takes only its count", i);
            if (!record.words.empty()) count(record, "the look-up count");
            continue;
        }
        // CrysFML's writer heads its table with N_POINTS, its count; the record marks the table's axis (lookup_axis).
        if (record.is("n_points")) {
            if (record.words.size() != 1 || !record.values.error.empty() || record.values.spelled.size() != 1 ||
                !integer_word(record.values.spelled[0], Grammar::fortran)) {
                file.fail("N_POINTS is the look-up table's count alone", i);
            }
            continue;
        }
        // FullProf's generated look-up file states its count on a line of its own, after the rows.
        if (record.is("npoints")) {
            if (record.words.size() != 1) file.fail("NPOINTS is the look-up table's count alone", i);
            count(record, "NPOINTS");
            continue;
        }
        if (record.is("jobt")) {
            const Job named = job(file, record);
            if (!named.tof) file.fail("JOBT of a TOF file names TOF", i);
            continue;
        }
        // TITLE and IRFTYPE are free text to CrysFML's TOF reader, which no TOF law reads; GEOM, which its writer
        // adds, it does not read at all.
        if (record.is("title") || record.is("irftype") || record.is("geom")) continue;
        if (!record.known || text_labels().contains(record.label)) file.fail("unsupported directive " + record.word, i);
        tof_directive(file, record, res, bank, fields);
    }
    check_tof_table(file, table, listed, interrupted, points, list_line, first_line);
    check_tof_complete(file, fields, table, res, first_line);
    write_tof_law(file, bank, fields, res, first_line);
    if (!table.empty()) {
        const std::optional<TableAxis> heading = tof_table_heading(file, list_line);
        tof_table_axis(file, bank, fields.d2tof, heading, list_line, table);
        write_tof_table(bank, table);
    }
    return bank;
}

// A directive is any record edi reads but the title and the D-spacing heading: a keyed width row or IRFTYPE on
// the first line is the file's, never its title.
bool is_directive(const Record& record) {
    return number_labels().contains(record.label) ||
           (text_labels().contains(record.label) && !record.is("title") && !record.is("d-spacing"));
}

// Drops the records that are not the file's: what follows its last END, and its title.
void drop_text_around(std::vector<Record>& records) {
    // Nothing after the last END is the file's (a file of banks may end each with one).
    for (std::size_t r = records.size(); r-- > 0;) {
        if (records[r].is("end")) {
            records.resize(r + 1);
            break;
        }
    }
    // The first line is the file's title unless it is already a directive or a row (FullProf's own files title it).
    if (!records.empty() && records.front().line == 0 &&
        (records.front().label.empty() ? !records.front().values.error.empty() : !is_directive(records.front()))) {
        records.erase(records.begin());
    }
}

// The file's Res note is in its heading, before its first directive or row: a note inside a bank is that bank's
// comment, never the file's.
std::string heading_text(const Source& file, const std::vector<Record>& records) {
    std::string text;
    const std::size_t heading_end = [&] {
        for (const Record& record : records) {
            if (record.line > 0 && (record.label.empty() || is_directive(record))) {
                return record.line;
            }
        }
        return file.lines.size();
    }();
    for (std::size_t i = 0; i < heading_end; ++i) text += file.lines[i] + "\n";
    return text;
}

// The Res the banks are read with, and whether the file is of time of flight. A Res of 0 is one nothing stated.
int settle_res(const Source& file, const std::vector<Record>& records, int res, bool& tof) {
    bool keyword_rows = false;
    for (const Record& record : records) {
        if (record.is("d2tof") || record.is("zd2tof") || record.is("tofrg") || record.is("sigma")) tof = true;
        // Six-value width rows, bare or keyed, are a Res=1 file's; a Res=4 table's rows are not six values.
        if (record.values.error.empty() && record.values.numbers.size() == 6 &&
            (record.label.empty() || record.is("uvwxyz") || record.is("uvwxyz2"))) {
            keyword_rows = true;
        }
    }
    // Without a stated Res, a CW file's law is IRFTYPE's, a keyed or six-value width row's (Res=1), or a table's.
    if (res == 0) {
        const bool n_points = std::any_of(records.begin(), records.end(), [](const Record& r) { return r.is("n_points"); });
        res = tof ? 5 : n_points ? 4 : irf_law(file, records).value_or(keyword_rows ? 1 : 4);
    }
    if (res < 1 || res > 6) throw IoError(file.path + ": Res=" + std::to_string(res) + " is not an instrument resolution file");
    if ((res >= 5) != tof) {
        throw IoError(file.path + ": Res=" + std::to_string(res) + " is a " + (res >= 5 ? "time-of-flight" : "constant-wavelength") +
                      " file, and this one is not");
    }
    return res;
}

// The banks of a time-of-flight file, each read with the Res stated for the file or else with its own.
std::vector<Bank> tof_banks(const Source& file, const std::vector<Record>& records, int res, bool stated) {
    std::vector<Bank> banks;
    // A bank starts at each NPROF (or the file's start).
    std::vector<std::size_t> starts;
    for (std::size_t r = 0; r < records.size(); ++r) {
        if (records[r].is("nprof")) starts.push_back(r);
    }
    if (starts.empty() || starts.front() != 0) starts.insert(starts.begin(), 0);
    std::vector<std::pair<std::size_t, std::size_t>> parts;
    parts.reserve(starts.size());
    for (std::size_t k = 0; k < starts.size(); ++k) {
        parts.emplace_back(starts[k], k + 1 < starts.size() ? starts[k + 1] : records.size());
    }
    const auto crossover = [&](std::size_t from, std::size_t to) {
        for (std::size_t r = from; r < to; ++r) {
            const Record& record = records[r];
            if (record.is("d2tot") ||
                (record.is("nprof") && !record.values.spelled.empty() && record.values.spelled[0] == "10")) {
                return true;
            }
        }
        return false;
    };
    for (const auto& [from, to] : parts) {
        const int own = stated ? res : (crossover(from, to) ? 6 : 5);
        banks.push_back(compose_bank(parts.size(), [&, first = from, last = to, own] {
            return tof_bank(file, records, first, last, own);
        }));
    }
    return banks;
}

}  // namespace

InstrumentFile read_irf(const std::string& path, int res) {
    Source file(path);
    file.grammar = Grammar::fortran;  // FullProf's integer fields; every record's numbers are read by records_of
    std::vector<Record> records = records_of(file);
    drop_text_around(records);
    const std::string text = heading_text(file, records);
    if (res == 0) res = res_note(text, path);
    // A Res the caller or the file's note states holds for every bank; otherwise each TOF bank's own lines say
    // whether it is Res=6, so one bank never decides how its siblings are read.
    const bool stated = res != 0;
    bool tof = false;
    res = settle_res(file, records, res, tof);
    std::vector<Bank> banks;
    if (!tof) {
        banks.push_back(cw_bank(file, records, res));
    } else {
        banks = tof_banks(file, records, res, stated);
    }
    for (std::size_t k = 0; k < banks.size(); ++k) {
        if (banks.size() > 1) banks[k].name = std::to_string(k + 1);
    }
    return instrument_file(path, "fullprof-irf", banks);
}

namespace {
std::string row(std::initializer_list<double> values) {
    std::string out;
    for (double value : values) out += "  " + number(value);
    return out;
}
}  // namespace

namespace {
// The sample's displacement and transparency, like the zero, belong to the sample in FullProf (its .pcr), so
// they are not written: each sample is fitted for its own (edi ADR-0129, the Offset role). A resolution term
// the file cannot hold is refused, naming it, rather than written without it.
void refuse_irf_table_losses(const ExperimentBase& experiment, const std::string& type) {
    const PeakBase& peak = experiment.peak;
    const InstrumentBase& instrument = experiment.instrument;
    if (type == "cwl_tch_pseudo_voigt_fcj" &&
        (held(peak.asym_fcj_1) != 0. || held(peak.asym_fcj_2) != 0.)) {
        throw IoError("FullProf's Res=4 table holds no FCJ asymmetry; this experiment has S/L, D/L");
    }
    if (held(instrument.setup_polarization_coefficient) != 0.) {
        throw IoError("FullProf's Res=4 table holds no monochromator polarization; this experiment has one");
    }
    if (held(instrument.setup_wavelength_2_to_1_ratio) > 0.) {
        throw IoError("FullProf's Res=4 table holds no second wavelength; this experiment has a doublet");
    }
}

void write_irf_wave(std::ostringstream& out, const ExperimentBase& experiment, bool standalone, bool owns_wavelength) {
    const InstrumentBase& instrument = experiment.instrument;
    if (!owns_wavelength || !instrument.setup_wavelength ||
        (standalone && instrument.setup_wavelength->placeholder)) return;
    const double first = held(instrument.setup_wavelength);
    const double second = held(instrument.setup_wavelength_2);
    const double ratio = held(instrument.setup_wavelength_2_to_1_ratio);
    if (const char* problem = detail::fullprof_wavelength_export_problem(first, second, ratio)) {
        throw IoError(std::string("FullProf WAVE: ") + problem);
    }
    const bool doublet = detail::fullprof_doublet(first, second, ratio);
    if (doublet && experiment.experiment_type.effective_radiation_probe() == RadiationProbeEnum::NEUTRON) {
        throw IoError("FullProf WAVE: a neutron pattern has one wavelength");
    }
    out << "!     lambda1    lambda2    Ratio\nWAVE"
        << row({first, doublet ? second : first, doublet ? ratio : 0.}) << "\n";
}

void write_irf_cw_table(std::ostringstream& out, const ExperimentBase& experiment) {
    if (experiment.peak_table.size() > 60) throw IoError("FullProf's Res=4 table holds at most 60 points");
    out << "! 2theta(deg)  HG(deg)  HL(deg)\n" << experiment.peak_table.size() << "\n";
    for (const auto& knot : experiment.peak_table) {
        if (knot->centre_shift.get() != 0.) throw IoError("FullProf's Res=4 table has no peak shift column");
        out << row({knot->two_theta.get(), knot->broad_gauss_fwhm.get(), knot->broad_lorentz_fwhm.get()}) << "\n";
    }
}

// CTHM, PROF, ASYM and the width row.
void write_irf_cw_law(std::ostringstream& out, const ExperimentBase& experiment, const std::string& type) {
    const PeakBase& peak = experiment.peak;
    const InstrumentBase& instrument = experiment.instrument;
    if (held(instrument.setup_polarization_coefficient) != 0.) {
        if (held(instrument.setup_polarization_coefficient) != 0.5) {
            throw IoError("FullProf's CTHM is a monochromator with K = 0.5; this experiment's K is " +
                          number(held(instrument.setup_polarization_coefficient)));
        }
        const double c = std::cos(held(instrument.setup_monochromator_twotheta) * std::numbers::pi / 180.);
        out << "!    CTHM\nCTHM" << row({c * c}) << "\n";
    }
    out << "!    NPROF    Shape1    Shape2   Shape3\nPROF    7  0.0  0.0  0.0\n";
    if (type == "cwl_tch_pseudo_voigt_fcj") {
        // FullProf reads one nonzero aperture as two equal halves, a different profile: refused here, where
        // the apertures are written, for a standalone and a paired export alike.
        if ((held(peak.asym_fcj_1) == 0.) != (held(peak.asym_fcj_2) == 0.)) {
            throw IoError("FullProf interprets a single nonzero FCJ aperture as an equal-aperture model; this "
                          "experiment has S/L " + number(held(peak.asym_fcj_1)) + ", D/L " +
                          number(held(peak.asym_fcj_2)));
        }
        out << "!       S_L      D_L\nASYM" << row({held(peak.asym_fcj_1), held(peak.asym_fcj_2)}) << "\n";
    }
    out << "!   Uins     Vins      Wins      Xins      Yins      Zins\n"
        << row({held(peak.broad_gauss_u), held(peak.broad_gauss_v), held(peak.broad_gauss_w),
                held(peak.broad_lorentz_x), held(peak.broad_lorentz_y), held(peak.broad_lorentz_z)})
        << "\n";
}

// A constant-wavelength file, Res=1 to 4.
void write_irf_cw(std::ostringstream& out, const ExperimentBase& experiment, bool standalone, bool owns_wavelength) {
    const PeakBase& peak = experiment.peak;
    const bool table = peak.resolution_kind == "table";
    const std::string type = effective_peak_type(experiment);
    if (type != "cwl_tch_pseudo_voigt" && type != "cwl_tch_pseudo_voigt_fcj") {
        throw IoError("a FullProf .irf holds a TCH pseudo-Voigt (PROF 7) resolution; this experiment's is " + type);
    }
    const bool g2 = peak.gauss_law == "two_theta", l2 = peak.lorentz_law == "two_theta";
    if (!table && g2 && !l2) throw IoError("FullProf has no Res for a 2θ Gaussian law with a tan Lorentzian law");
    const int res = table ? 4 : (g2 ? 3 : (l2 ? 2 : 1));
    if (standalone && table) refuse_irf_table_losses(experiment, type);
    out << "! Instrument resolution written by EasyDiffraction\n";
    out << "! To be used with IRESO=" << res << " in FullProf\n";
    if (table) {
        write_irf_cw_table(out, experiment);
        // FullProf's Res=4 reader expects the counted rows first.
        write_irf_wave(out, experiment, standalone, owns_wavelength);
    } else {
        write_irf_wave(out, experiment, standalone, owns_wavelength);
        write_irf_cw_law(out, experiment, type);
    }
    if (standalone && experiment.experiment_type.radiation_probe) {
        out << "JOBT " << token(experiment.experiment_type.effective_radiation_probe()) << "\n";
    }
}

void refuse_irf_tof_losses(const ExperimentBase& experiment, const std::string& type, bool standalone, bool crossover) {
    const InstrumentBase& instrument = experiment.instrument;
    // NPROF 9 and 10 are FullProf's back-to-back exponentials convolved with a pseudo-Voigt: edi's
    // Jorgensen-Von Dreele. A Gaussian Jorgensen profile would read back as that family, a symmetric pseudo-Voigt
    // is not one.
    if (type != "tof_jorgensen_von_dreele" && (standalone || type != "tof_jorgensen")) {
        throw IoError("a FullProf TOF .irf holds a Jorgensen-Von Dreele profile (NPROF 9 or 10); this experiment's is " +
                      type);
    }
    if (crossover && (held(instrument.calib_d_to_tof_quadratic) != 0. || held(instrument.calib_d_to_tof_reciprocal) != 0.)) {
        throw IoError("FullProf's crossover D2TOF holds the epithermal Dtt1 only; this experiment has a quadratic or "
                      "reciprocal epithermal term");
    }
    if (standalone && crossover && held(instrument.calib_d_to_tof_thermal_offset) != 0.) {
        throw IoError("a standalone FullProf Res=6 .irf cannot represent _instrument.calib_d_to_tof_thermal_offset");
    }
}

void write_irf_d2tof(std::ostringstream& out, const InstrumentBase& instrument, bool crossover) {
    if (crossover) {
        out << "!       Dtt1     Dtt2\nD2TOF" << row({held(instrument.calib_d_to_tof_linear), 0.}) << "\n";
        out << "!      Dtt1t     Dtt2t    x-cross    Width\nD2TOT"
            << row({held(instrument.calib_d_to_tof_thermal_linear), held(instrument.calib_d_to_tof_thermal_reciprocal),
                    held(instrument.calib_crossover_position), held(instrument.calib_crossover_width)})
            << "\n";
    } else {
        out << "!       Dtt1     Dtt2     Dtt_1overD     Zero\nD2TOF"
            << row({held(instrument.calib_d_to_tof_linear), held(instrument.calib_d_to_tof_quadratic),
                    held(instrument.calib_d_to_tof_reciprocal), 0.})
            << "\n";
    }
}

void write_irf_tof_table(std::ostringstream& out, const ExperimentBase& experiment, const std::string& type) {
    out << "!       d-spacing       Sigma^2         Gamma            Alpha           Beta            Shift\n";
    // The count after the keyword, where FullProf's template and CrysFML's reader take it.
    out << "LIST_SIG_GAM_ALF_BET_SHIFT " << experiment.peak_table.size() << "\n";
    for (const auto& knot : experiment.peak_table) {
        // NPROF 9 uses the Lorentzian column. The Gaussian Jorgensen profile does not.
        const double gamma = type == "tof_jorgensen" ? 0. : knot->broad_lorentz_fwhm.get();
        out << row({knot->d_spacing.get(), knot->broad_gauss_variance.get(), gamma,
                    knot->rise_alpha.get(), knot->decay_beta.get(), knot->centre_shift.get()})
            << "\n";
    }
}

// SIGMA, GAMMA, ALFBE and, for the crossover, ALFBT.
void write_irf_tof_law(std::ostringstream& out, const PeakBase& peak, bool crossover) {
    out << "!      Sigma-2     Sigma-1     Sigma-0\nSIGMA"
        << row({held(peak.broad_gauss_sigma_2), held(peak.broad_gauss_sigma_1), held(peak.broad_gauss_sigma_0)})
        << "\n";
    out << "!      Gamma-2     Gamma-1     Gamma-0\nGAMMA"
        << row({held(peak.broad_lorentz_gamma_2), held(peak.broad_lorentz_gamma_1),
                held(peak.broad_lorentz_gamma_0)})
        << "\n";
    if (crossover) {
        out << "!      alph0     beta0     alph1     beta1\nALFBE"
            << row({held(peak.rise_time_epithermal_0), held(peak.decay_time_epithermal_0), held(peak.rise_time_epithermal_1),
                    held(peak.decay_time_epithermal_1)})
            << "\n";
        out << "!      alph0t    beta0t    alph1t    beta1t\nALFBT"
            << row({held(peak.rise_time_thermal_0), held(peak.decay_time_thermal_0), held(peak.rise_time_thermal_1),
                    held(peak.decay_time_thermal_1)})
            << "\n";
    } else {
        out << "!      alph0     beta0     alph1     beta1\nALFBE"
            << row({held(peak.rise_alpha_0), held(peak.decay_beta_0), held(peak.rise_alpha_1),
                    held(peak.decay_beta_1)})
            << "\n";
    }
}

// A time-of-flight file, Res=5 or 6.
void write_irf_tof(std::ostringstream& out, const ExperimentBase& experiment, bool standalone) {
    const PeakBase& peak = experiment.peak;
    const InstrumentBase& instrument = experiment.instrument;
    const bool table = peak.resolution_kind == "table";
    if (experiment.experiment_type.effective_radiation_probe() == RadiationProbeEnum::XRAY) {
        throw IoError("a FullProf TOF .irf requires a neutron instrument");
    }
    const bool crossover = instrument.calib_d_to_tof_law == "crossover";
    const std::string type = effective_peak_type(experiment);
    refuse_irf_tof_losses(experiment, type, standalone, crossover);
    out << "  Instrumental resolution parameters for TOF written by EasyDiffraction\n";
    out << "! To be used with NPROF=" << (crossover ? 10 : 9) << " in FullProf (Res=" << (crossover ? 6 : 5) << ")\n";
    out << "NPROF   " << (crossover ? 10 : 9) << "\n";
    write_irf_d2tof(out, instrument, crossover);
    out << "!      TOF-2Theta of the bank\nTWOTH" << row({held(instrument.setup_twotheta_bank)}) << "\n";
    if (table) {
        write_irf_tof_table(out, experiment, type);
    } else {
        write_irf_tof_law(out, peak, crossover);
    }
    out << "END\n";
}

void write_irf_file(const ExperimentBase& experiment, const std::string& path, bool standalone, bool owns_wavelength) {
    check_instrument_readable(experiment, path);
    std::ostringstream out;
    out.imbue(std::locale::classic());
    if (experiment.effective_beam_mode() == BeamModeEnum::CONSTANT_WAVELENGTH) {
        write_irf_cw(out, experiment, standalone, owns_wavelength);
    } else {
        write_irf_tof(out, experiment, standalone);
    }
    write_text(path, out.str());
}
}  // namespace

void write_irf(const ExperimentBase& experiment, const std::string& path) { write_irf_file(experiment, path, true, true); }

void write_irf_beside_pcr(const ExperimentBase& experiment, const std::string& path, bool owns_wavelength) {
    write_irf_file(experiment, path, false, owns_wavelength);
}

}  // namespace edi
