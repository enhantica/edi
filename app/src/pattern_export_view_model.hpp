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

#include "edi/worker.hpp"

namespace edi_app {

class ExperimentViewModel;
class ProjectViewModel;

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
    // Files every dataset's patterns take, and whether they are enough to ask first; `allSize` is their size in words.
    Q_INVOKABLE int allFiles() const;
    Q_INVOKABLE bool allLarge() const;
    Q_INVOKABLE QString allSize() const;
    // Writes the shown pattern to `file`, or downloads it when `file` is empty (the browser).
    Q_INVOKABLE void saveShown(const QUrl& file);
    // Writes every dataset's patterns into `folder`, or downloads them as one zip when it is empty.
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
    int done_ = 0;
    int total_ = 0;
};

}  // namespace edi_app
