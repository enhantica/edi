// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <vector>

namespace edi_app {

// The time a sequential fit still needs, as the status bar counts it down. Told once a second how many files are
// done; a file alone never moves it. It follows the recent pace gently and grows only when the fit has been slower for
// a while, so a short pause does not move it. Seconds come from the caller's clock.
class TimeLeft {
   public:
    /// Starts over, with the files an earlier run already fitted.
    void start(double now, int done) {
        samples_.assign(1, {now, done});
        shown_.reset();
        behind_ = 0.0;
        last_done_ = now;
    }

    /// One second's update; the whole seconds to show, or nothing yet.
    std::optional<int> tick(double now, int done, int total) {
        if (samples_.empty()) start(now, done);
        const double step = now - samples_.back().at;
        if (step <= 0.0) return text();
        const Sample first = samples_.front();
        if (done > samples_.back().done) last_done_ = now;
        samples_.push_back({now, done});
        const int fitted = done - first.done, left = total - done;
        if (fitted <= 0 || left <= 0) return text();
        const double average = (now - first.at) / fitted;  // seconds a file, over the whole run
        // A file in hand has had part of its time.
        const double remaining = left - std::min(0.9, (now - last_done_) / average);
        const double near = pace(now, std::max(10.0, 5.0 * average)) * remaining;
        const double far = pace(now, std::max(30.0, 10.0 * average)) * remaining;
        const double low = std::min(near, far), high = std::max(near, far);
        if (!shown_) {
            const double estimate = std::isfinite(far) ? far : average * remaining;
            if (now - first.at >= kFirstAfter && estimate > kFirstAbove) shown_ = estimate;
            return text();
        }
        double next = *shown_ - step;
        if (low > *shown_ * 1.1 + 1.0) {
            // Slower than shown: it counts down more slowly, and grows once that has lasted.
            behind_ += step;
            if (behind_ > std::max(20.0, 5.0 * average))
                next = std::isfinite(low) ? *shown_ + (low - *shown_) * std::min(1.0, 0.1 * step) : *shown_;
            else next = *shown_ - 0.5 * step;
        } else {
            behind_ = 0.0;
            if (high < *shown_) next -= (*shown_ - high) * std::min(1.0, 0.1 * step);
        }
        shown_ = std::max(next, 1.0);
        return text();
    }

   private:
    struct Sample {
        double at;
        int done;
    };
    static constexpr double kFirstAfter = 2.0, kFirstAbove = 3.0;

    std::optional<int> text() const {
        return shown_ ? std::optional<int>(static_cast<int>(std::ceil(*shown_ - 1e-9))) : std::nullopt;
    }
    // Seconds a file over the last `window` seconds, infinite while none was done in them.
    double pace(double now, double window) const {
        const auto from = std::find_if(samples_.begin(), samples_.end(),
                                       [&](const Sample& sample) { return sample.at >= now - window; });
        const int files = samples_.back().done - from->done;
        return files > 0 ? (now - from->at) / files : std::numeric_limits<double>::infinity();
    }

    std::vector<Sample> samples_;
    std::optional<double> shown_;
    double behind_ = 0.0;  // how long the fit has been slower than shown
    double last_done_ = 0.0;
};

}  // namespace edi_app
