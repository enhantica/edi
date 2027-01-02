// SPDX-License-Identifier: BSD-3-Clause
// What a finished fit has to say in words: the notes below its results, and the steps of Auto fit. The one table of
// these words, read by the app's results window, its assistant, Python and the command line (edi ADR-0045).
#pragma once

#include <cstddef>
#include <functional>
#include <string>
#include <vector>

#include "edi/fit_sequence.hpp"
#include "edi/model.hpp"

namespace edi {

/// A parameter as the words name it. `shown` is its short name as a table has it, "B", "W" or "a".
struct FitTerm {
    std::string path;
    std::string category, name;
    std::string shown;
    std::string row;    ///< the label of its row, such as an atom's; empty for none
    std::string block;  ///< its structure or experiment
    bool experiment = false;
    std::string symbol{};  ///< the name in a sentence when it is another one: "B" or "U" of an isotropic displacement
    std::string place{};   ///< a background point or term in a sentence, its row included: "background point at 165°"
    std::optional<double> position{};  ///< and where the point stands now
};
using ShortName = std::function<std::string(const Parameter&)>;
/// The parameters of `project`; `short_name` gives the names of the caller's tables, without it the dictionary's.
std::vector<FitTerm> fit_terms(const Project& project, const ShortName& short_name = {});

/// The words for what Auto fit does. A path none of the terms has, as in an older report, is read from itself.
class FitWords {
public:
    explicit FitWords(std::vector<FitTerm> terms) : terms_(std::move(terms)) {}

    /// The groups the paths belong to with their terms: "Scale, cell, peak broadening U, V, W". `sentence`: a capital first.
    std::string group(const std::vector<std::string>& paths, bool sentence) const;
    /// A step by what it frees, or by its id where that says more: "All parameters at once".
    std::string stage(const std::string& id, const std::vector<std::string>& added) const;
    /// A step by its id alone.
    static std::string stage_id(std::string id);
    /// A parameter as a table names it: "Si B", with its experiment or structure when there are several.
    std::string item(const std::string& path) const;
    std::string items(const std::vector<std::string>& paths) const;
    /// A parameter in a sentence: "B of Si".
    std::string in_sentence(const std::string& path) const;
    /// A rule or a reason in words: "did not lower χ²".
    static std::string rule(std::string token);
    /// A reason with the parameters it names: "rule:path path; rule:path".
    std::string reason(const std::string& reason) const;
    /// An offset a step held, with why the step's reason says so: "2θ offset (strongly correlated with a)". Without a word of
    /// it there `otherwise` is why; any other parameter is only named.
    std::string held(const std::string& path, const std::string& reason, const std::string& otherwise = {}) const;
    /// The weak terms a step kept, with the fit without them and the one kept: "Si B (χ² 1.62 without, 1.50 with, Rwp 5.10 %)",
    /// for a single crystal with its wR(F²).
    std::string weak(const FitSequenceStageOutcome& note, bool single_crystal) const;
    /// The term of a path.
    FitTerm term(const std::string& path) const;

private:
    std::vector<FitTerm> terms_;
};

/// One note below the tables of a fit's results: "Not physical: B of Si is -1.08(19). …".
struct FitNote {
    std::string kind;     ///< `not_physical`, `held`, `not_determined` or `start`
    std::string title;    ///< "Not physical"
    std::string text;     ///< what follows the title
    bool serious = false; ///< red; else amber
    std::vector<std::string> paths;
};
/// The most lines shown; with more notes the last line is "and N more".
inline constexpr std::size_t kFitNoteLines = 4;
struct FitNotes {
    std::vector<FitNote> notes;  ///< every one, the serious ones first
    std::size_t shown() const { return notes.size() <= kFitNoteLines ? notes.size() : kFitNoteLines - 1; }
    std::string more() const;    ///< "and 3 more", empty when all are shown
};
/// The notes of the fit `project` records, and of the Auto fit that made it. Nothing to say: none. An Auto fit that kept
/// no result of a fit has none either, as the record is of an earlier one. `widths` spares a second look at the peak
/// widths judged already.
FitNotes fit_notes(const Project& project, const FitSequenceReport* sequence = nullptr, const ShortName& short_name = {},
                   const JudgedWidths* widths = nullptr);
/// The notes as lines of text, each with its title; empty for none.
std::string fit_notes_text(const FitNotes& notes);

/// One row of "Steps of Auto fit".
struct FitStep {
    int number = 0;
    std::string mark;        ///< `kept`, `taken_back` or `held`
    std::string text;        ///< what it did: "Cell, background"
    std::string chi_square;  ///< after it, "407 → 71.8" in the first row; "–" when it gave none
    std::string reason;      ///< empty for none
};
/// The steps, in the order they ran. A run that set constraints alone has none.
std::vector<FitStep> fit_steps(const Project& project, const FitSequenceReport& report, const ShortName& short_name = {});

}  // namespace edi
