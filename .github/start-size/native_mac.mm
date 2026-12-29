// SPDX-License-Identifier: BSD-3-Clause
// What macOS itself says of the window: its frame, the view in it, and the layer the app draws into.
#import <AppKit/AppKit.h>
#import <QuartzCore/CAMetalLayer.h>

#include <QJsonArray>
#include <QJsonObject>
#include <QWindow>

static QJsonArray box(NSRect r) { return {r.origin.x, r.origin.y, r.size.width, r.size.height}; }
static QJsonArray sides(NSEdgeInsets m) { return {m.left, m.top, m.right, m.bottom}; }

static CAMetalLayer* metal(CALayer* layer) {
    if ([layer isKindOfClass:CAMetalLayer.class]) return static_cast<CAMetalLayer*>(layer);
    for (CALayer* child in layer.sublayers)
        if (CAMetalLayer* found = metal(child)) return found;
    return nil;
}

QJsonObject native_state(QWindow* window) {
    auto* view = reinterpret_cast<NSView*>(window->winId());
    NSWindow* ns = view.window;
    if (!ns) return {};
    QJsonObject s{{"frame", box(ns.frame)},
                  {"content layout", box(ns.contentLayoutRect)},
                  {"view", box(view.frame)},
                  {"view insets", sides(view.safeAreaInsets)},
                  {"screen insets", sides(ns.screen.safeAreaInsets)},
                  {"room", box(ns.screen.visibleFrame)},
                  {"zoomed", bool(ns.zoomed)},
                  {"visible", bool(ns.visible)},
                  {"style", double(ns.styleMask)}};
    if (view.layer) {
        s.insert("layer", box(view.layer.bounds));
        if (CAMetalLayer* drawn = metal(view.layer)) {
            s.insert("metal layer", box(drawn.frame));
            s.insert("metal pixels", QJsonArray{drawn.drawableSize.width, drawn.drawableSize.height});
        }
        if (view.layer.presentationLayer) s.insert("layer on screen", box(view.layer.presentationLayer.bounds));
    }
    return s;
}
