// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_APP_RANGE_FETCH_HPP
#define EDI_APP_RANGE_FETCH_HPP

#include <QObject>

#include <memory>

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

    // Whether a read on the GUI thread may get RangePending: only a read that tries again on rangeArrived() sets it.
    // Any other read there (a fit in the single-thread browser build) gets an answer that the source cannot be
    // reached now, an ordinary error, instead of an exception it does not expect.
    void setWaitable(bool waitable);

   signals:
    void rangeArrived();

   private:
    struct State;
    std::shared_ptr<State> state_;
};

}  // namespace edi_app

#endif
