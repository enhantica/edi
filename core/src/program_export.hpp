// SPDX-License-Identifier: BSD-3-Clause
// Steps every export to another program shares: the folder written aside and moved into place, the fit results beside
// the program's file and the notes on what was converted.
#pragma once

#include <array>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "edi/model.hpp"
#include "fullprof_project_io.hpp"

namespace edi::program_export {

// The file kinds an export can hold, {".pcr", ".dat"}, by its `tag`: what the Save project as menu shows and what
// `publish` lets through. The notes and fit results beside them are not listed.
const std::vector<std::string>& file_kinds(const std::string& tag);

// Writes the export into a private folder next to `directory` and moves it there whole, so a refused or failed export
// leaves no folder and an existing one is never touched. A file of a kind `tag` does not list is refused before the
// move. `tag` also names the private folder; `main_file` is the file returned, inside `directory`. Every exporter
// publishes here, so a project whose values are of a fit that ended not physical is refused here too: the program would
// take them for a good fit's (ADR-0154). The folder takes the permissions of the project's own (ADR-0137).
std::string publish(const Project& project, const std::string& tag, const std::string& directory,
                    const std::string& main_file, const std::function<void(const std::filesystem::path& folder)>& write);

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

// The copy an exporter writes when its program shows EasyDiffraction's own values: the constrained values and the
// automatic backgrounds are brought up to date, as the next calculation would. FullProf and cryspy exports write the
// project as it stands instead.
Project up_to_date(const Project& project, const std::string& program);

// Drops the points that were not measured, which another program would take for measured ones (ADR-0126 §5). One inside
// a region of the user's stays, as the region is written with it, unless it has no d-spacing, as in a time-of-flight file
// padded from before the calibration's offset. up_to_date does this for its exporters.
void drop_unmeasured_points(Project& project);

// Rewrites the β tensors as U, β/(2π² a*ᵢ a*ⱼ), component by component, so each free direction
// stays; `notes` says so. A tensor that cannot keep its meaning is refused: a fixed one whose cell moves, or one in a
// constraint of the project's own. `active_structures_only` leaves out the phases that take no part in the export.
void beta_tensors_to_u(Project& project, const std::string& program, bool active_structures_only, Notes& notes);

// A text file written with LF line ends and the C locale, whatever the platform's.
std::ofstream text_file(const std::filesystem::path& path);

// The enabled link of a structure in an experiment, or null: a disabled or missing one takes no part in the pattern.
const LinkedStructure* link_for(const BraggPdExperiment& experiment, const Structure& structure);
// Whether an enabled link of any experiment uses the structure.
bool active(const Project& project, const Structure& structure);
// Whether a phase of the pattern has preferred orientation.
bool textured(const BraggPdExperiment& experiment);

// Refuses a phase with fixed peak coefficients of its own; `reason` says what the export writes instead.
void refuse_own_profile(const BraggPdExperiment& experiment, const LinkedStructure& link, const std::string& program,
                        const std::string& reason);

// The setting a program writes after the space-group symbol: 1 or 2 where the group has two origins, H or R for a
// rhombohedral group's axes, nothing otherwise. A code of 1 alone is no origin choice: most groups have one origin.
std::string setting_mark(const Structure& structure);

// How a project's values move together, for every writer to ask before it writes a constant or leaves a term out: a
// value moves when it is free or follows a free one. `symmetry` counts the ties symmetry makes as well. The values of
// phases that take no part in the export are left out, the structures' own only with `active_structures_only`.
class Ties {
public:
    Ties(Project& project, std::string program, bool symmetry, bool active_structures_only);

    bool moves(const Parameter& p) const { return p.free.get() || index_.contains(&p); }
    bool moves(const OptionalParameter& p) const { return p && moves(*p); }
    // Not 0, or moving: a term that changes the pattern or can.
    bool engaged(const Parameter& p) const { return p.value.get() != 0. || moves(p); }
    bool engaged(const OptionalParameter& p) const { return p && engaged(*p); }
    // The relation a value follows, or null.
    const detail::RelationDirection* tie(const Parameter& p) const {
        const auto found = index_.find(&p);
        return found == index_.end() ? nullptr : &relations_[found->second];
    }
    // What a follower adds to slope × its source, or 0 where the two agree to rounding. Compared with the two values
    // themselves: an offset that is small as a number can still be a large part of a small scale.
    static double offset(const detail::RelationDirection& relation);
    // Following another value, or followed by one.
    bool tied(const Parameter& p) const { return index_.contains(&p) || leads_.contains(&p); }

    // Refuses the project when a moving value is not `placed` in the export.
    void require_placed(Project& project, const std::string& where,
                        const std::function<bool(const Parameter&)>& placed) const;

protected:
    std::vector<detail::RelationDirection> relations_;

private:
    std::string program_;
    std::set<const Parameter*> idle_;
    std::map<const Parameter*, std::size_t> index_;
    std::set<const Parameter*> leads_;
};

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
// the change is exact and keeps the free directions. Every term is free or none is, and none is tied. A series already
// on [a, b] is returned as it is.
struct ChebyshevSeries {
    std::vector<double> coefficients;
    // How far the change of basis can have rounded each one, from the terms mixed into it; 0 where none was.
    std::vector<double> rounding;
    bool free = false;
};
ChebyshevSeries chebyshev_background(const BraggPdExperiment& experiment, double a, double b, const Ties& ties,
                                     const std::string& program);
// A Chebyshev series on [a, b] as a power series in x itself, Σ cₖ xᵏ.
std::vector<double> chebyshev_as_power(const std::vector<double>& coefficients, double a, double b);
// The points the experiment's excluded regions leave out, both ends of a region included.
std::vector<bool> excluded_points(const std::vector<double>& x, const BraggPdExperiment& experiment);
// The measured s.u.s as a program's data file takes them: an excluded point that was not measured has 1 for its zero.
std::vector<double> written_sigma(const std::vector<double>& x, const BraggPdExperiment& experiment);
// A line-segment background on the points x: straight between the anchors, and the end heights held beyond them, as
// EasyDiffraction holds them.
std::vector<double> segment_curve(const BraggPdExperiment& experiment, const std::vector<double>& x,
                                  const std::string& program);
// The Chebyshev series on [a, b] with `terms` terms closest to y at the kept points, each point weighted by 1/σ.
std::vector<double> chebyshev_fit(const std::vector<double>& x, const std::vector<double>& y,
                                  const std::vector<double>& sigma, const std::vector<bool>& kept, double a, double b,
                                  std::size_t terms);

// A fixed line-segment background as the Chebyshev series on [x.front(), x.back()] with the fewest terms, at most 24,
// that stays within 0.5 σ rms and 3 σ at every kept point. `as_written` gives the curve of a series as the program will
// evaluate what the file holds. Free heights are refused: a polynomial would refine along other directions.
struct SegmentSeries {
    std::vector<double> coefficients;
    std::string difference;  // "0.12 σ rms and at most 0.8 σ", for the notes
};
using Curve = std::function<double(double x)>;
SegmentSeries segment_series(const BraggPdExperiment& experiment, const std::vector<double>& x,
                             const std::vector<double>& sigma, const std::vector<bool>& kept, const Ties& ties,
                             const std::string& program, bool fixed_export,
                             const std::function<Curve(const std::vector<double>& coefficients)>& as_written);

// Refuses an atom `program` counts otherwise than the calculation does. Its file has no place for the Wyckoff letter, so
// it counts from the coordinates.
void require_site_count(const Structure& structure, const AtomSite& site, int counted, const std::string& program);
// The same for every atom of a program that takes two images for one within a tolerance. Each tolerance given must lead
// to the calculation's count. `as_read` gives an atom's coordinates as the program holds them once it has read its file.
void require_counted_sites(const Structure& structure, const std::string& program,
                           const std::vector<double>& tolerances,
                           const std::function<std::array<double, 3>(const AtomSite&)>& as_read = {});

// An ion as GSAS-II and TOPAS name it: Pb2+ is Pb+2.
std::string ion_name(const std::string& symbol);

}  // namespace edi::program_export
