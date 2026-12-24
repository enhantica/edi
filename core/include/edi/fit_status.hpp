// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_FIT_STATUS_HPP
#define EDI_FIT_STATUS_HPP

#include <cstdint>
#include <limits>
#include <string>

namespace edi {

// Why a refinement stopped — deliberately NOT collapsed into `converged`, so a fit that exhausted
// its iteration budget is distinguishable from one that could not take a step. Mirrors the
// engine's REACHABLE set; diverged/singular are reserved there and never emitted, because nothing
// detects them today. adds UNAVAILABLE: the fit did not converge and the CAUSE was not persisted,
// so it cannot be reported. It is reached only by reconstruction from a scan's `results.csv`,
// which records a success BIT and no cause — never by a live fit, which always knows whether it
// exhausted its budget or could not take a step. Mirrors crysta::FitStatus::Unavailable (ADR-0057
// shape). adds SUPERSEDED (ADR-0057): a model input was written while the fit ran, so the fit
// published nothing. Mirrors crysta::FitStatus::Superseded. NOT_PHYSICAL: the fit ended at values that describe no
// specimen (a negative surface roughness factor, ADR-0154); they are kept, and the fit did not succeed.
enum class FitStatus : std::uint8_t {
    DONE,
    MAX_ITER,
    NO_STEP,
    CANCELLED,
    ERROR,
    UNAVAILABLE,
    SUPERSEDED,
    NOT_PHYSICAL
};

/// How a fit ended, one record carried whole from the engine's result to edi's result, its reports and the saved fit
/// result, as crysta's own FitOutcome.
struct FitOutcome {
    /// Why the fit stopped, as the machine record reports it, distinct from `converged`: a fit that hit the iteration
    /// cap is told apart from one that could not take a step.
    FitStatus status = FitStatus::DONE;
    bool converged = false;
    /// What stopped the fit (a stop rule's token, max_iterations, or another stop), its value, and the last step's
    /// largest shift over its s.u., as crysta reports them.
    std::string stopping_rule;
    double stopping_value = std::numeric_limits<double>::quiet_NaN();
    double last_shift_su = std::numeric_limits<double>::quiet_NaN();
    /// Which of several fits this is the outcome of (a scan's dataset, an experiment); empty for one fit.
    std::string where;
};

}  // namespace edi

#endif
