// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <QByteArray>
#include <QList>
#include <QObject>
#include <QPair>
#include <QString>
#include <QUrl>
#include <QtQml/qqmlregistration.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "edi/worker.hpp"

namespace edi {
class Project;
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

   public:
    explicit PatternExport(ProjectViewModel& project);
    ~PatternExport() override;

    bool saving() const { return ticket_ != 0; }
    int done() const { return done_; }
    int total() const { return total_; }

    // The shown pattern's file name, with its .csv.
    Q_INVOKABLE QString shownName() const;
    // Takes the shown dataset's data now, as saveShown will write it, and returns its file name; empty, with `failed`,
    // when there is none or the chosen dataset is still being read. Asked before a file dialog opens, so an answer
    // later saves what was shown when it was asked, under the name it was offered.
    Q_INVOKABLE QString captureShown();
    // Drops what captureShown took, when its dialog was cancelled.
    Q_INVOKABLE void forgetShown() { captured_.reset(); }
    // Takes the scan as it is now, with the names of every file saveAll will write: the size, folder and replace
    // answers that follow are about this plan, and saveAll writes it, whatever changes in the meantime.
    Q_INVOKABLE void planAll();
    // Files every dataset's patterns take, and whether they are enough to ask first; `allSize` is their size in words.
    Q_INVOKABLE int allFiles() const;
    Q_INVOKABLE bool allLarge() const;
    Q_INVOKABLE QString allSize() const;
    // Writes the captured pattern (captureShown; captured now when there is none) to `file`, or downloads it when
    // `file` is empty (the browser).
    Q_INVOKABLE void saveShown(const QUrl& file);
    // How many of the planned files are already in `folder` (the desktop asks before replacing them). Those are the
    // files saveAll may then replace there; any other file already there is kept.
    Q_INVOKABLE int allExisting(const QUrl& folder);
    // Writes every dataset's patterns of the plan (planAll; made now when there is none) into `folder`, or downloads
    // them as one zip when it is empty. Refuses the scan's own data folder, whose files are the measurements, and a
    // plan whose scan has since been closed or replaced.
    Q_INVOKABLE void saveAll(const QUrl& folder);
    Q_INVOKABLE void cancel();
    // The shown structure alone, by the CIF report's writer.
    Q_INVOKABLE QString structureName() const;
    Q_INVOKABLE void saveStructure(const QUrl& file);

    // "about 180 MB".
    static QString sizeText(std::uint64_t bytes);

   signals:
    void savingChanged();
    void totalChanged();
    void doneChanged();
    // Written: what, and where.
    void saved(const QString& message);
    void failed(const QString& message);

   private:
    void write(const QUrl& file, const QString& name, const QByteArray& bytes);

    ProjectViewModel& project_;
    std::unique_ptr<edi::work::Worker> worker_;
    edi::work::Ticket ticket_ = 0;
    struct Captured {
        QString name;
        QByteArray bytes;
    };
    std::optional<Captured> captured_;
    struct Plan {
        std::shared_ptr<const edi::Project> scan;
        const ScanSession* session = nullptr;
        std::string directory;  // the scan's data folder, which tells a later session at the same address apart
        std::size_t datasets = 0;
        std::vector<std::string> names;
        QString folder;                // where allExisting looked
        std::set<std::string> replace;  // the files there the user agreed to replace
    };
    std::optional<Plan> plan_;
    int done_ = 0;
    int total_ = 0;
};

}  // namespace edi_app
