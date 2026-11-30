#pragma once

#include <doctest/doctest.h>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace k_consumers {
inline constexpr auto denominator_diagnostic = "needs a magnetic cell too large to count";

struct Witness {
    std::string name, written, exact;
    int period;
    bool admitted;
    std::string routes;
};

inline std::vector<Witness> cases() {
    std::ifstream in(std::filesystem::path(__FILE__).parent_path() / "k-consumers.tsv");
    REQUIRE_MESSAGE(in.good(), "The shared exact propagation vector table is readable");
    std::vector<Witness> out;
    for (std::string line; std::getline(in, line);) {
        if (line.empty() || line.front() == '#') continue;
        std::istringstream row(line);
        Witness w{};
        std::string expected;
        REQUIRE_MESSAGE(static_cast<bool>(row >> w.name >> w.written >> w.exact >> w.period >>
                                          expected >> w.routes),
                        "Every k table row has an independent value and admission expectation");
        w.admitted = expected == "pass";
        out.push_back(std::move(w));
    }
    REQUIRE_MESSAGE(!out.empty(), "The shared table includes propagation wave witnesses");
    return out;
}

inline std::string file(const Witness& w, bool cif, bool operators, const std::string& k) {
    const bool centred = w.routes == "centred";
    std::string text = "data_period\n";
    if (!cif) text += "_edi.schema_version 3\n";
    text += R"(_cell.length_a 4
_cell.length_b 5
_cell.length_c 6
_cell.angle_alpha 90
_cell.angle_beta 90
_cell.angle_gamma 90
_space_group.name_h_m )";
    text += centred && !operators ? "'I m m m'\n" : "'P 1'\n";
    text += centred
                ? "_parent_space_group.name_H-M_alt 'I m m m'\n_parent_space_group.IT_number 71\n"
                : "_parent_space_group.name_H-M_alt 'P 1'\n_parent_space_group.IT_number 1\n";
    text += "_parent_space_group.child_transform_Pp_abc '";
    text += std::to_string(w.period) + "a,b,c;0,0,0'\n";
    if (operators) {
        text += R"(loop_
_space_group_symop_magn_operation.id
_space_group_symop_magn_operation.xyz
1 x,y,z,+1
loop_
_space_group_symop_magn_centering.id
_space_group_symop_magn_centering.xyz
1 x,y,z,+1
)";
        if (centred) text += "2 x+1/2,y+1/2,z+1/2,-1\n";
    }
    if (!k.empty()) {
        text += "loop_\n_parent_propagation_vector.id\n_parent_propagation_vector.kxkykz\nq " + k +
                '\n';
    }
    text += R"(loop_
_atom_site.id
_atom_site.type_symbol
_atom_site.wyckoff_letter
_atom_site.fract_x
_atom_site.fract_y
_atom_site.fract_z
_atom_site.occupancy
_atom_site.adp_iso
_atom_site.adp_type
Co1 Co a .13 .23 .31 1 .17 Biso
)";
    if (operators) {
        text += R"(loop_
_atom_site_moment.label
_atom_site_moment.crystalaxis_x
_atom_site_moment.crystalaxis_y
_atom_site_moment.crystalaxis_z
Co1 .22 -.31 .43
)";
    }
    if (cif) {
        const std::pair<std::string, std::string> spellings[] = {
            {"_space_group.name_h_m", "_space_group_name_H-M_alt"},
            {"_atom_site.id", "_atom_site_label"},
            {"_atom_site.adp_iso", "_atom_site_B_iso_or_equiv"},
            {"_atom_site.wyckoff_letter", "_atom_site_Wyckoff_symbol"},
            {"_cell.", "_cell_"},
            {"_atom_site.", "_atom_site_"},
        };
        for (const auto& [native, dictionary] : spellings) {
            for (auto pos = text.find(native); pos != std::string::npos;
                 pos = text.find(native, pos + dictionary.size()))
                text.replace(pos, native.size(), dictionary);
        }
    }
    return text;
}

// Presentation may retain the raw spelling or publish its exact reduced form.
inline void check_written(const std::string& stored, const Witness& w) {
    CHECK_MESSAGE((stored == w.written || stored == w.exact),
                  "An admitted row preserves the exact written vector or its reduced fraction");
}
}  // namespace k_consumers
