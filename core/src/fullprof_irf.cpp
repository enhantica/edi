// SPDX-License-Identifier: BSD-3-Clause
// FullProf's `.irf` (ADR-0129). Each bank is written as `.edi` text and read by edi's own reader, so a bank meets every
// rule a project's experiment does. The file part keeps its own laws or table: nothing is added to anything.
#include "edi/fullprof_irf.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <numbers>
#include <optional>
#include <regex>
#include <set>
#include <sstream>
#include <stdexcept>
#include <vector>

#include "edi/io.hpp"
#include "instrument_text.hpp"

namespace edi {
namespace {

using namespace instrument_text;

int res_note(const std::string& text) {
    static const std::regex note(R"((?:ireso|res)\s*=?\s*([1-6])\b)", std::regex::icase);
    std::smatch found;
    return std::regex_search(text, found, note) ? std::stoi(found[1]) : 0;
}

// JOBT is free text in FullProf ("XRAY", "NEUT", "CW Neutrons", "TOF Neutrons"): the words name the probe and the
// beam mode, in any order. A word that names neither is a comment.
struct Job {
    std::optional<std::string> probe;
    bool tof = false;
};

Job job(const Source& file, const std::vector<std::string>& fields, std::size_t line) {
    Job job;
    bool cw = false;
    for (std::size_t k = 1; k < fields.size(); ++k) {
        const std::string word = lower(fields[k]);
        std::optional<std::string> probe;
        if (word.starts_with("neut")) probe = "neutron";
        if (word.starts_with("xray") || word.starts_with("x-ray")) probe = "xray";
        if (probe && job.probe && probe != job.probe) file.fail("JOBT names both X-rays and neutrons", line);
        if (probe) job.probe = probe;
        job.tof = job.tof || word == "tof";
        cw = cw || word == "cw";
    }
    if (job.tof && cw) file.fail("JOBT names both CW and TOF", line);
    if (job.tof && job.probe == "xray") file.fail("JOBT names TOF X-rays", line);
    return job;
}

// ---- constant wavelength, Res=1 to 4 ----------------------------------------------------------------------------

Bank cw_bank(const Source& file, int res) {
    Bank bank;
    std::optional<Row> widths, wave, asym;
    std::optional<double> polarization;
    std::optional<std::string> probe;
    std::vector<Row> table;
    std::optional<std::size_t> count;
    for (std::size_t i = 0; i < file.lines.size(); ++i) {
        const auto fields = words(file.lines[i]);
        if (fields.empty()) continue;
        const std::string label = lower(fields[0]);
        if (label == "end") break;
        if (label == "jobt" || label == "geom") {
            const std::string value = fields.size() > 1 ? lower(fields[1]) : "";
            if (label == "jobt") {
                const Job named = job(file, fields, i);
                if (named.tof) file.fail("JOBT names TOF in a constant-wavelength file", i);
                probe = named.probe;
            } else if (value != "deby" && value != "bragg") {
                file.fail("GEOM '" + value + "' is not a supported geometry", i);
            }
            continue;
        }
        if (label == "wave" || label == "prof" || label == "cthm" || label == "thrg" || label == "asym") {
            const Row values = file.numbers(fields, 1, i);
            if (label == "wave" && values.size() == 3) {
                wave = values;
            } else if (label == "wave" && values.size() == 1) {
                // One wavelength (CrysFML's IRF reader takes it so).
                wave = Row{values[0], values[0], 0.};
            } else if (label == "prof" && !values.empty()) {
                if (integer_word(fields[1], Grammar::fortran) != 7) file.fail("PROF " + fields[1] + ": only PROF 7 (TCH pseudo-Voigt) is read", i);
            } else if (label == "cthm" && values.size() == 1 && values[0] >= 0. && values[0] <= 1.) {
                polarization = values[0];
            } else if (label == "asym" && values.size() == 2) {
                asym = values;
            } else if (label != "thrg" || values.size() != 3) {
                file.fail("unsupported directive " + fields[0], i);
            }
            continue;
        }
        // The widths may carry their keyword: UVWXYZ or UVWXYZ1, and UVWXYZ2 for the second wavelength (CrysFML).
        if (res != 4 && (label == "uvwxyz" || label == "uvwxyz1" || label == "uvwxyz2")) {
            const Row values = file.numbers(fields, 1, i);
            if (values.size() != 6) file.fail("a width row is U V W X Y Z", i);
            if (widths && values != *widths) file.fail("a second wavelength with its own width law is not read", i);
            widths = values;
            continue;
        }
        if (!numeric(fields, file.grammar)) file.fail("unsupported record " + fields[0], i);
        const Row values = file.numbers(fields, 0, i);
        if (res == 4) {
            if (!count) {
                if (values.size() != 1 || !integer_word(fields[0], Grammar::fortran) || values[0] < 1.) {
                    file.fail("a Res=4 table starts with its number of points", i);
                }
                // The bound before the conversion, so a count no size_t holds is refused, not converted.
                if (values[0] > 60.) file.fail("a Res=4 table holds at most 60 points", i);
                count = static_cast<std::size_t>(values[0]);
                continue;
            }
            // FullProf reads the counted table in free format, three values a point (fp2k 8.50: a fourth column
            // is read as the next point's 2θ), so a row is exactly 2θ, Gaussian FWHM, Lorentzian FWHM.
            if (values.size() != 3) file.fail("a Res=4 row is 2θ, Gaussian FWHM and Lorentzian FWHM", i);
            if (!table.empty() && values[0] <= table.back()[0]) file.fail("the Res=4 table is not in 2θ order", i);
            table.push_back(values);
            continue;
        }
        if (values.size() != 6) file.fail("a width row is U V W X Y Z", i);
        // A second row is the second wavelength's: read only when it is the same law.
        if (widths && values != *widths) file.fail("a second wavelength with its own width law is not read", i);
        widths = values;
    }
    if (res == 4 && (!count || table.size() != *count)) {
        file.fail("the Res=4 table holds " + std::to_string(table.size()) + " rows, not its stated " +
                      std::to_string(count.value_or(0)),
                  file.lines.empty() ? 0 : file.lines.size() - 1);
    }
    if (res != 4 && !widths) file.fail("no U V W X Y Z row", file.lines.empty() ? 0 : file.lines.size() - 1);

    const bool doublet = wave && (*wave)[2] != 0. && (*wave)[0] != (*wave)[1];
    if (probe == "neutron") {
        if (doublet) file.fail("a neutron file has one wavelength", file.lines.size() - 1);
        // FullProf applies CTHM to X-rays only; a neutron file may carry it as 0 (Studsvik.irf in CrysFML's examples).
        polarization.reset();
    }
    if (doublet || polarization) probe = "xray";
    const bool fcj = asym && ((*asym)[0] != 0. || (*asym)[1] != 0.);
    bank.line("_experiment_type.sample_form powder");
    bank.line("_experiment_type.beam_mode 'constant wavelength'");
    if (probe) bank.line("_experiment_type.radiation_probe " + *probe);
    bank.line("_experiment_type.scattering_type bragg");
    bank.line(std::string("_peak.type ") + (fcj ? "cwl-tch-pseudo-voigt-fcj" : "cwl-tch-pseudo-voigt"));
    // FullProf's 2θ polynomials are in 2θ in degrees, as edi's are (FullProf manual, Res; fp2k 8.50 computes them so).
    const bool gauss_2theta = res == 3, lorentz_2theta = res == 2 || res == 3;
    if (res != 4) {
        bank.line(std::string("_peak.gauss_law ") + (gauss_2theta ? "two_theta" : "tan"));
        bank.line(std::string("_peak.lorentz_law ") + (lorentz_2theta ? "two_theta" : "tan"));
        const Row& w = *widths;
        bank.item("_peak.broad_gauss_u", w[0]);
        bank.item("_peak.broad_gauss_v", w[1]);
        bank.item("_peak.broad_gauss_w", w[2]);
        bank.item("_peak.broad_lorentz_x", w[3]);
        bank.item("_peak.broad_lorentz_y", w[4]);
        bank.item("_peak.broad_lorentz_z", w[5]);
    } else {
        for (const char* tag : {"_peak.broad_gauss_u", "_peak.broad_gauss_v", "_peak.broad_gauss_w",
                                "_peak.broad_lorentz_x", "_peak.broad_lorentz_y"}) {
            bank.item(tag, 0., false);
        }
        bank.line("_peak.resolution_kind table");
    }
    if (fcj) {
        // One zero aperture: FullProf takes the other as the sum of two equal apertures.
        double s = (*asym)[0], d = (*asym)[1];
        if ((s == 0.) != (d == 0.)) s = d = (s + d) / 2.;
        bank.item("_peak.asym_fcj_1", s);
        bank.item("_peak.asym_fcj_2", d);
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
    }
    if (res == 4) {
        bank.line("loop_\n_peak_table.id\n_peak_table.two_theta\n_peak_table.broad_gauss_fwhm\n_peak_table.broad_lorentz_fwhm");
        for (std::size_t k = 0; k < table.size(); ++k) {
            const Row& r = table[k];
            bank.line(std::to_string(k + 1) + " " + number(r[0]) + " " + number(r[1]) + " " + number(r[2]));
        }
    }
    return bank;
}

// ---- time of flight, Res=5 and 6 ---------------------------------------------------------------------------------

Bank tof_bank(const Source& file, std::size_t from, std::size_t to, int res) {
    Bank bank;
    std::optional<Row> d2tof, d2tot, sigma, gamma, alfbe, alfbt;
    std::optional<double> twoth;
    std::vector<Row> table;
    bool listing = false, listed = false, interrupted = false;
    std::optional<double> points;
    std::size_t list_line = from;
    // A look-up count is stated once: a second one would leave which holds unsaid.
    const auto count = [&](const std::string& text, std::size_t i, const std::string& what) {
        if (points) file.fail("the look-up table states a second count", i);
        const auto whole = integer_word(text, Grammar::fortran);
        if (!whole) file.fail(what + " '" + text + "' is not a whole number", i);
        points = double(*whole);
    };
    for (std::size_t i = from; i < to; ++i) {
        const auto fields = words(file.lines[i]);
        if (fields.empty()) continue;
        const std::string label = lower(fields[0]);
        if (label == "end") break;
        if (numeric(fields, file.grammar)) {
            const Row values = file.numbers(fields, 0, i);
            if (listing) {
                if (values.size() != 6) file.fail("a look-up row is d, σ², γ, α, β, shift", i);
                if (!table.empty() && values[0] <= table.back()[0]) file.fail("the look-up table is not in d order", i);
                table.push_back(values);
            }
            // Rows outside a LIST are FullProf's own report of the shape parameters (TOF_irf_ShapePar.irf); not read.
            continue;
        }
        // FullProf's own report of the shape parameters at each d (TOF_irf_ShapePar.irf): its rows are not read. A
        // report breaking into a look-up table leaves it short, which only a stated count would tell.
        if (label == "d-spacing") {
            interrupted = interrupted || listing;
            listing = false;
            continue;
        }
        listing = false;
        if (label == "list_sig_gam_alf_bet_shift") {
            if (listed) file.fail("a second look-up table", i);
            listing = listed = true;
            list_line = i;
            if (fields.size() > 2) file.fail("LIST_SIG_GAM_ALF_BET_SHIFT takes only its count", i);
            if (fields.size() > 1) count(fields[1], i, "the look-up count");
            continue;
        }
        // FullProf's generated look-up file states its count on a line of its own, after the rows.
        if (label == "npoints") {
            if (fields.size() != 2) file.fail("NPOINTS is the look-up table's count alone", i);
            count(fields[1], i, "NPOINTS");
            continue;
        }
        if (label == "jobt") {
            const Job named = job(file, fields, i);
            if (!named.tof) file.fail("JOBT of a TOF file names TOF", i);
            continue;
        }
        const Row values = file.numbers(fields, 1, i);
        if (label == "nprof") {
            const long long want = res == 6 ? 10 : 9;
            const auto nprof = values.empty() ? std::nullopt : integer_word(fields[1], Grammar::fortran);
            if (!nprof || (*nprof != want && !(res == 5 && *nprof == 13))) {
                file.fail("NPROF " + (values.empty() ? std::string("?") : number(values[0])) + " is not read with Res=" +
                              std::to_string(res),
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
            file.fail("unsupported directive " + fields[0], i);
        }
    }
    if (listed && table.empty()) file.fail("the look-up table holds no rows", list_line);
    if (interrupted && !points) {
        file.fail("the look-up table is broken by a report (D-spacing) and states no count, so where it ends is not "
                  "stated",
                  list_line);
    }
    if (points && *points != double(table.size())) {
        file.fail("the look-up table holds " + std::to_string(table.size()) + " rows, not its stated " + number(*points),
                  from);
    }
    if (!d2tof || !twoth || (res == 6 && (!d2tot || !alfbe || !alfbt))) {
        file.fail("an incomplete TOF bank: it needs D2TOF and TWOTH" + std::string(res == 6 ? ", D2TOT, ALFBE and ALFBT" : ""),
                  from);
    }
    if (table.empty() && (!sigma || !gamma || (res == 5 && !alfbe))) {
        file.fail("an incomplete TOF bank: it needs SIGMA, GAMMA and ALFBE, or a LIST_SIG_GAM_ALF_BET_SHIFT table", from);
    }
    bank.line("_experiment_type.sample_form powder");
    bank.line("_experiment_type.beam_mode time-of-flight");
    bank.line("_experiment_type.radiation_probe neutron");
    bank.line("_experiment_type.scattering_type bragg");
    bank.line("_peak.type tof-jorgensen-von-dreele");
    const auto put = [&](const char* tag, const std::optional<Row>& row, std::size_t i) {
        bank.item(tag, row ? (*row)[i] : 0., bool(row));
    };
    put("_peak.broad_gauss_sigma_2", sigma, 0);
    put("_peak.broad_gauss_sigma_1", sigma, 1);
    put("_peak.broad_gauss_sigma_0", sigma, 2);
    put("_peak.broad_lorentz_gamma_2", gamma, 0);
    put("_peak.broad_lorentz_gamma_1", gamma, 1);
    put("_peak.broad_lorentz_gamma_0", gamma, 2);
    for (const char* tag : {"_peak.broad_gauss_size", "_peak.broad_gauss_strain", "_peak.broad_lorentz_size",
                            "_peak.broad_lorentz_strain"}) {
        bank.item(tag, 0., false);
    }
    const Row& d = *d2tof;
    // D2TOF: Dtt1 [Dtt2 [Zero]] or Dtt1 Dtt2 Dtt_1overD Zero (FullProf's TOF manual).
    bank.item("_instrument.setup_twotheta_bank", *twoth);
    bank.item("_instrument.calib_d_to_tof_linear", d[0]);
    if (res == 6) {
        if (d.size() > 1 && d[1] != 0.) file.fail("D2TOF Dtt2 is 0 under the crossover law", from);
        bank.line("_instrument.calib_d_to_tof_law crossover");
        bank.item("_instrument.calib_d_to_tof_quadratic", 0., false);
        // A four-field D2TOF states a reciprocal term, which the crossover law does not draw: it is carried so the
        // bank is refused for it (finish_instrument_bank), never read as 0.
        bank.item("_instrument.calib_d_to_tof_reciprocal", d.size() == 4 ? d[2] : 0., d.size() == 4);
        // The zero as for Res=5: never the instrument's, kept for the pcr importer, which adds it to the pcr's.
        bank.item("_instrument.calib_d_to_tof_offset", d.size() >= 3 ? d.back() : 0., false);
        for (const char* tag : {"_peak.rise_alpha_0", "_peak.rise_alpha_1", "_peak.decay_beta_0", "_peak.decay_beta_1"}) {
            bank.item(tag, 0., false);
        }
        const Row& t = *d2tot;
        bank.line("_instrument.calib_d_to_tof_thermal_offset 0");
        bank.item("_instrument.calib_d_to_tof_thermal_linear", t[0]);
        bank.item("_instrument.calib_d_to_tof_thermal_reciprocal", t[1]);
        bank.item("_instrument.calib_crossover_position", t[2]);
        bank.item("_instrument.calib_crossover_width", t[3]);
        const Row& e = *alfbe;
        const Row& th = *alfbt;
        bank.item("_peak.rise_epithermal_0", e[0]);
        bank.item("_peak.decay_epithermal_0", e[1]);
        bank.item("_peak.rise_epithermal_1", e[2]);
        bank.item("_peak.decay_epithermal_1", e[3]);
        bank.item("_peak.rise_thermal_0", th[0]);
        bank.item("_peak.decay_thermal_0", th[1]);
        bank.item("_peak.rise_thermal_1", th[2]);
        bank.item("_peak.decay_thermal_1", th[3]);
    } else {
        bank.item("_instrument.calib_d_to_tof_quadratic", d.size() > 1 ? d[1] : 0., d.size() > 1);
        bank.item("_instrument.calib_d_to_tof_reciprocal", d.size() == 4 ? d[2] : 0., d.size() == 4);
        // The zero is never an instrument item (FullProf: "the global zero-shift is not accepted as instrumental"); it
        // is kept for the pcr importer, which adds it to the pcr's zero as FullProf does, and never locked.
        bank.item("_instrument.calib_d_to_tof_offset", d.size() >= 3 ? d.back() : 0., false);
        put("_peak.rise_alpha_0", alfbe, 0);
        put("_peak.decay_beta_0", alfbe, 1);
        put("_peak.rise_alpha_1", alfbe, 2);
        put("_peak.decay_beta_1", alfbe, 3);
    }
    if (!table.empty()) {
        bank.line("_peak.resolution_kind table");
        bank.line("loop_\n_peak_table.id\n_peak_table.d_spacing\n_peak_table.broad_gauss_variance\n"
                  "_peak_table.broad_lorentz_fwhm\n_peak_table.rise_alpha\n_peak_table.decay_beta\n_peak_table.centre_shift");
        for (std::size_t k = 0; k < table.size(); ++k) {
            std::string row = std::to_string(k + 1);
            for (double value : table[k]) row += " " + number(value);
            bank.line(row);
        }
    }
    return bank;
}

}  // namespace

InstrumentFile read_irf(const std::string& path, int res) {
    Source file(path);
    file.grammar = Grammar::fortran;  // FullProf reads its fields as Fortran list-directed numbers
    // Nothing after the last END is the file's (a file of banks may end each with one).
    for (std::size_t i = file.lines.size(); i-- > 0;) {
        const auto fields = words(file.lines[i]);
        if (!fields.empty() && lower(fields[0]) == "end") {
            file.lines.resize(i + 1);
            break;
        }
    }
    // The file's Res note is in its heading, before its first directive or row: a note inside a bank is that bank's
    // comment, never the file's.
    std::string text;
    {
        static const std::set<std::string> heading_ends{"jobt", "geom", "wave", "prof", "cthm", "thrg", "asym", "nprof",
                                                        "tofrg", "d2tof", "zd2tof", "d2tot", "twoth", "sigma", "gamma",
                                                        "alfbe", "alfbt", "list_sig_gam_alf_bet_shift", "end",
                                                        "uvwxyz", "uvwxyz1", "uvwxyz2"};
        for (std::size_t i = 0; i < file.lines.size(); ++i) {
            const auto fields = words(file.lines[i]);
            if (i > 0 && !fields.empty() && (numeric(fields, file.grammar) || heading_ends.contains(lower(fields[0])))) break;
            text += file.lines[i] + "\n";
        }
    }
    // The first line is the file's title unless it is already a directive or a row (FullProf's own files title it).
    if (!file.lines.empty()) {
        static const std::set<std::string> directives{"jobt", "geom", "wave", "prof", "cthm", "thrg", "asym", "nprof",
                                                      "tofrg", "d2tof", "zd2tof", "d2tot", "twoth", "sigma", "gamma",
                                                      "alfbe", "alfbt", "list_sig_gam_alf_bet_shift", "end"};
        const auto fields = words(file.lines.front());
        if (!fields.empty() && !numeric(fields, file.grammar) && !directives.contains(lower(fields[0]))) file.lines.front().clear();
    }
    if (res == 0) res = res_note(text);
    // A Res the caller or the file's note states holds for every bank; otherwise each TOF bank's own lines say
    // whether it is Res=6, so one bank never decides how its siblings are read.
    const bool stated = res != 0;
    bool tof = false, keyword_rows = false;
    for (const auto& line : file.lines) {
        const auto fields = words(line);
        if (fields.empty()) continue;
        const std::string label = lower(fields[0]);
        if (label == "d2tof" || label == "zd2tof" || label == "tofrg" || label == "sigma") tof = true;
        if (numeric(fields, file.grammar) && fields.size() == 6) keyword_rows = true;
    }
    if (res == 0) res = tof ? 5 : (keyword_rows ? 1 : 4);
    if (res < 1 || res > 6) throw IoError(path + ": Res=" + std::to_string(res) + " is not an instrument resolution file");
    if ((res >= 5) != tof) {
        throw IoError(path + ": Res=" + std::to_string(res) + " is a " + (res >= 5 ? "time-of-flight" : "constant-wavelength") +
                      " file, and this one is not");
    }
    std::vector<Bank> banks;
    if (!tof) {
        banks.push_back(cw_bank(file, res));
    } else {
        // A bank starts at each NPROF (or the file's start).
        std::vector<std::size_t> starts;
        for (std::size_t i = 0; i < file.lines.size(); ++i) {
            const auto fields = words(file.lines[i]);
            if (!fields.empty() && lower(fields[0]) == "nprof") starts.push_back(i);
        }
        if (starts.empty() || starts.front() != 0) starts.insert(starts.begin(), 0);
        // A leading part with no TOF directive is the title.
        std::vector<std::pair<std::size_t, std::size_t>> parts;
        for (std::size_t k = 0; k < starts.size(); ++k) {
            parts.emplace_back(starts[k], k + 1 < starts.size() ? starts[k + 1] : file.lines.size());
        }
        if (parts.size() > 1) {
            bool title = true;
            for (std::size_t i = parts[0].first; i < parts[0].second; ++i) {
                const auto fields = words(file.lines[i]);
                if (!fields.empty()) title = false;
            }
            if (title) parts.erase(parts.begin());
        }
        const auto crossover = [&](std::size_t from, std::size_t to) {
            for (std::size_t i = from; i < to; ++i) {
                const auto fields = words(file.lines[i]);
                if (fields.empty()) continue;
                const std::string label = lower(fields[0]);
                if (label == "d2tot" || (label == "nprof" && fields.size() > 1 && fields[1] == "10")) return true;
            }
            return false;
        };
        for (const auto& [from, to] : parts) {
            const int own = stated ? res : (crossover(from, to) ? 6 : 5);
            banks.push_back(compose_bank(parts.size(), [&, from = from, to = to, own] { return tof_bank(file, from, to, own); }));
        }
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
void write_irf_file(const ExperimentBase& experiment, const std::string& path, bool standalone) {
    std::ostringstream out;
    const PeakBase& peak = experiment.peak;
    const InstrumentBase& instrument = experiment.instrument;
    const bool table = peak.resolution_kind == "table";
    if (experiment.effective_beam_mode() == BeamModeEnum::CONSTANT_WAVELENGTH) {
        const std::string type = effective_peak_type(experiment);
        if (type != "cwl-tch-pseudo-voigt" && type != "cwl-tch-pseudo-voigt-fcj") {
            throw IoError("a FullProf .irf holds a TCH pseudo-Voigt (PROF 7) resolution; this experiment's is " + type);
        }
        const bool g2 = peak.gauss_law == "two_theta", l2 = peak.lorentz_law == "two_theta";
        if (g2 && !l2) throw IoError("FullProf has no Res for a 2θ Gaussian law with a tan Lorentzian law");
        const int res = table ? 4 : (g2 ? 3 : (l2 ? 2 : 1));
        // A file that cannot hold an active term is refused, naming it, rather than written without it.
        if (standalone &&
            (held(instrument.calib_sample_displacement) != 0. || held(instrument.calib_sample_transparency) != 0.)) {
            throw IoError("a FullProf .irf holds no sample displacement or transparency shift; this experiment has one");
        }
        if (standalone && table) {
            if (type == "cwl-tch-pseudo-voigt-fcj" &&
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
        out << "! Instrument resolution written by EasyDiffraction\n";
        out << "! To be used with IRESO=" << res << " in FullProf\n";
        if (table) {
            if (experiment.peak_table.size() > 60) throw IoError("FullProf's Res=4 table holds at most 60 points");
            out << "! 2theta(deg)  HG(deg)  HL(deg)\n" << experiment.peak_table.size() << "\n";
            for (const auto& knot : experiment.peak_table) {
                if (knot->centre_shift.get() != 0.) throw IoError("FullProf's Res=4 table has no peak shift column");
                out << row({knot->two_theta.get(), knot->broad_gauss_fwhm.get(), knot->broad_lorentz_fwhm.get()}) << "\n";
            }
        } else {
            if (instrument.setup_wavelength) {
                const bool doublet = held(instrument.setup_wavelength_2_to_1_ratio) > 0.;
                out << "!     lambda1    lambda2    Ratio\nWAVE"
                    << row({held(instrument.setup_wavelength),
                            doublet ? held(instrument.setup_wavelength_2) : held(instrument.setup_wavelength),
                            doublet ? held(instrument.setup_wavelength_2_to_1_ratio) : 0.})
                    << "\n";
            }
            if (held(instrument.setup_polarization_coefficient) != 0.) {
                if (held(instrument.setup_polarization_coefficient) != 0.5) {
                    throw IoError("FullProf's CTHM is a monochromator with K = 0.5; this experiment's K is " +
                                  number(held(instrument.setup_polarization_coefficient)));
                }
                const double c = std::cos(held(instrument.setup_monochromator_twotheta) * std::numbers::pi / 180.);
                out << "!    CTHM\nCTHM" << row({c * c}) << "\n";
            }
            out << "!    NPROF    Shape1    Shape2   Shape3\nPROF    7  0.0  0.0  0.0\n";
            if (type == "cwl-tch-pseudo-voigt-fcj") {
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
    } else {
        const bool crossover = instrument.calib_d_to_tof_law == "crossover";
        const std::string type = effective_peak_type(experiment);
        // NPROF 9 and 10 are FullProf's back-to-back exponentials convolved with a pseudo-Voigt: edi's
        // Jorgensen-Von Dreele. A Gaussian Jorgensen profile would read back as that family, a symmetric pseudo-Voigt
        // is not one.
        if (type != "tof-jorgensen-von-dreele" && (standalone || type != "tof-jorgensen")) {
            throw IoError("a FullProf TOF .irf holds a Jorgensen-Von Dreele profile (NPROF 9 or 10); this experiment's is " +
                          type);
        }
        if (crossover && (held(instrument.calib_d_to_tof_quadratic) != 0. || held(instrument.calib_d_to_tof_reciprocal) != 0.)) {
            throw IoError("FullProf's crossover D2TOF holds the epithermal Dtt1 only; this experiment has a quadratic or "
                          "reciprocal epithermal term");
        }
        out << "  Instrumental resolution parameters for TOF written by EasyDiffraction\n";
        out << "! To be used with NPROF=" << (crossover ? 10 : 9) << " in FullProf (Res=" << (crossover ? 6 : 5) << ")\n";
        out << "NPROF   " << (crossover ? 10 : 9) << "\n";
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
        out << "!      TOF-2Theta of the bank\nTWOTH" << row({held(instrument.setup_twotheta_bank)}) << "\n";
        if (table) {
            out << "!       d-spacing       Sigma^2         Gamma            Alpha           Beta            Shift\n";
            out << "LIST_SIG_GAM_ALF_BET_SHIFT\n";
            for (const auto& knot : experiment.peak_table) {
                out << row({knot->d_spacing.get(), knot->broad_gauss_variance.get(), knot->broad_lorentz_fwhm.get(),
                            knot->rise_alpha.get(), knot->decay_beta.get(), knot->centre_shift.get()})
                    << "\n";
            }
        } else {
            out << "!      Sigma-2     Sigma-1     Sigma-0\nSIGMA"
                << row({held(peak.broad_gauss_sigma_2), held(peak.broad_gauss_sigma_1), held(peak.broad_gauss_sigma_0)})
                << "\n";
            out << "!      Gamma-2     Gamma-1     Gamma-0\nGAMMA"
                << row({held(peak.broad_lorentz_gamma_2), held(peak.broad_lorentz_gamma_1),
                        held(peak.broad_lorentz_gamma_0)})
                << "\n";
            if (crossover) {
                out << "!      alph0     beta0     alph1     beta1\nALFBE"
                    << row({held(peak.rise_epithermal_0), held(peak.decay_epithermal_0), held(peak.rise_epithermal_1),
                            held(peak.decay_epithermal_1)})
                    << "\n";
                out << "!      alph0t    beta0t    alph1t    beta1t\nALFBT"
                    << row({held(peak.rise_thermal_0), held(peak.decay_thermal_0), held(peak.rise_thermal_1),
                            held(peak.decay_thermal_1)})
                    << "\n";
            } else {
                out << "!      alph0     beta0     alph1     beta1\nALFBE"
                    << row({held(peak.rise_alpha_0), held(peak.decay_beta_0), held(peak.rise_alpha_1),
                            held(peak.decay_beta_1)})
                    << "\n";
            }
        }
        out << "END\n";
    }
    write_text(path, out.str());
}
}  // namespace

void write_irf(const ExperimentBase& experiment, const std::string& path) { write_irf_file(experiment, path, true); }

void write_irf_beside_pcr(const ExperimentBase& experiment, const std::string& path) {
    write_irf_file(experiment, path, false);
}

}  // namespace edi
