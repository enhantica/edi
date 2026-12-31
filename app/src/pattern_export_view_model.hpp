// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <QByteArray>
#include <QList>
#include <QObject>
#include <QPair>
#include <QString>
#include <QUrl>
#include <QtQml/qqmlregistration.h>

#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "edi/worker.hpp"

namespace edi {
class Project;
struct ScanDatasets;
}

namespace edi_app {

class ExperimentViewModel;
class ProjectViewModel;
class ScanSession;

// Save data as CSV and Save structure as CIF (edi ADR-0145): the shown pattern's numbers, every dataset's of a scan, and
// the shown structure. The desktop writes where the user chose, the browser downloads, several files as one zip.
class PatternExport : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Belongs to a project")
    // While every dataset's pattern is being saved: how many are done, of how many.
    Q_PROPERTY(bool saving READ saving NOTIFY savingChanged)
    Q_PROPERTY(int done READ done NOTIFY doneChanged)
    Q_PROPERTY(int total READ total NOTIFY totalChanged)
    // Past the point where the files are put in place: Cancel is no longer accepted.
    Q_PROPERTY(bool finishing READ finishing NOTIFY finishingChanged)

   public:
    explicit PatternExport(ProjectViewModel& project);
    ~PatternExport() override;

    bool saving() const { return ticket_ != 0; }
    int done() const { return done_; }
    int total() const { return total_; }
    bool finishing() const { return finishing_; }

    // The shown pattern's file name, with its .csv.
    Q_INVOKABLE QString shownName() const;
    // Takes the shown dataset's data now, as saveShown will write it, and returns its file name; empty, with `failed`,
    // when there is none or the chosen dataset is still being read. Asked before a file dialog opens, so an answer
    // later saves what was shown when it was asked, under the name it was offered.
    Q_INVOKABLE QString captureShown();
    // Drops what captureShown took, when its dialog was cancelled.
    Q_INVOKABLE void forgetShown() { captured_.reset(); }
    // Takes the scan as it is now and its datasets as the session lists them, and returns the plan's number: the size
    // and folder answers that follow name it, and saveAll writes exactly its datasets, whatever changes in the
    // meantime. 0 when there is no scan. Reads no file.
    Q_INVOKABLE int planAll();
    // Files every dataset's patterns take, and whether they are enough to ask first; `allSize` is their size in words.
    Q_INVOKABLE int allFiles() const;
    Q_INVOKABLE bool allLarge() const;
    Q_INVOKABLE QString allSize() const;
    // Writes the captured pattern (captureShown; captured now when there is none) to `file`, or downloads it when
    // `file` is empty (the browser).
    Q_INVOKABLE void saveShown(const QUrl& file);
    // Writes the datasets of plan `plan` into a new folder `<scan>-patterns` it makes in `folder`, or downloads them as
    // `<scan>-patterns.zip` when `folder` is empty; with `plan` 0, a plan made now. Refuses a plan that is not the
    // current one, or whose scan has since been closed or replaced, a running fit, and the scan's own data folder.
    Q_INVOKABLE void saveAll(const QUrl& folder, int plan = 0);
    // Stops the save; false, keeping it running, once its files are being put in place or downloaded.
    Q_INVOKABLE bool cancel();
    /// Ends a save under way without a word, and leaves nothing of it: as the project closes, before its reads are cut
    /// off. False once the save has passed its commit point: every file is there, and the folder takes its name.
    bool stop();
    // The shown structure alone, by the CIF report's writer.
    Q_INVOKABLE QString structureName() const;
    Q_INVOKABLE void saveStructure(const QUrl& file);

    // "about 180 MB".
    static QString sizeText(std::uint64_t bytes);

   signals:
    void savingChanged();
    void totalChanged();
    void doneChanged();
    void finishingChanged();
    // Written: what, and where.
    void saved(const QString& message);
    void failed(const QString& message);

   private:
    void write(const QUrl& file, const QString& name, const QByteArray& bytes);

    ProjectViewModel& project_;
    std::unique_ptr<edi::work::Worker> worker_;
    edi::work::Ticket ticket_ = 0;
    static constexpr int kOpen = 0, kCancelled = 1, kCommitted = 2;
    std::shared_ptr<std::atomic<int>> outcome_;  // this save's commit point (kOpen until Cancel or the commit)
    bool finishing_ = false;
    struct Captured {
        QString name;
        QByteArray bytes;
    };
    std::optional<Captured> captured_;
    struct Plan {
        int id = 0;
        std::shared_ptr<const edi::Project> scan;
        std::shared_ptr<const edi::ScanDatasets> listing;  // the datasets the plan writes, as listed when it was made
        const ScanSession* session = nullptr;
        std::string directory;  // the scan's data folder, which tells a later session at the same address apart
        std::size_t datasets = 0;
    };
    std::optional<Plan> plan_;
    int plans_ = 0;
    int done_ = 0;
    int total_ = 0;
};

}  // namespace edi_app
