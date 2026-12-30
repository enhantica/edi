// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <QByteArray>
#include <QProcessEnvironment>
#include <QString>

namespace edi_app::test {

struct ReportLoaderVariable {
    const char* name;
    const char* original;
};

inline constexpr ReportLoaderVariable reportLoaderVariables[] = {
    {"DYLD_FORCE_FLAT_NAMESPACE", "EDI_REPORT_ORIGINAL_DYLD_FORCE_FLAT_NAMESPACE"},
    {"DYLD_INSERT_LIBRARIES", "EDI_REPORT_ORIGINAL_DYLD_INSERT_LIBRARIES"},
};

inline void rememberReportLoaderEnvironment() {
    // Keep the original values across the test host's exec, including the
    // distinction between a variable that is absent and one that is empty.
    for (const auto& [name, original] : reportLoaderVariables)
        qputenv(original, qEnvironmentVariableIsSet(name) ? '1' + qgetenv(name) : QByteArrayLiteral("0"));
}

inline QProcessEnvironment assistantStandInEnvironment() {
    auto environment = QProcessEnvironment::systemEnvironment();
    for (const auto& [name, original] : reportLoaderVariables) {
        const auto key = QString::fromLatin1(name);
        const auto saved = environment.value(QString::fromLatin1(original));
        if (saved == QStringLiteral("0"))
            environment.remove(key);
        else if (saved.startsWith(QLatin1Char('1')))
            environment.insert(key, saved.mid(1));
    }
    return environment;
}

}  // namespace edi_app::test
