// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <QByteArray>
#include <QCoreApplication>
#include <QProcess>
#include <QStringList>

#include <initializer_list>

// Several test suites in one program. Qt ends the program as soon as it has printed a suite's tests, so for a list
// this program starts itself once for each suite.
inline int run_suites(int argc, char** argv, std::initializer_list<int (*)(int, char**)> suites) {
    constexpr const char* kOnly = "EDI_TEST_SUITE";
    if (qEnvironmentVariableIsSet(kOnly)) {
        const int only = qEnvironmentVariableIntValue(kOnly);
        if (only < 0 || only >= static_cast<int>(suites.size())) return 2;
        return suites.begin()[only](argc, argv);
    }
    const QStringList arguments = QCoreApplication::arguments();
    const bool list = arguments.contains(QStringLiteral("-functions")) || arguments.contains(QStringLiteral("-datatags"));
    int failed = 0;
    for (int suite = 0; suite < static_cast<int>(suites.size()); ++suite) {
        if (list) {
            qputenv(kOnly, QByteArray::number(suite));
            if (QProcess::execute(QCoreApplication::applicationFilePath(), arguments.mid(1)) != 0) ++failed;
        } else {
            failed += suites.begin()[suite](argc, argv);
        }
    }
    return failed;
}
