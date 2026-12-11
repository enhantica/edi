// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <QByteArray>
#include <QObject>
#include <QString>
#include <QUrl>

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <utility>

#include "edi/online_fetch.hpp"

class QNetworkAccessManager;

namespace edi_app {
/// The largest body the web app reads into memory: 50 MB loaded three times out of three in Chrome with 43 % of its
/// memory to spare, 100 MB did not (edi ADR-0110). Every read in the browser is bounded by it.
inline constexpr std::uint64_t web_read_bytes = 50'000'000;

/// Cancel's hold on the requests in flight: stop() ends each at once, its connection closed and its callback never
/// called, so nothing it received is kept, checked or written. Used on the GUI thread only.
class FetchStop {
   public:
    bool stopped() const { return stopped_; }
    /// Calls `abort` on stop, or now when stop was called already; the key forgets it once its request ends.
    int on_stop(std::function<void()> abort) {
        if (stopped_) {
            abort();
            return 0;
        }
        aborts_.emplace(++last_, std::move(abort));
        return last_;
    }
    void forget(int key) { aborts_.erase(key); }
    void stop() {
        stopped_ = true;
        // Taken out first: an abort can end its request, and so call forget, at once.
        const auto aborts = std::exchange(aborts_, {});
        for (const auto& [key, abort] : aborts) abort();
    }

   private:
    bool stopped_ = false;
    int last_ = 0;
    std::map<int, std::function<void()>> aborts_;
};

/// Transfer counts; an unknown expected size is negative.
using FetchProgress = std::function<void(qint64 received, qint64 total)>;

/// A fetch's outcome: the bytes, else an error and whether the host or file could not be reached at all (as
/// opposed to answering with a refusal), which is what offers an alternative source (ADR-0068).
using FetchDone = std::function<void(const QByteArray& bytes, const QString& error, bool unreachable)>;

/// Read `url`: a local file or folder path on the next event-loop turn (so every source has one asynchronous
/// shape), or http(s) through `manager`, created on first use under `owner`. A missing local file counts as
/// unreachable, the offline stand-in for a host that does not answer. Optional progress
/// reports transfer bytes; callbacks stop when owner is destroyed. A body past `limit` bytes is refused while it
/// arrives (edi::online::Transport's rule); in the browser no limit passes web_read_bytes. Once `stop` is stopped the
/// request ends and `done` is not called.
void fetch_url(QObject* owner, QNetworkAccessManager*& manager, const QUrl& url, std::uint64_t limit,
               const FetchDone& done, const FetchProgress& progress = {}, const std::shared_ptr<FetchStop>& stop = {});

/// `base` joined with a relative `path`: a URL stays a URL, a bare folder becomes a file URL.
QUrl joined_url(const QString& base, const QString& path);

/// `path` from the first of `bases` that serves it: the next location is tried only when the one before was
/// unavailable (an outage, by class), never for an answer such as a 404; `done` gets the last failure, unreachable
/// only when every location was. At most `limit` bytes, as fetch_url.
void fetch_from(QObject* owner, QNetworkAccessManager*& manager, const QStringList& bases, const QString& path,
                std::uint64_t limit, const FetchDone& done, const FetchProgress& progress = {},
                const std::shared_ptr<FetchStop>& stop = {});

#ifndef Q_OS_WASM
/// The file at `url` written to `path` as it arrives, at most `limit` bytes (edi::online::FileTransport). Blocks; for
/// a worker thread, never the GUI thread. The browser has none: it reads a whole file in memory, within its bound.
edi::online::FileReply download_to_file(const std::string& url, const std::string& path, std::uint64_t limit);
/// The same, telling `going` the bytes received and the expected size (negative when unknown) as they arrive, on this
/// thread; once it answers false the download ends as not loaded.
using DownloadGoing = std::function<bool(qint64 received, qint64 total)>;
edi::online::FileReply download_watched(const std::string& url, const std::string& path, std::uint64_t limit,
                                        const DownloadGoing& going);
#endif

/// The app is closing: a worker's read that waits for the network, or for the GUI thread to ask it, ends as
/// unreachable, so the exit does not wait for a download. Set once, after the event loop has ended.
void stop_worker_reads();
bool worker_reads_stopped();

/// Why `bytes` is not the file the index describes: a size other than `expected_bytes` (when not negative) or a
/// SHA-256 other than `sha256` (when given). Empty when the content agrees or the index states neither.
QString content_problem(const QByteArray& bytes, long long expected_bytes, const QString& sha256, const QString& name);

}  // namespace edi_app
