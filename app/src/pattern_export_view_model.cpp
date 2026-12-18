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
#include "experiment_models.hpp"
#include "experiment_view_model.hpp"
#include "fit_view_model.hpp"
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
        // The dataset the model holds, which is the pattern saved: the selection may already name the next one.
        const int dataset = project_.shownDataset();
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

namespace {

std::vector<std::string> planned_names(const edi::ScanDatasets& listing, const edi::Project& project) {
    std::vector<std::string> out;
    for (const auto& names :
         edi::pattern_file_names(listing.files, listing.joint() ? experiment_names(project) : std::vector<std::string>()))
        out.insert(out.end(), names.begin(), names.end());
    return out;
}

bool same_folder(const QString& a, const QString& b) {
    const QString first = QFileInfo(a).canonicalFilePath();
    return !first.isEmpty() && first == QFileInfo(b).canonicalFilePath();
}

}  // namespace

int PatternExport::planAll() {
    plan_.reset();
    const ScanSession* session = project_.scanSession();
    if (session == nullptr) return 0;
    Plan plan;
    plan.id = ++plans_;
    plan.scan = std::make_shared<const edi::Project>(project_.scanTemplateOrModel());
    plan.listing = std::make_shared<const edi::ScanDatasets>(session->datasets());
    plan.session = session;
    plan.directory = plan.listing->directory;
    plan.datasets = plan.listing->files.size();
    plan.names = planned_names(*plan.listing, *plan.scan);
    plan_ = std::move(plan);
    return plan_->id;
}

int PatternExport::allFiles() const {
    if (plan_) return static_cast<int>(edi::estimate_scan_patterns(*plan_->scan, plan_->datasets).files);
    const ScanSession* session = project_.scanSession();
    if (session == nullptr) return 0;
    return static_cast<int>(
        edi::estimate_scan_patterns(project_.scanTemplateOrModel(), session->datasets().files.size()).files);
}

bool PatternExport::allLarge() const {
    if (plan_) return edi::estimate_scan_patterns(*plan_->scan, plan_->datasets).large();
    const ScanSession* session = project_.scanSession();
    return session != nullptr &&
           edi::estimate_scan_patterns(project_.scanTemplateOrModel(), session->datasets().files.size()).large();
}

QString PatternExport::allSize() const {
    if (plan_) return sizeText(edi::estimate_scan_patterns(*plan_->scan, plan_->datasets).bytes);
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

QString PatternExport::captureShown() {
    captured_.reset();
    const edi::Project& project = project_.project();
    const std::size_t place = project_.shownExperimentPlace();
    if (project_.scanSession() != nullptr && project_.shownDataset() < 0) {
        emit failed(tr("The chosen dataset is still being read: save it once it is shown"));
        return {};
    }
    const ExperimentViewModel* experiment = project_.currentExperiment();
    if (experiment == nullptr || place >= project.experiments.size()) {
        emit failed(tr("There is no pattern to save yet"));
        return {};
    }
    std::string text;
    try {
        // What the chart shows: a single crystal's reflections, by the experiment's own form, with a running fit's F²
        // calculated when the reflection model shows one of its frames (a calculation's own column is the model's);
        // a powder's pattern as drawn, a running fit's included.
        const auto frame = experiment->singleCrystalReflections() != nullptr
                               ? experiment->singleCrystalReflections()->shownFrame()
                               : nullptr;
        if (!project.experiments[place]->reflections.has_value())
            text = edi::pattern_csv(experiment->patternSource(), edi::pattern_axis_name(project, place));
        else if (frame)
            text = edi::shown_reflections_csv(project, place, *frame);
        else
            text = edi::experiment_csv(project, place);
    } catch (const std::exception& refusal) {
        emit failed(QString::fromUtf8(refusal.what()));
        return {};
    }
    if (text.empty()) {
        emit failed(tr("There is no pattern to save yet"));
        return {};
    }
    const QString name = shownName();
    captured_ = Captured{name, QByteArray::fromStdString(text)};
    return name;
}

void PatternExport::saveShown(const QUrl& file) {
    if (!captured_ && captureShown().isEmpty()) return;
    const Captured shown = std::move(*captured_);
    captured_.reset();
    write(file, shown.name, shown.bytes);
}

int PatternExport::allExisting(const QUrl& folder, int plan) {
    if (!plan_ || plan_->id != plan) return -1;
    if (folder.isEmpty()) return 0;
    plan_->folder = folder.toLocalFile();
    plan_->replace.clear();
    const QDir target(plan_->folder);
    for (const std::string& name : plan_->names)
        if (target.exists(QString::fromStdString(name))) plan_->replace.insert(name);
    return static_cast<int>(plan_->replace.size());
}

void PatternExport::saveAll(const QUrl& folder, int planned) {
    if (saving()) return;
    if (planned == 0) planned = planAll();
    if (planned == 0) return;
    if (!plan_ || plan_->id != planned) {
        emit failed(tr("The scan changed since you chose to save it: choose Save again"));
        return;
    }
    Plan plan = std::move(*plan_);
    plan_.reset();
    // A running fit rewrites the rows and intensities being read: they are saved from the results it leaves.
    FitViewModel* fit = project_.fit();
    if (fit != nullptr && fit->running()) {
        emit failed(tr("A fit is running: save the patterns when it ends"));
        return;
    }
    if (fit != nullptr && !watching_fit_) {
        watching_fit_ = true;
        connect(fit, &FitViewModel::runningChanged, this, [this, fit] {
            if (saving() && fit->running()) fit_ran_ = true;
        });
    }
    fit_ran_ = false;
    const ScanSession* session = project_.scanSession();
    if (session != plan.session || session->datasets().directory != plan.directory) {
        emit failed(tr("The scan changed since you chose to save it: choose Save again"));
        return;
    }
    if (!folder.isEmpty() && same_folder(folder.toLocalFile(), QString::fromStdString(plan.directory))) {
        emit failed(tr("This is the scan's data folder: choose another folder for the pattern files"));
        return;
    }
    // The answer about existing files holds only for the folder it was asked about.
    if (folder.isEmpty() || !same_folder(folder.toLocalFile(), plan.folder)) plan.replace.clear();
    if (!worker_) {
        worker_ = std::make_unique<edi::work::Worker>([this](edi::work::Delivery delivery) {
            QMetaObject::invokeMethod(this, std::move(delivery), Qt::QueuedConnection);
        });
    }
    total_ = static_cast<int>(plan.datasets);
    done_ = 0;
    // The project as it was planned; the export never touches the open one.
    const std::shared_ptr<const edi::Project> scan = plan.scan;
    const std::shared_ptr<const edi::ScanDatasets> listing = plan.listing;
    const QString target = folder.toLocalFile();
    const QString zip = QString::fromStdString(scan->metadata.name) + QStringLiteral("-patterns.zip");
    ticket_ = worker_->submit("patterns", [this, scan, listing, target, zip, replace = std::move(plan.replace)](
                                              const edi::work::CancelToken& token,
                                              const edi::work::Emit& emit_delivery) -> edi::work::Delivery {
        edi::PatternsWritten result;
        QString error;
        QByteArray archive;
        bool unpacked = false;  // the browser's zip could not be made
        bool changed = false;   // a fit published other results while they were read
        std::vector<std::string> kept;  // files already in the folder that the user was not asked about
        try {
            const edi::ScanPatterns patterns(*scan, *listing);
            QList<QPair<QString, QByteArray>> entries;
            result = edi::export_scan_patterns(
                patterns,
                [&](const std::string& name, const std::string& text) {
                    if (target.isEmpty()) {
                        entries.append({QString::fromStdString(name), QByteArray::fromStdString(text)});
                    } else if (!replace.contains(name) &&
                               QFileInfo::exists(QDir(target).filePath(QString::fromStdString(name)))) {
                        kept.push_back(name);  // made by someone else since the question: not the user's to lose
                    } else {
                        edi::write_pattern_file(target.toStdString(), {}, name, text);
                    }
                },
                [&token] { return token.cancelled(); },
                [this, &emit_delivery](std::size_t done) {
                    emit_delivery([this, done] {
                        done_ = static_cast<int>(done);
                        emit doneChanged();
                    });
                });
            changed = !result.cancelled && !patterns.unchanged();
            if (target.isEmpty() && !changed && !result.cancelled && !entries.isEmpty()) {
                archive = WebFiles::packFiles(entries);
                unpacked = archive.isEmpty();
            }
        } catch (const std::exception& refusal) {
            error = QString::fromUtf8(refusal.what());
        }
        result.files -= std::min(result.files, kept.size());
        return [this, result = std::move(result), error, archive, unpacked, changed, target, zip,
                kept = std::move(kept)] {
            ticket_ = 0;
            emit savingChanged();
            if (!error.isEmpty()) {
                emit failed(error);
                return;
            }
            if (result.cancelled) return;
            if (changed || fit_ran_) {
                emit failed(tr("A fit changed the results while the patterns were saved: save again"));
                return;
            }
            if (unpacked) {
                emit failed(tr("%1 could not be made").arg(zip));
                return;
            }
            if (!kept.empty()) {
                emit failed(tr("%1 files were saved. %2 files were already in the folder and were kept, the first %3: "
                               "save again to replace them")
                                .arg(result.files)
                                .arg(kept.size())
                                .arg(QString::fromStdString(kept.front())));
                return;
            }
            if (result.files == 0 && result.failed.empty()) {
                emit failed(tr("There is no pattern to save yet"));
                return;
            }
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
