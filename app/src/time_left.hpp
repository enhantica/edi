// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <algorithm>
#include <cmath>
#include <optional>
#include <vector>

namespace edi_app {

// The time a sequential fit still needs, as the status bar counts it down. Told when each file ended, and once a second
// how many are left. It counts a second a second while the recent pace agrees with it, is drawn gently to the pace's
// estimate when not, and grows only once the fit has been slower for a while. Seconds come from the caller's clock.
class TimeLeft {
   public:
    void start(double now) {
        ends_.assign(1, now);
        ticked_ = now;
        shown_.reset();
        behind_ = 0.0;
        growing_ = false;
        rate_ = 1.0;
    }

    /// A file's fit ended at `at`, which may be told later.
    void fitted(double at) {
        if (ends_.empty()) start(at);
        ends_.push_back(std::max(at, ends_.back()));
    }

    /// One second's update; the whole seconds to show, or nothing yet.
    std::optional<int> tick(double now, int left) {
        if (ends_.empty()) start(now);
        double step = now - ticked_;
        if (step <= 0.0) return text();
        ticked_ = now;
        // The caller's timer is a little early or late; its seconds are whole ones.
        if (const double whole = std::round(step); whole > 0.0 && std::abs(step - whole) < 0.2) step = whole;
        // The first file's time holds the start's own, so its pace alone is told only of a scan of a few files.
        if (ends_.size() < (left > 10 ? 3U : 2U) || left <= 0) return text();
        // Not near and far: windows.h defines both as macros.
        const double recent = remaining(now, left, 5, 10.0), steady = remaining(now, left, 10, 30.0);
        if (!shown_) {
            if (now - ends_.front() >= kFirstAfter && steady > kFirstAbove) shown_ = steady;
            return text();
        }
        const double high = std::max(recent, steady), low = std::min(recent, steady);
        const double over = *shown_ - (high * 1.08 + 1.0), under = low * 0.92 - 1.0 - *shown_;
        double rate = 1.0;
        // Too much is caught up over a third of the time left, faster only little by little and never by much:
        // one hundredth of an estimate that was far too long.
        if (over > 0.0) rate += over / std::max(5.0, high / 3.0);
        rate_ = rate = std::min({rate, 1.15 * rate_ + 0.4, std::max(kFastest, 0.01 * *shown_)});
        behind_ = under > 0.0 ? behind_ + step : 0.0;
        const double average = (ends_.back() - ends_.front()) / static_cast<double>(ends_.size() - 1);
        if (behind_ > std::max(25.0, 5.0 * average)) growing_ = true;
        if (low * 0.98 <= *shown_) growing_ = false;
        if (growing_) rate = -std::clamp((low - *shown_) / std::max(5.0, low / 10.0), 1.0, std::max(kFastest, 0.01 * *shown_));
        else if (under > 0.0) rate = 0.8;
        shown_ = std::max(*shown_ - rate * step, 1.0);
        return text();
    }

   private:
    static constexpr double kFirstAfter = 2.0, kFirstAbove = 3.0;
    static constexpr double kFastest = 5.0;  // seconds a second, up or down

    std::optional<int> text() const {
        return shown_ ? std::optional<int>(static_cast<int>(std::ceil(*shown_ - 1e-9))) : std::nullopt;
    }
    // By the pace of the last files: at least `files` of them, and those that ended in the last `window` seconds.
    double remaining(double now, int left, std::size_t files, double window) const {
        const std::size_t last = ends_.size() - 1;
        std::size_t from = last > files ? last - files : 0;
        while (from > 0 && ends_[from] > now - window) --from;
        if (last > 1) from = std::max<std::size_t>(from, 1);
        const double hand = now - ends_.back();  // spent on the file in hand
        double pace = (ends_[last] - ends_[from]) / static_cast<double>(last - from);
        // One well past the pace slows it; a little past may be the delay in telling its end.
        const double due = 2.0 * pace + 1.0;
        const double spent = std::min(hand, due);
        pace += std::max(0.0, hand - due) / static_cast<double>(last - from + 1);
        return std::max(0.0, pace * left - spent);
    }

    std::vector<double> ends_;  // the start, then each file's end
    std::optional<double> shown_;
    double ticked_ = 0.0;
    bool growing_ = false;
    double rate_ = 1.0;    // seconds counted down in the last one
    double behind_ = 0.0;  // how long the fit has been slower than shown
};

}  // namespace edi_app
