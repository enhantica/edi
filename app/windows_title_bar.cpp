// SPDX-License-Identifier: BSD-3-Clause
// Windows: the empty app bar is the window's title bar. On WM_NCHITTEST the app answers HTCAPTION for a point on the
// bar that no button, tab or popup covers, so Windows itself moves the window, snaps it and maximizes it on a double
// click. Qt answers every other point as before: the resize borders, its own window buttons and the client area.
// Qt's caption guess for the top strip (qwindowswindow.cpp, handleNonClientHitTest) sends a mouse press to the
// window from inside the hit test and missed most presses in edi's window, so the app decides instead.
#include <QAbstractNativeEventFilter>
#include <QByteArray>
#include <QGuiApplication>
#include <QPointer>
#include <QQuickWindow>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "../core/src/windows_sdk.hpp"

namespace {
// The frame sizes Qt uses for this window.
int frame_size(UINT dpi) {
    return GetSystemMetricsForDpi(SM_CXSIZEFRAME, dpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
}

// The height of the strip that holds minimize, maximize and close, in the window's own pixels.
int strip_height(UINT dpi) {
    return frame_size(dpi) + GetSystemMetricsForDpi(SM_CYCAPTION, dpi);
}

// The app bar's buttons take the press below the strip (Main.qml).
void tell_strip(QQuickWindow* window, int strip) {
    const double height = strip / window->devicePixelRatio();
    if (window->property("windowButtonsStrip").toDouble() != height) window->setProperty("windowButtonsStrip", height);
}

class TitleBarHitTest final : public QAbstractNativeEventFilter {
   public:
    explicit TitleBarHitTest(QQuickWindow* window) : window_(window) {}

    bool nativeEventFilter(const QByteArray& type, void* message, qintptr* result) override {
        // Messages still come while the window is destroyed, and winId() would create it again.
        if (type != "windows_generic_MSG" || window_.isNull() || window_->handle() == nullptr) return false;
        const auto* msg = static_cast<const MSG*>(message);
        const auto hwnd = reinterpret_cast<HWND>(window_->winId());
        if (msg->message != WM_NCHITTEST || msg->hwnd != hwnd) return false;

        POINT point{static_cast<short>(LOWORD(msg->lParam)), static_cast<short>(HIWORD(msg->lParam))};
        RECT client;
        if (!ScreenToClient(hwnd, &point) || !GetClientRect(hwnd, &client)) return false;
        const int width = client.right - client.left;
        const UINT dpi = GetDpiForWindow(hwnd);
        const int frame = frame_size(dpi);
        const bool framed = !IsZoomed(hwnd) && window_->visibility() != QWindow::FullScreen;
        const int border = framed ? frame : 0;
        const int strip = strip_height(dpi);
        // Asked before every press, so the bar knows the strip of the screen the window is on now.
        tell_strip(window_.data(), strip);
        const int buttonsWidth = 3 * (strip * 3 / 2);  // minimize, maximize and close, each 1.5 strips wide

        if (point.y < strip && point.x > width - 1 - buttonsWidth) {
            overButtons_ = true;  // Qt presses and highlights its own buttons
            return false;
        }
        const bool wasOverButtons = overButtons_;
        overButtons_ = false;
        if (point.x < border || point.x > width - 1 - border || point.y < border) return false;  // resize

        const qreal ratio = window_->devicePixelRatio();
        bool caption = false;
        QMetaObject::invokeMethod(window_.data(), "appBarCaptionAt", Qt::DirectConnection, Q_RETURN_ARG(bool, caption),
                                  Q_ARG(double, point.x / ratio), Q_ARG(double, point.y / ratio));
        if (!caption) return false;
        // Qt clears a button's hover highlight only in its own hit test, so the first move off the buttons stays Qt's.
        if (wasOverButtons && !((GetAsyncKeyState(VK_LBUTTON) | GetAsyncKeyState(VK_RBUTTON)) & 0x8000)) return false;
        *result = HTCAPTION;
        return true;
    }

   private:
    QPointer<QQuickWindow> window_;
    bool overButtons_ = false;
};
}  // namespace

void install_windows_title_bar(QQuickWindow* window) {
    if (window->handle() != nullptr)
        tell_strip(window, strip_height(GetDpiForWindow(reinterpret_cast<HWND>(window->winId()))));
    auto* filter = new TitleBarHitTest(window);
    QGuiApplication::instance()->installNativeEventFilter(filter);
    QObject::connect(QGuiApplication::instance(), &QCoreApplication::aboutToQuit, [filter] {
        QGuiApplication::instance()->removeNativeEventFilter(filter);
        delete filter;
    });
}
