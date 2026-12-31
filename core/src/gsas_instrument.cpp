// SPDX-License-Identifier: BSD-3-Clause
// GSAS-II's `.instprm` and GSAS's `.prm`/`.iparm` (ADR-0129). Each bank is written as `.edi` text and read by edi's own
// reader, as FullProf's `.irf` is. The widths convert as edi's `.gpx` import does (ADR-0097): a Gaussian variance in
// centidegrees² is a FWHM² in degrees² times 8 ln 2 / 10⁴, and GSAS-II's Lorentzian X (1/cos θ) and Y (tan θ) are edi's
// Y and X in centidegrees.
#include "edi/gsas_instrument.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <locale>
#include <map>
#include <optional>
#include <regex>
#include <set>
#include <numbers>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#include "edi/io.hpp"
#include "gsas_fixed_records.hpp"
#include "gsas_records.hpp"
#include "instrument_text.hpp"

namespace edi {
namespace {

using namespace instrument_text;

constexpr double kGaussian = 8. * std::numbers::ln2 / 10'000.;
// GSAS-II's TOF difC = 252.816 · 2 sin θ · flight path (GSASIIlattice, µs/Å/m).
constexpr double kDifcPerMetre = 2. * 252.816;

double radians(double degrees) { return degrees * std::numbers::pi / 180.; }

// GSAS-II's X-ray polarization at azimuth φ, written as crysta's K with no monochromator (ADR-0076): at φ = 0 the
// factor is P + (1 − P) cos²2θ, crysta's 1 − K + K cos²2θ, so K = 1 − P; edi's `.gpx` import reads it so.
double polarization_coefficient(double fraction, double azimuth) {
    const double c = std::cos(radians(azimuth)) * std::cos(radians(azimuth));
    return c + (1. - 2. * c) * fraction;
}

// The lines a constant-wavelength bank shares between the two GSAS formats.
void cw_lines(Bank& bank, const std::string& probe) {
    bank.line("_experiment_type.sample_form powder");
    bank.line("_experiment_type.beam_mode 'constant wavelength'");
    bank.line("_experiment_type.radiation_probe " + probe);
    bank.line("_experiment_type.scattering_type bragg");
}

void tof_lines(Bank& bank, const std::string& peak_type) {
    bank.line("_experiment_type.sample_form powder");
    bank.line("_experiment_type.beam_mode time-of-flight");
    bank.line("_experiment_type.radiation_probe neutron");
    bank.line("_experiment_type.scattering_type bragg");
    bank.line("_peak_profile.function " + peak_type);
}

}  // namespace

namespace detail {
// A TCH bank: Gaussian variances (centidegrees²), Lorentzian X (1/cos θ) and Y (tan θ) and Z (centidegrees), the two
// FCJ apertures.
// A Z the file does not give is held at zero, never counted as given (`z_given`).
void cw_widths(instrument_text::Bank& bank, double u, double v, double w, double x, double y, double z, double s_l, double h_l,
               bool z_given) {
    const bool fcj = s_l != 0. || h_l != 0.;
    bank.line(std::string("_peak_profile.function ") + (fcj ? "cwl_tch_pseudo_voigt_fcj" : "cwl_tch_pseudo_voigt"));
    bank.line("_instrument_profile.broad_gauss_law tan_theta");
    bank.line("_instrument_profile.broad_lorentz_law tan_theta");
    bank.item("_instrument_profile.broad_gauss_u", u * kGaussian);
    bank.item("_instrument_profile.broad_gauss_v", v * kGaussian);
    bank.item("_instrument_profile.broad_gauss_w", w * kGaussian);
    bank.item("_instrument_profile.broad_lorentz_x", y / 100.);
    bank.item("_instrument_profile.broad_lorentz_y", x / 100.);
    bank.item("_instrument_profile.broad_lorentz_z", z / 100., z_given);
    bank.computed({"_instrument_profile.broad_gauss_u", "_instrument_profile.broad_gauss_v", "_instrument_profile.broad_gauss_w",
                   "_instrument_profile.broad_lorentz_x", "_instrument_profile.broad_lorentz_y", "_instrument_profile.broad_lorentz_z"});
    if (fcj) {
        bank.item("_instrument_profile.asym_fcj_sl", s_l);
        bank.item("_instrument_profile.asym_fcj_dl", h_l);
    }
}
}  // namespace detail

namespace {
using detail::cw_widths;

// ---- GSAS-II `.instprm` -----------------------------------------------------------------------------------------

struct Items {
    std::map<std::string, std::string> values;
    std::map<std::string, std::size_t> lines;
    std::map<std::string, double> numbers;  // every numeric item, read when the section is framed (typed())
    std::string type;
    std::string error;  // the first line of the section that does not frame as items: the bank is refused with it
};

// The items each Type reads. Source, Diff-type and InstrName are free text and Type a word; every other item is a
// number to GSAS-II (Bank included, which bank_number reads).
// The items a section of each Type may hold: the instrument's, then the sample items GSAS-II's WriteInstprm adds
// whatever the Type (Diff-type, Gonio. radius, InstrName), which its reader takes without their spaces.
const std::set<std::string>& cw_keys() {
    static const std::set<std::string> keys{"Type", "Bank", "Source", "Lam", "Lam1", "Lam2", "I(L2)/I(L1)", "Zero",
                                            "Polariz.", "Azimuth", "U", "V", "W", "X", "Y", "Z", "SH/L",
                                            "Diff-type", "Gonio.radius", "InstrName"};
    return keys;
}
const std::set<std::string>& tof_keys() {
    static const std::set<std::string> keys{"Type", "Bank", "fltPath", "2-theta", "difC", "difA", "difB", "Zero",
                                            "alpha", "beta-0", "beta-1", "beta-q", "sig-0", "sig-1", "sig-2",
                                            "sig-q", "X", "Y", "Z", "Azimuth", "Diff-type", "Gonio.radius",
                                            "InstrName"};
    return keys;
}
bool text_item(const std::string& key) {
    return key == "Type" || key == "Bank" || key == "Source" || key == "Diff-type" || key == "InstrName";
}

// A section's items typed, before any bank is built: its Type is one edi reads, every item is one that Type has,
// and every numeric item is a number by Python's float(), whether or not the profile uses it (GSAS-II computes with
// Gonio.radius, fltPath and Azimuth too). Returns why the section does not type, with its line, or nothing.
std::optional<std::pair<std::string, std::size_t>> typed(Items& items, std::size_t at) {
    const auto line_of = [&](const std::string& key) { return items.lines.contains(key) ? items.lines.at(key) : at; };
    if (!items.values.contains("Type")) return std::pair{std::string("the bank has no Type item"), at};
    items.type = items.values.at("Type");
    if (items.type != "PXC" && items.type != "PNC" && items.type != "PNT") {
        return std::pair{"Type " + items.type + " is not read (PXC, PNC and PNT are)", line_of("Type")};
    }
    const bool tof = items.type == "PNT";
    for (const auto& [key, text] : items.values) {
        if (!(tof ? tof_keys() : cw_keys()).contains(key)) return std::pair{"unknown " + items.type + " item " + key, line_of(key)};
    }
    for (const auto& [key, text] : items.values) {
        if (text_item(key)) continue;
        const auto read = scan_number(text, Grammar::python);
        if (!read) return std::pair{std::string(key).append(" '").append(text).append("' is not a number"), line_of(key)};
        items.numbers[key] = read->value;
    }
    // The wavelength is declared whole, one way: Lam alone, or the doublet Lam1, Lam2 and I(L2)/I(L1) together, as
    // GSAS-II reads it (GSASIIpwd chooses the doublet by Lam1 and then needs the other two). A neutron bank has one.
    if (!tof) {
        const bool lam = items.numbers.contains("Lam");
        const int doublet = int(items.numbers.contains("Lam1")) + int(items.numbers.contains("Lam2")) +
                            int(items.numbers.contains("I(L2)/I(L1)"));
        const std::string first = items.numbers.contains("Lam1") ? "Lam1" : items.numbers.contains("Lam2") ? "Lam2" : "I(L2)/I(L1)";
        if (doublet > 0 && items.type == "PNC") return std::pair{"a neutron bank has one wavelength", line_of(first)};
        if (doublet > 0 && lam) return std::pair{"the bank gives Lam and the doublet's " + first + ": one wavelength declaration", line_of(first)};
        if (doublet > 0 && doublet < 3) {
            return std::pair{"a doublet is Lam1, Lam2 and I(L2)/I(L1) together; the bank gives " + std::to_string(doublet) + " of them", line_of(first)};
        }
        if (doublet == 0 && !lam) return std::pair{std::string("the bank states no wavelength (Lam)"), at};
    }
    return std::nullopt;
}

Bank instprm_bank(const Source& file, const Items& items, std::size_t at) {
    if (!items.error.empty()) throw IoError(items.error);
    const auto has = [&](const std::string& key) { return items.numbers.contains(key); };
    const auto line_of = [&](const std::string& key) { return items.lines.contains(key) ? items.lines.at(key) : at; };
    const auto given = [&](const std::string& key) { return has(key); };
    const auto value = [&](const std::string& key, std::optional<double> otherwise = std::nullopt) {
        if (has(key)) return items.numbers.at(key);
        if (otherwise) return *otherwise;
        file.fail("the bank has no number for " + key, line_of(key));
    };
    const auto zero = [&](const std::string& key) {
        if (value(key, 0.) != 0.) file.fail("a non-zero " + key + " is not read", line_of(key));
    };
    const std::string& type = items.type;
    const bool tof = type == "PNT";
    Bank bank;
    if (tof) {
        zero("difB");
        zero("beta-q");
        zero("sig-q");
        tof_lines(bank, "tof_jorgensen_von_dreele");
        bank.item("_instrument.setup_twotheta_bank", std::abs(value("2-theta")));
        bank.item("_instrument.calib_d_to_tof_linear", value("difC"));
        // A term the format has no place for, or the file leaves out, is held at zero and never counted as given.
        bank.item("_instrument.calib_d_to_tof_quadratic", value("difA", 0.), given("difA"));
        bank.item("_instrument.calib_d_to_tof_reciprocal", 0., false);
        // The zero is the instrument's in GSAS-II: taken on load (I7).
        if (given("Zero")) bank.item("_instrument.calib_d_to_tof_offset", value("Zero"));
        // GSAS-II's α is α₁/d alone (GSASIIpwd); edi's α₀ is then 0.
        bank.item("_instrument_profile.rise_alpha_0", 0., false);
        bank.item("_instrument_profile.rise_alpha_1", value("alpha"));
        bank.item("_instrument_profile.decay_beta_0", value("beta-0"));
        bank.item("_instrument_profile.decay_beta_1", value("beta-1"));
        bank.item("_instrument_profile.broad_gauss_sigma_0", value("sig-0"));
        bank.item("_instrument_profile.broad_gauss_sigma_1", value("sig-1"));
        bank.item("_instrument_profile.broad_gauss_sigma_2", value("sig-2"));
        bank.item("_instrument_profile.broad_lorentz_gamma_0", value("Z", 0.), given("Z"));
        bank.item("_instrument_profile.broad_lorentz_gamma_1", value("X"));
        bank.item("_instrument_profile.broad_lorentz_gamma_2", value("Y"));
        return bank;
    }
    const bool xray = type == "PXC";
    cw_lines(bank, xray ? "xray" : "neutron");
    const double sh_l = value("SH/L");
    if (sh_l < 0.) file.fail("SH/L is negative", line_of("SH/L"));
    // GSAS-II's SH/L is the sum of two equal apertures (edi's `.gpx` import, ADR-0097).
    cw_widths(bank, value("U"), value("V"), value("W"), value("X"), value("Y"), value("Z", 0.), sh_l / 2., sh_l / 2.,
              given("Z"));
    bank.computed({"_instrument_profile.asym_fcj_sl", "_instrument_profile.asym_fcj_dl"});
    // The section's wavelength declaration is whole (typed): the doublet, or Lam.
    if (given("Lam1")) {
        bank.item("_instrument.setup_wavelength", value("Lam1"));
        bank.item("_instrument.setup_wavelength_2", value("Lam2"));
        bank.item("_instrument.setup_wavelength_2_to_1_ratio", value("I(L2)/I(L1)"));
    } else {
        bank.item("_instrument.setup_wavelength", value("Lam"));
    }
    // A file without a Zero leaves the experiment's own (an offset, edi ADR-0129 item 7).
    if (given("Zero")) bank.item("_instrument.calib_twotheta_offset", value("Zero"));
    // GSAS-II states a polarization fraction and no monochromator angle: a file without Polariz. states no
    // polarization, and the angle stays the experiment's own (setup items, edi ADR-0129 item 7).
    if (xray && given("Polariz.")) {
        bank.item("_instrument.setup_polarization_coefficient",
                  polarization_coefficient(value("Polariz."), value("Azimuth", 0.)));
        bank.computed({"_instrument.setup_polarization_coefficient"});
    }
    return bank;
}

// ---- GSAS `.prm` / `.iparm` -------------------------------------------------------------------------------------

// A record's text after its 12-character key: `INS`, the bank in three columns (blank for the file's own records),
// and the six-character name (`HTYPE `, ` ICONS`, `PRCF11`).
struct Records {
    std::map<std::string, std::pair<std::string, std::size_t>> by_key;
    std::map<std::string, std::size_t> repeated;  // a key given twice, at its second line: nothing says which is meant

    // Refuses a bank (0: the file's own records) one of whose records, or the file's, is given twice.
    void check(const Source& file, int bank) const {
        for (const auto& [key, line] : repeated) {
            const std::string column = key.substr(3, 3);
            const bool own = column == "   " || (bank != 0 && std::to_string(bank) == field_of(column));
            if (own) file.fail("the record " + key + " is given twice", line);
        }
    }
    static std::string field_of(const std::string& column) {
        const auto first = column.find_first_not_of(' ');
        return first == std::string::npos ? std::string() : column.substr(first);
    }

    static std::string key_of(int bank, const std::string& name) {
        std::ostringstream key;
        key.imbue(std::locale::classic());
        key << "INS";
        if (bank == 0) {
            key << "   ";
        } else {
            key.width(3);
            key << bank;
        }
        key << name;
        return key.str();
    }
    const std::pair<std::string, std::size_t>* find(int bank, const std::string& name) const {
        const auto found = by_key.find(key_of(bank, name));
        return found == by_key.end() ? nullptr : &found->second;
    }
    // Every record of the bank whose name starts with `prefix`, by the rest of its name.
    std::map<std::string, const std::pair<std::string, std::size_t>*> starting(int bank, const std::string& prefix) const {
        std::map<std::string, const std::pair<std::string, std::size_t>*> out;
        const std::string head = key_of(bank, prefix);
        for (auto it = by_key.lower_bound(head); it != by_key.end() && it->first.starts_with(head); ++it) {
            out.emplace(it->first.substr(head.size()), &it->second);
        }
        return out;
    }
};

std::string field(const std::string& text, std::size_t from, std::size_t to) {
    if (from >= text.size()) return {};
    std::string part = text.substr(from, to - from);
    const auto first = part.find_first_not_of(' ');
    if (first == std::string::npos) return {};
    return part.substr(first, part.find_last_not_of(' ') - first + 1);
}

// A label starts with an ASCII letter. std::isalpha asks the locale, and Windows' code page 1252 takes the first byte of
// another script's digit for a letter.
bool ascii_letter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }

// The coefficients of the bank's first profile set (`PRCF  ` or `PRCF1 `, as GSAS-II reads it).
std::pair<int, Row> profile(const Source& file, const Records& records, int bank, std::size_t at) {
    const auto* header = records.find(bank, "PRCF  ");
    std::string set = " ";
    if (header == nullptr) {
        header = records.find(bank, "PRCF1 ");
        set = "1";
    }
    if (header == nullptr) file.fail("bank " + std::to_string(bank) + " has no PRCF profile", at);
    const auto head = python_split(header->first);
    if (head.size() < 2) file.fail("a PRCF record is the profile type, its number of terms and the cut-off", header->second);
    // Type, count and cut-off, each a number; nothing else on the record.
    if (head.size() > 3) file.fail("a PRCF record is the profile type, its number of terms and the cut-off", header->second);
    const Row numbers = file.numbers(head, 0, header->second);
    // Whole numbers in range before either is converted.
    // GSAS-II reads the type with int(), so each is an integer as written.
    if (!(integer_word(head[0], file.grammar) && numbers[0] >= 1. && numbers[0] <= 99.) ||
        !(integer_word(head[1], file.grammar) && numbers[1] >= 1. && numbers[1] <= 99.)) {
        file.fail("a PRCF record is the profile type, its number of terms and the cut-off", header->second);
    }
    const int type = static_cast<int>(numbers[0]);
    const auto terms = static_cast<std::size_t>(numbers[1]);
    // Every coefficient row of the set the bank holds is read, in order: rows 1 to n, none missing, so no row is
    // left unread. The rows hold the stated terms, the last padded with zeros.
    const auto rows = records.starting(bank, "PRCF" + set);
    Row out;
    std::size_t k = 0;
    for (const auto& [index, line] : rows) {
        if (index == " ") continue;  // the set's header, read above
        ++k;
        if (index != std::to_string(k)) {
            file.fail(std::string("the PRCF")
                          .append(set)
                          .append(index)
                          .append(" row of bank ")
                          .append(std::to_string(bank))
                          .append(" stands without row ")
                          .append(std::to_string(k)),
                      line->second);
        }
        // Some files label each coefficient (`GU 1.163 GV -0.126`): then every value follows its label, and a word
        // that is neither is refused, never skipped.
        const auto line_words = python_split(line->first);
        const bool labelled = !line_words.empty() && ascii_letter(line_words.front().front());
        std::vector<std::string> fields;
        for (std::size_t w = 0; w < line_words.size(); ++w) {
            if (labelled && w % 2 == 0) {
                if (!ascii_letter(line_words[w].front())) {
                    file.fail("'" + line_words[w] + "' stands where a PRCF label is", line->second);
                }
                continue;
            }
            fields.push_back(line_words[w]);
        }
        if (labelled && line_words.size() % 2 != 0) file.fail("the PRCF label " + line_words.back() + " has no value", line->second);
        const Row values = file.numbers(fields, 0, line->second);
        // GSAS writes four coefficients a row, the last row holding the rest, and GSAS-II reads each coefficient
        // from its row and place (GSASIIfiles.SetPowderInstParms): a row of another length moves every term after it.
        if (values.empty() || values.size() > 4 || (k < rows.size() - (rows.contains(" ") ? 1 : 0) && values.size() != 4)) {
            file.fail(std::string("the PRCF")
                          .append(set)
                          .append(index)
                          .append(" row of bank ")
                          .append(std::to_string(bank))
                          .append(" holds ")
                          .append(std::to_string(values.size()))
                          .append(" coefficients; GSAS writes four a row, the last row the rest"),
                      line->second);
        }
        out.insert(out.end(), values.begin(), values.end());
    }
    if (out.size() < terms) {
        file.fail("profile " + std::to_string(type) + " of bank " + std::to_string(bank) + " states " +
                      std::to_string(terms) + " terms and holds " + std::to_string(out.size()),
                  header->second);
    }
    // A record's last line may pad its row: past the stated count only zeros.
    for (std::size_t term = terms; term < out.size(); ++term) {
        if (out[term] != 0.) {
            file.fail("profile " + std::to_string(type) + " of bank " + std::to_string(bank) + " states " +
                          std::to_string(terms) + " terms and holds a non-zero term " + std::to_string(term + 1),
                      header->second);
        }
    }
    out.resize(terms);
    return {type, out};
}

// Terms the edi profile has no place for must be zero.
void zero_terms(const Source& file, const Row& terms, std::size_t from, const std::vector<std::string>& names,
                std::size_t at) {
    for (std::size_t i = from; i < terms.size(); ++i) {
        if (terms[i] != 0.) {
            const std::string name = i - from < names.size() ? names[i - from] : "term " + std::to_string(i + 1);
            file.fail("a non-zero " + name + " is not read", at);
        }
    }
}

// DETAZM is one number: GSAS-II reads the whole record with float(), so a second value or a word refuses it.
double detector_azimuth(const Source& file, const Records& records, int index) {
    const auto* detazm = records.find(index, "DETAZM");
    if (detazm == nullptr) return 0.;
    const auto read = scan_number(detazm->first, Grammar::python);
    if (!read) file.fail("DETAZM '" + python_strip(detazm->first) + "' is not a number", detazm->second);
    return read->value;
}

// The incident spectrum (GSASIIfiles.SetPowderInstParms): I ITYP is int() type and two float() bounds, and
// types 1, 2 and 4 read three ICOFF and IECOF rows of float()s and eight IECOR rows of six-column fields. edi
// uses no spectrum, yet a bank whose spectrum GSAS-II cannot read is no bank.
void check_incident_spectrum(const Source& file, const Records& records, int index) {
    if (const auto* ityp = records.find(index, "I ITYP")) {
        const auto words = python_split(ityp->first);
        const auto kind = words.empty() ? std::nullopt : scan_number(words[0], Grammar::python, true);
        if (words.size() < 3 || !kind) file.fail("I ITYP is a whole-number type and two bounds", ityp->second);
        file.numbers({words[1], words[2]}, 0, ityp->second);
        if (kind->value == 1. || kind->value == 2. || kind->value == 4.) {
            for (const char* name : {"ICOFF", "IECOF"}) {
                for (int row = 1; row <= 3; ++row) {
                    const std::string record = name + std::to_string(row);
                    const auto* line = records.find(index, record);
                    if (!line) file.fail("incident spectrum type " + words[0] + " needs its " + record + " record", ityp->second);
                    // GSAS writes twelve coefficients and twelve uncertainties, four a row; GSAS-II indexes all
                    // twelve uncertainties into the covariance matrix and up to the twelfth coefficient
                    // (GSASIIpwd.calcIncident), so a shorter vector cannot be evaluated.
                    const Row values = file.numbers(python_split(line->first), 0, line->second);
                    if (values.size() != 4) {
                        file.fail(record + " holds " + std::to_string(values.size()) +
                                      " values; the incident spectrum's rows hold four, twelve in all",
                                  line->second);
                    }
                }
            }
            for (int row = 1; row <= 8; ++row) {
                const std::string record = "IECOR" + std::to_string(row);
                const auto* line = records.find(index, record);
                if (!line) file.fail("incident spectrum type " + words[0] + " needs its " + record + " record", ityp->second);
                for (std::size_t field = 0; field < (row == 8 ? 8u : 10u); ++field) {
                    const std::string text = line->first.size() > 6 * field ? line->first.substr(6 * field, 6) : std::string();
                    if (!scan_number(text, Grammar::python)) {
                        file.fail(std::string(record).append(" field ").append(std::to_string(field + 1)).append(" '").append(text).append("' is not a number"),
                                  line->second);
                    }
                }
            }
        }
    }
}

void check_radiation(const Source& file, const Records& records, const std::string& htype, int index) {
    if (const auto* irad = records.find(index, " IRAD ")) {
        const auto read = scan_number(irad->first, Grammar::python, true);
        if (!read) file.fail("IRAD '" + python_strip(irad->first) + "' is not a whole number", irad->second);
        // A CW bank's IRAD names its X-ray tube in GSAS-II's table (0 none, 1 Cr to 7 Co); GSAS-II has no source
        // for any other.
        if (htype[2] == 'C' && !(read->value >= 0. && read->value <= 7.)) {
            file.fail("IRAD " + python_strip(irad->first) + " names no source (GSAS-II's are 0 to 7)", irad->second);
        }
    }
}

// The rates and widths of TOF profile function 1 or 3.
void tof_profile_items(Bank& bank, int type, const Row& terms) {
    const std::size_t s = type == 1 ? 4 : 3;
    bank.item("_instrument_profile.rise_alpha_0", type == 1 ? terms[0] : 0., type == 1);
    bank.item("_instrument_profile.rise_alpha_1", type == 1 ? terms[1] : terms[0]);
    bank.item("_instrument_profile.decay_beta_0", terms[s - 2]);
    bank.item("_instrument_profile.decay_beta_1", terms[s - 1]);
    bank.item("_instrument_profile.broad_gauss_sigma_0", terms[s]);
    bank.item("_instrument_profile.broad_gauss_sigma_1", terms[s + 1]);
    bank.item("_instrument_profile.broad_gauss_sigma_2", terms[s + 2]);
    if (type == 3) {
        bank.item("_instrument_profile.broad_lorentz_gamma_0", terms[6]);
        bank.item("_instrument_profile.broad_lorentz_gamma_1", terms[7]);
        bank.item("_instrument_profile.broad_lorentz_gamma_2", terms[8]);
    }
}

// A time-of-flight bank, from its ICONS and BNKPAR records and the terms of its profile.
Bank prm_tof_bank(const Source& file, const Records& records, int index, const std::pair<std::string, std::size_t>& icons,
                  int type, const Row& terms) {
    const std::size_t at = icons.second;
    Bank bank;
    // GSAS-II reads DETAZM in either beam mode; a TOF profile has no use for it, yet it must read.
    detector_azimuth(file, records, index);
    // ICONS: DIFC DIFA ZERO [DIFB].
    const Row calibration = file.numbers(python_split(icons.first), 0, at);
    if (calibration.size() < 3) file.fail("a TOF ICONS record is DIFC, DIFA and ZERO", at);
    if (calibration.size() > 3 && calibration[3] != 0.) file.fail("a non-zero DIFB is not read", at);
    const auto* bnkpar = records.find(index, "BNKPAR");
    if (bnkpar == nullptr) file.fail("bank " + std::to_string(index) + " has no BNKPAR record", at);
    const Row geometry = file.numbers(python_split(bnkpar->first), 0, bnkpar->second);
    if (geometry.size() < 2) file.fail("a BNKPAR record starts with the flight path and the bank's 2θ", bnkpar->second);
    // The GSAS manual's coefficient order: type 1 α₀ α₁ β₀ β₁ σ₀ σ₁ σ₂ (Gaussian), type 3 α β₀ β₁ σ₀ σ₁ σ₂ γ₀ γ₁ γ₂.
    if (type != 1 && type != 3) {
        file.fail("TOF profile function " + std::to_string(type) + " is not read (1 and 3 are)", at);
    }
    const std::size_t used = type == 1 ? 7 : 9;
    if (terms.size() < used) file.fail("profile " + std::to_string(type) + " needs " + std::to_string(used) + " terms", at);
    zero_terms(file, terms, used,
               type == 1 ? std::vector<std::string>{}
                         : std::vector<std::string>{"g1ec", "g2ec", "gsf", "rstr", "rsta", "rsfc", "L11", "L22",
                                                    "L33", "L12", "L13", "L23"},
               at);
    tof_lines(bank, type == 1 ? "tof_jorgensen" : "tof_jorgensen_von_dreele");
    bank.item("_instrument.setup_twotheta_bank", std::abs(geometry[1]));
    bank.item("_instrument.calib_d_to_tof_linear", calibration[0]);
    bank.item("_instrument.calib_d_to_tof_quadratic", calibration[1]);
    bank.item("_instrument.calib_d_to_tof_reciprocal", 0., false);
    bank.item("_instrument.calib_d_to_tof_offset", calibration[2]);
    tof_profile_items(bank, type, terms);
    return bank;
}

// Writes the line shifts a CW profile holds and leaves their terms at zero.
void take_sample_shifts(const Source& file, Bank& bank, int type, Row& terms, std::size_t at) {
    const std::size_t trns = type == 2 ? 5 : 8, shft = type == 2 ? 7 : 9;
    if (terms.size() > shft && terms[shft] != 0.) {
        file.fail("a sample displacement (shft) moves a line by cos θ, which EasyDiffraction cannot calculate: its "
                  "displacement follows cos 2θ", at);
    }
    if (terms.size() > trns) {
        bank.item("_instrument.calib_sample_transparency", -terms[trns] / 100.);
        bank.computed({"_instrument.calib_sample_transparency"});
        terms[trns] = 0.;
    }
}

// The widths of CW profile function 2 or 3.
void cw_profile(const Source& file, Bank& bank, int type, const Row& terms, std::size_t at) {
    if (type == 2) {
        // GU GV GW LX LY trns asym shft GP stec ptec sfec L11 L22 L33 L12 L13 L23.
        if (terms.size() < 5) file.fail("profile 2 needs 5 terms", at);
        zero_terms(file, terms, 5,
                   {"trns", "asym (Howard asymmetry)", "shft", "GP", "stec", "ptec", "sfec", "L11", "L22", "L33", "L12",
                    "L13", "L23"},
                   at);
        cw_widths(bank, terms[0], terms[1], terms[2], terms[3], terms[4], 0., 0., 0., false);
    } else {
        // GU GV GW GP LX LY S/L H/L trns shft stec ptec sfec L11 L22 L33 L12 L13 L23.
        if (terms.size() < 8) file.fail("profile 3 needs 8 terms", at);
        if (terms[3] != 0.) file.fail("a non-zero GP is not read", at);
        zero_terms(file, terms, 8,
                   {"trns", "shft", "stec", "ptec", "sfec", "L11", "L22", "L33", "L12", "L13", "L23"}, at);
        cw_widths(bank, terms[0], terms[1], terms[2], terms[4], terms[5], 0., terms[6], terms[7], false);
    }
}

// One wavelength, or an X-ray doublet with the ratio of its lines.
void cw_wavelengths(const Source& file, Bank& bank, double lam1, double lam2, double kratio, bool xray, std::size_t at) {
    if (lam2 != 0. && lam2 != lam1) {
        if (!xray) file.fail("a neutron bank has one wavelength", at);
        if (kratio <= 0.) file.fail("a second wavelength needs its KRATIO", at);
        bank.item("_instrument.setup_wavelength", lam1);
        bank.item("_instrument.setup_wavelength_2", lam2);
        bank.item("_instrument.setup_wavelength_2_to_1_ratio", kratio);
    } else {
        bank.item("_instrument.setup_wavelength", lam1);
    }
}

// `sample_shifts` reads a CW profile's trns and shft as the sample's own line shifts, as a project (.EXP) holds them;
// an instrument file has no place for them, so there each must be zero.
Bank prm_bank(const Source& file, const Records& records, const std::string& htype, int index, bool sample_shifts = false) {
    const auto* icons = records.find(index, " ICONS");
    if (icons == nullptr) file.fail("bank " + std::to_string(index) + " has no ICONS record", 0);
    records.check(file, index);
    // Every record GSAS-II reads is read here (GSASIIfiles.SetPowderInstParms): IRAD is int(), INAME free text, the
    // TOF FPATH1's first value a number. A record it never reads (I HEAD, FPATH2, a second profile set)
    // states nothing to either reader.
    check_radiation(file, records, htype, index);
    if (htype[2] == 'T') {
        check_incident_spectrum(file, records, index);
        if (const auto* fpath = records.find(0, "FPATH1")) {
            const auto values = python_split(fpath->first);
            if (values.empty()) file.fail("FPATH1 states no flight path", fpath->second);
            file.numbers({values.front()}, 0, fpath->second);
        }
    }
    const std::size_t at = icons->second;
    Bank bank;
    auto [type, terms] = profile(file, records, index, at);
    // A fixed-width field, decoded as every reader decodes a value: blank is absent, never 0.
    const auto decoded_at = [&](const std::string& text) {
        const auto value = decode(text, file.grammar);
        if (!value) file.fail("'" + text + "' is not a number", at);
        return *value;
    };
    const auto number_at = [&](const std::string& text) {
        const Decoded value = decoded_at(text);
        return value.known() ? value.number : 0.;
    };
    if (htype[2] == 'T') {
        return prm_tof_bank(file, records, index, *icons, type, terms);
    }
    // ICONS by column, as the GSAS manual and GSAS-II read it: LAM1 LAM2 ZERO (centidegrees), POLA IPOLA KRATIO.
    const std::string& text = icons->first;
    const double lam1 = number_at(field(text, 0, 10)), lam2 = number_at(field(text, 10, 20));
    const Decoded zero = decoded_at(field(text, 20, 30)), pola = decoded_at(field(text, 40, 50));
    const double ipola = number_at(field(text, 50, 55)), kratio = number_at(field(text, 55, 65));
    if (lam1 <= 0.) file.fail("ICONS states no wavelength", at);
    const bool xray = htype[1] == 'X';
    if (type != 2 && type != 3) file.fail("CW profile function " + std::to_string(type) + " is not read (2 and 3 are)", at);
    cw_lines(bank, xray ? "xray" : "neutron");
    // The GSAS manual's CW profiles move each peak by Ss cos θ + Ts sin 2θ the other way (ΔT' = ΔT + Ss cos θ +
    // Ts sin 2θ, centidegrees). Ts is edi's transparency with the sign turned; edi's displacement follows cos 2θ.
    if (sample_shifts) {
        take_sample_shifts(file, bank, type, terms, at);
    }
    cw_profile(file, bank, type, terms, at);
    cw_wavelengths(file, bank, lam1, lam2, kratio, xray, at);
    // A blank ZERO leaves the experiment's own (an offset); ICONS gives it in centidegrees.
    if (zero.known()) bank.item("_instrument.calib_twotheta_offset", zero.number / 100.);
    bank.computed({"_instrument.calib_twotheta_offset"});
    // GSAS-II reads DETAZM in either probe's CW branch.
    const double azimuth = detector_azimuth(file, records, index);
    if (xray) {
        if (ipola != 0.) file.fail("IPOLA " + number(ipola) + " is not read (0, a polarization fraction, is)", at);
        // A blank POLA states no polarization; GSAS states no monochromator angle (setup items).
        if (pola.known()) {
            bank.item("_instrument.setup_polarization_coefficient", polarization_coefficient(pola.number, azimuth));
            bank.computed({"_instrument.setup_polarization_coefficient"});
        }
    }
    return bank;
}

}  // namespace

namespace {
// The two places a bank number appears are read as GSAS-II reads them. A `#Bank n:` header is `int(n)`: a sign and
// digits, an underscore allowed between two digits, nothing else (`2.0` is no header). A Bank item is `float(value)`,
// which must be a whole number, read exactly (scan_number), so `2.00000000000000001` is no bank. Either is named by
// its plain decimal (`+2`, `0002` and `2e0` are bank 2), so a number of any length keeps its identity.
std::optional<std::string> bank_number(std::string_view text, bool header) {
    const auto read = scan_number(text, Grammar::python, header);
    return read ? read->whole() : std::nullopt;
}

// The number a bank header gives, or the file's error.
std::string header_number(const Source& file, const std::string& raw, std::size_t i) {
    const auto head = python_split(raw.substr(0, raw.find(':')));
    const auto number = head.size() < 2 ? std::nullopt : bank_number(head[1], true);
    if (!number) file.fail("a bank header without a bank number: " + raw, i);
    return *number;
}

// GSAS-II drops every ASCII space, strips the line's ends of any white space and splits on ';'
// (GSASIIfiles.ReadInstprm); a tab inside stays, so `0.<tab>125` is no number. Every record it splits must be
// name:value, so a blank line, `;;` or a trailing `;` is an empty record and refused.
std::vector<std::string> line_records(const std::string& raw) {
    std::string spaced;
    for (char c : raw) {
        if (c != ' ') spaced += c;
    }
    const std::string line = python_strip(spaced);
    std::vector<std::string> fields(1);
    for (char c : line) {
        if (c == ';') fields.emplace_back();
        else fields.back() += c;
    }
    return fields;
}

// Adds the items of one line to its section. Returns why the line does not frame as items, or nothing; the items
// before the refused record stay.
std::optional<std::string> add_line_items(Items& items, const std::string& raw, std::size_t i) {
    for (const std::string& part : line_records(raw)) {
        if (part.empty()) return "an empty record";
        const auto colon = part.find(':');
        if (colon == std::string::npos) return "an item is name:value";
        const std::string key = part.substr(0, colon);
        if (items.values.contains(key)) return "a repeated item " + key;
        items.values[key] = part.substr(colon + 1);
        items.lines[key] = i;
    }
    return std::nullopt;
}

// Whether a line holds an odd number of a triple quote, so opens a multi-line item or closes the open one.
bool odd_quotes(const std::string& raw, const std::string& quote) {
    std::size_t count = 0;
    for (std::size_t at = raw.find(quote); at != std::string::npos; at = raw.find(quote, at + 3)) ++count;
    return count % 2 == 1;
}

// What only the end of the file shows: a multi-line item still open, items before the first header, or no items.
void check_file_end(const Source& file, std::vector<std::pair<Items, std::size_t>>& sections, const std::vector<std::string>& names,
                    bool banked, const std::string& open_quote) {
    if (!open_quote.empty()) {
        if (!banked) file.fail("a multi-line item does not close", file.lines.size() - 1);
        if (sections.back().first.error.empty())
            sections.back().first.error = file.path + ": a multi-line item does not close";
    }
    if (banked && !names.empty() && names.front().empty()) file.fail("an item outside a #Bank section", 0);
    if (sections.empty()) file.fail("the file holds no items", 0);
}

// Reads the lines of the file into its sections, each with its first line, and the name of each. Returns whether
// the file has bank headers.
bool read_sections(const Source& file, std::vector<std::pair<Items, std::size_t>>& sections, std::vector<std::string>& names) {
    bool banked = false;
    std::string open_quote;  // the triple quote of a multi-line item still open: its lines are its value, never a header
    // GSAS-II stops reading a bank at the first comment after its records, so a record past that comment is no record.
    bool begun = false, closed = false;
    for (std::size_t i = 0; i < file.lines.size(); ++i) {
        const std::string& raw = file.lines[i];
        if (!open_quote.empty()) {
            if (odd_quotes(raw, open_quote)) open_quote.clear();
            continue;
        }
        if (!raw.empty() && raw.front() == '#') {
            // GSAS-II takes any comment naming Bank as a bank header, its number the second word before the colon
            // (`int(S.split(':')[0].split()[1])`). So such a line is a valid header, or the file's error: never a
            // comment that leaves the records below it to the bank before.
            if (raw.find("Bank") == std::string::npos) {
                closed = begun;
                continue;
            }
            const std::string number = header_number(file, raw, i);
            banked = true;
            names.push_back(number);
            sections.push_back({{}, i});
            begun = closed = false;
            continue;
        }
        if (sections.empty()) {
            if (banked) file.fail("an item outside a #Bank section", i);
            names.push_back("");
            sections.push_back({{}, i});
        }
        // A line that does not frame as items belongs to its bank: in a file of banks, that bank is refused when it
        // is chosen and the others stand.
        auto& items = sections.back().first;
        const auto refuse = [&](const std::string& what) {
            if (!banked) file.fail(what, i);
            if (items.error.empty()) items.error = file.path + ":" + std::to_string(i + 1) + ": " + what;
        };
        if (closed) {
            refuse("an item after a comment: GSAS-II stops reading a bank at a comment");
            continue;
        }
        begun = true;
        for (const std::string quote : {"\"\"\"", "'''"}) {
            if (odd_quotes(raw, quote)) open_quote = quote;
        }
        if (raw.find("\"\"\"") != std::string::npos || raw.find("'''") != std::string::npos) {
            refuse("a multi-line item (a pdabc look-up table) is not read");
            continue;
        }
        if (const auto refusal = add_line_items(items, raw, i)) refuse(*refusal);
    }
    check_file_end(file, sections, names, banked, open_quote);
    return banked;
}

// A Bank item, when given, is a bank number. In a file without sections it names the file's one bank. In a section
// the header names the bank, as GSAS-II selects it: WriteInstprm writes its bank argument there and the
// instrument's own Bank value as an item, so the two may differ.
void read_bank_items(const Source& file, std::vector<std::pair<Items, std::size_t>>& sections, std::vector<std::string>& names,
                     bool banked) {
    for (std::size_t k = 0; k < sections.size(); ++k) {
        Items& items = sections[k].first;
        const auto found = items.values.find("Bank");
        if (found == items.values.end() || !items.error.empty()) continue;
        const std::string at = file.path + ":" + std::to_string(items.lines.at("Bank") + 1) + ": ";
        const auto number = bank_number(found->second, false);
        if (!number) {
            items.error = at + "the Bank item " + found->second + " is not a bank number";
            if (!banked) file.fail("the Bank item " + found->second + " is not a bank number", items.lines.at("Bank"));
            continue;
        }
        if (!banked) names[k] = *number;
    }
}

// Every section is typed before any bank is built from it.
void type_sections(const Source& file, std::vector<std::pair<Items, std::size_t>>& sections, bool banked) {
    for (auto& [items, at] : sections) {
        if (!items.error.empty()) continue;
        if (const auto refusal = typed(items, at)) {
            if (!banked) file.fail(refusal->first, refusal->second);
            items.error = file.path + ":" + std::to_string(refusal->second + 1) + ": " + refusal->first;
        }
    }
}
}  // namespace

InstrumentFile read_instprm(const std::string& path) {
    Source file(path);
    file.grammar = Grammar::python;
    if (file.lines.empty() || file.lines.front().find("GSAS-II") == std::string::npos) {
        file.fail("not a GSAS-II instrument parameter file", 0);
    }
    std::vector<std::pair<Items, std::size_t>> sections;
    std::vector<std::string> names;
    const bool banked = read_sections(file, sections, names);
    read_bank_items(file, sections, names, banked);
    type_sections(file, sections, banked);
    std::vector<Bank> banks;
    for (std::size_t k = 0; k < sections.size(); ++k) {
        Bank bank = compose_bank(sections.size(), [&] { return instprm_bank(file, sections[k].first, sections[k].second); });
        // A bank keeps the number its header or its Bank item declares, a lone one included.
        bank.name = names[k];
        banks.push_back(std::move(bank));
    }
    return instrument_file(path, "gsas-ii-instprm", banks);
}

namespace {
InstrumentFile prm_file(Source& file, bool sample_shifts) {
    const std::string& path = file.path;
    file.grammar = Grammar::python;  // GSAS-II reads the records with float() and int()
    Records records;
    for (std::size_t i = 0; i < file.lines.size(); ++i) {
        const std::string& line = file.lines[i];
        // GSAS-II skips any line holding '#', and reads records by their first twelve characters.
        if (line.find('#') != std::string::npos || line.rfind("INS", 0) != 0) continue;
        const std::string key = line.substr(0, std::min<std::size_t>(12, line.size()));
        if (key.size() < 12) continue;
        if (records.by_key.contains(key)) records.repeated.emplace(key, i);
        else records.by_key[key] = {line.substr(12), i};
    }
    records.check(file, 0);
    const auto* htype = records.find(0, "HTYPE ");
    if (htype == nullptr) file.fail("not a GSAS instrument parameter file: no HTYPE record", 0);
    const auto kind = python_split(htype->first);
    const std::string type = kind.empty() ? std::string() : kind[0];
    if (type.size() < 3 || type[0] != 'P' || (type[1] != 'X' && type[1] != 'N') || (type[2] != 'C' && type[2] != 'T') ||
        (type[1] == 'X' && type[2] == 'T')) {
        file.fail("HTYPE " + type + " is not read (PXC, PNC and PNT are)", htype->second);
    }
    int count = 1;
    if (const auto* bank = records.find(0, "BANK  ")) {
        const Row n = file.numbers(python_split(bank->first), 0, bank->second);
        if (n.size() != 1 || !integer_word(python_split(bank->first)[0], file.grammar) || n[0] < 1 || n[0] > 99) {
            file.fail("BANK is the number of banks", bank->second);
        }
        count = static_cast<int>(n[0]);
    }
    std::vector<Bank> banks;
    for (int k = 1; k <= count; ++k) {
        Bank bank = compose_bank(static_cast<std::size_t>(count), [&] { return prm_bank(file, records, type, k, sample_shifts); });
        // A bank is named by its record number (`INS  1`), a lone one included.
        bank.name = std::to_string(k);
        banks.push_back(std::move(bank));
    }
    return instrument_file(path, "gsas-prm", banks);
}
}  // namespace

InstrumentFile read_gsas_prm(const std::string& path) {
    Source file(path);
    // GSAS's own instrument files start with a line that numbers the columns after the key.
    detail::cut_fixed_records(file, "HTYPE", {"INS", "            1234567890"});
    return prm_file(file, false);
}

namespace detail {
InstrumentFile read_gsas_prm_text(const std::string& path, const std::string& text) {
    Source file(path, text);
    return prm_file(file, true);
}
}  // namespace detail

void write_instprm(const ExperimentBase& experiment, const std::string& path) {
    const PeakBase& peak = experiment.peak;
    const InstrumentBase& instrument = experiment.instrument;
    check_instrument_readable(experiment, path);
    // GSAS-II has no resolution table (I9).
    if (peak.resolution_kind == "table") throw IoError("GSAS-II's .instprm holds no resolution table");
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << "#GSAS-II instrument parameter file; do not add/delete items!\n";
    const auto put = [&](const std::string& key, double value) { out << key << ':' << number(value) << '\n'; };
    if (experiment.effective_beam_mode() == BeamModeEnum::CONSTANT_WAVELENGTH) {
        const std::string type = effective_peak_type(experiment);
        if (type != "cwl_tch_pseudo_voigt" && type != "cwl_tch_pseudo_voigt_fcj") {
            throw IoError("GSAS-II's CW profile is a TCH pseudo-Voigt; this experiment's is " + type);
        }
        if (peak.gauss_law == "two_theta" || peak.lorentz_law == "two_theta") {
            throw IoError("GSAS-II's CW widths are tan θ laws; this experiment has a 2θ polynomial");
        }
        const bool fcj = type == "cwl_tch_pseudo_voigt_fcj";
        if (fcj && held(peak.asym_fcj_1) != held(peak.asym_fcj_2)) {
            throw IoError("GSAS-II's SH/L is two equal apertures; this experiment's S/L and D/L differ");
        }
        const bool xray = experiment.experiment_type.effective_radiation_probe() == RadiationProbeEnum::XRAY;
        const bool doublet = xray && held(instrument.setup_wavelength_2_to_1_ratio) > 0.;
        if (held(instrument.setup_monochromator_twotheta) != 0.) {
            throw IoError("GSAS-II's polarization has no monochromator angle");
        }
        // GSAS-II keeps its displacement and transparency with the sample, not in .instprm.
        if (held(instrument.calib_sample_displacement) != 0. || held(instrument.calib_sample_transparency) != 0.) {
            throw IoError("GSAS-II's .instprm holds no sample displacement or transparency shift; this experiment has one");
        }
        out << "Type:" << (xray ? "PXC" : "PNC") << "\nBank:1.0\n";
        if (doublet) {
            put("Lam1", held(instrument.setup_wavelength));
            put("Lam2", held(instrument.setup_wavelength_2));
            put("I(L2)/I(L1)", held(instrument.setup_wavelength_2_to_1_ratio));
        } else {
            put("Lam", held(instrument.setup_wavelength));
        }
        put("Zero", held(instrument.calib_twotheta_offset));
        put("Polariz.", xray ? 1. - held(instrument.setup_polarization_coefficient) : 0.);
        put("Azimuth", 0.);
        put("U", held(peak.broad_gauss_u) / kGaussian);
        put("V", held(peak.broad_gauss_v) / kGaussian);
        put("W", held(peak.broad_gauss_w) / kGaussian);
        put("X", 100. * held(peak.broad_lorentz_y));
        put("Y", 100. * held(peak.broad_lorentz_x));
        put("Z", 100. * held(peak.broad_lorentz_z));
        put("SH/L", fcj ? held(peak.asym_fcj_1) + held(peak.asym_fcj_2) : 0.);
    } else {
        const std::string type = effective_peak_type(experiment);
        // A Gaussian Jorgensen profile would read back as Jorgensen-Von Dreele, so only that family is written.
        if (type != "tof_jorgensen_von_dreele") {
            throw IoError("GSAS-II's TOF profile is Jorgensen–Von Dreele; this experiment's is " + type);
        }
        if (instrument.calib_d_to_tof_law == "crossover") throw IoError("GSAS-II has no thermal/epithermal crossover");
        if (held(instrument.calib_d_to_tof_reciprocal) != 0.) {
            throw IoError("GSAS-II's difB is not written (it is not read back)");
        }
        if (held(peak.rise_alpha_0) != 0.) throw IoError("GSAS-II's α has no constant term (α₀)");
        const double twotheta = held(instrument.setup_twotheta_bank);
        const double linear = held(instrument.calib_d_to_tof_linear);
        const double sine = std::sin(radians(twotheta) / 2.);
        if (sine <= 0.) throw IoError("the bank's 2θ is 0");
        out << "Type:PNT\nBank:1.0\n";
        // GSAS-II needs a flight path; the one its difC law gives for this difC and bank angle.
        put("fltPath", linear / (kDifcPerMetre * sine));
        put("2-theta", twotheta);
        put("difC", linear);
        put("difA", held(instrument.calib_d_to_tof_quadratic));
        put("difB", 0.);
        put("Zero", held(instrument.calib_d_to_tof_offset));
        put("alpha", held(peak.rise_alpha_1));
        put("beta-0", held(peak.decay_beta_0));
        put("beta-1", held(peak.decay_beta_1));
        put("beta-q", 0.);
        put("sig-0", held(peak.broad_gauss_sigma_0));
        put("sig-1", held(peak.broad_gauss_sigma_1));
        put("sig-2", held(peak.broad_gauss_sigma_2));
        put("sig-q", 0.);
        put("X", held(peak.broad_lorentz_gamma_1));
        put("Y", held(peak.broad_lorentz_gamma_2));
        put("Z", held(peak.broad_lorentz_gamma_0));
        put("Azimuth", 0.);
    }
    write_text(path, out.str());
}

}  // namespace edi
