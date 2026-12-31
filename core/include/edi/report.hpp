// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "edi/display.hpp"
#include "edi/model.hpp"

// Edi's fit reporting — the product half of the shared output contract.
//
// Two channels with deliberately different stability guarantees:
//
//   * MACHINE — the verification channel. Not implemented here: it is
//     `crysta::format_fit_report`, called through machine_report() below. edi does not re-implement
//     the record and does not re-emit crysta's bytes verbatim either; it fills a crysta::FitReport
//     from its own FitResultBase, which is what lets it omit an engine-only row it has no capability
//     for (see machine_report) and append `x-edi.*` keys it owns (`x-edi.correlations`, the count of the fit's
//     parameter correlation pairs).
//
//   * HUMAN — the user channel, owned by edi outright and free to evolve. It lives HERE, in the
//     product core rather than in a CLI or an example, so every edi surface (the `python -m edi`
//     entry point, notebooks, and later the desktop/WASM front ends) renders one implementation.
//
// Both RETURN strings and print nothing: the core stays silent by policy, and `import edi` +
// `project.fit()` must emit nothing at all unless the caller asks. Choosing a stream is the
// surface's job.
//
// This header is engine-free like the rest of edi's public surface (ADR-0003): the crysta contact
// lives in report.cpp, so edi's API shape does not track crysta's.

namespace edi {

// How much to report. ONE enum for both channels, so a surface offers a single `--verbosity`
// selector that means the same thing whichever `--report` channel is chosen.
enum class VerbosityEnum : std::uint8_t {
    OFF,      // nothing at all (an empty string)
    COMPACT,  // the summary
    FULL      // + per-bank R-factors, every iteration, every refined parameter
};

// The machine record for this outcome, rendered by the ENGINE's emitter (one implementation, shared
// with `crysta fit`).
//
// `project` supplies the bank names and joint/single mode. Two deliberate differences from crysta's
// own record, both required by the contract rather than incidental:
//   * `cutoff_policy` is OMITTED — edi exposes no cutoff-policy control, and a surface that cannot
//     vary a field must not emit a constant for it. It appears as a plain added line when diffing
//     against crysta, which is the honest representation of a capability edi does not have.
//   * parameters are keyed by crysta ENGINE label (FitResultBase::engine_values), not by edi identity
//     path. The record is crysta's artifact and must use crysta's identity on every surface, or the
//     two sides' per-parameter lines could never be compared. edi's paths are the human view's key.
std::string machine_report(const Project& project, const FitResultBase& outcome,
                           VerbosityEnum verbosity);


// The minimal machine FAILURE record: `schema`, `record=error`, `status=error`, and nothing else.
//
// No numeric rows, ever — after a failure there is no trustworthy iteration count, metric or
// parameter, and a placeholder would be worse than an omission. A parser gets a well-formed record
// saying the run produced no fit; the human explanation belongs on stderr beside the non-zero exit.
//
// A surface emits this once it has REACHED the point of attempting a fit (loading, model build, or
// the refinement itself failing). An argument or usage error is not a run and produces no record.
std::string error_report(VerbosityEnum verbosity);

// The percent-change rule, exposed so it can be exercised on CONSTRUCTED values rather than only
// through whatever a live fit happens to produce.
//
// It is a presentation CONTRACT, not an implementation detail, and every clause is load-bearing:
//   * the denominator is |previous| — the pre-fit START value, never the refined one;
//   * `previous == 0` yields BLANK: a percentage of zero is undefined, not infinite;
//   * a non-finite `current` or `previous` yields BLANK;
//   * a move smaller than 0.05 % yields BLANK, so an unmoved parameter shows nothing rather than
//     noise — 1.00049 against 1.0 is blank, 1.00051 is rendered;
//   * the arrow follows the SIGN of the change, not its magnitude;
//   * a change of 1000 % or more is written in scientific notation (table_number), "7.45e9 % ↑".
std::string format_change(double current, double previous);
// The same change without its arrow ("1.3%"), for a form that draws the direction itself: the app's table and the HTML
// tables draw it as an icon.
std::string change_percent(double current, double previous);

// The s.u. cell of a parameter whose s.u. the fit could not give, and the note that explains it. A zero or missing
// s.u. counts as undetermined (owner record 2026-12-20 19:30), so the note names no cause: a full-rank exact fit leaves
// a zero s.u. too.
inline constexpr std::string_view kUndefinedSu = "undetermined";
inline constexpr std::string_view kUndefinedSuNote = "the fit gave it no usable standard uncertainty (none, or zero)";
// What to do about the `names` parameters the fit's rank names (su_rank_undetermined), the same on every surface: "the
// data cannot separate them, so 4 of them must be fixed". `directions` is the fit's rank deficiency, how many combinations
// of them the data leave open; without it the text says at least one. crysta names the parameters and counts the
// combinations, but does not say which parameters belong to one combination.
std::string rank_advice(std::size_t names, std::optional<std::size_t> directions);
std::string rank_advice(const FitResultRecord& record);
// Whether a parameter's s.u. reads undetermined, on every surface that shows one: the uncertainty itself says that the
// fit could not give it (edi ADR-0152).
bool su_undetermined(const Parameter& parameter);
// Whether the data could not tell an undetermined parameter (su_undetermined) apart, so that the surfaces say so and
// advise fixing it: FitResultRecord::rank_undetermined names it.
bool su_rank_undetermined(const FitResultRecord& record, std::string_view name);
// Whether a shown scan dataset's stored fit gave the parameter's value and s.u., free now or not.
bool shown_fitted(const FitResultRecord& record, std::string_view name);

// The app's and the report's choice between a number's two forms: `mantissa` times ten to `power` in plain decimals,
// unless "×10ⁿ" is strictly shorter as shown, each superscript counting one ("4680", "10000", but "1.25×10⁸"; the owner,
// 2026-12-10). A number below 0.0001 always has its power of ten and one from there to 1 never ("0.00012", "9×10⁻⁵";
// the owner, 2026-12-30).
std::string shorter_form(const std::string& mantissa, int power);
// The two forms themselves, for a chart axis, which writes all its ticks in one.
std::string plain_form(const std::string& mantissa, int power);
std::string power_form(const std::string& mantissa, int power);
// A parameter table's number: `decimal` (the number as the table writes it, in decimals) when 0.001 <= |value| < 1000 or
// the value is 0, else three significant digits, with `display` in their shorter form ("4680", "1.87×10⁻¹⁰") and on the
// command line always as "4.68e3". A displayed number has no zeros at its end ("0.5", "5×10⁻⁷"; the owner, 2026-12-29),
// but for a statistic or a percentage, whose `decimal` has `fixed_decimals`.
std::string table_number(double value, const std::string& decimal, bool display, bool fixed_decimals = false);
// A value without an s.u. in an input field, outside 0.001 to 1000: up to six significant digits, where a table has three,
// in the form table_number would choose ("2401", "1.23457×10⁻⁶").
std::string input_number(double value);
// A value with its s.u., each already rounded by the s.u. under `su_rule` (`value_text`, `su_text`). With `display` those
// digits are kept (156 with s.u. 80 stays 156 and 80) and each takes its own
// shorter form, the s.u. never the value's power of ten: "4677.88" and "0.56". The command line keeps both in decimals
// inside the range above and in the value's power of ten outside it.
std::pair<std::string, std::string> table_value_su(double value, const std::string& value_text,
                                                   const std::string& su_text, bool display,
                                                   const std::string& su_rule = kDefaultSuRule);
// A table cell's number as written: a value with its s.u. in brackets in the shorter form, "4677.88(56)" or
// "1.865(15)×10⁻¹⁰" (the bracket keeps its last-digit units); a value without one by table_number.
std::string table_text(double value, const std::string& text, bool display);
// A number as every field and cell shows it while it is not edited, from its value and its s.u. (0: none) and never from
// the text it was read from: rounded by its s.u. under `su_rule`, or without one with every digit it has, each in its
// shorter form. `bracketed` has the s.u. after the value, "1.2367(67)×10⁻⁷". A place too narrow for it shortens this text.
struct RestingNumber {
    std::string value, su, bracketed;
};
RestingNumber resting_number(double value, double su, const std::string& su_rule = kDefaultSuRule);
// A number typed or pasted as a report or a paper prints it, "1×10⁻⁶", "6.52(84)×10⁻⁹" or "3·10^-4", as an input reads it: "1e-6",
// "6.52e-9", "3e-4". The s.u. is left out, as no input takes one. Any text not wholly of that form is returned as it is.
std::string typed_number_text(const std::string& text);
// A plain-text number's exponents ("7.45e9", "1.23e3") in the shorter form ("7.45×10⁹", "1230").
std::string display_exponents(const std::string& text);

// One per-iteration progress line, for a surface that subscribes to fit()'s `on_iteration`.
// Rendered here so the streaming view and the `full` table share this module's formatting rules.
// `variant` is the fit's sample form as metric_variant gives it: a single crystal's factors are R(F²) and wR(F²).
std::string iteration_line(const IterationRecord& record, double previous_reduced_chi2,
                           const std::string& variant = {});

// Streaming seams. The live human table (`python -m edi fit`, default) and the post-hoc the
// retired post-hoc report shared ONE implementation with them, so a streamed table and an
// after-the-fact one are byte-identical by construction.
//
// `stream_header` — the `edi fit: …` header line, the iteration-table header, AND the pre-fit
// starting row (iteration 0: the initial model's Rwp/reduced-χ², with iter/time/change blank). It is
// rendered from a `FitPreamble` because a live surface has only the pre-fit facts before iteration 1;
// `project_name` labels the
// header (typically the directory name).
std::string stream_header(const FitPreamble& preamble, const std::string& project_name,
                          const std::string& variant = {});


// The summary line: `  done · <converged> · <n> iters · reduced χ² … · Rwp … % · <t> s`, the two metrics by their
// dictionary labels and units.
std::string summary_line(const FitResultBase& outcome, const std::string& variant = {});

/// The line a finished scan adds when a dataset's fit ended on values of no specimen, naming the first; else empty.
std::string scan_outcome_line(const FitResultBase& outcome);

// The sample form a fit's metrics are named by (edi ADR-0051): `single crystal` when every experiment is one, so its
// profile factors read R(F²) and wR(F²) as the app and the report name them; empty (the powder names) otherwise.
std::string metric_variant(const Project& project);

// The blocks that follow the summary at `full` verbosity: the per-bank Rwp line (joint only) and the
// `parameter · start · value · s.u. · change` table keyed by edi identity path. Always renders the
// block; the SURFACE decides whether to print it (only at full), so this is a pure renderer.
// With `project`, each ADP is labelled and rounded by its site's type and values with an s.u. by the project's rule.
std::string parameter_table(const FitResultBase& outcome, const Project* project = nullptr);

// One value of a shape model's crystallite as the fit summary and the report write it: rounded by its s.u. under
// `su_rule`, or by its dictionary format without one.
std::string crystallite_text(const CrystalliteQuantity& quantity, const std::string& su_rule);

// Per experiment and linked phase with a size or strain model (ADR-0129): the models, and a shape's LVol and
// LArea along each axis with their s.u. by the project's rule. Empty when no phase has such a model.
std::string sample_broadening_summary(const Project& project);

// What the fitted-parameter table's start, value, s.u. and change columns mean, one line each, as the HTML report, the
// notebook views and the CLI's full output list them under the table.
const std::vector<std::pair<std::string, std::string>>& fitted_columns();

// The scan progress line, in the house `·` style — one line per completed scan file, rendered
// here so every surface (CLI, notebooks, later front ends) shows one implementation and only
// chooses the emission mode (in place on a TTY, one line per file otherwise):
//
//   [███░░░░░░░░░░░] · 38/213 · 18% · elapsed 2m41s · eta 12m05s · 35 ok · 3 fail · cosio_213K · reduced χ² 4.81
//
// Every clause is load-bearing:
//   * `total_files` comes from the scan preamble — with it unknown (nullopt) the line degrades
//     to a bare completed count with NO bar, NO percentage and NO eta, rather than guessing
//    ; a number no fit produced never appears.
//   * `elapsed_seconds` is the CALLER's injected-clock reading, never a wall-clock read here —
//     the renderer computes nothing time-like on its own.
//   * `measured_completed` is how many of those `completed` files `elapsed_seconds` ACTUALLY
//     COVERS: equal to `completed` on a fresh scan, and only the files fitted THIS CALL on a
//     resumed one (review-1 F2 — a committed results.csv row records iterations, never
//     duration, so history contributes no time). It is the ETA's denominator and the sole
//     reason the two can never disagree: the parameter is required, so a caller must state the
//     time basis it is handing over rather than letting `completed` stand in for it. With
//     `measured_completed <= 0` nothing this call timed, so NO eta appears at all.
//   * the ETA is mean(elapsed over measured) × remaining, labelled `eta` because it is an
//     estimate, never presented as a measurement; it disappears at completion.
//   * when the two bases differ (a resumed scan) the elapsed group NAMES its own — `elapsed
//     5m12s this run` — because an unqualified duration beside whole-scan counts reads as the
//     scan's, which is a number no run produced. A fresh scan renders exactly as before.
//   * `ok/fail` stay on the line so a scan with failures never reports unqualified success
//     (gate 6); the current file is shown by its stem, as the owner's request spells it.
//   * at 100% the line freezes to bar/count/percent/elapsed/ok/fail — no eta, no current file.
std::string scan_progress_line(int completed, std::optional<int> total_files,
                               double elapsed_seconds, int measured_completed, int ok_count,
                               int fail_count, const std::string& file_name,
                               double reduced_chi_square);

// The scan summary, after the frozen progress line:
//
//   scan · 213 files · 210 converged · 3 failed · reduced χ² 3.91-8.44 · 14m52s
//
// The summary COUNTS failures and never lists them — a 324-file scan printed 99 names; the
// per-file outcome is in analysis/results.csv. Every population quantity — the counts and the χ²
// range — is the caller's fold over ONE set: the scan's committed rows, this call's and any
// resumed call's alike.
//
// `elapsed_seconds` is the same injected-clock reading the progress line used, and
// `measured_completed` again says how many completions it covers. Two consequences, both about
// never showing a duration no run produced: with `measured_completed <= 0` (a completed scan
// re-run as a no-op) the duration group renders NOTHING, the same blank rule the χ² group
// follows; and when it is below the scan's completed total the group names its basis
// (`5m12s this run`). A fresh scan renders exactly as before.
std::string scan_summary(int total_files, int ok_count, int fail_count, double chi2_min,
                         double chi2_max, double elapsed_seconds, int measured_completed);

// The machine streamed progress record for ONE iteration (`record=progress`), rendered by crysta's
// shared emitter (make_progress_report + format_fit_report) — edi's `--report machine --stream`
// surface writes one per accepted step, before the terminal record. Contract, not edi presentation.
std::string progress_report(const IterationRecord& record);

// An experiment file's text with each block's calculated series (block name -> x and intensity), written by crysta as
// `crysta <dir> calc` writes it: only the series an earlier run wrote is replaced. The series of a block in
// `not_physical` is left out, an earlier run's included.
std::string with_calculated_series(const std::string& text,
                                   const std::map<std::string, std::pair<std::vector<double>, std::vector<double>>>& series,
                                   const std::vector<std::string>& not_physical = {});

// The `.cif` file in the experiments folder `folder` that the experiment `block` was read from.
std::optional<std::string> cif_experiment_file(const std::string& folder, const std::string& block);

// The machine calc record, rendered by crysta's shared
// emitter (make_calc_report + format_fit_report) — one implementation with `crysta <dir> calc`,
// which is what makes the two records byte-comparable rather than convergently formatted.
// `n_points` and `checksum` describe the series the calculate() run left in the model
// (`data.intensity_calc`, summed in experiment order); `elapsed_ms` is informational, never
// compared. Identical at compact and full: a forward calculation has no iterations or parameters.
std::string calc_report(std::size_t n_points, double checksum, double elapsed_ms,
                        VerbosityEnum verbosity);

}  // namespace edi
