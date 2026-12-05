// SPDX-License-Identifier: BSD-3-Clause
#include "fullprof_broadening.hpp"

#include <numbers>

namespace edi::fullprof_broadening {

std::vector<std::vector<std::string>> harmonic_lines(int size_model) {
    // FullProf manual, POWDER DATA III, LINE 36.
    switch (size_model) {
        case 15: return {{"Y00", "Y22+", "Y22-", "Y20", "Y44+", "Y44-"}, {"Y42+", "Y42-", "Y40"}};
        case 16: return {{"Y00", "Y20", "Y40", "Y43-", "Y60", "Y63-"}, {"Y66+"}};
        case 17: return {{"K00", "K41", "K61", "K62", "K81"}};
        case 18: return {{"Y00", "Y20", "Y22+", "Y40", "Y42+", "Y44+"}};
        case 19: return {{"Y00", "Y20", "Y40", "Y60", "Y66+", "Y66-"}};
        case 20: return {{"Y00", "Y20", "Y40", "Y43-", "Y43+"}};
        case 21: return {{"Y00", "Y20", "Y40", "Y44+", "Y44-", "Y60"}, {"Y64+", "Y64-"}};
        case 22: return {{"Y00", "Y20", "Y21+", "Y21-", "Y22+", "Y22-"}};
        default: return {};
    }
}

int harmonic_size_model(const std::string& laue_class) {
    if (laue_class == "2/m") return 15;
    if (laue_class == "-3m1") return 16;
    if (laue_class == "m-3" || laue_class == "m-3m") return 17;
    if (laue_class == "mmm") return 18;
    if (laue_class == "6/m" || laue_class == "6/mmm") return 19;
    if (laue_class == "-3") return 20;
    if (laue_class == "4/m" || laue_class == "4/mmm") return 21;
    if (laue_class == "-1") return 22;
    return 0;
}

double width_per_breadth(bool tof, double lambda_or_dtt1) {
    return tof ? 2e-3 / std::numbers::pi * lambda_or_dtt1 : 0.03647562611 * lambda_or_dtt1;
}

}  // namespace edi::fullprof_broadening
