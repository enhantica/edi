// SPDX-License-Identifier: BSD-3-Clause
// Steps every export to another program shares: the folder written aside and moved into place, the fit results beside
// the program's file and the notes on what was converted.
#pragma once

#include <filesystem>
#include <fstream>
#include <utility>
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

// A text file written with LF line ends and the C locale, whatever the platform's.
std::ofstream text_file(const std::filesystem::path& path);

// One pattern's fitted range. Each run of excluded points is written with its ends halfway to the kept points beside
// it, so whether a program keeps or drops a range end cannot matter; a run at an end of the pattern moves the limit.
struct FittedRange {
    double low = 0.;
    double high = 0.;
    std::size_t first = 0;  // first and last kept point
    std::size_t last = 0;
    std::vector<std::pair<double, double>> excluded;  // the inner runs
};
FittedRange fitted_range(const std::vector<double>& x, const BraggPdExperiment& experiment,
                         const std::string& program);

// A polynomial or Chebyshev background as the Chebyshev series on [a, b]: the same polynomial in another basis, so
// the change is exact and keeps the free directions. Every term is free or none is.
struct ChebyshevSeries {
    std::vector<double> coefficients;
    bool free = false;
};
ChebyshevSeries chebyshev_background(const BraggPdExperiment& experiment, double a, double b,
                                     const std::string& program);
// A Chebyshev series on [a, b] as a power series in x itself, Σ cₖ xᵏ.
std::vector<double> chebyshev_as_power(const std::vector<double>& coefficients, double a, double b);
// The points the experiment's excluded regions leave out, both ends of a region included.
std::vector<bool> excluded_points(const std::vector<double>& x, const BraggPdExperiment& experiment);
// A line-segment background on the points x: straight between the anchors, and the end heights held beyond them, as
// EasyDiffraction holds them.
std::vector<double> segment_curve(const BraggPdExperiment& experiment, const std::vector<double>& x,
                                  const std::string& program);
// The Chebyshev series on [a, b] with `terms` terms closest to y at the kept points, each point weighted by 1/σ.
std::vector<double> chebyshev_fit(const std::vector<double>& x, const std::vector<double>& y,
                                  const std::vector<double>& sigma, const std::vector<bool>& kept, double a, double b,
                                  std::size_t terms);

// An ion as GSAS-II and TOPAS name it: Pb2+ is Pb+2.
std::string ion_name(const std::string& symbol);

}  // namespace edi::program_export
