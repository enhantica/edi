// SPDX-License-Identifier: BSD-3-Clause
#include "range_fetch.hpp"

#include "edi/scan_demand.hpp"

#include <QCoreApplication>
#include <QNetworkAccessManager>
#include <QNetworkProxyFactory>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPointer>
#include <QThread>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <future>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <tuple>
#include <utility>

#include "online_fetch.hpp"
#include "web_fetch.hpp"

namespace edi_app {

namespace {
using Key = std::tuple<std::string, std::uint64_t, std::uint64_t>;
using Answer = std::function<void(const edi::online::RangeReply&)>;

// How long a worker waits for one block before it counts the source as unreachable. Each request also has Qt's own
// transfer timeout, so this only bounds a request that never ends.
constexpr auto kWorkerWait = std::chrono::minutes(2);

// Whether the answer came within `wait`. The GUI thread gives none once the project or the app is closing, and a
// cancelled job waits for none.
template <typename T>
bool answered_within(const std::future<T>& future, std::chrono::milliseconds wait, const std::atomic<bool>& closed) {
    const auto end = std::chrono::steady_clock::now() + wait;
    while (!closed && !worker_reads_stopped() && !edi::scan_wait_cancelled() && std::chrono::steady_clock::now() < end)
        if (future.wait_for(std::chrono::milliseconds(100)) == std::future_status::ready) return true;
    return false;
}

edi::online::RangeReply unreachable(const std::string& error) {
    edi::online::RangeReply reply;
    reply.reply.error = error;
    reply.reply.outage = true;
    return reply;
}
}  // namespace

struct RangeFetcher::State {
    QPointer<RangeFetcher> owner;
    QThread* thread = nullptr;
    QNetworkAccessManager* manager = nullptr;  // the owner's, used on its thread only
    std::mutex lock;
    // For reads on the GUI thread, by the attempt they belong to, taken when that attempt asks again.
    std::map<std::uint64_t, std::map<Key, edi::online::RangeReply>> answers;
    std::map<std::uint64_t, std::set<Key>> pending;
    std::map<std::uint64_t, std::map<std::string, std::shared_ptr<const void>>> awaited;  // the same for await()
    std::map<std::uint64_t, std::set<std::string>> awaiting;
    std::set<std::uint64_t> live;  // attempts begun and not yet forgotten
    std::uint64_t next_operation = 0;
    std::uint64_t operation = 0;  // the attempt reading on the owner's thread now; read and written there only
    std::uint64_t arrivals = 0;  // answers kept so far, under `lock`; a retry compares it with the count it began at
    std::atomic<bool> closed{false};  // set by close(): no thread waits for this fetcher any more

    // Runs on the owner's thread.
    void request(const Key& key, const Answer& done) {
#if defined(__EMSCRIPTEN__)
        // The browser's own fetch: a reply that is not 206 is answered before its body is read, and one longer than
        // the range is cancelled as it arrives (Qt's reply here would hold the whole body first).
        {
            const auto& [url, first, last] = key;
            const auto count = static_cast<qint64>(last - first) + 1;
            const QByteArray range = QByteArray("bytes=") + QByteArray::number(static_cast<qulonglong>(first)) + '-' +
                                     QByteArray::number(static_cast<qulonglong>(last));
            web_fetch(QString::fromStdString(url), range, count, 0, {}, [done, count, url](const WebAnswer& got) {
                edi::online::RangeReply answer;
                answer.status = got.over ? 206 : got.status;
                answer.content_range = got.over ? std::string() : got.content_range.toStdString();
                if (!got.error.isEmpty()) {
                    answer.reply.error = QCoreApplication::translate("OnlineSearch", "%1: %2")
                                             .arg(QString::fromStdString(url), got.error)
                                             .toStdString();
                    answer.reply.outage = true;
                } else if (got.status >= 500) {
                    // The host is down, not refusing ranges: the next location is tried, never a whole read here.
                    answer.reply.error = QCoreApplication::translate("OnlineSearch", "%1 answered %2")
                                             .arg(QString::fromStdString(url))
                                             .arg(got.status)
                                             .toStdString();
                    answer.reply.outage = true;
                } else {
                    // An answer; anything but the range asked has the core read the file whole.
                    answer.reply.ok = true;
                    if (got.status == 206 && !got.over && got.bytes.size() == count)
                        answer.reply.bytes.assign(got.bytes.constData(), static_cast<std::size_t>(got.bytes.size()));
                }
                done(answer);
            });
            return;
        }
#endif
        if (manager == nullptr) {
            QNetworkProxyFactory::setUseSystemConfiguration(true);
            manager = new QNetworkAccessManager(owner);
        }
        const auto& [url, first, last] = key;
        QNetworkRequest request(QUrl(QString::fromStdString(url)));
        request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
        request.setTransferTimeout(30000);
        request.setRawHeader("Range", QByteArray("bytes=") + QByteArray::number(static_cast<qulonglong>(first)) + '-' +
                                          QByteArray::number(static_cast<qulonglong>(last)));
        QNetworkReply* reply = manager->get(request);
        const auto count = static_cast<qint64>(last - first) + 1;
        // A host that answers anything but 206, or sends more than the range, is not read on: the whole file must
        // not arrive through a request for one block.
        auto refused = std::make_shared<int>(0);
        QObject::connect(reply, &QNetworkReply::metaDataChanged, reply, [reply, refused] {
            const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            if (status != 0 && status != 206) {
                *refused = status;
                reply->abort();
            }
        });
        QObject::connect(reply, &QNetworkReply::readyRead, reply, [reply, refused, count] {
            if (reply->bytesAvailable() > count) {
                *refused = 206;
                reply->abort();
            }
        });
        QObject::connect(reply, &QNetworkReply::finished, reply, [reply, refused, done, count] {
            reply->deleteLater();
            edi::online::RangeReply answer;
            answer.status = *refused != 0 ? *refused : reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            answer.content_range = reply->rawHeader("Content-Range").toStdString();
            if (*refused >= 500) {
                // The host is down, not refusing ranges: the next location is tried, never a whole read here.
                answer.reply.error = QCoreApplication::translate("OnlineSearch", "%1 answered %2")
                                         .arg(reply->url().toString())
                                         .arg(*refused)
                                         .toStdString();
                answer.reply.outage = true;
            } else if (*refused != 0) {
                // An answer, just not the range asked: the core reads the file whole.
                answer.reply.ok = true;
                if (*refused == 206) answer.content_range.clear();
            } else if (reply->error() != QNetworkReply::NoError) {
                const int code = static_cast<int>(reply->error());
                answer.reply.error = (answer.status > 0
                                          ? QCoreApplication::translate("OnlineSearch", "%1 answered %2")
                                                .arg(reply->url().toString())
                                                .arg(answer.status)
                                          : QCoreApplication::translate("OnlineSearch", "%1: %2")
                                                .arg(reply->url().toString(), reply->errorString()))
                                         .toStdString();
                answer.reply.outage = answer.status >= 500 || (code >= 1 && code <= 199) || (code >= 401 && code <= 499);
            } else {
                const QByteArray bytes = reply->readAll();
                answer.reply.ok = true;
                if (bytes.size() == count) answer.reply.bytes.assign(bytes.constData(), static_cast<std::size_t>(bytes.size()));
            }
            done(answer);
        });
    }
};

RangeFetcher::RangeFetcher(QObject* parent) : QObject(parent), state_(std::make_shared<State>()) {
    state_->owner = this;
    state_->thread = thread();
}

RangeFetcher::~RangeFetcher() {
    close();
    const std::lock_guard guard(state_->lock);
    state_->manager = nullptr;  // a child, deleted with this object
}

void RangeFetcher::close() { state_->closed.store(true); }

std::uint64_t RangeFetcher::beginOperation() {
    const std::lock_guard guard(state_->lock);
    const std::uint64_t operation = ++state_->next_operation;
    state_->live.insert(operation);
    return operation;
}

void RangeFetcher::setOperation(std::uint64_t operation) { state_->operation = operation; }

void RangeFetcher::forgetAnswers(std::uint64_t operation) {
    const std::lock_guard guard(state_->lock);
    state_->live.erase(operation);
    state_->answers.erase(operation);
    state_->pending.erase(operation);
    state_->awaited.erase(operation);
    state_->awaiting.erase(operation);
}

std::uint64_t RangeFetcher::arrivals() const {
    const std::lock_guard guard(state_->lock);
    return state_->arrivals;
}

void RangeFetcher::retryAfterArrival(std::uint64_t seen, QObject* context, std::function<void()> retry) {
    // An answer may already have come, even inline before the read gave up: then the retry is not left waiting for
    // a signal that has gone by.
    if (arrivals() != seen) {
        QMetaObject::invokeMethod(context, std::move(retry), Qt::QueuedConnection);
        return;
    }
    auto once = std::make_shared<QMetaObject::Connection>();
    *once = connect(this, &RangeFetcher::rangeArrived, context, [once, retry = std::move(retry)] {
        QObject::disconnect(*once);
        retry();
    });
}

RangeFetcher::Await RangeFetcher::awaiter() {
    return [state = state_](const std::string& key, const std::function<void(Answered)>& begin,
                            std::chrono::milliseconds wait) -> std::shared_ptr<const void> {
    if (QThread::currentThread() == state->thread) {
        const std::uint64_t operation = state->operation;
        {
            const std::lock_guard guard(state->lock);
            const auto held = state->awaited.find(operation);
            if (held != state->awaited.end())
                if (const auto found = held->second.find(key); found != held->second.end()) {
                // Kept until the attempt ends (forgetAnswers): a read that starts again takes it again, never
                // asking a second time for an answer it already had.
                return found->second;
            }
            if (operation == 0 || state->live.count(operation) == 0) return nullptr;
            if (!state->awaiting[operation].insert(key).second) throw RangePending{};
        }
        begin([state, key, operation](std::shared_ptr<const void> answer) {
            {
                const std::lock_guard guard(state->lock);
                if (state->live.count(operation) == 0) return;  // that attempt has ended
                state->awaiting[operation].erase(key);
                state->awaited[operation][key] = std::move(answer);
            }
            {
                const std::lock_guard guard(state->lock);
                ++state->arrivals;
            }
            if (state->owner) emit state->owner->rangeArrived();
        });
        throw RangePending{};
    }
    // Another thread waits for the GUI thread to ask. An answer arriving after the wait ended is dropped, and only
    // then is a scan file's download slot the wait held freed (edi::defer_scan_request).
    struct Reply {
        std::promise<std::shared_ptr<const void>> promise;
        std::mutex lock;
        bool answered = false;
        std::function<void()> settled;
    };
    auto reply = std::make_shared<Reply>();
    std::future<std::shared_ptr<const void>> future = reply->promise.get_future();
    const QPointer<RangeFetcher> owner = state->owner;
    if (owner == nullptr) return nullptr;
    const bool queued = QMetaObject::invokeMethod(owner, [begin, reply] {
        begin([reply](std::shared_ptr<const void> answer) {
            std::function<void()> settled;
            {
                const std::lock_guard held(reply->lock);
                if (reply->answered) return;
                reply->answered = true;
                settled = std::move(reply->settled);
            }
            reply->promise.set_value(std::move(answer));
            if (settled) settled();
        });
    }, Qt::QueuedConnection);
    if (!queued) return nullptr;
    // Waited in slices, so a closed fetcher, a cancelled fit (Stop) or the app closing ends the wait at once, never only at `wait`.
    const auto until = std::chrono::steady_clock::now() + wait;
    while (future.wait_for(std::chrono::milliseconds(100)) != std::future_status::ready) {
        if (state->closed.load() || edi::scan_wait_cancelled() || worker_reads_stopped() ||
            std::chrono::steady_clock::now() >= until) {
            const std::lock_guard held(reply->lock);
            if (reply->answered) break;  // came just now: taken below
            reply->settled = edi::defer_scan_request();
            return nullptr;
        }
    }
    return future.get();
    };
}

edi::online::RangeTransport RangeFetcher::transport() {
    return [state = state_](const std::string& url, std::uint64_t first, std::uint64_t last) {
        const Key key{url, first, last};
        if (QThread::currentThread() == state->thread) {
            const std::uint64_t operation = state->operation;
            {
                const std::lock_guard guard(state->lock);
                const auto held = state->answers.find(operation);
                if (held != state->answers.end())
                    if (const auto found = held->second.find(key); found != held->second.end()) {
                    return found->second;  // kept until the attempt ends, as await()'s answers are
                }
                if (state->owner == nullptr) return unreachable(url + ": the project is closed");
                if (operation == 0 || state->live.count(operation) == 0)
                    return unreachable(url + ": this read cannot wait for the network");
                if (!state->pending[operation].insert(key).second) throw RangePending{};
            }
            state->request(key, [state, key, operation](const edi::online::RangeReply& answer) {
                {
                    const std::lock_guard guard(state->lock);
                    if (state->live.count(operation) == 0) return;  // that attempt has ended
                    state->pending[operation].erase(key);
                    state->answers[operation][key] = answer;
                }
                {
                    const std::lock_guard guard(state->lock);
                    ++state->arrivals;
                }
                if (state->owner) emit state->owner->rangeArrived();
            });
            throw RangePending{};
        }
        // Another thread waits for the GUI thread to fetch it.
        // A request given up on frees the scan file slot it held only once its reply comes (edi::defer_scan_request).
        struct Reply {
            std::promise<edi::online::RangeReply> promise;
            std::mutex lock;
            bool answered = false;
            std::function<void()> settled;
        };
        auto reply = std::make_shared<Reply>();
        std::future<edi::online::RangeReply> future = reply->promise.get_future();
        const QPointer<RangeFetcher> owner = state->owner;
        if (owner == nullptr) return unreachable(url + ": the project is closed");
        const bool queued = QMetaObject::invokeMethod(owner, [state, key, reply] {
            state->request(key, [reply](const edi::online::RangeReply& answer) {
                std::function<void()> settled;
                {
                    const std::lock_guard held(reply->lock);
                    if (reply->answered) return;
                    reply->answered = true;
                    settled = std::move(reply->settled);
                }
                reply->promise.set_value(answer);
                if (settled) settled();
            });
        }, Qt::QueuedConnection);
        if (!queued) return unreachable(url + ": the project is closed");
        if (!answered_within(future, kWorkerWait, state->closed)) {
            const std::lock_guard held(reply->lock);
            if (!reply->answered) {
                reply->settled = edi::defer_scan_request();
                // Says nothing of the address: the project may stay open, and reads on from it.
                if (edi::scan_wait_cancelled()) throw edi::ScanClosed(url);
                return unreachable(url + ": no answer in time");
            }
        }
        return future.get();
    };
}

}  // namespace edi_app
