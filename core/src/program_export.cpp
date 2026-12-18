// SPDX-License-Identifier: BSD-3-Clause
#include "program_export.hpp"

#include <cmath>
#include <format>
#include <fstream>
#include <locale>

#include "edi/io.hpp"
#include "edi/parameter_walk.hpp"
#include "edi/project_archive.hpp"
#include "edi/su_text.hpp"

namespace edi::program_export {
namespace fs = std::filesystem;

namespace {

std::ofstream text_file(const fs::path& path) {
    // Binary, so a line ends in LF on every platform.
    std::ofstream out(path, std::ios::binary);
    if (!out) throw IoError("cannot write " + path.string());
    out.imbue(std::locale::classic());
    out.exceptions(std::ios::badbit | std::ios::failbit);
    return out;
}

std::string title(const Project& project) {
    return project.metadata.title.empty() ? project.metadata.name : project.metadata.title;
}

}  // namespace

std::string publish(const std::string& tag, const std::string& directory, const std::string& main_file,
                    const std::function<void(const fs::path& folder)>& write) {
    const auto destination = fs::absolute(directory).lexically_normal();
    if (destination.filename().empty() || fs::exists(destination)) {
        throw IoError(tag + " export: choose a new output directory");
    }
    const auto stage = detail::fresh_archive_directory_at(tag, destination.parent_path().string());
    try {
        const auto output = fs::path(stage) / "export";
        fs::create_directory(output);
        write(output);
        detail::publish_fresh_project_path(output.string(), destination.string());
        remove_archive_directory(stage);
    } catch (...) {
        remove_archive_directory(stage);
        throw;
    }
    return (destination / main_file).string();
}

void write_fit_results(const Project& source, const fs::path& folder, const std::string& main_file,
                       const std::string& program) {
    const auto& fit = source.fit_result;
    if (!fit.held()) {
        return;
    }
    auto project = source;  // parameter_entries hands out pointers into the project it walks
    auto out = text_file(folder / "fit_results.txt");
    const auto number = [](double x) { return std::format("{:.6g}", x); };
    const auto percent = [](double x) { return std::format("{:.2f} %", 100. * x); };
    out << "EasyDiffraction fit results: " << title(project) << "\n"
        << "The fitted values are in " << main_file << "; " << program << " does not read this file.\n\n"
        << "Fit: " << (fit.exit_reason.empty() ? std::string(fit.success ? "done" : "not converged") : fit.exit_reason)
        << ", " << fit.iterations << " iterations, " << fit.n_free_parameters << " free parameters, "
        << fit.n_data_points << " points\n";
    if (fit.reduced_chi_square) out << "Reduced chi-square: " << number(*fit.reduced_chi_square) << "\n";
    if (fit.prof_wr_factor) out << "Rwp: " << percent(*fit.prof_wr_factor) << "\n";
    if (fit.prof_r_factor) out << "Rp: " << percent(*fit.prof_r_factor) << "\n";
    if (fit.prof_wr_expected) out << "Rexp: " << percent(*fit.prof_wr_expected) << "\n";
    for (const auto& experiment : project.experiments) {
        if (!experiment->fit_share_held()) {
            continue;
        }
        out << "Experiment " << experiment->name.value() << ":";
        if (experiment->fit_prof_wr_factor) out << " Rwp " << percent(*experiment->fit_prof_wr_factor);
        if (experiment->fit_prof_r_factor) out << ", Rp " << percent(*experiment->fit_prof_r_factor);
        if (experiment->fit_n_data_points) out << ", " << *experiment->fit_n_data_points << " points";
        out << "\n";
    }
    out << "\nFree parameters, value(s.u.):\n";
    for (const auto& entry : parameter_entries(project)) {
        const auto& parameter = *entry.parameter;
        if (!parameter.free.get()) {
            continue;
        }
        const auto su = parameter.uncertainty.get();
        const double value = parameter.value.get();
        out << entry.block_name << " " << entry.path << " "
            << (su && std::isfinite(*su) && *su > 0. && std::isfinite(value) ? value_su_text(value, *su, project.su_rule)
                                                                              : number(value))
            << "\n";
    }
}

void Notes::write(const fs::path& folder, const std::string& program, const Project& project) const {
    auto out = text_file(folder / "export_notes.txt");
    out << "EasyDiffraction export to " << program << ": " << title(project) << "\n";
    const auto section = [&](const char* heading, const std::vector<std::string>& lines) {
        out << "\n" << heading << "\n";
        if (lines.empty()) out << "- nothing\n";
        for (const auto& line : lines) out << "- " << line << "\n";
    };
    section("Converted:", converted);
    section(("Calculated differently in " + program + ":").c_str(), differences);
    section("Not checked:", unchecked);
}

Project all_fixed(const Project& source) {
    auto project = source;
    for (const auto& entry : parameter_entries(project)) {
        if (entry.parameter->free.get()) entry.parameter->free = false;
    }
    return project;
}

}  // namespace edi::program_export
