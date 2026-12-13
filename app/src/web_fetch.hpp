// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_APP_WEB_FETCH_HPP
#define EDI_APP_WEB_FETCH_HPP

#include <QByteArray>
#include <QString>

#include <functional>

namespace edi_app {

// What the browser's own fetch answered: the HTTP status (0 when no answer came), the body kept, the Content-Range
// header when the page may read it, and whether the body ran past what was asked.
struct WebAnswer {
    int status = 0;
    QByteArray bytes;
    QByteArray content_range;
    QString error;      // set when no HTTP answer came (network, CORS, timeout)
    bool over = false;  // a successful body longer than `limit`: refused, nothing kept
    bool cut = false;   // an error page longer than `error_limit`: kept to its start
};

// The browser's network read, bounded where the bytes arrive (Qt's WebAssembly reply loads the whole body into
// memory before the app sees any of it). Reads `url` with the browser's fetch, a `range` ("bytes=a-b") when given:
// then anything but 206 is answered at once without reading its body. The body is read as a stream and the request
// cancelled as soon as it passes `limit` bytes (`error_limit` for an error page); a transfer that stalls for 30 s is
// cancelled too. `done` is called once, on the page's thread; `progress` as the body arrives. Only in the browser
// build; elsewhere the Qt network stack bounds the reply itself. Answers the request's id for web_fetch_abort.
int web_fetch(const QString& url, const QByteArray& range, qint64 limit, qint64 error_limit,
              std::function<void(qint64 received, qint64 total)> progress, std::function<void(const WebAnswer&)> done);

// Ends request `id` in the browser: its connection is closed, the chunks it holds are dropped, nothing is copied into
// the app's memory and `done` is never called. Nothing happens when it has already ended.
void web_fetch_abort(int id);

}  // namespace edi_app

#endif  // EDI_APP_WEB_FETCH_HPP
