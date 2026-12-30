// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <QByteArray>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QProcess>
#include <QString>

// Only used for stand-in programs. Observe the guard without taking any
// bytes away from the process reader under test.
class AssistantProcessReceipt : public QObject {
    static constexpr qsizetype limit = 512;
    QByteArray stderr_;
    QString exit_ = QStringLiteral("unavailable");

    void watch(QProcess* process) {
        connect(process, &QProcess::channelReadyRead, this, [this, process](int channel) {
            if (channel != QProcess::StandardError || stderr_.size() > limit) return;
            // Qt announces the channel before readyReadStandardError drains it.
            const auto previous = process->readChannel();
            process->setReadChannel(QProcess::StandardError);
            stderr_.append(process->peek(limit + 1 - stderr_.size()));
            process->setReadChannel(previous);
        });
        connect(process, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), this,
                [this](int code, QProcess::ExitStatus status) {
                    exit_ = QString::number(code);
                    if (status == QProcess::CrashExit) exit_ += QStringLiteral(" (guard crashed)");
                });
    }

public:
    template <typename Start>
    bool observeStart(QObject& owner, Start start) {
        const QPointer<QObject> alive(&owner);
        QList<QPointer<QProcess>> earlier;
        // A finished guard can still be waiting for deleteLater() when the
        // next start creates its own guard.
        for (auto* child : owner.findChildren<QProcess*>(QString(), Qt::FindDirectChildrenOnly))
            earlier.append(QPointer<QProcess>(child));
        const bool started = start();
        if (!alive) return started;
        for (auto* child : alive->findChildren<QProcess*>(QString(), Qt::FindDirectChildrenOnly)) {
            if (earlier.contains(QPointer<QProcess>(child))) continue;
            watch(child);
            break;
        }
        return started;
    }

    QString text() const {
        auto detail = QString::fromUtf8(stderr_.left(limit)).simplified();
        if (stderr_.size() > limit) detail += QStringLiteral("…");
        if (detail.isEmpty()) detail = QStringLiteral("<empty>");
        return QStringLiteral(" (guard exit code %1, stderr %2)").arg(exit_, detail);
    }
};
