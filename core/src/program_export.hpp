// SPDX-License-Identifier: BSD-3-Clause
// Steps every export to another program shares: the folder written aside and moved into place, the fit results beside
// the program's file and the notes on what was converted.
#pragma once

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include "edi/model.hpp"

namespace edi::program_export {

// Writes the export into a new folder next to `directory` and moves it there whole, so a refused or failed export
// leaves no folder and an existing one is never written into. `tag` names the staging folder; `main_file` is the file
// returned, inside `directory`.
std::string publish(const std::string& tag, const std::string& directory, const std::string& main_file,
                    const std::function<void(const std::filesystem::path& folder)>& write);

// The last fit's results as fit_results.txt, when the project holds a fit: the program reads only its own file, which
// already holds the fitted values, so the s.u.s and agreement factors would otherwise be lost.
void write_fit_results(const Project& project, const std::filesystem::path& folder, const std::string& main_file,
                       const std::string& program);

// export_notes.txt: what was converted, what the program calculates differently and which checks were not made.
struct Notes {
    std::vector<std::string> converted;
    std::vector<std::string> differences;
    std::vector<std::string> unchecked;
    void write(const std::filesystem::path& folder, const std::string& program, const Project& project) const;
};

// The project with every free flag cleared, for an export with nothing free.
Project all_fixed(const Project& project);

}  // namespace edi::program_export
