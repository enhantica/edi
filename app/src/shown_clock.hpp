// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include <QElapsedTimer>
#include <QtTypes>

namespace edi_app {

/// Whether an act of a shown fit may happen now: a press or its release, a chosen row, a stage's result, the final
/// one, an ordinary fallback, a refusal by time. Wait: look again later. Over: never, the fit was stopped or its
/// project closed.
enum class ShownGate { Go, Wait, Over };

/// The one clock behind the time limits of shown steps. It stands still while the user has a dialog open or is in
/// another application, when nothing can be shown. What was tried or begun before such a break does not count after it:
/// whoever counts tries or holds a press compares changes() and begins again.
class ShownClock {
 public:
    ShownClock() { elapsed_.start(); }
    /// True when this began or ended a break.
    bool stand(bool still) {
        if (still == still_) return false;
        if (still) since_ = elapsed_.elapsed();
        else paused_ += elapsed_.elapsed() - since_;
        still_ = still;
        ++changes_;
        return true;
    }
    bool stands() const { return still_; }
    quint64 changes() const { return changes_; }  // the begins and ends of breaks so far
    qint64 now() const { return (still_ ? since_ : elapsed_.elapsed()) - paused_; }

 private:
    QElapsedTimer elapsed_;
    qint64 since_ = 0, paused_ = 0;
    quint64 changes_ = 0;
    bool still_ = false;
};
}
