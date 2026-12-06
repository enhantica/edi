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
    bank.line("_peak.type " + peak_type);
}

// A TCH bank: Gaussian variances (centidegrees²), Lorentzian X (1/cos θ) and Y (tan θ) and Z (centidegrees), the two
// FCJ apertures.
// A Z the file does not give is held at zero, never counted as given (`z_given`).
void cw_widths(Bank& bank, double u, double v, double w, double x, double y, double z, double s_l, double h_l,
               bool z_given) {
    const bool fcj = s_l != 0. || h_l != 0.;
    bank.line(std::string("_peak.type ") + (fcj ? "cwl-tch-pseudo-voigt-fcj" : "cwl-tch-pseudo-voigt"));
    bank.line("_peak.gauss_law tan");
    bank.line("_peak.lorentz_law tan");
    bank.item("_peak.broad_gauss_u", u * kGaussian);
    bank.item("_peak.broad_gauss_v", v * kGaussian);
    bank.item("_peak.broad_gauss_w", w * kGaussian);
    bank.item("_peak.broad_lorentz_x", y / 100.);
    bank.item("_peak.broad_lorentz_y", x / 100.);
    bank.item("_peak.broad_lorentz_z", z / 100., z_given);
    if (fcj) {
        bank.item("_peak.asym_fcj_1", s_l);
        bank.item("_peak.asym_fcj_2", h_l);
    }
}

void sample_terms(Bank& bank) {
    for (const char* tag : {"_peak.broad_gauss_size", "_peak.broad_gauss_strain", "_peak.broad_lorentz_size",
                            "_peak.broad_lorentz_strain"}) {
        bank.item(tag, 0., false);
    }
}

// ---- GSAS-II `.instprm` -----------------------------------------------------------------------------------------

struct Items {
    std::map<std::string, std::string> values;
    std::map<std::string, std::size_t> lines;
    std::string error;  // the first line of the section that does not frame as items: the bank is refused with it
};

Bank instprm_bank(const Source& file, const Items& items, std::size_t at) {
    if (!items.error.empty()) throw IoError(items.error);
    const auto has = [&](const std::string& key) { return items.values.contains(key); };
    const auto line_of = [&](const std::string& key) { return has(key) ? items.lines.at(key) : at; };
    // An item's value, decoded as every reader decodes one; an item named without a value is not given.
    const auto decoded = [&](const std::string& key) {
        if (!items.values.contains(key)) return Decoded{};
        const auto read = decode(items.values.at(key));
        if (!read) file.fail(key + " '" + items.values.at(key) + "' is not a number", line_of(key));
        return *read;
    };
    const auto given = [&](const std::string& key) { return decoded(key).known(); };
    const auto value = [&](const std::string& key, std::optional<double> otherwise = std::nullopt) {
        const Decoded read = decoded(key);
        if (read.known()) return read.number;
        if (otherwise) return *otherwise;
        file.fail("the bank has no number for " + key + (has(key) ? " (its value is missing)" : ""), line_of(key));
    };
    const auto zero = [&](const std::string& key) {
        if (value(key, 0.) != 0.) file.fail("a non-zero " + key + " is not read", line_of(key));
    };
    if (!has("Type")) file.fail("the bank has no Type item", at);
    const std::string type = items.values.at("Type");
    static const std::set<std::string> cw_keys{"Type", "Bank", "Source", "Lam", "Lam1", "Lam2", "I(L2)/I(L1)", "Zero",
                                               "Polariz.", "Azimuth", "U", "V", "W", "X", "Y", "Z", "SH/L",
                                               "Diff-type", "Gonio.radius", "InstrName"};
    static const std::set<std::string> tof_keys{"Type", "Bank", "fltPath", "2-theta", "difC", "difA", "difB", "Zero",
                                                "alpha", "beta-0", "beta-1", "beta-q", "sig-0", "sig-1", "sig-2",
                                                "sig-q", "X", "Y", "Z", "Azimuth", "Diff-type", "InstrName"};
    if (type != "PXC" && type != "PNC" && type != "PNT") {
        file.fail("Type " + type + " is not read (PXC, PNC and PNT are)", line_of("Type"));
    }
    const bool tof = type == "PNT";
    for (const auto& [key, text] : items.values) {
        if (!(tof ? tof_keys : cw_keys).contains(key)) file.fail("unknown " + type + " item " + key, items.lines.at(key));
    }
    Bank bank;
    if (tof) {
        zero("difB");
        zero("beta-q");
        zero("sig-q");
        tof_lines(bank, "tof-jorgensen-von-dreele");
        bank.item("_instrument.setup_twotheta_bank", std::abs(value("2-theta")));
        bank.item("_instrument.calib_d_to_tof_linear", value("difC"));
        // A term the format has no place for, or the file leaves out, is held at zero and never counted as given.
        bank.item("_instrument.calib_d_to_tof_quadratic", value("difA", 0.), given("difA"));
        bank.item("_instrument.calib_d_to_tof_reciprocal", 0., false);
        // The zero is the instrument's in GSAS-II: taken on load, never locked (I7).
        if (given("Zero")) bank.item("_instrument.calib_d_to_tof_offset", value("Zero"));
        // GSAS-II's α is α₁/d alone (GSASIIpwd); edi's α₀ is then 0.
        bank.item("_peak.rise_alpha_0", 0., false);
        bank.item("_peak.rise_alpha_1", value("alpha"));
        bank.item("_peak.decay_beta_0", value("beta-0"));
        bank.item("_peak.decay_beta_1", value("beta-1"));
        bank.item("_peak.broad_gauss_sigma_0", value("sig-0"));
        bank.item("_peak.broad_gauss_sigma_1", value("sig-1"));
        bank.item("_peak.broad_gauss_sigma_2", value("sig-2"));
        bank.item("_peak.broad_lorentz_gamma_0", value("Z", 0.), given("Z"));
        bank.item("_peak.broad_lorentz_gamma_1", value("X"));
        bank.item("_peak.broad_lorentz_gamma_2", value("Y"));
        sample_terms(bank);
        return bank;
    }
    const bool xray = type == "PXC";
    cw_lines(bank, xray ? "xray" : "neutron");
    const double sh_l = value("SH/L");
    if (sh_l < 0.) file.fail("SH/L is negative", line_of("SH/L"));
    // GSAS-II's SH/L is the sum of two equal apertures (edi's `.gpx` import, ADR-0097).
    cw_widths(bank, value("U"), value("V"), value("W"), value("X"), value("Y"), value("Z", 0.), sh_l / 2., sh_l / 2.,
              given("Z"));
    // A doublet is a second wavelength the file gives: `Lam2:?` names none, and the bank reads its one line.
    if (given("Lam2")) {
        if (!xray) file.fail("a neutron bank has one wavelength", line_of("Lam2"));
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
    }
    sample_terms(bank);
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

    const std::pair<std::string, std::size_t>* find(int bank, const std::string& name) const {
        std::ostringstream key;
        key << "INS";
        if (bank == 0) {
            key << "   ";
        } else {
            key.width(3);
            key << bank;
        }
        key << name;
        const auto found = by_key.find(key.str());
        return found == by_key.end() ? nullptr : &found->second;
    }
};

std::string field(const std::string& text, std::size_t from, std::size_t to) {
    if (from >= text.size()) return {};
    std::string part = text.substr(from, to - from);
    const auto first = part.find_first_not_of(' ');
    if (first == std::string::npos) return {};
    return part.substr(first, part.find_last_not_of(' ') - first + 1);
}

// The coefficients of the bank's first profile set (`PRCF  ` or `PRCF1 `, as GSAS-II reads it).
std::pair<int, Row> profile(const Source& file, const Records& records, int bank, std::size_t at) {
    const auto* header = records.find(bank, "PRCF  ");
    std::string set = " ";
    if (header == nullptr) {
        header = records.find(bank, "PRCF1 ");
        set = "1";
    }
    if (header == nullptr) file.fail("bank " + std::to_string(bank) + " has no PRCF profile", at);
    const auto head = words(header->first);
    if (head.size() < 2) file.fail("a PRCF record is the profile type, its number of terms and the cut-off", header->second);
    // Type, count and cut-off, each a number; nothing else on the record.
    if (head.size() > 3) file.fail("a PRCF record is the profile type, its number of terms and the cut-off", header->second);
    const Row numbers = file.numbers(head, 0, header->second);
    // Whole numbers in range before either is converted.
    if (!(numbers[0] >= 1. && numbers[0] <= 99. && numbers[0] == std::floor(numbers[0])) ||
        !(numbers[1] >= 1. && numbers[1] <= 99. && numbers[1] == std::floor(numbers[1]))) {
        file.fail("a PRCF record is the profile type, its number of terms and the cut-off", header->second);
    }
    const int type = static_cast<int>(numbers[0]);
    const auto terms = static_cast<std::size_t>(numbers[1]);
    Row out;
    for (int k = 1; out.size() < terms; ++k) {
        const auto* line = records.find(bank, "PRCF" + set + std::to_string(k));
        if (line == nullptr) {
            file.fail("profile " + std::to_string(type) + " of bank " + std::to_string(bank) + " states " +
                          std::to_string(terms) + " terms and holds " + std::to_string(out.size()),
                      header->second);
        }
        // Some files label each coefficient (`GU 1.163 GV -0.126`): then every value follows its label, and a word
        // that is neither is refused, never skipped.
        const auto line_words = words(line->first);
        const bool labelled = !line_words.empty() && std::isalpha(static_cast<unsigned char>(line_words.front().front()));
        std::vector<std::string> fields;
        for (std::size_t w = 0; w < line_words.size(); ++w) {
            if (labelled && w % 2 == 0) {
                if (!std::isalpha(static_cast<unsigned char>(line_words[w].front()))) {
                    file.fail("'" + line_words[w] + "' stands where a PRCF label is", line->second);
                }
                continue;
            }
            fields.push_back(line_words[w]);
        }
        if (labelled && line_words.size() % 2 != 0) file.fail("the PRCF label " + line_words.back() + " has no value", line->second);
        const Row values = file.numbers(fields, 0, line->second);
        out.insert(out.end(), values.begin(), values.end());
    }
    // A record's last line may pad its row: past the stated count only zeros.
    for (std::size_t k = terms; k < out.size(); ++k) {
        if (out[k] != 0.) {
            file.fail("profile " + std::to_string(type) + " of bank " + std::to_string(bank) + " states " +
                          std::to_string(terms) + " terms and holds a non-zero term " + std::to_string(k + 1),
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

Bank prm_bank(const Source& file, const Records& records, const std::string& htype, int index) {
    const auto* icons = records.find(index, " ICONS");
    if (icons == nullptr) file.fail("bank " + std::to_string(index) + " has no ICONS record", 0);
    records.check(file, index);
    const std::size_t at = icons->second;
    Bank bank;
    const auto [type, terms] = profile(file, records, index, at);
    // A fixed-width field, decoded as every reader decodes a value: blank is absent, never 0.
    const auto decoded_at = [&](const std::string& text) {
        const auto value = decode(text);
        if (!value) file.fail("'" + text + "' is not a number", at);
        return *value;
    };
    const auto number_at = [&](const std::string& text) {
        const Decoded value = decoded_at(text);
        return value.known() ? value.number : 0.;
    };
    if (htype[2] == 'T') {
        // ICONS: DIFC DIFA ZERO [DIFB].
        const Row calibration = file.numbers(words(icons->first), 0, at);
        if (calibration.size() < 3) file.fail("a TOF ICONS record is DIFC, DIFA and ZERO", at);
        if (calibration.size() > 3 && calibration[3] != 0.) file.fail("a non-zero DIFB is not read", at);
        const auto* bnkpar = records.find(index, "BNKPAR");
        if (bnkpar == nullptr) file.fail("bank " + std::to_string(index) + " has no BNKPAR record", at);
        const Row geometry = file.numbers(words(bnkpar->first), 0, bnkpar->second);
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
        tof_lines(bank, type == 1 ? "tof-jorgensen" : "tof-jorgensen-von-dreele");
        bank.item("_instrument.setup_twotheta_bank", std::abs(geometry[1]));
        bank.item("_instrument.calib_d_to_tof_linear", calibration[0]);
        bank.item("_instrument.calib_d_to_tof_quadratic", calibration[1]);
        bank.item("_instrument.calib_d_to_tof_reciprocal", 0., false);
        bank.item("_instrument.calib_d_to_tof_offset", calibration[2]);
        const std::size_t s = type == 1 ? 4 : 3;
        bank.item("_peak.rise_alpha_0", type == 1 ? terms[0] : 0., type == 1);
        bank.item("_peak.rise_alpha_1", type == 1 ? terms[1] : terms[0]);
        bank.item("_peak.decay_beta_0", terms[s - 2]);
        bank.item("_peak.decay_beta_1", terms[s - 1]);
        bank.item("_peak.broad_gauss_sigma_0", terms[s]);
        bank.item("_peak.broad_gauss_sigma_1", terms[s + 1]);
        bank.item("_peak.broad_gauss_sigma_2", terms[s + 2]);
        if (type == 3) {
            bank.item("_peak.broad_lorentz_gamma_0", terms[6]);
            bank.item("_peak.broad_lorentz_gamma_1", terms[7]);
            bank.item("_peak.broad_lorentz_gamma_2", terms[8]);
        }
        sample_terms(bank);
        return bank;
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
    if (lam2 != 0. && lam2 != lam1) {
        if (!xray) file.fail("a neutron bank has one wavelength", at);
        if (kratio <= 0.) file.fail("a second wavelength needs its KRATIO", at);
        bank.item("_instrument.setup_wavelength", lam1);
        bank.item("_instrument.setup_wavelength_2", lam2);
        bank.item("_instrument.setup_wavelength_2_to_1_ratio", kratio);
    } else {
        bank.item("_instrument.setup_wavelength", lam1);
    }
    // A blank ZERO leaves the experiment's own (an offset); ICONS gives it in centidegrees.
    if (zero.known()) bank.item("_instrument.calib_twotheta_offset", zero.number / 100.);
    if (xray) {
        if (ipola != 0.) file.fail("IPOLA " + number(ipola) + " is not read (0, a polarization fraction, is)", at);
        double azimuth = 0.;
        if (const auto* detazm = records.find(index, "DETAZM")) {
            const Row a = file.numbers(words(detazm->first), 0, detazm->second);
            if (!a.empty()) azimuth = a[0];
        }
        // A blank POLA states no polarization; GSAS states no monochromator angle (setup items).
        if (pola.known()) {
            bank.item("_instrument.setup_polarization_coefficient", polarization_coefficient(pola.number, azimuth));
        }
    }
    sample_terms(bank);
    return bank;
}

}  // namespace

namespace {
// A bank number, from a `#Bank n:` header or a Bank item alike, read by one grammar: a decimal number (sign, digits,
// fraction, exponent) whose exact value is a whole number, named by its plain decimal (`+2`, `0002`, `2.0` and `2e0`
// are bank 2). It is never rounded through a double, so `2.00000000000000001` is no bank and a number of any length
// keeps its identity. GSAS-II writes `int(bank)` in a header and the instrument's Bank value as an item.
std::optional<std::string> bank_number(std::string_view text) {
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front()))) text.remove_prefix(1);
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back()))) text.remove_suffix(1);
    std::size_t at = 0;
    const bool negative = at < text.size() && text[at] == '-';
    if (at < text.size() && (text[at] == '+' || text[at] == '-')) ++at;
    const auto digits = [&] {
        const std::size_t from = at;
        while (at < text.size() && std::isdigit(static_cast<unsigned char>(text[at]))) ++at;
        return std::string(text.substr(from, at - from));
    };
    const std::string whole = digits();
    std::string fraction;
    if (at < text.size() && text[at] == '.') {
        ++at;
        fraction = digits();
    }
    if (whole.empty() && fraction.empty()) return std::nullopt;
    long long exponent = 0;
    if (at < text.size() && (text[at] == 'e' || text[at] == 'E')) {
        ++at;
        const bool down = at < text.size() && text[at] == '-';
        if (at < text.size() && (text[at] == '+' || text[at] == '-')) ++at;
        const std::string power = digits();
        // A bank number is short: an exponent past a few digits is no bank anyone wrote.
        if (power.empty() || power.size() > 4) return std::nullopt;
        exponent = down ? -std::stoll(power) : std::stoll(power);
    }
    if (at != text.size()) return std::nullopt;
    std::string mantissa = whole + fraction;
    exponent -= static_cast<long long>(fraction.size());
    if (exponent >= 0) {
        mantissa.append(static_cast<std::size_t>(exponent), '0');
    } else {
        const std::size_t cut = static_cast<std::size_t>(-exponent);
        const std::size_t keep = cut >= mantissa.size() ? 0 : mantissa.size() - cut;
        if (mantissa.find_first_not_of('0', keep) != std::string::npos) return std::nullopt;
        mantissa.resize(keep);
    }
    const std::size_t lead = mantissa.find_first_not_of('0');
    if (lead == std::string::npos) return std::string("0");
    return (negative ? "-" : "") + mantissa.substr(lead);
}
}  // namespace

InstrumentFile read_instprm(const std::string& path) {
    Source file(path);
    if (file.lines.empty() || file.lines.front().find("GSAS-II") == std::string::npos) {
        file.fail("not a GSAS-II instrument parameter file", 0);
    }
    std::vector<std::pair<Items, std::size_t>> sections;
    std::vector<std::string> names;
    bool banked = false;
    std::string open_quote;  // the triple quote of a multi-line item still open: its lines are its value, never a header
    for (std::size_t i = 0; i < file.lines.size(); ++i) {
        const std::string& raw = file.lines[i];
        if (!open_quote.empty()) {
            std::size_t count = 0;
            for (std::size_t at = raw.find(open_quote); at != std::string::npos; at = raw.find(open_quote, at + 3)) ++count;
            if (count % 2 == 1) open_quote.clear();
            continue;
        }
        if (raw.empty()) continue;
        if (raw.front() == '#') {
            // GSAS-II takes any comment naming Bank as a bank header, its number the second word before the colon
            // (`int(S.split(':')[0].split()[1])`). So such a line is a valid header, or the file's error: never a
            // comment that leaves the records below it to the bank before.
            if (raw.find("Bank") == std::string::npos) continue;
            std::istringstream words(raw.substr(0, raw.find(':')));
            std::string first, second;
            words >> first >> second;
            const auto number = bank_number(second);
            if (!number) file.fail("a bank header without a bank number: " + raw, i);
            banked = true;
            names.push_back(*number);
            sections.push_back({{}, i});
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
        for (const std::string quote : {"\"\"\"", "'''"}) {
            std::size_t count = 0;
            for (std::size_t at = raw.find(quote); at != std::string::npos; at = raw.find(quote, at + 3)) ++count;
            if (count % 2 == 1) open_quote = quote;
        }
        if (raw.find("\"\"\"") != std::string::npos || raw.find("'''") != std::string::npos) {
            refuse("a multi-line item (a pdabc look-up table) is not read");
            continue;
        }
        // GSAS-II drops every space and splits on ';' (GSASIIfiles.ReadInstprm).
        std::string line;
        for (char c : raw) {
            if (c != ' ' && c != '\t') line += c;
        }
        std::istringstream parts(line);
        for (std::string part; std::getline(parts, part, ';');) {
            if (part.empty()) continue;
            const auto colon = part.find(':');
            if (colon == std::string::npos) {
                refuse("an item is name:value");
                break;
            }
            const std::string key = part.substr(0, colon);
            if (items.values.contains(key)) {
                refuse("a repeated item " + key);
                break;
            }
            items.values[key] = part.substr(colon + 1);
            items.lines[key] = i;
        }
    }
    if (!open_quote.empty()) {
        if (!banked) file.fail("a multi-line item does not close", file.lines.size() - 1);
        if (sections.back().first.error.empty())
            sections.back().first.error = file.path + ": a multi-line item does not close";
    }
    if (banked && !names.empty() && names.front().empty()) file.fail("an item outside a #Bank section", 0);
    if (sections.empty()) file.fail("the file holds no items", 0);
    // A Bank item, when given, is a bank number: in a section it must be the header's, and in a file without
    // sections it names the file's one bank (GSAS-II writes it so). Anything else is the bank's error.
    for (std::size_t k = 0; k < sections.size(); ++k) {
        Items& items = sections[k].first;
        const auto found = items.values.find("Bank");
        if (found == items.values.end() || !items.error.empty()) continue;
        const std::string at = file.path + ":" + std::to_string(items.lines.at("Bank") + 1) + ": ";
        const auto number = bank_number(found->second);
        if (!number) {
            items.error = at + "the Bank item " + found->second + " is not a bank number";
            if (!banked) file.fail("the Bank item " + found->second + " is not a bank number", items.lines.at("Bank"));
            continue;
        }
        if (!banked) {
            names[k] = *number;
        } else if (*number != names[k]) {
            items.error = at + "the Bank item " + found->second + " is not the section's #Bank " + names[k];
        }
    }
    std::vector<Bank> banks;
    for (std::size_t k = 0; k < sections.size(); ++k) {
        Bank bank = compose_bank(sections.size(), [&] { return instprm_bank(file, sections[k].first, sections[k].second); });
        // A bank keeps the number its header or its Bank item declares, a lone one included.
        bank.name = names[k];
        banks.push_back(std::move(bank));
    }
    return instrument_file(path, "gsas-ii-instprm", banks);
}

InstrumentFile read_gsas_prm(const std::string& path) {
    Source file(path);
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
    const auto kind = words(htype->first);
    const std::string type = kind.empty() ? std::string() : kind[0];
    if (type.size() < 3 || type[0] != 'P' || (type[1] != 'X' && type[1] != 'N') || (type[2] != 'C' && type[2] != 'T') ||
        (type[1] == 'X' && type[2] == 'T')) {
        file.fail("HTYPE " + type + " is not read (PXC, PNC and PNT are)", htype->second);
    }
    int count = 1;
    if (const auto* bank = records.find(0, "BANK  ")) {
        const Row n = file.numbers(words(bank->first), 0, bank->second);
        if (n.size() != 1 || n[0] < 1 || n[0] != std::floor(n[0]) || n[0] > 99) {
            file.fail("BANK is the number of banks", bank->second);
        }
        count = static_cast<int>(n[0]);
    }
    std::vector<Bank> banks;
    for (int k = 1; k <= count; ++k) {
        Bank bank = compose_bank(count, [&] { return prm_bank(file, records, type, k); });
        // A bank is named by its record number (`INS  1`), a lone one included.
        bank.name = std::to_string(k);
        banks.push_back(std::move(bank));
    }
    return instrument_file(path, "gsas-prm", banks);
}

void write_instprm(const ExperimentBase& experiment, const std::string& path) {
    const PeakBase& peak = experiment.peak;
    const InstrumentBase& instrument = experiment.instrument;
    // GSAS-II has no resolution table (I9).
    if (peak.resolution_kind == "table") throw IoError("GSAS-II's .instprm holds no resolution table");
    std::ostringstream out;
    out << "#GSAS-II instrument parameter file; do not add/delete items!\n";
    const auto put = [&](const std::string& key, double value) { out << key << ':' << number(value) << '\n'; };
    if (experiment.effective_beam_mode() == BeamModeEnum::CONSTANT_WAVELENGTH) {
        const std::string type = effective_peak_type(experiment);
        if (type != "cwl-tch-pseudo-voigt" && type != "cwl-tch-pseudo-voigt-fcj") {
            throw IoError("GSAS-II's CW profile is a TCH pseudo-Voigt; this experiment's is " + type);
        }
        if (peak.gauss_law == "two_theta" || peak.lorentz_law == "two_theta") {
            throw IoError("GSAS-II's CW widths are tan θ laws; this experiment has a 2θ polynomial");
        }
        const bool fcj = type == "cwl-tch-pseudo-voigt-fcj";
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
        if (type != "tof-jorgensen-von-dreele") {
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
