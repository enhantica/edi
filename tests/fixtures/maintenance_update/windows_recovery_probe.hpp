// SPDX-License-Identifier: BSD-3-Clause
#pragma once

// Load the host Qt headers before enabling the app's Windows-only recovery branch.
#include <QtCore/QtCore>
#include <QtGui/QtGui>
#include <QtNetwork/QtNetwork>
#include <QtQml/QtQml>
#include <utility>

class RecoveryProbeTimer : public QTimer {
public:
    using QTimer::QTimer;

    template <typename Context, typename Callback>
    static void singleShot(int delay, Context* context, Callback&& callback) {
        // Shorten only the actual elevation deadline in the timeout fixture.
        if (delay == 120000 && qEnvironmentVariableIntValue("EDI_FIXTURE_ELEVATION_TIMEOUT") == 1)
            delay = 40;
        QTimer::singleShot(delay, context, std::forward<Callback>(callback));
    }
};

#define Q_OS_WIN
#define QTimer RecoveryProbeTimer
