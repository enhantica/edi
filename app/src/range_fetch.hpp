// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_APP_RANGE_FETCH_HPP
#define EDI_APP_RANGE_FETCH_HPP

#include <QObject>

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>

#include "edi/online_fetch.hpp"

class QNetworkAccessManager;

namespace edi_app {

// Thrown by the range transport when a read on the GUI thread needs a block that is not here yet: the request is on
// its way, and the read is tried again once rangeArrived() says it came. Not a std::exception, so no handler that
// turns errors into messages takes it.
struct RangePending {};

// The app's HTTP range reader for a web-linked HDF5 series read in blocks (ADR-0130 §5). Requests always run on the
// GUI thread, as Qt's network requests must. A read on another thread (a fit on its worker) waits for its answer; a
// read on the GUI thread cannot wait, so it gets RangePending and asks again after rangeArrived(). A host that
// answers with anything but 206 and the range asked is reported as such, and the core then reads the file whole.
class RangeFetcher : public QObject {
    Q_OBJECT

   public:
    explicit RangeFetcher(QObject* parent = nullptr);
    ~RangeFetcher() override;
    RangeFetcher(const RangeFetcher&) = delete;
    RangeFetcher& operator=(const RangeFetcher&) = delete;
    RangeFetcher(RangeFetcher&&) = delete;
    RangeFetcher& operator=(RangeFetcher&&) = delete;

    // The transport for edi::online::serve_series_blocks. It may outlive this object: it then answers that the
    // source cannot be reached.
    edi::online::RangeTransport transport();

    // One attempt that tries again on rangeArrived() (a preparation, a Download's completion) and its retries: the
    // answers kept for its reads on the GUI thread are its own, so another attempt neither takes nor drops them.
    std::uint64_t beginOperation();
    // The attempt whose reads run on the GUI thread now (0: none). Only such a read may get RangePending; any other
    // read there (a fit in the single-thread browser build) gets an answer that the source cannot be reached now, an
    // ordinary error, instead of an exception it does not expect.
    void setOperation(std::uint64_t operation);
    // The project is closing: no thread waits for an answer any more, and no request starts.
    void close();
    // Whether close() was called, to ask from any thread, also once this object is gone.
    std::function<bool()> closed() const;

    // How many answers have come so far. A read that gets RangePending notes it before it starts, and passes it to
    // retryAfterArrival, which runs `retry` (queued, in `context`'s thread) once an answer has come after that count,
    // at once when one already has.
    std::uint64_t arrivals() const;
    // Answers for reads on the GUI thread stay kept while an attempt starts again and again, each read taking its own
    // again; the attempt drops its own here once it has ended, however it ended. An answer arriving after that is
    // not kept.
    void forgetAnswers(std::uint64_t operation);
    void retryAfterArrival(std::uint64_t seen, QObject* context, std::function<void()> retry);

    // Any other request that must start on the GUI thread (a collection read, a whole file), made blocking the same
    // way: `begin` runs there and calls its argument once with the answer. A read on another thread waits for it, up
    // to `wait`; a read on the GUI thread gets RangePending and asks again after rangeArrived(), when the answer kept
    // under `key` is taken. Null when it cannot be asked (closed, not waitable, or no answer in time). Like the
    // transport, it may outlive this object.
    using Answered = std::function<void(std::shared_ptr<const void>)>;
    using Await = std::function<std::shared_ptr<const void>(
        const std::string& key, const std::function<void(Answered)>& begin, std::chrono::milliseconds wait)>;
    Await awaiter();

   signals:
    void rangeArrived();

   private:
    struct State;
    std::shared_ptr<State> state_;
};

}  // namespace edi_app

#endif
