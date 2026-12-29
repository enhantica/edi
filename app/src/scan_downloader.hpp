// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_APP_SCAN_DOWNLOADER_HPP
#define EDI_APP_SCAN_DOWNLOADER_HPP

#include <QObject>
#include <QTimer>

#include <memory>
#include <string>
#include <vector>

namespace edi {
class ScanDemand;
}

namespace edi_app {

// Fetches a linked scan read on demand, never all at once (the owner, 2026-12-09): one file at a time read ahead (the
// scan's template file first, then the dataset the fit is at and the few after it, then the dataset the views show and
// the few after it), and on a second thread one file at a time that a view asked for and could not wait for, so a
// file slow to come holds up only its own slot. A dataset is local once every file of it is (a series point:
// all its banks). The counts and the arrivals reach the GUI thread in batches, never once per file.
class ScanDownloader : public QObject {
    Q_OBJECT
   public:
    // How many datasets after the shown one, or the fit's, are read ahead.
    static constexpr int kAhead = 4;

    explicit ScanDownloader(QObject* parent = nullptr);
    ScanDownloader(const ScanDownloader&) = delete;
    ScanDownloader& operator=(const ScanDownloader&) = delete;
    ScanDownloader(ScanDownloader&&) = delete;
    ScanDownloader& operator=(ScanDownloader&&) = delete;
    ~ScanDownloader() override;

    // The scan read on demand, or none (null): `datasets` holds each dataset's files, in scan order. The read-ahead
    // starts at once from the first dataset.
    void setScan(const std::shared_ptr<edi::ScanDemand>& demand, std::vector<std::vector<std::string>> datasets);
    // The dataset the views show, and the one the fit is at (-1: no fit running).
    void setShown(int dataset);
    // Read ahead before anything else (the scan's template file when the scan opens).
    void readFirst(const std::string& file);
    void setFitAt(int dataset);
    int localCount() const;
    int total() const;
    // The scan being downloaded, or none.
    std::shared_ptr<edi::ScanDemand> demand() const;

    // The program ends, no downloader is left: stops what they still copy into the cache and returns once it stopped.
    // One read or write the system does not answer (a lost network drive) still holds it up.
    static void settle();

    // One scan's downloads, shared with its threads: a fetch may wait for the GUI thread, so they are not joined when
    // the scan closes. Each ends on its own once its fetch returns, at the latest in settle().
    struct State;

   signals:
    // Batched: the counts changed, and files arrived that a view may now read, or could not be had.
    void countsChanged();
    void arrived();

   private:
    void stop();

    std::shared_ptr<State> state_;
    QTimer batch_;
};

}  // namespace edi_app

#endif  // EDI_APP_SCAN_DOWNLOADER_HPP
