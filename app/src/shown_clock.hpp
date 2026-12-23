// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include <QElapsedTimer>
#include <QtTypes>

namespace edi_app {

/// Whether an act of a shown fit may happen now: a press or its release, a chosen row, a stage's result, the final
/// one, an ordinary fallback, a refusal by time. Wait: look again later. Over: never, the fit was stopped or its
/// project closed.
enum class ShownGate { Go, Wait, Over };

/// The one clock behind the time limits of shown steps. It stands still from the moment the user opens a dialog until
/// it closes.
class ShownClock {
 public:
    /// One limit: the hold it last saw, and until when its step has time for another attempt after that hold.
    struct Limit {
        quint64 holds = 0;
        qint64 until = 0;
    };
    ShownClock() { elapsed_.start(); }
    void hold(bool held) {
        if (held == held_) return;
        if (held) since_ = elapsed_.elapsed();
        else paused_ += elapsed_.elapsed() - since_;
        held_ = held;
        if (held) ++holds_;
    }
    bool held() const { return held_; }
    quint64 holds() const { return holds_; }  // how many there have been
    qint64 now() const { return (held_ ? since_ : elapsed_.elapsed()) - paused_; }
    /// Whether a limit whose time is `spent` ends its step now: never during a hold, and after one only once the step
    /// had the time to try again.
    bool ends(bool spent, Limit& limit) const {
        if (held_) return false;
        if (limit.holds != holds_) limit = {holds_, now() + attempt_ms};
        return spent && now() >= limit.until;
    }

 private:
    static constexpr qint64 attempt_ms = 1500;  // the pointer's way to a control, its press and the page's answer
    QElapsedTimer elapsed_;
    qint64 since_ = 0, paused_ = 0;
    quint64 holds_ = 0;
    bool held_ = false;
};
}
