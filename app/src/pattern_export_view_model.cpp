// SPDX-License-Identifier: BSD-3-Clause
#include "pattern_export_view_model.hpp"

#include <QDir>
#include <QFileInfo>
#include <QPointer>
#include <QSaveFile>
#include <algorithm>
#include <stdexcept>

#include "edi/pattern_export.hpp"
#include "edi/report_save.hpp"
#include "experiment_view_model.hpp"
#include "project_view_model.hpp"
#include "scan_session.hpp"
#include "web_files.hpp"

namespace edi_app {

namespace {

std::vector<std::string> experiment_names(const edi::Project& project) {
    std::vector<std::string> names;
    for (const auto& experiment : project.experiments) names.push_back(experiment->name.value());
    return names;
}

}  // namespace

PatternExport::PatternExport(ProjectViewModel& project) : QObject(&project), project_(project) {}

PatternExport::~PatternExport() { worker_.reset(); }

QString PatternExport::sizeText(std::uint64_t bytes) {
    const double mb = static_cast<double>(bytes) / 1e6;
    if (mb >= 1000.0) return tr("about %1 GB").arg(mb / 1000.0, 0, 'f', 1);
    return tr("about %1 MB").arg(std::max(1, static_cast<int>(mb + 0.5)));
}

QString PatternExport::shownName() const {
    const edi::Project& project = project_.project();
    const std::size_t shown = project_.shownExperimentPlace();
    if (const ScanSession* session = project_.scanSession()) {
        const edi::ScanDatasets& listing = session->datasets();
        const int dataset = project_.currentDataset();
        if (dataset >= 0 && dataset < static_cast<int>(listing.files.size())) {
            const auto names = edi::pattern_file_names(
                listing.files, listing.joint() ? experiment_names(project) : std::vector<std::string>());
            const auto& own = names[static_cast<std::size_t>(dataset)];
            return QString::fromStdString(own[std::min(shown, own.size() - 1)]);
        }
    }
    if (shown >= project.experiments.size()) return {};
    return QString::fromStdString(edi::pattern_file_names({project.experiments[shown]->name.value()}, {}).front().front());
}

int PatternExport::allFiles() const {
    const ScanSession* session = project_.scanSession();
    if (session == nullptr) return 0;
    return static_cast<int>(
        edi::estimate_scan_patterns(project_.scanTemplateOrModel(), session->datasets().files.size()).files);
}

bool PatternExport::allLarge() const {
    const ScanSession* session = project_.scanSession();
    return session != nullptr &&
           edi::estimate_scan_patterns(project_.scanTemplateOrModel(), session->datasets().files.size()).large();
}

QString PatternExport::allSize() const {
    const ScanSession* session = project_.scanSession();
    if (session == nullptr) return {};
    return sizeText(edi::estimate_scan_patterns(project_.scanTemplateOrModel(), session->datasets().files.size()).bytes);
}

void PatternExport::write(const QUrl& file, const QString& name, const QByteArray& bytes) {
    if (file.isEmpty()) {
        if (!WebFiles::download(bytes, name)) emit failed(tr("%1 could not be downloaded").arg(name));
        return;
    }
    QSaveFile out(file.toLocalFile());
    if (!out.open(QIODevice::WriteOnly) || out.write(bytes) != bytes.size() || !out.commit()) {
        emit failed(tr("%1 could not be written: %2").arg(QDir::toNativeSeparators(file.toLocalFile()), out.errorString()));
        return;
    }
    emit saved(tr("Saved %1").arg(QDir::toNativeSeparators(file.toLocalFile())));
}

void PatternExport::saveShown(const QUrl& file) {
    const ExperimentViewModel* experiment = project_.currentExperiment();
    if (experiment == nullptr) return;
    std::string text;
    try {
        const edi::Project& project = project_.project();
        const edi::PatternSource& pattern = experiment->patternSource();
        // A single crystal's chart holds its reflections; a powder's is the pattern drawn, a running fit's included.
        text = pattern.single_crystal ? edi::experiment_csv(project, project_.shownExperimentPlace())
                                      : edi::pattern_csv(pattern, edi::pattern_axis_name(project, project_.shownExperimentPlace()));
    } catch (const std::exception& refusal) {
        emit failed(QString::fromUtf8(refusal.what()));
        return;
    }
    if (text.empty()) {
        emit failed(tr("There is no pattern to save yet"));
        return;
    }
    write(file, shownName(), QByteArray::fromStdString(text));
}

void PatternExport::saveAll(const QUrl& folder) {
    if (saving() || project_.scanSession() == nullptr) return;
    if (!worker_) {
        worker_ = std::make_unique<edi::work::Worker>([this](edi::work::Delivery delivery) {
            QMetaObject::invokeMethod(this, std::move(delivery), Qt::QueuedConnection);
        });
    }
    total_ = static_cast<int>(project_.scanSession()->datasets().files.size());
    done_ = 0;
    // The project as it is now; the export never touches the open one.
    auto scan = std::make_shared<const edi::Project>(project_.scanTemplateOrModel());
    const QString target = folder.toLocalFile();
    const QString zip = QString::fromStdString(scan->metadata.name) + QStringLiteral("-patterns.zip");
    ticket_ = worker_->submit("patterns", [this, scan, target, zip](const edi::work::CancelToken& token,
                                                                    const edi::work::Emit& emit_delivery) -> edi::work::Delivery {
        edi::PatternsWritten result;
        QString error;
        QByteArray archive;
        try {
            const edi::ScanPatterns patterns(*scan);
            QList<QPair<QString, QByteArray>> entries;
            result = edi::export_scan_patterns(
                patterns,
                [&](const std::string& name, const std::string& text) {
                    if (target.isEmpty()) entries.append({QString::fromStdString(name), QByteArray::fromStdString(text)});
                    else edi::write_pattern_file(target.toStdString(), {}, name, text);
                },
                [&token] { return token.cancelled(); },
                [this, &emit_delivery](std::size_t done) {
                    emit_delivery([this, done] {
                        done_ = static_cast<int>(done);
                        emit doneChanged();
                    });
                });
            if (target.isEmpty() && !result.cancelled && !entries.isEmpty()) archive = WebFiles::packFiles(entries);
        } catch (const std::exception& refusal) {
            error = QString::fromUtf8(refusal.what());
        }
        return [this, result = std::move(result), error, archive, target, zip] {
            ticket_ = 0;
            emit savingChanged();
            if (!error.isEmpty()) {
                emit failed(error);
                return;
            }
            if (result.cancelled) return;
            if (target.isEmpty() && !archive.isEmpty() && !WebFiles::download(archive, zip)) {
                emit failed(tr("%1 could not be downloaded").arg(zip));
                return;
            }
            if (!result.failed.empty()) {
                emit failed(tr("%1 files were saved. %2 datasets could not be calculated; the first, %3: %4")
                                .arg(result.files)
                                .arg(result.failed.size())
                                .arg(QString::fromStdString(result.failed.front().first),
                                     QString::fromUtf8(result.failed.front().second.c_str())));
                return;
            }
            emit saved(target.isEmpty() ? tr("Saved %1 files in %2").arg(result.files).arg(zip)
                                        : tr("Saved %1 files in %2").arg(result.files).arg(QDir::toNativeSeparators(target)));
        };
    });
    emit savingChanged();
    emit totalChanged();
    emit doneChanged();
}

void PatternExport::cancel() {
    if (ticket_ != 0) worker_->cancel(ticket_);
}

QString PatternExport::structureName() const {
    const edi::Project& project = project_.project();
    const int shown = project_.currentStructureIndex();
    if (shown < 0 || shown >= static_cast<int>(project.structures.size())) return {};
    // The same characters a pattern's name may hold.
    const std::string name = edi::pattern_file_names({project.structures[static_cast<std::size_t>(shown)]->name.value()}, {}).front().front();
    return QString::fromStdString(name.substr(0, name.size() - 4)) + QStringLiteral(".cif");
}

void PatternExport::saveStructure(const QUrl& file) {
    const edi::Project& project = project_.project();
    const int shown = project_.currentStructureIndex();
    if (shown < 0 || shown >= static_cast<int>(project.structures.size())) return;
    std::string text;
    try {
        text = edi::cif_report_file(edi::cif_structure_text(project, static_cast<std::size_t>(shown)));
    } catch (const std::exception& refusal) {
        emit failed(QString::fromUtf8(refusal.what()));
        return;
    }
    write(file, structureName(), QByteArray::fromStdString(text));
}

}  // namespace edi_app
