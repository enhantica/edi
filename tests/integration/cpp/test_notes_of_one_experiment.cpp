// SPDX-License-Identifier: BSD-3-Clause
// Uncertainties that edi changes or doubts while it reads an experiment are told once, whether the
// whole project is opened or one experiment is read from its text or its file. The expected notes
// follow from the numbers typed here: one of twelve uncertainties is negative.
#include <doctest/doctest.h>

#include <array>
#include <cstddef>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <system_error>
#include <vector>

#include "edi/io.hpp"
#include "edi/model.hpp"

namespace {

namespace fs = std::filesystem;
using Notes = std::vector<std::string>;

const std::string kStructure =
    "data_iron\n_edi.schema_version 3\n_space_group.name_h_m \"P m -3 m\"\n"
    "_cell.length_a 3.5\n_cell.length_b 3.5\n_cell.length_c 3.5\n"
    "_cell.angle_alpha 90\n_cell.angle_beta 90\n_cell.angle_gamma 90\nloop_\n"
    "_atom_site.id\n_atom_site.type_symbol\n_atom_site.adp_type\n_atom_site.fract_x\n"
    "_atom_site.fract_y\n_atom_site.fract_z\n_atom_site.occupancy\n_atom_site.adp_iso\n"
    "Fe Fe Biso 0 0 0 1 0.5\n";

std::string head(const std::string& form) {
    return "data_bank\n_edi.schema_version 3\n_experiment_type.sample_form " + form +
           "\n_experiment_type.radiation_probe neutron\n_experiment_type.scattering_type bragg\n"
           "_experiment_type.beam_mode \"constant wavelength\"\n"
           "_instrument.setup_wavelength 1.5\n"
           "loop_\n_linked_structure.structure_id\n_linked_structure.scale\niron 1\n";
}

// Twelve points of 100 counts and more, one of them with `odd` for its uncertainty.
std::string powder(const std::string& odd) {
    std::string text =
        head("powder") + "_instrument.calib_twotheta_offset 0\n_peak.type cwl-tch-pseudo-voigt\n"
                         "_peak.broad_gauss_u 0.1\n_peak.broad_gauss_v -0.1\n_peak.broad_gauss_w 0.1\n"
                         "_peak.broad_lorentz_x 0\n_peak.broad_lorentz_y 0.1\n_peak.cutoff_fwhm 12\n"
                         "loop_\n_data.two_theta\n_data.intensity_meas\n_data.intensity_meas_su\n";
    for (int row = 0; row < 12; ++row)
        text += std::to_string(20 + row) + " " + std::to_string(100 + 40 * row) + " " +
                (row == 5 ? odd : std::to_string(10 + row)) + "\n";
    return text;
}

class Folder {
   public:
    Folder() {
        std::random_device random;
        path = fs::temp_directory_path() /
               ("edi-one-experiment-" + std::to_string(random()) + std::to_string(random()));
        for (const char* name : {"structures", "experiments", "analysis", "data"})
            fs::create_directories(path / name);
        write("project.edi", "_edi.schema_version 3\n_metadata.name iron\n");
        write("analysis/analysis.edi", "_edi.schema_version 3\n");
        write("structures/iron.edi", kStructure);
    }
    Folder(const Folder&) = delete;
    Folder& operator=(const Folder&) = delete;
    Folder(Folder&&) = delete;
    Folder& operator=(Folder&&) = delete;
    ~Folder() {
        std::error_code ignored;
        fs::remove_all(path, ignored);
    }
    std::string write(const std::string& name, const std::string& text) const {
        std::ofstream(path / name, std::ios::binary) << text;
        return (path / name).string();
    }
    fs::path path;
};

// What is said about uncertainties.
edi::WarningSink into(Notes& notes) {
    return [&notes](const std::string& note) {
        if (note.find("uncertaint") != std::string::npos) notes.push_back(note);
    };
}

}  // namespace

TEST_CASE("one experiment read alone tells of a changed uncertainty as its project does") {
    for (const std::string odd : {"-3", "15"}) {
        CAPTURE(odd);
        const std::size_t expected = odd == "-3" ? 1 : 0;
        const Folder folder;
        const std::string file = folder.write("experiments/bank.edi", powder(odd));
        Notes project;
        Notes text;
        Notes alone;
        (void)edi::load_project(folder.path.string(), into(project));
        (void)edi::experiment_from_edi_text(powder(odd), "bank.edi", into(text));
        (void)edi::load_experiment_file(file, into(alone));
        CHECK_MESSAGE(project.size() == expected, "Opening the project tells it once");
        REQUIRE_MESSAGE(text.size() == expected, "Reading the text tells it once");
        REQUIRE_MESSAGE(alone.size() == expected, "Reading the file tells it once");
        if (expected == 0) continue;
        CAPTURE(text.front());
        CHECK_MESSAGE(text.front().find("'bank'") != std::string::npos,
                      "The note names the experiment");
        CHECK_MESSAGE(text.front().find("1 of 12") != std::string::npos,
                      "The note gives the number of points");
        CHECK_MESSAGE(alone == project, "The file alone is told of in the project's words");
    }
}

// The reflections of a linked file are read again at every open, so the note comes at each one.
TEST_CASE("a linked reflection file with alike uncertainties is named at every open") {
    for (const bool alike : {true, false}) {
        CAPTURE(alike);
        const Folder folder;
        std::string rows;
        for (int row = 0; row < 40; ++row) {
            std::array<char, 64> line{};
            // Equal uncertainties of 2, or about the square root of the intensity.
            (void)std::snprintf(line.data(), line.size(), "%4d%4d%4d%8.2f%8.2f\n", row / 16 + 1,
                                row / 4 % 4, row % 4, 100.0 + 25.0 * row,
                                alike ? 2.0 : 10.0 + 0.6 * row);
            rows += line.data();
        }
        folder.write("data/iron.hkl", rows + "   0   0   0    0.00    0.00\n");
        folder.write("experiments/bank.edi",
                     head("\"single crystal\"") +
                         "_data_source.file_name iron.hkl\n_data_source.path data/iron.hkl\n");
        for (const int open : {1, 2}) {
            CAPTURE(open);
            Notes notes;
            const edi::Project project = edi::load_project(folder.path.string(), into(notes));
            REQUIRE_MESSAGE(project.experiments.size() == 1, "The experiment is read");
            REQUIRE_MESSAGE(project.experiments.back()->reflections.has_value(),
                            "The linked reflections are read");
            REQUIRE_MESSAGE(notes.size() == (alike ? 1U : 0U), "One note at each open");
            if (!alike) continue;
            CAPTURE(notes.front());
            for (const std::string part : {"'bank'", "iron.hkl", "same uncertainty"})
                CHECK_MESSAGE(notes.front().find(part) != std::string::npos,
                              "The note names the experiment, the file and the reason");
        }
    }
}
