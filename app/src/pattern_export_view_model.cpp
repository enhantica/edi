// SPDX-License-Identifier: BSD-3-Clause
#include "pattern_export_view_model.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QPointer>
#include <QSaveFile>
#include <QUuid>
#include <algorithm>
#include <cmath>
#include <atomic>
#include <filesystem>
#include <stdexcept>

#include "edi/pattern_export.hpp"
#include "edi/project_archive.hpp"
#include "edi/report_save.hpp"
#include "edi/scan_demand.hpp"
#include "experiment_models.hpp"
#include "experiment_view_model.hpp"
#include "fit_view_model.hpp"
#include "project_view_model.hpp"
#include "scan_session.hpp"
#include "session.hpp"
#include "web_files.hpp"

namespace edi_app {

namespace fs = std::filesystem;

namespace {

std::vector<std::string> experiment_names(const edi::Project& project) {
    std::vector<std::string> names;
    for (const auto& experiment : project.experiments) names.push_back(experiment->name.value());
    return names;
}

}  // namespace

PatternExport::PatternExport(ProjectViewModel& project) : QObject(&project), project_(project) {
    // Before the reads are cut off: a dataset that could not be read for that is not one that could not be calculated.
    connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, this, [this] { stop(); });
}

PatternExport::~PatternExport() {
    stop();
    worker_.reset();
}

QString PatternExport::sizeText(std::uint64_t bytes) {
    const double mb = static_cast<double>(bytes) / 1e6;
    if (mb >= 1000.0) return tr("about %1 GB").arg(mb / 1000.0, 0, 'f', 1);
    return tr("about %1 MB").arg(std::max(1, static_cast<int>(std::lround(mb))));
}

QString PatternExport::shownName() const {
    const edi::Project& project = project_.project();
    const std::size_t shown = project_.shownExperimentPlace();
    if (const ScanSession* session = project_.scanSession()) {
        const edi::ScanDatasets& listing = session->datasets();
        // The dataset the model holds, which is the pattern saved: the selection may already name the next one.
        const int dataset = project_.shownDataset();
        if (dataset >= 0 && dataset < static_cast<int>(listing.files.size())) {
            // This dataset's name alone, offered in a dialog: the whole scan's names are made only by Save all, in the
            // background, where a name repeated by another dataset gets its `_2`.
            const auto names = edi::pattern_file_names({listing.files[static_cast<std::size_t>(dataset)]},
                                                       listing.joint() ? experiment_names(project)
                                                                       : std::vector<std::string>());
            const auto& own = names.front();
            return QString::fromStdString(own[std::min(shown, own.size() - 1)]);
        }
    }
    if (shown >= project.experiments.size()) return {};
    return QString::fromStdString(edi::pattern_file_names({project.experiments[shown]->name.value()}, {}).front().front());
}

namespace {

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
            text = edi::shown_pattern_csv(project, place, experiment->patternSource());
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
    if (!captured_) (void)captureShown();
    if (!captured_) return;
    const Captured shown = std::move(*captured_);
    captured_.reset();
    write(file, shown.name, shown.bytes);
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
    const ScanSession* session = project_.scanSession();
    if (session != plan.session || session->datasets().directory != plan.directory) {
        emit failed(tr("The scan changed since you chose to save it: choose Save again"));
        return;
    }
    if (!folder.isEmpty() && same_folder(folder.toLocalFile(), QString::fromStdString(plan.directory))) {
        emit failed(tr("This is the scan's data folder: choose another folder for the pattern files"));
        return;
    }
    // The results are read only while nothing writes them: the menu item says why it is unavailable.
    // A fit counts from its Start, its data's download included.
    if (const FitViewModel* fit = project_.fit(); fit != nullptr && (fit->running() || fit->waitingForData())) {
        emit failed(tr("A fit is running: save the patterns when it ends"));
        return;
    }
    if (project_.saving() || (Session::current() != nullptr && Session::current()->opening())) {
        emit failed(tr("A project is being saved or opened: save the patterns when it is done"));
        return;
    }
    if (!worker_) {
        worker_ = std::make_unique<edi::work::Worker>([this](edi::work::Delivery delivery) {
            QMetaObject::invokeMethod(this, std::move(delivery), Qt::QueuedConnection);
        });
    }
    // One commit point, shared with stop(): whichever comes first wins, so neither an accepted Cancel, nor the project
    // closing, nor the app quitting is followed by the folder's rename or the download.
    const auto outcome = std::make_shared<std::atomic<int>>(kOpen);
    outcome_ = outcome;
    finishing_ = false;
    total_ = static_cast<int>(plan.datasets);
    done_ = 0;
    // The project as it was planned; the export never touches the open one.
    const std::shared_ptr<const edi::Project> scan = plan.scan;
    const std::shared_ptr<const edi::ScanDatasets> listing = plan.listing;
    const QString parent = folder.toLocalFile();
    // A project's name may hold characters a folder name cannot: the files' own rule applies.
    const std::string stem = edi::export_file_stem(scan->metadata.name);
    const QString base = QString::fromStdString(stem.empty() ? std::string("scan") : stem) + QStringLiteral("-patterns");
    const QString zip = base + QStringLiteral(".zip");
    ticket_ = worker_->submit("patterns", [this, scan, listing, parent, base, zip, outcome](
                                              const edi::work::CancelToken& token,
                                              const edi::work::Emit& emit_delivery) -> edi::work::Delivery {
        edi::PatternsWritten result;
        QString error;
        QString staging;  // the hidden folder the files are written into
        QString target;   // the name it then takes
        QByteArray archive;
        bool unpacked = false;  // the browser's zip could not be made
        // Every wait of this job for something to arrive asks this: a Cancel, the project closing and the app quitting
        // all cancel the ticket, and the thread that waits for this one can bring no answer.
        const edi::ScanWaitCancel stop([&token] { return token.cancelled(); });
        try {
            if (!parent.isEmpty()) {
                // Refused before any work: a save never replaces or adds to what is there.
                std::error_code status;
                if (fs::exists(fs::symlink_status(fs::path(QDir(parent).filePath(base).toStdU16String()), status)))
                    throw edi::detail::NameTakenError(QDir::toNativeSeparators(QDir(parent).filePath(base)).toStdString() +
                                              " already exists: choose another folder, or move it away first");
            }
            // The results as they are now: the files are calculated from this copy only.
            const edi::ScanPatterns patterns(*scan, *listing);
            if (!parent.isEmpty()) {
                // Written into a hidden folder of this save's own, which takes its name only once every file is
                // there: no file is shown partly written.
                std::error_code ignored;
                fs::create_directories(fs::path(parent.toStdU16String()), ignored);  // as any writer makes its folder
                staging = QDir(parent).filePath(
                    QStringLiteral(".%1.%2.part").arg(base, QUuid::createUuid().toString(QUuid::Id128)));
                std::error_code made;
                if (!fs::create_directory(fs::path(staging.toStdU16String()), made))
                    throw std::runtime_error(QDir::toNativeSeparators(staging).toStdString() +
                                             " could not be made: " + made.message());
                // No more open than the project the patterns come from (ADR-0137).
                edi::detail::set_new_folder_access(staging.toStdString(), edi::detail::own_project_folder(*scan));
            }
            QList<QPair<QString, QByteArray>> entries;
            result = edi::export_scan_patterns(
                patterns,
                [&](const std::string& name, const std::string& text) {
                    if (staging.isEmpty()) entries.append({QString::fromStdString(name), QByteArray::fromStdString(text)});
                    else edi::write_pattern_file(staging.toStdString(), {}, name, text);
                },
                [&token] { return token.cancelled(); },
                [this, &emit_delivery](std::size_t done) {
                    emit_delivery([this, done] {
                        done_ = static_cast<int>(done);
                        emit doneChanged();
                    });
                });
            // The desktop's commit point is the rename: from here Cancel is no longer offered (`finishing`) nor accepted.
            int open = kOpen;
            if (!staging.isEmpty() && !result.cancelled) {
                if (outcome->compare_exchange_strong(open, kCommitted)) {
                    emit_delivery([this] {
                        finishing_ = true;
                        emit finishingChanged();
                    });
                } else {
                    result.cancelled = true;
                }
            }
            if (!staging.isEmpty() && !result.cancelled && result.files > 0) {
                // Refuses a name taken meanwhile, of any kind, rather than replace it.
                const QString name = QDir(parent).filePath(base);
                edi::detail::rename_directory_no_replace(staging.toStdString(), name.toStdString());
                target = name;
            }
            // The browser's is the download, on the GUI thread: Cancel still works while the zip is packed.
            if (staging.isEmpty() && !result.cancelled && !entries.isEmpty()) {
                archive = WebFiles::packFiles(entries);
                unpacked = archive.isEmpty();
                result.cancelled = token.cancelled();
            }
        } catch (const std::exception& refusal) {
            error = QString::fromUtf8(refusal.what());
        }
        if (!staging.isEmpty() && target.isEmpty()) {
            std::error_code ignored;
            fs::remove_all(fs::path(staging.toStdU16String()), ignored);  // nothing of a save that did not finish stays
        }
        return [this, result = std::move(result), error, archive, unpacked, parent, target, zip, outcome]() mutable {
            // Cancel and the download both run on this thread: a Cancel before this point wins.
            int open = kOpen;
            if (parent.isEmpty() && !result.cancelled && !outcome->compare_exchange_strong(open, kCommitted))
                result.cancelled = true;
            ticket_ = 0;
            finishing_ = false;
            outcome_.reset();
            emit savingChanged();
            emit finishingChanged();
            if (!error.isEmpty()) {
                emit failed(error);
                return;
            }
            if (result.cancelled) return;
            if (unpacked) {
                emit failed(tr("%1 could not be made").arg(zip));
                return;
            }
            if (result.files == 0 && result.failed.empty()) {
                emit failed(tr("There is no pattern to save yet"));
                return;
            }
            const QString where = parent.isEmpty() ? zip : QDir::toNativeSeparators(target.isEmpty() ? parent : target);
            const QPointer<PatternExport> self(this);
            const auto tell = [self, result, where] {
                if (!self) return;
                if (!result.failed.empty()) {
                    emit self->failed(
                        tr("%1 files were saved in %2. %3 datasets could not be calculated; the first, %4: %5")
                                          .arg(result.files)
                                          .arg(where)
                                          .arg(result.failed.size())
                                          .arg(QString::fromStdString(result.failed.front().first),
                                               QString::fromUtf8(result.failed.front().second.c_str())));
                    return;
                }
                emit self->saved(tr("Saved %1 files in %2").arg(result.files).arg(where));
            };
            // In the browser the archive is saved only once its chooser has it: a declined click saves nothing.
            if (parent.isEmpty() && !archive.isEmpty()) {
                if (!WebFiles::download(archive, zip, [tell](bool handed) {
                        if (handed) tell();
                    }))
                    emit failed(tr("%1 could not be downloaded").arg(zip));
                return;
            }
            tell();
        };
    });
    emit savingChanged();
    emit totalChanged();
    emit doneChanged();
}

bool PatternExport::stop() {
    int open = kOpen;
    if (ticket_ == 0 || !outcome_) return true;
    if (!outcome_->compare_exchange_strong(open, kCancelled)) return false;
    worker_->cancel(ticket_);
    return true;
}

bool PatternExport::cancel() {
    // Refused once the save has passed its commit point: it then finishes and says where it saved.
    if (stop()) return true;
    finishing_ = true;
    emit finishingChanged();
    return false;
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
