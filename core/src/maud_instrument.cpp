// SPDX-License-Identifier: BSD-3-Clause
// MAUD's "Caglioti PV" instrument broadening (ADR-0129). MAUD writes CIF-like text with `#subordinateObject_` markers;
// an instrument starts at `_diffrn_measurement_device` and holds its broadening loops, its radiation and its angular
// calibration. Each is written as `.edi` text and read by edi's own reader, as the other instrument files are.
#include "edi/maud_instrument.hpp"

#include <cctype>
#include <map>
#include <string>
#include <vector>

#include "edi/io.hpp"
#include "instrument_text.hpp"

namespace edi {
namespace {

using namespace instrument_text;

// The items and loop values of one instrument, in file order, with the line each came from.
struct Instrument {
    std::map<std::string, std::vector<std::string>> values;
    std::map<std::string, std::size_t> lines;
    std::size_t start = 0;

    void add(const std::string& tag, const std::string& value, std::size_t line) {
        values[tag].push_back(value);
        lines.emplace(tag, line);
    }
};

// A line's CIF tokens: quoted strings kept whole, a `#` outside quotes ending the line.
std::vector<std::string> tokens(const std::string& line) {
    std::vector<std::string> out;
    std::size_t i = 0;
    while (i < line.size()) {
        const char c = line[i];
        if (c == ' ' || c == '\t') {
            ++i;
        } else if (c == '#') {
            break;
        } else if (c == '\'' || c == '"') {
            const auto end = line.find(c, i + 1);
            out.push_back(line.substr(i + 1, (end == std::string::npos ? line.size() : end) - i - 1));
            i = end == std::string::npos ? line.size() : end + 1;
        } else {
            const auto end = line.find_first_of(" \t", i);
            out.push_back(line.substr(i, (end == std::string::npos ? line.size() : end) - i));
            i = end == std::string::npos ? line.size() : end;
        }
    }
    return out;
}

std::vector<Instrument> instruments(const Source& file) {
    std::vector<Instrument> out;
    bool inside = false;
    std::vector<std::string> loop_tags;
    std::size_t loop_column = 0;
    bool in_loop = false, loop_values = false;
    std::string pending;  // an item tag whose value is on the next line
    for (std::size_t i = 0; i < file.lines.size(); ++i) {
        const std::string& line = file.lines[i];
        if (line.rfind("#end_subordinateObject_Diffraction Instrument", 0) == 0 || line.rfind("data_", 0) == 0) {
            inside = false;
            in_loop = false;
            continue;
        }
        for (const std::string& token : tokens(line)) {
            if (token == "loop_") {
                in_loop = true;
                loop_values = false;
                loop_tags.clear();
                loop_column = 0;
                pending.clear();
                continue;
            }
            if (token.front() == '_' && !(in_loop && loop_values && token.size() > 1 && std::isdigit(token[1]))) {
                if (in_loop && !loop_values) {
                    loop_tags.push_back(token);
                    continue;
                }
                in_loop = false;
                if (token == "_diffrn_measurement_device") {
                    out.push_back({});
                    out.back().start = i;
                    inside = true;
                }
                pending = token;
                continue;
            }
            if (in_loop) {
                loop_values = true;
                if (inside && !loop_tags.empty()) out.back().add(loop_tags[loop_column % loop_tags.size()], token, i);
                ++loop_column;
                continue;
            }
            if (!pending.empty()) {
                if (inside) out.back().add(pending, token, i);
                pending.clear();
            }
        }
    }
    return out;
}

// A MAUD number: a standard uncertainty in brackets is dropped.
double value_of(const Source& file, const std::string& text, std::size_t line) {
    const auto value = parse_number(text.substr(0, text.find('(')));
    if (!value) file.fail("'" + text + "' is not a number", line);
    return *value;
}

Bank maud_bank(const Source& file, const Instrument& instrument) {
    const auto all = [&](const std::string& tag) {
        const auto found = instrument.values.find(tag);
        return found == instrument.values.end() ? std::vector<std::string>{} : found->second;
    };
    const auto line_of = [&](const std::string& tag) {
        const auto found = instrument.lines.find(tag);
        return found == instrument.lines.end() ? instrument.start : found->second;
    };
    const auto numbers = [&](const std::string& tag) {
        Row out;
        for (const auto& text : all(tag)) out.push_back(value_of(file, text, line_of(tag)));
        return out;
    };
    // Coefficients past `keep` must be zero.
    const auto beyond = [&](const std::string& tag, const Row& row, std::size_t keep, const std::string& what) {
        for (std::size_t k = keep; k < row.size(); ++k) {
            if (row[k] != 0.) file.fail(what, line_of(tag));
        }
    };
    for (const auto& model : all("_diffrn_inst_broadening")) {
        if (model != "Caglioti PV") {
            file.fail("MAUD instrument broadening '" + model + "' is not read (Caglioti PV is)",
                      line_of("_diffrn_inst_broadening"));
        }
    }
    std::string probe;
    bool tube = false;
    for (const std::string& tag : {"_diffrn_radiation_type", "_pd_instr_geometry", "_diffrn_measurement_method"}) {
        for (const auto& kind : all(tag)) {
            const std::string text = lower(kind);
            if (text.find("tof") != std::string::npos || text.find("time of flight") != std::string::npos) {
                file.fail("a time-of-flight MAUD instrument is not read (Caglioti PV is constant wavelength)",
                          line_of(tag));
            }
            if (tag != "_diffrn_radiation_type") continue;
            if (text.find("neutron") != std::string::npos) probe = "neutron";
            if (text.find("tube") != std::string::npos) tube = true;
            if (text.find("x-ray") != std::string::npos || text.find("xray") != std::string::npos ||
                text.find("synchrotron") != std::string::npos) {
                probe = "xray";
            }
        }
    }
    const Row caglioti = numbers("_riet_par_caglioti_value");
    if (caglioti.empty()) file.fail("the instrument has no Caglioti loop", instrument.start);
    beyond("_riet_par_caglioti_value", caglioti, 3, "a Caglioti term above the second power is not read");
    const Row mixing = numbers("_riet_par_gaussian_value");
    beyond("_riet_par_gaussian_value", mixing, 2, "a mixing polynomial above degree 1 is not read");
    // MAUD's asymmetry is an exponential tail drawn over the pattern's own points after the peaks are summed; it is
    // off when every coefficient or the truncation angle is zero (InstrumentBroadeningPVCaglioti.computeAsymmetry).
    const auto truncation = all("_riet_par_asymmetry_truncation");
    const double cut = truncation.empty() ? 0.4 : value_of(file, truncation.front(), line_of("_riet_par_asymmetry_truncation"));
    if (cut != 0.) beyond("_riet_par_asymmetry_value", numbers("_riet_par_asymmetry_value"), 0,
                          "MAUD's asymmetry (an exponential tail over the pattern points) is not read");
    for (const auto& [tag, what] : std::vector<std::pair<std::string, std::string>>{
             {"_riet_par_broadening_omega", "ω broadening"},
             {"_riet_par_broadening_chi", "χ broadening"},
             {"_riet_par_broadening_eta", "η (azimuth) broadening"},
             {"_riet_par_broadening_cos_sin_eta", "cos/sin η broadening"},
             {"_riet_par_broadening_cos_sin_eta_theta", "θ cos/sin η broadening"},
             {"_riet_par_broadening_omega_theta", "sin(θ−ω) broadening"},
             {"_riet_par_broadening_texture", "texture broadening"}}) {
        beyond(tag, numbers(tag), 0, "MAUD's " + what + " is not read");
    }
    const Row offset = numbers("_riet_par_2-theta_offset");
    beyond("_riet_par_2-theta_offset", offset, 1, "a 2θ-dependent MAUD offset is not read");
    const Row wavelengths = numbers("_diffrn_radiation_wavelength");
    const Row weights = numbers("_diffrn_radiation_wavelength_wt");
    if (wavelengths.size() > 2) file.fail("more than two wavelengths are not read", line_of("_diffrn_radiation_wavelength"));
    const auto tan = all("_riet_caglioti_d_dep");
    const bool tan_law = tan.empty() || lower(tan.front()) == "true";

    Bank bank;
    bank.line("_experiment_type.sample_form powder");
    bank.line("_experiment_type.beam_mode 'constant wavelength'");
    if (!probe.empty()) bank.line("_experiment_type.radiation_probe " + probe);
    bank.line("_experiment_type.scattering_type bragg");
    bank.line("_peak.type cwl-pseudo-voigt");
    bank.line(std::string("_peak.gauss_law ") + (tan_law ? "tan" : "two_theta"));
    // FWHM² = W + V t + U t² with t = tan θ or 2θ (MAUD: HWHM = √(c₀ + c₁t + c₂t²)/2).
    const auto term = [&](std::size_t k) { return k < caglioti.size() ? caglioti[k] : 0.; };
    bank.item("_peak.broad_gauss_u", term(2));
    bank.item("_peak.broad_gauss_v", term(1));
    bank.item("_peak.broad_gauss_w", term(0));
    bank.item("_peak.mixing_eta_0", mixing.empty() ? 0. : mixing[0]);
    bank.item("_peak.mixing_eta_1", mixing.size() > 1 ? mixing[1] : 0.);
    // An unpolarised tube with an analyser crystal: MAUD's (1 + Pm cos²2θ)/2 with Pm = cos²2θm is edi's K = 1/2
    // (GeometryDiffractometer.polarization at η = 0).
    if (tube) {
        const Row pre = numbers("_pd_instr_2theta_monochr_pre"), post = numbers("_pd_instr_2theta_monochr_post");
        const double before = pre.empty() ? 0. : pre[0], after = post.empty() ? 0. : post[0];
        if (before != 0. && after != 0.) {
            file.fail("monochromators before and after the sample are not read", line_of("_pd_instr_2theta_monochr_pre"));
        }
        bank.item("_instrument.setup_polarization_coefficient", 0.5);
        bank.item("_instrument.setup_monochromator_twotheta", before != 0. ? before : after);
    }
    if (wavelengths.empty()) {
        bank.line("_instrument.setup_wavelength ?");
    } else {
        bank.item("_instrument.setup_wavelength", wavelengths[0]);
        if (wavelengths.size() == 2) {
            if (probe == "neutron") file.fail("a neutron instrument has one wavelength", line_of("_diffrn_radiation_wavelength"));
            const double w1 = weights.size() > 0 ? weights[0] : 1., w2 = weights.size() > 1 ? weights[1] : 0.;
            if (w1 <= 0. || w2 <= 0.) file.fail("the wavelengths need positive weights", line_of("_diffrn_radiation_wavelength_wt"));
            bank.item("_instrument.setup_wavelength_2", wavelengths[1]);
            bank.item("_instrument.setup_wavelength_2_to_1_ratio", w2 / w1);
        }
    }
    // MAUD corrects the measured axis (2θ + c₀, AngularDisalignment.calibrateX), so a peak lies at 2θ_B − c₀; edi's
    // zero moves it to 2θ_B + zero (crysta, FullProf).
    if (offset.empty()) {
        bank.line("_instrument.calib_twotheta_offset 0");
    } else {
        bank.item("_instrument.calib_twotheta_offset", -offset[0]);
    }
    return bank;
}

}  // namespace

bool is_maud_instrument(const std::string& text) { return text.find("_riet_par_caglioti_value") != std::string::npos; }

InstrumentFile read_maud(const std::string& path) {
    Source file(path);
    // MAUD's instrument database writes old Mac line ends.
    std::vector<std::string> lines;
    for (const auto& line : file.lines) {
        std::size_t from = 0;
        for (std::size_t at; (at = line.find('\r', from)) != std::string::npos; from = at + 1) {
            lines.push_back(line.substr(from, at - from));
        }
        lines.push_back(line.substr(from));
    }
    file.lines = std::move(lines);
    std::vector<Instrument> found = instruments(file);
    if (found.empty()) file.fail("no MAUD instrument (_diffrn_measurement_device) in the file", 0);
    std::vector<Bank> banks;
    for (std::size_t k = 0; k < found.size(); ++k) {
        Bank bank = maud_bank(file, found[k]);
        bank.name = found.size() > 1 ? std::to_string(k + 1) : std::string();
        banks.push_back(std::move(bank));
    }
    return instrument_file(path, "maud", banks);
}

}  // namespace edi
