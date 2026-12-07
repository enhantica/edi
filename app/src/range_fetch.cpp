// SPDX-License-Identifier: BSD-3-Clause
#include "range_fetch.hpp"

#include <QCoreApplication>
#include <QNetworkAccessManager>
#include <QNetworkProxyFactory>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPointer>
#include <QThread>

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

namespace edi_app {

namespace {
using Key = std::tuple<std::string, std::uint64_t, std::uint64_t>;
using Answer = std::function<void(const edi::online::RangeReply&)>;

// How long a worker waits for one block before it counts the source as unreachable. Each request also has Qt's own
// transfer timeout, so this only bounds a request that never ends.
constexpr auto kWorkerWait = std::chrono::minutes(2);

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
    std::map<Key, edi::online::RangeReply> answers;  // for reads on the GUI thread, taken when asked again
    std::set<Key> pending;
    std::map<std::string, std::shared_ptr<const void>> awaited;  // the same for await()
    std::set<std::string> awaiting;
    bool waitable = false;  // read and written on the owner's thread only
    std::uint64_t arrivals = 0;  // answers kept so far, under `lock`; a retry compares it with the count it began at

    // Runs on the owner's thread.
    void request(const Key& key, const Answer& done) {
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
            if (*refused != 0) {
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
    const std::lock_guard guard(state_->lock);
    state_->manager = nullptr;  // a child, deleted with this object
}

void RangeFetcher::setWaitable(bool waitable) { state_->waitable = waitable; }

void RangeFetcher::forgetAnswers() {
    const std::lock_guard guard(state_->lock);
    state_->answers.clear();
    state_->awaited.clear();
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
        {
            const std::lock_guard guard(state->lock);
            if (const auto found = state->awaited.find(key); found != state->awaited.end()) {
                // Kept until the attempt ends (forgetAnswers): a read that starts again takes it again, never
                // asking a second time for an answer it already had.
                return found->second;
            }
            if (!state->waitable) return nullptr;
            if (!state->awaiting.insert(key).second) throw RangePending{};
        }
        begin([state, key](std::shared_ptr<const void> answer) {
            {
                const std::lock_guard guard(state->lock);
                state->awaiting.erase(key);
                state->awaited[key] = std::move(answer);
            }
            {
                const std::lock_guard guard(state->lock);
                ++state->arrivals;
            }
            if (state->owner) emit state->owner->rangeArrived();
        });
        throw RangePending{};
    }
    // Another thread waits for the GUI thread to ask. An answer arriving after the wait ended is dropped.
    auto promise = std::make_shared<std::promise<std::shared_ptr<const void>>>();
    auto once = std::make_shared<std::once_flag>();
    std::future<std::shared_ptr<const void>> future = promise->get_future();
    const QPointer<RangeFetcher> owner = state->owner;
    if (owner == nullptr) return nullptr;
    const bool queued = QMetaObject::invokeMethod(owner, [begin, promise, once] {
        begin([promise, once](std::shared_ptr<const void> answer) {
            std::call_once(*once, [&] { promise->set_value(std::move(answer)); });
        });
    }, Qt::QueuedConnection);
    if (!queued || future.wait_for(wait) != std::future_status::ready) return nullptr;
    return future.get();
    };
}

edi::online::RangeTransport RangeFetcher::transport() {
    return [state = state_](const std::string& url, std::uint64_t first, std::uint64_t last) {
        const Key key{url, first, last};
        if (QThread::currentThread() == state->thread) {
            {
                const std::lock_guard guard(state->lock);
                if (const auto found = state->answers.find(key); found != state->answers.end()) {
                    return found->second;  // kept until the attempt ends, as await()'s answers are
                }
                if (state->owner == nullptr) return unreachable(url + ": the project is closed");
                if (!state->waitable) return unreachable(url + ": this read cannot wait for the network");
                if (!state->pending.insert(key).second) throw RangePending{};
            }
            state->request(key, [state, key](const edi::online::RangeReply& answer) {
                {
                    const std::lock_guard guard(state->lock);
                    state->pending.erase(key);
                    state->answers[key] = answer;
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
        auto promise = std::make_shared<std::promise<edi::online::RangeReply>>();
        std::future<edi::online::RangeReply> future = promise->get_future();
        const QPointer<RangeFetcher> owner = state->owner;
        if (owner == nullptr) return unreachable(url + ": the project is closed");
        const bool queued = QMetaObject::invokeMethod(owner, [state, key, promise] {
            state->request(key, [promise](const edi::online::RangeReply& answer) { promise->set_value(answer); });
        }, Qt::QueuedConnection);
        if (!queued) return unreachable(url + ": the project is closed");
        if (future.wait_for(kWorkerWait) != std::future_status::ready) return unreachable(url + ": no answer in time");
        return future.get();
    };
}

}  // namespace edi_app
