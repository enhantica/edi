// SPDX-License-Identifier: BSD-3-Clause
#include "desktop_updates.hpp"

#include <QCoreApplication>
#include <QEventLoop>
#include <QTimer>
#include <cstdio>
#include <string_view>

namespace edi_app {
const char* app_version() noexcept { return "26.18"; }
const char* app_date() noexcept { return ""; }
}

int main(int argc, char** argv) {
    QCoreApplication application(argc, argv);
    if (argc == 3 && std::string_view(argv[1]) == "--launch-state") {
        edi_app::DesktopUpdates updates("26.18", QString::fromUtf8(argv[2]), {}, false);
        QEventLoop loop;
        int completed = -1;
        QObject::connect(&updates, &edi_app::DesktopUpdates::launchFinished, &loop, [&](bool launched) {
            completed = launched;
            loop.quit();
        });
        const bool immediate = updates.startMaintenance();
        const bool pending = updates.launching();
        if (pending && completed < 0) {
            QTimer::singleShot(3000, &loop, &QEventLoop::quit);
            loop.exec();
        }
        std::printf("%d %d %d\n%s\n", immediate, pending, completed, updates.status().toUtf8().constData());
        return 0;
    }
    if (argc == 3 && std::string_view(argv[1]) == "--recovery-state") {
        const auto executable = QString::fromUtf8(argv[2]);
        const bool restored = edi_app::restore_kept_maintenance_tool(executable);
        const bool needs_repair = edi_app::windows_tool_not_updated(executable);
        const edi_app::DesktopUpdates updates("26.18", executable, {}, false);
        std::printf("%d %d\n%s\n", restored, needs_repair, updates.status().toUtf8().constData());
        return 0;
    }
    if (argc != 2) return 2;
    edi_app::DesktopUpdates updates("26.18", QString::fromUtf8(argv[1]), {}, false);
    const bool managed = updates.managed();
    const bool launched = updates.startMaintenance();
    std::printf("%d %d\n", managed, launched);
}
