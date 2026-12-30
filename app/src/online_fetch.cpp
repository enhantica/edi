// SPDX-License-Identifier: BSD-3-Clause
#include "online_fetch.hpp"

#include <QPointer>

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QEventLoop>
#include <QFile>
#include <QLoggingCategory>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkProxyFactory>
#include <QNetworkRequest>
#include <QTimer>

#include <algorithm>
#include <atomic>
#include <limits>
#include <memory>
#include <string>
#include <vector>

#include "edi/online_fetch.hpp"
#include "edi/scan_demand.hpp"
#include "web_fetch.hpp"

namespace edi_app {
namespace {
Q_LOGGING_CATEGORY(lcOnline, "edi.online")

// Whether a failed reply means the source could not be reached, as opposed to answering with a refusal: by error
// class, not by a list. Qt numbers transport errors 1 to 99, proxy errors 101 to 199, server errors 401 to 499;
// content and protocol errors (a 404, a bad redirect) are answers. Any 5xx status is an outage too.
bool unreachable_error(QNetworkReply::NetworkError error, int status) {
    const int code = static_cast<int>(error);
    if (status >= 500) return true;
#ifdef Q_OS_WASM
    // In the browser a request that got no answer at all was refused before it reached the source (a site that does
    // not allow cross-origin requests) or the page is offline: the source cannot be reached from here.
    if (status == 0) return true;
#endif
    return (code >= 1 && code <= 199) || (code >= 401 && code <= 499);
}

// An error page is kept only this far: its status decides the answer.
constexpr qint64 kErrorBytes = qint64{64} * 1024;
constexpr qint64 kChunkBytes = 1 << 20;  // what one read takes from a reply, and what Qt may hold before it

// Appends at most `most` bytes from `device` to `out`, a chunk at a time, so the buffer grows with what arrives and
// never with what was asked. False when the device reports a read error (not at its end).
bool read_some(QIODevice& device, qint64 most, QByteArray& out) {
    while (most > 0) {
        const qint64 chunk = std::min(most, kChunkBytes);
        const qsizetype at = out.size();
        out.resize(at + static_cast<qsizetype>(chunk));  // a chunk is small; qsizetype is 32-bit in WebAssembly
        const qint64 got = device.read(out.data() + at, chunk);
        out.resize(at + static_cast<qsizetype>(std::max<qint64>(got, 0)));
        if (got < 0) return false;
        if (got == 0) return true;  // nothing more now (a file at its end, a reply waiting for more)
        most -= got;
    }
    return true;
}

// The caller's bound as Qt counts bytes, and in the browser never past its full-read bound (edi ADR-0110).
qint64 bounded(std::uint64_t limit) {
#ifdef Q_OS_WASM
    limit = std::min(limit, web_read_bytes);
#endif
    return static_cast<qint64>(std::min<std::uint64_t>(limit, static_cast<std::uint64_t>(INT64_MAX)));
}

bool success(int status) { return status >= 200 && status < 300; }

std::atomic<bool> reads_stopped{false};

}  // namespace

void stop_worker_reads() {
    reads_stopped = true;
    edi::end_scan_waits();
}
bool worker_reads_stopped() { return reads_stopped; }

#ifndef Q_OS_WASM
edi::online::FileReply download_to_file(const std::string& url, const std::string& path, std::uint64_t limit) {
    return download_watched(url, path, limit, [](qint64, qint64) { return !edi::scan_wait_cancelled(); });
}

namespace {
// Ends `answer` once nothing more arrives: the reason the file was not kept, or ok.
void conclude(edi::online::FileReply& answer, const std::string& url, const std::string& path, std::uint64_t limit,
              bool too_long, bool stopped, bool unwritten) {
    if (too_long) {
        answer.error = url + " is longer than the " + std::to_string(limit) + " bytes its link records";
    } else if (stopped) {
        answer.error = url + " was not downloaded: the download was stopped";
    } else if (unwritten) {
        answer.error = path + " could not be written";
    } else {
        answer.ok = true;
    }
}

// Keeps one piece of a download; false once nothing more is wanted.
using TakePiece = std::function<bool(const QByteArray& piece)>;

// Hands a local file to `take` a piece at a time, `total` set to its size. False when it could not be read, with the
// reason in `answer`.
bool copy_local_file(const QUrl& address, const std::string& url, std::uint64_t limit, const TakePiece& take, qint64& total,
                     edi::online::FileReply& answer) {
    QFile source(address.isLocalFile() ? address.toLocalFile() : QString::fromStdString(url));
    if (!source.open(QIODevice::ReadOnly)) {
        answer.error = url + ": " + source.errorString().toStdString();
        answer.outage = !source.exists();
        return false;
    }
    total = source.size();
    // At most one byte past what is left, so a file that grew since is refused without reading on.
    for (;;) {
        const std::uint64_t left = limit - answer.bytes;
        const qint64 next = left >= static_cast<std::uint64_t>(kChunkBytes) ? kChunkBytes : static_cast<qint64>(left) + 1;
        QByteArray piece;
        if (!read_some(source, next, piece)) {
            answer.error = url + ": " + source.errorString().toStdString();
            return false;
        }
        if (piece.isEmpty() || !take(piece)) break;
    }
    return true;
}

// Hands what `reply` holds now to `take`, `total` set to the length its host declares; `stopped` may change with each
// piece. Of a refusal it counts the page's bytes in `error_page`, and sets `cut` when it ends a page that is too long.
void drain_reply(QNetworkReply& reply, const TakePiece& take, const bool& stopped, qint64& total, qint64& error_page, bool& cut) {
    const int status = reply.attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (!success(status)) {
        // An error page is read and dropped, never past its first part: its status decides the answer.
        error_page += reply.read(kErrorBytes + 1 - std::min(error_page, kErrorBytes)).size();
        if (error_page > kErrorBytes && !cut) {
            cut = true;
            reply.abort();
        }
        return;
    }
    if (const QVariant declared = reply.header(QNetworkRequest::ContentLengthHeader); declared.isValid())
        total = declared.toLongLong();
    while (!stopped && reply.bytesAvailable() > 0)
        if (!take(reply.read(kChunkBytes))) {
            reply.abort();
            return;
        }
}

// Why `reply` brought no file, and whether its host could not be reached. A page that was `cut` ended with an error of
// its own, so there the status alone decides.
void describe_failure(const QNetworkReply& reply, int status, bool cut, const std::string& url, edi::online::FileReply& answer) {
    answer.error = status > 0 && !success(status) ? url + " answered " + std::to_string(status)
                                                  : url + ": " + reply.errorString().toStdString();
    answer.outage = cut ? status >= 500 : unreachable_error(reply.error(), status);
}
}  // namespace

edi::online::FileReply download_watched(const std::string& url, const std::string& path, std::uint64_t limit,
                                        const DownloadGoing& going) {
    edi::online::FileReply answer;
    qint64 total = -1;
    bool stopped = going && !going(0, total);
    if (stopped) {
        answer.error = url + " was not downloaded: the download was stopped";
        return answer;
    }
    QFile out(QString::fromStdString(path));
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        answer.error = path + " could not be written";
        return answer;
    }
    const QUrl address(QString::fromStdString(url));
    bool too_long = false;
    bool unwritten = false;
    // Appends what arrived, as long as it stays within the limit.
    const TakePiece take = [&](const QByteArray& piece) {
        if (static_cast<std::uint64_t>(piece.size()) > limit - answer.bytes) {
            too_long = true;
            return false;
        }
        // Asked again before each piece, so nothing is written for a download nobody waits for.
        stopped = going && !going(static_cast<qint64>(answer.bytes), total);
        if (stopped) return false;
        if (out.write(piece) != piece.size()) {
            unwritten = true;
            return false;
        }
        answer.bytes += static_cast<std::uint64_t>(piece.size());
        stopped = going && !going(static_cast<qint64>(answer.bytes), total);
        return !stopped;
    };
    if (!address.isValid() || !address.scheme().startsWith(QLatin1String("http"))) {
        if (!copy_local_file(address, url, limit, take, total, answer)) return answer;
    } else {
        // This worker thread's own manager and loop: the GUI thread is never involved, and nothing is held in memory.
        QNetworkProxyFactory::setUseSystemConfiguration(true);
        QNetworkAccessManager manager;
        QNetworkRequest request(address);
        request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
        request.setTransferTimeout(60000);  // only a transfer that stalls for a minute fails
        const std::unique_ptr<QNetworkReply> reply(manager.get(request));
        reply->setReadBufferSize(kChunkBytes);  // Qt holds at most this much before it is drained
        qint64 error_page = 0;
        bool cut = false;
        const auto drain = [&] { drain_reply(*reply, take, stopped, total, error_page, cut); };
        QEventLoop loop;
        QObject::connect(reply.get(), &QNetworkReply::readyRead, &loop, drain);
        QObject::connect(reply.get(), &QNetworkReply::finished, &loop, &QEventLoop::quit);
        QTimer closing;
        QObject::connect(&closing, &QTimer::timeout, &loop, [&reply] {
            if (worker_reads_stopped()) reply->abort();
        });
        // A download nobody waits for ends also while its host sends nothing.
        QObject::connect(&closing, &QTimer::timeout, &loop, [&] {
            if (stopped || !going || going(static_cast<qint64>(answer.bytes), total)) return;
            stopped = true;
            reply->abort();
        });
        closing.start(100);
        if (!reply->isFinished()) loop.exec();
        if (!too_long && !unwritten && !stopped) drain();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (!too_long && !unwritten && !stopped && (reply->error() != QNetworkReply::NoError || !success(status))) {
            describe_failure(*reply, status, cut, url, answer);
            return answer;
        }
    }
    out.close();
    conclude(answer, url, path, limit, too_long, stopped, unwritten || out.error() != QFileDevice::NoError);
    return answer;
}
#endif

// The check is the core's (ADR-0075); the app keeps its translated wording for each kind of mismatch.
QString content_problem(const QByteArray& bytes, long long expected_bytes, const QString& sha256, const QString& name) {
    edi::online::File expected;
    expected.bytes = expected_bytes;
    expected.sha256 = sha256.toStdString();
    switch (edi::online::content_mismatch(std::string_view(bytes.constData(), static_cast<std::size_t>(bytes.size())), expected)) {
        case edi::online::Mismatch::size:
            return QCoreApplication::translate("OnlineSearch", "%1 has %2 bytes, not the %3 the index records")
                .arg(name).arg(bytes.size()).arg(expected_bytes);
        case edi::online::Mismatch::digest:
            return QCoreApplication::translate("OnlineSearch", "%1 does not match the digest the index records").arg(name);
        case edi::online::Mismatch::none:
            break;
    }
    return {};
}

QUrl joined_url(const QString& base, const QString& path) {
    // A full URL (a web address's file) stands alone; a one-letter scheme is a Windows drive, not a URL.
    if (const QUrl absolute(path); absolute.scheme().size() > 1) return absolute;
    QString root = base;
    while (root.endsWith(u'/')) root.chop(1);
    QUrl url(root + u'/' + path);
    if (url.scheme().isEmpty()) return QUrl::fromLocalFile(root + u'/' + path);
    return url;
}

namespace {
// One step of a core read (ADR-0075): fetch the location the core names, report the result, and go on while the core
// names another. The core decides fallback; this file only transports.
void fetch_step(QObject* owner, QNetworkAccessManager*& manager, const std::shared_ptr<edi::online::FileRead>& read,
                const FetchDone& done, const FetchProgress& progress, const std::shared_ptr<FetchStop>& stop) {
    const QString location = QString::fromStdString(read->url());
    QUrl url(location);
    if (url.scheme().isEmpty()) url = QUrl::fromLocalFile(location);
    fetch_url(owner, manager, url, read->limit(),
              [owner, &manager, read, done, progress, stop](const QByteArray& bytes, const QString& error, bool unreachable) {
                  if (error.isEmpty()) {
                      done(bytes, {}, false);
                      return;
                  }
                  read->failed(error.toStdString(), unreachable);
                  if (!read->done()) {
                      fetch_step(owner, manager, read, done, progress, stop);
                      return;
                  }
                  done({}, error, unreachable);
              }, progress, stop);
}
}  // namespace

void fetch_from(QObject* owner, QNetworkAccessManager*& manager, const QStringList& bases, const QString& path,
                std::uint64_t limit, const FetchDone& done, const FetchProgress& progress,
                const std::shared_ptr<FetchStop>& stop) {
    if (bases.isEmpty()) {
        done({}, QCoreApplication::translate("OnlineSearch", "No location to read %1 from").arg(path), true);
        return;
    }
    std::vector<std::string> locations;
    for (const QString& base : bases) locations.push_back(base.toStdString());
    auto read = std::make_shared<edi::online::FileRead>(std::move(locations), path.toStdString());
    read->at_most(limit);
    fetch_step(owner, manager, read, done, progress, stop);
}

void fetch_url(QObject* owner, QNetworkAccessManager*& manager, const QUrl& url, std::uint64_t limit_bytes,
               const FetchDone& done, const FetchProgress& progress, const std::shared_ptr<FetchStop>& stop) {
    if (stop && stop->stopped()) return;
    const qint64 limit = bounded(limit_bytes);
    const auto longer = [limit](const QString& what) {
#ifdef Q_OS_WASM
        if (static_cast<std::uint64_t>(limit) == web_read_bytes)
            return QCoreApplication::translate("OnlineSearch", "%1 is larger than the %2 MB the web app can load. Use the desktop app for it.")
                .arg(QUrl(what).fileName()).arg(web_read_bytes / 1'000'000);
#endif
        return QCoreApplication::translate("OnlineSearch", "%1 is longer than the %2 bytes expected").arg(what).arg(limit);
    };
    if (url.isLocalFile() || url.scheme().isEmpty()) {
        const QString path = url.isLocalFile() ? url.toLocalFile() : url.toString();
        QTimer::singleShot(0, owner, [path, done, progress, limit, longer, stop, receiver = QPointer<QObject>(owner)] {
            if (stop && stop->stopped()) return;
            QFile file(path);
            if (!file.exists()) {
                done({}, QCoreApplication::translate("OnlineSearch", "%1 does not exist").arg(path), true);
                return;
            }
            if (file.size() > limit) {
                done({}, longer(path), false);
                return;
            }
            if (!file.open(QIODevice::ReadOnly)) {
                done({}, QCoreApplication::translate("OnlineSearch", "%1 cannot be read").arg(path), false);
                return;
            }
            // To the limit and one byte past it, never to the end: the file can grow after its size was taken.
            QByteArray bytes;
            if (!read_some(file, limit < std::numeric_limits<qint64>::max() ? limit + 1 : limit, bytes)) {
                done({}, QCoreApplication::translate("OnlineSearch", "%1 cannot be read").arg(path), false);
                return;
            }
            if (bytes.size() > limit) {
                done({}, longer(path), false);
                return;
            }
            if (progress) progress(bytes.size(), bytes.size());
            if (receiver) done(bytes, {}, false);
        });
        return;
    }
#if defined(__EMSCRIPTEN__)
    // The browser's own fetch, bounded as the body arrives: Qt's reply here would hold the whole body first.
    // Cancel aborts the browser's request itself, so the body stops arriving and nothing of it is kept.
    auto web_key = std::make_shared<int>(0);
    const int id = web_fetch(url.toString(), {}, limit, kErrorBytes, progress,
              [done, url, longer, stop, web_key, receiver = QPointer<QObject>(owner)](const WebAnswer& answer) {
        if (stop) stop->forget(*web_key);
        if (!receiver) return;
        if (answer.over) {
            qCWarning(lcOnline, "%s", qPrintable(longer(url.toString())));
            done({}, longer(url.toString()), false);
            return;
        }
        if (!answer.error.isEmpty() || !success(answer.status)) {
            const QString what =
                answer.status > 0
                    ? QCoreApplication::translate("OnlineSearch", "%1 answered %2").arg(url.toString()).arg(answer.status)
                    : QCoreApplication::translate("OnlineSearch", "%1: %2").arg(url.toString(), answer.error);
            qCWarning(lcOnline, "%s", qPrintable(what));
            done({}, what, answer.status == 0 || answer.status >= 500);
            return;
        }
        done(answer.bytes, {}, false);
    });
    if (stop) *web_key = stop->on_stop([id] { web_fetch_abort(id); });
    return;
#endif
    if (manager == nullptr) {
        // The system's proxy (on Linux the http_proxy environment) and a transfer timeout, so a request behind a proxy
        // neither bypasses it nor hangs without a word.
        QNetworkProxyFactory::setUseSystemConfiguration(true);
        manager = new QNetworkAccessManager(owner);
        manager->setTransferTimeout(30000);
    }
    QNetworkRequest request(url);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setTransferTimeout(30000);
    QNetworkReply* reply = manager->get(request);
    reply->setReadBufferSize(kChunkBytes);  // on the desktop Qt holds at most this much before it is drained
    if (progress) QObject::connect(reply, &QNetworkReply::downloadProgress, owner, progress);
    const int key = stop ? stop->on_stop([reply = QPointer<QNetworkReply>(reply)] {
        if (reply) reply->abort();
    }) : 0;
    // The body is drained as it arrives, so Qt's buffer never holds it whole, and refused once it passes the limit (a
    // declared length past it refuses at once); an error page is kept only to its start.
    struct Body {
        QByteArray bytes;
        bool over = false;
        bool cut = false;
    };
    auto body = std::make_shared<Body>();
    const auto take = [reply, body, limit] {
        if (body->over || body->cut) return;
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const bool ok = status == 0 || success(status);
        const qint64 keep = ok ? limit : kErrorBytes;
        const QVariant declared = reply->header(QNetworkRequest::ContentLengthHeader);
        if (ok && declared.isValid() && declared.toLongLong() > keep) {
            body->over = true;
            reply->abort();
            return;
        }
        // At most one byte past what is kept, so nothing larger than the limit is ever held.
        QByteArray piece;
        read_some(*reply, keep + 1 - body->bytes.size(), piece);  // an error ends the reply, reported in finished
        if (body->bytes.size() + piece.size() > keep) {
            body->bytes.append(piece.left(static_cast<qsizetype>(keep - body->bytes.size())));
            (ok ? body->over : body->cut) = true;
            reply->abort();
            return;
        }
        body->bytes.append(piece);
    };
    QObject::connect(reply, &QNetworkReply::metaDataChanged, owner, take);
    QObject::connect(reply, &QNetworkReply::readyRead, owner, take);
    QObject::connect(reply, &QNetworkReply::finished, owner,
                     [reply, done, url, progress, body, take, longer, stop, key, receiver = QPointer<QObject>(owner)] {
        reply->deleteLater();
        if (stop) {
            stop->forget(key);
            if (stop->stopped()) return;
        }
        take();
        const int answered = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (body->over) {
            qCWarning(lcOnline, "%s", qPrintable(longer(url.toString())));
            done({}, longer(url.toString()), false);
            return;
        }
        if (body->cut) {
            const QString what = QCoreApplication::translate("OnlineSearch", "%1 answered %2").arg(url.toString()).arg(answered);
            qCWarning(lcOnline, "%s", qPrintable(what));
            done({}, what, answered >= 500);
            return;
        }
        if (reply->error() != QNetworkReply::NoError) {
            const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            const QString what = status > 0 ? QCoreApplication::translate("OnlineSearch", "%1 answered %2").arg(url.toString()).arg(status)
                                            : QCoreApplication::translate("OnlineSearch", "%1: %2").arg(url.toString(), reply->errorString());
            qCWarning(lcOnline, "%s", qPrintable(what));
            done({}, what, unreachable_error(reply->error(), status));
            return;
        }
        const QByteArray bytes = std::move(body->bytes);
        if (progress) progress(bytes.size(), bytes.size());
        if (receiver) done(bytes, {}, false);
    });
}

}  // namespace edi_app
