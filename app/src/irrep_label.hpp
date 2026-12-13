// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <QCoreApplication>
#include <QRegularExpression>
#include <QString>

// An irrep label as the app shows it (edi ADR-0078, the isotropy lines): Γ, Δ, Λ, Σ, Ω for
// ISODISTORT's two-letter k points and superscript signs (`mGM1+ (a)` → `mΓ1⁺ (a)`); files and
// comparisons keep the ASCII. A sign after a digit is the irrep's parity; a minus inside a k's
// coordinates follows a comma and stays. QML reads it through Session.irrepLabel, so the mapping
// lives here alone.
inline QString irrep_label(QString text) {
    if (text.contains(QLatin1Char('~'))) {
        static const QRegularExpression unpublished(
            QStringLiteral(R"((?:m)?(?:\[[^\]]+\]|[A-Za-z]+)~\d+[+-]?)"));
        const QString unavailable =
            QCoreApplication::translate("IrrepLabels", "Label unavailable");
        text.replace(unpublished, unavailable);
        text.replace(unavailable + QLatin1Char('('), unavailable + QStringLiteral(" ("));
        if (text.contains(QLatin1Char('~'))) return unavailable;
    }
    text.replace(QStringLiteral("GM"), QStringLiteral("Γ"))
        .replace(QStringLiteral("DT"), QStringLiteral("Δ"))
        .replace(QStringLiteral("LD"), QStringLiteral("Λ"))
        .replace(QStringLiteral("SM"), QStringLiteral("Σ"))
        .replace(QStringLiteral("OM"), QStringLiteral("Ω"));
    static const QRegularExpression plus(QStringLiteral(R"((\d)\+(?![\d/,]))"));
    static const QRegularExpression minus(QStringLiteral(R"((\d)-(?![\d/,]))"));
    text.replace(plus, QStringLiteral("\\1⁺"));
    text.replace(minus, QStringLiteral("\\1⁻"));
    return text;
}
