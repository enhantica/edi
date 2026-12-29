// SPDX-License-Identifier: BSD-3-Clause
// before|after [none|size|both] X Y WIDTH HEIGHT: opens the window as edi does, prints what a next start would get, and
// closes it with the system's own close message. "size" puts the size right after the window is made, "both" the place too.
#include <windows.h>

#include <cstdio>

#include <QGuiApplication>
#include <QQuickWindow>
#include <QTimer>

void install_windows_title_bar(QQuickWindow* window);

int main(int argc, char** argv) {
    QGuiApplication app(argc, argv);
    const QByteArray how(argv[1]);
    QQuickWindow window;
    window.setFlags(Qt::Window | Qt::CustomizeWindowHint | Qt::WindowMinMaxButtonsHint | Qt::WindowCloseButtonHint
                    | Qt::ExpandedClientAreaHint | Qt::NoTitleBarBackgroundHint);
    const QRect wanted(atoi(argv[2]), atoi(argv[3]), atoi(argv[4]), atoi(argv[5]));
    window.resize(wanted.size());
    if (how != "size") window.setPosition(wanted.topLeft());
    window.create();
    if (how != "none") window.resize(wanted.size());
    if (how == "both") window.setPosition(wanted.topLeft());
    window.show();
    install_windows_title_bar(&window);
    QTimer::singleShot(1500, &window, [&] {
        const QRect at = window.geometry();
        std::printf("%d %d %d %d\n", at.x(), at.y(), at.width(), at.height());
        std::fflush(stdout);
        PostMessageW(reinterpret_cast<HWND>(window.winId()), WM_CLOSE, 0, 0);
    });
    const int code = QGuiApplication::exec();
    std::printf("the event loop ended\n");
    std::fflush(stdout);
    return code;
}
