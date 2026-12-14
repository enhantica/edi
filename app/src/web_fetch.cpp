// SPDX-License-Identifier: BSD-3-Clause
#include "web_fetch.hpp"

#if defined(__EMSCRIPTEN__)
#include <emscripten.h>

#include <map>
#include <utility>

namespace {

struct Pending {
    edi_app::WebAnswer answer;
    std::function<void(qint64, qint64)> progress;
    std::function<void(const edi_app::WebAnswer&)> done;
};

// The requests in flight, by id; touched on the page's thread only.
std::map<int, Pending>& pending() {
    static std::map<int, Pending> requests;
    return requests;
}

// clang-format off
EM_JS(void, edi_web_fetch_start, (int id, const char* url, const char* range, double limit, double error_limit), {
    const target = UTF8ToString(url);
    const asked = UTF8ToString(range);
    const control = new AbortController();
    // Kept by id, so the app's Cancel can reach it (edi_web_fetch_cancel).
    if (!globalThis.ediWebFetches) globalThis.ediWebFetches = new Map();
    globalThis.ediWebFetches.set(id, control);
    let stalled = null;
    const stall = () => {
        clearTimeout(stalled);
        stalled = setTimeout(() => control.abort(), 30000);
    };
    stall();
    const init = { signal: control.signal, redirect: "follow" };
    if (asked) init.headers = { Range: asked };
    fetch(target, init).then(async (response) => {
        const status = response.status;
        const ok = status >= 200 && status < 300;
        let over = 0;
        let cut = 0;
        const chunks = [];
        let got = 0;
        const declared = Number(response.headers.get("Content-Length"));
        const total = Number.isFinite(declared) && response.headers.get("Content-Length") !== null ? declared : -1;
        const keep = ok ? limit : error_limit;
        if (asked && status !== 206) {
            control.abort();  // not the range asked: its body is never read
        } else if (ok && total > keep) {
            over = 1;
            control.abort();
        } else if (response.body) {
            const reader = response.body.getReader();
            for (;;) {
                const part = await reader.read();
                if (control.cancelled) return;
                if (part.done) break;
                stall();
                const value = part.value;
                if (got + value.length > keep) {
                    if (ok) over = 1;
                    else {
                        cut = 1;
                        chunks.push(value.subarray(0, keep - got));
                        got = keep;
                    }
                    control.abort();
                    break;
                }
                chunks.push(value);
                got += value.length;
                _edi_web_fetch_progress(id, got, total);
            }
        }
        clearTimeout(stalled);
        globalThis.ediWebFetches.delete(id);
        if (control.cancelled) return;
        if (!over) {
            const at = _edi_web_fetch_body(id, got);
            let offset = 0;
            for (const chunk of chunks) {
                HEAPU8.set(chunk, at + offset);
                offset += chunk.length;
            }
        }
        const rangeText = response.headers.get("Content-Range") || "";
        const length = lengthBytesUTF8(rangeText);
        stringToUTF8(rangeText, _edi_web_fetch_range(id, length), length + 1);
        _edi_web_fetch_done(id, status, over, cut, 0);
    }).catch(() => {
        clearTimeout(stalled);
        globalThis.ediWebFetches.delete(id);
        if (control.cancelled) return;
        _edi_web_fetch_done(id, 0, 0, 0, 1);
    });
});

EM_JS(void, edi_web_fetch_cancel, (int id), {
    const requests = globalThis.ediWebFetches;
    const control = requests ? requests.get(id) : undefined;
    if (!control) return;
    requests.delete(id);
    control.cancelled = true;
    control.abort();
});
// clang-format on

}  // namespace

extern "C" {
// Called from the fetch above, on the page's thread.
EMSCRIPTEN_KEEPALIVE char* edi_web_fetch_body(int id, double size) {
    QByteArray& bytes = pending()[id].answer.bytes;
    bytes.resize(static_cast<qsizetype>(size));
    return bytes.data();
}
EMSCRIPTEN_KEEPALIVE char* edi_web_fetch_range(int id, double size) {
    QByteArray& text = pending()[id].answer.content_range;
    text.resize(static_cast<qsizetype>(size) + 1);
    return text.data();
}
EMSCRIPTEN_KEEPALIVE void edi_web_fetch_progress(int id, double received, double total) {
    const auto it = pending().find(id);
    if (it != pending().end() && it->second.progress)
        it->second.progress(static_cast<qint64>(received), static_cast<qint64>(total));
}
EMSCRIPTEN_KEEPALIVE void edi_web_fetch_done(int id, int status, int over, int cut, int failed) {
    const auto it = pending().find(id);
    if (it == pending().end()) return;
    Pending request = std::move(it->second);
    pending().erase(it);
    edi_app::WebAnswer& answer = request.answer;
    answer.content_range = QByteArray(answer.content_range.constData());  // up to its terminating zero
    answer.status = status;
    answer.over = over != 0;
    answer.cut = cut != 0;
    if (answer.over) answer.bytes.clear();
    if (failed != 0) answer.error = QStringLiteral("the browser could not read it");
    if (request.done) request.done(answer);
}
}

namespace edi_app {

int web_fetch(const QString& url, const QByteArray& range, qint64 limit, qint64 error_limit,
              std::function<void(qint64, qint64)> progress, std::function<void(const WebAnswer&)> done) {
    static int next = 0;
    const int id = ++next;
    pending()[id] = Pending{{}, std::move(progress), std::move(done)};
    edi_web_fetch_start(id, url.toUtf8().constData(), range.constData(), static_cast<double>(limit),
                        static_cast<double>(error_limit));
    return id;
}

void web_fetch_abort(int id) {
    pending().erase(id);
    edi_web_fetch_cancel(id);
}

}  // namespace edi_app

#else

namespace edi_app {

// The browser build moves both callbacks into its job.
// NOLINTBEGIN(performance-unnecessary-value-param)
int web_fetch(const QString&, const QByteArray&, qint64, qint64, std::function<void(qint64, qint64)>,
              std::function<void(const WebAnswer&)> done) {
    // NOLINTEND(performance-unnecessary-value-param)
    WebAnswer answer;
    answer.error = QStringLiteral("the browser's fetch is only in the browser build");
    if (done) done(answer);
    return 0;
}

void web_fetch_abort(int) {}

}  // namespace edi_app

#endif
