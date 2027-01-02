// SPDX-License-Identifier: BSD-3-Clause
#include <tuple>
#include <utility>

// Crysta headers precede Qt, which defines slots as a macro.
#include "crysta/magnetic_subgroups.hpp"
#include "crysta/project_output.hpp"

#include "project_view_model.hpp"
#include "load_attempt.hpp"
#include "file_places.hpp"
#include "file_state.hpp"

#include "edi/ascii_text.hpp"
#include "edi/instrument_file.hpp"
#include "edi/history.hpp"
#include "edi/project_archive.hpp"
#include "edi/correlation_matrix.hpp"
#include "option_list_model.hpp"
#include "example_list_model.hpp"

#include "online_fetch.hpp"
#include "online_search.hpp"
#include "data_file_types.hpp"
#include "range_fetch.hpp"
#include "web_data_cache.hpp"
#include "run_log.hpp"

#include <QtConcurrent/QtConcurrentRun>
#include <QThread>
#include <QThreadPool>
#include <QFutureWatcher>
#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonDocument>
#include <QLocale>
#include <QHash>
#include <QMap>
#include <QMetaObject>
#include <QPointer>
#include <QGuiApplication>
#include <QQuickWindow>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QDir>
#include <QDirIterator>
#include <QCryptographicHash>
#include <QSet>
#include <QDateTime>
#include <QFile>
#include <QRegularExpression>
#include <QFileInfo>
#include <QSettings>
#include <atomic>
#include <bit>
#include <functional>
#include <mutex>
#include <QUrl>
#include <limits>
#include <string_view>
#include <algorithm>
#include <cctype>
#include <chrono>
#include <iterator>
#include <numeric>
#include <memory>
#include <sstream>
#include <cmath>
#include <map>
#include <set>
#include <fstream>
#include <filesystem>

#include "background.hpp"
#include "../../core/src/assistant_relation_edits.hpp"
#include "edi/assistant_limits.hpp"
#include "edi/assistant_files.hpp"
#include "background_input.hpp"
#include "edi/parameter_walk.hpp"
#include "edi/categories.hpp"
#include "engine_setup.hpp"
#include "edi/background_estimate.hpp"
#include "edi/display.hpp"
#include "edi/edits.hpp"
#include "edi/fit_reading.hpp"
#include "edi/fittability.hpp"
#include "edi/linked_data.hpp"
#include "edi/scan_demand.hpp"
#include "edi/sharing.hpp"
#include "scan_downloader.hpp"
#include "edi/online_link.hpp"
#include "edi/safe_names.hpp"
#include "edi/io.hpp"
#include "edi/parameter_walk.hpp"
#include "edi/pattern_export.hpp"
#include "edi/presentation.hpp"
#include "edi/report_model.hpp"
#include "edi/hdf5_blocks.hpp"
#include "edi/nexus.hpp"
#include "edi/scan.hpp"
#include "edi/scan_views.hpp"
#include "edi/selectors.hpp"
#include "edi/su_text.hpp"
#include "label_case.hpp"
#include "label_registry.hpp"
#include "parameter_item.hpp"
#include "parameter_registry.hpp"
#include "report_view_model.hpp"
#include "ui_probe.hpp"
#include "web_files.hpp"

namespace edi_app {

// ---- StructureListModel / ExperimentListModel ---------------------------------------------------

namespace {

const edi::Footprint kMetadata = edi::Footprint::project({edi::Section::Metadata});

// Whether a calculation reads anything the edit changes: a title or a report setting cannot make one be refused.
bool calculation_reads(const edi::Project& project, const edi::Footprint& footprint) {
    using edi::Section;
    if (footprint.empty()) return true;  // the change is another step's
    constexpr edi::Sections read{Section::Order,     Section::Settings, Section::Scan,
                                 Section::Relations, Section::Sets,     Section::FitRecord};
    if (!(footprint.of_project() & read).empty()) return true;
    return std::ranges::any_of(project.structures, [&](const auto& each) { return !footprint.of(*each).empty(); }) ||
           std::ranges::any_of(project.experiments, [&](const auto& each) { return !footprint.of(*each).empty(); });
}

// Original assistant-owned control receipts have a finite diagnostic role.
// Ordinary manual loaders keep their existing diagnostic presentation.
QString original_input_error(const char* text) {
    std::size_t length=0;
    while (length<edi::assistant::Limits::error_bytes && text[length]) ++length;
    return QString::fromUtf8(text,static_cast<qsizetype>(length));
}
// The same native byte bound used by individual result/context projection.
// Empty native names retain the original short canonical category fallback.
// No parser, normalization, truncation or extra identifier domain is introduced.
bool assistant_result_name(const std::string& name) noexcept {
    return name.size() <= edi::assistant::Limits::id_bytes;
}
bool assistant_result_experiment(const edi::BraggPdExperiment& experiment) noexcept {
    if (!assistant_result_name(experiment.name.value())) return false;
    for (const auto& link : experiment.linked_structures)
        if (!link || !assistant_result_name(link->structure_id.value())) return false;
    return true;
}
// A name as a save tells names apart: saved files are compared without letter case (crysta refuses
// two datablock names that differ only by case, as one file on a case-insensitive filesystem).
std::string folded_name(std::string name) {
    return edi::ascii_lower(std::move(name));
}

std::string reserve_experiment_name(std::set<std::string>& taken, const std::string& stem) {
    std::string name = stem;
    for (int suffix = 2; !taken.insert(folded_name(name)).second; ++suffix)
        name = stem + "_" + std::to_string(suffix);
    return name;
}

edi::ExperimentDataset loaded_member(const std::string& block, const std::string& group,
                                    const std::string& dataset = {}) {
    edi::ExperimentDataset member;
    member.dataset_id = block;
    member.experiment_id = group;
    member.shared_dataset = dataset;
    return member;
}

// A series member's copy is named with its group pattern's extension, so the fit, which folds case only on a copy's
// last extension, finds every member: run_2.GSS of run_*.gss is copied as run_2.gss.
std::string spelled_as_pattern(const std::string& file, const std::string& pattern) {
    const std::string extension = std::filesystem::path(pattern).extension().string();
    if (extension.find('*') != std::string::npos) return file;
    return std::filesystem::path(file).replace_extension().string() + extension;
}

// Whether copying the file at `path` into a project divides its counts by the bin widths (edi ADR-0136).
bool divides_bin_counts(const std::string& path, edi::BeamModeEnum beam_mode) {
    return beam_mode == edi::BeamModeEnum::TIME_OF_FLIGHT && edi::is_gsas_data_file(path);
}

// Replacing a banked dataset takes out all its blocks, even when the file has only one pattern (ADR-0134).
// Before the experiment at `target` gives way to one named `name`: what names its parameters follows it, as after a
// rename (edi ADR-0024).
void names_follow(const edi::Project& next, std::size_t target, const std::string& name) {
    const edi::ItemKey& held = next.experiments[target]->name;
    if (held.owner() != nullptr && held.value() != name) held.owner()->rename_references(held, name);
}

std::vector<std::size_t> replace_banked_dataset(edi::Project& next, std::size_t target, edi::PlainDataLoad& load) {
    using ExperimentKey = edi::KeyTraits<edi::BraggPdExperiment>;
    const std::string replaced = ExperimentKey::canonical(next.experiments[target]->name);
    const auto selected = std::ranges::find_if(next.experiment_datasets, [&](const auto& member) {
        return ExperimentKey::canonical(member->dataset_id.value()) == replaced;
    });
    const auto* original = selected == next.experiment_datasets.end() ? nullptr : selected->get();
    const bool banked = original != nullptr && !original->shared_dataset.empty();
    if (!banked && !load.banked_dataset) return {};

    std::string owner = original == nullptr ? std::string{} : original->experiment_id.value();
    const std::string owner_key = ExperimentKey::canonical(owner);
    std::set<std::string> displaced{replaced};
    std::set<std::string> taken;
    std::set<std::string> datasets;
    std::vector<edi::ItemVec<edi::ExperimentDataset>::Ptr> membership;
    for (const auto& member : next.experiment_datasets) {
        const std::string& group = member->experiment_id.value();
        const bool same_owner = ExperimentKey::canonical(group) == owner_key;
        const std::string block = ExperimentKey::canonical(member->dataset_id.value());
        taken.insert(folded_name(group));
        if (block == replaced || (banked && same_owner && member->shared_dataset == original->shared_dataset)) {
            displaced.insert(block);
            continue;
        }
        membership.push_back(member);
        if (same_owner)
            datasets.insert(folded_name(member->shared_dataset.empty() ? member->dataset_id.value() : member->shared_dataset));
    }
    for (const auto& block : next.experiments) {
        const std::string key = ExperimentKey::canonical(block->name);
        if (!displaced.contains(key)) taken.insert(folded_name(key));
    }
    std::string dataset;
    if (banked) dataset = original->shared_dataset;
    else dataset = reserve_experiment_name(owner.empty() ? taken : datasets, *load.banked_dataset);
    if (owner.empty()) owner = dataset;

    std::vector<edi::ItemVec<edi::BraggPdExperiment>::Ptr> blocks;
    std::vector<std::size_t> produced;
    const auto add_bank = [&](edi::BraggPdExperiment& bank) {
        std::string stem = bank.name.value();
        if (banked && load.banked_dataset)
            stem = dataset + stem.substr(load.banked_dataset->size());
        else if (banked && load.more.empty())
            stem = next.experiments[target]->name.value();
        bank.name = reserve_experiment_name(taken, stem);
        membership.push_back(std::make_shared<edi::ExperimentDataset>(loaded_member(bank.name.value(), owner, dataset)));
        produced.push_back(blocks.size());
        blocks.push_back(std::make_shared<edi::BraggPdExperiment>(std::move(bank)));
    };
    for (const auto& block : next.experiments) {
        if (!displaced.contains(ExperimentKey::canonical(block->name))) {
            blocks.push_back(block);
        } else if (produced.empty()) {
            add_bank(load.experiment);
            for (auto& bank : load.more) add_bank(bank);
        }
    }
    if (!produced.empty()) {
        // A bank the file holds again keeps its own names, in whatever order the file lists its banks, and no bank takes
        // over the names of another.
        const std::string first = ExperimentKey::canonical(blocks[produced.front()]->name);
        const auto named = [](const auto& list, const std::string& name) {
            return std::ranges::any_of(list, [&](const auto& block) { return ExperimentKey::canonical(block->name) == name; });
        };
        if (!named(blocks, replaced) && !named(next.experiments, first))
            names_follow(next, target, blocks[produced.front()]->name.value());
    }
    next.experiments.assign(std::move(blocks));
    next.experiment_datasets.assign(std::move(membership));
    next.adopt_experiments();
    if (edi::recorded_fit(next).held()) edi::clear_fit_result(next);
    return produced;
}
// A block's selector entry: its name, a dot, and the file it is saved as in the project.
QString block_label(const QString& name, const QString& fallback) {
    const QString key = name.isEmpty() ? fallback : name;
    return key + QStringLiteral(" · ") + key + QStringLiteral(".edi");
}
}  // namespace

StructureListModel::StructureListModel(QObject* parent)
    : RowTableModel({"name", "label", "structure", "colorIndex"}, parent) {}

void StructureListModel::setStructures(const QList<StructureViewModel*>& structures) {
    QList<Row> rows;
    for (int i = 0; i < structures.size(); ++i) {
        rows.append({structures[i],
                     {structures[i]->name(), block_label(structures[i]->name(), QStringLiteral("structure")),
                      QVariant::fromValue<QObject*>(structures[i]), i}});
    }
    setTableRows(rows);
}

ExperimentListModel::ExperimentListModel(QObject* parent)
    : RowTableModel({"name", "label", "experiment", "fitOutcome", "file", "extracted", "isTemplate", "block",
                     "fileLabel", "fitted", "banked"}, parent) {}

void ExperimentListModel::setExperiments(const QList<ExperimentViewModel*>& experiments, const edi::Project& project,
                                         const QList<int>& blocks, const edi::ExperimentGroup* group) {
    dataset_row_ = nullptr;
    showDatasetsOf(nullptr);
    // The file each block is saved in: its experiment's, which holds all of that experiment's datasets (edi ADR-0134).
    std::map<std::size_t, std::string> file_of;
    for (const auto& owner : edi::experiment_groups(project))
        for (const std::size_t block : owner.blocks) file_of[block] = owner.name;
    QList<Row> rows;
    for (int row = 0; row < experiments.size(); ++row) {
        ExperimentViewModel* experiment = experiments[row];
        // Its index among the project's blocks: a dataset list (ADR-0134) holds some of them.
        const int i = blocks.isEmpty() ? row : blocks[row];
        const edi::FitReading fit = edi::experiment_fit(project, static_cast<std::size_t>(i));
        const bool fitted = fit.held();
        experiment->setFitOutcome(recorded_outcome(fit));
        // Its last fit's reliability follows its name and file on the selector's line (Rwp and χ²).
        const std::string reliability = fitted ? edi::reliability_text(project, static_cast<std::size_t>(i)) : std::string();
        const auto saved = file_of.find(static_cast<std::size_t>(i));
        // Data held in the project are in the experiment's own file, which the selector line names too.
        const QString file = saved == file_of.end() ? experiment->name() + QStringLiteral(".edi")
                                                    : QString::fromStdString(saved->second) + QStringLiteral(".edi");
        const auto* dataset = group == nullptr ? nullptr : &group->datasets[static_cast<std::size_t>(row)];
        const bool banked = dataset != nullptr && dataset->banked;
        // A dataset of several banks is fitted when each of them is, and its outcome is the worst, as a fit pools them.
        bool complete = fitted;
        QString outcome = experiment->fitOutcome();
        if (banked && dataset->blocks.size() > 1) {
            edi::FitReading worst = fit;
            for (const std::size_t block : dataset->blocks) {
                const edi::FitReading bank = edi::experiment_fit(project, block);
                complete = complete && bank.held();
                if (bank.ended && (!worst.ended || edi::outcome_rank(bank.status) > edi::outcome_rank(worst.status)))
                    worst = bank;
            }
            outcome = recorded_outcome(worst);
        }
        const QString name = dataset == nullptr ? experiment->name() : QString::fromStdString(dataset->name);
        const QString data_file = dataset != nullptr && dataset->blocks.size() > 1
                                      ? tr("%1 banks").arg(dataset->blocks.size())
                                      : experiment->dataFile().isEmpty() ? file : experiment->dataFile();
        QString label = saved == file_of.end() ? block_label(name, QStringLiteral("experiment"))
                                               : name + QStringLiteral(" · ") + file;
        if (!reliability.empty()) {
            label += QStringLiteral(" · ") + QString::fromStdString(reliability);
        }
        rows.append({experiment,
                     {name, label,
                      QVariant::fromValue<QObject*>(experiment), complete ? outcome : QString(),
                      data_file, QStringList(), false, i, data_file,
                      complete && dataset_fitted(outcome), banked}});
    }
    setTableRows(rows);
}

void ExperimentListModel::setColumns(const QStringList& columns) {
    if (columns != columns_) {
        columns_ = columns;
        emit columnsChanged();
    }
}

namespace {

QList<QVariant> dataset_values(ExperimentViewModel* experiment, const ExperimentListModel::Dataset& dataset, int block) {
    const QString name = !dataset.name.isEmpty() ? dataset.name : experiment != nullptr ? experiment->name() : QString();
    QString label = name + QStringLiteral(" · ") + dataset.file;
    for (const QString& value : dataset.extracted) {
        if (!value.isEmpty()) {
            label += QStringLiteral(" · ") + value;
        }
    }
    if (!dataset.reliability.isEmpty()) {
        label += QStringLiteral(" · ") + dataset.reliability;
    }
    const QFileInfo file(dataset.file);
    const QString suffix = file.suffix();
    const QString file_label = !suffix.isEmpty() && file.completeBaseName() == name ? QLatin1Char('.') + suffix
                                                                                  : dataset.file;
    return {name, label, QVariant::fromValue<QObject*>(experiment), dataset.outcome, dataset.file, dataset.extracted,
            dataset.is_template, block, file_label, dataset_fitted(dataset.outcome), false};
}

}  // namespace

void ExperimentListModel::setDatasets(ExperimentViewModel* experiment, int count, std::function<Dataset(int)> row) {
    // The rows are brought to the new count with no provider: a row read during a removal or insertion notification
    // reads as empty, never through a file list that may already be the new one. The provider comes after.
    dataset_row_ = nullptr;
    showDatasetsOf(experiment);
    QList<Row> rows;
    rows.reserve(count);
    for (int i = 0; i < count; ++i) {
        // A dataset row is keyed by its place in the scan: one template experiment shows them all.
        rows.append({reinterpret_cast<const void*>(static_cast<std::uintptr_t>(i + 1)), {}});
    }
    setTableRows(rows);
    dataset_row_ = std::move(row);
    datasetsChanged();
}

void ExperimentListModel::showDatasetsOf(ExperimentViewModel* experiment) {
    if (experiment == dataset_experiment_) return;
    if (dataset_experiment_) disconnect(dataset_experiment_, &ExperimentViewModel::nameChanged, this, &ExperimentListModel::datasetsChanged);
    dataset_experiment_ = experiment;
    // Every dataset's row carries the experiment's name.
    if (experiment != nullptr) connect(experiment, &ExperimentViewModel::nameChanged, this, &ExperimentListModel::datasetsChanged);
}

QList<QVariant> ExperimentListModel::rowValues(int row) const {
    if (!dataset_row_) return RowTableModel::rowValues(row);
    return dataset_values(dataset_experiment_.data(), dataset_row_(row), row);
}

namespace {
// The fitting mode supplies the chip's icon and colour.
QVariantMap datasets_tag(const QString& mode, int count, int banks, bool pending) {
    TagChip chip = tagChip(QStringLiteral("fittingMode"), mode, mode);
    if (pending) chip.glyph = QStringLiteral("ed:updates");  // its data is not downloaded yet
    chip.label = banks > 1 ? ExperimentGroupListModel::tr("%1 banks").arg(banks) : QStringLiteral("×%1").arg(count);
    return tagChipMap(chip);
}
}  // namespace

ExperimentGroupListModel::ExperimentGroupListModel(QObject* parent)
    : RowTableModel({"name", "experiment", "fitOutcome", "datasetCount", "typeTags", "colorIndex",
                     "fittingMode", "firstDataset", "datasetsTag", "fittedCount", "bankCount", "banked",
                     "pendingData", "agreement"},
                    parent) {}

QList<TagChip> ExperimentGroupListModel::tagsAt(int row, const QString& role) const {
    const QVariant value = get(row, role);
    QList<TagChip> chips;
    for (const QVariant& tag : value.typeId() == QMetaType::QVariantList ? value.toList() : QVariantList{value}) {
        const QVariantMap map = tag.toMap();
        if (map.isEmpty()) continue;
        chips.append({map.value(QStringLiteral("label")).toString(), map.value(QStringLiteral("glyph")).toString(),
                      map.value(QStringLiteral("light")).toString(), map.value(QStringLiteral("dark")).toString(),
                      map.value(QStringLiteral("outlined")).toBool()});
    }
    return chips;
}

void ExperimentGroupListModel::setGroups(const QList<Group>& groups) {
    QList<Row> rows;
    for (const Group& group : groups) {
        rows.append({group.experiment != nullptr ? static_cast<const void*>(group.experiment)
                                                 : reinterpret_cast<const void*>(static_cast<std::uintptr_t>(rows.size() + 1)),
                     {group.name, QVariant::fromValue<QObject*>(group.experiment), group.fit_outcome, group.dataset_count,
                      group.type_tags, group.color_index, group.fitting_mode, group.first_dataset,
                      datasets_tag(group.fitting_mode, group.dataset_count, group.bank_count, !group.pending_data.isEmpty()),
                      group.fitted_count, group.bank_count, group.banked, group.pending_data,
                      group.agreement}});
    }
    setTableRows(rows);
}

BankListModel::BankListModel(QObject* parent)
    : RowTableModel({"name", "experiment", "block", "angle", "file"}, parent) {}

void BankListModel::setBanks(const QList<Bank>& banks) {
    QList<Row> rows;
    for (const Bank& bank : banks)
        rows.append({bank.experiment,
                     {bank.name, QVariant::fromValue<QObject*>(bank.experiment), bank.block, bank.angle, bank.file}});
    setTableRows(rows);
}

// ---- ProjectViewModel ---------------------------------------------------------------------------

namespace {

// ADR-0040: a project opened in auto background mode estimates its points first, as its first calculation would
// anywhere else, so the app shows the points the CLI and Python give. An estimate the engine refuses leaves the
// points as saved; the calculation then reports it.
// The name a collection file is cached under: its own, or "data" when the project names none.
std::string cached_name(const edi::ExperimentBase& experiment) {
    const std::string own = QFileInfo(QString::fromStdString(experiment.data_file)).fileName().toStdString();
    return edi::admitted_name(own) ? own : std::string("data");
}

// Where a collection file the app fetched is kept: the cache shared with the command line and Python, in the folder
// of its digest (ADR-0130).
QString collection_cache_file(const edi::ExperimentBase& experiment) {
    if (!edi::online::is_digest(experiment.data_digest)) return {};
    try {
        return QDir(QString::fromStdString(edi::online::cache_entry(experiment.data_digest)))
            .filePath(QString::fromStdString(cached_name(experiment)));
    } catch (const std::exception&) {
        return {};
    }
}

// The source a linked experiment downloads its one file from: its collection entry, else its web address (ADR-0130),
// an HDF5 series' whole file included. Empty for an experiment that downloads nothing that way: no such link, or a
// linked scan's template.
// A linked scan read on demand whose template's file has not come yet: the file is one of the scan's, which a save
// copies or keeps linked with the others, so the experiment holding no data yet is no missing data.
bool template_read_on_demand(const edi::Project& project, const edi::ExperimentBase& experiment) {
    return project.linked_scan_demand != nullptr && edi::linked_scan_experiment(project) == &experiment;
}

std::string download_source(const edi::ExperimentBase& experiment) {
    if (experiment.data_file_count && *experiment.data_file_count > 1) return {};
    return experiment.collection_id.empty() ? experiment.data_url : experiment.collection_id;
}

// Everything a preparation or download checked an experiment's data against, and the project it ran for: the whole
// saved link (source, digest, size, block table, member and file count), the file it names in its entry, and the
// scan's selection (template file, pattern, folder and each experiment's own pattern). A result is applied only to
// an experiment whose identity is still this, so nothing is read through a link or a selection other than the one
// checked.
std::string prepared_identity(const edi::Project& target, const edi::ExperimentBase& experiment) {
    const edi::online::DataLink link = edi::online::data_link(experiment);
    std::ostringstream out;
    out << static_cast<const void*>(&target) << '\x1f' << link.url << '\x1f' << link.collection_id << '\x1f'
        << link.digest << '\x1f' << link.bytes << '\x1f' << link.blocks_digest << '\x1f' << link.member << '\x1f'
        << link.file_count << '\x1f' << experiment.data_file << '\x1f' << target.sequential_fit.template_file
        << '\x1f' << target.sequential_fit.file_pattern << '\x1f' << target.sequential_fit.data_dir;
    // A joint scan's own selectors, each with the experiment it assigns, as the folder check uses them.
    for (const auto& member : target.sequential_fit.experiments)
        out << '\x1f' << member->experiment_id.value() << '\x1e' << member->file_pattern.value();
    return out.str();
}

// Link an experiment's data, downloaded to `local`, to where it came from (ADR-0130): a collection entry keeps its id
// and digest; a web address its URL with the digest and size of the bytes received, the file kept in the shared cache
// so a fit reads it without downloading it again. Empty when linked, else why not, to show with Copy as the remedy.
QString link_downloaded(edi::BraggPdExperiment& bank, const CollectionOrigin& origin, const std::string& local) {
    const QString shown = QFileInfo(QString::fromStdString(local)).fileName();
    if (!origin.id.isEmpty()) {
        bank.collection_id = origin.id.toStdString();
        bank.data_digest = origin.digest.toStdString();
        // The file's own name, which picks it out of an entry of several files.
        if (bank.data_file.empty()) bank.data_file = shown.toStdString();
        return {};
    }
    std::error_code size_error;
    const auto bytes = std::filesystem::file_size(local, size_error);
    if (size_error) return QCoreApplication::translate("ProjectViewModel", "%1 could not be read: choose Copy data into the project").arg(shown);
    try {
        const std::string digest = origin.digest.isEmpty() ? edi::online::file_sha256(local) : origin.digest.toLower().toStdString();
        edi::online::keep_fetched_file(digest, shown.toStdString(), local);
        bank.data_url = origin.url.toStdString();
        bank.data_digest = digest;
        bank.data_bytes = static_cast<std::uint64_t>(bytes);
    } catch (const std::exception& error) {
        return QCoreApplication::translate("ProjectViewModel", "%1 could not be kept in the data cache (%2): choose Copy data into the project")
            .arg(shown, QString::fromUtf8(error.what()));
    }
    return {};
}

// A downloaded series linked as link_downloaded does, its file kept in the data cache at `cached` and enrolled for reads
// in blocks, a web address or a collection file alike: its table goes beside the file and the link names it (ADR-0130
// §5), so a later read fetches only the blocks a fit asks for. It reads the whole file several times.
QString link_downloaded_series(edi::BraggPdExperiment& bank, const CollectionOrigin& origin, const std::string& local,
                               std::string& cached) {
    if (const QString refusal = link_downloaded(bank, origin, local); !refusal.isEmpty()) return refusal;
    const std::string name = bank.data_url.empty() ? cached_name(bank) : edi::online::linked_cache_name(bank);
    cached = edi::online::keep_fetched_file(bank.data_digest, name, local);
    edi::online::keep_fetched_series(bank, name, cached);
    return {};
}

// The experiment's data read from `file` (already checked), keeping where it comes from. Whether it was read.
bool fill_from_file(edi::BraggPdExperiment& experiment, const QString& file) {
    try {
        edi::read_linked_file(experiment, file.toStdString());
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

// `replaced`: the experiments whose fitted background a due estimate took the place of.
std::unique_ptr<edi::Project> opened(edi::Project project, std::vector<std::string>& replaced) {
    auto out = std::make_unique<edi::Project>(std::move(project));
    const auto fitted = edi::due_backgrounds(edi::fitted_backgrounds(*out), *out);
    try {
        edi::refresh_background_estimates(*out);
        replaced = edi::replaced_backgrounds(fitted, *out);
    } catch (const std::exception&) {
    }
    return out;
}

}  // namespace

ProjectViewModel::ProjectViewModel(edi::Project project, QObject* parent, const QString& colourScheme)
    : QObject(parent),
      project_(opened(std::move(project), replaced_on_opening_)),
      registry_(new ParameterRegistry(*this, this)),
      structure_list_(new StructureListModel(this)),
      experiment_list_(new ExperimentListModel(this)),
      group_list_(new ExperimentGroupListModel(this)),
      dataset_list_(new ExperimentListModel(this)),
      bank_list_(new BankListModel(this)),
      parameters_(nullptr),
      analysis_(nullptr),
      metadata_text_(nullptr),
      project_text_(nullptr),
      report_(nullptr),
      structure_view_options_(new StructureViewOptions(this)),
      colour_scheme_(colourScheme) {
    const edi::Project& model = *project_;
    completeSymmetry();
    connect(registry_, &ParameterRegistry::itemsChanged, this, [this] {
        ++parameter_set_;
        emit parameterSetChanged();
    });
    registry_->rebuild(*project_);
    parameters_ = new ParameterTableModel(*registry_, this);
    const SavedFile saved = savedFileFunction();
    analysis_ = new AnalysisViewModel(*project_, *this, saved, this);
    analysis_->fitStart()->setRegistry(registry_);
    connect(analysis_, &AnalysisViewModel::fittingModeChanged, this, [this] {
        if (scan_) syncExperimentGroups();
    });
    (void)model;
    metadata_text_ = new BlockText([this] { return savedFile("project.edi"); }, this, [] { return std::string("project.edi"); },
                                   {}, [this] { return discoveredFile("project.edi"); });
    report_text_ = new BlockText([this] { return edi::report_settings_text(*project_); }, this,
                                 [] { return std::string("reports/report.edi"); });
    project_text_ = new BlockText(
        [this] {
            std::string text;
            for (const auto& [path, body] : savedFiles()) {
                if (!text.empty()) text += '\n';
                text += "# ";
                text += path;
                text += '\n';
                text += body;
            }
            return text;
        },
        this);
    categories_ = new CategoryListModel(this);
    report_categories_ = new CategoryListModel(this);
    syncCategories();
    connect(structure_view_options_, &StructureViewOptions::changed, this, &ProjectViewModel::keepStructureView);
    render_wait_.setSingleShot(true);
    connect(&render_wait_, &QTimer::timeout, this, [this] { followRendered(false); });
    for (QTimer* coalesce : {&texts_coalesce_, &spelling_coalesce_}) {
        coalesce->setSingleShot(true);
        coalesce->setInterval(1000);
    }
    connect(&texts_coalesce_, &QTimer::timeout, this, [this] { makeTextsLater(); });
    connect(&spelling_coalesce_, &QTimer::timeout, this, [this] { makeSpellingLater(); });
    loadScan();
    correlations_ = new CorrelationViewModel(this);
    connect(this, &ProjectViewModel::currentExperimentIndexChanged, this, &ProjectViewModel::syncCorrelations);
    connect(this, &ProjectViewModel::currentExperimentIndexChanged, this, &ProjectViewModel::currentDatasetIndexChanged);
    // The group follows the experiment chosen.
    connect(this, &ProjectViewModel::currentExperimentIndexChanged, this, &ProjectViewModel::currentExperimentGroupChanged);
    // The data-not-found line names the selected experiment's linked file: it follows the selection and every change
    // the folder's line follows.
    connect(this, &ProjectViewModel::currentExperimentIndexChanged, this, &ProjectViewModel::missingDataFileChanged);
    load_timer_.setSingleShot(true);
    load_timer_.setInterval(1000);
    connect(&load_timer_, &QTimer::timeout, this, &ProjectViewModel::showLoadWork);
    connect(this, &ProjectViewModel::missingDataFolderChanged, this, &ProjectViewModel::missingDataFileChanged);
    connect(this, &ProjectViewModel::missingDataFileChanged, this, &ProjectViewModel::pendingCollectionDataChanged);
    connect(this, &ProjectViewModel::currentExperimentIndexChanged, this, [this] {
        if (scan_ && !experiment_models_.isEmpty() && experiment_models_[0]->showsDataset())
            experiment_models_[0]->setDatasetColourPlace(static_cast<std::size_t>(std::max(current_dataset_, 0)));
        else syncPatternColours();
    });
    syncBlocks();
    report_ = new ReportViewModel(*this, this);
    pattern_export_ = new PatternExport(*this);
    connect(pattern_export_, &PatternExport::saved, this, &ProjectViewModel::information);
    connect(pattern_export_, &PatternExport::failed, this, &ProjectViewModel::message);
    // The report filters its correlations by the Analysis page's level, and in a fit of several experiments shows the
    // one the page shows.
    connect(correlations_, &CorrelationViewModel::levelChanged, report_, &ReportViewModel::refresh);
    // A level or count the tab is given becomes the project's threshold (ADR-0036 §7).
    connect(correlations_, &CorrelationViewModel::levelAsked, this, &ProjectViewModel::setReportCorrelationThreshold);
    connect(this, &ProjectViewModel::currentExperimentIndexChanged, report_, &ReportViewModel::refresh);
    current_structure_ = structure_models_.isEmpty() ? -1 : 0;
    current_experiment_ = experiment_models_.isEmpty() ? -1 : 0;
    // The first experiment is current only now, so its datasets are listed now (edi ADR-0134).
    syncExperimentGroups();
    showStructureView();  // the opened project's shown structure, as it saved its view, once it is the current one
    syncParameterTable();
    syncCorrelations();
    published_name_ = name();
    published_title_ = title();
    published_description_ = description();
    published_authors_ = authors();
    published_su_rule_ = suRule();
    published_pattern_d_spacing_ = patternDSpacing();
    published_pattern_x_axis_ = patternXAxis();
    published_last_modified_ = lastModified();
    published_structure_index_ = current_structure_;
    published_experiment_index_ = current_experiment_;
    published_structure_ = currentStructure();
    published_experiment_ = currentExperiment();
    published_can_load_structure_ = canLoadStructure();
    published_can_create_experiment_ = canCreateExperiment();
    worker_ = std::make_unique<edi::work::Worker>([this](edi::work::Delivery delivery) {
        QMetaObject::invokeMethod(this, std::move(delivery), Qt::QueuedConnection);
    });
    edi::LivePreview::Hooks hooks;
    hooks.edited = [this] {
        if (retired_) return;
        if (fit_) fit_->invalidateFitUndo(); // Actual edit, before any model/Qt publication.
        // What a fit can vary waits for the release of a drag (edi ADR-0070); the values symmetry ties follow each step.
        try { if (adjusting_) edi::apply_relations(*project_); else completeSymmetry(); }
        catch (...) { finishRecordedEdit(); throw; }
        finishRecordedEdit();
        publish(pending_structural_);
        if (retired_ || adjusting_) return;
        // An admitted edit, whatever it wrote: every pattern shows a calculation of the state before it, and
        // says so until the newest request publishes. A refused edit never gets here.
        for (ExperimentViewModel* experiment : experiment_models_) {
            experiment->markPatternStale();
            if (retired_) return;
        }
        // A structure whose geometry the edit changed shows its last published frame, reported as not current,
        // until the newest request publishes.
        for (StructureViewModel* structure : structure_models_) {
            if (!structure->structure()->geometry_current()) {
                structure->markSceneStale();
                if (retired_) return;
            }
        }
    };
    hooks.published = [this](const edi::PreviewResult& result) { published(result); };
    hooks.calculating = [this](std::uint64_t /*generation*/) { emit calculationStarted(); };
    hooks.calculated = [this](std::uint64_t /*generation*/) { emit calculationFinished(); };
    preview_ = std::make_unique<edi::LivePreview>(*project_, *worker_, std::move(hooks));
    fit_ = new FitViewModel(*project_, *worker_, *this, this);
    scan_downloader_ = new ScanDownloader(this);
    // Linked scans open on demand in every build, and a read on this (the GUI) thread never waits for a download.
    edi::set_linked_scans_on_demand(true);
    edi::set_scan_reads_wait(false);
    connect(scan_downloader_, &ScanDownloader::countsChanged, this, &ProjectViewModel::downloadLocalChanged);
    connect(scan_downloader_, &ScanDownloader::countsChanged, this, &ProjectViewModel::downloadTotalChanged);
    connect(scan_downloader_, &ScanDownloader::arrived, this, &ProjectViewModel::scanFilesArrived);
    // The read-ahead follows the shown dataset, and the fit's while one runs.
    connect(this, &ProjectViewModel::currentExperimentIndexChanged, this,
            [this] { scan_downloader_->setShown(std::max(0, current_dataset_)); });
    connect(fit_, &FitViewModel::scanProcessedChanged, this,
            [this] { scan_downloader_->setFitAt(fit_->running() ? fit_->scanProcessed() : -1); });
    connect(fit_, &FitViewModel::runningChanged, this, [this] {
        if (!fit_->running()) scan_downloader_->setFitAt(-1);
    });
    // A fit's patterns and its end are not a parameter being adjusted: the charts fit their y range again.
    connect(fit_, &FitViewModel::runningChanged, this, [this] {
        if (fit_->running()) {
            setAdjusting(false);
        } else if (out_of_date_held_) {
            // Once the run's own end has installed its provenance (scanEnded shows the results and checks then): a
            // check here, before it, would hash the project twice and briefly show the previous run's status.
            QTimer::singleShot(0, this, [this] {
                if (out_of_date_held_ && !fit_->running()) syncOutOfDate();
            });
        }
    });
    // The warnings that still hold for the fitted values, once each (the owner, 2026-10-23): a value outside its
    // range and a tensor with a negative eigenvalue. The fit's trials post none.
    connect(fit_, &FitViewModel::finished, this, [this] {
        for (const std::string& warning : edi::standing_warnings(*project_)) {
            emit message(QString::fromStdString(warning));
        }
        tellEngineWarnings();
    });
    connect(fit_, &FitViewModel::outOfDateChanged, this, [this] { evolution_->setOutOfDate(fit_->outOfDate()); });
    connect(fit_, &FitViewModel::finished, this, [this] {
        if (!std::exchange(template_refitted_, false)) return;
        syncCorrelations();
        publishTemplate(true);
    });
    connect(fit_, &FitViewModel::canUndoChanged, this, [this] { syncUndo(); });
    connect(fit_, &FitViewModel::runningChanged, this, [this] {
        syncUndo();
        syncUndoBlocked();
    });
    connect(fit_, &FitViewModel::waitingForDataChanged, this, &ProjectViewModel::syncUndoBlocked);
    connect(fit_, &FitViewModel::userFitLockedChanged, this, &ProjectViewModel::syncUndoBlocked);
    connect(this, &ProjectViewModel::savingChanged, this, &ProjectViewModel::syncUndoBlocked);
    // A dataset whose data came while a save held the project is shown now.
    connect(this, &ProjectViewModel::savingChanged, this, [this] {
        if (!retired_ && !saving() && !view_reading_ && view_applied_ != view_request_) viewDataset(view_wanted_, true);
    }, Qt::QueuedConnection);
    connect(this, &ProjectViewModel::dataLoadSettled, this, &ProjectViewModel::settleNewLoad);
    // A running fit is a calculation of the report too (ReportViewModel::calculating). A fit says it ended before it
    // publishes its outcome (FitViewModel::ended), so the report hears of it afterwards, from the event loop.
    connect(fit_, &FitViewModel::runningChanged, report_, &ReportViewModel::calculatingChanged, Qt::QueuedConnection);
    recordOpenedFit();
    if (scan_session_ != nullptr) {
        showScanResults();
    }
    syncFitMarks(FitMarks::Renewed);
    // ADR-0031 §1: the project opens on the structure and experiment last selected in it (the app's settings, keyed
    // by its folder); a scan on the dataset last selected, found by its file name, else on its template dataset.
    // Restoring never changes the template.
    const QStringList selection = storedSelection();
    for (int i = 0; i < structure_models_.size() && !selection.value(0).isEmpty(); ++i) {
        if (structure_models_[i]->name() == selection.value(0)) {
            setCurrentStructureIndex(i);
        }
    }
    if (scan_) {
        copyModelToTemplate();
        int shown = std::max(0, templateIndex());
        const std::vector<std::string>& files = scan_session_ ? scan_session_->datasets().files : std::vector<std::string>();
        for (std::size_t i = 0; i < files.size() && !selection.value(2).isEmpty(); ++i) {
            if (QString::fromStdString(files[i]) == selection.value(2)) {
                shown = static_cast<int>(i);
            }
        }
        viewDatasetNow(shown, true);
    } else {
        for (int i = 0; i < experiment_models_.size() && !selection.value(1).isEmpty(); ++i) {
            if (experiment_models_[i]->name() == selection.value(1)) {
                setCurrentExperimentIndex(i);
            }
        }
    }
    selection_store_timer_.setSingleShot(true);
    selection_store_timer_.setInterval(200);
    connect(&selection_store_timer_, &QTimer::timeout, this, [this] {
        // While a fit runs, a followed scan or series changes the dataset every run, and each write of the settings file
        // holds Qt's settings lock while it syncs to disk, which stalled the GUI thread's own settings reads (the
        // assistant reads them once a second during a fit). The write waits for the end of the fit; the selection itself
        // was recorded when it changed (publishCurrent and the dataset signal below), so a project opened again meanwhile reads the newest one, and
        // closing the project writes it.
        if (fit_ != nullptr && fit_->running()) {
            selection_store_timer_.start();
            return;
        }
        storeSelection();
    });
    // A scan's dataset also changes outside publishCurrent (a followed file, a dataset view, a template row), each
    // announcing it by this signal: every change is recorded at once and its write waits for the timer.
    connect(this, &ProjectViewModel::currentExperimentIndexChanged, this, [this] {
        if (retired_ || !selection_restored_) return;
        noteSelection();
        selection_store_timer_.start();
    });
    selection_restored_ = true;
    storeSelection();
    restoreViewSettings();
    // An open project holds the cache entries its links name from the start, a cold one too, so upkeep and Clear
    // keep what it will read.
    holdCacheEntries();
    noteProjectPlaces();
    // A linked scan still to be listed has no pattern to calculate yet; its prepared data asks for the first one.
    if (!(edi::linked_scans_on_demand() && linkedScanPending())) preview_->recalculate();
    publishCalculating();
}

void ProjectViewModel::holdCacheEntries() {
    std::vector<std::string> digests;
    for (const edi::Project* held : {project_.get(), scan_template_ ? &*scan_template_ : nullptr})
        if (held != nullptr)
            for (const auto& experiment : held->experiments) digests.push_back(experiment->data_digest);
    edi::online::hold_cache_entries(this, digests);
    // The browser's kept copies are held too, by every open project of this tab, before anything looks them up.
    edi_app::web_data_cache::hold(edi::online::held_cache_digests());
}

void ProjectViewModel::retire() noexcept {
    stopPropagationSearch();
    if (retired_) return;
    retired_ = true;
    pattern_export_->stop();  // before its reads end below
    emit closed();
    // A run still in its worker may write yet: its end settles what was set aside for it (the destructor).
    if (cleared_for_run_ && !(fit_ && fit_->running())) {
        try {
            if (run_note_)
                returnResults();
            else putResultsBack();
        } catch (...) { qCWarning(lcApp, "the scan's results could not be put back"); }
    }
    // A load waiting in its popup or preparing its plan owns a copied scan folder (edi ADR-0126): the project closing
    // removes it, since no job will.
    if (pending_load_) {
        pending_load_->cancelled->store(true);
        pending_load_.reset();  // its ScanCopy removes a folder no job writes any more
    }
    // A fit or a view waiting for a scan file, or for an answer only this window's event loop can give, stops
    // waiting now: the window is closing, and a worker joined below must not wait on it (the GUI thread).
    for (const edi::Project* held : {project_.get(), scan_template_ ? &*scan_template_ : nullptr})
        if (held != nullptr && held->linked_scan_demand) held->linked_scan_demand->close();
    if (const std::shared_ptr<edi::ScanDemand> watched = scan_downloader_ ? scan_downloader_->demand() : nullptr)
        watched->close();
    if (scan_downloader_) scan_downloader_->setScan(nullptr, {});
    if (range_fetcher_) range_fetcher_->close();
    // apply/recalculate own a local shared State and stop when the destructor
    // closes it. No worker request may continue from a retired publication hook.
    preview_.reset();
}

void ProjectViewModel::holdPublicationFailure(const QString& warning) noexcept {
    if (retired_) return;
    edit_publication_failed_ = true;
    try { setLastError(warning); } catch (...) { /* already prepared warning/outcome ownership remains */ }
}

ProjectViewModel::~ProjectViewModel() {
    stopPropagationSearch();
    leaveMagneticGraph();
    if (magnetic_add_job_) magnetic_add_job_->stop.request_stop();
    if (selection_store_timer_.isActive()) {
        selection_store_timer_.stop();
        storeSelection();
    }
    // A load still reading finishes in the background; its result finds this object gone and only cleans up.
    if (pending_load_) pending_load_->cancelled->store(true);
    pending_load_.reset();
    serving_.reset();
    edi::online::hold_cache_entries(this, {});
    edi_app::web_data_cache::hold(edi::online::held_cache_digests());  // other tabs may clear what this one held
    // No delivery after this: the fit and the preview first, then the worker, which waits for the job in flight.
    if (fit_ != nullptr) {
        fit_->close();
    }
    preview_.reset();
    worker_.reset();
    if (cleared_for_run_ && !results_tried_) {
        try {
            if (run_note_)
                returnResults();
            else putResultsBack();
        } catch (...) { qCWarning(lcApp, "the scan's results could not be put back"); }
    }
    // The view-models read the core model and this object's block lists: they go first, while both
    // are alive (QObject would delete them only after this object's members are gone).
    structure_models_.clear();
    experiment_models_.clear();
    current_structure_ = current_experiment_ = -1;
    const QObjectList owned = children();
    for (QObject* child : owned) {
        delete child;
    }
}

QString ProjectViewModel::name() const { return QString::fromStdString(project_->metadata.name); }

int ProjectViewModel::magneticCellLimit() { return static_cast<int>(crysta::kMaxParentCells); }
QString ProjectViewModel::title() const { return QString::fromStdString(project_->metadata.title); }
QString ProjectViewModel::description() const { return QString::fromStdString(project_->metadata.description); }
QString ProjectViewModel::lastModified() const { return QString::fromStdString(project_->metadata.last_modified); }
QString ProjectViewModel::authors() const {
    // "." (not applicable) and "?" (unknown) are the file's empty markers, never an author.
    const QString authors = QString::fromStdString(project_->metadata.authors).trimmed();
    return authors == QLatin1String(".") || authors == QLatin1String("?") ? QString() : authors;
}
QString ProjectViewModel::suRule() const { return QString::fromStdString(project_->su_rule); }

UncertaintyText ProjectViewModel::suText(double value, double su) const {
    if (!std::isfinite(value) || !std::isfinite(su) || su == 0.0) {
        return {};
    }
    const edi::SuText text = edi::su_text(value, su, project_->su_rule);
    return {QString::fromStdString(text.value), QString::fromStdString(text.su), QString::fromStdString(text.bracket)};
}

QJsonArray ProjectViewModel::assistantParameterText(const QJsonArray& rows) const {
    QJsonArray plain;
    for(const auto& value:rows) {
        auto row=value.toObject();row.remove("file_value");row.remove("file_su");plain.append(row);
    }
    if(retired_ || editing_ || !registry_ || !registry_->fileTextCurrent(*project_))return plain;
    std::map<std::string,const edi::Parameter*> actual;
    for(const auto& entry:edi::parameter_entries(*project_))actual.emplace(entry.path,entry.parameter);
    const auto dependence=[](edi::Dependence value) {
        switch(value) {
        case edi::Dependence::Independent:return QStringLiteral("independent");
        case edi::Dependence::SymmetryFixed:return QStringLiteral("symmetry_fixed");
        case edi::Dependence::SymmetryTied:return QStringLiteral("symmetry_tied");
        case edi::Dependence::Constrained:return QStringLiteral("constrained");
        }
        return QStringLiteral("unknown");
    };
    QJsonArray result;
    for(const auto& value:plain) {
        auto row=value.toObject();const auto path=row.value("path").toString();const auto found=actual.find(path.toStdString());
        if(found!=actual.end()) {
            const auto* parameter=found->second;const auto* item=registry_->find(parameter);
            const auto& uncertainty=parameter->uncertainty.get();const auto given=row.value("uncertainty");
            const bool sameSu=uncertainty.has_value()?given.isDouble() && given.toDouble()==*uncertainty:given.isNull();
            if(item && item->parameter()==parameter && !item->isDescriptorValue() && item->path()==path &&
                row.value("value").isDouble() && row.value("value").toDouble()==parameter->value.get() && sameSu &&
                row.value("free").isBool() && row.value("free").toBool()==parameter->free.get() &&
                row.value("dependence").toString()==dependence(parameter->dependence) &&
                item->value()==parameter->value.get() && item->hasUncertainty()==uncertainty.has_value() &&
                (!uncertainty.has_value() || item->uncertainty()==*uncertainty) && item->isFree()==parameter->free.get() && !item->fileValue().isEmpty() &&
                item->showsFileText()) {
                row["file_value"]=item->fileValue();
                row["file_su"]=item->fileSu().isEmpty()?QJsonValue(QJsonValue::Null):QJsonValue(item->fileSu());
            }
        }
        result.append(row);
    }
    return registry_->fileTextCurrent(*project_)?result:plain;
}

void ProjectViewModel::setName(const QString& name) {
    edi::Project& project = *project_;
    apply_setting(edi::Edit::project_name(project, name.toStdString()));
}

void ProjectViewModel::setTitle(const QString& title) {
    edi::Project& project = *project_;
    apply_setting(edi::Edit::assign(project.metadata.title, title.toStdString()).within(kMetadata).in_place());
}

void ProjectViewModel::setDescription(const QString& description) {
    edi::Project& project = *project_;
    apply_setting(edi::Edit::assign(project.metadata.description, description.toStdString()).within(kMetadata).in_place());
}

void ProjectViewModel::setAuthors(const QString& authors) {
    edi::Project& project = *project_;
    apply_setting(edi::Edit::assign(project.metadata.authors, authors.toStdString()).within(kMetadata).in_place());
}

void ProjectViewModel::setSuRule(const QString& rule) {
    if (rule != QStringLiteral("iucr_19") && rule != QStringLiteral("iucr_99")) {
        return;
    }
    edi::Project& project = *project_;
    apply_setting(edi::Edit::standard_uncertainty_rule(project, rule.toStdString()));
}

void ProjectViewModel::setReportExcluded(const QString& keys) {
    edi::Project& project = *project_;
    const std::optional<std::string> value = keys.simplified().toStdString();
    if (value != project.report_excluded) {
        apply_report_setting(edi::Edit::assign(project.report_excluded, value).in_place());
    }
}

void ProjectViewModel::setReportFormat(const QString& format, bool on) {
    edi::Project& project = *project_;
    std::optional<bool>* field = format == QLatin1String("html")  ? &project.report_html
                                 : format == QLatin1String("pdf") ? &project.report_pdf
                                 : format == QLatin1String("cif") ? &project.report_cif
                                                                  : nullptr;
    if (field != nullptr && std::optional<bool>(on) != *field) {
        apply_report_setting(edi::Edit::assign(*field, std::optional<bool>(on)).in_place());
    }
}

void ProjectViewModel::recordReportFiles(const std::vector<edi::ReportFile>& rows) {
    recordReportFiles(rows, false);
}

void ProjectViewModel::recordReportFiles(const std::vector<edi::ReportFile>& rows, bool admitted) {
    if (const auto refusal = saveRefusal(admitted); !refusal.isEmpty()) throw std::runtime_error(refusal.toStdString());
    edi::Project& project = *project_;
    // The open project's rows change with reports/report.edi, or not at all.
    const edi::ItemVec<edi::ReportFile> before = project.report_files;
    for (const edi::ReportFile& row : rows) {
        const std::string key = row.name.value();
        const auto found = std::find_if(project.report_files.begin(), project.report_files.end(),
                                        [&key](const auto& file) { return file->name.value() == key; });
        if (found != project.report_files.end()) {
            project.report_files.replace_at(static_cast<std::size_t>(found - project.report_files.begin()),
                                            std::make_shared<edi::ReportFile>(row));
        } else {
            project.report_files.push_back(row);
        }
    }
    try {
        edi::save_report_settings(project, project.path);
    } catch (...) {
        project.report_files = before;
        throw;
    }
    // A scan's save writes its template, so the rows go there too; the texts a save writes show them.
    if (scan_template_) {
        scan_template_->report_files = project.report_files;
    }
    saved_files_.reset();
    discovered_files_.reset();
    invalidateTexts();
}

void ProjectViewModel::setReportHtmlOffline(bool embedded) {
    edi::Project& project = *project_;
    if (std::optional<bool>(embedded) != project.report_html_offline) {
        apply_report_setting(edi::Edit::assign(project.report_html_offline, std::optional<bool>(embedded)).in_place());
    }
}

void ProjectViewModel::setReportCorrelationThreshold(double threshold) {
    edi::Project& project = *project_;
    const std::optional<double> value = std::clamp(threshold, 0.0, 1.0);
    if (value != project.correlation_threshold) {
        apply_report_setting(edi::Edit::assign(project.correlation_threshold, value).in_place());
    }
}

void ProjectViewModel::setPatternDSpacing(bool on) {
    if (on != patternDSpacing()) {
        setPatternXAxis(QLatin1String(on ? "d_spacing" : "native"));
    }
}

bool ProjectViewModel::patternDSpacing() const { return patternXAxis() == QLatin1String("d_spacing"); }

QString ProjectViewModel::patternXAxis() const {
    if (!session_pattern_x_axis_.isEmpty()) {
        return session_pattern_x_axis_;
    }
    return QString::fromStdString(project_->pattern_x_axis.value_or("native"));
}

void ProjectViewModel::setPatternXAxis(const QString& token) {
    if (token == patternXAxis()) {
        return;
    }
    if (token == QLatin1String("q") || token == QLatin1String("sin_theta_over_lambda")) {
        session_pattern_x_axis_ = token;
        published_pattern_x_axis_ = token;
        emit patternXAxisChanged();
        if (published_pattern_d_spacing_) {
            published_pattern_d_spacing_ = false;
            emit patternDSpacingChanged();
        }
        report_->refresh();  // the report's charts follow the axis, which no edit carries
        return;
    }
    if (token != QLatin1String("native") && token != QLatin1String("d_spacing")) {
        return;
    }
    const bool held = !session_pattern_x_axis_.isEmpty();
    session_pattern_x_axis_.clear();
    edi::Project& project = *project_;
    if (project.pattern_x_axis.value_or("native") != token.toStdString()) {
        apply_report_setting(edi::Edit::assign(project.pattern_x_axis, std::optional<std::string>(token.toStdString())).in_place());
    } else if (held) {  // back from Q or sinθ/λ to the axis the project already names
        published_pattern_x_axis_ = token;
        emit patternXAxisChanged();
        if (patternDSpacing() != published_pattern_d_spacing_) {
            published_pattern_d_spacing_ = patternDSpacing();
            emit patternDSpacingChanged();
        }
        report_->refresh();
    }
}

bool ProjectViewModel::evolutionErrorBars() const { return project_->evolution_error_bars.value_or(true); }

void ProjectViewModel::setEvolutionErrorBars(bool on) {
    if (on != evolutionErrorBars()) {
        // The chart redraws at once, during a fit too (the owner, 2026-11-04).
        apply_report_setting(edi::Edit::assign(project_->evolution_error_bars, std::optional<bool>(on)).in_place(), true);
    }
}

bool ProjectViewModel::evolutionRangeWithSu() const {
    return project_->evolution_range.value_or("values") == "values_su";
}

void ProjectViewModel::setEvolutionRangeWithSu(bool on) {
    if (on != evolutionRangeWithSu()) {
        apply_report_setting(edi::Edit::assign(project_->evolution_range,
                                               std::optional<std::string>(on ? "values_su" : "values")).in_place(),
                             true);
    }
}

void ProjectViewModel::setCurrentStructureIndex(int index) {
    if (index != current_structure_ && index >= -1 && index < structure_models_.size()) {
        current_structure_ = index;
        publishCurrent();
    }
}

void ProjectViewModel::setCurrentExperimentIndex(int index) {
    if (scan_) {
        // A choice while a scan runs stops following it; the chosen dataset is shown as its row gives it.
        if (fit_ != nullptr && (fit_->scanning() || fit_->catchingUp())) {
            fit_->setFollowing(false);
        }
        viewDataset(index);
        return;
    }
    if (index != current_experiment_ && index >= -1 && index < experiment_models_.size()) {
        if (k_marks_.active) setKSearchActive(false);  // the marks belong to the experiment they were made on
        current_experiment_ = index;
        publishCurrent();
    }
}

namespace {
// The selections asked to be written and not yet on disk, by settings file and project key, each with its generation:
// a worker writes only the newest one for its key, and a read takes a pending value before the file's.
class PendingSelections {
   public:
    std::uint64_t put(const QString& path, const QString& key, const QStringList& value) {
        const std::lock_guard lock(mutex_);
        const std::uint64_t generation = ++counter_;
        pending_.insert(slot(path, key), {generation, value});
        return generation;
    }
    bool newest(const QString& path, const QString& key, std::uint64_t generation) {
        const std::lock_guard lock(mutex_);
        const auto it = pending_.constFind(slot(path, key));
        return it != pending_.cend() && it->generation == generation;
    }
    void written(const QString& path, const QString& key, std::uint64_t generation) {
        const std::lock_guard lock(mutex_);
        const auto it = pending_.find(slot(path, key));
        if (it != pending_.end() && it->generation == generation) pending_.erase(it);
    }
    std::optional<QStringList> value(const QString& path, const QString& key) {
        const std::lock_guard lock(mutex_);
        const auto it = pending_.constFind(slot(path, key));
        return it != pending_.cend() ? std::optional(it->value) : std::nullopt;
    }

   private:
    struct Entry {
        std::uint64_t generation = 0;
        QStringList value;
    };
    static QString slot(const QString& path, const QString& key) { return path + QLatin1Char('\n') + key; }
    std::mutex mutex_;
    std::uint64_t counter_ = 0;
    QHash<QString, Entry> pending_;
};

PendingSelections& pending_selections() {
    static PendingSelections pending;
    return pending;
}
}  // namespace

QStringList ProjectViewModel::storedSelection() const {
    if (project_->path.empty() || settings_file_path().isEmpty()) {
        return {};
    }
    // A selection still on its way to the file is the newest one: a project closed and opened again at once reads it.
    if (const std::optional<QStringList> pending = pending_selections().value(settings_file_path(), selectionKey()))
        return *pending;
    QSettings store(settings_file_path(), QSettings::IniFormat);
    store.beginGroup(QStringLiteral("Selections"));
    return store.value(selectionKey()).toStringList();
}

std::uint64_t ProjectViewModel::noteSelection() const {
    // The newest selection is recorded at once, before any write of the file, so a project opened again reads it
    // (storedSelection) even while the write waits for a fit to end. Recording takes a lock, never the disk.
    if (!selection_restored_ || project_->path.empty() || settings_file_path().isEmpty()) {
        return 0;
    }
    const StructureViewModel* structure = currentStructure();
    const ExperimentViewModel* experiment = scan_ ? nullptr : currentExperiment();
    QString dataset;
    if (scan_ && scan_session_ != nullptr && current_dataset_ >= 0 &&
        current_dataset_ < static_cast<int>(scan_session_->datasets().files.size())) {
        dataset = QString::fromStdString(scan_session_->datasets().files[static_cast<std::size_t>(current_dataset_)]);
    }
    return pending_selections().put(settings_file_path(), selectionKey(),
                                    {structure ? structure->name() : QString(), experiment ? experiment->name() : QString(), dataset});
}

void ProjectViewModel::storeSelection() const {
    // The file is written on a worker, one write at a time, as a followed scan changes the dataset every run and a
    // write of the settings file took tens of milliseconds on the GUI thread. A write still pending at quit is waited
    // for with the rest of the pool (main.cpp).
    const std::uint64_t generation = noteSelection();
    if (generation == 0) return;
    const QString path = settings_file_path(), key = selectionKey();
    const std::optional<QStringList> value = pending_selections().value(path, key);
    if (!value) return;
    run_in_background([path, key, value = *value, generation] {
        static std::mutex writing;
        const std::lock_guard lock(writing);
        // Only the newest selection asked for under this file and key is written; another project's key is its own.
        if (!pending_selections().newest(path, key, generation)) return;
        {
            QSettings store(path, QSettings::IniFormat);
            store.beginGroup(QStringLiteral("Selections"));
            store.setValue(key, value);
            store.sync();
        }
        pending_selections().written(path, key, generation);
    });
}

void ProjectViewModel::setStackedSpacing(const QString& spacing) {
    const QString known = QString::fromStdString(edi::stacked_spacing_names()[static_cast<std::size_t>(
        edi::stacked_spacing_or_default(spacing.toStdString()))]);
    if (known != stacked_spacing_) {
        stacked_spacing_ = known;
        storeViewSettings();
        emit stackedSpacingChanged();
    }
}

void ProjectViewModel::setMapDirection(const QString& direction) {
    const QString known = QString::fromStdString(edi::scan_map_direction_names()[static_cast<std::size_t>(
        edi::scan_map_direction_or_default(direction.toStdString()))]);
    if (known != map_direction_) {
        map_direction_ = known;
        storeViewSettings();
        emit mapDirectionChanged();
    }
}

void ProjectViewModel::restoreViewSettings() {
    if (project_->path.empty() || settings_file_path().isEmpty()) {
        return;
    }
    // Both values are read before either is applied, and applied without storing: a setter writes both
    // fields, so applying the spacing first would overwrite the saved direction with the current one.
    QSettings store(settings_file_path(), QSettings::IniFormat);
    store.beginGroup(QStringLiteral("ProjectViews"));
    store.beginGroup(selectionKey());
    const QString spacing = QString::fromStdString(edi::stacked_spacing_names()[static_cast<std::size_t>(
        edi::stacked_spacing_or_default(store.value(QStringLiteral("stackedSpacing")).toString().toStdString()))]);
    const QString direction = QString::fromStdString(edi::scan_map_direction_names()[static_cast<std::size_t>(
        edi::scan_map_direction_or_default(store.value(QStringLiteral("mapDirection")).toString().toStdString()))]);
    if (spacing != stacked_spacing_) {
        stacked_spacing_ = spacing;
        emit stackedSpacingChanged();
    }
    if (direction != map_direction_) {
        map_direction_ = direction;
        emit mapDirectionChanged();
    }
}

void ProjectViewModel::storeViewSettings() const {
    if (!selection_restored_ || project_->path.empty() || settings_file_path().isEmpty()) {
        return;
    }
    QSettings store(settings_file_path(), QSettings::IniFormat);
    store.beginGroup(QStringLiteral("ProjectViews"));
    store.beginGroup(selectionKey());
    store.setValue(QStringLiteral("stackedSpacing"), stacked_spacing_);
    store.setValue(QStringLiteral("mapDirection"), map_direction_);
}

QString ProjectViewModel::selectionKey() const {
    // The project's folder, percent-encoded so its slashes do not make groups of the ini file.
    return QString::fromLatin1(
        QUrl::toPercentEncoding(QFileInfo(QString::fromStdString(project_->path)).absoluteFilePath()));
}

void ProjectViewModel::publishCurrent() {
    const PublicationScope publication(*this);
    if (retired_) return;
    const bool changed = current_structure_ != published_structure_index_ || currentStructure() != published_structure_ ||
        currentExperimentIndex() != published_experiment_index_ || currentExperiment() != published_experiment_;
    if (changed && selection_restored_) {
        noteSelection();
        selection_store_timer_.start();
    }
    if (current_structure_ != published_structure_index_) {
        published_structure_index_ = current_structure_;
        emit currentStructureIndexChanged();
        if (retired_) return;
    }
    if (currentStructure() != published_structure_) {
        published_structure_ = currentStructure();
        showStructureView();
        emit currentStructureChanged();
        if (retired_) return;
    }
    if (currentExperiment() != published_experiment_ && (edi::fits_a_scan(*project_) || edi::single_fit_index(*project_))) {
        syncParameterTable();  // only the scoped table changes with selection; model edits refresh all views in publish
        if (retired_) return;
    }
    if (currentExperimentIndex() != published_experiment_index_) {
        published_experiment_index_ = currentExperimentIndex();
        // The current experiment and its datasets follow the dataset shown (edi ADR-0134).
        if (!scan_) syncExperimentGroups();
        emit currentExperimentIndexChanged();
    }
    if (currentExperiment() != published_experiment_) {
        published_experiment_ = currentExperiment();
        emit currentExperimentChanged();
        if (retired_) return;
    }
}

void ProjectViewModel::publishMetadata() {
    const PublicationScope publication(*this);
    if (retired_) return;
    const auto update = [this](QString& published, const QString& current, void (ProjectViewModel::*signal)()) {
        if (current != published) {
            published = current;
            emit(this->*signal)();
            if (retired_) return;
        }
    };
    update(published_name_, name(), &ProjectViewModel::nameChanged);
    if (retired_) return;
    update(published_title_, title(), &ProjectViewModel::titleChanged);
    if (retired_) return;
    update(published_description_, description(), &ProjectViewModel::descriptionChanged);
    if (retired_) return;
    update(published_authors_, authors(), &ProjectViewModel::authorsChanged);
    if (retired_) return;
    update(published_su_rule_, suRule(), &ProjectViewModel::suRuleChanged);
    if (retired_) return;
    update(published_last_modified_, lastModified(), &ProjectViewModel::lastModifiedChanged);
    if (retired_) return;
    if (patternXAxis() != published_pattern_x_axis_) {
        published_pattern_x_axis_ = patternXAxis();
        emit patternXAxisChanged();
        if (retired_) return;
    }
    if (patternDSpacing() != published_pattern_d_spacing_) {
        published_pattern_d_spacing_ = patternDSpacing();
        emit patternDSpacingChanged();
        if (retired_) return;
    }
    if (evolutionErrorBars() != published_evolution_error_bars_ ||
        evolutionRangeWithSu() != published_evolution_range_with_su_) {
        const bool bars = evolutionErrorBars() != published_evolution_error_bars_;
        const bool range = evolutionRangeWithSu() != published_evolution_range_with_su_;
        published_evolution_error_bars_ = evolutionErrorBars();
        published_evolution_range_with_su_ = evolutionRangeWithSu();
        if (evolution_ != nullptr) {
            evolution_->viewSettingsChanged();
        }
        if (bars) {
            emit evolutionErrorBarsChanged();
        }
        if (range) {
            emit evolutionRangeWithSuChanged();
        }
    }
}

std::shared_ptr<ProjectViewModel::WidgetCreationInput> ProjectViewModel::prepareWidgetCreation(const CreationAction& action) {
    if (widget_creation_input_ || widget_file_input_) throw std::runtime_error("An original input is already prearmed");
    if (const auto refusal = editReadinessRefusal(false); !refusal.isEmpty()) throw std::runtime_error(refusal.toStdString());
    auto input = std::make_shared<WidgetCreationInput>(); input->expected = action;
    input->proof.before=edi::work_stamps(*project_);
    input->outcome.message = tr("The original creation control did not commit");
    widget_creation_input_ = input; return input;
}
void ProjectViewModel::finishWidgetCreation(const std::shared_ptr<WidgetCreationInput>& input) noexcept {
    if (widget_creation_input_ == input) widget_creation_input_.reset();
}
void ProjectViewModel::noteLoaded(const LoadNotes& notes, const GsasNotes& gsas) {
    const QPointer<ProjectViewModel> self(this);
    for (std::size_t k = 0; k < notes.size(); ++k) {
        edi::DataLoadOutcome outcome = notes[k].second;
        outcome.background_replaced = outcome.background_replaced && loading_new_ == 0 && k < gsas.continued.size() && gsas.continued[k];
        noteLoaded(QString::fromStdString(notes[k].first), outcome);
    }
    const auto say = [this, self](const QString& text) {
        if (self && !retired_) emit information(text);
    };
    const auto named = [](const QStringList& files) {
        return files.size() == 1 ? files.front() : tr("%1 and %2 more").arg(files.front()).arg(files.size() - 1);
    };
    if (gsas.bin_counts) say(QString::fromUtf8(edi::kGsasBinCountsNote));
    for (const auto& [note, files] : gsas.uncertainties) say(named(files) + QStringLiteral(": ") + note);
    if (!gsas.calibration.isEmpty())
        say(tr("The calibration of '%1' was not used for %2: it needs one detector bank, and only one, with a DIFC within "
               "5 % of it. Each bank has the values its file gives.").arg(gsas.experiment, named(gsas.calibration)));
    if (!gsas.settings.isEmpty())
        say(tr("The detector settings of '%1' were not used for %2: it has several detector banks, and nothing shows which one "
               "they are for. Each bank starts with those of a new experiment.").arg(gsas.experiment, named(gsas.settings)));
    if (!gsas.start_angle.isEmpty())
        say(tr("No detector angle was found for at least one bank of %1. It starts at %2°: set it in the Instrument group.")
                .arg(named(gsas.start_angle)).arg(edi::kStartTwothetaBank));
    if (self && !retired_) noteConversions(notes, gsas);
}
// A value with all its digits and its units. A DIFC shown to three digits, 2010 for 2011, is not the one to type again.
static QString whole_value(const std::string& item, double value) {
    const std::string units = edi::units_label(item);
    return QString::fromStdString(edi::edit_text(edi::shown_number(item, value)) + (units.empty() ? "" : " " + units));
}

// What a file loaded over measured data did to the d-to-TOF conversions, in one line for what was kept and one for what was
// replaced, however many banks it has. The old values are all named: such a load cannot be undone.
void ProjectViewModel::noteConversions(const LoadNotes& notes, const GsasNotes& gsas) {
    const QPointer<ProjectViewModel> self(this);
    QStringList kept;
    QStringList replaced;
    for (std::size_t k = 0; k < std::min(notes.size(), gsas.conversions.size()); ++k) {
        const QString name = QString::fromStdString(notes[k].first);
        QStringList terms;
        for (const std::string& item : gsas.conversions[k].kept) terms.append(QString::fromStdString(edi::shown_label(item)));
        if (!terms.isEmpty()) kept.append(QStringLiteral("%1 (%2)").arg(name, terms.join(QStringLiteral(", "))));
        terms.clear();
        for (const auto& [item, value] : gsas.conversions[k].replaced)
            terms.append(QStringLiteral("%1 %2").arg(QString::fromStdString(edi::shown_label(item)), whole_value(item, value)));
        if (!terms.isEmpty()) replaced.append(QStringLiteral("%1 (%2)").arg(name, terms.join(QStringLiteral(", "))));
    }
    const QString between = QStringLiteral("; ");
    if (!kept.isEmpty())
        emit information(tr("The fitted calibration was kept for %1. %2 holds other values.").arg(kept.join(between), gsas.conversions_from));
    if (self && !retired_ && !replaced.isEmpty())
        emit information(tr("The calibration was taken from %1. The values before it: %2.").arg(gsas.conversions_from, replaced.join(between)));
}
// What a load's options did to an experiment, in Messages (edi ADR-0126): each essential value set, each region added,
// the background estimate, and the common scale factor's own notes.
void ProjectViewModel::noteLoaded(const QString& name, const edi::DataLoadOutcome& outcome) {
    for (const edi::EssentialValue& value : outcome.essentials)
        emit information(tr("%1 of %2 set to %3")
                             .arg(QString::fromStdString(value.label), name,
                                  whole_value(value.item, value.value)));
    // A constant-wavelength pattern's region is its direct beam; a time-of-flight pattern's are its noisy ends.
    const char* variant = outcome.noisy_ends ? "time-of-flight" : "";
    const int replaced = static_cast<int>(outcome.regions_replaced);
    if (replaced > 0 && outcome.regions.empty())
        emit information(tr("The %n excluded region(s) of %1 removed: the new data ask for none", nullptr, replaced).arg(name));
    for (const auto& [start, end] : outcome.regions) {
        const QString from = QString::fromStdString(edi::display_text("excluded_region.start", start, variant));
        const QString to = QString::fromStdString(edi::display_text("excluded_region.end", end, variant));
        if (outcome.noisy_ends)
            emit information(replaced == 0 ? tr("Excluded region %1 to %2 added to %3 for a noisy end").arg(from, to, name)
                                           : tr("Excluded region %1 to %2 for a noisy end replaced the %n excluded region(s) of %3",
                                                nullptr, replaced).arg(from, to, name));
        else
            emit information(replaced == 0 ? tr("Excluded region %1 to %2 added to %3 for the direct beam").arg(from, to, name)
                                           : tr("Excluded region %1 to %2 for the direct beam replaced the %n excluded region(s) of %3",
                                                nullptr, replaced).arg(from, to, name));
    }
    // The points that were not measured are no region of the experiment, so they are named apart from what the step did.
    for (const edi::UnmeasuredLine& line : outcome.unmeasured) {
        const QString from = QString::fromStdString(edi::display_text("excluded_region.start", line.start, variant));
        const QString to = QString::fromStdString(edi::display_text("excluded_region.end", line.end, variant));
        if (line.places > 1)
            emit information(tr("%1 of %2 from %3 to %4 were not measured: no fit takes them")
                                 .arg(QString::fromStdString(line.count_text()), name, from, to));
        else
            emit information(line.start == line.end
                                 ? tr("The point of %1 at %2 was not measured: no fit takes it").arg(name, from)
                                 : tr("The points of %1 from %2 to %3 were not measured: no fit takes them").arg(name, from, to));
    }
    if (outcome.background_replaced && outcome.fitted_background_replaced) {
        emit information(fittedBackgroundReplaced(name, QString::fromStdString(outcome.background_note)));
    } else if (outcome.background_replaced) {
        emit information(outcome.background_note.empty()
                             ? tr("Loading new data replaced the background for %1.").arg(name)
                             : tr("Loading new data replaced the background for %1 (%2).")
                                   .arg(name, QString::fromStdString(outcome.background_note)));
    } else if (outcome.background_estimated)
        emit information(outcome.background_note.empty()
                             ? tr("Background of %1 estimated automatically").arg(name)
                             : tr("Background of %1 estimated automatically: %2").arg(name, QString::fromStdString(outcome.background_note)));
    else if (outcome.background_kept)
        emit information(tr("Background of %1 kept as it was; it is recorded as the estimate for the new data and estimates again "
                            "when the data or the settings change").arg(name));
    else if (!outcome.background_note.empty())
        emit information(tr("Background of %1 was not estimated: %2").arg(name, QString::fromStdString(outcome.background_note)));
    if (outcome.scaled) noteUnscaled(name, *outcome.scaled);
}

// An experiment with measured data whose phase scales the common factor left as they were: one line in Messages.
// Without measured data there is nothing to bring the calculation to, so nothing is said.
// Calculated peaks that miss the measured ones (overlap below one half) are a warning naming the likely causes; the
// scale still matches the peak heights, which does not need the positions to agree.
void ProjectViewModel::noteUnscaled(const edi::ExperimentBase& experiment, const edi::CommonScaleOutcome& scaled) {
    const bool measured = experiment.reflections ? !experiment.reflections->index_h.get().empty()
                                                 : experiment.data.has_value() && !experiment.calculation_only;
    if (measured) noteUnscaled(QString::fromStdString(experiment.name), scaled);
}
void ProjectViewModel::noteUnscaled(const QString& name, const edi::CommonScaleOutcome& scaled) {
    if (scaled.background_started)
        emit information(tr("%1 had no background points: one was added at the measured baseline").arg(name));
    if (scaled.overlap && *scaled.overlap < 0.5)
        emit information(tr("Warning: the calculated peaks of %1 do not line up with the measured ones (overlap %2). "
                            "Check the wavelength, the zero shift and the cell")
                             .arg(name)
                             .arg(*scaled.overlap, 0, 'f', 2));
    if (!scaled.applied)
        emit information(tr("Phase scales of %1 were left as they were: the calculation could not be brought to the "
                            "data's level (nothing calculated, or no factor above zero)")
                             .arg(name));
}

namespace {
bool is_scalar_control(ProjectEditor::CreationAction::Kind kind) {
    using Kind=ProjectEditor::CreationAction::Kind;
    return kind==Kind::AbsorptionType || kind==Kind::ExtinctionType || kind==Kind::MosaicDistribution || kind==Kind::CutoffFwhm || kind==Kind::DatasetWeight;
}
// PhaseScale is the Estimate beside Add linked structure: no membership change, the common scale alone.
bool is_phase_control(ProjectEditor::CreationAction::Kind kind) {
    using Kind=ProjectEditor::CreationAction::Kind;
    return kind==Kind::PhaseAppend || kind==Kind::PhaseRetarget ||
        kind==Kind::PhaseEnabled || kind==Kind::PhaseRemove || kind==Kind::PhaseScale || kind==Kind::PhaseSolo;
}
bool is_experiment_control(ProjectEditor::CreationAction::Kind kind) {
    using Kind=ProjectEditor::CreationAction::Kind;
    return is_phase_control(kind) || is_scalar_control(kind) || kind==Kind::PeakProfile || kind==Kind::ExclusionAppend ||
        kind==Kind::ExclusionStart || kind==Kind::ExclusionEnd || kind==Kind::ExclusionRemove;
}
bool is_structure_metadata(ProjectEditor::CreationAction::Kind kind) {
    using Kind=ProjectEditor::CreationAction::Kind;
    return kind==Kind::SpaceGroupName || kind==Kind::SpaceGroupNumber || kind==Kind::SpaceGroupSetting;
}
bool is_site_edit(ProjectEditor::CreationAction::Kind kind) {
    using Kind=ProjectEditor::CreationAction::Kind;
    return kind==Kind::AtomAppend || kind==Kind::AtomText || kind==Kind::AtomRemove || kind==Kind::AtomAdpType;
}
// The experiment a control belongs to, and its excluded region or linked structure when the control is of one; null
// when the row is no longer in the project.
struct ExperimentRow {
    edi::ExperimentBase* experiment=nullptr;
    const edi::ExcludedRegion* region=nullptr;
    const edi::LinkedStructure* link=nullptr;
};
ExperimentRow find_experiment_row(edi::Project& project, const ProjectEditor::CreationAction& actual) {
    using Kind=ProjectEditor::CreationAction::Kind;
    const bool scalar_control=is_scalar_control(actual.kind);
    const bool phase_control=is_phase_control(actual.kind);
    edi::ExperimentBase* experiment=nullptr;const edi::ExcludedRegion* region=nullptr;const edi::LinkedStructure* link=nullptr;
    for(const auto& held:project.experiments) {
        if((scalar_control || actual.kind==Kind::PeakProfile || actual.kind==Kind::ExclusionAppend || actual.kind==Kind::PhaseAppend || actual.kind==Kind::PhaseScale) && held.get()==actual.row)experiment=held.get();
        if(!phase_control)for(const auto& row:held->excluded_regions)if(row.get()==actual.row){experiment=held.get();region=row.get();}
        if(phase_control && actual.kind!=Kind::PhaseAppend && actual.kind!=Kind::PhaseScale)
            for(const auto& row:held->linked_structures)if(row.get()==actual.row){experiment=held.get();link=row.get();}
    }
    return {experiment,region,link};
}
// The same for a structure and its atom.
struct StructureRow {
    const edi::Structure* structure=nullptr;
    const edi::AtomSite* atom=nullptr;
};
StructureRow find_structure_row(const edi::Project& project, const ProjectEditor::CreationAction& actual) {
    using Kind=ProjectEditor::CreationAction::Kind;
    const bool structure_metadata=is_structure_metadata(actual.kind);
    const bool site_edit=is_site_edit(actual.kind);
    const edi::Structure* structure=nullptr;const edi::AtomSite* atom=nullptr;
    for(const auto& held:project.structures) {
        if((structure_metadata || actual.kind==Kind::AtomAppend) && held.get()==actual.row)structure=held.get();
        if(site_edit && actual.kind!=Kind::AtomAppend)
            for(const auto& site:held->atom_sites)if(site.get()==actual.row){structure=held.get();atom=site.get();}
    }
    return {structure,atom};
}
// Whether the experiment already has the value the control sets.
bool experiment_control_unchanged(const ProjectEditor::CreationAction& actual, const edi::ExperimentBase& experiment,
                                  const edi::LinkedStructure* link, const edi::ExcludedRegion* region) {
    using Kind=ProjectEditor::CreationAction::Kind;
    return actual.kind==Kind::PhaseRetarget?link && edi::KeyTraits<edi::LinkedStructure>::canonical(link->structure_id.value())==actual.text.toStdString():
        actual.kind==Kind::PhaseEnabled?link && link->enabled.get()==bool(actual.number):
        actual.kind==Kind::PhaseSolo?link && std::ranges::all_of(experiment.linked_structures,[link](const auto& held){return held->enabled.get()==(held.get()==link);}):
        actual.kind==Kind::AbsorptionType?(experiment.absorption.type?std::string_view(*experiment.absorption.type):std::string_view("none"))==actual.text.toStdString():
        actual.kind==Kind::ExtinctionType?experiment.extinction.type.value_or("none")==actual.text.toStdString():
        actual.kind==Kind::MosaicDistribution?experiment.extinction.mosaic_distribution.value_or("")==actual.text.toStdString():
        actual.kind==Kind::CutoffFwhm?experiment.peak.cutoff_fwhm==actual.number:
        actual.kind==Kind::DatasetWeight?experiment.dataset_weight==actual.number:
        actual.kind==Kind::PeakProfile?edi::effective_peak_type(experiment)==actual.text.toStdString():
        actual.kind==Kind::ExclusionStart?region && region->first.get()==actual.number:
        actual.kind==Kind::ExclusionEnd?region && region->second.get()==actual.number:false;
}
// Whether the structure, or its atom, already has the value the control sets.
bool structure_control_unchanged(const ProjectEditor::CreationAction& actual, const edi::Structure& structure,
                                 const edi::AtomSite* atom) {
    using Kind=ProjectEditor::CreationAction::Kind;
    const auto text=actual.text.toStdString();bool equal=false;
    if(actual.kind==Kind::SpaceGroupName)equal=edi::same_space_group_name(structure.space_group.name_h_m.value(),text);
    else if(actual.kind==Kind::SpaceGroupNumber)equal=actual.number>0?
        structure.space_group.it_number && *structure.space_group.it_number==actual.number:!structure.space_group.it_number;
    else if(actual.kind==Kind::SpaceGroupSetting)equal=structure.space_group.coord_system_code.value()==text;
    else if(atom && actual.kind==Kind::AtomAdpType)equal=atom->adp_type.value()==text;
    else if(atom && actual.kind==Kind::AtomText) {
        if(actual.field=="label")equal=atom->id.value()==text;
        else if(actual.field=="typeSymbol")equal=atom->type_symbol.value()==text;
        else if(actual.field=="wyckoffLetter")equal=atom->wyckoff_letter.value()==text;
        else if(actual.field=="adpType")equal=atom->adp_type.value()==text;
    }
    return equal;
}
}  // namespace

QString ProjectViewModel::phaseControlRefusal(const CreationAction& actual, const edi::ExperimentBase& experiment,
                                              const edi::LinkedStructure* link,
                                              const std::shared_ptr<WidgetCreationInput>& input) {
    using Kind=CreationAction::Kind;
    QString refusal;
    // crysta's reason a link would be refused (a Le Bail or Pawley structure on a single crystal), which the
    // user sees; the other refusals here are of a stale offer.
    std::string link_refused;
    if(actual.kind==Kind::PhaseRetarget) {
        const auto id=actual.text.toStdString();bool offered=false;
        for(const auto& structure:project_->structures) {
            const auto& raw=structure->name.value();
            if((raw.empty()?std::string_view("structure"):std::string_view(raw))==id)offered=true;
        }
        if(!link || !link->enabled.get() || !offered)refusal=tr("The linked structure target is unavailable or disabled");
        else if(edi::KeyTraits<edi::LinkedStructure>::canonical(link->structure_id.value())!=id)
            link_refused=link_refusal(*project_,experiment,id);
    } else if(actual.kind==Kind::PhaseRemove && experiment.linked_structures.size()<=1)
        refusal=tr("The final linked structure cannot be removed");
    else if(actual.kind==Kind::PhaseEnabled && actual.number!=0 && actual.number!=1)
        refusal=tr("The linked structure flag must be boolean");
    else if(((actual.kind==Kind::PhaseEnabled && actual.number==1) || actual.kind==Kind::PhaseSolo) && link && !link->enabled.get())
        link_refused=link_refusal(*project_,experiment,link->structure_id.value());
    else if(actual.kind==Kind::PhaseAppend) {
        const std::string next=next_link_target(*project_,experiment,link_refused);
        if(!next.empty() || link_refused.empty()) {
            link_refused.clear();
            if(next.empty() || next!=actual.text.toStdString())refusal=tr("The offered linked structure has changed");
            if(input && input->bounded_result && !assistant_result_name(next)) {
                input->result_identity_refused=true;
                refusal=tr("The linked structure identity exceeds the assistant result limit; no edit was made");
            }
        }
    }
    if(refusal.isEmpty() && !link_refused.empty())refusal=QString::fromStdString(link_refused);
    return refusal;
}

// The items of the instrument file whose values the experiment holds, in the file's order.
static std::vector<const edi::ParameterSpec*> instrument_file_specs(edi::ExperimentBase& experiment) {
    std::vector<const edi::ParameterSpec*> held;
    const std::vector<edi::Parameter*> parameters = experiment.parameters();
    for (const auto& row : experiment.instrument_file_items) {
        const auto same = [&row](const edi::Parameter* parameter) {
            return parameter->spec != nullptr && row->tag.value() == parameter->spec->edi_names[0];
        };
        if (const auto found = std::ranges::find_if(parameters, same); found != parameters.end()) held.push_back((*found)->spec);
    }
    return held;
}

QString ProjectViewModel::applyExperimentControl(const edi::Edit& change, bool structural, const CreationAction& actual,
                                                 const std::shared_ptr<WidgetCreationInput>& input) {
    const QPointer<ProjectViewModel> self(this);
    using Kind=CreationAction::Kind;
    const bool phase_control=is_phase_control(actual.kind);
    const auto [experiment,region,link]=find_experiment_row(*project_,actual);
    if(!experiment) {
        const auto message=tr("The original experiment control member is unavailable");if(input)input->outcome.message=message;return message;
    }
    // Cached Qt row counts/keys are not scientific membership authority.
    // Reentrant publication must refuse before even an equal-value result.
    if(const auto pending=userEditRefusal(change);!pending.isEmpty()){if(input)input->outcome.message=pending;return pending;}
    if(phase_control) {
        const QString refusal=phaseControlRefusal(actual,*experiment,link,input);
        if(!refusal.isEmpty()){if(input)input->outcome.message=refusal;return refusal;}
    }
    const bool equal=experiment_control_unchanged(actual,*experiment,link,region);
    if(equal)return {};
    EditOutcome result;
    // Membership edits request one preview. Rescaling is the explicit Estimate action (ADR-0094):
    // its forward calculation must not run inside every link edit on the GUI thread.
    const bool rescale = actual.kind == Kind::PhaseScale;
    const auto scaled=std::make_shared<edi::CommonScaleOutcome>();
    const edi::Edit edit=rescale?edi::Edit::rescaled(*project_,*experiment,change,scaled):change;
    const StepRecorder step(*this,edit.footprint());
    const std::vector<const edi::ParameterSpec*> of_file=actual.kind==Kind::PeakProfile?instrument_file_specs(*experiment):std::vector<const edi::ParameterSpec*>{};
    result=applyEdit(edit,structural);
    if(self && rescale && result.applied)noteUnscaled(*experiment,*scaled);
    // A new peak function may have no place for some values of the instrument file (ADR-0129): they are named once the
    // pattern is calculated with it; a function it cannot be calculated with is taken back, and they with it.
    if(self && !retired_ && !of_file.empty() && result.applied) {
        const std::vector<const edi::ParameterSpec*> left=instrument_file_specs(*experiment);
        QStringList unused;
        for(const edi::ParameterSpec* spec:of_file)
            if(std::ranges::find(left,spec)==left.end())unused.append(QString::fromStdString(edi::label(edi::uid_of(*spec))));
        if(!unused.isEmpty()) {
            const QString text=tr("The peak function %1 does not use %2 of the instrument file %3. The file keeps them, and Undo brings them back.")
                                   .arg(QString::fromStdString(edi::option_label("peak_profile.function",actual.text.toStdString())),
                                        unused.join(QStringLiteral(", ")),QString::fromStdString(experiment->instrument_file_name));
            const auto tell=[this,text](const QString& refusal){if(refusal.isEmpty())emit information(text);};
            if(edit_calculation_ && edit_calculation_->from==action_from_)edit_calculation_->told.push_back(tell);
            else tell({});
        }
    }
    if(input)input->outcome=result;
    if(!self)return result.applied?QString{}:result.message;
    if(!retired_) {
        const bool publishing_before=editing_;editing_=true;
        const auto restore=qScopeGuard([self,publishing_before]{if(self)self->editing_=publishing_before;});
        try {syncUndo();}catch(...){if(!result.applied)throw;result.published=false;result.message=tr("The edit was applied, but its presentation could not be completed.\nUndo or reopen the project before further changes.");if(input)input->outcome=result;if(self)holdPublicationFailure(result.message);}
    }
    return result.applied?QString{}:result.message;
}

QString ProjectViewModel::apply_creation_control(const edi::Edit& change, bool structural, const CreationAction& actual) {
    const PublicationScope publication(*this);
    const QPointer<ProjectViewModel> self(this);
    const auto input = widget_creation_input_;
    if (widget_input_ || widget_relation_input_ || widget_background_input_ || widget_file_input_)
        return tr("A different original input is still being completed");
    const bool generated_atom = actual.kind == CreationAction::Kind::AtomAppend;
    if (input) {
        const auto& expected=input->expected;
        if (input->consumed || expected.kind!=actual.kind || expected.row!=actual.row || expected.field!=actual.field ||
            (!generated_atom && expected.text!=actual.text) || expected.number!=actual.number)
            return tr("A different creation control cannot enter this original input");
        if (generated_atom && input->bounded_result &&
            (actual.text.isEmpty() || actual.text.contains(QChar(0)) || static_cast<std::uint64_t>(actual.text.toUtf8().size())>edi::assistant::Limits::id_bytes)) {
            input->consumed=true;input->result_identity_refused=true;
            input->outcome.message=tr("The generated atom identity exceeds the assistant result limit; no edit was made");
            return input->outcome.message;
        }
    }
    const bool previous=widget_input_executing_;
    const auto release=qScopeGuard([self,previous]{if(self)self->widget_input_executing_=previous;});
    if(input){input->consumed=true;widget_input_executing_=true;}
    const auto capture=qScopeGuard([self,input] {
        if(self && !self->retired_ && input && self->widget_creation_input_==input &&
            input->consumed && input->outcome.applied && input->outcome.published)
            self->captureWidgetEditProof(input->proof,input->applied_result);
    });
    const bool experiment_control=is_experiment_control(actual.kind);
    if(experiment_control) {
        const QString refusal=applyExperimentControl(change,structural,actual,input);
        // The linked structures' table has no field to show it at; the other controls show the project's last error.
        if(!input && self && !retired_ && !refusal.isEmpty()) {
            if(is_phase_control(actual.kind))announceRefused(refusal);
            else setLastError(refusal);
        }
        return refusal;
    }
    const bool structure_metadata=is_structure_metadata(actual.kind);
    const bool site_edit=is_site_edit(actual.kind);
    if(!structure_metadata && !site_edit) {
        if(!input)return apply(change,structural);
        input->outcome=applyEdit(change,structural);
        return input->outcome.applied?QString{}:input->outcome.message;
    }
    const auto [structure,atom]=find_structure_row(*project_,actual);
    const auto refuse=[&](const QString& message) {
        if(input)input->outcome.message=message;
        else setLastError(message);
        return message;
    };
    if(!structure)return refuse(tr("The original structure or atom is no longer in this project"));
    const bool equal=structure_control_unchanged(actual,*structure,atom);
    if(equal)return {}; // No setter/write/history or publication for stored no-op.
    if(const auto pending=userEditRefusal(change);!pending.isEmpty())return refuse(pending);
    const auto warning=tr("The structure edit was applied and Undo retained, but its presentation could not be completed");
    const StepRecorder step(*this,change.footprint());
    EditOutcome result=applyEdit(change,structural);
    if(input)input->outcome=result;
    if(!self)return result.applied?QString{}:result.message;
    if(retired_)return result.applied?QString{}:result.message;
    const bool publishing_before=editing_;editing_=true;
    const auto publish_release=qScopeGuard([self,publishing_before]{if(self)self->editing_=publishing_before;});
    try {syncUndo();}
    catch(...) {
        if(!result.applied)throw;
        result.published=false;result.message=warning;
        if(input)input->outcome=result;
        holdPublicationFailure(warning);
    }
    if(self && !retired_ && !result.applied)setLastError(result.message);
    return result.applied?QString{}:result.message;
}

std::shared_ptr<ProjectViewModel::WidgetFileInput> ProjectViewModel::prepareWidgetStructureFile(
    const QUrl& path, std::shared_ptr<const edi::assistant::SelectedFile> source) {
    if (widget_file_input_ || widget_creation_input_) throw std::runtime_error("An original input is already prearmed");
    if (const auto refusal = editReadinessRefusal(false); !refusal.isEmpty()) throw std::runtime_error(refusal.toStdString());
    if (!path.isLocalFile() || !source || source->bytes.empty() || source->bytes.size() > edi::assistant::SelectedFileLimits::file_bytes)
        throw std::invalid_argument("The admitted original structure input is unavailable");
    auto input = std::make_shared<WidgetFileInput>(); input->path = path; input->source = std::move(source);
    input->outcome.message = tr("The original Structure Load did not commit");
    widget_file_input_ = input; return input;
}
std::shared_ptr<ProjectViewModel::WidgetFileInput> ProjectViewModel::prepareWidgetMeasurementFile(
    const QUrl& path, std::shared_ptr<const edi::assistant::SelectedFile> source, ExperimentViewModel* model) {
    if (widget_file_input_ || widget_creation_input_) throw std::runtime_error("An original input is already prearmed");
    if (const auto refusal = editReadinessRefusal(false); !refusal.isEmpty()) throw std::runtime_error(refusal.toStdString());
    const auto index = experiment_models_.indexOf(model);
    if (index < 0 || !path.isLocalFile() || !source || source->bytes.empty() || source->bytes.size() > edi::assistant::SelectedFileLimits::file_bytes)
        throw std::invalid_argument("The admitted original measurement input is unavailable");
    auto input = std::make_shared<WidgetFileInput>(); input->kind = WidgetFileInput::Kind::Measurement;
    input->experiment = project_->experiments[static_cast<std::size_t>(index)].get();
    input->path = path; input->source = std::move(source);
    input->outcome.message = tr("The original Load data control did not commit");
    widget_file_input_ = input; return input;
}
void ProjectViewModel::finishWidgetFile(const std::shared_ptr<WidgetFileInput>& input) noexcept {
    if (widget_file_input_ == input) widget_file_input_.reset();
}

bool ProjectViewModel::loadStructure(const QUrl& file) {
    if (heldForShownFit()) return false;
    LoadAttempt attempt(this);  // a refusal while it lasts attaches only this load's failed file (takeRefusedFile)
    const PublicationScope publication(*this);
    const QPointer<ProjectViewModel> self(this);
    if (retired_) return false;
    if (!file.isLocalFile()) {
        announceRefused(QStringLiteral("not a local file: %1").arg(file.toString()));
        return false;
    }
    EditOutcome result;
    const auto input = widget_file_input_;
    const bool previous = widget_input_executing_;
    const auto release = qScopeGuard([self, previous] { if (self) self->widget_input_executing_ = previous; });
    try {
        if (input) {
            if (input->kind != WidgetFileInput::Kind::Structure || input->consumed || input->path != file || !input->source)
                throw std::invalid_argument("The chosen structure does not match its admitted original file");
            const bool sourceCurrent=!input->source_current || input->source_current();
            if(!self || retired_ || widget_file_input_!=input)return false;
            if(!sourceCurrent) { input->source_changed=true;throw std::invalid_argument("The original attached structure changed or is unavailable"); }
            input->consumed = true; widget_input_executing_ = true;
        }
        // The app-owned file receipt carries the admitted capture. Its immutable
        // bytes are the authority, not a second path read after genuine input.
        // Ordinary manual Load keeps its existing native/CIF file-reader door.
        attempt.reading(file.toLocalFile());
        auto structure = input ? edi::structure_from_edi_text(std::string(
            reinterpret_cast<const char*>(input->source->bytes.data()), input->source->bytes.size()), "<selected structure>", [this](const std::string& note){emit message(QString::fromStdString(note));})
            : readStructure(file.toLocalFile().toStdString(), [this](const std::string& note) { emit message(QString::fromStdString(note)); });
        attempt.read();
        if (input && input->bounded_result && !assistant_result_name(structure.name.value())) {
            input->consumed = true; // The original refused input is one-shot before notifying.
            input->result_identity_refused = true;
            input->outcome.message = tr("The parsed structure identity exceeds the assistant result limit; no edit was made");
            const auto message = input->outcome.message;
            setLastError(message);
            if (self && !retired_) announceRefused(message);
            return false;
        }
        if (const QString refusal = editReadinessRefusal(false); !refusal.isEmpty()) {
            announceRefused(refusal); return false;
        }
        if(input) {
            const bool sourceCurrent=!input->source_current || input->source_current();
            if(!self || retired_ || widget_file_input_!=input)return false;
            if(!sourceCurrent) { input->source_changed=true;throw std::invalid_argument("The original attached structure changed or is unavailable"); }
        }
        const edi::Edit edit = edi::Edit::add_structure(*project_, structure);
        const StepRecorder step(*this, edit.footprint());
        result = applyEdit(edit, true);
        if (input) input->outcome = result;
        if (!self || retired_) return result.applied;
        if (result.applied) {
            syncUndo();
            if (!self || retired_) return true;
            setCurrentStructureIndex(static_cast<int>(structure_models_.size()) - 1);
            qCInfo(lcApp, "structure loaded from a file");
            return true; // Actual addition; calculation/presentation is separate.
        }
    } catch (const std::exception& refusal) {
        if (!self || retired_) return result.applied;
        if (input && input->outcome.applied) result = input->outcome;
        if (result.applied) {
            result.published = false;
            result.message = tr("The structure and its Undo were retained; final presentation was incomplete");
            if (input) input->outcome = result;
            holdPublicationFailure(result.message);
            return true;
        }
        result.message = input ? original_input_error(refusal.what())
                               : refusal_in_place(QString::fromUtf8(refusal.what()), file.toLocalFile(), LoadPlace::Structures, readKind(file.toLocalFile()));
    }
    if (input) input->outcome = result;
    if (!self || retired_) return result.applied;
    const auto message = result.message;
    setLastError(message);
    if (self && !retired_) announceRefused(message);
    return false;
}

bool ProjectViewModel::loadExperiments(const QList<QUrl>& files) {
    if (heldForShownFit()) return false;
    LoadAttempt attempt(this);  // a refusal while it lasts attaches only this load's failed file (takeRefusedFile)
    std::vector<std::string> paths;
    for (const QUrl& file : files) {
        if (!file.isLocalFile()) {
            announceRefused(QStringLiteral("not a local file: %1").arg(file.toString()));
            return false;
        }
        paths.push_back(file.toLocalFile().toStdString());
    }
    edi::Project& project = *project_;
    // The files are read and checked as a batch first: a refused file adds nothing, and the batch is one edit.
    auto added_extra = std::make_shared<StepExtra>();
    added_extra->shown_experiment = currentExperimentIndex();
    const StepRecorder step(*this, edi::Footprint::loaded(), std::move(added_extra));
    QString error;
    std::size_t first = 0;  // of the experiments added
    try {
        const auto show = [this](const std::string& note) { emit message(QString::fromStdString(note)); };
        // A file of several datasets brings them all, as one experiment (ADR-0134).
        std::vector<edi::ExperimentDataset> members;
        auto loaded = readExperiments(project, paths, show, &members);
        noteExperimentFilePlaces(loaded, paths);  // before the edit records its step
        first = project.experiments.size();
        error = apply(edi::Edit::add_experiments(project, std::move(loaded), std::move(members)), true);
    } catch (const std::exception& refusal) {
        error = QString::fromUtf8(refusal.what());
        // Said for the file the refusal is about: of several, the one whose reading failed.
        const QFileInfo failed(QString::fromStdString(edi::detail::failed_file()));
        for (const QUrl& file : files) {
            if (files.size() > 1 && QFileInfo(file.toLocalFile()) != failed) continue;
            if (const QString text = wrong_place(file.toLocalFile(), LoadPlace::Experiments, FileAt::Disk, readKind(file.toLocalFile())).text;
                !text.isEmpty())
                error = text;
            break;
        }
        setLastError(error);
    }
    if (!error.isEmpty()) {
        announceRefused(error);
        return false;
    }
    syncUndo();
    setCurrentExperimentIndex(static_cast<int>(first));
    return true;
}

const edi::Structure* ProjectViewModel::heldStructure(const std::string& name) const {
    const std::string key = edi::KeyTraits<edi::Structure>::canonical(name);
    for (const auto& held : project_->structures)
        if (edi::KeyTraits<edi::Structure>::canonical(held->name.value()) == key) return held.get();
    return nullptr;
}

bool ProjectViewModel::holdsStructureOf(const QUrl& file) const {
    // A downloaded file is compared as it was read, never read again.
    if (const auto found = read_downloads_.structures.find(file.toLocalFile().toStdString()); found != read_downloads_.structures.end()) {
        if (!found->second.structure) return false;
        const edi::Structure* held = heldStructure(found->second.structure->name.value());
        return held != nullptr && edi::same_structure_content(*held, *found->second.structure);
    }
    try {
        const edi::Structure structure = edi::load_structure_file(file.toLocalFile().toStdString());
        const edi::Structure* held = heldStructure(structure.name.value());
        return held != nullptr && edi::same_structure_content(*held, structure);
    } catch (const std::exception&) {
        return false;
    }
}

QStringList ProjectViewModel::loadStructures(const QList<QUrl>& files) {
    const QPointer<ProjectViewModel> self(this);
    QStringList refused;
    for (const QUrl& file : files) {
        holdRefusals();
        const bool loaded = loadStructure(file);
        if (!self || retired_) return refused;
        QString reason = releaseRefusals(loaded);
        if (!self || retired_) return refused;
        if (loaded) continue;
        // One the project holds already with the same content, as when a folder is loaded again after a file was repaired.
        if (holdsStructureOf(file)) {
            setLastError({});
            if (!self || retired_) return refused;
            continue;
        }
        // The file is a temporary download: its name says which one, its folder nothing.
        const QString name = QFileInfo(file.toLocalFile()).fileName();
        reason.replace(file.toLocalFile(), name);
        refused.append(reason.startsWith(name) ? reason : tr("%1: %2").arg(name, reason));
    }
    return refused;
}

bool ProjectViewModel::loadExperimentWithStructures(const QUrl& file, const QList<QUrl>& structures, const QString& label) {
    if (heldForShownFit()) return false;
    LoadAttempt attempt(this);  // a refusal while it lasts attaches only this load's failed file (takeRefusedFile)
    const PublicationScope publication(*this);
    const QPointer<ProjectViewModel> self(this);
    if (retired_) return false;
    const QString entry = label.isEmpty() ? QFileInfo(file.toLocalFile()).completeBaseName() : label;
    // The core names the file it refused; the entry stands in for a temporary download.
    const auto plain = [&](const QString& message, const QString& path) {
        const QString prefix = path + QStringLiteral(": ");
        return message.startsWith(prefix) ? message.mid(prefix.size()) : message;
    };
    const auto refuse = [&](const QString& message) {
        setLastError(message);
        if (self && !retired_) announceRefused(message);
        return false;
    };
    for (const QUrl& url : structures)
        if (!url.isLocalFile()) return refuse(QStringLiteral("not a local file: %1").arg(url.toString()));
    if (!file.isLocalFile()) return refuse(QStringLiteral("not a local file: %1").arg(file.toString()));
    if (const QString refusal = editReadinessRefusal(false); !refusal.isEmpty()) return refuse(refusal);
    edi::Project& project = *project_;
    const auto show = [this](const std::string& note) { emit message(QString::fromStdString(note)); };
    // The structures the project lacks, by name: one it holds already is reused, never added twice.
    std::vector<edi::Structure> missing;
    QStringList different;  // held with other content than the entry's: the project's stay in use, and the user is told
    for (const QUrl& url : structures) {
        edi::Structure structure;
        try {
            structure = readStructure(url.toLocalFile().toStdString(), show);
        } catch (const std::exception& refusal) {
            attempt.reading(url.toLocalFile());
            return refuse(tr("%1 needs the structure %2, which could not be loaded: %3")
                              .arg(entry, QFileInfo(url.toLocalFile()).completeBaseName(), plain(QString::fromUtf8(refusal.what()), url.toLocalFile())));
        }
        const std::string key = edi::KeyTraits<edi::Structure>::canonical(structure.name.value());
        // The first of a name is used, the project's own before the entry's.
        const auto named = std::ranges::find(missing, key, [](const edi::Structure& item) {
            return edi::KeyTraits<edi::Structure>::canonical(item.name.value());
        });
        const edi::Structure* own = heldStructure(structure.name.value());
        const edi::Structure* held = own == nullptr && named != missing.end() ? &*named : own;
        if (held != nullptr && !edi::same_structure_content(*held, structure))
            different.append(QString::fromStdString(held->name.value()));
        if (!held) missing.push_back(std::move(structure));
    }
    const edi::StructuresUndo structures_before = edi::capture_structures(project);
    const StepRecorder step(*this, edi::Footprint::loaded());
    const std::size_t structuresBefore = project.structures.size(), experimentsBefore = project.experiments.size();
    QString error;
    try {
        for (edi::Structure& structure : missing) {
            const EditOutcome added = applyEdit(edi::Edit::add_structure(project, structure), true);
            if (!self || retired_) return false;
            if (!added.applied) { error = added.message; break; }
        }
        if (error.isEmpty()) {
            const std::vector<std::string> paths{file.toLocalFile().toStdString()};
            attempt.reading(file.toLocalFile());
            std::vector<edi::ExperimentDataset> members;
            auto loaded = readExperiments(project, paths, show, &members);
            attempt.read();
            noteExperimentFilePlaces(loaded, paths);  // before the edit records its step
            error = apply(edi::Edit::add_experiments(project, std::move(loaded), std::move(members)), true);
        }
    } catch (const std::exception& refusal) {
        error = QString::fromUtf8(refusal.what());
    }
    if (!self || retired_) return false;
    if (!error.isEmpty()) {
        // The structures added before the refusal go again: nothing of the entry stays.
        if (project.structures.size() > structuresBefore)
            applyEdit(edi::Edit::restore_structures(project, structures_before), true, true);
        if (!self || retired_) return false;
        const QString elsewhere = wrong_place(file.toLocalFile(), LoadPlace::Experiments, FileAt::Disk, readKind(file.toLocalFile())).text;
        return refuse(elsewhere.isEmpty() ? tr("%1 could not be loaded: %2").arg(entry, plain(error, file.toLocalFile())) : elsewhere);
    }
    syncUndo();
    if (!self || retired_) return true;
    if (project.structures.size() > structuresBefore) setCurrentStructureIndex(static_cast<int>(structure_models_.size()) - 1);
    setCurrentExperimentIndex(static_cast<int>(experimentsBefore));
    if (experimentsBefore < project.experiments.size()) {
        const QString experiment = QString::fromStdString(project.experiments[experimentsBefore]->name.value());
        for (const QString& name : std::as_const(different)) {
            emit message(tr("%1 uses the project's own structure %2. The structure %2 listed with the experiment is different "
                            "and was not loaded.").arg(experiment, name));
            if (!self || retired_) return true;
        }
    }
    qCInfo(lcApp, "experiment loaded from the web with %d structure(s)", static_cast<int>(project.structures.size() - structuresBefore));
    return true;
}

int ProjectViewModel::readDownloads(const QString& kind, const QList<QUrl>& files, const QList<QUrl>& structures) {
    forgetReadDownloads();
    const int request = read_downloads_request_;
    if (retired_) return 0;
    std::vector<std::string> paths, linked;
    for (const QUrl& file : files) {
        if (!file.isLocalFile()) return 0;  // refused by the loader
        paths.push_back(file.toLocalFile().toStdString());
    }
    for (const QUrl& file : structures) {
        if (!file.isLocalFile()) return 0;
        linked.push_back(file.toLocalFile().toStdString());
    }
    const bool experiments = kind == QLatin1String("experiment");
    // Experiments are checked against the project: a copy taken here, which the worker reads while the project goes on.
    auto snapshot = experiments ? std::make_shared<edi::Project>(*project_) : nullptr;
    const auto wanted = read_wanted_ = std::make_shared<std::atomic<bool>>(true);
    const QPointer<ProjectViewModel> self(this);
    run_in_background([self, request, experiments, paths = std::move(paths), linked = std::move(linked), snapshot, wanted] {
        auto read = std::make_shared<ReadDownloads>();
        // A refusal is kept with the file it names, so the loader gives it without reading the file again.
        const auto structure = [&read](const std::string& path) -> const edi::Structure* {
            ReadStructure& entry = read->structures[path];
            try {
                entry.structure = edi::load_structure_file(path, [&entry](const std::string& note) { entry.notes.push_back(note); });
            } catch (const std::exception& refusal) {
                entry.refusal = refusal.what();
                entry.failed_file = edi::take_failed_file();
                return nullptr;
            }
            return &*entry.structure;
        };
        // Cancel ends the reading before the next file.
        if (!experiments) {
            for (const std::string& path : paths) {
                if (!wanted->load()) return;
                structure(path);
            }
        } else {
            for (const std::string& path : linked) {
                if (!wanted->load()) return;
                const edi::Structure* found = structure(path);
                if (found == nullptr) continue;
                // As loadExperimentWithStructures adds it: only under a name the project does not hold yet.
                const std::string key = edi::KeyTraits<edi::Structure>::canonical(found->name.value());
                const bool held = std::any_of(snapshot->structures.begin(), snapshot->structures.end(), [&key](const auto& own) {
                    return edi::KeyTraits<edi::Structure>::canonical(own->name.value()) == key;
                });
                try {
                    if (!held) edi::add_loaded_structure(*snapshot, *found);
                } catch (const std::exception&) {  // NOLINT(bugprone-empty-catch): the loader's own add refuses it and says why
                }
            }
            ReadExperiments batch;
            try {
                batch.experiments = edi::load_experiment_edi_files(
                    *snapshot, paths, [&batch](const std::string& note) { batch.notes.push_back(note); }, &batch.members,
                    [&wanted] { return wanted->load(); });
            } catch (const std::exception& refusal) {
                batch.refused = true;
                batch.refusal = refusal.what();
                batch.failed_file = edi::take_failed_file();
            }
            if (!wanted->load()) return;
            read->experiments.emplace(paths, std::move(batch));
        }
        // What each .edi file holds, read here once, for a refusal's wording.
        for (const std::vector<std::string>* list : {&paths, &linked})
            for (const std::string& path : *list) {
                if (!wanted->load()) return;
                const QString file = QString::fromStdString(path);
                if (QFileInfo(file).suffix().compare(QLatin1String("edi"), Qt::CaseInsensitive) == 0)
                    read->kinds.emplace(path, edi_file_kind(file));
            }
        if (!wanted->load()) return;
        QMetaObject::invokeMethod(QCoreApplication::instance(), [self, request, read] {
            if (!self || self->retired_ || request != self->read_downloads_request_) return;
            self->read_downloads_ = std::move(*read);
            emit self->downloadsRead(request);
        }, Qt::QueuedConnection);
    });
    return request;
}

void ProjectViewModel::forgetReadDownloads() {
    *read_wanted_ = false;
    ++read_downloads_request_;
    read_downloads_ = {};
}

std::optional<edi::EdiTextKind> ProjectViewModel::readKind(const QString& file) const {
    const auto found = read_downloads_.kinds.find(file.toStdString());
    if (found == read_downloads_.kinds.end()) return std::nullopt;
    return found->second;
}

edi::Structure ProjectViewModel::readStructure(const std::string& path, const edi::WarningSink& show) {
    if (const auto found = read_downloads_.structures.find(path); found != read_downloads_.structures.end()) {
        // Kept until the delivery forgets it: holdsStructureOf compares it after a refused add.
        ReadStructure& read = found->second;
        for (const std::string& note : std::exchange(read.notes, {})) show(note);
        if (!read.structure) {
            edi::detail::failed_file() = read.failed_file;
            throw edi::IoError(read.refusal);
        }
        return *read.structure;
    }
    return edi::load_structure_file(path, show);
}

std::vector<edi::BraggPdExperiment> ProjectViewModel::readExperiments(const edi::Project& project, const std::vector<std::string>& paths,
                                                                      const edi::WarningSink& show, std::vector<edi::ExperimentDataset>* members) {
    if (const auto found = read_downloads_.experiments.find(paths); found != read_downloads_.experiments.end()) {
        ReadExperiments read = std::move(found->second);
        read_downloads_.experiments.erase(found);
        for (const std::string& note : read.notes) show(note);
        if (read.refused) {
            edi::detail::failed_file() = read.failed_file;
            throw edi::IoError(read.refusal);
        }
        if (members != nullptr) members->insert(members->end(), read.members.begin(), read.members.end());
        // The names and links were checked against the copy; adding them checks them against the project again.
        return std::move(read.experiments);
    }
    return edi::load_experiment_edi_files(project, paths, show, members);
}

// Checked on a copy: the calculation marks the live model's dependents itself, inside its own change.
namespace {
QString relationProblem(const edi::Project& project) {
    return QString::fromStdString(edi::relation_problem(project));  // the one check of the whole graph
}
} // namespace

void ProjectViewModel::noteOpenedRelations() {
    broken_relations_ = relationProblem(*project_);
}

void ProjectViewModel::announceBrokenRelations() {
    const QString problem = relationProblem(*project_);
    if (problem == broken_relations_) return;
    broken_relations_ = problem;
    if (!problem.isEmpty())
        announceRefused(tr("The aliases and constraints no longer hold, so the calculation waits until they are fixed "
                           "or the edit is undone: %1").arg(problem));
}

// Every refusal is announced here, with the file it attaches fixed as it starts (RefusalAnnouncement).
void ProjectViewModel::announceRefused(const QString& message) {
    if (loading_new_ > 0) return announceRefusal(message);
    if (!notYetShown(message).isEmpty()) announceRefusal(message);
}

void ProjectViewModel::announceRefusal(const QString& message) {
    if (second_phase_ && second_load_ == stored_load_ && second_load_ != 0) {
        emit storedLoadRefused(second_load_, message);
        return;
    }
    // The last step of a load from a window, while nothing of it is in the project yet.
    if (publishing_load_ != 0 && publishing_load_ == stored_load_) {
        const auto found = settling_loads_.find(publishing_load_);
        if (found != settling_loads_.end() && !found->second.applied) {
            emit storedLoadRefused(publishing_load_, message);
            return;
        }
    }
    if (held_refusals_) {
        if (!held_refusals_->contains(message)) held_refusals_->append(message);
        return;
    }
    if (loading_new_ > 0 && new_) {  // the dialog says it, under the file it is about
        refuseNewData(message);
        return;
    }
    if (takenByAssistant(message)) {
        emit assistantRefused(message);
        return;
    }
    const RefusalAnnouncement announcement(this);
    emit refused(message);
}

QString ProjectViewModel::releaseRefusals(bool started) {
    const QStringList held = std::exchange(held_refusals_, std::nullopt).value_or(QStringList());
    if (!started) return held.join(u'\n');
    const QPointer<ProjectViewModel> self(this);
    for (const QString& message : held)
        if (self && !retired_) announceRefused(message);
    return {};
}

void ProjectViewModel::announceLoadRefused(int id, const QString& message) {
    if (id != 0 && id == stored_load_) emit storedLoadRefused(id, message);
    else announceRefused(message);
}

QString ProjectViewModel::takeRefusedFile(const QString& message) {
    // Asked while a refusal is announced: the file the load making it failed on, the core's record of its innermost
    // read (a data file an experiment names) or else the file it was reading. A refusal no load of this model makes
    // (a fit, a selector, a background listing) attaches none, even while a load's refusal is being announced; never
    // guessed from the refusal's wording.
    Q_UNUSED(message);
    const QString file = RefusalAnnouncement::file(this);
    WebFiles::keepReported(file);
    return file;
}

qint64 ProjectViewModel::filesBytes(const QList<QUrl>& files) const {
    qint64 total = 0;
    for (const QUrl& file : files) total += QFileInfo(file.toLocalFile()).size();
    return total;
}

namespace {
// A folder as a project at `projectPath` declares it: relative when the project has a folder and the path stays on
// its drive, absolute otherwise (ADR-0069).
QString declared_folder(const std::string& projectPath, const QString& folder) {
    QString absolute = QDir::cleanPath(QFileInfo(folder).absoluteFilePath());
    if (projectPath.empty()) return absolute;
    const QString relative = QDir(QString::fromStdString(projectPath)).relativeFilePath(absolute);
    return QFileInfo(relative).isAbsolute() || relative.isEmpty() ? absolute : relative;
}
}  // namespace

namespace {
// What a save above this writes is asked about first (the owner, 2026-11-04).
constexpr qint64 kLargeSaveBytes = 100LL * 1024 * 1024;
constexpr int kFilesCopiedByDefault = 20;
// Whether data of this many files and bytes is copied by default (ADR-0069); a size not known (negative) is not small.
bool copied_by_default(qint64 files, qint64 bytes) {
    return files <= kFilesCopiedByDefault && bytes >= 0 && bytes <= 50LL * 1024 * 1024;
}
}  // namespace

bool ProjectViewModel::filesMustCopy(const QList<QUrl>& files) const {
    return std::ranges::any_of(files, [](const QUrl& file) { return WebFiles::holds(file.toLocalFile()); });
}

bool ProjectViewModel::copiesByDefault(const QList<QUrl>& files) const {
    return filesMustCopy(files) || copied_by_default(files.size(), filesBytes(files));
}

namespace {
// Whether `file` (absolute) lies outside the project folder `projectPath`, as the file system reaches both.
bool outside_project(const std::string& projectPath, const QString& file) {
    if (projectPath.empty()) return true;
    const auto physical = [](const QString& path) {
        const QString resolved = QFileInfo(path).canonicalFilePath();
        return resolved.isEmpty() ? QDir::cleanPath(path) : resolved;
    };
    return QDir(physical(QString::fromStdString(projectPath))).relativeFilePath(physical(file)).startsWith(
        QStringLiteral(".."));
}
}  // namespace

ProjectViewModel::LinkedInventory ProjectViewModel::linkedInventory(bool sizes) const {
    // Every input the project links instead of holding (edi ADR-0069): a scan's folder outside the project, and
    // experiments reading their own file or a collection's. One inventory for the plan and the default rule.
    LinkedInventory inventory;
    QSet<QString> counted;  // a file several experiments or the scan read is counted once
    const edi::Project& project = scan_template_ ? *scan_template_ : *project_;
    // An HDF5 series counted as the scan's is not counted again as its experiment's: the scan may read the checked copy
    // of an archive or a download, and the experiment name the original file or web address.
    const edi::BraggPdExperiment* series = edi::hdf5_series_experiment(project);
    bool scan_counted = false;
    const std::string& base = project.scan_data_root.empty() ? project.path : project.scan_data_root;
    // The scan as the project declares it, listed or not: a folder that is missing is still a linked dependency.
    if (project.sequential_fit.declared()) {
        const QString declared = QString::fromStdString(project.sequential_fit.data_dir);
        const QString folder = scan_ && scan_session_ != nullptr
                                   ? QString::fromStdString(scan_session_->datasets().directory)
                                   : (QFileInfo(declared).isAbsolute() || base.empty()
                                          ? declared
                                          : QDir(QString::fromStdString(base)).filePath(declared));
        if (outside_project(base, folder)) {
            inventory.linked = true;
            inventory.missing = !QFileInfo::exists(folder);  // an HDF5 series is a file
            if (scan_ && scan_session_ != nullptr) {
                for (const std::string& file : edi::scan_source_files(scan_session_->datasets()))
                    counted.insert(QDir::cleanPath(QString::fromStdString(file)));
                inventory.files = static_cast<int>(counted.size());
                if (sizes || inventory.files <= kFilesCopiedByDefault)
                    for (const QString& path : std::as_const(counted)) inventory.bytes += QFileInfo(path).size();
                else
                    inventory.bytes = -1;
                inventory.scanBytes = inventory.bytes;
                inventory.scanFiles = inventory.files;
                scan_counted = true;
            }
        }
    }
    // A declared link counts whether or not its data is here now (not downloaded, or not found): the decision is about
    // the link, and including data that is not here is refused at the save.
    for (const auto& experiment : project.experiments) {
        QString file;
        if (scan_counted && experiment.get() == series) continue;
        if (!experiment->data_url.empty()) {
            // A web address: the size its link records, as the data cache keeps the file under its digest.
            inventory.linked = true;
            if (inventory.bytes >= 0) inventory.bytes += experiment->data_bytes ? static_cast<qint64>(*experiment->data_bytes) : 0;
            ++inventory.files;
            inventory.missing = inventory.missing || !edi::holds_measured_data(*experiment);
            continue;
        }
        if (!experiment->collection_id.empty()) {
            file = collection_cache_file(*experiment);  // collection data: the copy the app keeps
        } else if (!experiment->data_path.empty()) {
            file = QString::fromStdString(edi::linked_data_file(base, experiment->data_path));
            if (!outside_project(base, file)) continue;
        } else {
            continue;
        }
        inventory.linked = true;
        inventory.missing = inventory.missing || !edi::holds_measured_data(*experiment);
        if (counted.contains(QDir::cleanPath(file))) continue;
        counted.insert(QDir::cleanPath(file));
        if (inventory.bytes >= 0) inventory.bytes += QFileInfo(file).size();
        ++inventory.files;
    }
    return inventory;
}

namespace {
// A file's SHA-256, read in full; empty when it cannot be read.
QString file_sha256(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return {};
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!hash.addData(&file)) return {};
    return QString::fromLatin1(hash.result().toHex());
}

// Whether `place` in `folder` is the file listed there as `relative`: the same name, or another spelling of its accented
// letters with which the file system reaches that same file. macOS often stores such a letter as two characters, while Qt
// lists it as one. A disk that keeps the two spellings as two files answers no.
bool listed_as(const QString& folder, const QString& relative, const QString& place) {
    if (relative == place) return true;
    if (relative.normalized(QString::NormalizationForm_C) != place.normalized(QString::NormalizationForm_C)) return false;
    std::error_code error;
    const bool same = std::filesystem::equivalent(QFileInfo(QDir(folder).filePath(relative)).filesystemFilePath(),
                                                  QDir(folder).filePath(place).toStdString(), error);
    return same && !error;
}

// Every entry a save carries from `root`: each regular file and each link, a link to a folder included, without
// entering a linked folder (the writer carries the link, never what it reaches). A scan holds tens of thousands of files
// and a save walks them several times, so a visitor asks the file it is handed, which looks it up once.
void walk_carried(const QString& root, const std::function<void(const QFileInfo&, const QString&)>& visit) {
    const QDir base(root);
    QDirIterator walk(root, QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot,
                      QDirIterator::Subdirectories);
    while (walk.hasNext()) {
        const QFileInfo info = walk.nextFileInfo();
        if (info.isSymLink() || info.isFile()) visit(info, base.relativeFilePath(info.filePath()));
    }
}

// Whether the system wrote this file by itself (edi::system_file); a `._name` only when the file `name` is beside it.
bool written_by_system(const QString& folder, const QString& relative) {
    const QFileInfo info(QDir(folder).filePath(relative));
    const QString name = info.fileName();
    if (!edi::system_file(name.toStdString()) || info.isSymLink()) return false;
    return !name.startsWith(QLatin1String("._")) || QFileInfo(info.dir().filePath(name.mid(2))).isFile();
}

// A link's own text, as stored (not what it resolves to).
QString link_text(const QString& link) {
    std::error_code error;
    std::filesystem::path text = std::filesystem::read_symlink(link.toStdString(), error);
    return error ? QString() : QString::fromStdString(text.string());
}

// The text a save writes for a link it carries from the project at `root` (as crysta's writer anchors them): an
// absolute link, and a relative one that stays inside the project, keep their text; a relative link leaving the
// project is written as the absolute place it reaches from where it was.
QString carried_link_text(const QString& link, const QString& root) {
    QString text = link_text(link);
    const std::filesystem::path declared(text.toStdString());
    if (text.isEmpty() || declared.is_absolute()) return text;
    std::error_code error;
    const std::filesystem::path base = std::filesystem::canonical(root.toStdString(), error);
    if (error) return text;
    const std::filesystem::path parent =
        std::filesystem::canonical(std::filesystem::path(link.toStdString()).parent_path(), error);
    if (error) return text;
    const std::filesystem::path reached = std::filesystem::weakly_canonical(parent / declared, error);
    if (error) return text;
    const std::filesystem::path inside = reached.lexically_relative(base);
    const bool within = !inside.empty() && *inside.begin() != "..";
    return within ? text : QString::fromStdString(reached.string());
}

// The writer's carried project record, hashed for comparison between planning and publishing.
QString carried_text_sha256(const std::string& text) {
    const auto kept = QByteArray::fromStdString(edi::carried_project_record(text));
    return QString::fromLatin1(QCryptographicHash::hash(kept, QCryptographicHash::Sha256).toHex());
}

// The rest of `from` written to `to`; its SHA-256 in `sha256` when asked for.
bool copy_bytes(QFile& from, QFile& to, QString* sha256 = nullptr) {
    QCryptographicHash hash(QCryptographicHash::Sha256);
    while (!from.atEnd()) {
        const QByteArray block = from.read(1 << 20);
        if (from.error() != QFileDevice::NoError || to.write(block) != block.size()) return false;
        if (sha256 != nullptr) hash.addData(block);
    }
    if (!to.flush()) return false;
    if (sha256 != nullptr) *sha256 = QString::fromLatin1(hash.result().toHex());
    return true;
}

// The same for a record file; empty when it cannot be read.
QString carried_record_sha256(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return {};
    const QByteArray bytes = file.readAll();
    if (file.error() != QFileDevice::NoError) return {};
    return carried_text_sha256(bytes.toStdString());
}

// Whether `staged` is the project's own file `frame` under a second name, and no third one is anywhere.
bool held_by_these_two(const QString& frame, const QString& staged) {
#ifdef _WIN32
    Q_UNUSED(frame)
    Q_UNUSED(staged)
    return false;  // a program that holds the frame open would keep the removed name there
#else
    std::error_code error;
    const bool same = std::filesystem::equivalent(frame.toStdString(), staged.toStdString(), error) && !error;
    return same && std::filesystem::hard_link_count(staged.toStdString(), error) == 2 && !error;
#endif
}
}  // namespace

QString ProjectViewModel::seriesFileChanged(const QString& receipt, bool copiedOnly) const {
    const QJsonObject linked = QJsonDocument::fromJson(receipt.toUtf8()).object().value(QStringLiteral("linked")).toObject();
    for (auto entry = linked.begin(); entry != linked.end(); ++entry) {
        const QJsonObject planned = entry.value().toObject();
        if (!planned.contains(QStringLiteral("modified"))) continue;
        if (copiedOnly && !planned.value(QStringLiteral("carried")).toBool()) continue;
        const QJsonObject now = file_state(entry.key());
        // A file the project carries is linked into the save's stage, which moves its change time: its size and write
        // time are compared.
        const bool carried = planned.value(QStringLiteral("carried")).toBool();
        for (auto field = now.begin(); field != now.end(); ++field) {
            if (carried && field.key() == QLatin1String("changed")) continue;
            if (planned.value(field.key()) != field.value())
                return tr("%1 changed while the project was being saved: save again").arg(QFileInfo(entry.key()).fileName());
        }
    }
    return {};
}

QString ProjectViewModel::freezeCarriedFrames(const QJsonObject& frames, const QString& stage, bool replacesProject,
                                              QJsonObject* settled) const {
    const edi::Project& project = scan_template_ ? *scan_template_ : *project_;
    const QDir base(QString::fromStdString(project.scan_data_root.empty() ? project.path : project.scan_data_root));
    for (auto entry = frames.begin(); entry != frames.end(); ++entry) {
        const QJsonObject start = entry.value().toObject();
        const QString planned = start.value(QStringLiteral("sha256")).toString();
        if (planned.isEmpty()) continue;  // outside the project: checked as it is copied in
        const QString relative = base.relativeFilePath(entry.key());
        const QString staged = QDir(stage).filePath(relative);
        std::error_code error;
        const std::filesystem::file_status held = std::filesystem::status(staged.toStdString(), error);
        if (relative.startsWith(QLatin1String("..")) || !std::filesystem::exists(held)) continue;
        // The writer may have linked the frame into the stage, which then is the project's own file: the stage gets a
        // copy of its own, checked against the frame's SHA-256 as the save started, so a frame rewritten at any point
        // of the save is refused and one rewritten later is not published.
        QString changed = tr("%1 changed while the project was being saved: save again").arg(relative);
        // In the project's own place the old name goes with the old folder, so a copy would protect nothing (ADR-0069).
        if (replacesProject && held_by_these_two(entry.key(), staged)) {
            if (file_sha256(staged) != planned) return changed;
            continue;
        }
        QFile from(staged);
        QFile to(staged + QStringLiteral(".frozen"));
        if (!from.open(QIODevice::ReadOnly) || !to.open(QIODevice::WriteOnly | QIODevice::NewOnly))
            return tr("%1 could not be copied: nothing was written").arg(relative);
        QString copied;
        if (!copy_bytes(from, to, &copied)) {
            to.remove();
            return tr("%1 could not be copied: nothing was written").arg(relative);
        }
        to.close();
        std::filesystem::permissions(to.fileName().toStdString(), held.permissions(), error);
        // Closed before its copy takes its name: Windows replaces no file that is still open.
        from.close();
        if (copied != planned) {
            to.remove();
            return changed;
        }
        std::filesystem::rename(to.fileName().toStdString(), staged.toStdString(), error);
        if (error) {
            to.remove();
            return tr("%1 could not be copied: nothing was written").arg(relative);
        }
        // The stage no longer holds the project's own file: nothing of this save moves its change time from here on.
        if (settled == nullptr) continue;
        QJsonObject now = frame_state(QFileInfo(entry.key()));
        // Gone, or not the file noted: the last look judges it by its state at the start.
        if (now.value(QStringLiteral("size")).isNull() || frame_change(start, now) != FrameChange::None) continue;
        now.insert(QStringLiteral("settled"), true);
        now.insert(QStringLiteral("sha256"), planned);
        settled->insert(entry.key(), now);
    }
    return {};
}

void ProjectViewModel::noteLinkedFrames(QJsonObject& frames) const {
    const edi::Project& project = scan_template_ ? *scan_template_ : *project_;
    if (scan_session_ == nullptr || !project.sequential_fit.declared()) return;
    // An HDF5 series is in the save's receipt by its state. A scan linked online has its saved file list, and frames
    // still to download.
    if (edi::hdf5_series_experiment(project) != nullptr ||
        std::any_of(project.experiments.begin(), project.experiments.end(),
                    [](const auto& each) { return each->data_file_count && *each->data_file_count > 1; }))
        return;
    const std::string& base = project.scan_data_root.empty() ? project.path : project.scan_data_root;
    if (!outside_project(base, QDir::cleanPath(QString::fromStdString(scan_session_->datasets().directory)))) return;
    for (const std::string& file : edi::scan_source_files(scan_session_->datasets())) {
        const QString each = QDir::cleanPath(QString::fromStdString(file));
        frames.insert(each, file_state(each));
    }
}

bool ProjectViewModel::showSaveCopy(qint64 done, qint64 total) {
#if !EDI_WORKER_OWNER_THREAD
    if (!save_copy_) {
        save_copy_.emplace();
        save_copy_->started.start();
        save_copy_->shown.start();
        // The window closed for good: nobody waits for the save.
        save_copy_->closed = connect(qGuiApp, &QGuiApplication::lastWindowClosed, this, &ProjectViewModel::cancelDataLoad);
    }
    // Often enough for the window to follow, and seldom enough to cost the copy nothing.
    if (save_copy_->shown.elapsed() < 50) return !save_copy_->stopped;
    save_copy_->shown.restart();
    if (save_copy_->started.elapsed() >= load_timer_.interval()) {  // named once it takes as long as a load shown
        load_text_ = tr("Copying %1 of %2 files").arg(done).arg(total);
        emit readingDataChanged();
    }
    // The save holds the project, so nothing handled here can change it (ADR-0069).
    QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    return save_copy_ && !save_copy_->stopped;
#else
    Q_UNUSED(done)
    Q_UNUSED(total)
    return true;
#endif
}

void ProjectViewModel::endSaveCopy() {
    if (!save_copy_) return;
    disconnect(save_copy_->closed);
    save_copy_.reset();
    endLoadWork();
}

QString ProjectViewModel::savedFileHash(const QString& file, const QString& was) const {
    if (QFileInfo(file).size() <= (1 << 20)) return file_sha256(file);
    QJsonObject state = file_state(file);
    state.remove(QStringLiteral("physical"));  // a folder's move changes none of its files
    const QJsonValue changed = state.value(QStringLiteral("changed"));
    const auto known = large_hashes_.constFind(was.isEmpty() ? file : was);
    if (!changed.isUndefined() && !changed.isNull() && known != large_hashes_.cend() && known->first == state)
        return known->second;
    const QString hash = file_sha256(file);
    large_hashes_.insert(file, {state, hash});
    return hash;
}

QString ProjectViewModel::linkedInputsKey(bool wholeTree, QJsonObject* frames) const {
    // Every input the save reads from disk, as a receipt (JSON, so any path is spelled exactly): a linked file by its
    // absolute place with its physical place, size and SHA-256; with `wholeTree`, every carried file by its place in the
    // project with its size and SHA-256, or, for a link, what it points at. A scan's files are not read: its folder is
    // named with its number of files, and the one HDF5 file of a series with its size and the time it last changed. A
    // file that cannot be read has no hash, and a save that needs it refuses.
    QJsonObject linked;
    QJsonObject tree;
    if (frames != nullptr) large_hashes_.clear();  // a save starts
    const auto describe = [this](const QString& file) {
        const QFileInfo info(file);
        const QString hash = savedFileHash(file);
        return QJsonObject{{QStringLiteral("physical"), info.canonicalFilePath()},
                           {QStringLiteral("size"), static_cast<double>(info.size())},
                           {QStringLiteral("sha256"), hash.isEmpty() ? QJsonValue() : QJsonValue(hash)}};
    };
    const edi::Project& project = scan_template_ ? *scan_template_ : *project_;
    const std::string& base = project.scan_data_root.empty() ? project.path : project.scan_data_root;
    // A scan is referenced by its folder and file pattern (edi ADR-0026): the receipt names the folder and how many
    // files it lists, and reads none of them, so a save costs the same for ten files or a million.
    if (scan_session_ != nullptr && project.sequential_fit.declared()) {
        const QString folder = QDir::cleanPath(QString::fromStdString(scan_session_->datasets().directory));
        linked.insert(folder, QJsonObject{{QStringLiteral("scan_folder"), QFileInfo(folder).canonicalFilePath()},
                                          {QStringLiteral("pattern"), QString::fromStdString(project.sequential_fit.file_pattern)},
                                          {QStringLiteral("files"), static_cast<double>(scan_session_->datasets().files.size())}});
    }
    QSet<QString> scanFiles;
    for (const auto& experiment : project.experiments) {
        QString path;
        if (!experiment->collection_id.empty()) path = collection_cache_file(*experiment);
        else if (!experiment->data_path.empty()) path = QString::fromStdString(edi::linked_data_file(base, experiment->data_path));
        if (path.isEmpty()) continue;
        path = QDir::cleanPath(path);
        // A scan whose datasets are all in one HDF5 file is the same: the file can be gigabytes, so it is named with its
        // size and the time it last changed.
        if (project.sequential_fit.declared() && !experiment->data_member.empty()) {
            scanFiles.insert(path);
            QJsonObject entry = file_state(path);
            entry.insert(QStringLiteral("carried"), !outside_project(base, path));
            linked.insert(path, entry);
            continue;
        }
        linked.insert(path, describe(path));
    }
    // A scan's folder or file inside the project is carried as a plain copy: named in the key with its size only.
    const QString scanFolder = scan_session_ != nullptr && project.sequential_fit.declared()
                                   ? QDir::cleanPath(QString::fromStdString(scan_session_->datasets().directory))
                                   : QString();
    if (wholeTree && !base.empty()) {
        const QString root = QString::fromStdString(base);
        walk_carried(root, [&](const QFileInfo& info, const QString& relative) {
            const QString file = info.filePath();
            const QString clean = QDir::cleanPath(file);
            if ((scanFiles.contains(clean) || (!scanFolder.isEmpty() && clean.startsWith(scanFolder + QLatin1Char('/')))) &&
                !info.isSymLink()) {
                tree.insert(relative, QJsonObject{{QStringLiteral("scan_file"), true},
                                                  {QStringLiteral("size"), static_cast<double>(info.size())}});
                // Its state for the last look (changedSincePlanned) and its SHA-256 as the save starts, which the
                // stage's own copy of it must have (freezeCarriedFrames). Kept out of the key, which is compared again
                // while the save runs.
                if (frames != nullptr) {
                    QJsonObject state = frame_state(info);
                    state.insert(QStringLiteral("sha256"), file_sha256(clean));
                    frames->insert(clean, state);
                }
                return;
            }
            // The project record is written again as a document of its own with the save's fields merged, even when
            // it is a link: what it carries is the rest of its content, read through the link.
            if (relative == QLatin1String("project.edi")) {
                // A linked record also keeps the bytes it reaches, which a writer that stores links checks.
                QJsonObject entry = describe(file);
                if (info.isSymLink()) {
                    const QFileInfo reached(info.canonicalFilePath());
                    entry = QJsonObject{{QStringLiteral("record_link"), true},
                                        {QStringLiteral("target"),
                                         reached.isFile() ? QJsonValue(describe(reached.filePath())) : QJsonValue()}};
                }
                const QString kept = carried_record_sha256(file);
                entry.insert(QStringLiteral("carried"), kept.isEmpty() ? QJsonValue() : QJsonValue(kept));
                tree.insert(relative, entry);
                return;
            }
            if (info.isSymLink()) {
                // A link by the text the save will write for it, and the bytes it reaches when it reaches a file; a
                // link to a folder by its text only.
                const QFileInfo reached(info.canonicalFilePath());
                tree.insert(relative, QJsonObject{{QStringLiteral("link"), carried_link_text(file, root)},
                                                  {QStringLiteral("target"), reached.isFile()
                                                                                 ? QJsonValue(describe(reached.filePath()))
                                                                                 : QJsonValue()}});
                return;
            }
            tree.insert(relative, describe(file));
        });
    }
    return QString::fromUtf8(QJsonDocument(QJsonObject{{QStringLiteral("linked"), linked}, {QStringLiteral("tree"), tree}})
                                 .toJson(QJsonDocument::Compact));
}

QString ProjectViewModel::carriedBytesDiffer(const QString& receipt, const QString& stagedFolder,
                                             const QStringList& written, bool copiedTree) const {
    // The copied tree against the receipt, as a complete set: every planned file present with its bytes (a link with
    // the text the writer writes for it and the bytes it reaches), and nothing else. Only what the writer regenerates
    // is exempt: its own boundary (edi::save_regenerates), the generated texts and report settings, the project
    // record's own fields (the rest of it is carried and checked), and what this save wrote itself (`written`,
    // folders relative to the copy).
    QJsonParseError error;
    const QJsonDocument parsed = QJsonDocument::fromJson(receipt.toUtf8(), &error);
    if (error.error != QJsonParseError::NoError || !parsed.isObject())
        return tr("The save's record of its inputs could not be read: nothing was written");
    // A copy made while its HDF5 file changed can have the planned size, so the file itself must be as it was planned.
    if (const QString changed = seriesFileChanged(receipt, true); !changed.isEmpty()) return changed;
    const QJsonObject tree = parsed.object().value(QStringLiteral("tree")).toObject();
    QSet<QString> generated;
    try {
        for (const auto& [name, text] : savedFiles()) generated.insert(QString::fromStdString(name));
    } catch (const std::exception&) {
    }
    const QString record = QStringLiteral("project.edi");
    generated.remove(record);
    const auto regenerated = [&generated, &written, copiedTree](const QString& relative) {
        if (!copiedTree && (generated.contains(relative) || edi::save_regenerates(relative.toStdString()) ||
                            relative == QLatin1String("reports/report.edi")))
            return true;
        return std::any_of(written.begin(), written.end(), [&relative](const QString& prefix) {
            return relative == prefix || relative.startsWith(prefix + QLatin1Char('/'));
        });
    };
    const QDir root(stagedFolder);
    QMap<QString, QFileInfo> copies;
    walk_carried(root.path(), [&copies](const QFileInfo& copied, const QString& relative) { copies.insert(relative, copied); });
    const QString changedText = tr("%1 changed while the project was being saved: save again");
    for (auto entry = tree.begin(); entry != tree.end(); ++entry) {
        const QString& relative = entry.key();
        if (regenerated(relative)) continue;
        const QJsonObject planned = entry.value().toObject();
        const QString copied = root.filePath(relative);
        // Not listed under this name, it is asked for by it: macOS can list an accented letter spelled otherwise.
        const auto listed = copies.constFind(relative);
        const QFileInfo info = listed != copies.cend() ? *listed : QFileInfo(copied);
        if (!planned.contains(QStringLiteral("link")) && written_by_system(stagedFolder, relative)) continue;
        if (!info.exists() && !info.isSymLink())
            return tr("%1 is missing from what the save copied: save again").arg(relative);
        if (relative == record && !copiedTree) {
            // Written as a document of its own, a link replaced: its carried content is what is checked.
            const QString kept = planned.value(QStringLiteral("carried")).toString();
            if (kept.isEmpty())
                return tr("%1 could not be read when the save was planned: nothing was written").arg(relative);
            if (info.isSymLink() || carried_record_sha256(copied) != kept) return changedText.arg(relative);
            continue;
        }
        if (relative == record && planned.value(QStringLiteral("record_link")).toBool()) {
            // A plain copy keeps the record's link: what it reaches is what is checked.
            const QString kept = planned.value(QStringLiteral("carried")).toString();
            if (kept.isEmpty() || !info.isSymLink() || carried_record_sha256(copied) != kept)
                return changedText.arg(relative);
            continue;
        }
        if (planned.contains(QStringLiteral("link"))) {
            if (!info.isSymLink() || link_text(copied) != planned.value(QStringLiteral("link")).toString())
                return changedText.arg(relative);
            const QJsonValue target = planned.value(QStringLiteral("target"));
            if (target.isObject()) {
                const QString hash = target.toObject().value(QStringLiteral("sha256")).toString();
                if (hash.isEmpty())
                    return tr("%1 could not be read when the save was planned: nothing was written").arg(relative);
                const QFileInfo reached(info.canonicalFilePath());
                if (!reached.isFile() || file_sha256(reached.filePath()) != hash) return changedText.arg(relative);
            } else if (QFileInfo(info.canonicalFilePath()).isFile()) {
                return changedText.arg(relative);  // reaches a file now that it did not reach when planned
            }
            continue;
        }
        if (info.isSymLink()) return changedText.arg(relative);
        // A scan's file: copied as it is, checked by its size (edi ADR-0026: no file of a scan is read to save it).
        if (planned.value(QStringLiteral("scan_file")).toBool()) {
            if (info.size() != static_cast<qint64>(planned.value(QStringLiteral("size")).toDouble())) return changedText.arg(relative);
            continue;
        }
        const QString hash = planned.value(QStringLiteral("sha256")).toString();
        if (hash.isEmpty()) return tr("%1 could not be read when the save was planned: nothing was written").arg(relative);
        if (savedFileHash(copied) != hash) return changedText.arg(relative);
    }
    QString extra;
    for (auto copy = copies.cbegin(); copy != copies.cend() && extra.isEmpty(); ++copy) {
        const QString& relative = copy.key();
        if (tree.contains(relative) || regenerated(relative) || written_by_system(stagedFolder, relative) ||
            std::any_of(written.begin(), written.end(),
                        [&](const QString& place) { return listed_as(stagedFolder, relative, place); }))
            continue;
        // A project without a record gets one from the save, holding nothing but the save's own fields.
        if (relative == record && !copy->isSymLink() &&
            carried_record_sha256(copy->filePath()) == carried_text_sha256({}))
            continue;
        extra = relative;
    }
    if (!extra.isEmpty()) return tr("%1 was not in the project when the save was planned: save again").arg(extra);
    return {};
}

namespace {
// Whether the file at a frame's name still holds what the save noted, which its staged copy was checked against.
bool frame_kept(const QJsonObject& noted, const QFileInfo& frame) {
    const FrameChange change = frame_change(noted, frame_state(frame));
    return change == FrameChange::None ||
           (change == FrameChange::Touched && file_sha256(frame.filePath()) == noted.value(QStringLiteral("sha256")).toString());
}
}  // namespace

QString ProjectViewModel::changedSincePlanned(const QString& receipt, const QString& folder,
                                              const QJsonObject& frames) const {
    const edi::Project& project = scan_template_ ? *scan_template_ : *project_;
    const QDir own(QString::fromStdString(project.scan_data_root.empty() ? project.path : project.scan_data_root));
    const QJsonDocument parsed = QJsonDocument::fromJson(receipt.toUtf8());
    if (!parsed.isObject()) return tr("The save's record of its inputs could not be read: nothing was written");
    const QJsonObject tree = parsed.object().value(QStringLiteral("tree")).toObject();
    QString found;
    walk_carried(folder, [&](const QFileInfo& info, const QString& relative) {
        if (!found.isEmpty()) return;
        const auto entry = tree.constFind(relative);
        if (entry == tree.constEnd()) {
            // It goes with the old folder: the system writes it again.
            if (written_by_system(folder, relative)) return;
            found = tr("%1 was added to the project folder while the project was being saved: save again").arg(relative);
            return;
        }
        const QJsonObject planned = entry->toObject();
        const bool link = planned.contains(QStringLiteral("link")) || planned.contains(QStringLiteral("record_link"));
        // A frame is read again only where its change time alone moved: a file another program put at its name has another
        // state, its size the same or not.
        const QJsonObject noted = planned.contains(QStringLiteral("scan_file"))
                                      ? frames.value(QDir::cleanPath(own.filePath(relative))).toObject()
                                      : QJsonObject();
        // A link is compared by being one: its text is written anew for the folder it is in.
        const bool same = link || info.isSymLink() ? link == info.isSymLink()
                          : planned.contains(QStringLiteral("scan_file"))
                              ? (noted.isEmpty()
                                     ? info.size() == static_cast<qint64>(planned.value(QStringLiteral("size")).toDouble())
                                     : frame_kept(noted, info))
                              : savedFileHash(info.filePath(), own.filePath(relative)) == planned.value(QStringLiteral("sha256")).toString();
        if (!same && (link || !written_by_system(folder, relative)))
            found = tr("%1 changed while the project was being saved: save again").arg(relative);
    });
    return found;
}

QString ProjectViewModel::copyFolderAs(const QString& source, const QString& stage) const {
    // A plain copy of the folder whose links read as the receipt describes them: as the save's writer carries them,
    // a relative link leaving the folder as the absolute place it reaches from where it was.
    std::error_code error;
    std::filesystem::copy(source.toStdString(), stage.toStdString(),
                          std::filesystem::copy_options::recursive | std::filesystem::copy_options::copy_symlinks, error);
    if (error) return tr("%1 could not be copied: %2").arg(source, QString::fromStdString(error.message()));
    QString failed;
    walk_carried(source, [&](const QFileInfo& info, const QString& relative) {
        if (!failed.isEmpty() || !info.isSymLink()) return;
        const QString path = info.filePath();
        const QString text = carried_link_text(path, source);
        const QString copied = QDir(stage).filePath(relative);
        if (link_text(copied) == text) return;
        std::error_code relink;
        std::filesystem::remove(copied.toStdString(), relink);
        if (!relink) std::filesystem::create_symlink(text.toStdString(), copied.toStdString(), relink);
        if (relink) failed = tr("%1 could not be copied: %2").arg(relative, QString::fromStdString(relink.message()));
    });
    return failed;
}

QString ProjectViewModel::freezeLinks(const QString& receipt, const QString& stagedFolder) const {
    QJsonParseError error;
    const QJsonDocument parsed = QJsonDocument::fromJson(receipt.toUtf8(), &error);
    if (error.error != QJsonParseError::NoError || !parsed.isObject())
        return tr("The save's record of its inputs could not be read: nothing was written");
    const QJsonObject tree = parsed.object().value(QStringLiteral("tree")).toObject();
    QStringList links;
    // Only what the stored copy holds: a link the stored-copy rule leaves out is neither stored nor refused.
    walk_carried(stagedFolder, [&links](const QFileInfo& info, const QString& relative) {
        if (info.isSymLink() && !edi::stored_member_excluded(relative.toStdString())) links << relative;
    });
    const QDir root(stagedFolder);
    for (const QString& relative : links) {
        const QString path = root.filePath(relative);
        const QFileInfo reached(QFileInfo(path).canonicalFilePath());
        if (reached.isDir())
            return tr("%1 is a link to a folder, which a .zip or a browser place cannot hold: nothing was written")
                .arg(relative);
        if (!reached.isFile())
            return tr("%1 is a link to no file, which a .zip or a browser place cannot hold: nothing was written")
                .arg(relative);
        const QString planned =
            tree.value(relative).toObject().value(QStringLiteral("target")).toObject().value(QStringLiteral("sha256")).toString();
        if (planned.isEmpty())
            return tr("%1 could not be read when the save was planned: nothing was written").arg(relative);
        // Read once: the bytes checked are the bytes written in the link's place.
        QFile source(reached.filePath());
        if (!source.open(QIODevice::ReadOnly)) return tr("%1 could not be read: nothing was written").arg(relative);
        const QByteArray bytes = source.readAll();
        if (source.error() != QFileDevice::NoError) return tr("%1 could not be read: nothing was written").arg(relative);
        if (QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex()) != planned)
            return tr("%1 changed while the project was being saved: save again").arg(relative);
        if (!QFile::remove(path)) return tr("%1 could not be written: nothing was written").arg(relative);
        QFile frozen(path);
        if (!frozen.open(QIODevice::WriteOnly | QIODevice::NewOnly) || frozen.write(bytes) != bytes.size() || !frozen.flush())
            return tr("%1 could not be written: nothing was written").arg(relative);
    }
    return {};
}

QString ProjectViewModel::linkedDataUnavailable() const {
    const edi::Project& project = scan_template_ ? *scan_template_ : *project_;
    const std::string& base = project.scan_data_root.empty() ? project.path : project.scan_data_root;
    try {
        edi::require_recorded_series_file(project);
    } catch (const std::exception& refusal) {
        return QString::fromUtf8(refusal.what());
    }
    if (project.sequential_fit.declared() && !missingDataFolder().isEmpty() && outside_project(base, missingDataFolder()))
        return tr("The scan's data folder %1 is not there: locate it before a save includes it").arg(missingDataFolder());
    if (!served_series_.empty() && project.linked_series_file == served_series_)
        return tr("The series is read in blocks, so only part of its file is here: download it before a save includes "
                  "it");
    for (const auto& experiment : project.experiments) {
        const bool declared = !experiment->collection_id.empty() || !experiment->data_path.empty();
        if (declared && !edi::holds_measured_data(*experiment) && !template_read_on_demand(project, *experiment))
            return tr("%1's data is not here (not downloaded, or not found): download or locate it before a save "
                      "includes it").arg(QString::fromStdString(experiment->name.value()));
    }
    return {};
}

bool ProjectViewModel::readsDataAt(const QString& place) const {
    namespace fs = std::filesystem;
    const edi::Project& project = scan_template_ ? *scan_template_ : *project_;
    const std::string& base = project.scan_data_root.empty() ? project.path : project.scan_data_root;
    std::vector<std::string> inputs{project.linked_series_file};
    if (project.sequential_fit.declared()) inputs.push_back((fs::path(base) / project.sequential_fit.data_dir).string());
    for (const auto& experiment : project.experiments)
        if (!experiment->data_path.empty()) inputs.push_back(edi::linked_data_file(base, experiment->data_path));
    std::error_code error;
    const fs::path target = fs::weakly_canonical(fs::path(place.toStdString()), error);
    return !target.empty() && std::ranges::any_of(inputs, [&target](const std::string& input) {
        std::error_code failed;
        const fs::path file = fs::weakly_canonical(fs::path(input), failed);
        return !input.empty() && (fs::equivalent(file, target, failed) || std::ranges::mismatch(target, file).in1 == target.end());
    });
}

QVariant SaveDataPlan::value(const QString& key) const { return QVariantMap(*this).value(key); }

SaveDataPlan::operator QVariantMap() const {
    return {{QStringLiteral("linked"), linked},           {QStringLiteral("linkedFiles"), linkedFiles},
            {QStringLiteral("linkedBytes"), linkedBytes}, {QStringLiteral("files"), files},
            {QStringLiteral("bytes"), bytes},             {QStringLiteral("mode"), mode},
            {QStringLiteral("large"), large},             {QStringLiteral("ask"), ask}};
}

SaveDataPlan ProjectViewModel::saveDataPlan(bool wholeTree, bool countCarried, bool followLinks) const {
    SaveDataPlan plan;
    const edi::Project& project = scan_template_ ? *scan_template_ : *project_;
    const std::string& base = project.scan_data_root.empty() ? project.path : project.scan_data_root;
    const QString mode = includeDataOnSave();
    // Kept linked, the files are not written, so how large they are says nothing about the save.
    const LinkedInventory inventory = linkedInventory(mode != QLatin1String("linked"));
    const bool linked = inventory.linked;
    const qint64 linked_bytes = inventory.bytes;
    const int linked_files = inventory.files;
    const bool including = linked && mode != QLatin1String("linked");
    // What the save writes: its generated texts (with linked experiments' data written into their documents when it
    // includes them), and when it writes the whole project (another place, a .zip, a browser place) every file it
    // carries over from the project's folder as it is, a scan copied in earlier and its results included. A carried
    // file the save generates again counts once, as generated; links are carried as links.
    qint64 bytes = 0;
    int files = 0;
    QSet<QString> generated;
    try {
        std::optional<edi::Project> embedded;
        if (including) {
            embedded = project;
            for (const auto& experiment : embedded->experiments) {
                if (!edi::holds_measured_data(*experiment) || !experiment->data_member.empty()) continue;
                // Data linked to a file inside the project stays linked (includeDataInto).
                if (experiment->collection_id.empty() && experiment->data_url.empty() &&
                    (experiment->data_path.empty() ||
                     !outside_project(base, QString::fromStdString(edi::linked_data_file(base, experiment->data_path)))))
                    continue;
                edi::online::clear_data_link(*experiment);
            }
        }
        // The save writes the calculated values, and nothing is calculated to count them. A project unchanged since it was
        // opened has them in its experiment and structure files, whose sizes count until its first calculation ends, well
        // or refused.
        const bool in_files = !embedded && !modified() && !calculated_once_ && !project_->path.empty() &&
                              std::ranges::any_of(project_->experiments, [](const auto& experiment) {
                                  return experiment->carried_calculation && experiment->computed_source == nullptr;
                              });
        const QDir folder(QString::fromStdString(project_->path));
        const auto texts = embedded ? edi::project_edi_files(*embedded) : savedFiles();
        for (const auto& [name, text] : texts) {
            const auto size = static_cast<qint64>(text.size());
            const bool held = in_files && (name.starts_with("experiments/") || name.starts_with("structures/"));
            bytes += held ? std::max(size, QFileInfo(folder.filePath(QString::fromStdString(name))).size()) : size;
            ++files;
            generated.insert(QString::fromStdString(name));
        }
    } catch (const std::exception&) {
        // A save that refuses says so itself; the plan counts what it can.
    }
    if ((wholeTree || countCarried) && !base.empty()) {
        walk_carried(QString::fromStdString(base), [&](const QFileInfo& file, const QString& relative) {
            if (wholeTree && relative.startsWith(ScanSession::setAsidePlace() + QLatin1Char('/'))) return;  // stays behind
            // What the writer regenerates is never carried (its own boundary, as the save's check of what it carried).
            // A folder keeps a link as a link; a writer that stores what a link to a file reaches writes those bytes.
            if (generated.contains(relative) || edi::save_regenerates(relative.toStdString())) return;
            // A writer that stores a copy (a .zip, a browser place, a download) leaves out what the stored-copy
            // rule leaves out, so neither is counted for it.
            if (followLinks && edi::stored_member_excluded(relative.toStdString())) return;
            if (file.isSymLink()) {
                const QFileInfo reached(file.canonicalFilePath());
                if (!followLinks || !reached.isFile()) return;
                bytes += reached.size();
                ++files;
                return;
            }
            bytes += file.size();
            ++files;
        });
    }
    // An inclusion copies a scan's files as they are.
    if (including) {
        bytes += inventory.scanBytes;
        files += inventory.scanFiles;
    }
    const bool large = bytes > kLargeSaveBytes;
    plan.linked = linked;
    plan.linkedFiles = linked_files;
    plan.linkedBytes = linked_bytes;
    plan.files = files;
    plan.bytes = bytes;
    plan.mode = mode;
    plan.large = large;
    // A large save asks when it writes the whole project or copies linked data; Save into the project's own folder
    // writes only its texts.
    plan.ask = ((linked && mode == QLatin1String("ask")) ||
                                           (large && (wholeTree || (linked && mode == QLatin1String("all")))));
    return plan;
}

QString ProjectViewModel::seriesDataNote() const {
    if (scan_session_ == nullptr || !project_->sequential_fit.joint()) return {};
    const edi::ScanDatasets& datasets = scan_session_->datasets();
    QStringList parts;
    if (!datasets.incomplete.empty()) {
        parts << tr("%n incomplete point(s), not fitted: an experiment's file is missing or there are two", "",
                    static_cast<int>(datasets.incomplete.size()));
    }
    const std::vector<bool> changed = edi::scan_points_changed(*project_, datasets, datasets.files);
    if (const auto count = std::count(changed.begin(), changed.end(), true); count > 0) {
        parts << tr("%n point(s) changed since they were fitted", "", static_cast<int>(count));
    }
    return parts.join(QStringLiteral("; "));
}

QString ProjectViewModel::presetSaveData() const {
    const QString mode = includeDataOnSave();
    if (mode == QLatin1String("all")) return QStringLiteral("copy");
    if (mode == QLatin1String("linked")) return QStringLiteral("linked");
    const LinkedInventory inventory = linkedInventory(false);
    return copied_by_default(inventory.files, inventory.bytes) ? QStringLiteral("copy") : QStringLiteral("linked");
}

QString ProjectViewModel::includeDataOnSave() const {
    if (!project_->path.empty() && !settings_file_path().isEmpty()) {
        QSettings store(settings_file_path(), QSettings::IniFormat);
        store.beginGroup(QStringLiteral("IncludeDataOnSave"));
        const QString stored = store.value(selectionKey()).toString();
        if (stored == QLatin1String("all") || stored == QLatin1String("linked") || stored == QLatin1String("ask")) {
            return stored;
        }
    }
    if (include_data_on_save_.has_value()) return *include_data_on_save_;
    // Until chosen, by the copy rule over every linked input, scan files and experiment files alike. Data that is not
    // here keeps its link, so a project opened offline saves back as it was (I4).
    const LinkedInventory inventory = linkedInventory(false);
    if (inventory.missing) return QStringLiteral("linked");
    return copied_by_default(inventory.files, inventory.bytes) ? QStringLiteral("all") : QStringLiteral("linked");
}

void ProjectViewModel::setIncludeDataOnSave(const QString& mode) {
    if (mode != QLatin1String("all") && mode != QLatin1String("linked") && mode != QLatin1String("ask")) return;
    if (mode == includeDataOnSave() && linked_load_ == 0) return;
    linked_load_ = 0;
    include_data_on_save_ = mode;  // also for a project not saved yet
    if (!project_->path.empty() && !settings_file_path().isEmpty()) {
        QSettings store(settings_file_path(), QSettings::IniFormat);
        store.beginGroup(QStringLiteral("IncludeDataOnSave"));
        store.setValue(selectionKey(), mode);
    }
    emit includeDataOnSaveChanged();
}


namespace {
// A linked experiment whose data a save includes, with the link it had.
// Every _data_source field is kept, so a save that fails puts the link back whole.
struct Embedded {
    std::size_t index = 0;
    std::string path, collection_id, digest, url, blocks_digest, blocks, member;
    std::optional<std::uint64_t> bytes;
    std::optional<std::uint64_t> file_count;
};

// The SHA-256 of the file at `path`, empty when it cannot be read.
std::string hash_or_empty(const std::string& path) {
    try {
        return edi::online::file_sha256(path);
    } catch (const std::exception&) {
        return std::string();
    }
}

// Removes a copied file that no scan took.
void remove_scan_file(const QString& file) {
    std::error_code error;
    if (!crysta::output::remove(file.toStdString(), error))
        qCWarning(lcApp, "The file %s could not be removed: %s", qPrintable(file), error.message().c_str());
}

// Undoes what a save included so far: the series files copied in go, and each experiment has its link again.
void restore_links(edi::Project& written, const std::vector<Embedded>& embedded, const QStringList& series_copies) {
    for (const QString& copy : series_copies) remove_scan_file(copy);
    for (const Embedded& each : embedded) {
        edi::BraggPdExperiment& experiment = *written.experiments[each.index];
        experiment.data_path = each.path;
        experiment.collection_id = each.collection_id;
        experiment.data_digest = each.digest;
        experiment.data_url = each.url;
        experiment.data_blocks_digest = each.blocks_digest;
        experiment.data_blocks = each.blocks;
        experiment.data_member = each.member;
        experiment.data_bytes = each.bytes;
        experiment.data_file_count = each.file_count;
    }
}

// Makes `folder` in the project at `root`, each folder on the way the project's own (ADR-0039): a link at scans/ would
// take the copies to another place.
bool make_scan_folder(const QDir& root, const QString& folder) {
    const std::filesystem::path place = root.absolutePath().toStdString();
    try {
        const crysta::output::ProjectLock locked(place);
        crysta::output::recover_project_writes(place);
        crysta::output::own_folder(place / folder.toStdString(), place);
        return true;
    } catch (const std::exception& problem) {
        qCWarning(lcApp, "The folder %s could not be made: %s", qPrintable(folder), problem.what());
        return false;
    }
}

// Removes a folder of copies that no scan took.
void remove_scan_folder(const QString& folder) {
    std::error_code error;
    if (!crysta::output::remove_all(folder.toStdString(), error))
        qCWarning(lcApp, "The folder %s could not be removed: %s", qPrintable(folder), error.message().c_str());
}

// A free folder for a scan named `name` in the project at `root`: scans/<name>, else scans/<name>_2, _3 and so on. A name
// that fitted rows still hold is not free, though its folder is gone: they would count as the new data's. `taken` is such
// a name of rows that are not at `root` yet. Windows and macOS take names that differ only in capitals for one folder, so
// such a name is not free either.
QString free_scan_folder(const QDir& root, const QString& name, const QString& taken = {}) {
    const std::string place = root.absolutePath().toStdString();
    const auto folded = [&](const QString& folder) {
        return QDir::cleanPath(root.absoluteFilePath(folder)).normalized(QString::NormalizationForm_C).toCaseFolded();
    };
    QSet<QString> held;
    const QString scans = QStringLiteral("scans/");
    for (const QString& entry : QDir(root.filePath(scans)).entryList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot))
        held.insert(folded(scans + entry));
    if (!taken.isEmpty()) held.insert(folded(taken));
    if (const auto recorded = edi::scan_results_folder(place)) held.insert(folded(QString::fromStdString(*recorded)));
    const auto used = [&](const QString& folder) {
        return root.exists(folder) || held.contains(folded(folder)) || edi::scan_results_name(place, place, folder.toStdString());
    };
    QString folder = scans + name;
    for (int n = 2; used(folder); ++n) folder = QStringLiteral("scans/%1_%2").arg(name).arg(n);
    return folder;
}

// The name of `file` as its folder holds it, and a copy made by the name given: macOS keeps an accented letter as one
// character or as two and reaches the file by either, and Qt would write its own choice.
std::string name_on_disk(const QString& file) {
#if defined(__APPLE__)
    std::error_code error;
    const std::filesystem::path given = file.toStdString();
    if (!std::filesystem::is_symlink(given, error)) {
        const std::filesystem::path held = std::filesystem::canonical(given, error);
        if (!error) return held.filename().string();
    }
#endif
    return QFileInfo(file).fileName().toStdString();
}

// Copies the file `from` names, not a link to it, to the new name `to` in a folder of the project. A copy that failed
// part way is removed.
bool copy_by_name(const QString& from, const QString& to) {
    std::error_code error;
    const std::filesystem::path whole = std::filesystem::canonical(from.toStdString(), error);
    if (error) return false;
    const std::filesystem::path made = to.toStdString();
    if (std::filesystem::exists(std::filesystem::symlink_status(made, error))) return false;  // not ours to remove below
    crysta::output::copy_new(whole, made, crysta::output::CopyFiles::copied, error);
    if (!error) return true;
    remove_scan_file(to);
    return false;
}

// An HDF5 series linked online or to a file outside the project: the file is copied into scans/<name>/ and
// the series reads it there, the member kept. The copy must match the saved digest (or, for a local file, the
// file it was copied from) before the link is dropped. A series already inside the project keeps its file.
// The link goes into `embedded` and the copy into `series_copies`. None, or why the save cannot include it.
std::optional<QString> copy_linked_series(edi::Project& written, std::size_t i, const QString& directory,
                                          const QString& taken, std::vector<Embedded>& embedded,
                                          QStringList& series_copies) {
    edi::BraggPdExperiment& experiment = *written.experiments[i];
    const std::string where = directory.toStdString();
    const bool online = !experiment.collection_id.empty() || !experiment.data_url.empty();
    const QString local = online ? QString()
                                 : QString::fromStdString(edi::linked_data_file(where, experiment.data_path));
    if (!online && (experiment.data_path.empty() || !outside_project(where, local))) return std::nullopt;
    // A file an archive recorded is copied from its checked copy (ADR-0069), and must match that checksum.
    const bool recorded = !online && !experiment.data_digest.empty();
    QString file = online ? QString::fromStdString(written.linked_series_file) : local;
    if (recorded) {
        try {
            file = QString::fromStdString(edi::checked_linked_file(local.toStdString(), experiment.data_digest));
        } catch (const std::exception& refusal) {
            return QString::fromUtf8(refusal.what());
        }
    }
    if (file.isEmpty() || !QFileInfo(file).isFile()) {
        return ProjectViewModel::tr("%1's data is not here (not downloaded, or not found): download or locate it before a save "
                                    "includes it")
            .arg(QString::fromStdString(experiment.name.value()));
    }
    // A series read in blocks holds only the blocks read so far: the save includes it once it is whole.
    if (QFileInfo(file).fileName().startsWith(QStringLiteral(".blocks-"))) {
        return ProjectViewModel::tr("Only part of %1's series is downloaded: download all of it (Download) before a save "
                                    "includes it")
            .arg(QString::fromStdString(experiment.name.value()));
    }
    const QDir root(directory);
    const QString name = QString::fromStdString(experiment.name.value());
    const QString folder = free_scan_folder(root, name, taken);
    std::string leaf = name_on_disk(file);
    // The file keeps its own name, which names a DanMAX series' points (the template's and the fitted rows').
    if (!edi::admitted_name(leaf, false, edi::NameRule::project)) leaf = experiment.name.value() + ".h5";
    const QString target = root.filePath(folder + QLatin1Char('/') + QString::fromStdString(leaf));
    if (!make_scan_folder(root, folder) || !copy_by_name(file, target)) {
        return ProjectViewModel::tr("%1 could not be copied into the saved project").arg(QString::fromStdString(leaf));
    }
    const std::string copied = hash_or_empty(target.toStdString());
    const std::string expected = online || recorded
                                     ? QString::fromStdString(experiment.data_digest).toLower().toStdString()
                                     : hash_or_empty(file.toStdString());
    if (copied.empty() || copied != expected) {
        remove_scan_file(target);
        return ProjectViewModel::tr("The copy of %1 does not match the SHA-256 checksum %2 saved: it was not included")
            .arg(QString::fromStdString(leaf), online || recorded ? ProjectViewModel::tr("the project")
                                                                      : ProjectViewModel::tr("of its file"));
    }
    embedded.push_back({i, experiment.data_path, experiment.collection_id, experiment.data_digest,
                        experiment.data_url, experiment.data_blocks_digest, experiment.data_blocks, experiment.data_member,
                        experiment.data_bytes, experiment.data_file_count});
    const std::string member = experiment.data_member;
    edi::online::clear_data_link(experiment);
    experiment.data_path = (folder + QLatin1Char('/') + QString::fromStdString(leaf)).toStdString();
    experiment.data_member = member;
    // The copy keeps the identity of the content it holds, which was just checked (P11), as a series copied
    // in when it was loaded does.
    experiment.data_digest = copied;
    series_copies.push_back(target);
    return std::nullopt;
}

// Copies every file of the linked scan in `source` into scans/<name> of the project at `directory`, which `target` then
// names and `written` reads. None, or why the save cannot include it (then nothing copied stays). `goesOn` is told how
// many are copied and answers false to stop.
std::optional<QString> copy_scan_files(edi::Project& written, const QString& directory, const QString& source,
                                       const edi::ScanDatasets& datasets, const std::vector<Embedded>& embedded,
                                       const QJsonObject* frames, const QString& taken,
                                       const std::function<bool(qint64, qint64)>& goesOn, QString& target) {
    const QDir root(directory);
    const QString name =
        QString::fromStdString(written.experiments.empty() ? std::string("scan") : written.experiment().name.value());
    const QString folder = free_scan_folder(root, name, taken);
    if (!make_scan_folder(root, folder)) {
        return ProjectViewModel::tr("The folder %1 could not be made in the saved project").arg(folder);
    }
    target = QDir::cleanPath(root.filePath(folder));
    std::vector<edi::online::ListedFile> copied;
    // A scan linked online is checked against the file list the project saved, below: its files may still be
    // downloading when the save begins.
    const auto link = std::find_if(embedded.begin(), embedded.end(), [](const Embedded& each) {
        return each.file_count && *each.file_count > 1;
    });
    // Every file of every point: a series of joint fits has one per experiment.
    const std::vector<std::string> files = edi::scan_source_files(datasets);
    for (const std::string& path : files) {
        if (goesOn && !goesOn(static_cast<qint64>(copied.size()), static_cast<qint64>(files.size()))) {
            remove_scan_folder(target);
            return ProjectViewModel::tr("The save was stopped: nothing was written.");
        }
        const std::string file = QDir(source).relativeFilePath(QString::fromStdString(path)).toStdString();
        const QString each = QString::fromStdString(file);
        const QString to = QDir(target).filePath(each);
        const QString place = QDir::cleanPath(QDir(source).filePath(each));
        QFile from(place), into(to);
        // A frame the project carries was noted by its checksum, one outside it by its state.
        const QJsonObject noted = frames != nullptr ? frames->value(place).toObject() : QJsonObject();
        const QString planned = noted.value(QStringLiteral("sha256")).toString();
        QString sha256;  // read for the file list and for a noted checksum
        if (!from.open(QIODevice::ReadOnly) || !into.open(QIODevice::WriteOnly | QIODevice::NewOnly) ||
            !copy_bytes(from, into, link != embedded.end() || !planned.isEmpty() ? &sha256 : nullptr)) {
            into.close();
            remove_scan_folder(target);
            return ProjectViewModel::tr("%1 could not be copied into the saved project").arg(each);
        }
        into.setPermissions(from.permissions());
        into.close();
        if (into.error() != QFileDevice::NoError) {
            remove_scan_folder(target);
            return ProjectViewModel::tr("%1 could not be copied into the saved project").arg(each);
        }
        // Once read, the frame is as the save found it (noteLinkedFrames): one rewritten meanwhile, even to the same size
        // and time, is not included, nor one the save did not see (ADR-0069).
        if (link == embedded.end() &&
            (planned.isEmpty() ? noted != file_state(place) : planned != sha256)) {
            remove_scan_folder(target);
            return ProjectViewModel::tr("%1 changed while the project was being saved: save again").arg(each);
        }
        copied.push_back({file, sha256.toStdString(), into.size()});
    }
    // A scan linked online: the copied files must be the ones its saved file list names before its link goes.
    if (link != embedded.end()) {
        std::string digest;
        try {
            edi::online::sort_file_list(copied);
            digest = edi::online::file_list_digest(copied);
        } catch (const std::exception&) {  // NOLINT(bugprone-empty-catch): an unlisted file fails the match below
        }
        if (digest != QString::fromStdString(link->digest).toLower().toStdString()) {
            remove_scan_folder(target);
            return ProjectViewModel::tr("The scan's copied files do not match the file list the project saved: they were not "
                                        "included");
        }
    }
    written.sequential_fit.data_dir = target.toStdString();
    written.scan_data_root.clear();
    return std::nullopt;
}
}  // namespace

QString ProjectViewModel::includeDataInto(edi::Project& written, const QString& directory, QString* linked,
                                          bool* changed, const QJsonObject* frames,
                                          const std::function<bool(qint64, qint64)>& goesOn) const {
    if (changed != nullptr) *changed = false;
    const std::string where = directory.toStdString();
    // Linked experiment files: the copy holds their data, read when the project opened, so it is
    // written into the experiment instead of the path.
    std::vector<Embedded> embedded;
    QStringList series_copies;  // a series file copied in, removed again if the save fails
    // The folder that rows of other data still name: no copy takes it.
    const QString taken = scan_ && scan_session_ != nullptr
                              ? QString::fromStdString(scan_session_->index().other_folder)
                              : QString();
    const auto restore = [&] { restore_links(written, embedded, series_copies); };
    for (std::size_t i = 0; i < written.experiments.size(); ++i) {
        edi::BraggPdExperiment& experiment = *written.experiments[i];
        const bool online = !experiment.collection_id.empty() || !experiment.data_url.empty();
        const bool declared = online || !experiment.data_path.empty();
        if (declared && !edi::holds_measured_data(experiment) && !template_read_on_demand(written, experiment)) {
            restore();  // nothing included so far stays half done
            return tr("%1's data is not here (not downloaded, or not found): download or locate it before a save "
                      "includes it").arg(QString::fromStdString(experiment.name.value()));
        }
        // An HDF5 series linked online or to a file outside the project is copied into it.
        if (!experiment.data_member.empty()) {
            if (const auto refusal = copy_linked_series(written, i, directory, taken, embedded, series_copies)) {
                restore();  // nothing included so far stays half done
                return *refusal;
            }
            continue;
        }
        if (!edi::holds_measured_data(experiment) && !template_read_on_demand(written, experiment)) continue;
        if (!online && (experiment.data_path.empty() ||
                            !outside_project(where, QString::fromStdString(
                                                        edi::linked_data_file(where, experiment.data_path)))))
            continue;
        embedded.push_back({i, experiment.data_path, experiment.collection_id, experiment.data_digest,
                            experiment.data_url, experiment.data_blocks_digest, experiment.data_blocks, experiment.data_member,
                            experiment.data_bytes, experiment.data_file_count});
        edi::online::clear_data_link(experiment);
    }
    // A linked scan folder: its files are copied into scans/<name>. An HDF5 series has no folder: its points are rows
    // of the one file handled above.
    QString source;
    if (scan_ && scan_session_ != nullptr && written.sequential_fit.declared() &&
        edi::hdf5_series_experiment(written) == nullptr) {
        source = QDir::cleanPath(QString::fromStdString(scan_session_->datasets().directory));
        if (!outside_project(where, source)) source.clear();
    }
    if (embedded.empty() && source.isEmpty()) return {};
    const std::string before = written.sequential_fit.data_dir;
    const std::string before_root = written.scan_data_root;
    QString target;
    if (!source.isEmpty() && scan_session_ != nullptr) {  // a source is only set from the scan session
        if (const auto refusal = copy_scan_files(written, directory, source, scan_session_->datasets(), embedded, frames,
                                                 taken, goesOn, target)) {
            restore();
            return *refusal;
        }
    }
    // Written again where it is: the save re-expresses the scan folder for its place.
    try {
        edi::save_project_as(written, where);
    } catch (const std::exception& refusal) {
        written.sequential_fit.data_dir = before;
        written.scan_data_root = before_root;
        restore();
        if (!target.isEmpty()) remove_scan_folder(target);
        return tr("The linked data could not be included: %1").arg(QString::fromUtf8(refusal.what()));
    }
    if (linked != nullptr) *linked = source;
    if (changed != nullptr) *changed = true;
    return {};
}

void ProjectViewModel::pointAtIncluded(const edi::Project& written) {
    // The open project reads what the save wrote: the scan its copies, and each embedded experiment its own data.
    const QString copies = QDir::cleanPath(QDir(QString::fromStdString(written.path))
                                               .filePath(QString::fromStdString(written.sequential_fit.data_dir)));
    for (edi::Project* held : {scan_template_ ? &*scan_template_ : nullptr, project_.get()}) {
        if (held == nullptr) continue;
        if (held->sequential_fit.declared() && written.sequential_fit.declared()) {
            held->sequential_fit.data_dir = declared_folder(held->path, copies).toStdString();
            held->scan_data_root.clear();
        }
        if (edi::linked_scan_experiment(*held) != nullptr && edi::linked_scan_experiment(written) == nullptr) {
            // Its files are the project's now, no longer the data cache's.
            held->linked_scan_folder.clear();
            held->linked_scan_folder_hold.reset();
            held->linked_scan_demand.reset();
        }
        for (std::size_t i = 0; i < held->experiments.size() && i < written.experiments.size(); ++i) {
            const edi::BraggPdExperiment& saved = *written.experiments[i];
            // A series the save copied in reads its copy, the member kept.
            if (!saved.data_member.empty() && saved.collection_id.empty() && saved.data_url.empty()) {
                const edi::BraggPdExperiment& was = *held->experiments[i];
                if (was.collection_id.empty() && was.data_url.empty() && was.data_path == saved.data_path) continue;
                const std::string member = saved.data_member;
                edi::online::clear_data_link(*held->experiments[i]);
                held->experiments[i]->data_path = saved.data_path;
                held->experiments[i]->data_member = member;
                held->experiments[i]->data_digest = saved.data_digest;
                held->linked_series_file.clear();
                held->linked_series_file_hold.reset();
                held->linked_series_serving = 0;
                continue;
            }
            // An experiment the save embedded keeps no online link; a local path it did not embed stays.
            if (saved.collection_id.empty() && saved.data_url.empty() && saved.data_member.empty()) {
                const std::string path = saved.data_path.empty() ? std::string() : held->experiments[i]->data_path;
                edi::online::clear_data_link(*held->experiments[i]);
                held->experiments[i]->data_path = path;
            }
        }
    }
}

void ProjectViewModel::adoptIncludedData(edi::Project& linkedState, const QString& linkedScan) {
    const PublicationScope publication(*this);
    if (retired_) return;
    // The save included the linked data and the open project now reads what it wrote. That is no edit: every earlier
    // state the app holds names the same copies (edi ADR-0149).
    const edi::LinkMoves moves = edi::moved_links(linkedState, *project_);
    history_.rebase(moves);
    for (OneWayEdit& each : one_ways_) {
        each.earlier.rebase(moves);
        edi::History alone;
        alone.commit(std::move(each.step));
        alone.rebase(moves);
        each.step = *alone.next_undo();
    }
    const auto follow = [&moves](std::shared_ptr<const edi::Project>& held) {
        if (!held) return;
        auto moved = std::make_shared<edi::Project>(*held);
        edi::rebase_links(*moved, moves);
        held = std::move(moved);
    };
    for (auto* held : {&edit_calculation_, &refused_edit_})
        for (const EditCalculation* each = *held ? &**held : nullptr; each != nullptr; each = each->earlier.get())
            if (each->trial) each->trial->history.rebase(moves);
    if (unapplied_) {
        edi::History alone;
        alone.commit(std::move(unapplied_->step));
        alone.rebase(moves);
        unapplied_->step = *alone.next_undo();
    }
    if (fit_ != nullptr) fit_->followLinks(follow);
    const bool seriesMoved = seriesFile(*project_) != seriesFile(linkedState);
    // The scan's files are the same, but a read in flight was of the linked folder or file: the listing and the shown
    // dataset are read again from the copies.
    if (!linkedScan.isEmpty() || seriesMoved) followScanDeclaration(true);
    if (retired_) return;
    emit missingDataFolderChanged();
    qCInfo(lcApp, "linked data included in the save");
}

QString ProjectViewModel::missingDataFolder() const {
    const edi::Project& project = *project_;
    if (!project.sequential_fit.declared()) return {};
    // A linked scan's folder is the data cache's, downloaded when needed, never located (ADR-0130).
    if (edi::linked_scan_experiment(project) != nullptr) return {};
    // An HDF5 series is one file, found again by Locate file: its declared folder is only a name.
    if (edi::hdf5_series_experiment(project) != nullptr) return missingDataFile();
    const QString declared = QString::fromStdString(project.sequential_fit.data_dir);
    const std::string& base = project.scan_data_root.empty() ? project.path : project.scan_data_root;
    const QString folder = QFileInfo(declared).isAbsolute() || base.empty()
                               ? declared
                               : QDir(QString::fromStdString(base)).filePath(declared);
    return QFileInfo(folder).isDir() ? QString() : QDir::cleanPath(folder);
}

bool ProjectViewModel::useAsTemplate(int dataset) {
    if (heldForShownFit()) return false;
    LoadAttempt attempt(this);
    const PublicationScope publication(*this);
    const QPointer<ProjectViewModel> self(this);
    if (retired_ || !scan_ || scan_session_ == nullptr) return false;
    const auto& files = scan_session_->datasets().files;
    if (dataset < 0 || static_cast<std::size_t>(dataset) >= files.size()) return false;
    const auto refuse = [&](const QString& message) {
        setLastError(message);
        if (self && !retired_) announceRefused(message);
        return false;
    };
    if (dataset == templateIndex()) return false;
    if (const QString refusal = editReadinessRefusal(false); !refusal.isEmpty()) return refuse(refusal);
    const std::string& file = files[static_cast<std::size_t>(dataset)];
    // The template the project saves: set aside while a dataset is shown, else the model itself.
    const bool stashed = scan_template_.has_value();
    auto before = std::make_shared<const edi::Project>(stashed ? *scan_template_ : *project_);
    edi::Project next(*before);
    if (stashed && projected_dataset_ == dataset && view_applied_ == view_request_) {
        // The chosen dataset is shown: its values and data become the scan template.
        next = *project_;
        edi::leave_template_data(next, file);
        next.sequential_fit.template_file = file;
    } else {
        // Otherwise the template takes the chosen file's data, whatever is shown or still being read.
        try {
            edi::set_scan_template_file(next, file);
        } catch (const std::exception& problem) {
            return refuse(QString::fromUtf8(problem.what()));
        }
    }
    for (const auto& experiment : next.experiments) experiment->carried_reflections.reset();  // the old template's
    // The model is the template from here on; one Undo brings back the old one, whose data its scan file still gives.
    noteScanPlace(*before, edi::effective_scan_template_file(*before, scan_session_->datasets()));
    noteScanPlace(next, file);
    QString error;
    {
        StepRecorder step(*this, edi::Footprint::loaded());
        step.keepsData();
        scan_template_.reset();
        error = apply(edi::Edit::replace_project(*project_, std::move(next)), true);
        if (!self || retired_) return false;
        if (!error.isEmpty() && stashed) scan_template_ = *before;  // refused before it wrote: the old one is saved
    }
    if (!error.isEmpty()) return refuse(error);
    syncUndo();
    // A dataset read still in flight was of the old template: it is dropped, and the new template's row is selected.
    // The model is that row now, the template with its file's data, so it is what the selection shows.
    view_applied_ = ++view_request_;
    projected_dataset_ = dataset;
    view_wanted_ = dataset;
    publishCalculating();
    if (current_dataset_ != dataset) {
        current_dataset_ = dataset;
        emit currentExperimentIndexChanged();
    }
    emit templateIndexChanged();
    return true;
}

bool ProjectViewModel::locateDataFolder(const QUrl& folder, const QString& missing) {
    if (heldForShownFit()) return false;
    const PublicationScope publication(*this);
    const QPointer<ProjectViewModel> self(this);
    if (retired_ || !folder.isLocalFile() || !project_->sequential_fit.declared()) return false;
    // The chooser was opened for the folder then missing: a scan replaced or relinked since is not this answer's.
    if (!missing.isEmpty() && missingDataFolder() != missing) return false;
    const QString error = declareDataFolder(folder.toLocalFile(), true);
    if (!self || retired_) return false;
    if (!error.isEmpty()) announceRefused(error);
    return error.isEmpty();
}

bool ProjectViewModel::setDataFolder(const QString& folder) {
    const PublicationScope publication(*this);
    if (retired_ || !project_->sequential_fit.declared()) return false;
    const QString typed = folder.trimmed();
    if (typed.isEmpty()) {
        setLastError(tr("A sequential fit needs a data directory"));
        return false;
    }
    // Relative to what the declared one is relative to: the project, or the folder an archive was unpacked into.
    const std::string& base = project_->scan_data_root.empty() ? project_->path : project_->scan_data_root;
    if (QFileInfo(typed).isRelative() && base.empty()) {
        setLastError(tr("Save the project first, or give the whole path of the folder"));
        return false;
    }
    const QString absolute = QFileInfo(typed).isAbsolute() ? typed : QDir(QString::fromStdString(base)).filePath(typed);
    return declareDataFolder(absolute).isEmpty();
}

QString ProjectViewModel::declareDataFolder(const QString& folder, bool located) {
    const PublicationScope publication(*this);
    const QPointer<ProjectViewModel> self(this);
    if (!QFileInfo(folder).isDir()) {
        const QString error = tr("%1 is not a folder").arg(folder);
        setLastError(error);
        return error;
    }
    edi::Project next(*project_);
    next.sequential_fit.data_dir = declared_folder(project_->path, folder).toStdString();
    edi::clear_fit_result(next);  // a folder linked anew, at the same place too, can hold other data under the same names
    const bool same = scanDeclaration(next) == scan_declaration_;
    template_files_.clear();  // read again, for the same reason
    // The same scan at its new place holds its template.
    const QString error = declareScan(std::move(next), located);
    if (!self || retired_ || !error.isEmpty()) return error;
    // Shown again from what is stored, now that the template has the edit too: the finished rows, and no fit of the data
    // linked before. The same folder is listed and read again, as the text of the declaration does not tell of it.
    if (same) {
        scan_declaration_.clear();
        followScanDeclaration();
        if (!self || retired_) return error;
    }
    (void)showFitRecordPutBack(!same);
    return error;
}

bool ProjectViewModel::setScanFilePattern(const QString& pattern) {
    const PublicationScope publication(*this);
    if (retired_ || !project_->sequential_fit.declared()) return false;
    const std::string typed = pattern.trimmed().toStdString();
    if (typed == project_->sequential_fit.file_pattern) return true;
    if (typed.empty()) {
        setLastError(tr("A sequential fit needs a file pattern"));
        return false;
    }
    edi::Project next(*project_);
    next.sequential_fit.file_pattern = typed;
    try {
        const edi::ScanDatasets datasets = edi::scan_datasets(next);
        if (datasets.files.empty() && datasets.incomplete.empty()) {
            setLastError(tr("No data file in %1 matches %2").arg(QString::fromStdString(next.sequential_fit.data_dir), QString::fromStdString(typed)));
            return false;
        }
        // A pattern that leaves the template's file out makes its first file the template, as building a scan does;
        // Undo brings back the pattern and the template together.
        const std::string& held = next.sequential_fit.template_file;
        if (!held.empty() && next.experiments.size() == 1 && !datasets.files.empty() &&
            std::find(datasets.files.begin(), datasets.files.end(), held) == datasets.files.end()) {
            edi::set_scan_template_file(next, datasets.files.front());
            next.experiment().carried_reflections.reset();  // the old template's
        }
    } catch (const std::exception& refusal) {
        setLastError(QString::fromUtf8(refusal.what()));
        return false;
    }
    return declareScan(std::move(next), true).isEmpty();
}

bool ProjectViewModel::setScanBankPattern(const QString& experiment, const QString& pattern) {
    const PublicationScope publication(*this);
    if (retired_ || !project_->sequential_fit.declared() || !project_->sequential_fit.joint()) return false;
    const std::string id = experiment.toStdString();
    const std::string typed = pattern.trimmed().toStdString();
    if (typed.empty()) {
        setLastError(tr("Each experiment of the series needs a file pattern"));
        return false;
    }
    edi::Project next(*project_);
    bool found = false;
    for (const auto& member : next.sequential_fit.experiments) {
        if (member->experiment_id.value() != id) continue;
        if (member->file_pattern.value() == typed) return true;
        member->file_pattern = typed;
        found = true;
    }
    if (!found) return false;
    try {
        const edi::ScanDatasets datasets = edi::scan_datasets(next);
        if (datasets.files.empty() && datasets.incomplete.empty()) {
            setLastError(tr("No data file in %1 matches %2").arg(QString::fromStdString(next.sequential_fit.data_dir), QString::fromStdString(typed)));
            return false;
        }
    } catch (const std::exception& refusal) {
        setLastError(QString::fromUtf8(refusal.what()));
        return false;
    }
    return declareScan(std::move(next), false).isEmpty();
}

bool ProjectViewModel::setScanReverse(bool reverse) {
    const PublicationScope publication(*this);
    if (retired_ || !project_->sequential_fit.declared()) return false;
    if (reverse == project_->sequential_fit.reverse) return true;
    edi::Project next(*project_);
    next.sequential_fit.reverse = reverse;
    return declareScan(std::move(next), false).isEmpty();
}

QString ProjectViewModel::declareScan(edi::Project next, bool holds_template) {
    const PublicationScope publication(*this);
    const QPointer<ProjectViewModel> self(this);
    try {
        if (holds_template && !next.sequential_fit.template_file.empty())
            edi::check_scan_template_file(next, next.sequential_fit.template_file);
        edi::check_new_scan_files(next);
    } catch (const std::exception& refusal) {
        const QString error = QString::fromUtf8(refusal.what());
        setLastError(error);
        return error;
    }
    const StepRecorder step(*this, edi::Footprint::loaded());
    QString error = apply(edi::Edit::replace_project(*project_, std::move(next)), true);
    if (!self || retired_) return error;
    if (!error.isEmpty()) {
        setLastError(error);
        return error;
    }
    syncUndo();
    emit missingDataFolderChanged();
    return {};
}

QString ProjectViewModel::missingDataFile() const {
    // A series whose outside file is no longer the one its archive recorded is not found, a listed scan too, until
    // Locate (ADR-0069).
    if (const edi::BraggPdExperiment* series = edi::hdf5_series_experiment(*project_);
        series != nullptr && !series->data_path.empty()) {
        try {
            (void)edi::recorded_series_view(*project_);
        } catch (const std::exception&) {
            return QString::fromStdString(edi::linked_data_file(*project_, series->data_path));
        }
    }
    if (scan_ || current_experiment_ < 0 || static_cast<std::size_t>(current_experiment_) >= project_->experiments.size())
        return {};
    const edi::BraggPdExperiment& experiment = *project_->experiments[static_cast<std::size_t>(current_experiment_)];
    if (edi::holds_measured_data(experiment) || experiment.data_path.empty()) return {};
    return QString::fromStdString(edi::linked_data_file(*project_, experiment.data_path));
}

QString ProjectViewModel::missingDataReason(const edi::ExperimentBase& experiment) const {
    if (experiment.data || experiment.reflections || !edi::online::data_link(experiment).empty() || linkedScanPending())
        return {};
    const QString folder = missingDataFolder();
    if (!folder.isEmpty()) return tr("Data not found: %1").arg(folder);
    if (!experiment.data_path.empty())
        return tr("Data not found: %1")
            .arg(QString::fromStdString(edi::linked_data_file(*project_, experiment.data_path)));
    return tr("no measured data is loaded");
}

bool ProjectViewModel::locateDataFile(ExperimentViewModel* experiment, const QUrl& file) {
    if (heldForShownFit()) return false;
    LoadAttempt attempt(this);
    const PublicationScope publication(*this);
    const QPointer<ProjectViewModel> self(this);
    // The experiment the chooser was opened for, whatever is selected now; gone, nothing is changed.
    const int index = static_cast<int>(experiment_models_.indexOf(experiment));
    if (retired_ || !file.isLocalFile() || index < 0 || static_cast<std::size_t>(index) >= project_->experiments.size())
        return false;
    const auto refuse = [&](const QString& message) {
        setLastError(message);
        if (self && !retired_) announceRefused(message);
        return false;
    };
    const auto at = static_cast<std::size_t>(index);
    const edi::BraggPdExperiment& original = *project_->experiments[at];
    // A series whose outside file is no longer the recorded one is located again, listed as a scan or not.
    bool unproven = false;
    if (&original == edi::hdf5_series_experiment(*project_) && !original.data_path.empty()) {
        try {
            (void)edi::recorded_series_view(*project_);
        } catch (const std::exception&) {
            unproven = true;
        }
    }
    // Locating it again is the repair for a dataset read that failed on it, so that failure does not hold it back.
    if (const QString refusal = unproven ? criticalEditRefusal(false, false) : editReadinessRefusal(false);
        !refusal.isEmpty())
        return refuse(refusal);
    if (!unproven && (scan_ || original.data_path.empty() || edi::holds_measured_data(original))) {
        return refuse(tr("Experiment '%1' has no missing data file to locate")
                          .arg(QString::fromStdString(original.name)));
    }
    const QString path = file.toLocalFile();
    edi::Project next(*project_);
    try {
        // The same experiment reading its file from the new place: its declarations stay, only the data is read.
        auto located = std::make_shared<edi::BraggPdExperiment>(*next.experiments[at]);
        attempt.reading(path);
        edi::read_linked_file(*located, path.toStdString());
        attempt.read();
        located->data_path = declared_folder(project_->path, path).toStdString();
        located->data_file = QFileInfo(path).fileName().toStdString();
        // The located file is the one the user confirms: a link that records its file's SHA-256 records this one's.
        bool same = false;
        if (!located->data_digest.empty()) {
            const std::string digest = edi::online::file_sha256(path.toStdString());
            same = digest == QString::fromStdString(located->data_digest).toLower().toStdString();
            if (located->collection_id.empty()) located->data_digest = digest;
        }
        if (!same) located->carried_reflections.reset();  // saved with the data of the file before
        std::vector<edi::ItemVec<edi::BraggPdExperiment>::Ptr> held;
        held.reserve(next.experiments.size());
        for (std::size_t i = 0; i < next.experiments.size(); ++i) held.push_back(i == at ? located : next.experiments[i]);
        next.experiments.assign(std::move(held));
        next.adopt_experiments();
        // The points of a file not proven to be the same have its own name: the start dataset is chosen anew there.
        if (!same) edi::start_series_at_new_file(next);
        edi::clear_fit_result(next);  // a file located anew can hold other data, as a folder can
    } catch (const std::exception& problem) {
        return refuse(tr("%1 could not be read: %2").arg(path, QString::fromUtf8(problem.what())));
    }
    const StepRecorder step(*this, edi::Footprint::loaded());
    QString error;
    {
        const bool was = std::exchange(locating_missing_, unproven);
        error = apply(edi::Edit::replace_project(*project_, std::move(next)), true);
        if (self) locating_missing_ = was;
    }
    if (!self || retired_) return false;
    if (!error.isEmpty()) return refuse(error);
    syncUndo();
    emit missingDataFolderChanged();
    if (self && !retired_ && fit_ != nullptr) fit_->sync();
    if (self && !retired_ && fit_ != nullptr) fit_->showRestoredRecord();
    return true;
}

int ProjectViewModel::downloadLocal() const { return scan_downloader_ != nullptr ? scan_downloader_->localCount() : 0; }

int ProjectViewModel::downloadTotal() const { return scan_downloader_ != nullptr ? scan_downloader_->total() : 0; }

static QString pendingDownload(const edi::BraggPdExperiment& experiment) {
    return edi::holds_measured_data(experiment) ? QString() : QString::fromStdString(download_source(experiment));
}

QString ProjectViewModel::pendingCollectionData() const {
    // A linked scan's files come as they are needed, shown in the status bar, never as a pending download here.
    if (scan_ || current_experiment_ < 0 || static_cast<std::size_t>(current_experiment_) >= project_->experiments.size())
        return {};
    return pendingDownload(*project_->experiments[static_cast<std::size_t>(current_experiment_)]);
}

bool ProjectViewModel::needsCollectionData() const {
    if (linkedScanPending()) return true;
    // An experiment waits for its collection file until it holds its data: a single crystal's rows, not its list.
    return std::any_of(project_->experiments.begin(), project_->experiments.end(), [](const auto& experiment) {
        return !pendingDownload(*experiment).isEmpty();
    });
}

bool ProjectViewModel::scanFilesAwaited() const {
    // needsCollectionData() ends with the scan's list; its files follow one by one (scanFilesArrived).
    return needsCollectionData() || downloadLocal() < downloadTotal() || view_waits_download_ >= 0 ||
           !edi::linked_template_file(scan_template_ ? *scan_template_ : *project_).empty();
}

QString ProjectViewModel::collectionCacheFile(const edi::ExperimentBase& experiment) const {
    return collection_cache_file(experiment);
}

bool ProjectViewModel::fillCollectionData(std::size_t index, const QString& file) {
    if (index >= project_->experiments.size()) return false;
    if (project_->experiments[index]->data_member.empty()) return fill_from_file(*project_->experiments[index], file);
    // An HDF5 series, and its template takes the template point. One served block by block keeps reading its sparse
    // copy through this project's registration; one read whole reads a private link to the checked file.
    if (!served_series_.empty() && file.toStdString() == served_series_) {
        project_->linked_series_file = served_series_;
        project_->linked_series_file_hold.reset();
        project_->linked_series_serving = edi::nexus::serving_id(serving_);
    } else {
        try {
            edi::online::VerifiedView view =
                edi::online::verified_file_view(project_->experiments[index]->data_digest, file.toStdString());
            project_->linked_series_file = std::move(view.path);
            project_->linked_series_file_hold = std::move(view.lease);
        } catch (const std::exception&) {
            return false;
        }
        project_->linked_series_serving = 0;  // read whole
    }
    // A save writes the template a shown scan point stashed, so it reads the same file.
    if (scan_template_) {
        scan_template_->linked_series_file = project_->linked_series_file;
        scan_template_->linked_series_file_hold = project_->linked_series_file_hold;
        scan_template_->linked_series_serving = project_->linked_series_serving;
    }
    try {
        edi::prepare_hdf5_series(*project_);
    } catch (const std::exception&) {
        return false;
    }
    return edi::holds_measured_data(*project_->experiments[index]);
}

void ProjectViewModel::completeServedSeries(std::function<void(const QString&)> done) {
    if (served_series_.empty() || range_fetcher_ == nullptr) {
        if (done) done({});
        return;
    }
    const QPointer<ProjectViewModel> self(this);
    const std::string path = served_series_;
    // What this Download completes, fixed when it starts: the registration (kept alive by its handle here), its id and
    // the series it serves. A retry that finds any of them changed (a second preparation of the same path) stops.
    const std::shared_ptr<const void> handle = serving_;
    const std::uint64_t registration = edi::nexus::serving_id(serving_);
    const edi::BraggPdExperiment* const started = edi::hdf5_series_experiment(*project_);
    const std::string digest = started != nullptr ? started->data_digest : std::string();
    const std::uint64_t operation = range_fetcher_->beginOperation();
    auto next = std::make_shared<std::uint64_t>(0);
    auto attempt = std::make_shared<std::function<void()>>();
    // The attempt holds itself weakly: only a retry waiting for a block keeps it, so it is freed once it succeeds,
    // fails or finds the project gone.
    const std::weak_ptr<std::function<void()>> itself = attempt;
    *attempt = [this, self, path, handle, registration, started, digest, operation, next, itself, done] {
        if (!self || retired_) return;
        const auto fail = [this, &done, operation](const QString& why) {
            range_fetcher_->forgetAnswers(operation);
            if (done) done(tr("The series could not be downloaded whole: %1").arg(why));
        };
        const edi::BraggPdExperiment* series = edi::hdf5_series_experiment(*project_);
        if (series == nullptr) return fail(tr("the project reads no series"));
        if (served_series_ != path || edi::nexus::serving_id(serving_) != registration || series != started ||
            series->data_digest != digest)
            return fail(tr("the project changed"));
        const std::uint64_t seen = range_fetcher_->arrivals();
        range_fetcher_->setOperation(operation);
        std::string whole;
        try {
            const auto unwait = qScopeGuard([this] { range_fetcher_->setOperation(0); });
            whole = edi::online::complete_served_series(*series, path, registration, next.get());
        } catch (const RangePending&) {
            const std::shared_ptr<std::function<void()>> retry = itself.lock();
            if (!retry) return;
            range_fetcher_->retryAfterArrival(seen, this, [retry] { (*retry)(); });
            return;
        } catch (const std::exception& error) {
            return fail(QString::fromUtf8(error.what()));
        }
        serving_.reset();
        served_series_.clear();
        for (std::size_t i = 0; i < project_->experiments.size(); ++i) {
            if (project_->experiments[i].get() != series) continue;
            if (!fillCollectionData(i, QString::fromStdString(whole))) return fail(tr("its whole file could not be read"));
        }
        range_fetcher_->forgetAnswers(operation);
        if (done) done({});
    };
    (*attempt)();
}

void ProjectViewModel::publishFilledData() {
    // Data arriving for what the project already declares is not an edit: nothing to undo, nothing unsaved. The owner
    // stays alive through the whole publication, whatever a listener of it does.
    const PublicationScope publication(*this);
    QList<QPointer<ExperimentViewModel>> models;
    for (ExperimentViewModel* experiment : experiment_models_) models.append(experiment);
    for (const QPointer<ExperimentViewModel>& experiment : models) {
        if (retired_) return;
        if (experiment.isNull()) continue;
        experiment->sync();
        // sync() can reach QML, which may delete the model.
        // cppcheck-suppress identicalConditionAfterEarlyExit
        if (retired_ || experiment.isNull()) continue;
        experiment->capturePattern();
    }
    if (retired_) return;
    report_->refresh();  // a series' template may have been given its data, which no edit records
    if (retired_) return;
    preview_->recalculate();
    if (retired_) return;
    syncLoadState();
    if (retired_) return;
    // Each group's Datasets chip says whether its data is still to be downloaded.
    if (!scan_) syncExperimentGroups();
    if (retired_) return;
    emit missingDataFileChanged();
}

std::vector<ProjectViewModel::CollectionTarget> ProjectViewModel::collectionTargets() const {
    std::vector<CollectionTarget> targets;
    for (const auto& held : project_->experiments) {
        const auto& experiment = *held;
        if (const std::string source = download_source(experiment); !source.empty() && !edi::holds_measured_data(experiment))
            targets.push_back(
                {held.get(), QString::fromStdString(source), QString::fromStdString(prepared_identity(*project_, experiment))});
    }
    return targets;
}

bool ProjectViewModel::collectionTargetsFilled(const std::vector<CollectionTarget>& targets) const {
    // Each target is still in the project, naming the same entry and digest, and holds its data now.
    return std::all_of(targets.begin(), targets.end(), [this](const CollectionTarget& target) {
        return std::any_of(project_->experiments.begin(), project_->experiments.end(), [this, &target](const auto& held) {
            return held.get() == target.experiment && QString::fromStdString(download_source(*held)) == target.id &&
                   QString::fromStdString(prepared_identity(*project_, *held)) == target.identity &&
                   edi::holds_measured_data(*held);
        });
    });
}

QString ProjectViewModel::collectionTargetsChanged(const std::vector<CollectionTarget>& targets) const {
    for (const CollectionTarget& target : targets) {
        const bool there = std::any_of(project_->experiments.begin(), project_->experiments.end(), [this, &target](const auto& held) {
            return held.get() == target.experiment && QString::fromStdString(download_source(*held)) == target.id &&
                   QString::fromStdString(prepared_identity(*project_, *held)) == target.identity;
        });
        if (!there) return tr("The project changed while its data was downloaded");
    }
    return {};
}

QString ProjectViewModel::scanFitNeedsDownload() const {
#if defined(__EMSCRIPTEN__) && !defined(__EMSCRIPTEN_PTHREADS__)
    // The single-thread browser build fits on the page's own thread, which cannot wait for a block mid-fit: a scan of a
    // series still read in blocks waits for its Download. A single fit reads the template the project holds.
    if (!served_series_.empty() && edi::is_scan_fitting_mode(edi::fit_kind(*project_)))
        return tr("Download the series first: this browser cannot fetch its patterns during a fit");
#endif
    return {};
}

void ProjectViewModel::fetchCollectionData(std::function<void(const QString&)> done) {
    // The request's targets are the experiments waiting for collection data now; they stay its targets. A linked
    // scan's files follow (ADR-0130).
    const QPointer<ProjectViewModel> self(this);
    fetchCollectionFor({collectionTargets(), [self, done = std::move(done)](const QString& error) {
                            if (!self || self->retired_) return;
                            if (done) done(error);
                        }});
}

bool ProjectViewModel::hasOnlineLinks() const {
    const edi::Project& project = scan_template_ ? *scan_template_ : *project_;
    return edi::linked_scan_experiment(project) != nullptr ||
           std::any_of(project.experiments.begin(), project.experiments.end(),
                       [](const auto& experiment) { return !download_source(*experiment).empty(); });
}

bool ProjectViewModel::linkedScanPending() const {
    const edi::Project& project = scan_template_ ? *scan_template_ : *project_;
    return edi::linked_scan_experiment(project) != nullptr && project.linked_scan_folder.empty();
}

namespace {
// What the app's collection and scan fetchers answer, kept for the core path's blocking reads.
struct FetchedBytes {
    QByteArray bytes;
    QString error;
    bool offline = true;  // an error because no location could be reached
};
struct FetchedScan {
    std::shared_ptr<const edi_app::ScanFiles> files;
    QString error;
};
// A whole file or a collection read may take a while; a block has its own bound in the range reader.
constexpr std::chrono::minutes kWholeWait{30};
}  // namespace

void ProjectViewModel::prepareLinkedData(const std::function<void(const QString& error, bool filled)>& done) {
#ifdef Q_OS_WASM
    // In the browser the memory cache starts empty at each page load: the entries this browser kept come back first
    // (each whole and checked again by the core as any cached file is), and what the preparation leaves in the cache
    // is kept for the next load.
    holdCacheEntries();
    const std::vector<edi_app::web_data_cache::Wanted> wanted = linkedCacheEntries();
    const QPointer<ProjectViewModel> self(this);
    const auto kept = [self, done](const QString& error, bool filled) {
        if (self && !self->retired_ && error.isEmpty()) self->keepCacheEntries();
        done(error, filled);
    };
    edi_app::web_data_cache::restore(wanted, [self, kept](const QStringList& messages) {
        if (!self || self->retired_) return;
        for (const QString& text : messages) emit self->message(text);
        if (!self || self->retired_) return;
        self->prepareLinkedData(kept, 0);
    });
#else
    prepareLinkedData(done, 0);
#endif
}

std::vector<edi_app::web_data_cache::Wanted> ProjectViewModel::linkedCacheEntries() const {
    const edi::Project& target = scan_template_ ? *scan_template_ : *project_;
    std::vector<edi_app::web_data_cache::Wanted> wanted;
    for (const auto& experiment : target.experiments) {
        // A linked file or folder (a scan's), from a collection or a web address, as its link names it.
        if (experiment->data_digest.empty() || (experiment->collection_id.empty() && experiment->data_url.empty())) continue;
        const edi::online::DataLink link = edi::online::data_link(*experiment);
        edi_app::web_data_cache::Wanted each{link.digest, {}, link.several(), link.blocks_digest};
        if (const auto* bragg = dynamic_cast<const edi::BraggPdExperiment*>(experiment.get()); bragg && !each.folder)
            each.names.push_back(edi::online::linked_cache_name(*bragg));
        wanted.push_back(std::move(each));
    }
    return wanted;
}

void ProjectViewModel::keepCacheEntries() {
    const QPointer<ProjectViewModel> self(this);
    edi_app::web_data_cache::publish(linkedCacheEntries(), [self](const QStringList& messages) {
        if (!self || self->retired_) return;
        for (const QString& text : messages) emit self->message(text);
    });
}

// The parts of the reader prepareLinkedData gives the core, each over the app's own fetcher.
struct ProjectViewModel::LinkedReaders {
    // Entry `id`'s own file `name` (a web address with `name` empty), never more than `limit` bytes.
    static void collectionFiles(edi::online::CollectionReader& reader, const QPointer<ProjectViewModel>& self,
                                const RangeFetcher::Await& await) {
        reader.file = [self, await](const std::string& id, const std::string& name, std::uint64_t limit) {
            edi::online::CollectionFile out;
            const std::string own = QFileInfo(QString::fromStdString(name)).fileName().toStdString();
            out.name = edi::admitted_name(own) ? own : std::string("data");
            const auto answer = std::static_pointer_cast<const FetchedBytes>(await(
                "file\x1f" + id + "\x1f" + name + "\x1f" + std::to_string(limit),
                [self, id, name, limit](const RangeFetcher::Answered& answered) {
                    if (!self || self->retired_ || !self->collection_fetcher_) {
                        answered(std::make_shared<const FetchedBytes>(FetchedBytes{{}, ProjectViewModel::tr("The data collections are not available")}));
                        return;
                    }
                    self->collection_fetcher_(QString::fromStdString(id), QString::fromStdString(name), limit,
                                              [answered](const QByteArray& bytes, const QString& error) {
                        answered(std::make_shared<const FetchedBytes>(FetchedBytes{bytes, error}));
                    });
                }, kWholeWait));
            if (answer == nullptr || !answer->error.isEmpty()) {
                out.reply.error = answer ? answer->error.toStdString() : id + ": no answer in time";
                out.reply.outage = true;
                return out;
            }
            out.reply.ok = true;
            out.reply.bytes.assign(answer->bytes.constData(), static_cast<std::size_t>(answer->bytes.size()));
            return out;
        };
    }

    // The scan's files arrive together: listed once, then each member taken from that answer. Read on demand, the
    // listing carries no files and each member is fetched when it is needed, on whichever thread needs it.
    static void scanMembers(edi::online::CollectionReader& reader, const QPointer<ProjectViewModel>& self,
                            const RangeFetcher::Await& await) {
        const bool on_demand = edi::linked_scans_on_demand();
        auto scan = std::make_shared<std::shared_ptr<const FetchedScan>>();
        auto scan_lock = std::make_shared<std::mutex>();
        const auto scan_of = [self, await, scan, scan_lock, on_demand](const std::string& id) -> std::shared_ptr<const FetchedScan> {
            const std::lock_guard held(*scan_lock);
            if (*scan == nullptr) {
                *scan = std::static_pointer_cast<const FetchedScan>(await(
                    (on_demand ? "list\x1f" : "scan\x1f") + id, [self, id, on_demand](const RangeFetcher::Answered& answered) {
                        const ScanFilesFetcher* fetcher =
                            !self || self->retired_ ? nullptr : on_demand && self->scan_list_fetcher_ ? &self->scan_list_fetcher_ : &self->scan_files_fetcher_;
                        if (fetcher == nullptr || !*fetcher) {
                            answered(std::make_shared<const FetchedScan>(FetchedScan{nullptr, ProjectViewModel::tr("The data collections are not available")}));
                            return;
                        }
                        (*fetcher)(QString::fromStdString(id), [answered](std::shared_ptr<const ScanFiles> files, const QString& error) {
                            answered(std::make_shared<const FetchedScan>(FetchedScan{std::move(files), error}));
                        });
                    }, kWholeWait));
                if (*scan == nullptr) *scan = std::make_shared<const FetchedScan>(FetchedScan{nullptr, ProjectViewModel::tr("no answer in time")});
            }
            return *scan;
        };
        reader.members = [scan_of](const std::string& id) {
            const FetchedScan& fetched = *scan_of(id);
            if (fetched.files == nullptr || !fetched.error.isEmpty())
                throw edi::online::Unreachable(id + ": " + (fetched.error.isEmpty() ? std::string("not available") : fetched.error.toStdString()));
            return fetched.files->members;
        };
        reader.member = [self, await, scan_of, on_demand](const std::string& id, const edi::online::ListedFile& member) {
            edi::online::MemberReply reply;
            const std::shared_ptr<const FetchedScan> held = scan_of(id);
            const FetchedScan& fetched = *held;
            if (on_demand && fetched.files != nullptr && !fetched.files->bytes.contains(member.name)) {
                const auto answer = std::static_pointer_cast<const FetchedBytes>(await(
                    "member\x1f" + id + "\x1f" + member.name,
                    [self, id, name = member.name, sha256 = member.sha256](const RangeFetcher::Answered& answered) {
                        if (!self || self->retired_ || !self->scan_member_fetcher_) {
                            answered(std::make_shared<const FetchedBytes>(FetchedBytes{{}, ProjectViewModel::tr("The data collections are not available")}));
                            return;
                        }
                        self->scan_member_fetcher_(QString::fromStdString(id), QString::fromStdString(name),
                                                   QString::fromStdString(sha256),
                                                   [answered](const QByteArray& bytes, const QString& error, bool offline) {
                                                       answered(std::make_shared<const FetchedBytes>(FetchedBytes{bytes, error, offline}));
                                                   });
                    }, kWholeWait));
                if (answer == nullptr || !answer->error.isEmpty()) {
                    reply.error = answer ? answer->error.toStdString() : "no answer in time";
                    reply.outage = answer == nullptr || answer->offline;
                    return reply;
                }
                reply.ok = true;
                reply.bytes.assign(answer->bytes.constData(), static_cast<std::size_t>(answer->bytes.size()));
                return reply;
            }
            if (fetched.files == nullptr) {
                reply.error = fetched.error.toStdString();
                reply.outage = true;
            } else if (const auto found = fetched.files->bytes.find(member.name); found != fetched.files->bytes.end()) {
                reply.ok = true;
                reply.bytes = found->second;
            } else {
                reply.error = "it was not downloaded";
            }
            return reply;
        };
    }

    // A collection file's web address, so a series with a block table is read by range there as a web link is.
    static void webAddresses(edi::online::CollectionReader& reader, const QPointer<ProjectViewModel>& self,
                             const RangeFetcher::Await& await) {
        reader.address = [self, await](const std::string& id, const std::string& name) -> std::vector<std::string> {
            const auto answer = std::static_pointer_cast<const FetchedBytes>(await(
                "address\x1f" + id + "\x1f" + name, [self, id, name](const RangeFetcher::Answered& answered) {
                    if (!self || self->retired_ || !self->collection_addresser_) {
                        answered(std::make_shared<const FetchedBytes>(FetchedBytes{{}, {}}));  // no ranges here
                        return;
                    }
                    self->collection_addresser_(QString::fromStdString(id), QString::fromStdString(name),
                                                [answered](const QString& url, const QString& error) {
                        answered(std::make_shared<const FetchedBytes>(FetchedBytes{url.toUtf8(), error}));
                    });
                }, kWholeWait));
            if (answer == nullptr) throw edi::online::Unreachable(id + ": no answer in time");
            if (!answer->error.isEmpty()) throw edi::online::Unreachable(id + ": " + answer->error.toStdString());
            // One address per line, in the order to try them.
            std::vector<std::string> addresses;
            for (const QByteArray& line : answer->bytes.split('\n'))
                if (!line.isEmpty()) addresses.push_back(line.toStdString());
            return addresses;
        };
    }
};

namespace {
// Runs the core's preparation of `copy`, with why it failed in `error`.
// On the GUI thread (the single-thread browser build) a read that is not here yet comes back as
// RangePending, and the whole preparation runs again once it has come: what it checked is kept.
void run_preparation(edi::online::PreparedData& prepared, QString& error, bool& pending, edi::Project& copy,
                     const edi::online::CollectionReader& reader, const edi::online::Transport& transport,
                     const edi::online::RangeTransport& ranges, const QPointer<RangeFetcher>& fetcher,
                     std::uint64_t operation) {
    const bool gui = QThread::currentThread() == QCoreApplication::instance()->thread();
    if (gui && fetcher) fetcher->setOperation(operation);
    const auto unwait = qScopeGuard([gui, fetcher] {
        if (gui && fetcher) fetcher->setOperation(0);
    });
    try {
#ifdef Q_OS_WASM
        const edi::online::FileTransport to_file;  // in memory, within the browser's bound
#else
        const edi::online::FileTransport to_file = &edi_app::download_to_file;  // on this worker thread
#endif
        prepared = edi::online::prepare_linked_data(copy, reader, transport, ranges, to_file);
    } catch (const RangePending&) {
        pending = true;
    } catch (const edi::online::Unreachable& problem) {
        error = ProjectViewModel::tr("The linked data could not be downloaded: %1").arg(QString::fromUtf8(problem.what()));
    } catch (const std::exception& problem) {
        error = QString::fromUtf8(problem.what());
    }
}
}  // namespace

void ProjectViewModel::prepareLinkedData(const std::function<void(const QString& error, bool filled)>& done,
                                         std::uint64_t operation) {
    if (range_fetcher_ == nullptr) range_fetcher_ = new RangeFetcher(this);
    if (operation == 0) operation = range_fetcher_->beginOperation();
    holdCacheEntries();  // from the first preparation on, not only once one has finished
    const edi::Project& target = scan_template_ ? *scan_template_ : *project_;
    // What it runs for: the experiments by identity and link, so a project edited meanwhile is not filled from them.
    std::vector<std::pair<const edi::ExperimentBase*, std::string>> ran;
    for (const auto& experiment : target.experiments)
        ran.emplace_back(experiment.get(), prepared_identity(target, *experiment));
    auto copy = std::make_shared<edi::Project>(target);
    const QPointer<ProjectViewModel> self(this);
    const RangeFetcher::Await await = range_fetcher_->awaiter();
    const std::uint64_t seen = range_fetcher_->arrivals();  // an answer after this is one this attempt may wait for
    // The bytes come from the app's own readers, started on the GUI thread; everything after is the core's.
    edi::online::CollectionReader reader;
    LinkedReaders::collectionFiles(reader, self, await);
    LinkedReaders::scanMembers(reader, self, await);
    LinkedReaders::webAddresses(reader, self, await);
    // The download count shows from the checked list on, while the template's own file is still on its way.
    reader.listed = [self](const std::shared_ptr<edi::ScanDemand>& demand) {
        QMetaObject::invokeMethod(QCoreApplication::instance(), [self, demand] {
            if (self && !self->retired_) self->watchScanDemand(demand);
        }, Qt::QueuedConnection);
    };
    // A web address through the same reader: the session's fetcher reads http(s) addresses itself, within `limit`.
    const edi::online::Transport transport = [reader](const std::string& url, std::uint64_t limit) {
        return reader.file(url, std::string(), limit).reply;
    };
    const edi::online::RangeTransport ranges = range_fetcher_->transport();
    const QPointer<RangeFetcher> fetcher(range_fetcher_);
    // NOLINTNEXTLINE(clang-analyzer-cplusplus.NewDeleteLeaks): the std::function owns the lambda; the analyzer does not follow libc++'s release of it
    edi_app::run_in_background([self, copy, ran, reader, transport, ranges, fetcher, seen, done, operation] {
        edi::online::PreparedData prepared;
        QString error;
        bool pending = false;
        run_preparation(prepared, error, pending, *copy, reader, transport, ranges, fetcher, operation);
        QMetaObject::invokeMethod(QCoreApplication::instance(), [self, copy, ran, prepared, error, pending, fetcher, seen, done,
                                                                 operation] {
            if (!self || self->retired_) return;
            if (pending) {
                if (!fetcher) return done(tr("The project is closed"), false);
                fetcher->retryAfterArrival(seen, self, [self, done, operation] {
                    if (self && !self->retired_) self->prepareLinkedData(done, operation);
                });
                return;
            }
            if (fetcher) fetcher->forgetAnswers(operation);  // the attempt has ended
            if (!error.isEmpty()) return done(error, false);
            bool filled = false;
            // cppcheck-suppress nullPointerRedundantCheck ; checked again below, after calls that can delete it
            const QString refused = self->applyPreparedData(ran, *copy, prepared, filled);
            if (!self || self->retired_) return;
            done(refused, filled);
        }, Qt::QueuedConnection);
    });
}

QString ProjectViewModel::applyPreparedData(const std::vector<std::pair<const edi::ExperimentBase*, std::string>>& ran,
                                            const edi::Project& copy, const edi::online::PreparedData& prepared,
                                            bool& filled) {
    edi::Project& target = scan_template_ ? *scan_template_ : *project_;
    QString changed = tr("The project changed while its data was downloaded");
    if (prepared.files.size() != ran.size()) return changed;
    // Where each experiment it ran for is now: one added or moved meanwhile does not part the others from their data.
    // One that left or names another file takes none, and its own request is told so (fetchCollectionFor).
    constexpr std::size_t gone = std::numeric_limits<std::size_t>::max();
    std::vector<std::size_t> places(ran.size(), gone);
    for (std::size_t i = 0; i < ran.size(); ++i) {
        for (std::size_t at = 0; at < target.experiments.size(); ++at) {
            const edi::ExperimentBase& now = *target.experiments[at];
            if (&now == ran[i].first && prepared_identity(target, now) == ran[i].second) places[i] = at;
        }
    }
    // The series and the scan belong to the whole project, so what was prepared for one goes only to that one.
    const auto still = [&](const edi::ExperimentBase* before, const edi::ExperimentBase* now) {
        if (before == nullptr) return now == nullptr;
        for (std::size_t i = 0; i < copy.experiments.size() && i < places.size(); ++i)
            if (copy.experiments[i].get() == before) return places[i] != gone && target.experiments[places[i]].get() == now;
        return false;
    };
    if (!still(edi::hdf5_series_experiment(copy), edi::hdf5_series_experiment(target)) ||
        !still(edi::linked_scan_experiment(copy), edi::linked_scan_experiment(target)))
        return changed;
    // A series served block by block stays served from its sparse copy while this project holds the handle; one
    // read whole needs no serving.
    serving_ = prepared.serving;
    served_series_ = prepared.served ? prepared.series_file : std::string();
    // Held while this project is open, so cache upkeep and Clear in Preferences keep what it reads from.
    holdCacheEntries();
    QStringList refused;
    for (const std::string& link : prepared.refused) refused.append(QString::fromStdString(link));
    refused_links_ = refused.join(QLatin1Char('\n'));
    for (const std::string& warning : prepared.warnings) emit message(QString::fromStdString(warning));
    for (edi::Project* held : {&target, project_.get()}) {
        held->linked_series_file = prepared.series_file;
        held->linked_series_file_hold = prepared.series_file_hold;
        held->linked_series_serving = prepared.series_serving;
        held->linked_scan_folder = prepared.scan_folder;
        held->linked_scan_folder_hold = prepared.scan_folder_hold;
        held->linked_scan_demand = prepared.scan_demand;
    }
    watchScanDemand(prepared.scan_demand);
    // The scan was prepared on a copy: the template experiment here reads its dataset from the prepared folder, as
    // a copied scan's does.
    if (!prepared.scan_folder.empty() && !edi::linked_template_file(target).empty()) {
        // Read on demand, the template's file is read ahead first, in the read-ahead slot so a view's request never
        // waits behind it, and taken when it comes (scanFilesArrived). One here that cannot be read is reported, and
        // the scan's other files stay open.
        const auto& demand = prepared.scan_demand;
        if (demand && !demand->local(edi::linked_template_file(target))) {
            scan_downloader_->readFirst(edi::linked_template_file(target));
        } else {
            try {
                edi::read_linked_template(target);
            } catch (const std::exception& refusal) {
                if (!demand) return QString::fromUtf8(refusal.what());
                template_refused_ = demand;
                emit message(QString::fromUtf8(refusal.what()));
            }
        }
    }
    for (std::size_t i = 0; i < ran.size(); ++i) {
        const std::size_t at = places[i];
        if (at >= project_->experiments.size()) continue;
        if (prepared.files[i].empty() || edi::holds_measured_data(*project_->experiments[at])) continue;
        // A single file takes the pattern the preparation read from the bytes it checked, never a second read of the
        // cached file by its name; a series reads through its serving (fillCollectionData).
        edi::BraggPdExperiment& live = *project_->experiments[at];
        const edi::BraggPdExperiment* read = i < copy.experiments.size() ? copy.experiments[i].get() : nullptr;
        if (read != nullptr && read->data_member.empty() && live.data_member.empty() && edi::holds_measured_data(*read) &&
            edi::online::data_link(*read).digest == edi::online::data_link(live).digest) {
            if (live.reflections.has_value()) {
                live.reflections = read->reflections;
            } else {
                // The profile may have been edited while the bytes were fetched.
                try {
                    if (read->data) edi::refuse_ikeda_carpenter_grid(live, *read->data, prepared.files[i]);
                } catch (const std::exception& refusal) {
                    return QString::fromUtf8(refusal.what());
                }
                live.data = read->data;
            }
            live.calculation_only = read->calculation_only;
            filled = true;
            continue;
        }
        if (!fillCollectionData(at, QString::fromStdString(prepared.files[i])))
            return tr("%1 could not be read").arg(QString::fromStdString(download_source(*project_->experiments[at])));
        filled = true;
    }
    const QPointer<ProjectViewModel> self(this);
    if (!prepared.scan_folder.empty() || (filled && !prepared.series_file.empty())) {
        publishPreparedScan();
        filled = false;  // published already
    } else if (filled) {
        publishFilledData();
        filled = false;
    }
    if (!self || retired_) return {};
    return {};
}

void ProjectViewModel::publishPreparedScan() {
    const QPointer<ProjectViewModel> self(this);
    publishFilledData();
    if (!self || retired_) return;
    followScanDeclaration();
    if (!self || retired_) return;
    emit pendingCollectionDataChanged();
}

void ProjectViewModel::fetchCollectionFor(CollectionWaiter waiter) {
    // One fetch at a time, shared by everyone waiting for it (a fit, Download): each is told once how it ended, and a
    // retired project tells no one (edi ADR-0069 operations). A request is bound to its own targets for its whole life:
    // it joins a fetch only if that fetch fills every one of them, it hears success only once they all hold their data,
    // and a target that left the project or changed its entry refuses the request rather than letting it wait for
    // something else.
    if (const QString changed = collectionTargetsChanged(waiter.targets); !changed.isEmpty()) {
        if (waiter.done) waiter.done(changed);
        return;
    }
    if (collection_fetching_) {
        const bool covered = std::all_of(waiter.targets.begin(), waiter.targets.end(), [this](const CollectionTarget& t) {
            return std::find(collection_fetch_targets_.begin(), collection_fetch_targets_.end(), t) !=
                   collection_fetch_targets_.end();
        });
        (covered ? collection_waiters_ : collection_later_).push_back(std::move(waiter));
        return;
    }
    collection_fetch_targets_ = waiter.targets;
    collection_waiters_.push_back(std::move(waiter));
    collection_fetching_ = true;
    const quint64 operation = ++collection_fetch_;
    const QPointer<ProjectViewModel> self(this);
    const auto current = [self, operation] { return self && !self->retired_ && self->collection_fetch_ == operation; };
    // The one end of the operation: what it filled is shown, then, if it is still this project's, every waiter hears
    // the outcome. After a successful fetch a waiter whose target changed is told so, and one whose targets do not all
    // hold their data yet is fetched again for those same targets.
    const auto settle = [this, self, current](const QString& outcome, bool filled) {
        if (filled) publishFilledData();
        if (!self || !current()) return;
        collection_fetching_ = false;
        collection_fetch_targets_.clear();
        const auto waiters = std::exchange(collection_waiters_, {});
        auto later = std::exchange(collection_later_, {});
        for (const auto& held : waiters) {
            if (!self || retired_) return;
            if (outcome.isEmpty()) {
                if (const QString changed = collectionTargetsChanged(held.targets); !changed.isEmpty()) {
                    if (held.done) held.done(changed);
                    continue;
                }
                if (!collectionTargetsFilled(held.targets)) {
                    // A link whose file is refused stays without its data: another fetch would bring the same file.
                    if (!refused_links_.isEmpty()) {
                        if (held.done) held.done(refused_links_);
                        continue;
                    }
                    later.push_back(held);
                    continue;
                }
            }
            if (held.done) held.done(outcome);
        }
        // Requests needing what this fetch did not fill get theirs now, for their own targets.
        for (auto& next : later) {
            if (!self || retired_) return;
            fetchCollectionFor(std::move(next));
        }
    };
    // Every request runs the one preparation, even when each target already holds its data: the cache is checked
    // again, and a copy changed since is fetched again before anything reads it.
    prepareLinkedData([current, settle](const QString& error, bool filled) {
        if (!current()) return;
        settle(error, filled);
    });
}

void ProjectViewModel::downloadCollectionData() {
    if (heldForShownFit()) return;
    const QPointer<ProjectViewModel> self(this);
    // Download means the data is here: a series read in blocks is fetched whole too.
    const auto announce = [self](const QString& error) {
        // The owner stays alive while it announces the error, and an owner retired by a listener (closed or
        // replaced) announces nothing more.
        if (!self || self->retired_ || error.isEmpty()) return;
        const PublicationScope publication(*self);
        self->setLastError(error);
        if (self->retired_) return;
        self->announceRefused(error);
    };
    fetchCollectionData([self, announce](const QString& error) {
        if (!self || self->retired_) return;
        if (!error.isEmpty()) return announce(error);
        self->completeServedSeries([self, announce](const QString& failed) {
            if (!self || self->retired_) return;
            if (!failed.isEmpty()) return announce(failed);
            // The whole series, now in the cache, is kept for the next page load in the browser, and the scan's
            // datasets are listed from it: the sparse copy they were read from in blocks is no longer served.
            self->keepCacheEntries();
            if (self && !self->retired_) self->publishPreparedScan();
        });
    });
}

void ProjectViewModel::prepareLinkedScan() {
    // A series from a collection or a web address opens as a scan when the cache holds its file.
    const edi::BraggPdExperiment* series = edi::hdf5_series_experiment(*project_);
    const bool cached = series != nullptr && project_->linked_series_file.empty() && !download_source(*series).empty() &&
                        edi::online::is_digest(series->data_digest) &&
                        QFileInfo::exists(QDir(QString::fromStdString(edi::online::cache_entry(series->data_digest)))
                                              .filePath(QString::fromStdString(edi::online::linked_cache_name(*series))));
    if (!cached && (!edi::linked_scans_on_demand() || !linkedScanPending())) return;
    const QPointer<ProjectViewModel> self(this);
    fetchCollectionData([self](const QString& error) {
        if (!self || self->retired_ || error.isEmpty()) return;
        const PublicationScope publication(*self);
        self->setLastError(error);
        if (self->retired_) return;
        self->announceRefused(error);
    });
}

void ProjectViewModel::listDatasetFolder(ExperimentViewModel* experiment, const QUrl& folder, bool joining) {
    if (retired_ || listing_dataset_folder_ || loadIndex(experiment) < 0 || !takesChanges()) return;
    const NewLoad fresh(*this, isNewTarget(experiment));
    const QPointer<ProjectViewModel> self(this);
    const QPointer<ExperimentViewModel> target(experiment);
    if (!folder.isLocalFile()) {
        setLastError(tr("Choose a local folder of datasets"));
        if (self && !retired_) announceRefused(last_error_);
        return;
    }
    listing_dataset_folder_ = true;
    emit listingDatasetFolderChanged();
    if (!self || retired_ || !target) return;
    // A browser's copies are held by the job and by its answer, until the load that follows holds them.
    run_in_background([self, target, folder, joining, kinds = folder_data_kinds(experiment->experiment()), uploads = WebFiles::heldBy({folder})] {
        const QDir directory(folder.toLocalFile());
        QList<QUrl> files;
        const bool crystal = kinds.front().reflections;
        for (const QString& name : directory.entryList(QDir::Files, QDir::Name)) {
            const edi::MeasuredFileType type = edi::measured_file_type(name.toStdString());
            if (type != edi::MeasuredFileType::None && (crystal || type != edi::MeasuredFileType::Reflections))
                files.append(QUrl::fromLocalFile(directory.filePath(name)));
        }
        QList<CollectionOrigin> none;
        FolderLeftOut left = keep_folder_measurements(kinds, files, none);
        QMetaObject::invokeMethod(QCoreApplication::instance(), [self, target, folder, joining, files = std::move(files), left = std::move(left), uploads] {
            if (!self || self->retired_) return;
            self->listing_dataset_folder_ = false;
            emit self->listingDatasetFolderChanged();
            // An experiment just removed is deleted a little later.
            if (!self || self->retired_ || !target || self->loadIndex(target) < 0) return;
            if (files.isEmpty()) {
                const NewLoad listed(*self, self->isNewTarget(target));
                if (listed.owner) {
                    self->new_->again_files = {};
                    self->new_->again_files.origin.folder = folder.toLocalFile();
                }
                const QString refusal = tr("The folder holds no data files edi can read");
                self->setLastError(left.names.isEmpty() ? refusal : refusal + u'\n' + unread_folder(left));
                if (self && !self->retired_) self->announceRefused(self->last_error_);
                return;
            }
            if (!left.names.isEmpty()) self->noteLeftOut(target, files, left_out_of_folder(left.names));
            if (!self || self->retired_ || !target) return;
            self->listed_folder_files_ = files;
            emit self->datasetFolderListed(target, files, joining, static_cast<int>(left.names.size()));
        }, Qt::QueuedConnection);
    });
}

int ProjectViewModel::countFilePatterns(const QUrl& file) {
    const std::string path = file.toLocalFile().toStdString();
    if (retired_) return 0;
    if (!takesChanges()) return -1;
    if (!edi::nexus::has_hdf5_extension(path)) return 0;
    static int requests = 0;
    const int request = ++requests;
    const QPointer<ProjectViewModel> self(this);
    const auto wanted = std::make_shared<std::atomic<bool>>(true);
    counting_[request] = wanted;
    run_in_background([self, request, path, wanted, uploads = WebFiles::heldBy({file})] {
        int patterns = 1;
        try {
            if (wanted->load()) patterns = static_cast<int>(edi::nexus::layout(path).points());
        } catch (const std::exception&) {  // NOLINT(bugprone-empty-catch): the load reads the file again and says why
        }
        QMetaObject::invokeMethod(QCoreApplication::instance(), [self, request, patterns, wanted, uploads] {
            if (!self || self->retired_) return;
            self->counting_.erase(request);
            if (wanted->load()) emit self->filePatternsCounted(request, patterns);
        }, Qt::QueuedConnection);
    });
    return request;
}

void ProjectViewModel::cancelFilePatterns(int request) {
    const auto found = counting_.find(request);
    if (found == counting_.end()) return;
    *found->second = false;
    counting_.erase(found);
}

int ProjectViewModel::checkFilesTogether(const QList<QUrl>& files, bool inWindow, bool forNew) {
    QStringList paths;
    for (const QUrl& file : files) paths.append(file.toLocalFile());
    if (retired_ || paths.isEmpty()) return 0;
    if (!takesChanges()) return -1;
    static int requests = 0;
    const int request = ++requests;
    const QPointer<ProjectViewModel> self(this);
    const QPointer<ExperimentViewModel> target(forNew ? newExperimentTarget() : nullptr);
    run_in_background([self, target, request, paths, inWindow, forNew, uploads = WebFiles::heldBy(files)] {
        QString refusal;
        for (const QString& path : paths) {
            if (!edi::nexus::has_hdf5_extension(path.toStdString())) continue;
            try {
                const std::size_t patterns = edi::nexus::layout(path.toStdString()).points();
                if (patterns < 2) continue;
                refusal = tr("%1 holds a series of %2 patterns, which cannot be loaded together with other files.\nLoad "
                             "it on its own, all its patterns or the first only.")
                              .arg(QFileInfo(path).fileName()).arg(patterns);
                break;
            } catch (const std::exception&) {  // NOLINT(bugprone-empty-catch): the load reads the file again and says why
            }
        }
        const bool gsas = refusal.isEmpty() && std::ranges::any_of(paths, [](const QString& path) { return edi::is_converted_data_file(path.toStdString()); });
        QMetaObject::invokeMethod(QCoreApplication::instance(), [self, target, request, paths, refusal, inWindow, forNew, gsas, uploads] {
            if (!self || self->retired_) return;
            const NewLoad fresh(*self, self->isNewTarget(target));
            if (fresh.owner) self->new_->again_files = {paths, {}};
            // Create experiment's dialog that chose them has closed: nothing is said of them, and nothing loaded.
            const bool gone = forNew && !fresh.owner;
            if (gsas) emit self->filesHoldGsas(request);
            if (!self || self->retired_) return;
            if (!refusal.isEmpty() && !gone) {
                self->setLastError(refusal);
                if (self && !self->retired_) {
                    if (inWindow) emit self->filesRefused(request, refusal);
                    else self->announceRefused(refusal);
                }
            }
            if (self && !self->retired_) emit self->filesChecked(request, refusal.isEmpty() && !gone);
        }, Qt::QueuedConnection);
    });
    return request;
}

std::optional<edi::nexus::Layout> ProjectViewModel::seriesLayout(const std::string& path) const {
    if (!edi::nexus::has_hdf5_extension(path)) return std::nullopt;
    std::optional<edi::nexus::Layout> layout;
    if (second_phase_) {
        // The job read the layout with the first point; a load whose read the job did not make refuses on its own.
        if (const auto found = preread_.find(path); found != preread_.end()) layout = found->second.layout;
    } else {
        try {
            layout = edi::nexus::layout(path);
        } catch (const std::exception&) {  // NOLINT(bugprone-empty-catch): the pattern route reads it and says why
        }
    }
    if (layout && layout->shape.size() != 2) layout.reset();
    return layout;
}

void ProjectViewModel::noteFirstPattern(const QString& file, std::size_t patterns, const QString& experiment) {
    emit information(tr("Only the first pattern of %1 was loaded into '%2'; the file holds %3 patterns").arg(file, experiment).arg(patterns));
}

namespace {
QString angle_text(std::optional<double> angle) {
    if (!angle) return {};
    return QString::fromStdString(edi::display_text("instrument.setup_twotheta_bank", *angle)) + QChar(0x00b0);
}

// The groups of files no bank takes, one line each.
QString unmatched_files_text(const std::vector<edi::BankSeries::LeftOut>& groups) {
    QStringList lines;
    for (const auto& [group, angle] : groups) {
        const QString pattern = QString::fromStdString(group.pattern);
        const int count = static_cast<int>(group.files.size());
        lines.append(angle ? ProjectViewModel::tr("%1 (%2, files: %3): no bank at this angle, left out").arg(pattern, angle_text(angle)).arg(count)
                           : ProjectViewModel::tr("%1 (files: %2): no detector angle, left out").arg(pattern).arg(count));
    }
    return lines.join(QLatin1Char('\n'));
}
}  // namespace

int ProjectViewModel::previewSeriesGroups(const QList<QUrl>& files) {
    static int requests = 0;
    const int request = ++requests;
    std::vector<std::string> names;
    for (const QUrl& file : files) {
        names.push_back(QFileInfo(file.toLocalFile()).fileName().toStdString());
    }
    const std::string folder = files.isEmpty() ? std::string() : QFileInfo(files.front().toLocalFile()).absolutePath().toStdString();
    const QPointer<ProjectViewModel> self(this);
    run_in_background([self, request, folder, banks = seriesBanks(), names = std::move(names), uploads = WebFiles::heldBy(files)] {
        QString text;
        bool valid = false;
        try {
            std::vector<edi::SeriesGroup> groups;
            QString left_out;
            if (banks.empty()) {
                groups = edi::group_series_files(names);
            } else {
                edi::BankSeries found = edi::group_series_by_bank(banks, folder, names);
                groups = std::move(found.groups);
                left_out = unmatched_files_text(found.left_out);
            }
            if (groups.size() < 2) {
                text = tr("The file names do not split into one pattern per experiment: name each point's files alike, "
                          "the point as the one number that changes");
            } else {
                QStringList patterns;
                for (const edi::SeriesGroup& group : groups) {
                    patterns.append(QString::fromStdString(group.pattern));
                }
                text = tr("%1 points, %2 experiments: %3")
                           .arg(groups.front().files.size())
                           .arg(groups.size())
                           .arg(patterns.join(QStringLiteral(", ")));
                if (!left_out.isEmpty()) text += QLatin1Char('\n') + left_out;
                valid = true;
            }
        } catch (const std::exception& problem) {
            text = QString::fromUtf8(problem.what());
        }
        QMetaObject::invokeMethod(QCoreApplication::instance(), [self, request, text, valid] {
            if (self) emit self->seriesGroupsPreviewed(request, text, valid);
        });
    });
    return request;
}

namespace {
QString reading_text(const QStringList& files);
bool generated_name(const std::string& name);
QString load_summary(const edi::PlainDataLoad& load, bool reflection_rows, std::size_t datasets);
}  // namespace

std::vector<edi::SeriesBank> ProjectViewModel::seriesBanks() const {
    std::vector<edi::SeriesBank> banks;
    if (loading_new_ > 0 || project_->experiments.size() < 2) return banks;
    for (const auto& experiment : project_->experiments) {
        const auto angle = edi::detector_angle(*experiment);
        if (!angle) return {};
        banks.push_back({experiment->name.value(), angle});
    }
    return banks;
}

// Runs on the worker, as prepareSeriesJob.
bool ProjectViewModel::copySeriesFiles(SeriesJob& job, const std::shared_ptr<const edi::Project>& base,
                                       const std::vector<edi::SeriesBank>& banks,
                                       const std::shared_ptr<std::atomic<bool>>& cancelled,
                                       std::vector<edi::SeriesGroup>& groups, std::vector<std::string>& names,
                                       std::map<std::string, std::string>& chosen, QString& directory, QString& from,
                                       QString& declared) {
    QString &error = job.error, &freshRoot = job.freshRoot, &target = job.target;
    GsasNotes& gsas = job.gsas;
    directory = QString::fromStdString(base->path.empty() ? base->scan_data_root : base->path);
    if (directory.isEmpty()) {
        try {
            freshRoot = QString::fromStdString(edi::fresh_archive_directory("scan-data"));
            directory = freshRoot;
        } catch (const std::exception& problem) {
            error = tr("A working folder for the datasets could not be made: %1").arg(QString::fromUtf8(problem.what()));
            return false;
        }
    }
    if (!QFileInfo(directory).isDir()) {
        error = tr("The project's data folder is unavailable");
        return false;
    }
    const QDir root(directory);
    const QString name = QStringLiteral("series");
    const QString relative = free_scan_folder(root, name);
    target = root.filePath(relative);
    if (!make_scan_folder(root, relative)) {
        error = tr("The folder %1 could not be made in the project").arg(relative);
        return false;
    }
    if (!banks.empty()) {
        // Each point of a bank is the one bank of its GSAS file, copied as text. Groups that only their
        // extensions tell apart keep them in the copies' names and patterns, as a scan's do.
        std::set<std::string> extensions;
        for (const edi::SeriesGroup& group : groups)
            for (const std::string& file : group.files)
                extensions.insert(QString::fromStdString(std::filesystem::path(file).extension().string()).toLower().toStdString());
        const bool whole_names = extensions.size() > 1;
        for (edi::SeriesGroup& group : groups) {
            for (std::string& file : group.files) {
                if (cancelled->load()) {  // dropped: the result is only cleaned up
                    error = tr("The series was cancelled");
                    return false;
                }
                try {
                    const std::string path = QDir(from).filePath(QString::fromStdString(file)).toStdString();
                    file = edi::copy_gsas_point(path, target.toStdString(), whole_names, spelled_as_pattern(file, group.pattern));
                    gsas.bin_counts = gsas.bin_counts || divides_bin_counts(path, edi::BeamModeEnum::TIME_OF_FLIGHT);
                } catch (const std::exception& problem) {
                    error = QString::fromUtf8(problem.what());
                    return false;
                }
            }
            group.pattern = (whole_names ? group.pattern : std::filesystem::path(group.pattern).stem().string()) + ".xye";
        }
    } else {
        const edi::BeamModeEnum beam_mode = base->experiments.front()->effective_beam_mode();
        // The groups stay as the dialog showed them: one kind of file in each, and extensions that tell groups
        // apart stay in the copies' names.
        std::set<std::string> extensions;
        for (const edi::SeriesGroup& group : groups) {
            std::vector<std::string> members;
            members.reserve(group.files.size());
            for (const std::string& file : group.files) members.push_back(QDir(from).filePath(QString::fromStdString(file)).toStdString());
            if (const std::string refusal = edi::mixed_files_refusal(members); !refusal.empty()) {
                error = QString::fromStdString(refusal);
                return false;
            }
            for (const std::string& file : group.files)
                extensions.insert(QString::fromStdString(std::filesystem::path(file).extension().string()).toLower().toStdString());
        }
        names.clear();
        for (const edi::SeriesGroup& group : groups) {
            // The copies of one experiment take the extension of its pattern, as a Joint fit finds its files by it.
            for (const std::string& file : group.files) {
                if (cancelled->load()) {  // dropped: the result is only cleaned up
                    error = tr("The series was cancelled");
                    return false;
                }
                const std::string spelled = spelled_as_pattern(file, group.pattern);
                try {
                    const std::string path = QDir(from).filePath(QString::fromStdString(file)).toStdString();
                    names.push_back(edi::copy_scan_file(path, target.toStdString(), beam_mode, extensions.size() > 1, spelled));
                    chosen[names.back()] = path;
                    // Every copy, not only each group's first, which the template is read from.
                    gsas.bin_counts = gsas.bin_counts || divides_bin_counts(path, beam_mode);
                } catch (const std::exception& problem) {
                    error = QString::fromUtf8(problem.what());
                    return false;
                }
            }
        }
        groups = edi::group_series_files(names);  // a converted file has another name
    }
    from = target;
    declared = relative;
    return true;
}

// Runs on the worker: it has no access to the model.
void ProjectViewModel::prepareSeriesJob(SeriesJob& job, const std::shared_ptr<const edi::Project>& base, const QString& folder,
                                        std::vector<std::string>& names, const std::vector<edi::SeriesBank>& banks, bool copy,
                                        const std::shared_ptr<std::atomic<bool>>& cancelled) {
    auto& next = job.next;
    QString &error = job.error, &left_out = job.left_out;
    auto& produced = job.produced;
    auto& firsts = job.firsts;
    auto& rereads = job.rereads;
    auto& previews = job.previews;
    GsasNotes& gsas = job.gsas;
    // A project of several banks takes the files by detector angle, the files of no bank left out.
    std::vector<edi::SeriesGroup> groups;
    std::map<std::string, std::string> chosen;  // the user's file behind each copy
    try {
        if (banks.empty()) {
            groups = edi::group_series_files(names);
        } else {
            edi::BankSeries found = edi::group_series_by_bank(banks, folder.toStdString(), names);
            groups = std::move(found.groups);
            left_out = unmatched_files_text(found.left_out);
        }
    } catch (const std::exception& problem) {
        error = tr("The files were not loaded: %1").arg(QString::fromUtf8(problem.what()));
        return;
    }
    names.clear();
    for (const edi::SeriesGroup& group : groups) names.insert(names.end(), group.files.begin(), group.files.end());
    if (groups.size() < 2) {
        error = tr("The file names do not split into one pattern per experiment: name each point's files alike, "
                   "the point as the one number that changes");
        return;
    }
    // Copied (edi ADR-0088 point 3, as a scan's): the files go into scans/<name> in the project's folder, or a
    // working folder before the project has one; linked, the series reads the files' own folder.
    QString declared = declared_folder(base->path, folder);
    QString directory, from = folder;
    if (copy && !copySeriesFiles(job, base, banks, cancelled, groups, names, chosen, directory, from, declared)) return;
    next->sequential_fit = edi::SequentialFitConfig{};
    if (copy && next->path.empty()) next->scan_data_root = directory.toStdString();
    try {
        std::vector<std::string> made;
        if (banks.empty()) {
            made = edi::declare_series_of_joint_fits(*next, next->experiments.front()->name,
                                                     declared.toStdString(), groups, "series");
        } else {
            edi::declare_series_on_banks(*next, declared.toStdString(), groups);
            for (const auto& loaded : next->experiments) made.push_back(loaded->name.value());
        }
        // Each experiment shows its first point's pattern; the fit reads every point from the folder.
        std::vector<edi::ItemVec<edi::BraggPdExperiment>::Ptr> held;
        std::vector<bool> detectors;  // ReadPreview::own_detector
        for (std::size_t g = 0; g < next->experiments.size(); ++g) {
            if (g >= made.size()) {
                held.push_back(next->experiments[g]);
                continue;
            }
            const std::string path = (std::filesystem::path(from.toStdString()) / groups[g].files.front()).string();
            // The user's own file gives the detector's angle and calibration too, where it has them.
            const auto own = chosen.find(groups[g].files.front());
            // The first is the experiment itself, as on banks is each: what a fit gave it stays. The others are its copies.
            edi::DatasetBanks over;
            if (g == 0 || !banks.empty())
                over.fitted.emplace(next->experiments[g]->name.value(), edi::fitted_conversion(*base, *base->experiments[g]));
            edi::PlainDataLoad read = edi::experiment_with_plain_data(
                *next->experiments[g], own == chosen.end() ? path : own->second, path, false, over);
            if (const auto& data = next->experiments[g]->data; !banks.empty() && data)
                edi::follow_intensity_unit(read.experiment, *data);
            if (g == 0) gsas.over(read);
            gsas.add(read, QString::fromStdString(std::filesystem::path(own == chosen.end() ? path : own->second).filename().string()));
            detectors.push_back(read.bin_counts);
            held.push_back(std::make_shared<edi::BraggPdExperiment>(std::move(read.experiment)));
        }
        next->experiments.assign(std::move(held));
        next->adopt_experiments();
        edi::clear_fit_result(*next);  // it described the data replaced here
        next->fitting_mode = "single";  // a single fit until the user switches (the owner, 2026-12-19)
        for (std::size_t g = 0; g < made.size() && g < next->experiments.size(); ++g) {
            produced.push_back(g);
            const std::string path = (std::filesystem::path(from.toStdString()) / groups[g].files.front()).string();
            firsts.push_back(path);
            rereads.push_back(fileReread(*next->experiments[g], false, {}));
            auto snapshot = std::make_shared<const edi::BraggPdExperiment>(*next->experiments[g]);
            ReadPreview preview{{path, 0}, std::move(snapshot), {}, {}, false, g < detectors.size() && detectors[g]};
            previewRegions(preview);
            preview.missing = edi::missing_essential_values(*preview.experiment);
            previews.push_back(std::move(preview));
        }
    } catch (const std::exception& problem) {
        error = tr("The series could not be made: %1").arg(QString::fromUtf8(problem.what()));
    }
}

void ProjectViewModel::discardSeriesCopy(const SeriesJob& job) {
    if (!job.freshRoot.isEmpty()) edi::remove_archive_directory(job.freshRoot.toStdString());
    else if (!job.target.isEmpty()) remove_scan_folder(job.target);
}

void ProjectViewModel::finishSeriesLoad(const QPointer<ProjectViewModel>& self, SeriesJob job,
                                        const std::shared_ptr<const edi::Project>& base, quint64 revision, int id, bool copy,
                                        bool on_banks) {
    auto& next = job.next;
    QString &error = job.error, &freshRoot = job.freshRoot, &target = job.target, &left_out = job.left_out;
    auto& produced = job.produced;
    auto& firsts = job.firsts;
    auto& rereads = job.rereads;
    auto& previews = job.previews;
    GsasNotes& gsas = job.gsas;
    if (!self || self->retired_) {
        if (error.isEmpty()) discardSeriesCopy(job);
        return;
    }
    // Every notification below may retire or delete the project: after each, nothing more is published,
    // and a copied folder the project has not taken is removed.
    self->listing_dataset_folder_ = false;
    emit self->listingDatasetFolderChanged();
    if (!self || self->retired_) {
        if (error.isEmpty()) discardSeriesCopy(job);
        return;
    }
    // Cancelled, replaced by a newer load or its experiment removed: a copying load settles as not loaded
    // here, once its folder is gone; dropping one that copies nothing settled it then.
    if (!self->pending_load_ || self->pending_load_->id != id) {
        if (error.isEmpty()) discardSeriesCopy(job);
        if (copy) emit self->dataLoadSettled(id, false);
        return;
    }
    const NewLoad fresh(*self, self->pending_load_->for_new);
    QString refusal = error;
    if (refusal.isEmpty() && self->revision_ != revision) {
        refusal = tr("The project changed while the series was read: load it again");
    }
    // Save As moves the folder a copied series is recorded against; its copies stay in the old one.
    if (refusal.isEmpty() && !target.isEmpty() && self->project_->path != base->path) {
        refusal = tr("The project was saved to another folder while the files were copied, so nothing was "
                     "loaded.\nLoad them again.");
    }
    if (refusal.isEmpty()) {
        // The series through the load's options path (edi ADR-0126): the popup for its experiments, the
        // options on `next` off the GUI thread, then one undoable replacement; the pending load keeps
        // the copied folder, which goes when the load is refused or dropped.
        PendingLoad series = std::move(*self->pending_load_);
        self->pending_load_.reset();
        series.job_copies = false;
        if (!target.isEmpty()) {
            PreparedScan scan;
            scan.directory = QFileInfo(target).absolutePath();
            scan.folder = QFileInfo(target).fileName();
            scan.fresh_root = freshRoot;
            series.copy.scan = scan;
            series.copy.own();  // the worker that wrote it is done
        }
        LoadPlan plan;
        plan.revision = revision;
        plan.path = base->path;
        plan.next = next;
        plan.produced = produced;
        plan.files = firsts;
        plan.rereads = rereads;
        plan.gsas = gsas;
        plan.linked = !copy;
        plan.publish = [self, base, left_out](const LoadPlan& done, const LoadNotes& notes) {
            if (!self || self->retired_) return false;
            const PublicationScope publication(*self);
            QString failed;
            {
                const StepRecorder step(*self, self->loadFootprint(), self->loadExtra());
                failed = self->apply(
                    edi::Edit::replace_project(*self->project_, edi::Project(*done.next)), true);
            }
            if (!self || self->retired_) return false;
            if (!failed.isEmpty()) {
                self->releaseLoadCopy(self->publishing_load_);  // refused, nothing applied: this load's copy goes first
                self->setLastError(failed);
                if (self && !self->retired_) self->announceRefused(failed);
                return false;
            }
            self->syncUndo();
            if (!self || self->retired_) return true;
            self->syncLoadState();
            if (self && !self->retired_) self->noteLoaded(notes, done.gsas);
            if (self && !self->retired_ && !left_out.isEmpty()) emit self->information(left_out);
            return true;
        };
        series.plan = std::move(plan);
        if (on_banks) {
            // The banks keep the model the user made for them: no option starts any of it again.
            LoadChoices choices;
            choices.excluded_regions = choices.background = choices.scale = false;
            self->proceedDataLoad(std::move(series), {}, std::move(choices));
            return;
        }
        series.stored_copy = copy;
        series.previews = std::move(previews);
        self->askOrProceed(std::move(series), {});
        return;
    }
    disconnect(self->pending_load_->watch);
    self->pending_load_.reset();
    emit self->loadingDataChanged();
    if (auto* live = self.data(); live && !live->retired_) live->endLoadWork();
    if (!self || self->retired_) {
        if (error.isEmpty()) discardSeriesCopy(job);
        return;
    }
    if (error.isEmpty()) discardSeriesCopy(job);
    // cppcheck-suppress nullPointerRedundantCheck ; checked again below, after calls that can delete it
    self->setLastError(refusal);
    if (!self || self->retired_) return;
    self->announceLoadRefused(id, refusal);
    if (self && !self->retired_) emit self->dataLoadSettled(id, false);
}

// A linked series reads its folder again at every fit, so the folder may hold no other file of it than `paths`.
QString ProjectViewModel::otherSeriesFiles(const edi::Project& series, const QString& folder, const QStringList& paths) {
    try {
        edi::Project listed(series);
        // Not saved yet it has no folder of its own; the series is given by its whole path.
        if (listed.path.empty() && listed.scan_data_root.empty()) listed.scan_data_root = folder.toStdString();
        for (const std::string& file : edi::scan_data_files(edi::scan_datasets(listed)))
            if (!paths.contains(QDir(folder).filePath(QFileInfo(QString::fromStdString(file)).fileName())))
                return tr("%1 holds other %2files too; copy the chosen ones into the project instead").arg(folder, QString());
    } catch (const std::exception& problem) {
        return QString::fromUtf8(problem.what());
    }
    return {};
}

bool ProjectViewModel::loadSeriesOfJointFits(ExperimentViewModel* experiment, const QList<QUrl>& files, bool copy) {
    const LoadEntry entry(*this, experiment);
    noteRoute([this, target = QPointer(experiment), files, copy] { return loadSeriesOfJointFits(target, files, copy); }, files);
    if (loading_new_ == 0 && heldForShownFit()) return false;
    // A fitting mode the last edit left inapplicable is replaced now, not under this load's read.
    if (!collecting() && analysis_ != nullptr && !retired_) analysis_->settleFittingMode();
    if (loading_new_ == 0) data_join_.clear();  // a folder or a series is its own route, never an addition
    started_load_ = 0;
    const QPointer<ProjectViewModel> self(this);
    if (retired_ || listing_dataset_folder_) return false;
    const auto refuse = [&](const QString& message) {
        setLastError(message);
        if (self && !retired_) announceRefused(message);
        return false;
    };
    const int index = loadIndex(experiment);
    if (index < 0) return refuse(tr("The experiment the data was chosen for is no longer in the project"));
    if (files.isEmpty()) return false;
    if (!mayReplace(experiment, false, files, [this, target = QPointer(experiment), files, copy] {
            loadSeriesOfJointFits(target, files, copy);
        }))
        return false;
    if (const QString refusal = collecting() ? QString() : editReadinessRefusal(false); !refusal.isEmpty()) return refuse(refusal);
    if (loading_new_ > 0 && pending_load_ && !pending_load_->for_new)
        return refuse(tr("Other data is still being loaded: try again once it is done"));
    const std::vector<edi::SeriesBank> banks = seriesBanks();
    if (!banks.empty()) copy = true;  // GSAS files are converted into the project
    if (loadProject().experiments.size() != 1 && banks.empty())
        return refuse(tr("A series of joint fits starts from a project of one experiment, its template, or of one "
                         "time-of-flight experiment for each detector bank"));
    QString folder;
    std::vector<std::string> names;
    QStringList paths;
    for (const QUrl& file : files) {
        if (!file.isLocalFile()) return refuse(QStringLiteral("not a local file: %1").arg(file.toString()));
        const QFileInfo info(file.toLocalFile());
        paths << info.absoluteFilePath();
        if (folder.isEmpty()) folder = info.absolutePath();
        if (info.absolutePath() != folder) return refuse(tr("The files of a series of joint fits come from one folder"));
        names.push_back(info.fileName().toStdString());
    }
    if (filesMustCopy(files)) copy = true;
    // A linked series would hand the fit a GSAS or Bruker file's own records, so its files are converted into the project
    // (ADR-0136, ADR-0141).
    if (std::ranges::any_of(paths, [](const QString& path) { return edi::is_converted_data_file(path.toStdString()); })) copy = true;
    // Grouping, copying every file and reading each experiment's first pattern take as long as the series is large:
    // they run on a worker over a copy of the project, and the result is applied here if nothing changed meanwhile
    // (edi ADR-0089 point 7). Load stays disabled until then.
    // A pending load like every other Load data route's: Cancel, a newer load or removing the experiment drops it and
    // settles it as not loaded, and its result is then only cleaned up; otherwise it settles when applied or refused.
    const bool linked = !copy;
    if (collecting()) copy = false;  // read where they lie: Create copies them
    dropDataLoad();
    if (!self || retired_) return false;
    PendingLoad pending;
    load_serial_ = load_serial_ == std::numeric_limits<int>::max() ? 1 : load_serial_ + 1;
    pending.id = load_serial_;
    pending.text = reading_text(paths);
    pending.chosen.files = paths;
    pending.uploads = WebFiles::heldBy(files);
    const WebUploads uploads = pending.uploads;  // the worker's own: it may still read after the load is dropped
    pending.cancelled = std::make_shared<std::atomic<bool>>(false);
    const int id = pending.id;
    pending.for_new = loading_new_ > 0;
    if (pending.for_new) pending.again = new_->again;
    if (pending.for_new) pending.read_files = std::make_shared<std::vector<edi::DataPlace>>();
    const auto read_files = pending.read_files;
    const auto chosen_files = pending.for_new && new_->creating && new_->data ? new_->data->files : nullptr;
    const auto cancelled = pending.cancelled;
    if (!pending.for_new) pending.watch = connect(experiment, &QObject::destroyed, this, [this, id] {
        if (pending_load_ && pending_load_->id == id) dropDataLoad();
    });
    pending.job_copies = copy;
    pending_load_ = std::move(pending);
    started_load_ = id;
    if (!collecting()) load_timer_.start();
    emit loadingDataChanged();
    if (!self || retired_) return false;
    listing_dataset_folder_ = true;
    emit listingDatasetFolderChanged();
    if (!self || retired_) return false;
    auto base = std::make_shared<const edi::Project>(loadProject());
    const quint64 revision = revision_;
    run_in_background([self, base, revision, folder, names = std::move(names), banks, copy, linked, id, cancelled, uploads, paths, read_files, chosen_files]() mutable {
        SeriesJob job;
        job.next = std::make_shared<edi::Project>(*base);
        job.gsas.experiment = QString::fromStdString(base->experiments.front()->name.value());
        if (read_files) job.error = checkChosenFiles(paths, read_files, chosen_files);
        if (job.error.isEmpty()) prepareSeriesJob(job, base, folder, names, banks, copy, cancelled);
        if (job.error.isEmpty() && read_files && linked) job.error = otherSeriesFiles(*job.next, folder, paths);
        if (!job.error.isEmpty()) discardSeriesCopy(job);
        QMetaObject::invokeMethod(
            QCoreApplication::instance(),
            [self, job, base, revision, id, copy, on_banks = !banks.empty()]() mutable {
                finishSeriesLoad(self, std::move(job), base, revision, id, copy, on_banks);
            },
            Qt::QueuedConnection);
    });
    return true;
}

namespace {
// Makes `next` a scan of the files `pattern` finds in `data_dir`, with `first`, the data of `template_file`, as its one
// experiment.
void make_scan_of(edi::Project& next, edi::BraggPdExperiment&& first, const std::string& data_dir,
                  const std::string& pattern, const std::string& template_file) {
    std::vector<edi::ItemVec<edi::BraggPdExperiment>::Ptr> kept{std::make_shared<edi::BraggPdExperiment>(std::move(first))};
    next.experiments.assign(std::move(kept));
    next.adopt_experiments();
    next.sequential_fit.data_dir = data_dir;
    next.fitting_mode = "single";  // a single fit until the user switches (the owner, 2026-11-04)
    next.sequential_fit.file_pattern = pattern;
    next.sequential_fit.reverse = false;
    next.sequential_fit.template_file = template_file;
}
}  // namespace

// The locals of loadDatasetsNow its routes share, by reference: a route sees what another part wrote (`gsas`, `taken`).
struct ProjectViewModel::DatasetsLoad {
    // cppcheck-suppress-begin uninitMemberVarNoCtor ; its one maker names every member, and most are references
    const QPointer<ProjectViewModel>& self;
    LoadAttempt& attempt;
    const QList<QUrl>& files;
    const QList<CollectionOrigin>& origins;
    const bool copy;
    const bool joining;
    const bool replacing;
    const int index;
    const edi::Project& project;
    const edi::Project& base;
    const edi::BraggPdExperiment& source;
    const QString& entry;
    const QString& webFolder;
    const bool oneFolder;
    const std::optional<edi::nexus::Layout>& series;
    GsasNotes& gsas;
    std::set<std::string>& taken;
    // cppcheck-suppress-end uninitMemberVarNoCtor
    const std::function<bool(const QString&)> refuse;
    const std::function<QString(const QUrl&)> fileName;
    const std::function<QString(edi::PlainDataLoad&, const QUrl&)> linkSource;
    const std::function<void(edi::BraggPdExperiment&)> uniqueName;
    const std::function<bool(edi::Project, std::vector<std::size_t>, std::vector<std::string>, std::function<void()>,
                             std::function<void()>)> stage;
    const std::function<bool(edi::Project, std::vector<std::size_t>, std::vector<std::string>, std::function<void()>,
                             ScanCopy)> stageCopied;
};

// A scan's first file, or the one in place of a scan, goes over the template, which keeps what a fit gave.
static edi::DatasetBanks overTemplate(const edi::Project& project, const edi::BraggPdExperiment& source) {
    edi::DatasetBanks banks;
    banks.fitted.emplace(source.name.value(), edi::fitted_conversion(project, source));
    return banks;
}

// One NeXus file of many patterns as a scan that reads the file in place, linked or copied.
bool ProjectViewModel::linkSeriesFileAsScan(const DatasetsLoad& run, const edi::nexus::Layout& series) {
    const auto& self = run.self;
    auto& attempt = run.attempt;
    const auto& files = run.files;
    const auto& origins = run.origins;
    const bool copy = run.copy;
    const auto& project = run.project;
    const auto& base = run.base;
    const auto& source = run.source;
    const auto& refuse = run.refuse;
    const auto& fileName = run.fileName;
    const auto& stageCopied = run.stageCopied;
    if (base.experiments.size() != 1)
        return refuse(tr("A scan fits one experiment; this project holds %1.\nKeep only the template experiment to "
                         "load a series").arg(base.experiments.size() - (loading_new_ > 0 ? 1 : 0)));
    // Copied into an unsaved project: kept under its working data folder, made now if it has none, as a copied
    // folder scan is; the first save moves it with the project.
    std::string copyRoot = project.path;
    std::string freshRoot;
    if (copy && copyRoot.empty()) {
        copyRoot = project.scan_data_root;
        if (copyRoot.empty()) {
            try {
                freshRoot = edi::fresh_archive_directory("scan-data");
            } catch (const std::exception& problem) {
                return refuse(tr("%1 could not be copied: %2").arg(fileName(files.front()), QString::fromUtf8(problem.what())));
            }
            copyRoot = freshRoot;
        }
    }
    QString scanFolder = QStringLiteral("scans/") + QString::fromStdString(source.name.value());
    if (!copyRoot.empty())
        scanFolder = free_scan_folder(QDir(QString::fromStdString(copyRoot)), QString::fromStdString(source.name.value()));
    // What this load copies belongs to the load until the edit publishing it applies (settleApplied), as a
    // copied scan's folder does: a refusal, a cancellation or a replacement removes it.
    ScanCopy held;
    if (copy) {
        PreparedScan prepared;
        prepared.directory = QString::fromStdString(copyRoot);
        prepared.fresh_root = QString::fromStdString(freshRoot);
        prepared.folder = scanFolder;
        held.scan = prepared;
        held.owned = true;
    }
    edi::Project next(base);
    const std::string path = files.front().toLocalFile().toStdString();
    // What the job linked, taken before the read below takes the job's outcome.
    std::optional<ReadOutcome> linked;
    if (const auto found = preread_.find(path); second_phase_ && found != preread_.end() &&
                                                (found->second.linked || !found->second.link_error.isEmpty())) {
        linked.emplace();
        linked->linked = found->second.linked;
        linked->linked_file = found->second.linked_file;
        linked->link_error = found->second.link_error;
    }
    try {
        attempt.reading(files.front().toLocalFile());
        // Copied or linked, a series is read from its file each time the project is opened.
        if (const std::string refusal = edi::moving_axis_refusal(source, path); !refusal.empty())
            return refuse(QString::fromStdString(refusal));
        auto read = readDataFile(source, path, path, false, overTemplate(base, source));  // the first point
        run.gsas.over(read);
        attempt.read();
        if (copy) {
            // Copied into the project (P11): the file under scans/<name>/, read from there as a local series; a
            // download keeps the digest its link was checked against.
            const std::filesystem::path folder = std::filesystem::path(copyRoot) / scanFolder.toStdString();
            const std::string leaf = std::filesystem::path(path).filename().string();
            if (!make_scan_folder(QDir(QString::fromStdString(copyRoot)), scanFolder))
                throw std::runtime_error(tr("The folder %1 could not be made in the project").arg(scanFolder).toStdString());
            std::error_code error;
            const std::filesystem::path whole = std::filesystem::canonical(path, error);  // the file, not a link to it
            if (!error) crysta::output::copy_new(whole, folder / leaf, crysta::output::CopyFiles::copied, error);
            if (error) throw std::runtime_error(tr("%1 could not be copied into the project").arg(QString::fromStdString(leaf)).toStdString());
            if (!origins.isEmpty()) read.experiment.data_digest = origins.front().digest.toStdString();
            read.experiment.data_path = scanFolder.toStdString() + "/" + leaf;
            if (project.path.empty()) next.scan_data_root = copyRoot;
        } else if (origins.isEmpty()) {
            read.experiment.data_path = declared_folder(project.path, files.front().toLocalFile()).toStdString();
        } else {
            // From the collection or a web address: linked by its entry or address and digest, read from its
            // verified copy in the data cache.
            std::string cached;
            if (linked) {
                if (!linked->link_error.isEmpty()) return refuse(linked->link_error);
                const edi::BraggPdExperiment& link = *linked->linked;
                read.experiment.data_file = link.data_file;
                read.experiment.collection_id = link.collection_id;
                read.experiment.data_digest = link.data_digest;
                read.experiment.data_url = link.data_url;
                read.experiment.data_bytes = link.data_bytes;
                read.experiment.data_blocks = link.data_blocks;
                read.experiment.data_blocks_digest = link.data_blocks_digest;
                cached = linked->linked_file;
            } else if (const QString refusal = link_downloaded_series(read.experiment, origins.front(), path, cached);
                       !refusal.isEmpty()) {
                return refuse(refusal);
            }
            next.linked_series_file = cached;
            next.linked_series_serving = 0;  // read whole
        }
        read.experiment.data_member = series.signal;
        make_scan_of(next, std::move(read.experiment), scanFolder.toStdString(), "*",
                     edi::nexus::point_key(series, 0));
    } catch (const std::exception& problem) {
        return refuse(tr("%1 could not be loaded: %2").arg(fileName(files.front()), QString::fromUtf8(problem.what())));
    }
    const auto count = static_cast<qlonglong>(series.points());
    const QString name = fileName(files.front());
    // The same file loaded again may have grown: the load always lists its datasets anew.
    scan_declaration_.clear();
    scan_series_file_.clear();
    return stageCopied(std::move(next), {0}, {path},
                       [this, self, count, name] {
                           if (self && !retired_)
                               qCInfo(lcApp, "%lld patterns linked as a series from %s", count, qPrintable(name));
                       },
                       std::move(held));
}

// One file in place of the scan the project is.
bool ProjectViewModel::replaceScanByOneFile(const DatasetsLoad& run) {
    const auto& self = run.self;
    auto& attempt = run.attempt;
    const auto& files = run.files;
    const int index = run.index;
    const auto& base = run.base;
    const auto& source = run.source;
    const auto& series = run.series;
    auto& gsas = run.gsas;
    const auto& refuse = run.refuse;
    const auto& fileName = run.fileName;
    const auto& linkSource = run.linkSource;
    const auto& uniqueName = run.uniqueName;
    const auto& stage = run.stage;
    // One file in place of a scan: the template takes its data, as Load data does elsewhere.
    edi::Project next(base);
    std::vector<std::size_t> produced;
    try {
        attempt.reading(files.front().toLocalFile());
        const std::string path = files.front().toLocalFile().toStdString();
        auto read = readDataFile(source, path, path, false, overTemplate(base, source));
        run.gsas.over(read);
        attempt.read();
        gsas.add(read, fileName(files.front()));
        if (const QString refusal = linkSource(read, files.front()); !refusal.isEmpty())
            return refuse(refusal);
        (void)edi::remove_with_names(next, [&] {
            produced = replace_banked_dataset(next, static_cast<std::size_t>(index), read);
            if (produced.empty()) {
                produced.push_back(static_cast<std::size_t>(index));
                names_follow(next, static_cast<std::size_t>(index), read.experiment.name.value());
                std::vector<edi::ItemVec<edi::BraggPdExperiment>::Ptr> held(next.experiments.begin(), next.experiments.end());
                held[static_cast<std::size_t>(index)] = std::make_shared<edi::BraggPdExperiment>(std::move(read.experiment));
                for (auto& more : read.more) {
                    uniqueName(more);
                    produced.push_back(held.size());
                    held.push_back(std::make_shared<edi::BraggPdExperiment>(std::move(more)));
                }
                next.experiments.assign(std::move(held));
                next.adopt_experiments();
            }
        });
        next.fitting_mode = "single";  // a single fit until the user switches (the owner, 2026-12-19)
    } catch (const std::exception& problem) {
        return refuse(tr("%1 could not be loaded: %2").arg(fileName(files.front()), QString::fromUtf8(problem.what())));
    }
    const std::size_t patterns = series ? series->points() : 1;
    // Named from what the load produced: a bank's blocks may have become one, so the old position is not it.
    if (produced.empty() || produced.front() >= next.experiments.size())
        return refuse(tr("%1 could not be loaded: the data was not placed").arg(fileName(files.front())));
    const QString loaded = QString::fromStdString(next.experiments[produced.front()]->name.value());
    return stage(std::move(next), produced, {files.front().toLocalFile().toStdString()},
                 [this, self, patterns, loaded, name = fileName(files.front())] {
                     qCInfo(lcApp, "a scan replaced by one dataset");
                     if (self && patterns > 1) noteFirstPattern(name, patterns, loaded);
                 }, nullptr);
}

// Each file as an experiment of its own: beside the template of a scan they replace, or added to the project.
bool ProjectViewModel::loadFilesAsExperiments(const DatasetsLoad& run) {
    const auto& self = run.self;
    auto& attempt = run.attempt;
    const auto& files = run.files;
    const bool copy = run.copy;
    const bool joining = run.joining;
    const bool replacing = run.replacing;
    const int index = run.index;
    const auto& project = run.project;
    const auto& base = run.base;
    const auto& source = run.source;
    auto& gsas = run.gsas;
    auto& taken = run.taken;
    const auto& refuse = run.refuse;
    const auto& fileName = run.fileName;
    const auto& linkSource = run.linkSource;
    const auto& uniqueName = run.uniqueName;
    const auto& stage = run.stage;
    // One experiment per file, its setup the selected experiment's, its name the file's (unique in the project).
    std::vector<edi::BraggPdExperiment> batch;
    std::vector<edi::ExperimentDataset> members;
    std::optional<std::string> owner;
    if (joining && !replacing) {
        const auto groups = edi::experiment_groups(base);
        const auto& group = groups.at(static_cast<std::size_t>(
            edi::experiment_group_of(groups, static_cast<std::size_t>(index))));
        owner = group.name;
        if (group.blocks.size() == 1 && !group.datasets.front().banked)
            members.push_back(loaded_member(source.name.value(), *owner));
        for (const auto& dataset : group.datasets) taken.insert(folded_name(dataset.name));
    }
    std::vector<std::string> sources;  // each batch entry's file, for the load's options (edi ADR-0126)
    const edi::DatasetBanks banks = edi::dataset_banks(base, source, true);
    for (const QUrl& file : files) {
        edi::PlainDataLoad read;
        try {
            attempt.reading(file.toLocalFile());
            const std::string path = file.toLocalFile().toStdString();
            read = readDataFile(edi::experiment_copy(base, source), path, path, true, banks);
            attempt.read();
        } catch (const std::exception& problem) {
            return refuse(tr("%1 could not be loaded: %2").arg(fileName(file), QString::fromUtf8(problem.what())));
        }
        if (const QString refusal = linkSource(read, file); !refusal.isEmpty())
            return refuse(refusal);
        gsas.add(read, fileName(file));
        const std::string dataset = read.banked_dataset ? reserve_experiment_name(taken, *read.banked_dataset) : std::string{};
        const auto add = [&](edi::BraggPdExperiment& block) {
            uniqueName(block);
            if (owner || read.banked_dataset)
                members.push_back(loaded_member(block.name.value(), owner.value_or(dataset), dataset));
            batch.push_back(std::move(block));
            sources.push_back(file.toLocalFile().toStdString());
        };
        add(read.experiment);
        for (auto& more : read.more) add(more);
    }
    const int count = static_cast<int>(files.size());
    if (replacing) {
        // The scan's template stays as the first experiment, the files join it, and Analysis starts in
        // Single (the owner, 2026-12-19).
        edi::Project next(base);
        std::vector<edi::ItemVec<edi::BraggPdExperiment>::Ptr> held;
        held.reserve(next.experiments.size() + batch.size());
        for (std::size_t i = 0; i < next.experiments.size(); ++i) held.push_back(next.experiments[i]);
        for (auto& bank : batch) held.push_back(std::make_shared<edi::BraggPdExperiment>(std::move(bank)));
        next.experiments.assign(std::move(held));
        for (const auto& member : members) next.experiment_datasets.push_back(member);
        next.adopt_experiments();
        next.fitting_mode = "single";
        std::vector<std::size_t> produced;
        for (std::size_t i = base.experiments.size(); i < next.experiments.size(); ++i) produced.push_back(i);
        return stage(std::move(next), produced, sources,
                     [this, self, count] {
                         if (!self || retired_) return;
                         setCurrentExperimentIndex(static_cast<int>(experiment_models_.size()) - 1);
                         if (self && !retired_) qCInfo(lcApp, "a scan replaced by %d datasets as experiments", count);
                     },
                     nullptr);
    }
    // The new experiments on a copy of the project (edi ADR-0126): the options there, the addition as one edit
    // whose undo removes them.
    LoadPlan plan;
    plan.revision = revision_;
    plan.next = std::make_shared<edi::Project>(project);
    try {
        std::vector<edi::ItemVec<edi::BraggPdExperiment>::Ptr> held(plan.next->experiments.begin(),
                                                                    plan.next->experiments.end());
        // The project a new experiment loads into holds it already: its files' experiments come in its place.
        if (loading_new_ > 0) held.erase(held.begin() + index);
        for (auto& bank : batch) {
            held.push_back(std::make_shared<edi::BraggPdExperiment>(std::move(bank)));
            plan.produced.push_back(held.size() - 1);
        }
        plan.next->experiments.assign(std::move(held));
        for (const auto& member : members) plan.next->experiment_datasets.push_back(member);
        plan.next->adopt_experiments();
    } catch (const std::exception& problem) {
        return refuse(QString::fromUtf8(problem.what()));
    }
    plan.rereads.assign(sources.size(), fileReread(edi::experiment_copy(base, source), true, banks));
    plan.files = std::move(sources);
    plan.gsas = gsas;
    plan.linked = !copy;
    plan.first_data = true;
    plan.publish = [this, self, refuse, count, members = std::move(members)](const LoadPlan& done, const LoadNotes& notes) {
        edi::Project& live = *project_;
        std::vector<edi::BraggPdExperiment> prepared;
        for (const std::size_t at : done.produced)
            if (at < done.next->experiments.size()) prepared.emplace_back(*done.next->experiments[at]);
        std::shared_ptr<StepExtra> added_extra = loadExtra();
        if (!added_extra) {
            added_extra = std::make_shared<StepExtra>();
            added_extra->shown_experiment = currentExperimentIndex();
        }
        const StepRecorder step(*this, loadFootprint(), std::move(added_extra));
        QString error;
        try {
            error = apply(edi::Edit::add_experiments(live, std::move(prepared), members), true);
        } catch (const std::exception& problem) {
            error = QString::fromUtf8(problem.what());
        }
        if (!self || retired_) return false;
        if (!error.isEmpty()) return refuse(error);
        syncLoadState();
        // Analysis starts in Single after a load (the owner, 2026-12-19), while the step is open, so one Undo gives
        // both back.
        const bool switches = analysis_ != nullptr && edi::effective_fitting_mode(live) != "single";
        syncUndo();
        noteLoaded(notes, done.gsas);
        if (!self || retired_) return true;
        setCurrentExperimentIndex(static_cast<int>(experiment_models_.size()) -
                                  static_cast<int>(done.produced.size()));
        if (switches) analysis_->setFittingMode(QStringLiteral("single"));
        qCInfo(lcApp, "%d datasets loaded as experiments", count);
        return true;
    };
    return stageLoadPlan(std::move(plan));
}

// Every file from one collection entry of several files (a folder's row): a linked scan of them keeps the whole entry.
static bool from_one_entry(const QList<QUrl>& files, const QList<CollectionOrigin>& origins) {
    return files.size() > 1 && origins.size() == files.size() && !origins.front().id.isEmpty() &&
           std::ranges::all_of(origins, [&entry = origins.front().id](const CollectionOrigin& origin) {
               return origin.id == entry && origin.url.isEmpty() && edi::online::is_digest(origin.digest.toStdString());
           });
}

// Every file of one web folder's row: linked, they are a scan of that folder's address.
static bool from_one_web_folder(const QList<QUrl>& files, const QList<CollectionOrigin>& origins) {
    return files.size() > 1 && origins.size() == files.size() && !origins.front().folder.isEmpty() &&
           std::ranges::all_of(origins, [&folder = origins.front().folder](const CollectionOrigin& origin) {
               return origin.folder == folder && origin.id.isEmpty();
           });
}

// The file a scan takes as its template: the first by name.
static QString first_by_name(const QList<QUrl>& files) {
    const auto name = [](const QUrl& file) { return QFileInfo(file.toLocalFile()).fileName().toStdString(); };
    return std::ranges::min(files, {}, name).toLocalFile();
}

// The files of one collection entry or web folder linked as a scan.
bool ProjectViewModel::linkEntryAsScan(const DatasetsLoad& run) {
    const auto& self = run.self;
    auto& attempt = run.attempt;
    const auto& files = run.files;
    const auto& origins = run.origins;
    const auto& project = run.project;
    const auto& base = run.base;
    const auto& source = run.source;
    const auto& entry = run.entry;
    const auto& webFolder = run.webFolder;
    const bool oneFolder = run.oneFolder;
    const auto& refuse = run.refuse;
    const auto& fileName = run.fileName;
    const auto& stage = run.stage;
    // One collection entry's files, linked whole (ADR-0130): the template experiment keeps the entry, the number
    // of files, their total size and the digest of their file list; the files stay in the data cache, the folder
    // a fit reads, and the saved folder name is only where the project would hold them.
    std::vector<edi::online::ListedFile> members;
    std::map<std::string, std::string> downloaded;
    std::uint64_t total = 0;
    for (qsizetype i = 0; i < files.size(); ++i) {
        const std::string path = files.at(i).toLocalFile().toStdString();
        std::error_code size_error;
        const auto bytes = std::filesystem::file_size(path, size_error);
        if (size_error) return refuse(tr("%1 could not be read").arg(fileName(files.at(i))));
        const std::string name = fileName(files.at(i)).toStdString();
        std::string digest = origins.at(i).digest.toLower().toStdString();
        if (!edi::online::is_digest(digest)) {
            // A web folder's listing gave none: the downloaded file's own, which the saved list then checks.
            try {
                digest = edi::online::file_sha256(path);
            } catch (const std::exception&) {
                return refuse(tr("%1 could not be read").arg(fileName(files.at(i))));
            }
        }
        members.push_back({name, digest, static_cast<long long>(bytes)});
        downloaded[name] = path;
        total += bytes;
    }
    edi::online::DataLink link;
    std::string folder;
    std::shared_ptr<const void> folderHold;  // keeps the view `folder` names
    try {
        edi::online::sort_file_list(members);
        if (oneFolder)
            link.url = webFolder.toStdString();
        else
            link.collection_id = entry.toStdString();
        link.digest = edi::online::file_list_digest(members);
        link.bytes = static_cast<long long>(total);
        link.file_count = static_cast<long long>(members.size());
        folder = edi::online::keep_fetched_files(link, members, [&downloaded](const edi::online::ListedFile& member) {
            edi::online::MemberReply reply;
            std::ifstream in(downloaded.at(member.name), std::ios::binary);
            reply.bytes.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
            reply.ok = in.good() || in.eof();
            if (!reply.ok) reply.error = "it could not be read";
            return reply;
        });
        // The scan reads a private view of exactly the kept, checked members.
        edi::online::VerifiedView view = edi::online::verified_view(link, folder);
        folder = std::move(view.path);
        folderHold = std::move(view.lease);
    } catch (const std::exception& problem) {
        return refuse(tr("The files of %1 could not be kept in the data cache: %2")
                          .arg(oneFolder ? webFolder : entry, QString::fromUtf8(problem.what())));
    }
    QString scanFolder = QStringLiteral("scans/") + QString::fromStdString(source.name.value());
    if (!project.path.empty())
        scanFolder = free_scan_folder(QDir(QString::fromStdString(project.path)), QString::fromStdString(source.name.value()));
    edi::Project next(base);
    // The download the first phase read, so that its read and the popup's answers are found again.
    const std::string first = first_by_name(files).toStdString();
    try {
        attempt.reading(QString::fromStdString(first));
        auto read = readDataFile(source, first, first, false, overTemplate(base, source));
        run.gsas.over(read);
        attempt.read();
        read.experiment.collection_id = link.collection_id;
        read.experiment.data_url = link.url;
        read.experiment.data_digest = link.digest;
        read.experiment.data_bytes = total;
        read.experiment.data_file_count = members.size();
        make_scan_of(next, std::move(read.experiment), scanFolder.toStdString(), "*", members.front().name);
        next.linked_scan_folder = folder;
        next.linked_scan_folder_hold = folderHold;
    } catch (const std::exception& problem) {
        return refuse(tr("%1 could not be loaded: %2").arg(QString::fromStdString(members.front().name), QString::fromUtf8(problem.what())));
    }
    const int count = static_cast<int>(files.size());
    // The download goes in time: a Redo reads the data from the kept copy.
    const std::string kept = (std::filesystem::path(folder) / members.front().name).string();
    return stage(std::move(next), {0}, {first},
                 [this, self, count, entry, kept, again = fileReread(source, false, {})] {
                     if (self && !retired_) noteDataPlace(*project_->experiments.front(), kept, again);
                     emit pendingCollectionDataChanged();
                     if (self && !retired_) qCInfo(lcApp, "%d datasets linked as a scan from %s", count, qPrintable(entry));
                 },
                 nullptr);
}

// The files linked as a scan of the folder on this computer that holds them.
bool ProjectViewModel::linkFolderAsScan(const DatasetsLoad& run) {
    const auto& self = run.self;
    auto& attempt = run.attempt;
    const auto& files = run.files;
    const auto& origins = run.origins;
    const auto& project = run.project;
    const auto& base = run.base;
    const auto& source = run.source;
    const auto& refuse = run.refuse;
    const auto& stage = run.stage;
    // Files from several collection entries or web addresses arrive in a download folder: a scan of them can
    // only copy them (a scan links one folder, or one whole entry).
    if (!origins.isEmpty())
        return refuse(tr("A scan links one whole data collection entry; these files come from several entries or "
                         "addresses: choose Copy data into the project"));
    const QString parent = QFileInfo(files.front().toLocalFile()).absolutePath();
    QStringList names;
    for (const QUrl& file : files) {
        const QFileInfo info(file.toLocalFile());
        if (info.absolutePath() != parent) return refuse(tr("Linked files must sit in one folder; copy them into the project instead"));
        names.append(info.fileName());
    }
    names.sort();
    const QString suffix = QFileInfo(names.front()).suffix();
    const bool oneSuffix = !suffix.isEmpty() && std::all_of(names.begin(), names.end(), [&](const QString& n) { return QFileInfo(n).suffix().compare(suffix, Qt::CaseInsensitive) == 0; });
    const QString pattern = oneSuffix ? QStringLiteral("*.") + suffix : QStringLiteral("*");
    QStringList held = QDir(parent).entryList(QStringList{pattern}, QDir::Files, QDir::Name);  // whatever the extension's case
    held.sort();
    if (held != names)
        return refuse(tr("%1 holds other %2files too; copy the chosen ones into the project instead").arg(parent, oneSuffix ? QStringLiteral(".") + suffix + QLatin1Char(' ') : QString()));
    edi::Project next(base);
    const std::string first = QDir(parent).filePath(names.front()).toStdString();
    try {
        attempt.reading(QDir(parent).filePath(names.front()));
        auto read = readDataFile(source, first, first, false, overTemplate(base, source));
        run.gsas.over(read);
        attempt.read();
        make_scan_of(next, std::move(read.experiment), declared_folder(project.path, parent).toStdString(), pattern.toStdString(),
                     names.front().toStdString());
    } catch (const std::exception& problem) {
        return refuse(tr("%1 could not be loaded: %2").arg(names.front(), QString::fromUtf8(problem.what())));
    }
    const int count = static_cast<int>(files.size());
    return stage(std::move(next), {0}, {first},
                 [this, self, count, parent] {
                     emit missingDataFolderChanged();
                     if (self && !retired_) qCInfo(lcApp, "%d datasets linked as a scan in %s", count, qPrintable(parent));
                 },
                 nullptr);
}

// The files copied into the project as a scan.
bool ProjectViewModel::copyFilesAsScan(const DatasetsLoad& run) {
    auto& attempt = run.attempt;
    const auto& files = run.files;
    const auto& project = run.project;
    const auto& base = run.base;
    const auto& source = run.source;
    auto& gsas = run.gsas;
    const auto& refuse = run.refuse;
    const auto& fileName = run.fileName;
    const auto& stageCopied = run.stageCopied;
    // Copied into the project. The folder may already be made and filled by the first phase's job (prepared_scan_);
    // a synchronous call makes and fills it here.
    const std::optional<PreparedScan> prepared = prepared_scan_;
    QString directory = prepared ? prepared->directory
                                 : QString::fromStdString(project.path.empty() ? project.scan_data_root : project.path);
    QString freshRoot = prepared ? prepared->fresh_root : QString();
    if (directory.isEmpty()) {
        try {
            freshRoot = QString::fromStdString(edi::fresh_archive_directory("scan-data"));
            directory = freshRoot;
        } catch (const std::exception& error) {
            return refuse(tr("A working folder for the datasets could not be made: %1").arg(QString::fromUtf8(error.what())));
        }
    }
    if (!QFileInfo(directory).isDir()) return refuse(tr("The project's data folder is unavailable"));
    const QDir root(directory);
    const QString folder =
        prepared ? prepared->folder : free_scan_folder(root, QString::fromStdString(source.name.value()));
    const QString target = root.filePath(folder);
    // A copy made here is this load's (stageCopied); one the first phase's job made is held by the pending load.
    ScanCopy held;
    if (!prepared) {
        held.scan = PreparedScan{directory, freshRoot, folder};
        held.owned = true;
    }
    // Save As can give the project another folder while the job copies: the scan is recorded relative to the folder
    // the project resolves it in, so that has to be the folder holding the copies.
    if (prepared && !project.path.empty() &&
        QDir(QString::fromStdString(project.path)).canonicalPath() != root.canonicalPath()) {
        return refuse(tr("The project was saved to another folder while the files were copied, so nothing was loaded.\n"
                         "Load them again."));
    }
    if (!prepared && !make_scan_folder(root, folder)) {
        return refuse(tr("The folder %1 could not be made in the project").arg(folder));
    }
    QStringList names = prepared ? prepared->names : QStringList();
    bool converted = prepared && prepared->bin_counts;
    if (!prepared) {
        try {
            for (const QUrl& file : files) {
                const std::string path = file.toLocalFile().toStdString();
                names.append(QString::fromStdString(edi::copy_scan_file(path, target.toStdString(), source.effective_beam_mode())));
                converted = converted || divides_bin_counts(path, source.effective_beam_mode());
            }
        } catch (const std::exception& problem) {
            return refuse(QString::fromUtf8(problem.what()));
        }
    }
    if (names.size() != files.size()) return refuse(tr("The files could not be copied into the project"));
    edi::Project next(base);
    const std::string first = QDir(target).filePath(names.front()).toStdString();
    const std::string own_file = files.front().toLocalFile().toStdString();
    try {
        // The template holds the first dataset's data; the scan lists every file of its folder, in name order. The
        // copy goes when the scan is refused, so the user's own file is the one recorded.
        attempt.reading(files.front().toLocalFile());
        auto read = second_phase_ ? readDataFile(source, first, first, false, overTemplate(base, source))
                                  : edi::experiment_with_plain_data(source, own_file, first, false, overTemplate(base, source));
        run.gsas.over(read);
        attempt.read();
        gsas.add(read, fileName(files.front()));
        gsas.bin_counts = gsas.bin_counts || converted;
        make_scan_of(next, std::move(read.experiment), folder.toStdString(), "*", names.front().toStdString());
        if (next.path.empty()) next.scan_data_root = directory.toStdString();
    } catch (const std::exception& problem) {
        return refuse(tr("%1 could not be loaded: %2").arg(names.front(), QString::fromUtf8(problem.what())));
    }
    const int count = static_cast<int>(files.size());
    return stageCopied(std::move(next), {0}, {first},
                       [count, folder] { qCInfo(lcApp, "%d datasets loaded as a scan in %s", count, qPrintable(folder)); },
                       std::move(held));
}

// The replacement as a plan (edi ADR-0126): the options on `next` off the GUI thread, then one undoable change.
// `after` runs once it is published; `on_refused` when it is not (a copied scan's folder goes).
bool ProjectViewModel::stageReplacement(edi::Project next, std::vector<std::size_t> produced,
                                        std::vector<std::string> sources, std::function<void()> after,
                                        std::function<void()> on_refused,
                                        const std::function<bool(const QString&)>& refuse, const GsasNotes& gsas,
                                        bool copy, const edi::BraggPdExperiment& source, std::vector<Reread> rereads) {
    const QPointer<ProjectViewModel> self(this);
    LoadPlan plan;
    plan.revision = revision_;
    plan.next = std::make_shared<edi::Project>(std::move(next));
    plan.produced = std::move(produced);
    plan.files = std::move(sources);
    // Read as the routes read their first file; a place that does not give the data back is not kept.
    if (rereads.empty()) rereads.assign(plan.produced.size(), fileReread(source, false, {}));
    plan.rereads = std::move(rereads);
    plan.gsas = gsas;
    plan.linked = !copy;
    plan.publish = [this, self, refuse, after = std::move(after), on_refused = std::move(on_refused)](
                       const LoadPlan& done, const LoadNotes& notes) {
        edi::Project& live = *project_;
        const StepRecorder step(*this, loadFootprint(), loadExtra());
        const QString error = apply(edi::Edit::replace_project(live, edi::Project(*done.next)), true);
        if (!self || retired_) return false;
        if (!error.isEmpty()) {
            if (on_refused) on_refused();
            return refuse(error);
        }
        syncUndo();
        if (!self || retired_) return true;
        syncLoadState();
        noteLoaded(notes, done.gsas);
        if (self && !retired_ && after) after();
        return true;
    };
    return stageLoadPlan(std::move(plan));
}

bool ProjectViewModel::loadDatasetsNow(ExperimentViewModel* experiment, const QList<QUrl>& files, bool asScan,
                                       bool copy, const QList<CollectionOrigin>& origins, bool joining,
                                       bool firstPattern) {
    if (!collecting() && analysis_ != nullptr && !retired_) analysis_->settleFittingMode();  // not under this load's read
    LoadAttempt attempt(this);  // a refusal while it lasts attaches only this load's failed file (takeRefusedFile)
    const PublicationScope publication(*this);
    const QPointer<ProjectViewModel> self(this);
    // The staged attempt this call is the second phase of, 0 for a first phase; a load started while it runs gets 0.
    const int own = std::exchange(staging_load_, 0);
    if (retired_) return false;
    const auto refuse = [this, self, own](const QString& message) {
        if (!self || retired_) return false;
        releaseLoadCopy(own);  // this load's own refusal: a copy it still holds goes first
        setLastError(message);
        if (self && !retired_) announceRefused(message);
        return false;
    };
    const int index = loadIndex(experiment);
    if (index < 0) return refuse(tr("The experiment the data was chosen for is no longer in the project"));
    if (files.isEmpty()) return false;
    for (const QUrl& file : files)
        if (!file.isLocalFile()) return refuse(QStringLiteral("not a local file: %1").arg(file.toString()));
    if (const QString refusal = collecting() ? QString() : editReadinessRefusal(false); !refusal.isEmpty()) return refuse(refusal);
    // A project that is a scan already has its scan replaced (the owner, 2026-11-04). Everything is built from a copy
    // without the scan and published as one change once every file has been read: a refusal leaves the scan as it
    // was, and one Undo brings it back.
    const edi::Project& project = loadProject();
    const bool replacing = project.sequential_fit.declared();
    edi::Project base(project);
    if (replacing) {
        base.sequential_fit = edi::SequentialFitConfig{};
        base.fitting_mode.clear();
        edi::clear_fit_result(base);  // it described the data replaced here
    }
    const edi::BraggPdExperiment& source = *base.experiments[static_cast<std::size_t>(index)];
    const auto fileName = [](const QUrl& url) { return QFileInfo(url.toLocalFile()).fileName(); };
    const QString entry = origins.isEmpty() ? QString() : origins.front().id;
    const bool oneEntry = from_one_entry(files, origins);
    const QString webFolder = origins.isEmpty() ? QString() : origins.front().folder;
    const bool oneFolder = from_one_web_folder(files, origins);
    GsasNotes gsas;  // of the files read so far
    gsas.experiment = QString::fromStdString(source.name.value());
    const auto stage = [this, refuse, &gsas, copy, &source](edi::Project next, std::vector<std::size_t> produced,
                                                            std::vector<std::string> sources, std::function<void()> after,
                                                            std::function<void()> on_refused) {
        // Each of these routes gives the experiment other data: a fit describes the data it was made on.
        edi::clear_fit_result(next);
        return stageReplacement(std::move(next), std::move(produced), std::move(sources), std::move(after),
                                std::move(on_refused), refuse, gsas, copy, source);
    };
    // A plan with a copy this call made (a series or a scan copied into the project): the copy is the load's until the
    // edit publishing the plan applies (settleApplied), so a refusal, a cancellation, a replacement or a failure before
    // that edit removes it, and nothing after that edit can.
    const auto stageCopied = [this, self, own, &stage, &refuse](edi::Project next, std::vector<std::size_t> produced,
                                                       std::vector<std::string> sources, std::function<void()> after,
                                                       ScanCopy held) {
        if (own != 0) {
            // The second phase: the copy rides with this load's plan to its publication.
            if (held.scan) settling_loads_[own].copy = std::move(held);
            return stage(std::move(next), std::move(produced), std::move(sources), std::move(after), nullptr);
        }
        if (loading_new_ > 0) {
            if (new_) new_->copy = std::move(held);
            return stage(std::move(next), std::move(produced), std::move(sources), std::move(after), nullptr);
        }
        // A load started while another is staged would stage its plan in that load's place.
        if (second_phase_) return refuse(tr("Another load is being prepared.\nLoad this data again when it is done."));
        // Published in this call: under a receipt of its own, so the applying edit hands the copy over.
        load_serial_ = load_serial_ == std::numeric_limits<int>::max() ? 1 : load_serial_ + 1;
        const int receipt = load_serial_;
        settling_loads_[receipt].copy = std::move(held);
        const int outer = std::exchange(publishing_load_, receipt);
        const auto settle = qScopeGuard([this, self, receipt, outer] {
            if (!self) return;
            publishing_load_ = outer;
            const auto found = settling_loads_.find(receipt);
            if (found == settling_loads_.end()) return;
            SettlingLoad settled = std::move(found->second);
            settling_loads_.erase(found);
            if (settled.applied) settled.copy.transfer();
            else settled.copy.release();
        });
        return stage(std::move(next), std::move(produced), std::move(sources), std::move(after), nullptr);
    };
    // Where each experiment's data comes from, one decision for every route (edi ADR-0069): copied, the data is held;
    // linked, a file keeps its place and a collection's file its entry and digest, a powder pattern and a single
    // crystal's reflections alike. A link names a whole file, so a file split into blocks has to be copied.
    const auto linkSource = [&](edi::PlainDataLoad& read, const QUrl& file) -> QString {
        if (copy) return {};
        if (read.banked_dataset)
            return tr("%1 holds several detector banks: choose Copy data into the project to load them")
                .arg(QFileInfo(file.toLocalFile()).fileName());
        if (!read.more.empty())
            return tr("%1 holds several datasets: choose Copy data into the project to load them")
                .arg(QFileInfo(file.toLocalFile()).fileName());
        if (const std::string refusal = edi::linked_data_refusal(read.experiment, file.toLocalFile().toStdString()); !refusal.empty())
            return QString::fromStdString(refusal);
        const qsizetype at = files.indexOf(file);
        const CollectionOrigin origin = at >= 0 && at < origins.size() ? origins.at(at) : CollectionOrigin{};
        if (!origin.id.isEmpty() || !origin.url.isEmpty())
            return link_downloaded(read.experiment, origin, file.toLocalFile().toStdString());
        read.experiment.data_path = declared_folder(project.path, file.toLocalFile()).toStdString();
        return {};
    };
    // A file holding several datasets (a FullProf reflection file's codes) gives one experiment each, every one kept.
    std::set<std::string> taken;
    for (const auto& held : base.experiments) taken.insert(edi::KeyTraits<edi::BraggPdExperiment>::canonical(held->name));
    // An experiment of several datasets is saved under its own name too (ADR-0134).
    for (const auto& member : base.experiment_datasets)
        taken.insert(edi::KeyTraits<edi::BraggPdExperiment>::canonical(member->experiment_id.value()));
    const auto uniqueName = [&taken](edi::BraggPdExperiment& bank) {
        bank.name = reserve_experiment_name(taken, bank.name.value());
    };
    // One NeXus file holding a series of patterns (a 2-D signal): one experiment whose scan reads the file's rows in
    // place, linked by its path and the dataset (ADR-0130). Its template is the first point.
    const std::optional<edi::nexus::Layout> series =
        files.size() == 1 && origins.size() <= 1 ? seriesLayout(files.front().toLocalFile().toStdString()) : std::nullopt;
    const DatasetsLoad run{.self = self, .attempt = attempt, .files = files, .origins = origins, .copy = copy,
                           .joining = joining, .replacing = replacing, .index = index, .project = project, .base = base,
                           .source = source, .entry = entry, .webFolder = webFolder, .oneFolder = oneFolder,
                           .series = series, .gsas = gsas, .taken = taken, .refuse = refuse, .fileName = fileName,
                           .linkSource = linkSource, .uniqueName = uniqueName, .stage = stage, .stageCopied = stageCopied};
    if (series && !firstPattern) return linkSeriesFileAsScan(run, *series);
    if (replacing && files.size() == 1 && !asScan) return replaceScanByOneFile(run);
    if (!asScan) return loadFilesAsExperiments(run);
    // One experiment with a scan. Copied: the files go into scans/<name> in the project's folder. Linked (ADR-0069):
    // the scan reads the files' own folder, which must hold them alone or all of them under one extension.
    if (base.experiments.size() != 1)
        return refuse(tr("A scan fits one experiment; this project holds %1.\nLoad the files as separate experiments, or "
                         "keep only the template experiment").arg(base.experiments.size() - (loading_new_ > 0 ? 1 : 0)));
    if (!copy && (oneEntry || oneFolder) && origins.front().partial)
        return refuse(tr("%1 holds files that were left out, so a scan cannot link it: choose Copy data into the project")
                          .arg(oneFolder ? webFolder : entry));
    if (!copy && (oneEntry || oneFolder)) return linkEntryAsScan(run);
    if (!copy) return linkFolderAsScan(run);
    return copyFilesAsScan(run);
}

bool ProjectViewModel::canCreateExperiment() const {
    // A scan project holds its one template experiment (edi::Edit refuses another).
    return !(project_->sequential_fit.declared() && !project_->experiments.empty());
}

std::string ProjectViewModel::freeExperimentName() const {
    const edi::Project& project = *project_;
    std::string name;
    for (int n = 1; name.empty(); ++n) {
        const std::string candidate = "experiment" + std::to_string(n);
        const bool held = std::any_of(project.experiments.begin(), project.experiments.end(), [&candidate](const auto& item) {
            return folded_name(edi::KeyTraits<edi::BraggPdExperiment>::canonical(item->name)) == candidate;
        });
        const bool grouped = std::ranges::any_of(project.experiment_datasets, [&candidate](const auto& member) {
            return folded_name(member->experiment_id.value()) == candidate;
        });
        if (!held && !grouped) name = candidate;
    }
    return name;
}

void ProjectViewModel::ensureNewExperimentOptions() {
    if (new_experiment_sample_form_options_ != nullptr) return;
    new_experiment_sample_form_options_ = new OptionListModel(this);
    new_experiment_beam_mode_options_ = new OptionListModel(this);
    new_experiment_radiation_probe_options_ = new OptionListModel(this);
    new_experiment_scattering_type_options_ = new OptionListModel(this);
    new_experiment_dimensionality_options_ = new OptionListModel(this);
    new_experiment_polarisation_options_ = new OptionListModel(this);
    for (const auto& [options, uid] : {std::pair{new_experiment_dimensionality_options_, "experiment_type.dimensionality"},
                                       std::pair{new_experiment_polarisation_options_, "experiment_type.polarisation"},
                                       std::pair{new_experiment_sample_form_options_, "experiment_type.sample_form"},
                                       std::pair{new_experiment_beam_mode_options_, "experiment_type.beam_mode"},
                                       std::pair{new_experiment_radiation_probe_options_, "experiment_type.radiation_probe"},
                                       std::pair{new_experiment_scattering_type_options_, "experiment_type.scattering_type"}}) {
        std::vector<std::string> tokens;
        for (const edi::DisplayOption& option : edi::options(uid)) tokens.push_back(option.token);
        options->setItemOptions(uid, tokens);
    }
}

QString ProjectViewModel::newExperimentSampleFormToken() const { return QString::fromStdString(new_experiment_type_.sample_form); }
QString ProjectViewModel::newExperimentBeamModeToken() const { return QString::fromStdString(new_experiment_type_.beam_mode); }
QString ProjectViewModel::newExperimentRadiationProbeToken() const { return QString::fromStdString(new_experiment_type_.radiation_probe); }
namespace {
QString first_option(const char* uid) {
    const auto options = edi::options(uid);
    return options.empty() ? QString() : QString::fromStdString(options.front().token);
}
}  // namespace

QString ProjectViewModel::newExperimentDimensionalityToken() const { return first_option("experiment_type.dimensionality"); }
QString ProjectViewModel::newExperimentPolarisationToken() const { return first_option("experiment_type.polarisation"); }
QString ProjectViewModel::newExperimentScatteringTypeToken() const { return QString::fromStdString(new_experiment_type_.scattering_type); }

bool ProjectViewModel::setNewExperimentType(const QString& axis, const QString& token) {
    // Its files were read for the type it has.
    if (new_ && (new_->instrument || new_->data || newExperimentWaiting() || (pending_load_ && pending_load_->for_new))) return false;
    setLastError({});  // the selector shows it as this choice's refusal: not one an earlier file left
    edi::ExperimentTypeTokens type = new_experiment_type_;
    const std::string value = token.toStdString();
    if (axis == QLatin1String("sampleForm")) {
        type.sample_form = value;
        if (value == "single crystal") {
            type.beam_mode = "constant wavelength";
            type.radiation_probe = "neutron";
        }
    } else if (axis == QLatin1String("beamMode")) {
        type.beam_mode = value;
    } else if (axis == QLatin1String("radiationProbe")) {
        type.radiation_probe = value;
    } else if (axis == QLatin1String("scatteringType")) {
        type.scattering_type = value;
    } else {
        return false;
    }
    // The template refuses a pair the model cannot compute (a single crystal with X-rays) before anything changes.
    try {
        (void)edi::simulation_experiment("experiment", type, std::vector<std::string>{});
    } catch (const std::exception& refusal) {
        const QString message = QString::fromUtf8(refusal.what());
        setLastError(message);
        announceRefused(message);
        emit newExperimentSampleFormTokenChanged();
        emit newExperimentBeamModeTokenChanged();
        emit newExperimentRadiationProbeTokenChanged();  // the selector returns to the stored value
        emit newExperimentScatteringTypeTokenChanged();
        return false;
    }
    new_experiment_type_ = type;
    if (new_) {
        new_->refused_instrument.reset();
        new_->refused_data.reset();
        new_->instrument_refusal.clear();
        new_->data_refusal.clear();
        new_->refusal.clear();
        makeNewTarget();
    }
    emit newExperimentValuesChanged();
    emit newExperimentSampleFormTokenChanged();
    emit newExperimentBeamModeTokenChanged();
    emit newExperimentRadiationProbeTokenChanged();
    emit newExperimentScatteringTypeTokenChanged();
    return true;
}

bool ProjectViewModel::loadDataIntoNewExperimentNow(const QUrl& file, const QString& sampleForm,
                                                    const QString& beamMode, const QString& radiationProbe) {
    if (analysis_ != nullptr && !retired_) analysis_->settleFittingMode();  // not under this load's read
    LoadAttempt attempt(this);  // a refusal while it lasts attaches only this load's failed file (takeRefusedFile)
    const PublicationScope publication(*this);
    const QPointer<ProjectViewModel> self(this);
    const auto refuse = [this, self](const QString& refusal) {
        if (!self || retired_) return false;
        setLastError(refusal);
        announceRefused(refusal);
        return false;
    };
    if (retired_) return false;
    if (scan_ || !canCreateExperiment()) return refuse(tr("A scan project fits its one template experiment"));
    if (!file.isLocalFile()) return refuse(QStringLiteral("not a local file: %1").arg(file.toString()));
    edi::ExperimentTypeTokens type = new_experiment_type_;
    if (!sampleForm.isEmpty()) type.sample_form = sampleForm.toStdString();
    if (!beamMode.isEmpty()) type.beam_mode = beamMode.toStdString();
    if (!radiationProbe.isEmpty()) type.radiation_probe = radiationProbe.toStdString();
    edi::Project& project = *project_;
    std::vector<std::string> structures;
    for (const auto& structure : project.structures) structures.emplace_back(structure->name.value());
    // Everything that can refuse happens before the project changes: the type, then the file.
    std::optional<edi::PlainDataLoad> read;
    std::optional<edi::BraggPdExperiment> fresh;  // what the file is read for, kept to read it again (edi ADR-0149)
    // Asked before the read below takes the job's outcome.
    const std::optional<edi::nexus::Layout> series = seriesLayout(file.toLocalFile().toStdString());
    try {
        fresh.emplace(edi::simulation_experiment(freeExperimentName(), type, structures));
        attempt.reading(file.toLocalFile());
        const std::string path = file.toLocalFile().toStdString();
        read.emplace(readDataFile(*fresh, path, path, true));
        attempt.read();
    } catch (const std::exception& refusal) {
        return refuse(QString::fromUtf8(refusal.what()));
    }
    // A file name another experiment already has keeps the generated name, as loadData does.
    const std::string wanted = folded_name(read->experiment.name);
    for (const auto& held : project.experiments)
        if (folded_name(held->name) == wanted) read->experiment.name = freeExperimentName();
    // Every dataset the file holds (a FullProf reflection file's codes), each under a name of its own: one set of taken
    // names over the project and everything staged, so no two staged datasets share one.
    std::set<std::string> taken;
    for (const auto& held : project.experiments)
        taken.insert(folded_name(edi::KeyTraits<edi::BraggPdExperiment>::canonical(held->name)));
    for (const auto& member : project.experiment_datasets) taken.insert(folded_name(member->experiment_id.value()));
    const std::string dataset = read->banked_dataset ? reserve_experiment_name(taken, *read->banked_dataset) : std::string{};
    std::vector<edi::BraggPdExperiment> batch;
    std::vector<edi::ExperimentDataset> members;
    const auto stage = [&](edi::BraggPdExperiment experiment) {
        experiment.name = reserve_experiment_name(taken, experiment.name.value());
        if (read->banked_dataset) members.push_back(loaded_member(experiment.name.value(), dataset, dataset));
        batch.push_back(std::move(experiment));
    };
    stage(std::move(read->experiment));
    for (auto& more : read->more) stage(std::move(more));
    // The new experiments on a copy of the project (edi ADR-0126): the options there, the addition as one edit.
    LoadPlan plan;
    plan.revision = revision_;
    plan.next = std::make_shared<edi::Project>(project);
    try {
        std::vector<edi::ItemVec<edi::BraggPdExperiment>::Ptr> held(plan.next->experiments.begin(),
                                                                    plan.next->experiments.end());
        for (auto& experiment : batch) {
            held.push_back(std::make_shared<edi::BraggPdExperiment>(std::move(experiment)));
            plan.produced.push_back(held.size() - 1);
        }
        plan.next->experiments.assign(std::move(held));
        for (const auto& member : members) plan.next->experiment_datasets.push_back(member);
        plan.next->adopt_experiments();
    } catch (const std::exception& refusal) {
        return refuse(QString::fromUtf8(refusal.what()));
    }
    plan.files.assign(plan.produced.size(), file.toLocalFile().toStdString());
    plan.rereads.assign(plan.produced.size(), fileReread(*fresh, true, {}));
    plan.gsas.add(*read, QFileInfo(file.toLocalFile()).fileName());
    plan.first_data = true;
    const std::size_t patterns = series && batch.size() == 1 ? series->points() : 1;
    const QString loaded = QString::fromStdString(plan.next->experiments[plan.produced.front()]->name.value());
    plan.publish = [this, self, refuse, members = std::move(members), patterns, loaded,
                    name = QFileInfo(file.toLocalFile()).fileName()](const LoadPlan& done, const LoadNotes& notes) {
        edi::Project& live = *project_;
        std::vector<edi::BraggPdExperiment> prepared;
        for (const std::size_t at : done.produced)
            if (at < done.next->experiments.size()) prepared.emplace_back(*done.next->experiments[at]);
        auto added_extra = std::make_shared<StepExtra>();
        added_extra->shown_experiment = currentExperimentIndex();
        const StepRecorder step(*this, edi::Footprint::loaded(), std::move(added_extra));
        QString error;
        try {
            error = apply(edi::Edit::add_experiments(live, std::move(prepared), members), true);
        } catch (const std::exception& refusal) {
            error = QString::fromUtf8(refusal.what());
        }
        if (!self || retired_) return false;
        if (!error.isEmpty()) return refuse(error);
        // Analysis starts in Single after a load, as for several files.
        const bool switches = analysis_ != nullptr && edi::effective_fitting_mode(live) != "single";
        syncUndo();
        noteLoaded(notes, done.gsas);
        if (!self || retired_) return true;
        if (patterns > 1) noteFirstPattern(name, patterns, loaded);
        if (!self || retired_) return true;
        setCurrentExperimentIndex(static_cast<int>(experiment_models_.size()) -
                                  static_cast<int>(done.produced.size()));
        if (switches) analysis_->setFittingMode(QStringLiteral("single"));
        return true;
    };
    return stageLoadPlan(std::move(plan));
}

edi::BraggPdExperiment ProjectViewModel::newExperiment() const {
    std::vector<std::string> structures;
    for (const auto& structure : project_->structures) structures.emplace_back(structure->name.value());
    return edi::simulation_experiment(freeExperimentName(), new_experiment_type_, structures);
}

QList<DataLoadEssential> ProjectViewModel::newExperimentValues() const {
    const auto values = edi::essential_values(newWithFiles());
    QList<DataLoadEssential> shown;
    for (const edi::EssentialValue& value : values) {
        const QString item = QString::fromStdString(value.item);
        // A tube's second line at 0 is none: its fields are empty.
        const bool present = value.present && !(value.optional && value.value == 0);
        shown.append(DataLoadEssential{item, value.value, present, value.optional, item, {}, {}});
    }
    return shown;
}

namespace {
std::vector<std::pair<std::string, double>> essential_answers(const QList<DataLoadAnswer>& values) {
    std::vector<std::pair<std::string, double>> answers;
    for (const DataLoadAnswer& value : values) answers.emplace_back(value.item.toStdString(), value.value);
    return answers;
}
}  // namespace

QList<DataLoadRefusal> ProjectViewModel::newExperimentRefusals(const QList<DataLoadAnswer>& values) const {
    QList<DataLoadRefusal> refused;
    edi::DataLoadOptions options;
    options.essentials = essential_answers(values);
    edi::LoadOptionCheck check(*project_);
    for (const auto& [item, refusal] : check.refusals(newExperiment(), options)) {
        const QString name = QString::fromStdString(item);
        const auto typed = std::ranges::find(values, name, &DataLoadAnswer::item);
        // The approved words of this dialog.
        const bool wavelength = name == QLatin1String("instrument.setup_wavelength") || name == QLatin1String("instrument.setup_wavelength_2");
        refused.append(DataLoadRefusal{name, wavelength && typed != values.end() && typed->value <= 0
                                                 ? tr("The wavelength must be above 0")
                                                 : field_refusal(QString::fromStdString(refusal))});
    }
    return refused;
}

bool ProjectViewModel::createExperiment(const QList<DataLoadAnswer>& values) {
    if (heldForShownFit()) return false;
    const PublicationScope publication(*this);
    const QPointer<ProjectViewModel> self(this);
    const auto input = widget_creation_input_;
    edi::Project& project = *project_;
    const std::string name = freeExperimentName();
    std::vector<std::string> structures;
    for (const auto& structure : project.structures) {
        structures.emplace_back(structure->name.value());
    }
    if (input && input->bounded_result && (!assistant_result_name(name) ||
        !std::all_of(structures.begin(), structures.end(), assistant_result_name))) {
        input->consumed = true; // The original refused input is one-shot before notifying.
        input->result_identity_refused = true;
        input->outcome.message = tr("The experiment or phase identity exceeds the assistant result limit; no edit was made");
        const auto message = input->outcome.message;
        setLastError(message);
        if (self && !retired_) announceRefused(message);
        return false;
    }
    auto made = std::make_shared<StepExtra>();
    made->created = true;
    made->shown_experiment = currentExperimentIndex();
    const StepRecorder step(*this, edi::Footprint::loaded(), std::move(made));
    QString error;
    try {
        // Of the type Create experiment chose (the defaults until it chooses).
        edi::BraggPdExperiment created = edi::simulation_experiment(name, new_experiment_type_, structures);
        std::vector<std::pair<std::string, double>> answers = essential_answers(values);
        if (new_ && new_->creating) {  // with the instrument file and the fields of its dialog
            created = newWithFiles();
            answers = newAnswers(created, new_->own, {});
        }
        if (!answers.empty()) edi::set_essential_values(created, project, answers);
        error = apply_creation_control(edi::Edit::create_experiment(project, std::move(created)), true,
            {CreationAction::Kind::ExperimentAppend});
    } catch (const std::exception& refusal) {
        error = input ? original_input_error(refusal.what()) : QString::fromUtf8(refusal.what());
    }
    if (!self || retired_) return input && input->outcome.applied;
    if (!error.isEmpty()) {
        setLastError(error);
        if (self && !retired_) announceRefused(error);
        return false;
    }
    syncLoadState();
    if (!self || retired_) return true;
    syncUndo();
    if (!self || retired_) return true;
    setCurrentExperimentIndex(static_cast<int>(experiment_models_.size()) - 1);
    qCInfo(lcApp, "experiment added");
    return true;
}

edi::History::Id ProjectViewModel::stepAfter(edi::History::Id before) const {
    for (const edi::History::Step& step : history_.undo_steps())
        if (step.id > before) return step.id;
    return 0;
}

bool ProjectViewModel::duplicateExperiment() {
    if (heldForShownFit()) return false;
    edi::Project& project = *project_;
    if (current_experiment_ < 0 || current_experiment_ >= static_cast<int>(project.experiments.size())) {
        return false;
    }
    QString error;
    std::size_t copied = 1;
    auto added_extra = std::make_shared<StepExtra>();
    added_extra->shown_experiment = currentExperimentIndex();
    const StepRecorder step(*this, edi::Footprint::loaded(), std::move(added_extra));
    try {
        // The whole experiment the dataset belongs to, every dataset of it (ADR-0134).
        const std::vector<edi::ExperimentGroup> groups = edi::experiment_groups(project);
        const int group = edi::experiment_group_of(groups, static_cast<std::size_t>(current_experiment_));
        const std::vector<std::size_t> datasets =
            group < 0 ? std::vector<std::size_t>{static_cast<std::size_t>(current_experiment_)}
                      : groups[static_cast<std::size_t>(group)].blocks;
        std::vector<edi::ExperimentDataset> members;
        auto copies = edi::experiment_copies(project, datasets, members);
        copied = copies.size();
        error = members.empty() && datasets.size() == 1
                    ? apply(edi::Edit::create_experiment(project, std::move(copies.front())), true)
                    : apply(edi::Edit::add_experiments(project, std::move(copies), std::move(members)), true);
    } catch (const std::exception& refusal) {
        error = QString::fromUtf8(refusal.what());
        setLastError(error);
    }
    if (!error.isEmpty()) {
        announceRefused(error);
        return false;
    }
    syncLoadState();
    syncUndo();
    setCurrentExperimentIndex(static_cast<int>(experiment_models_.size()) - static_cast<int>(copied));
    return true;
}

bool ProjectViewModel::setExperimentType(int index, const QString& axis, const QString& token) {
    const PublicationScope publication(*this);
    const QPointer<ProjectViewModel> self(this);
    const auto input=widget_creation_input_;
    if (index < 0 || index >= experiment_models_.size()) {
        return false;
    }
    edi::Project& project = *project_;
    const edi::ExperimentBase& experiment = *project.experiments[static_cast<std::size_t>(index)];
    edi::ExperimentTypeTokens type{edi::token(experiment.experiment_type.effective_sample_form()),
                                   edi::token(experiment.effective_beam_mode()),
                                   edi::token(experiment.experiment_type.effective_radiation_probe()),
                                   edi::token(experiment.experiment_type.effective_scattering_type())};
    const std::string value = token.toStdString();
    if (axis == QLatin1String("sampleForm")) {
        type.sample_form = value;
        // A single crystal is computed for neutrons only, and starts at constant wavelength.
        if (value == "single crystal") {
            type.beam_mode = "constant wavelength";
            type.radiation_probe = "neutron";
        }
    } else if (axis == QLatin1String("beamMode")) {
        type.beam_mode = value;
    } else if (axis == QLatin1String("radiationProbe")) {
        type.radiation_probe = value;
    } else if (axis == QLatin1String("scatteringType")) {
        type.scattering_type = value;
    } else {
        return false;
    }
    std::vector<std::string> structures;
    for (const auto& link : experiment.linked_structures) {
        structures.emplace_back(link->structure_id.value());
    }
    QString error;
    try {
        if (const auto refusal = edi::experiment_type_refusal(experiment); !refusal.empty()) {
            throw std::invalid_argument(refusal);
        }
        edi::BraggPdExperiment replacement = edi::simulation_experiment(experiment.name, type, structures);
        // Within one beam mode the grid stays as it was set.
        if (replacement.effective_beam_mode() == experiment.effective_beam_mode() && experiment.data.has_value() &&
            !replacement.reflections.has_value()) {
            replacement.data = experiment.data;
        }
        if (input && input->bounded_result && !assistant_result_experiment(replacement)) {
            input->consumed = true; // The original refused input is one-shot before notifying.
            input->result_identity_refused = true;
            input->outcome.message = tr("The replacement experiment or phase identity exceeds the assistant result limit; no edit was made");
            const auto message = input->outcome.message;
            setLastError(message);
            if (self && !retired_) announceRefused(message);
            return false;
        }
        const edi::ExperimentBase* before = &experiment;
        keepUntilModelGone(before, project.experiments[static_cast<std::size_t>(index)]);
        error = apply_creation_control(edi::Edit::replace_experiment(project, experiment, std::move(replacement)), true,
            {CreationAction::Kind::ExperimentType, &experiment, axis, token});
        if (!self || retired_) return input && input->outcome.applied;
        if (error.isEmpty()) {
            syncLoadState();
            if (!self || retired_) return true;
            syncDatasets();
        }
    } catch (const std::exception& refusal) {
        error = QString::fromUtf8(refusal.what());
        setLastError(error);
    }
    if (!error.isEmpty()) {
        announceRefused(error);
        return false;
    }
    return true;
}

bool ProjectViewModel::phaseRatiosShared(int index) const {
    if (index < 0 || index >= experiment_models_.size()) {
        return false;
    }
    try {
        return edi::phase_ratios_shared(*project_, project_->experiments[static_cast<std::size_t>(index)]->name);
    } catch (const std::exception&) {
        return false;
    }
}

bool ProjectViewModel::setPhaseRatiosShared(int index, bool on) {
    if (index < 0 || index >= experiment_models_.size()) {
        return false;
    }
    const std::string name = project_->experiments[static_cast<std::size_t>(index)]->name;
    const QString refusal = apply_relation_edit(edi::Edit::phase_ratios_shared(*project_, name, on));
    if (!refusal.isEmpty()) {
        announceRefused(refusal);
        return false;
    }
    return true;
}

bool ProjectViewModel::sameForAllExperiments(int index, const QString& path) const {
    if (index < 0 || index >= experiment_models_.size()) {
        return false;
    }
    try {
        return edi::shared_across_experiments(
            *project_, project_->experiments[static_cast<std::size_t>(index)]->name, path.toStdString());
    } catch (const std::exception&) {
        return false;
    }
}

bool ProjectViewModel::setSameForAllExperiments(int index, const QString& path, bool on) {
    if (index < 0 || index >= experiment_models_.size()) {
        return false;
    }
    const std::string name = project_->experiments[static_cast<std::size_t>(index)]->name;
    const QString refusal =
        apply_relation_edit(edi::Edit::same_for_all_experiments(*project_, name, path.toStdString(), on));
    if (!refusal.isEmpty()) {
        announceRefused(refusal);
        return false;
    }
    return true;
}

namespace {
// A table row's parameter by its unique name without the datablock (`instrument_profile.broad_gauss_u`), empty when it is not an
// experiment's parameter a constraint can name.
QString shared_path(const edi::Project& project, const ParameterItem* item) {
    if (item == nullptr || item->blockKind() != QLatin1String("experiment")) {
        return {};
    }
    for (const edi::NamedParameter& named : edi::named_parameters(project)) {
        if (named.parameter == item->parameter()) {
            const auto dot = named.unique_name.find('.');
            return dot == std::string::npos ? QString() : QString::fromStdString(named.unique_name.substr(dot + 1));
        }
    }
    return {};
}
}  // namespace

bool ProjectViewModel::sameForAllApplies(ParameterItem* parameter) const {
    return project_->experiments.size() > 1 && !shared_path(*project_, parameter).isEmpty();
}

bool ProjectViewModel::sameForAll(ParameterItem* parameter) const {
    return sameForAllApplies(parameter) &&
           sameForAllExperiments(parameter->blockIndex(), shared_path(*project_, parameter));
}

bool ProjectViewModel::setSameForAll(ParameterItem* parameter, bool on) {
    if (!sameForAllApplies(parameter)) {
        return false;
    }
    return setSameForAllExperiments(parameter->blockIndex(), shared_path(*project_, parameter), on);
}

void ProjectViewModel::keepUntilModelGone(const edi::ExperimentBase* experiment,
                                          const std::shared_ptr<const edi::ExperimentBase>& held) {
    for (ExperimentViewModel* model : experiment_models_) {
        if (model->experiment() == experiment) {
            connect(model, &QObject::destroyed, this, [held] {});
            return;
        }
    }
}

void ProjectViewModel::syncLoadState() {
    // Load data is available on measured experiments too. Loading into a scan can replace the scan.
    for (ExperimentViewModel* model : experiment_models_) {
        model->setCanLoadData(true);
    }
}

QString ProjectViewModel::replaceData(int index, edi::BraggPdExperiment replacement, std::optional<std::string> mode) {
    const PublicationScope publication(*this);
    const QPointer<ProjectViewModel> self(this);
    const auto input = widget_file_input_;
    edi::Project& project = *project_;
    const edi::ExperimentBase* before = project.experiments[static_cast<std::size_t>(index)].get();
    // The old experiment outlives the edit until its view model is rebuilt (keepUntilModelGone).
    const std::shared_ptr<const edi::ExperimentBase> held = project.experiments[static_cast<std::size_t>(index)];
    keepUntilModelGone(before, held);
    const bool fitted = edi::recorded_fit(project).held();
    QString error;
    try {
        // The replacement arrives prepared (edi ADR-0126: its data, excluded regions, background and scales worked out
        // on a copy), so the one edit only swaps it in.
        const EditOutcome result = applyEdit(edi::Edit::load_data(project, *before, std::move(replacement), std::move(mode)), true);
        if (input && input->consumed) input->outcome = result;
        error = result.applied ? QString{} : result.message;
        if (!self || retired_) return error;
    } catch (const std::exception& refusal) {
        error = input ? original_input_error(refusal.what()) : QString::fromUtf8(refusal.what());
        if (self && !retired_) setLastError(error);
    }
    if (!error.isEmpty()) {
        return error;
    }
    if (!self || retired_) return error;
    syncLoadState();
    // New data after a fit: the load cleared the fit's results, which described the old data (the owner, 2026-11-19).
    if (fitted) {
        if (fit_ != nullptr) {
            fit_->sync();
            if (!self || retired_) return error;
            fit_->showRestoredRecord();
        }
        if (!self || retired_) return error;
    }
    syncFitMarks(FitMarks::Renewed);
    if (!self || retired_) return error;
    syncDatasets();
    return {};
}

namespace {
// A file name another experiment already has, in any letter case (saved files are told apart without it),
// keeps the experiment's own.
void keep_own_name_if_taken(edi::PlainDataLoad& load, const edi::Project& project,
                            const edi::BraggPdExperiment& experiment, const std::string& name) {
    if (!load.banked_dataset) {
        const std::string wanted = folded_name(load.experiment.name);
        for (const auto& held : project.experiments) {
            if (held.get() != &experiment && folded_name(held->name) == wanted) {
                load.experiment.name = name;
            }
        }
        // So does the name of an experiment of several datasets this one is not part of: both would be its file.
        for (const auto& member : project.experiment_datasets) {
            if (folded_name(member->experiment_id.value()) != wanted) continue;
            const bool own = std::ranges::any_of(project.experiment_datasets, [&](const auto& other) {
                return folded_name(other->experiment_id.value()) == wanted && folded_name(other->dataset_id.value()) == folded_name(experiment.name);
            });
            if (!own) load.experiment.name = name;
        }
    }
}
}  // namespace

void ProjectViewModel::placeLoadedData(LoadPlan& plan, int index, edi::PlainDataLoad& load, const edi::Project& project,
                                       const edi::BraggPdExperiment& experiment, bool& replace_project,
                                       QString& loaded_name) {
    plan.produced = replace_banked_dataset(*plan.next, static_cast<std::size_t>(index), load);
    if (!plan.produced.empty()) {
        replace_project = true;
        const std::string block = plan.next->experiments[plan.produced.front()]->name.value();
        loaded_name = QString::fromStdString(std::filesystem::path(edi::experiment_file(*plan.next, block)).stem().string());
    } else {
        std::vector<edi::ItemVec<edi::BraggPdExperiment>::Ptr> held(plan.next->experiments.begin(),
                                                                   plan.next->experiments.end());
        names_follow(*plan.next, static_cast<std::size_t>(index), load.experiment.name.value());
        held[static_cast<std::size_t>(index)] = std::make_shared<edi::BraggPdExperiment>(load.experiment);
        plan.produced.push_back(static_cast<std::size_t>(index));
        if (!load.more.empty()) {
            std::set<std::string> taken;
            for (const auto& other : project.experiments)
                if (other.get() != &experiment) taken.insert(folded_name(other->name));
            taken.insert(folded_name(load.experiment.name));
            for (auto& more : load.more) {
                more.name = reserve_experiment_name(taken, more.name.value());
                held.push_back(std::make_shared<edi::BraggPdExperiment>(std::move(more)));
                plan.produced.push_back(held.size() - 1);
            }
        }
        plan.next->experiments.assign(std::move(held));
        plan.next->adopt_experiments();
        // A fit describes the data it was made on.
        if (edi::recorded_fit(*plan.next).held()) edi::clear_fit_result(*plan.next);
    }
}

QString ProjectViewModel::missingEssentials(const LoadPlan& plan, QString& item) {
    QStringList labels;
    for (const std::size_t at : plan.produced) {
        if (at >= plan.next->experiments.size()) continue;
        for (const edi::EssentialValue& value : edi::missing_essential_values(*plan.next->experiments[at])) {
            if (value.optional) continue;
            const QString label = QString::fromStdString(value.label);
            if (!labels.contains(label)) labels.append(label);
            if (item.isEmpty()) item = QString::fromStdString(value.item);
        }
    }
    return labels.join(", ");
}

QString ProjectViewModel::applyWholeLoad(const LoadPlan& done, const std::shared_ptr<WidgetFileInput>& input) {
    const QPointer<ProjectViewModel> self(this);
    QString error;
    try {
        const EditOutcome result =
            applyEdit(edi::Edit::replace_project(*project_, edi::Project(*done.next), done.produced), true);
        if (input && input->consumed) input->outcome = result;
        error = result.applied ? QString{} : result.message;
        if (self && !retired_ && error.isEmpty()) syncUndo();
    } catch (const std::exception& refusal) {
        error = QString::fromUtf8(refusal.what());
    }
    return error;
}

bool ProjectViewModel::loadDataNow(int index, const QUrl& file) {
    if (!collecting() && analysis_ != nullptr && !retired_) analysis_->settleFittingMode();  // not under this load's read
    LoadAttempt attempt(this);  // a refusal while it lasts attaches only this load's failed file (takeRefusedFile)
    const PublicationScope publication(*this);
    const QPointer<ProjectViewModel> self(this);
    const auto input = widget_file_input_;
    const bool previous = widget_input_executing_;
    const auto release = qScopeGuard([self, previous] { if (self) self->widget_input_executing_ = previous; });
    const auto refuse = [this, self, input](const QString& refusal) {
        if (input && !input->outcome.applied) input->outcome.message = refusal;
        if (!self || retired_) return false;
        setLastError(refusal);
        if (self && !retired_) announceRefused(refusal);
        return false;
    };
    if (index < 0 || loadTarget(index) == nullptr) {
        return false;
    }
    if (!file.isLocalFile()) {
        return refuse(QStringLiteral("not a local file: %1").arg(file.toString()));
    }
    const edi::Project& project = loadProject();
    const edi::BraggPdExperiment& experiment = *project.experiments[static_cast<std::size_t>(index)];
    if (scan_) {
        return refuse(tr("A scan's datasets take their data from the scan's files; '%1' loads none of its own")
                          .arg(QString::fromStdString(experiment.name)));
    }
    if (input) {
        if (input->kind != WidgetFileInput::Kind::Measurement || input->consumed || input->path != file ||
            input->experiment != &experiment || !input->source)
            return refuse(tr("The chosen data does not match its admitted original experiment/file"));
        const bool sourceCurrent=!input->source_current || input->source_current();
        if(!self || retired_ || widget_file_input_!=input || static_cast<std::size_t>(index)>=project_->experiments.size() || project_->experiments[static_cast<std::size_t>(index)].get()!=&experiment)return false;
        if(!sourceCurrent) { input->source_changed=true;return refuse(tr("The original attached data changed or is unavailable")); }
        input->consumed = true; widget_input_executing_ = true;
    }
    // A name the user has not changed (experiment1, experiment2, …) gives way to the file's.
    const std::string name = experiment.name.value();
    const bool default_name = generated_name(name);
    // Asked before the read below takes the job's outcome.
    const std::optional<edi::nexus::Layout> series = input ? std::nullopt : seriesLayout(file.toLocalFile().toStdString());
    std::optional<edi::PlainDataLoad> read;
    const edi::DatasetBanks banks = edi::dataset_banks(project, experiment);
    try {
        if(input) {
            if(!input->reader_path.isLocalFile())return refuse(tr("The approved data reader input is unavailable"));
            attempt.reading(file.toLocalFile());
            read.emplace(readDataFile(experiment,input->reader_path.toLocalFile().toStdString(),file.toLocalFile().toStdString(),default_name,banks));
        } else {
            attempt.reading(file.toLocalFile());
            const std::string path = file.toLocalFile().toStdString();
            read.emplace(readDataFile(experiment, path, path, default_name, banks));
        }
        attempt.read();
    } catch (const std::exception& refusal) {
        return refuse(input ? original_input_error(refusal.what()) : QString::fromUtf8(refusal.what()));
    }
    edi::PlainDataLoad& load = *read;
    keep_own_name_if_taken(load, project, experiment, name);
    if (input && input->bounded_result && !assistant_result_experiment(load.experiment)) {
        input->consumed = true; // The original refused input is one-shot before notifying.
        input->result_identity_refused = true;
        return refuse(tr("The parsed data or phase identity exceeds the assistant result limit; no edit was made"));
    }
    if(input) {
        const bool sourceCurrent=!input->source_current || input->source_current();
        if(!self || retired_ || widget_file_input_!=input || static_cast<std::size_t>(index)>=project_->experiments.size() || project_->experiments[static_cast<std::size_t>(index)].get()!=&experiment)return false;
        if(!sourceCurrent) { input->source_changed=true;return refuse(tr("The original attached data changed or is unavailable")); }
    }
    const QString file_name = QString::fromStdString(load.file_name);
    QString loaded_name = QString::fromStdString(load.experiment.name);
    const bool reflection_rows = load.experiment.reflections.has_value();
    // A banked file or a FullProf file with several datasets is admitted as one edit.
    const std::size_t datasets = load.more.size() + 1;
    // What the reader found goes with the admitted file's receipt, one dataset or several.
    if (input) {
        input->points = load.points; input->skipped = load.skipped; input->nonpositive = load.nonpositive;
        input->duplicates = load.duplicates; input->reordered = load.reordered; input->derived = load.derived;
    }
    // The project as the load leaves it, on a copy (edi ADR-0126): the options are worked out there, off the GUI
    // thread when the route started in the background, and the live project takes the result as one edit.
    LoadPlan plan;
    plan.revision = revision_;
    plan.next = std::make_shared<edi::Project>(project);
    const bool fresh = loading_new_ > 0;  // an experiment more, so the project changes as a whole
    bool replace_project = fresh || !load.more.empty();
    try {
        (void)edi::remove_with_names(*plan.next, [&] {
            placeLoadedData(plan, index, load, project, experiment, replace_project, loaded_name);
        });
    } catch (const std::exception& refusal) {
        return refuse(QString::fromUtf8(refusal.what()));
    }
    if (input) {
        // The assistant's load opens no options dialog, so a value the file does not give refuses it here, naming
        // the item the assistant has to set first (its cards ask for it, edi ADR-0058).
        QString item;
        const QString labels = missingEssentials(plan, item);
        if (!item.isEmpty()) {
            input->missing = item;
            return refuse(tr("%1 is not known for this experiment: set it first, then load the data").arg(labels));
        }
    }
    // Analysis starts in Single after a load (the owner, 2026-12-19).
    const bool switches = edi::effective_fitting_mode(*plan.next) != "single";
    if (switches) plan.next->fitting_mode = "single";
    plan.files.assign(plan.produced.size(), file.toLocalFile().toStdString());
    // Where Redo reads the data again (edi ADR-0149): the file, with the experiment and the banks it was read for.
    plan.rereads.assign(plan.produced.size(), fileReread(experiment, default_name, banks));
    const QString summary = load_summary(load, reflection_rows, datasets).arg(file_name, loaded_name);
    plan.gsas.experiment = QString::fromStdString(name);
    plan.gsas.add(load, file_name);
    plan.first_data = fresh || !edi::holds_measured_data(experiment);
    plan.gsas.over(load);
    const std::size_t patterns = series && plan.produced.size() == 1 ? series->points() : 1;
    plan.publish = [this, self, refuse, input, index, name, fresh, replace_project, switches, summary, patterns, file_name,
                    loaded_name](const LoadPlan& done, const LoadNotes& notes) {
        edi::Project& live = *project_;
        if (!fresh && static_cast<std::size_t>(index) >= live.experiments.size())
            return refuse(tr("The experiment the file was chosen for is no longer in the project"));
        std::size_t showing = done.produced.front();
        if (replace_project) {
            for (const auto block : done.produced)
                if (!done.first_data && done.next->experiments[block]->name.value() == name)
                    showing = block;
            const StepRecorder step(*this, loadFootprint(), loadExtra());
            const QString error = applyWholeLoad(done, input);
            if (!self || retired_) return false;
            if (!error.isEmpty()) return refuse(error);
            syncLoadState();
        } else {
            // The action starts before the step, so a refused first calculation of the data finds the load's one step
            // and takes it back.
            const PublicationScope load_action(*this);
            auto extra = std::make_shared<StepExtra>();
            extra->loaded = true;
            const StepRecorder step(*this, edi::Footprint::loaded(), std::move(extra));
            const QString error =
                replaceData(index, edi::BraggPdExperiment(*done.next->experiments[static_cast<std::size_t>(index)]),
                            switches ? std::optional<std::string>("single") : std::nullopt);
            if (!self || retired_) return input && input->outcome.applied;
            if (!error.isEmpty()) return refuse(error);
            syncUndo();
            if (!self || retired_) return true;
        }
        noteLoaded(notes, done.gsas);
        if (!self || retired_) return true;
        emit message(summary);
        if (!self || retired_) return true;
        if (patterns > 1) noteFirstPattern(file_name, patterns, loaded_name);
        if (!self || retired_) return true;
        setCurrentExperimentIndex(static_cast<int>(showing));
        qCInfo(lcApp, "measured data loaded");
        return true;
    };
    return stageLoadPlan(std::move(plan));
}

bool ProjectViewModel::loadDataInto(ExperimentViewModel* experiment, const QUrl& file, const CollectionOrigin& origin) {
    const LoadEntry entry(*this, experiment);
    noteRoute([this, target = QPointer(experiment), file, origin] { return loadDataInto(target, file, origin); }, {file}, origin);
    if (loading_new_ == 0 && heldForShownFit()) return false;
    started_load_ = 0;
    const auto forget = qScopeGuard([this] {
        load_origin_ = {};
        load_origin_bytes_ = -1;
    });
    const int index = loadIndex(experiment);
    if (index < 0) {
        const QString refusal = tr("The experiment the file was chosen for is no longer in the project");
        setLastError(refusal);
        announceRefused(refusal);
        return false;
    }
    if (!mayReplace(experiment, data_join_ == experiment, {file},
                    [this, target = QPointer(experiment), file, origin] { loadDataInto(target, file, origin); }))
        return false;
    // Into a scan project the file replaces the scan, whichever way it came (file, browser, web, assistant). The
    // assistant's pre-armed input is loaded in this call, for a scan as for any other experiment.
    const bool scan = loadProject().sequential_fit.declared();
    // The menu's intent is this request's alone: taken now, so a refusal or a cancel leaves none for the next load.
    const bool joining = loading_new_ == 0 && data_join_ != nullptr && data_join_ == experiment;
    if (loading_new_ == 0) data_join_.clear();
    // Where the file came from goes with it on every route, so its storage choice may link it (ADR-0130).
    rememberLoadOrigin(origin, file);
    const QList<CollectionOrigin> origins =
        origin.id.isEmpty() && origin.url.isEmpty() ? QList<CollectionOrigin>{} : QList<CollectionOrigin>{origin};
    if (widget_file_input_) return scan || joining ? loadDatasetsNow(experiment, {file}, false, true, origins, joining) : loadDataNow(index, file);
    // One file added to the experiment, as a dataset of its own (ADR-0134).
    if (scan || joining) return startDatasets(experiment, {file}, false, true, origins, joining, false, stored_copy_);
    return loadData(index, file);
}

bool ProjectViewModel::loadFirstPattern(ExperimentViewModel* experiment, const QUrl& file, bool copy) {
    const LoadEntry entry(*this, experiment);
    noteRoute([this, target = QPointer(experiment), file, copy] { return loadFirstPattern(target, file, copy); }, {file});
    if (loading_new_ == 0 && heldForShownFit()) return false;
    const QPointer<ProjectViewModel> self(this);
    if (experiment_models_.contains(experiment) &&
        !mayReplace(experiment, false, {file}, [this, target = QPointer(experiment), file, copy] {
            loadFirstPattern(target, file, copy);
        }))
        return false;
    const auto forget = qScopeGuard([this, self] {
        if (!self) return;
        stored_copy_.reset();
        load_origin_ = {};
        load_origin_bytes_ = -1;
    });
    stored_copy_ = copy;
    rememberLoadOrigin(downloaded_.value(file), file);
    if (experiment_models_.contains(experiment) && loadProject().sequential_fit.declared()) {
        if (loading_new_ == 0) data_join_.clear();  // the pattern takes the scan's place, never joins
        return startDatasets(experiment, {file}, false, true, {}, false, true, stored_copy_);
    }
    return loadDataInto(experiment, file, downloaded_.value(file));
}

bool ProjectViewModel::loadDataStored(ExperimentViewModel* experiment, const QUrl& file, const CollectionOrigin& origin, bool copy) {
    const LoadEntry entry(*this, experiment);
    noteRoute([this, target = QPointer(experiment), file, origin, copy] { return loadDataStored(target, file, origin, copy); }, {file}, origin);
    if (loading_new_ == 0 && heldForShownFit()) return false;
    const QPointer<ProjectViewModel> self(this);
    if (experiment_models_.contains(experiment) &&
        !mayReplace(experiment, data_join_ == experiment, {file},
                    [this, target = QPointer(experiment), file, origin, copy] {
                        loadDataStored(target, file, origin, copy);
                    }))
        return false;
    const auto forget = qScopeGuard([this, self] {
        if (self) stored_copy_.reset();
    });
    stored_copy_ = copy;
    const bool started = loadDataInto(experiment, file, origin);
    // At Create the window that asked for the file is long closed.
    if (self && started && (loading_new_ == 0 || collecting())) stored_load_ = started_load_;
    return started;
}

void ProjectViewModel::noteDownloaded(const QUrl& file, const CollectionOrigin& origin) { downloaded_.insert(file, origin); }

void ProjectViewModel::rememberLoadOrigin(const CollectionOrigin& origin, const QUrl& file) {
    if (origin.id.isEmpty() && origin.url.isEmpty()) return;
    load_origin_ = origin;
    load_origin_bytes_ = QFileInfo(file.toLocalFile()).size();
}

namespace {
// Whether an experiment still has the name Create experiment gave it (experiment1, experiment2, …), which a loaded
// file's name replaces.
bool generated_name(const std::string& name) {
    return name.size() > 10 && name.starts_with("experiment") &&
           std::all_of(name.begin() + 10, name.end(), [](char c) { return c >= '0' && c <= '9'; });
}

// What the status bar says while files are read: the file, or how many, and their size.
QString reading_text(const QStringList& files) {
    qint64 bytes = 0;
    for (const QString& file : files) bytes += QFileInfo(file).size();
    const QString size = QString::number(static_cast<double>(bytes) / 1e6, 'f', bytes < 10'000'000 ? 1 : 0);
    return files.size() == 1
               ? ProjectViewModel::tr("Reading %1, %2 MB").arg(QFileInfo(files.front()).fileName(), size)
               : ProjectViewModel::tr("Reading %1 files, %2 MB").arg(files.size()).arg(size);
}

// The load's one message, with %1 the file and %2 the experiment still to fill: the points, then what the reader
// skipped or changed.
QString load_summary(const edi::PlainDataLoad& load, bool reflection_rows, std::size_t datasets) {
    QStringList notes;
    if (!load.skipped_lines.empty()) {
        // A reflection file's lines that are not reflections, by number, the first few (the owner, 2026-10-23).
        QStringList numbers;
        for (std::size_t i = 0; i < load.skipped_lines.size() && i < 5; ++i) {
            numbers.append(QString::number(load.skipped_lines[i]));
        }
        const QString listed = numbers.join(QStringLiteral(", ")) +
                               (load.skipped_lines.size() > 5 ? QStringLiteral(", …") : QString());
        notes.append(load.skipped_lines.size() == 1
                         ? ProjectViewModel::tr("1 line skipped that is not a reflection (line %1)").arg(listed)
                         : ProjectViewModel::tr("%1 lines skipped that are not reflections (lines %2)")
                               .arg(load.skipped_lines.size())
                               .arg(listed));
    } else if (load.skipped != 0) {
        notes.append(ProjectViewModel::tr("%n line(s) skipped that are not two or three numbers", nullptr, static_cast<int>(load.skipped)));
    }
    if (load.nonpositive != 0) {
        notes.append(ProjectViewModel::tr("%n row(s) with intensity ≤ 0 skipped", nullptr, static_cast<int>(load.nonpositive)));
    }
    if (load.duplicates != 0) {
        notes.append(ProjectViewModel::tr("%n row(s) with a repeated x skipped (the first kept)", nullptr, static_cast<int>(load.duplicates)));
    }
    if (load.reordered != 0) {
        notes.append(ProjectViewModel::tr("%n row(s) reordered by x", nullptr, static_cast<int>(load.reordered)));
    }
    if (load.derived != 0) {
        notes.append(ProjectViewModel::tr("σ = √y used for %n row(s) without a σ column", nullptr, static_cast<int>(load.derived)));
    }
    if (load.unweighted != 0) {
        notes.append(reflection_rows
                         ? ProjectViewModel::tr("%n reflection(s) with su 0 skipped", nullptr, static_cast<int>(load.unweighted))
                         : ProjectViewModel::tr("%n point(s) with su 0 skipped", nullptr, static_cast<int>(load.unweighted)));
    }
    if (datasets > 1) {
        notes.append(ProjectViewModel::tr("%n datasets, one experiment each", nullptr, static_cast<int>(datasets)));
    }
    // A single crystal's rows are reflections.
    QString text = reflection_rows
                       ? ProjectViewModel::tr("%1 loaded into '%2': %n reflection(s)", nullptr, static_cast<int>(load.points))
                       : ProjectViewModel::tr("%1 loaded into '%2': %n point(s)", nullptr, static_cast<int>(load.points));
    if (!notes.isEmpty()) {
        text += QStringLiteral("; ") + notes.join(QStringLiteral("; "));
    }
    return text;
}
}  // namespace

bool ProjectViewModel::loadData(int index, const QUrl& file) {
    const LoadEntry entry(*this, loadTarget(index));
    if (loading_new_ == 0 && heldForShownFit()) return false;
    started_load_ = 0;
    if (!retired_ && loadTarget(index) != nullptr &&
        !mayReplace(loadTarget(index), false, {file}, [this, index, file] { loadData(index, file); }))
        return false;
    // Refusals the route makes before reading, and the assistant's pre-armed input, stay in this call.
    if (retired_ || widget_file_input_ || scan_ || loadTarget(index) == nullptr ||
        !file.isLocalFile())
        return loadDataNow(index, file);
    const std::string path = file.toLocalFile().toStdString();
    DataLoadOrder order;
    order.target = loadTarget(index);
    order.files = {file.toLocalFile()};
    const edi::BraggPdExperiment& experiment = *loadProject().experiments[static_cast<std::size_t>(index)];
    DataReadOrder read{path, path, edi::data_kind(experiment)};
    read.base = std::make_shared<const edi::BraggPdExperiment>(experiment);
    read.take_file_name = generated_name(experiment.name.value());
    read.banks = edi::dataset_banks(loadProject(), experiment);
    order.reads.push_back(std::move(read));
    order.second = [this, target = order.target, file] {
        const int at = loadIndex(target);
        if (at < 0) {
            const QString refusal = tr("The experiment the file was chosen for is no longer in the project");
            setLastError(refusal);
            announceRefused(refusal);
            return false;
        }
        return loadDataNow(at, file);
    };
    return startDataLoad(std::move(order));
}

bool ProjectViewModel::loadDataIntoNewExperiment(const QUrl& file, const QString& sampleForm, const QString& beamMode,
                                                 const QString& radiationProbe, const CollectionOrigin& origin) {
    if (heldForShownFit()) return false;
    started_load_ = 0;
    const auto forget = qScopeGuard([this] {
        load_origin_ = {};
        load_origin_bytes_ = -1;
    });
    if (retired_ || scan_ || !canCreateExperiment() || !file.isLocalFile())
        return loadDataIntoNewExperimentNow(file, sampleForm, beamMode, radiationProbe);
    rememberLoadOrigin(origin, file);
    // The new experiment's kind decides how the file is read; an impossible type refuses here, before any read.
    edi::ExperimentTypeTokens type = new_experiment_type_;
    if (!sampleForm.isEmpty()) type.sample_form = sampleForm.toStdString();
    if (!beamMode.isEmpty()) type.beam_mode = beamMode.toStdString();
    if (!radiationProbe.isEmpty()) type.radiation_probe = radiationProbe.toStdString();
    std::shared_ptr<const edi::BraggPdExperiment> fresh;
    try {
        std::vector<std::string> structures;
        for (const auto& structure : project_->structures) structures.emplace_back(structure->name.value());
        fresh = std::make_shared<const edi::BraggPdExperiment>(
            edi::simulation_experiment(freeExperimentName(), type, structures));
    } catch (const std::exception&) {
        return loadDataIntoNewExperimentNow(file, sampleForm, beamMode, radiationProbe);
    }
    const std::string path = file.toLocalFile().toStdString();
    DataLoadOrder order;
    order.files = {file.toLocalFile()};
    DataReadOrder read{path, path, edi::data_kind(*fresh)};
    read.base = fresh;
    read.take_file_name = true;
    order.reads.push_back(std::move(read));
    order.second = [this, file, sampleForm, beamMode, radiationProbe] {
        return loadDataIntoNewExperimentNow(file, sampleForm, beamMode, radiationProbe);
    };
    return startDataLoad(std::move(order));
}

bool ProjectViewModel::loadDatasets(ExperimentViewModel* experiment, const QList<QUrl>& files, bool asScan, bool copy,
                                    const QList<CollectionOrigin>& origins) {
    const LoadEntry entry(*this, experiment);
    noteRoute([this, target = QPointer(experiment), files, asScan, copy, origins] {
        return loadDatasets(target, files, asScan, copy, origins);
    }, files, origins.isEmpty() ? CollectionOrigin{} : origins.front());
    if (loading_new_ == 0 && heldForShownFit()) return false;
    if (experiment_models_.contains(experiment) &&
        !mayReplace(experiment, data_join_ == experiment, files,
                    [this, target = QPointer(experiment), files, asScan, copy, origins] {
                        loadDatasets(target, files, asScan, copy, origins);
                    }))
        return false;
    // The menu's intent is this request's alone: taken now, so a refusal or a cancel leaves none for the next load.
    const bool joining = loading_new_ == 0 && experiment != nullptr && data_join_ == experiment;
    if (loading_new_ == 0) data_join_.clear();
    if (origins.isEmpty() && files.size() == 1 && downloaded_.contains(files.front()))
        return startDatasets(experiment, files, asScan, copy, {downloaded_.value(files.front())}, joining, false, copy);
    return startDatasets(experiment, files, asScan, copy, origins, joining, false, copy);
}

bool ProjectViewModel::refusedMixedFolder(const QList<QUrl>& files) {
    // A whole folder's files, on this computer or on the web, are one kind of file.
    std::vector<std::string> paths;
    for (const QUrl& file : files) paths.push_back(file.toLocalFile().toStdString());
    if (const std::string refusal = edi::scan_folder_refusal(paths); !refusal.empty()) {
        setLastError(QString::fromStdString(refusal));
        announceRefused(last_error_);
        return true;
    }
    return false;
}

std::optional<ProjectViewModel::PreparedScan> ProjectViewModel::makeScanFolder(const edi::Project& project,
                                                                               const QList<QUrl>& files) {
    QStringList names;
    for (const QUrl& file : files) {
        const QString name = QFileInfo(file.toLocalFile()).fileName();
        if (names.contains(name)) return std::nullopt;
        names.append(name);
    }
    PreparedScan scan;
    scan.directory = QString::fromStdString(project.path.empty() ? project.scan_data_root : project.path);
    if (scan.directory.isEmpty()) {
        try {
            scan.fresh_root = QString::fromStdString(edi::fresh_archive_directory("scan-data"));
        } catch (const std::exception&) {
            return std::nullopt;
        }
        scan.directory = scan.fresh_root;
    }
    const QDir root(scan.directory);
    const QString name = QString::fromStdString(project.experiments.front()->name.value());
    scan.folder = free_scan_folder(root, name);
    if (!QFileInfo(scan.directory).isDir() || !make_scan_folder(root, scan.folder)) {
        if (!scan.fresh_root.isEmpty()) edi::remove_archive_directory(scan.fresh_root.toStdString());
        return std::nullopt;
    }
    return scan;
}

bool ProjectViewModel::startDatasets(ExperimentViewModel* experiment, const QList<QUrl>& files, bool asScan, bool copy,
                                     const QList<CollectionOrigin>& origins, bool joining, bool firstPattern,
                                     std::optional<bool> stored) {
    started_load_ = 0;
    if (filesMustCopy(files)) {
        copy = true;
        stored = true;
    }
    const int index = loadIndex(experiment);
    const auto now = [&] { return loadDatasetsNow(experiment, files, asScan, copy, origins, joining, firstPattern); };
    // Refusals the route makes before reading stay in this call, and so does the assistant's pre-armed input.
    if (retired_ || widget_file_input_ || index < 0 || files.isEmpty()) return now();
    for (const QUrl& file : files)
        if (!file.isLocalFile()) return now();
    if (!collecting() && !editReadinessRefusal(false).isEmpty()) return now();
    if (asScan && files.size() > 1 &&
        (files == listed_folder_files_ || (!origins.isEmpty() && !origins.front().folder.isEmpty()))) {
        if (refusedMixedFolder(files)) return false;
    }
    const edi::Project& project = loadProject();
    const edi::BraggPdExperiment& source = *project.experiments[static_cast<std::size_t>(index)];
    const edi::DataKind kind = edi::data_kind(source);
    DataLoadOrder order;
    order.target = experiment;
    order.new_scan = asScan && files.size() > 1;
    for (const QUrl& file : files) order.files.append(file.toLocalFile());
    if (!origins.isEmpty()) order.origin = origins.front();
    const bool replacing = project.sequential_fit.declared();
    // The experiment each file lands on, as the route's first phase makes it: the selected one for a scan or a scan's
    // replacement, a copy of its setup for each separate experiment (edi ADR-0069).
    const edi::DatasetBanks banks = edi::dataset_banks(project, source, true);
    const auto read = [&order, kind, &project, &source, &banks](const QString& file, bool separate) {
        const std::string path = file.toStdString();
        DataReadOrder wanted{path, path, kind};
        wanted.base = std::make_shared<const edi::BraggPdExperiment>(separate ? edi::experiment_copy(project, source)
                                                                              : edi::BraggPdExperiment(source));
        wanted.take_file_name = separate;
        wanted.banks = separate ? banks : overTemplate(project, source);
        order.reads.push_back(std::move(wanted));
    };
    // One HDF5 file as a scan, a series of patterns: its first point is read by the job like any file, so the popup asks
    // for what it lacks before its route copies or links it (the route reads the same file). Told by its name: the
    // job opens it, never this thread.
    const bool series = files.size() == 1 && origins.size() <= 1 &&
                        edi::nexus::has_hdf5_extension(files.front().toLocalFile().toStdString());
    // NOLINTNEXTLINE(bugprone-branch-clone): the order of the cases decides, so equal ones stay apart
    if (replacing && files.size() == 1 && !asScan) {
        read(files.front().toLocalFile(), false);
    } else if (!asScan) {
        for (const QUrl& file : files) read(file.toLocalFile(), true);
    } else if (series && project.experiments.size() == 1) {
        read(files.front().toLocalFile(), false);
        if (!copy && !origins.isEmpty()) order.link = origins.front();
    } else if (project.experiments.size() == 1 && !copy && !origins.isEmpty() && !origins.front().partial &&
               (from_one_entry(files, origins) || from_one_web_folder(files, origins))) {
        // The downloads of one source, linked whole: read here, so the popup asks for what they lack.
        read(first_by_name(files), false);
    } else if (project.experiments.size() != 1 || (!copy && !origins.isEmpty()) ||
               (copy && files.size() == 1 && edi::nexus::has_hdf5_extension(files.front().toLocalFile().toStdString()))) {
        // Read now: several experiments, linked downloads a scan refuses, or one HDF5 file, a series whose own route
        // copies it into the project and reads its points.
        return now();
    } else if (!copy) {
        // A linked scan reads its first file in name order, where the files lie.
        QStringList names;
        for (const QUrl& file : files) names.append(QFileInfo(file.toLocalFile()).fileName());
        names.sort();
        read(QDir(QFileInfo(files.front().toLocalFile()).absolutePath()).filePath(names.front()), false);
    } else if (collecting()) {
        read(files.front().toLocalFile(), false);  // where it lies: Create copies the files
    } else {
        // A copied scan: its folder is made here, the job copies every file into it, then reads the first.
        const std::optional<PreparedScan> scan = makeScanFolder(project, files);
        if (!scan) return now();
        read(files.front().toLocalFile(), false);
        order.scan = scan;
    }
    const QPointer<ExperimentViewModel> target(experiment);
    order.stored_copy = stored;
    order.links = !copy;
    order.second = [this, target, files, asScan, copy, origins, joining, firstPattern] {
        if (loadIndex(target) < 0) {
            const QString refusal = tr("The experiment the data was chosen for is no longer in the project");
            setLastError(refusal);
            announceRefused(refusal);
            return false;
        }
        return loadDatasetsNow(target, files, asScan, copy, origins, joining, firstPattern);
    };
    return startDataLoad(std::move(order));
}

// Removing the experiment the files are read for drops the load. An edit that makes it anew says why.
QMetaObject::Connection ProjectViewModel::watchLoadTarget(ExperimentViewModel* model, int id, const QStringList& files) {
    const edi::BraggPdExperiment& target = *project_->experiments[static_cast<std::size_t>(experiment_models_.indexOf(model))];
    const edi::DataKind kind = edi::data_kind(target);
    const std::string name = target.name.value();
    const QString file = files.isEmpty() ? QString() : files.constFirst();
    return connect(model, &QObject::destroyed, this, [this, id, kind, name, file] {
        if (!pending_load_ || pending_load_->id != id) return;
        QString refusal;
        for (const auto& experiment : project_->experiments)
            if (experiment->name.value() == name) {
                const edi::DataKind now = edi::data_kind(*experiment);
                refusal = now.reflections != kind.reflections || now.beam_mode != kind.beam_mode
                    ? changedWhileRead(file, name)
                    : projectChangedWhileRead();
            }
        dropDataLoad(refusal);
    });
}

// The load as the popup will ask about it (edi ADR-0126), worked out here, off the GUI thread: the
// experiments the read makes on its base, each with the detector's regions and the values it lacks.
void ProjectViewModel::previewRead(ReadOutcome& outcome, const DataReadOrder& wanted,
                                   const std::shared_ptr<std::atomic<bool>>& cancelled) {
    if (outcome.read && wanted.base && !cancelled->load()) {
        try {
            edi::PlainDataLoad load =
                edi::experiment_with_read(*wanted.base, edi::DataFileRead(*outcome.read), wanted.take_file_name, wanted.banks);
            const bool detector = load.bin_counts;
            const std::string dataset = detector ? load.banked_dataset.value_or(std::string()) : std::string();
            const auto add = [&outcome, &wanted, &dataset, detector](edi::BraggPdExperiment&& experiment) {
                const QString bank = dataset.empty() ? QString() : QString::fromStdString(experiment.name.value().substr(dataset.size() + 1));
                auto snapshot = std::make_shared<const edi::BraggPdExperiment>(std::move(experiment));
                ReadPreview preview{{wanted.reader, outcome.previews.size()}, std::move(snapshot), {}, {}, outcome.read->gsas, detector, bank};
                previewRegions(preview);
                preview.missing = edi::missing_essential_values(*preview.experiment);
                outcome.previews.push_back(std::move(preview));
            };
            add(std::move(load.experiment));
            for (auto& more : load.more) add(std::move(more));
        } catch (const std::exception& problem) {
            outcome.previews.clear();  // the second phase says why, on the project as it is then
            outcome.preview_error = QString::fromUtf8(problem.what());
        }
    }
}

// A downloaded series is linked to where it came from: the bank the read makes, its file kept in the data cache.
void ProjectViewModel::linkRead(ReadOutcome& outcome, const DataReadOrder& wanted,
                                const std::optional<CollectionOrigin>& link,
                                const std::shared_ptr<std::atomic<bool>>& cancelled) {
    if (link && !outcome.previews.empty() && outcome.layout && outcome.layout->shape.size() == 2 &&
        !cancelled->load()) {
        try {
            auto bank = std::make_shared<edi::BraggPdExperiment>(*outcome.previews.front().experiment);
            outcome.link_error = link_downloaded_series(*bank, *link, wanted.reader, outcome.linked_file);
            if (outcome.link_error.isEmpty()) outcome.linked = std::move(bank);
        } catch (const std::exception& problem) {
            outcome.link_error = tr("%1 could not be loaded: %2")
                                     .arg(QFileInfo(QString::fromStdString(wanted.reader)).fileName(),
                                          QString::fromUtf8(problem.what()));
        }
    }
}

// Copies the files of a new scan into its folder, until one cannot be copied: why is in `copy_error`.
void ProjectViewModel::copyNewScan(std::optional<PreparedScan>& scan, const QStringList& copies, const QString& into,
                                   const std::vector<DataReadOrder>& reads,
                                   const std::shared_ptr<std::atomic<bool>>& cancelled, QString& copy_error) {
    if (!scan) return;
    for (const QString& file : copies) {
        if (cancelled->load()) break;
        try {
            const std::string path = file.toStdString();
            const edi::BeamModeEnum beam_mode = reads.front().kind.beam_mode;
            scan->names.append(QString::fromStdString(edi::copy_scan_file(path, into.toStdString(), beam_mode)));
            scan->bin_counts = scan->bin_counts || divides_bin_counts(path, beam_mode);
        } catch (const std::exception& problem) {
            copy_error = QString::fromUtf8(problem.what());
            break;
        }
    }
}

// A file the scan cannot read is named before the popup asks anything.
void ProjectViewModel::checkNewScan(const std::optional<PreparedScan>& scan, const QStringList& linked, const QString& into,
                                    const std::shared_ptr<std::atomic<bool>>& cancelled, QString& copy_error) {
    try {
        std::vector<std::string> scan_files;
        for (const QString& file : linked) scan_files.push_back(file.toStdString());
        if (scan)
            for (const QString& name : scan->names)
                scan_files.push_back(QDir(into).filePath(name).toStdString());
        edi::check_new_scan_files(scan_files, [cancelled] { return cancelled->load(); });
    } catch (const std::exception& problem) {
        copy_error = QString::fromUtf8(problem.what());
    }
}

bool ProjectViewModel::startDataLoad(DataLoadOrder order) {
    if (loading_new_ > 0 && pending_load_ && !pending_load_->for_new) {
        // Choosing a file for a new experiment leaves the project's own load alone.
        announceRefused(tr("Other data is still being loaded: try again once it is done"));
        return false;
    }
    dropDataLoad();  // a newer load replaces the one still reading, which settles as not loaded
    const QPointer<ProjectViewModel> alive(this);
    if (!alive || retired_) return false;
    PendingLoad pending;
    load_serial_ = load_serial_ == std::numeric_limits<int>::max() ? 1 : load_serial_ + 1;
    pending.id = load_serial_;
    pending.text = reading_text(order.files);
    QList<QUrl> chosen;
    for (const QString& file : std::as_const(order.files)) chosen.append(QUrl::fromLocalFile(file));
    pending.uploads = WebFiles::heldBy(chosen);
    const WebUploads uploads = pending.uploads;  // the job's own: it may still read after the load is dropped
    pending.copy.scan = order.scan;  // the job writes it: owned once the job is done (finishDataLoad)
    pending.job_copies = order.scan.has_value();
    pending.second = std::move(order.second);
    pending.stored_copy = order.stored_copy ? order.stored_copy : stored_copy_;
    if (std::ranges::any_of(order.files, &WebFiles::holds)) pending.stored_copy = true;
    pending.links = order.links;
    pending.cancelled = std::make_shared<std::atomic<bool>>(false);
    // A file from a collection or a web address may be linked; a load of several files decides in Load N datasets as.
    pending.chosen = {order.files, order.origin};
    if (order.files.size() == 1) {
        pending.origin = load_origin_;
        pending.origin_bytes = load_origin_bytes_;
        if (!load_origin_.id.isEmpty() || !load_origin_.url.isEmpty()) pending.chosen.origin = load_origin_;
    }
    const int id = pending.id;
    pending.for_new = loading_new_ > 0;
    if (pending.for_new) pending.again = new_->again;
    if (pending.for_new) pending.read_files = std::make_shared<std::vector<edi::DataPlace>>();
    const auto read_files = pending.read_files;
    const auto chosen_files = pending.for_new && new_->creating && new_->data ? new_->data->files : nullptr;
    const auto cancelled = pending.cancelled;
    if (experiment_models_.contains(order.target.data())) pending.watch = watchLoadTarget(order.target.data(), id, order.files);
    pending_load_ = std::move(pending);
    started_load_ = id;
    if (!collecting()) load_timer_.start();
    emit loadingDataChanged();
    QStringList copies;
    QStringList linked;
    QString into;
    if (order.new_scan && !order.scan) linked = order.files;
    if (order.scan) {
        copies = order.files;
        into = QDir(order.scan->directory).filePath(order.scan->folder);
    }
    const QPointer<ProjectViewModel> self(this);
    run_in_background([self, id, cancelled, reads = std::move(order.reads), copies, linked, into, link = order.link,
                       scan = order.scan, uploads, files = order.files, read_files, chosen_files]() mutable {
        std::map<std::string, ReadOutcome> outcomes;
        QString copy_error;
        const bool gsas = scan && edi::is_gsas_data_file(reads.front().reader);
        if (read_files) copy_error = checkChosenFiles(files, read_files, chosen_files);
        if (copy_error.isEmpty()) copyNewScan(scan, copies, into, reads, cancelled, copy_error);
        if (copy_error.isEmpty()) checkNewScan(scan, linked, into, cancelled, copy_error);
        // The template is read from its copy, so it holds what the project keeps. A GSAS file's copy is converted, so the
        // user's own file is read, which gives the detector's angle and calibration, and is known by its copy.
        if (scan && copy_error.isEmpty() && !scan->names.isEmpty()) {
            if (gsas) reads.front().from = reads.front().reader;
            reads.front().reader = reads.front().source = QDir(into).filePath(scan->names.front()).toStdString();
        }
        for (const DataReadOrder& wanted : reads) {
            if (!copy_error.isEmpty() || cancelled->load()) break;
            ReadOutcome outcome;
            try {
                if (edi::nexus::has_hdf5_extension(wanted.source)) {
                    try {
                        outcome.layout = edi::nexus::layout(wanted.reader);
                    } catch (const std::exception&) {  // NOLINT(bugprone-empty-catch): the read below says why
                    }
                }
                outcome.read = edi::read_data_file(wanted.kind, wanted.from.empty() ? wanted.reader : wanted.from, wanted.source);
            } catch (const std::exception& refusal) {
                outcome.error = QString::fromUtf8(refusal.what());
            }
            previewRead(outcome, wanted, cancelled);
            linkRead(outcome, wanted, link, cancelled);
            outcomes[wanted.reader] = std::move(outcome);
        }
        QMetaObject::invokeMethod(
            QCoreApplication::instance(),
            [self, id, scan, outcomes = std::move(outcomes), copy_error]() mutable {
                if (self && self->pending_load_ && self->pending_load_->id == id && !self->retired_) {
                    if (scan) self->pending_load_->copy.scan = scan;  // with the copies' names
                    self->finishDataLoad(id, std::move(outcomes), copy_error);
                    return;
                }
                // Cancelled, replaced or its project gone: the folder it copied into goes, now that nothing writes it,
                // and only then is the dropped load settled.
                removeScanCopy(scan);
                if (scan && self && !self->retired_) emit self->dataLoadSettled(id, false);
            },
            Qt::QueuedConnection);
    });
    return true;
}

void ProjectViewModel::removeScanCopy(const std::optional<PreparedScan>& scan) noexcept {
    if (!scan) return;
    try {
        if (!scan->fresh_root.isEmpty()) edi::remove_archive_directory(scan->fresh_root.toStdString());
        else remove_scan_folder(QDir(scan->directory).filePath(scan->folder));
    } catch (...) {
    }
}

void ProjectViewModel::finishDataLoad(int id, std::map<std::string, ReadOutcome> outcomes,
                                      const QString& copy_error) {
    if (!pending_load_ || pending_load_->id != id) return;
    PendingLoad pending = std::move(*pending_load_);
    pending_load_.reset();
    const NewLoad fresh(*this, pending.for_new);
    pending.copy.own();  // the job is done writing: the copy goes with this load unless a publication takes it
    pending.job_copies = false;
    const QPointer<ProjectViewModel> self(this);
    for (auto& [reader, outcome] : outcomes)
        for (ReadPreview& preview : outcome.previews) pending.previews.push_back(preview);
    QString refusal = copy_error;
    // A link names a whole file, so one that gives several experiments has to be copied, as in Load N datasets as.
    if (refusal.isEmpty() && pending.stored_copy == false && !pending.links && pending.previews.size() > 1) {
        const QString file = QString::fromStdString(pending.previews.front().pattern.file);
        refusal = (edi::nexus::has_hdf5_extension(file.toStdString())
                       ? tr("%1 holds several detector banks: choose Copy data into the project to load them")
                       : tr("%1 holds several datasets: choose Copy data into the project to load them"))
                      .arg(QFileInfo(file).fileName());
    }
    if (!refusal.isEmpty()) {
        pending.copy.release();
        disconnect(pending.watch);
        emit loadingDataChanged();
        endLoadWork();
        if (!self || retired_) return;
        setLastError(refusal);
        announceLoadRefused(id, refusal);
        if (self) emit dataLoadSettled(id, false);
        return;
    }
    askOrProceed(std::move(pending), std::move(outcomes));
}

void ProjectViewModel::askOrProceed(PendingLoad pending, std::map<std::string, ReadOutcome> outcomes) {
    // The load options popup (edi ADR-0126): asking, the load waits here with its reads and its target's removal
    // still watched; applyDataLoad or cancelDataLoad ends it.
    const bool several = std::ranges::any_of(pending.previews, [&pending](const ReadPreview& preview) {
        return preview.pattern.file != pending.previews.front().pattern.file;
    });
    for (ReadPreview& preview : pending.previews)
        if (several && preview.own_detector) preview.bank_file = QString::fromStdString(preview.pattern.file);
    if (pending.for_new) return newLoadRead(std::move(pending), std::move(outcomes));
    DataLoadQuestion question = dataLoadQuestionFor(pending);
    if (question.active) {
        pending.asking = true;
        pending.text.clear();
        pending.outcomes = std::move(outcomes);
        pending_load_ = std::move(pending);
        data_load_question_ = std::move(question);
        endLoadWork();
        emit dataLoadQuestionChanged();
        return;
    }
    proceedDataLoad(std::move(pending), std::move(outcomes), std::nullopt);
}

void ProjectViewModel::proceedDataLoad(PendingLoad pending, std::map<std::string, ReadOutcome> outcomes,
                                       std::optional<LoadChoices> choices) {
    const int id = pending.id;
    const QPointer<ProjectViewModel> self(this);
    const NewLoad fresh(*this, pending.for_new);
    if (pending.for_new) renewBase();
    std::optional<LoadPlan> plan = std::move(pending.plan);
    pending.plan.reset();
    if (!plan) {
        // The route's own code again, every read taken from the job; a read it asks for that the job did not make
        // means the project changed meanwhile, and refuses. It stages its plan instead of publishing.
        preread_ = std::move(outcomes);
        prepared_scan_ = pending.copy.scan;
        second_phase_ = true;
        staged_plan_.reset();
        const auto clear = qScopeGuard([this, self] {
            if (!self) return;
            preread_.clear();
            prepared_scan_.reset();
            second_phase_ = false;
        });
        bool staged = false;
        settling_loads_[id].copy = std::move(pending.copy);  // this load's own refusals while staging remove it first
        staging_load_ = id;
        second_load_ = id;
        try {
            staged = pending.second && pending.second();
        } catch (const std::exception& refusal) {
            releaseLoadCopy(id);
            if (self && !retired_) {
                setLastError(QString::fromUtf8(refusal.what()));
                announceRefused(last_error_);
            }
        }
        if (!self) return;
        staging_load_ = 0;
        if (const auto found = settling_loads_.find(id); found != settling_loads_.end()) {
            pending.copy = std::move(found->second.copy);
            settling_loads_.erase(found);
        }
        plan = std::move(staged_plan_);
        staged_plan_.reset();
        if (!staged || !plan) {
            pending.copy.release();
            disconnect(pending.watch);
            emit loadingDataChanged();
            endLoadWork();
            if (self && !retired_) emit dataLoadSettled(id, false);
            return;
        }
    }
    prepareLoadPlan(std::move(pending), std::move(*plan), std::move(choices));
}

QString ProjectViewModel::essentialKey(const ReadPreview& preview, const std::string& item) {
    QString name = QString::fromStdString(item);
    if (preview.bank.isEmpty() && preview.bank_file.isEmpty()) return name;
    return preview.bank_file.isEmpty() ? name + u'@' + preview.bank : name + u'@' + preview.bank + u'@' + preview.bank_file;
}

std::vector<std::pair<std::string, double>> ProjectViewModel::answersFor(const ReadPreview& preview,
                                                                         const QHash<QString, double>& answers) {
    std::vector<std::pair<std::string, double>> found;
    for (const edi::EssentialValue& missing : preview.missing) {
        const QString key = essentialKey(preview, missing.item);
        if (const auto answer = answers.constFind(key); answer != answers.cend()) found.emplace_back(missing.item, *answer);
    }
    return found;
}

// A route makes the patterns of a file in the file's order, as the previews have them.
std::vector<ProjectViewModel::PatternKey> ProjectViewModel::plannedPatterns(const LoadPlan& plan) {
    std::vector<PatternKey> patterns;
    std::map<std::string, std::size_t> made;
    for (std::size_t k = 0; k < plan.produced.size(); ++k) {
        const std::string file = plan.files.empty() ? std::string() : plan.files[std::min(k, plan.files.size() - 1)];
        patterns.push_back({file, made[file]++});
    }
    return patterns;
}

ProjectViewModel::PatternKey ProjectViewModel::LoadChoices::previewed(PatternKey pattern) const {
    const auto count = static_cast<std::size_t>(
        std::ranges::count_if(patterns, [&pattern](const auto& entry) { return entry.first.file == pattern.file; }));
    if (count != 0) pattern.at %= count;
    return pattern;
}

edi::DataLoadOptions ProjectViewModel::optionsFor(const std::optional<LoadChoices>& choices, PatternKey pattern,
                                                  const edi::ExperimentBase& loaded) {
    edi::DataLoadOptions options = edi::default_load_options(loaded);
    if (!choices) return options;
    if (const auto found = choices->patterns.find(choices->previewed(std::move(pattern))); found != choices->patterns.end()) {
        options.essentials = found->second.essentials;
        options.regions = found->second.regions;
    }
    options.excluded_regions = choices->excluded_regions;
    options.background = choices->background;
    options.scale = choices->scale;
    return options;
}

// The estimates of the background and the scale calculate the whole project: not while another experiment lacks its data.
namespace {
// The fitted backgrounds before a load, which clears the fit's list.
struct FittedBefore {
    explicit FittedBefore(const edi::Project& project) : fitted(edi::fitted_backgrounds(project)) {
        for (const auto& experiment : project.experiments) names.insert(experiment->name.value());
    }
    // By its name; the values find one the load renamed after a detector bank.
    bool of(const edi::ExperimentBase& loaded) const {
        if (names.contains(loaded.name.value())) return fitted.contains(loaded.name.value());
        const std::vector<double> held = edi::background_values(edi::capture_background(loaded));
        return std::ranges::any_of(fitted, [&held](const auto& one) { return one.second == held; });
    }
    std::map<std::string, std::vector<double>> fitted;
    std::set<std::string> names;
};
}  // namespace

static edi::DataLoadOutcome apply_load(edi::Project& project, std::size_t at, edi::DataLoadOptions options,
                                       const FittedBefore& before) {
    const bool waits = (options.background || options.scale) && !uncalculated_notice(project).isEmpty();
    const bool background = options.background;
    if (waits) options.background = options.scale = false;
    edi::DataLoadOutcome outcome = edi::apply_load_options(project, at, options, before.of(*project.experiments[at]));
    if (waits && !background) outcome.scaled.emplace();
    if (waits && background) {
        outcome.background_kept = false;
        outcome.background_note = "other experiments have no measured data yet; its phase scales were left as they were too";
    }
    return outcome;
}

void ProjectViewModel::prepareLoadPlan(PendingLoad pending, LoadPlan plan, std::optional<LoadChoices> choices) {
    // The options on the plan's detached project, off the GUI thread (edi ADR-0110): the detector's defaults, the
    // background estimate and the scale's calculation all run here; the live project waits untouched.
    const int id = pending.id;
    pending.asking = false;
    pending.preparing = true;
    pending.preparing_text = tr("Preparing %1").arg(plan.files.empty() ? QString() : QFileInfo(QString::fromStdString(plan.files.front())).fileName());
    const auto cancelled = pending.cancelled;
    // Chosen before the read, else in the popup; a route that linked the files itself leaves nothing to link here.
    const bool linked = !plan.linked && plan.produced.size() == 1 &&
                        (pending.stored_copy ? !*pending.stored_copy : choices && !choices->copy);
    plan.linked = plan.linked || linked;
    const CollectionOrigin origin = pending.origin;
    std::shared_ptr<edi::Project> next = plan.next;
    std::vector<std::size_t> produced = plan.produced;
    std::vector<PatternKey> patterns = plannedPatterns(plan);
    // Where each experiment's data can be read again, found here off the GUI thread: the files are hashed and read
    // once.
    plan.places = std::make_shared<std::vector<std::optional<edi::DataPlace>>>(produced.size());
    auto places = plan.places;
    std::vector<Reread> rereads = plan.rereads;
    std::vector<std::string> files = plan.files;
    pending.plan = std::move(plan);
    pending_load_ = std::move(pending);
    // Preparing is named after a second of its own; reading, when named, stays until then.
    load_timer_.start();
    const QPointer<ProjectViewModel> self(this);
    run_in_background([self, id, cancelled, next, produced = std::move(produced), patterns = std::move(patterns),
                       choices = std::move(choices), linked, origin, places, rereads = std::move(rereads),
                       files = std::move(files),
                       before = FittedBefore(*project_)] {
        LoadNotes notes;
        QString error;
        try {
            // The scan's every file, not only the first one read for the chart, before the project takes any.
            edi::check_new_scan_files(*next, [cancelled] { return cancelled->load(); });
            for (std::size_t k = 0; k < produced.size() && !cancelled->load(); ++k) {
                const std::size_t at = produced[k];
                if (at >= next->experiments.size()) continue;
                const std::string& file = patterns[k].file;
                const edi::BraggPdExperiment& bank = *next->experiments[at];
                edi::DataLoadOptions options = optionsFor(choices, patterns[k], bank);
                if (choices)
                    options.essentials = takeNewFields(*next->experiments[at], *choices, patterns[k], std::move(options.essentials));
                notes.emplace_back(bank.name.value(), apply_load(*next, at, options, before));
                // ADR-0130: the storage choice. Linked, the experiment keeps its data in this session and saves the
                // collection entry or web address with the digest of the bytes received.
                // A local file is linked by its path, as Load N datasets as links a folder's files.
                if (linked) {
                    if (const std::string refusal = edi::linked_data_refusal(*next->experiments[at], file); !refusal.empty())
                        throw std::invalid_argument(refusal);
                    if (origin.id.isEmpty() && origin.url.isEmpty()) {
                        next->experiments[at]->data_path =
                            declared_folder(next->path, QString::fromStdString(file)).toStdString();
                    } else if (const QString refusal = link_downloaded(*next->experiments[at], origin, file);
                               !refusal.isEmpty()) {
                        throw std::invalid_argument(refusal.toStdString());
                    }
                }
            }
        } catch (const std::exception& refusal) {
            error = QString::fromUtf8(refusal.what());
        }
        for (std::size_t k = 0; error.isEmpty() && !cancelled->load() && k < produced.size(); ++k) {
            if (k < rereads.size() && rereads[k] && !files.empty() && produced[k] < next->experiments.size())
                (*places)[k] = checkedPlace(*next->experiments[produced[k]], files[std::min(k, files.size() - 1)],
                                            rereads[k]);
        }
        QMetaObject::invokeMethod(
            QCoreApplication::instance(),
            [self, id, notes = std::move(notes), error]() {
                if (self && !self->retired_) self->publishLoadPlan(id, notes, error);
            },
            Qt::QueuedConnection);
    });
}

void ProjectViewModel::publishLoadPlan(int id, const LoadNotes& notes, const QString& error) {
    if (!pending_load_ || pending_load_->id != id || !pending_load_->plan) return;  // dropped meanwhile: cleaned up then
    const LoadPlan plan = std::move(*pending_load_->plan);
    PendingLoad pending = std::move(*pending_load_);
    pending_load_.reset();
    disconnect(pending.watch);
    const QPointer<ProjectViewModel> self(this);
    const NewLoad fresh(*this, pending.for_new);
    emit loadingDataChanged();
    endLoadWork();
    if (!self || retired_) return;
    // Held here while the publication runs: the edit that applies it hands it to the project, and this attempt's own
    // refusals remove it before they are announced.
    settling_loads_[id].copy = std::move(pending.copy);
    QString refusal = error;
    if (refusal.isEmpty() && revision_ != plan.revision)
        refusal = tr("The project changed while the data was prepared, so nothing was loaded: load it again.");
    // Save As moves the folder a copied scan or series is recorded against, and a whole-project publication would
    // bring the old path back: refused, and the copy in the old folder goes.
    if (refusal.isEmpty() && project_->path != plan.path)
        refusal = tr("The project was saved to another folder while the data was prepared, so nothing was loaded: "
                     "load it again.");
    if (!refusal.isEmpty()) {
        releaseLoadCopy(id);
        setLastError(refusal);
        announceLoadRefused(id, refusal);
    } else {
        try {
            const int outer = std::exchange(publishing_load_, id);
            const auto done = qScopeGuard([self, outer] {
                if (!self) return;
                self->publishing_load_ = outer;
            });
            // One action: the load, the switch to Joint it makes and its folder are undone together on a refusal.
            const PublicationScope publication(*this);
            (void)publishPlan(plan, notes);
        } catch (const std::exception& problem) {
            releaseLoadCopy(id);  // nothing if the publication had applied: the project holds it then
            if (self && !retired_) {
                setLastError(QString::fromUtf8(problem.what()));
                announceLoadRefused(id, last_error_);
            }
        }
    }
    if (!self) return;
    // Settled by its own receipt: loaded exactly when an edit of this publication applied, whatever came after it.
    SettlingLoad settled;
    if (auto found = settling_loads_.find(id); found != settling_loads_.end()) {
        settled = std::move(found->second);
        settling_loads_.erase(found);
    }
    if (settled.applied) {
        settled.copy.transfer();
    } else {
        settled.copy.release();
    }
    // A load that applied and still waits for its first calculation ends with it (settleLoads).
    if (settled.applied && awaitsLoad(id)) return;
    emit dataLoadSettled(id, settled.applied);
}

bool ProjectViewModel::stageLoadPlan(LoadPlan plan) {
    plan.path = project_->path;  // the save location the plan was built against (edi ADR-0126)
    if (second_phase_) {
        staged_plan_ = std::move(plan);
        return true;
    }
    if (loading_new_ > 0) return planNewLoad(std::move(plan));
    return completePlanNow(plan);
}

bool ProjectViewModel::completePlanNow(const LoadPlan& plan) {
    // A route applying in its own call (the assistant's admitted input, a non-local file): the defaults, prepared
    // and published here. The assistant asks essential values beforehand through its own cards (edi ADR-0058).
    const QPointer<ProjectViewModel> self(this);
    LoadNotes notes;
    try {
        edi::check_new_scan_files(*plan.next);
        const FittedBefore before(*project_);
        for (const std::size_t at : plan.produced) {
            if (at >= plan.next->experiments.size()) continue;
            const edi::BraggPdExperiment& bank = *plan.next->experiments[at];
            edi::DataLoadOptions options = edi::default_load_options(bank);
            if (widget_file_input_) {
                options.background = widget_file_input_->background;
                options.excluded_regions = widget_file_input_->excluded_regions;
            }
            notes.emplace_back(bank.name.value(), apply_load(*plan.next, at, options, before));
        }
    } catch (const std::exception& refusal) {
        if (self && !retired_) {
            setLastError(QString::fromUtf8(refusal.what()));
            announceRefused(last_error_);
        }
        return false;
    }
    if (!self || retired_) return false;
    const PublicationScope publication(*this);  // one action with what it switches, as a staged load
    return publishPlan(plan, notes);
}

// The banks of a load in the order they are kept in, now that the values typed for them are in
// (ADR-0134).
void ProjectViewModel::orderLoadedBanks(LoadPlan& plan) {
    edi::Project& next = *plan.next;
    if (!plan.first_data || plan.files.size() != plan.produced.size() ||
        std::ranges::any_of(plan.produced,
                            [&next](std::size_t at) { return at >= next.experiments.size(); }))
        return;
    std::vector<const edi::BraggPdExperiment*> banks;
    banks.reserve(plan.produced.size());
    for (const std::size_t at : plan.produced) banks.push_back(next.experiments[at].get());
    // A file of several banks is a measurement of its own; files of one each are one together.
    std::vector<std::string> measurements = plan.files;
    if (std::set(measurements.begin(), measurements.end()).size() == measurements.size())
        measurements.assign(measurements.size(), {});
    const std::vector<std::size_t> order = edi::loaded_bank_order(banks, measurements);
    if (std::ranges::is_sorted(order)) return;
    std::vector<edi::ItemVec<edi::BraggPdExperiment>::Ptr> held(next.experiments.begin(),
                                                                next.experiments.end());
    const auto reordered = [&order](const auto& list) {
        auto moved = list;
        for (std::size_t i = 0; i < order.size() && list.size() == order.size(); ++i)
            moved[i] = list[order[i]];
        return moved;
    };
    for (std::size_t i = 0; i < order.size(); ++i)
        held[plan.produced[i]] = next.experiments[plan.produced[order[i]]];
    next.experiments.assign(std::move(held));
    next.adopt_experiments();
    plan.files = reordered(plan.files);
    plan.rereads = reordered(plan.rereads);
    if (plan.places)
        plan.places =
            std::make_shared<std::vector<std::optional<edi::DataPlace>>>(reordered(*plan.places));
}

bool ProjectViewModel::publishPlan(LoadPlan plan, const LoadNotes& notes) {
    const QPointer<ProjectViewModel> self(this);
    orderLoadedBanks(plan);
    // Before the edit is recorded, so its step keeps the places instead of the data. A plan completed in this call
    // finds them here.
    for (std::size_t i = 0; i < plan.produced.size() && plan.produced[i] < plan.next->experiments.size(); ++i) {
        const edi::BraggPdExperiment& loaded = *plan.next->experiments[plan.produced[i]];
        if (plan.places) {
            if (i >= plan.places->size()) continue;
            if (const auto& place = (*plan.places)[i]) noteDataPlace(loaded, *place);
        } else if (i < plan.rereads.size() && plan.rereads[i] && !plan.files.empty()) {
            if (auto place = checkedPlace(loaded, plan.files[std::min(i, plan.files.size() - 1)], plan.rereads[i]))
                noteDataPlace(loaded, std::move(*place));
        }
    }
    const edi::History::Id before = newestStep();
    if (!plan.publish || !plan.publish(plan, notes)) return false;
    if (self && !retired_ && plan.linked) keepLinkedOnSave(stepAfter(before));
    return true;
}

// A file the user chose to link stays linked when the project is saved: the save's copy rule would otherwise copy small
// linked data back in (ADR-0069 point 5). This session only, unless a mode is already chosen, and only while the load
// stands: its Undo, or its refusal by the calculation, takes the choice back, and its Redo makes it again.
void ProjectViewModel::keepLinkedOnSave(edi::History::Id load) {
    if (include_data_on_save_.has_value()) return;
    linked_load_ = load;
    include_data_on_save_ = QStringLiteral("linked");
    emit includeDataOnSaveChanged();
}

void ProjectViewModel::followLinkedLoad(edi::History::Id step, bool stands) {
    if (step == 0 || step != linked_load_ || stands == include_data_on_save_.has_value()) return;
    if (stands) {
        include_data_on_save_ = QStringLiteral("linked");
    } else {
        include_data_on_save_.reset();
    }
    emit includeDataOnSaveChanged();
}

bool ProjectViewModel::applyDataLoad(const QList<DataLoadAnswer>& essentials, bool excludedRegions,
                                     bool background, bool scale, bool copy) {
    if (!pending_load_ || !pending_load_->asking) return false;
    if (!pending_load_->for_new && userEditsShownFit()) {
        announceRefusal(shownFitEditRefusal());
        dropDataLoad();  // its question is answered and closed
        return false;
    }
    PendingLoad pending = std::move(*pending_load_);
    pending_load_.reset();
    const QPointer<ProjectViewModel> self(this);
    const DataLoadQuestion question = std::exchange(data_load_question_, {});
    const bool linkable = question.linkable;
    emit dataLoadQuestionChanged();
    if (!self || retired_) return false;
    const LoadAnswer answer{essentials, excludedRegions, background, scale, copy || !linkable};
    if (pending.for_new) {
        keepNewLoad(std::move(pending), question, answer);
        return true;
    }
    LoadChoices parsed = choicesFrom(pending, answer);
    std::map<std::string, ReadOutcome> outcomes = std::move(pending.outcomes);
    proceedDataLoad(std::move(pending), std::move(outcomes), std::move(parsed));
    return true;
}

ProjectViewModel::LoadChoices ProjectViewModel::choicesFrom(const PendingLoad& pending, const LoadAnswer& answer) {
    LoadChoices parsed;
    QHash<QString, double> answers;
    for (const DataLoadAnswer& value : answer.essentials) answers.insert(value.item, value.value);
    for (const ReadPreview& preview : pending.previews)
        parsed.patterns[preview.pattern] = {answersFor(preview, answers), preview.regions};
    parsed.excluded_regions = answer.excluded_regions;
    parsed.background = answer.background;
    parsed.scale = answer.scale;
    parsed.copy = answer.copy;
    return parsed;
}

bool ProjectViewModel::applyDataLoadDefaults(bool background) {
    QList<DataLoadAnswer> essentials;
    essentials.reserve(data_load_question_.essentials.size());
    for (const DataLoadEssential& value : data_load_question_.essentials) {
        // An optional value the experiment does not hold stays empty, as the popup leaves it.
        if (value.optional && !value.present) continue;
        essentials.append(DataLoadAnswer{value.item, value.value});
    }
    return applyDataLoad(essentials, true, background, true, data_load_question_.copy);
}

QString ProjectViewModel::essentialValueRefusal(const QString& item, double value) {
    for (const DataLoadRefusal& refusal : essentialDraftRefusals({DataLoadAnswer{item, value}})) {
        if (refusal.item == item) return refusal.message;
    }
    return {};
}

QList<DataLoadRefusal> ProjectViewModel::essentialDraftRefusals(const QList<DataLoadAnswer>& draft) {
    if (!pending_load_ || !pending_load_->asking) return {};
    QMap<QString, QString> refused;
    // Every experiment of the load that lacks a value, as the load would make it: each answer alone (the Main tab's rule,
    // a wavelength the calculation cannot hold included), then the answers together (the X-ray pair), as the apply checks
    // them.
    QHash<QString, double> answers;
    for (const DataLoadAnswer& answer : draft) {
        if (std::isfinite(answer.value)) answers.insert(answer.item, answer.value);
        else refused.insert(answer.item, tr("Enter a number"));
    }
    edi::LoadOptionCheck check(*project_);
    for (ReadPreview& preview : pending_load_->previews) {
        edi::DataLoadOptions options;
        options.essentials = answersFor(preview, answers);
        if (!preview.checked || preview.checked->revision != revision_ || preview.checked->answers != options.essentials) {
            ReadPreview::Checked checked{revision_, options.essentials, {}};
            if (!options.essentials.empty()) {
                ++draft_checks_.patterns;
                try {
                    for (const auto& [item, refusal] : check.refusals(*preview.experiment, options)) {
                        const QString name = essentialKey(preview, item);
                        if (!checked.refused.contains(name))
                            checked.refused.insert(name, field_refusal(QString::fromUtf8(refusal.c_str())));
                    }
                } catch (const std::exception& refusal) {
                    checked.refused.insert(essentialKey(preview, options.essentials.front().first), QString::fromUtf8(refusal.what()));
                }
            }
            preview.checked = std::move(checked);
        }
        // NOLINTNEXTLINE(bugprone-unchecked-optional-access): set just above when it was not
        for (const auto& [name, refusal] : preview.checked->refused.asKeyValueRange())
            if (!refused.contains(name)) refused.insert(name, refusal);
    }
    draft_checks_.project_copies += check.project_copies();
    QList<DataLoadRefusal> result;
    result.reserve(refused.size());
    for (auto it = refused.cbegin(); it != refused.cend(); ++it) {
        result.append(DataLoadRefusal{it.key(), it.value()});
    }
    return result;
}

void ProjectViewModel::setAskDataLoadOptions(bool ask) {
    if (ask_data_load_options_ == ask) return;
    ask_data_load_options_ = ask;
    emit askDataLoadOptionsChanged();
}

void ProjectViewModel::previewRegions(ReadPreview& preview) {
    for (const edi::DetectedRegion& found : edi::detect_excluded_regions(*preview.experiment))
        if (!found.unmeasured) preview.regions.emplace_back(found.start, found.end);
    // Also on an axis that waits for the user's calibration, where no region can be placed yet.
    preview.unmeasured = edi::unmeasured_runs(*preview.experiment).size();
}

DataLoadQuestion ProjectViewModel::dataLoadQuestionFor(const PendingLoad& pending) const {
    const std::vector<ReadPreview>& previews = pending.previews;
    if (previews.empty()) return {};
    DataLoadQuestion question;
    question.timeOfFlight = true;
    bool others = false;  // a region of measured points: the direct beam or a noisy end
    QSet<QString> seen;
    const auto ask = [&question, &seen](const ReadPreview& preview, const edi::EssentialValue& value) {
        const QString name = QString::fromStdString(value.item);
        const QString item = essentialKey(preview, value.item);
        // A detector with a field of its own is asked for its DIFC alone; the terms beside it start at zero.
        if (item != name && name != QStringLiteral("instrument.calib_d_to_tof_linear")) return;
        if (seen.contains(item)) return;
        seen.insert(item);
        question.essentials.append(DataLoadEssential{item, value.value, value.present, value.optional, name, preview.bank,
                                                     QFileInfo(preview.bank_file).fileName()});
    };
    // Create experiment's own fields hold what the first pattern lacks.
    if (pending.for_new)
        for (const edi::EssentialValue& value : previews.front().missing) seen.insert(essentialKey(previews.front(), value.item));
    for (const ReadPreview& preview : previews) {
        for (const edi::EssentialValue& value : preview.missing) ask(preview, value);
        const edi::BraggPdExperiment& experiment = *preview.experiment;
        const bool powder = experiment.experiment_type.effective_sample_form() == edi::SampleFormEnum::POWDER;
        const bool constant_wavelength = experiment.effective_beam_mode() == edi::BeamModeEnum::CONSTANT_WAVELENGTH;
        question.detector = question.detector || (powder && !experiment.reflections);
        question.powder = question.powder || powder;
        question.timeOfFlight = question.timeOfFlight && !constant_wavelength;
        question.hasRegions = question.hasRegions || !preview.regions.empty() ||
                              (preview.unmeasured > 0 && experiment.pending_axis.empty());
        question.hasUnmeasured = question.hasUnmeasured || preview.unmeasured > 0;
        others = others || !preview.regions.empty();
    }
    question.onlyUnmeasured = question.hasUnmeasured && !others;
    // ADR-0130 and I9: one measured-data file, local or from a collection or a web address, always shows its storage
    // choice, preset by ADR-0069's rule. An HDF5 series keeps its own Keep linked choice.
    if (!pending.stored_copy && previews.size() == 1 && previews.front().experiment->data_member.empty() &&
        !previews.front().copy_only) {
        const bool online = !pending.origin.id.isEmpty() || !pending.origin.url.isEmpty();
        const qint64 bytes =
            online ? pending.origin_bytes : QFileInfo(QString::fromStdString(previews.front().pattern.file)).size();
        question.linkable = true;
        question.online = online;
        question.copy = copied_by_default(1, bytes);
    }
    if (!ask_data_load_options_ && question.essentials.isEmpty() && !question.linkable) return {};
    question.active = true;
    return question;
}

QString ProjectViewModel::projectChangedWhileRead() {
    return tr("The project changed while the data was read, so nothing was loaded: load it again.");
}

QString ProjectViewModel::changedWhileRead(const QString& file, const std::string& experiment) {
    return tr("%1 was read for the experiment as it was; '%2' changed its sample form or beam mode while the file was "
              "read, so nothing was loaded: load it again.")
        .arg(QFileInfo(file).fileName(), QString::fromStdString(experiment));
}

void ProjectViewModel::dropDataLoad(const QString& refusal) {
    if (!pending_load_) return;
    const int id = pending_load_->id;
    const NewLoad fresh(*this, pending_load_->for_new);
    pending_load_->cancelled->store(true);  // the job stops between files and only cleans up
    disconnect(pending_load_->watch);
    const bool asking = pending_load_->asking;
    const bool job_copies = pending_load_->job_copies;
    pending_load_.reset();  // asking or preparing, its ScanCopy removes the copied folder; reading, the job does
    if (asking) {
        // Cancel in the popup: the load's reads are dropped and nothing changes.
        data_load_question_ = {};
        emit dataLoadQuestionChanged();
    }
    const QPointer<ProjectViewModel> self(this);
    emit loadingDataChanged();
    endLoadWork();
    if (self && !retired_ && !refusal.isEmpty()) {
        setLastError(refusal);
        announceLoadRefused(id, refusal);
    }
    // A job still writing a copied folder settles the load once it has removed it.
    if (self && !job_copies) emit dataLoadSettled(id, false);
}

void ProjectViewModel::cancelDataLoad() {
    if (save_copy_) save_copy_->stopped = true;
    else dropDataLoad();
}

void ProjectViewModel::showLoadWork() {
    if (!pending_load_ || pending_load_->asking) return;
    load_text_ = pending_load_->preparing ? pending_load_->preparing_text : pending_load_->text;
    emit readingDataChanged();
}

void ProjectViewModel::endLoadWork() {
    load_timer_.stop();
    if (load_text_.isEmpty()) return;
    load_text_.clear();
    emit readingDataChanged();
}

edi::PlainDataLoad ProjectViewModel::readDataFile(const edi::BraggPdExperiment& experiment, const std::string& reader,
                                                  const std::string& source, bool take_file_name,
                                                  const edi::DatasetBanks& banks) {
    // A structure or experiment file has no rows to read: said as what it is.
    const auto refused = [&source](const QString& refusal) {
        return edi::IoError(refusal_in_place(refusal, QString::fromStdString(source), LoadPlace::Datasets).toStdString());
    };
    if (!second_phase_) {
        try {
            return edi::experiment_with_plain_data(experiment, reader, source, take_file_name, banks);
        } catch (const edi::IoError& refusal) {
            throw refused(QString::fromUtf8(refusal.what()));
        }
    }
    const auto found = preread_.find(reader);
    if (found == preread_.end())
        throw edi::IoError(projectChangedWhileRead().toStdString());
    ReadOutcome outcome = std::move(found->second);
    preread_.erase(found);
    if (!outcome.error.isEmpty()) throw refused(outcome.error);
    if (!outcome.read || !edi::read_fits(*outcome.read, experiment))
        throw edi::IoError(changedWhileRead(QString::fromStdString(source), experiment.name.value()).toStdString());
    return edi::experiment_with_read(experiment, std::move(*outcome.read), take_file_name, banks);
}

bool ProjectViewModel::createStructure() {
    if (heldForShownFit()) return false;
    const PublicationScope publication(*this);
    const QPointer<ProjectViewModel> self(this);
    const auto input = widget_creation_input_;
    const CreationAction actual{CreationAction::Kind::StructureAppend};
    // Refuse a new invocation before factory/history work. A consumed receipt
    // belongs to the earlier invocation, even if its outcome was successful.
    if (widget_input_executing_ || widget_input_ || widget_relation_input_ || widget_background_input_ || widget_file_input_)
        return false;
    if (input && (input->consumed || input->expected.kind != actual.kind || input->expected.row != actual.row ||
        input->expected.field != actual.field || input->expected.text != actual.text || input->expected.number != actual.number))
        return false;
    QString readiness;
    {
        // Only this exact unconsumed input may enter its original readiness
        // check; restore execution before any publication or factory work.
        const bool previous = widget_input_executing_;
        const auto release = qScopeGuard([self, previous] { if (self) self->widget_input_executing_ = previous; });
        widget_input_executing_ = bool(input);
        readiness = editReadinessRefusal(false);
    }
    if (!readiness.isEmpty()) {
        setLastError(readiness);
        if (self && !retired_) announceRefused(readiness);
        return false;
    }
    edi::Project& project = *project_;
    // The first free name of the form structure1, structure2, …
    std::string name;
    for (int n = 1; name.empty(); ++n) {
        const std::string candidate = "structure" + std::to_string(n);
        const bool held = std::any_of(project.structures.begin(), project.structures.end(), [&candidate](const auto& item) {
            return folded_name(edi::KeyTraits<edi::Structure>::canonical(item->name)) == candidate;
        });
        name = held ? std::string() : candidate;
    }
    // easydiffractionbeta's default phase (easyDiffractionApp/Logic/Model.py, _DEFAULT_CIF_BLOCK), under the new name.
    // The block names no Wyckoff letter; the site at the origin is P b n m's position a.
    const std::string text = "data_" + name +
                             "\n\n_edi.schema_version 3\n\n_space_group.name_h_m \"P b n m\"\n\n"
                             "_cell.length_a 10.\n_cell.length_b 6.\n_cell.length_c 5.\n"
                             "_cell.angle_alpha 90.\n_cell.angle_beta 90.\n_cell.angle_gamma 90.\n\n"
                             "loop_\n_atom_site.id\n_atom_site.type_symbol\n_atom_site.fract_x\n_atom_site.fract_y\n"
                             "_atom_site.fract_z\n_atom_site.wyckoff_letter\n_atom_site.occupancy\n_atom_site.adp_type\n"
                             "_atom_site.adp_iso\nO O 0. 0. 0. a 1. Biso 0.\n";
    const StepRecorder step(*this, edi::Footprint::document());
    QString error;
    try {
        auto structure = edi::structure_from_edi_text(text);
        if (input && input->bounded_result && !assistant_result_name(structure.name.value())) {
            input->consumed = true; input->result_identity_refused = true;
            input->outcome.message = tr("The generated structure identity exceeds the assistant result limit; no edit was made");
            return false;
        }
        error = apply_creation_control(edi::Edit::add_structure(project, structure), true, actual);
    } catch (const std::exception& refusal) {
        error = input ? original_input_error(refusal.what()) : QString::fromUtf8(refusal.what());
    }
    const bool applied = input ? input->outcome.applied : error.isEmpty();
    if (!self || retired_) return applied;
    if (!error.isEmpty()) { setLastError(error); if (self && !retired_) announceRefused(error); return applied; }
    {
        // History availability is part of this publication, including manual
        // Create: a synchronous observer cannot start another edit or Undo it.
        const bool previous = editing_;
        const auto release = qScopeGuard([self, previous] { if (self) self->editing_ = previous; });
        editing_ = true;
        syncUndo();
    }
    if (!self || retired_) return applied;
    setCurrentStructureIndex(static_cast<int>(structure_models_.size()) - 1);
    qCInfo(lcApp, "structure added");
    return applied;
}

bool ProjectViewModel::nameTermsByOrder() {
    if (current_experiment_ < 0 || current_experiment_ >= static_cast<int>(project_->experiments.size())) {
        return false;
    }
    edi::ExperimentBase& experiment = *project_->experiments[static_cast<std::size_t>(current_experiment_)];
    std::vector<std::string> ids = edi::order_term_ids(experiment);
    if (std::equal(ids.begin(), ids.end(), experiment.background_terms.begin(), experiment.background_terms.end(),
                   [](const std::string& id, const auto& term) { return id == term->id.value(); })) {
        return true;
    }
    const StepRecorder step(*this, edi::Footprint::experiment(experiment));
    const QString error = apply_background_edit(experiment, edi::Edit::background_term_ids(experiment, std::move(ids)), true);
    if (!error.isEmpty()) {
        announceRefused(error);
        return false;
    }
    syncUndo();
    return true;
}

bool ProjectViewModel::namePointsByPosition() {
    const PublicationScope publication(*this);
    const QPointer<ProjectViewModel> self(this);
    const auto input = widget_background_input_;
    const bool previous = widget_input_executing_;
    const auto release = qScopeGuard([self, previous] { if (self) self->widget_input_executing_ = previous; });
    if (current_experiment_ < 0 || current_experiment_ >= static_cast<int>(project_->experiments.size())) {
        return false;
    }
    edi::ExperimentBase& experiment = *project_->experiments[static_cast<std::size_t>(current_experiment_)];
    if (input) {
        if (!input->names || input->consumed || input->experiment != &experiment || input->members.size() != experiment.background.size()) return false;
        for (std::size_t i=0;i<input->members.size();++i)
            if (input->members[i] != experiment.background[i].get()) return false;
        input->consumed = true; widget_input_executing_ = true;
    }
    std::vector<std::string> ids = edi::position_point_ids(experiment);
    if (std::equal(ids.begin(), ids.end(), experiment.background.begin(), experiment.background.end(),
                   [](const std::string& id, const auto& point) { return id == point->id.value(); })) {
        return true;
    }
    if(const auto refusal=estimated_background_refusal(experiment);!refusal.isEmpty()){announceRefused(refusal);return false;}
    const auto edit = edi::Edit::background_point_ids(experiment, std::move(ids));
    const StepRecorder step(*this, edit.footprint());
    EditOutcome result = applyEdit(edit, true);
    if (input) input->outcome=result;
    if (!self || retired_) return result.applied;
    try { syncUndo(); }
    catch (...) {
        if (!result.applied) throw;
        result.published=false;result.message=tr("Background IDs and Undo were retained; presentation was incomplete");
        if(input)input->outcome=result;
        holdPublicationFailure(result.message);
    }
    if (!result.applied) { announceRefused(result.message); return false; }
    return true;
}

bool ProjectViewModel::estimateBackground() { return estimateBackgroundFor(nullptr,nullptr,true).applied; }

ProjectViewModel::EditOutcome ProjectViewModel::estimateBackgroundOutcome(EditOutcome* receipt) { return estimateBackgroundFor(nullptr,receipt); }

ProjectViewModel::EditOutcome ProjectViewModel::estimateBackgroundFor(const edi::ExperimentBase* expected,EditOutcome* receipt,bool announce,bool measured_alone) {
    const PublicationScope publication(*this);
    const QPointer<ProjectViewModel> self(this);
    EditOutcome local;
    EditOutcome& result=receipt?*receipt:local;
    result={false,false,tr("The native Estimate was refused before changing the background")};
    const QString applied_warning=tr("The background was estimated and Undo retained; presentation was incomplete");
    // The button's caller has nowhere to put the reason, so it is said here; the assistant reads it from the result.
    const auto refuse=[&](const QString& message){
        result.message=message;
        const EditOutcome refused=result;
        if(announce && self && !retired_)announceRefused(message);
        return refused;
    };
    const auto original_receipt=estimate_receipt_;
    estimate_receipt_=&result;
    const auto release=qScopeGuard([self,original_receipt]{if(self)self->estimate_receipt_=original_receipt;});
    try {
        // Before the estimate is worked out: the shown fit first, so the reason is the same between its stages and in one.
        if(heldForShownFit()){result.message=shownFitEditRefusal();return result;}
        if(const auto refusal=editReadinessRefusal(false);!refusal.isEmpty())return refuse(refusal);
        if(fit_ && fit_->running())return refuse(tr("The project cannot be edited while a fit is running"));
        if(current_experiment_<0 || current_experiment_>=static_cast<int>(project_->experiments.size()))return result;
        const auto member=project_->experiments[static_cast<std::size_t>(current_experiment_)];
        if(expected && member.get()!=expected){result.message=tr("The originally requested Estimate experiment is no longer selected");return result;}
        const auto selected=[&]{return self && !retired_ && current_experiment_>=0 && current_experiment_<static_cast<int>(project_->experiments.size()) &&
            project_->experiments[static_cast<std::size_t>(current_experiment_)]==member;};
        const auto revision=revision_;
        const auto current=[&]{return self && !retired_ && revision_==revision && current_experiment_>=0 &&
            current_experiment_<static_cast<int>(project_->experiments.size()) && project_->experiments[static_cast<std::size_t>(current_experiment_)]==member;};
        const auto options=edi::background_estimate_options(*member);
        auto source=options;
        if(measured_alone)source.use_model="ignore";
        auto estimate=edi::estimate_background(*member,source);
        const auto summary=QString::fromStdString(estimate.summary);
        const auto reason=options.use_model=="auto"&&!measured_alone?estimate.model_reason:std::string();
        for(const auto& warning:estimate.warnings){emit message(QString::fromStdString(warning));if(!current())return result;}
        if(estimate.points.empty() && estimate.terms.empty())return result;
        const auto edit=edi::Edit::background_estimate(*member,std::move(estimate),options);
        if(!current())return result;
        const StepRecorder step(*this,edit.footprint());
        // LivePreview pins result.applied before any scientific publication callback.
        const auto applied=applyEdit(edit,true);
        result=applied;
        if(!result.applied)return refuse(result.message);
        if(!selected()){result.published=false;result.message=applied_warning;return result;}
        syncUndo();
        if(!selected()){result.published=false;result.message=applied_warning;return result;}
        emit message(summary);
        if(!selected()){result.published=false;result.message=applied_warning;return result;}
        postAutoModelReason(member->name,reason);
        if(!selected()){result.published=false;result.message=applied_warning;return result;}
        return result;
    } catch(...) {
        if(result.applied){result.published=false;result.message=applied_warning;}
        else {
            try{throw;}catch(const std::exception& error){try{result.message=QString::fromUtf8(error.what());}catch(...) {}}catch(...) {}
        }
        if(self && !retired_)try{if(result.applied)holdPublicationFailure(result.message);else announceRefused(result.message);}catch(...) {}
        return result;
    }
}

void ProjectViewModel::postAutoModelReason(const std::string& experiment, const std::string& reason) {
    if (reason.empty()) {
        return;
    }
    emit information(tr("%1: calculated peaks %2 (auto subtracts them when at most %3% of the points do).")
                         .arg(QString::fromStdString(experiment), QString::fromStdString(reason),
                              QString::number(100.0 * edi::kAutoModelBelowShare)));
}

bool ProjectViewModel::setParametersShared(const QList<ParameterItem*>& parameters, bool shared) {
    const PublicationScope publication(*this);
    if (const QString refusal = free_refusal(); !refusal.isEmpty()) {
        announceRefused(refusal);
        return false;
    }
    std::map<const edi::Parameter*, std::string> names;
    for (const edi::NamedSlot& slot : edi::named_slots(*project_)) {
        names.emplace(slot.parameter, slot.unique_name);
    }
    std::vector<std::string> changed;
    for (const ParameterItem* item : parameters) {
        if (item == nullptr || !item->isRefinable() || item->isShared() == shared) continue;
        if (const auto found = names.find(item->parameter()); found != names.end()) changed.push_back(found->second);
    }
    if (changed.empty()) return true;
    std::optional<std::string> at;
    if (const std::optional<ShownPoint> point = shownPoint()) at.emplace(point->point);
    const EditOutcome result =
        applyRecordedEdit(edi::Edit::parameters_shared(*project_, std::move(changed), shared, std::move(at)), false);
    if (!retired_ && !result.applied) announceRefused(result.message);
    return result.applied;
}

bool ProjectViewModel::setParametersFree(const QList<ParameterItem*>& parameters, bool free) {
    const PublicationScope publication(*this);
    const QPointer<ProjectViewModel> self(this);
    const auto input = widget_input_;
    const bool previous = widget_input_executing_;
    const auto release = qScopeGuard([self, previous] { if(self)self->widget_input_executing_=previous; });
    if (input) {
        if(input->field!=WidgetParameterInput::Field::FreeGroup || input->consumed || input->free!=free)return false;
        std::size_t expected=0;
        for(const auto* member:input->members) {
            const auto* item=registry_->find(member);
            if(!item || std::count(input->members.begin(),input->members.end(),member)!=1)return false;
            if(item->isFree()!=free && (!free || item->isFittable()))++expected;
        }
        // The menu's Free names every fittable row shown, those already free too: they stay as they are.
        if(expected!=static_cast<std::size_t>(std::count_if(parameters.begin(),parameters.end(),
            [free](const auto* item) {return item && item->isFree()!=free;})))return false;
        for(const auto* item:parameters) {
            if(item && item->isFree()==free)continue;
            if(!item || registry_->find(item->parameter())!=item ||
                std::count(input->members.begin(),input->members.end(),item->parameter())!=1 ||
                std::count(parameters.begin(),parameters.end(),item)!=1 || (free?!item->isFittable():!item->isFree()))return false;
        }
        input->consumed=true;widget_input_executing_=true;
    }
    if (const QString refusal = free_refusal(); !refusal.isEmpty()) {
        announceRefused(refusal);
        return false;
    }
    std::map<const edi::Parameter*, std::string> names;
    for (const edi::NamedSlot& slot : edi::named_slots(*project_)) {
        names.emplace(slot.parameter, slot.unique_name);
    }
    std::vector<std::pair<std::string, bool>> flags;
    for (const ParameterItem* item : parameters) {
        if (item == nullptr || item->isHidden() || (free && !item->isFittable())) {
            // a flag is set only where a fit can vary the value; any is cleared (ADR-0053); a disabled phase's
            // parameter, hidden by edi::ActiveView, is no edit target
            continue;
        }
        const auto found = names.find(item->parameter());
        if (found == names.end() || item->isFree() == free) {
            continue;
        }
        flags.emplace_back(found->second, free);
    }
    if (flags.empty()) {
        if(input)input->outcome={false,true,{}};
        return true;
    }
    const EditOutcome result = applyRecordedEdit(edi::Edit::set_free(*project_, std::move(flags)), false);
    if(input)input->outcome=result;
    if (!self || retired_) return result.applied;
    if (!result.applied) { announceRefused(result.message); return false; }
    return true;
}

bool ProjectViewModel::duplicateStructure() {
    if (heldForShownFit()) return false;
    edi::Project& project = *project_;
    if (current_structure_ < 0 || current_structure_ >= static_cast<int>(project.structures.size())) {
        return false;
    }
    const StepRecorder step(*this, edi::Footprint::document());
    QString error;
    try {
        const edi::Structure& source = *project.structures[static_cast<std::size_t>(current_structure_)];
        error = apply(edi::Edit::add_structure(project, edi::structure_copy(project, source)), true);
    } catch (const std::exception& refusal) {
        error = QString::fromUtf8(refusal.what());
        setLastError(error);
    }
    if (!error.isEmpty()) {
        announceRefused(error);
        return false;
    }
    syncUndo();
    setCurrentStructureIndex(static_cast<int>(structure_models_.size()) - 1);
    return true;
}

namespace {
// The magnetic searches' own worker, so the global pool's long-running work never holds them back.
QThreadPool* magneticPool() {
    static QThreadPool* pool = [] {
        auto* made = new QThreadPool;
        made->setMaxThreadCount(1);
        return made;
    }();
    return pool;
}
}  // namespace

// crysta finds the groups and their irreps in one call that cannot be stopped. One nobody waits for any more is passed
// over if it has not started; one that runs lends its place in the pool until it ends, so the next search starts at
// once. One place is lent at a time, so searches left one after another never pile up.
struct ProjectViewModel::MagneticGraphJob {
    bool begin() {
        const std::scoped_lock lock(mutex);
        running = !left;
        return running;
    }
    void end() {
        const std::scoped_lock lock(mutex);
        running = false;
        if (!std::exchange(lent, false)) return;
        magneticPool()->reserveThread();
        place_lent = false;
    }
    void leave() {
        {
            const std::scoped_lock lock(mutex);
            left = true;
        }
        lend();
    }
    void lend() {
        const std::scoped_lock lock(mutex);
        if (!running || lent || place_lent.exchange(true)) return;
        lent = true;
        magneticPool()->releaseThread();
    }
    std::mutex mutex;
    bool running = false;
    bool left = false;
    bool lent = false;
    static inline std::atomic<bool> place_lent = false;
};

void ProjectViewModel::leaveMagneticGraph() {
    if (const auto job = std::exchange(magnetic_graph_job_, nullptr)) job->leave();
}

bool ProjectViewModel::magneticSearchRunning() const { return magneticPool()->activeThreadCount() > 0; }

QList<MagneticPreset> ProjectViewModel::magneticPresets(int index) const {
    QList<MagneticPreset> out;
    if (index < 0 || index >= static_cast<int>(project_->structures.size())) return out;
    try {
        for (const edi::MagneticPreset& p : edi::magnetic_presets(*project_->structures[static_cast<std::size_t>(index)])) {
            out.push_back({QString::fromStdString(p.k), QString::fromStdString(p.label), QString::fromStdString(p.cell)});
        }
    } catch (const std::exception&) {
        out.push_back({QStringLiteral("0,0,0"), QStringLiteral("Γ"), QString()});
    }
    return out;
}

QList<MagneticSite> ProjectViewModel::magneticSites(int index) const {
    QList<MagneticSite> out;
    if (index < 0 || index >= static_cast<int>(project_->structures.size())) return out;
    const edi::Structure& parent = *project_->structures[static_cast<std::size_t>(index)];
    std::vector<std::string> ticked;
    try {
        ticked = edi::magnetic_default_sites(parent);
    } catch (const std::exception&) {
    }
    for (const auto& site : parent.atom_sites) {
        const std::string id = site->id.value();
        out.push_back({QString::fromStdString(id), QString::fromStdString(site->type_symbol.value()),
                       std::find(ticked.begin(), ticked.end(), id) != ticked.end()});
    }
    return out;
}

QStringList ProjectViewModel::magneticStoredMembers(int index) const {
    QStringList out;
    if (index < 0 || index >= static_cast<int>(project_->structures.size())) return out;
    const auto& vectors = project_->structures[static_cast<std::size_t>(index)]->magnetic->propagation_vectors;
    for (const auto& vector : vectors) {
        const QString written = QString::fromStdString(vector.second);
        const auto arms = magneticArms(index, written);
        out.push_back(arms.isEmpty() ? written : arms.front());
    }
    return out;
}

namespace {

edi::MagneticParentMatch match_magnetic_parent(const edi::Structure& child,
                                               const edi::Structure& parent) {
    if (&child == &parent) return edi::MagneticParentMatch::None;
    try {
        return edi::magnetic_parent_match(child, parent);
    } catch (const std::invalid_argument&) {
        return edi::MagneticParentMatch::None;
    }
}

QStringList magnetic_members_from(const ProjectViewModel& project, const edi::Structure& child,
                                  int parent) {
    QStringList members;
    for (const auto& vector : child.magnetic->propagation_vectors) {
        const QString written = QString::fromStdString(vector.second);
        const auto arms = project.magneticArms(parent, written);
        members.push_back(arms.isEmpty() ? written : arms.front());
    }
    return members;
}

}  // namespace

MagneticAnalysisInput ProjectViewModel::magneticAnalysisInput(int index) const {
    using edi::MagneticParentMatch;
    const int count = static_cast<int>(project_->structures.size());
    if (index < 0 || index >= count) return {};
    const auto structure = [this](int i) -> const edi::Structure& {
        return *project_->structures[static_cast<std::size_t>(i)];
    };
    const auto match = [&](int child, int parent) {
        return match_magnetic_parent(structure(child), structure(parent));
    };
    if (edi::structure_magnetic(structure(index))) {
        QList<int> parent_choices;
        for (int i = 0; i < count; ++i) {
            if (match(index, i) == MagneticParentMatch::Exact) parent_choices.append(i);
        }
        if (parent_choices.size() == 1) {
            const int parent = parent_choices.front();
            return {.parent = parent, .members = magnetic_members_from(*this, structure(index), parent)};
        }
        return {.ambiguousParent = parent_choices.size() > 1, .child = index, .parentChoices = parent_choices};
    }
    const int selected = currentStructureIndex();
    if (selected >= 0 && selected < count) {
        const auto selected_match = match(selected, index);
        if (selected_match == MagneticParentMatch::Exact)
            return {.parent = index, .members = magnetic_members_from(*this, structure(selected), index)};
    }
    const QStringList stored = magneticStoredMembers(index);
    if (!stored.isEmpty()) return {.parent = index, .members = stored};
    QStringList inherited;
    for (int i = 0; i < count; ++i) {
        if (match(i, index) != MagneticParentMatch::Exact) continue;
        const QStringList candidate = magnetic_members_from(*this, structure(i), index);
        if (!inherited.isEmpty() && inherited != candidate) return {.parent = index};
        inherited = candidate;
    }
    return {.parent = index, .members = inherited};
}

MagneticAnalysisInput ProjectViewModel::confirmedMagneticAnalysisInput(int child, int parent) const {
    const int count = static_cast<int>(project_->structures.size());
    if (child < 0 || child >= count || parent < 0 || parent >= count)
        return {};
    const auto& child_structure = *project_->structures[static_cast<std::size_t>(child)];
    const auto& parent_structure = *project_->structures[static_cast<std::size_t>(parent)];
    if (match_magnetic_parent(child_structure, parent_structure) !=
        edi::MagneticParentMatch::Exact)
        return {};
    return {.parent = parent, .members = magnetic_members_from(*this, child_structure, parent)};
}

QStringList ProjectViewModel::magneticArms(int index, const QString& k) const {
    QStringList out;
    if (index < 0 || index >= static_cast<int>(project_->structures.size())) return out;
    try {
        for (const std::string& arm :
             edi::magnetic_star_arms(*project_->structures[static_cast<std::size_t>(index)], k.toStdString()))
            out.push_back(QString::fromStdString(arm));
    } catch (const std::exception&) {
        out.clear();  // a k that does not read has no arms to choose; the search says why
    }
    return out;
}

static MagneticGraph magneticGraphValue(const edi::MagneticCandidateGraph& found, int id, qint64 snapshot, int row) {
    MagneticGraph graph;
    graph.graphId = id;
    graph.snapshot = snapshot;
    graph.row = row;
    for (const std::string& member : found.members) graph.members.push_back(QString::fromStdString(member));
    graph.cell = QString::fromStdString(found.cell);
    graph.parentCells = static_cast<int>(found.parent_cells);
    graph.parent = {QString::fromStdString(found.parent.bns), QString::fromStdString(found.parent.name), found.parent.type};
    for (const edi::MagneticCandidateNode& n : found.nodes) {
        MagneticNode node;
        node.bns = QString::fromStdString(n.bns);
        node.name = QString::fromStdString(n.name);
        node.type = n.type;
        node.row = n.row;
        node.embedding = static_cast<int>(n.embedding);
        node.domains = static_cast<int>(n.domains);
        node.netMoment = n.net_moment;
        node.momentAllowed = n.moment_allowed;
        node.transform = QString::fromStdString(n.transform_to_bns);
        node.moments = QString::fromStdString(n.moments);
        for (const std::size_t s : n.subgroups) node.subgroups.push_back(static_cast<int>(s));
        for (const std::string& label : n.isotropy) node.isotropy.push_back(QString::fromStdString(label));
        for (const std::string& label : n.needs) node.needs.push_back(QString::fromStdString(label));
        graph.nodes.push_back(std::move(node));
    }
    graph.irrepsFound = found.irreps_found;
    graph.isotropyRefusal = QString::fromStdString(found.isotropy_refusal);
    graph.irrepPoint = QString::fromStdString(found.irrep_point);
    graph.irrepDimension = found.irrep_real_dimension;
    return graph;
}

int ProjectViewModel::findMagneticGroups(int index, const QStringList& members, const QStringList& sites,
                                          bool withZeroMomentGroups, qint64 snapshot, int row, bool withIrreps) {
    leaveMagneticGraph();
    const unsigned search = ++magnetic_search_;
    magnetic_graph_.reset();
    magnetic_graph_id_ = 0;
    magnetic_graph_snapshot_ = 0;
    magnetic_graph_row_ = -1;
    // A refusal is delivered after the caller holds this request's identity.
    const auto refuse = [this, search](const QString& message) {
        QMetaObject::invokeMethod(
            this, [this, search, message] { emit magneticGroupsRefused(message, static_cast<int>(search)); },
            Qt::QueuedConnection);
        return static_cast<int>(search);
    };
    if (index < 0 || index >= static_cast<int>(project_->structures.size()))
        return refuse(tr("the project has no such structure"));
    QStringList searched = members;
    if (snapshot != 0) {
        // From Find k: the ranked selection belongs to this snapshot and parent.
        const auto rows = k_rows_.find(snapshot);
        const auto held = k_snapshots_.find(snapshot);
        if (held == k_snapshots_.end() || held->second->parent != index || !kSnapshotCurrent(snapshot) ||
            rows == k_rows_.end() || row < 0 || row >= static_cast<int>(rows->second.size()))
            return refuse(tr("The data, the structures or the marked peaks changed since Find k; search again."));
        searched = rows->second[static_cast<std::size_t>(row)];
    }
    auto parent = std::make_shared<const edi::Structure>(*project_->structures[static_cast<std::size_t>(index)]);
    std::vector<std::string> ticked;
    for (const QString& s : sites) ticked.push_back(s.toStdString());
    using Result = std::variant<edi::MagneticCandidateGraph, QString>;
    auto* watcher = new QFutureWatcher<Result>(this);
    connect(watcher, &QFutureWatcher<Result>::finished, this, [this, watcher, search, index, snapshot, row] {
        watcher->deleteLater();
        if (search != magnetic_search_) {
            emit magneticGroupsRefused(tr("another search replaced this one"), static_cast<int>(search));
            return;
        }
        const Result result = watcher->result();
        if (const auto* refusal = std::get_if<QString>(&result)) {
            emit magneticGroupsRefused(*refusal, static_cast<int>(search));
            return;
        }
        // A graph searched for Find k's snapshot is published only while that snapshot still stands.
        if (snapshot != 0 && !kSnapshotCurrent(snapshot)) {
            emit magneticGroupsRefused(
                tr("the data, the structures or the marked peaks changed since Find k; search again"),
                static_cast<int>(search));
            return;
        }
        magnetic_graph_ = std::get<edi::MagneticCandidateGraph>(result);
        magnetic_graph_structure_ = index;
        magnetic_graph_id_ = static_cast<int>(search);
        magnetic_graph_snapshot_ = snapshot;
        magnetic_graph_row_ = row;
        emit magneticGroupsFound(magneticGraphValue(*magnetic_graph_, magnetic_graph_id_, snapshot, row));
    });
    std::vector<std::string> ks;
    for (const QString& member : searched) ks.push_back(member.toStdString());
    auto job = std::make_shared<MagneticGraphJob>();
    magnetic_graph_job_ = job;
    watcher->setFuture(QtConcurrent::run(magneticPool(), [parent, ks, ticked, withZeroMomentGroups, withIrreps, job]() -> Result {
        if (!job->begin()) return tr("the search was stopped");
        const auto done = qScopeGuard([&job] { job->end(); });
        try {
            return edi::magnetic_candidate_graph(*parent, ks, ticked, withZeroMomentGroups, withIrreps);
        } catch (const std::exception& refusal) {
            return QString::fromUtf8(refusal.what());
        }
    }));
    return static_cast<int>(search);  // NOLINT(clang-analyzer-cplusplus.NewDeleteLeaks) the watcher is parented to this and deleteLater on finished
}

bool ProjectViewModel::findMagneticIrreps(int graph) {
    if (!magnetic_graph_ || graph <= 0 || graph != magnetic_graph_id_) return false;
    auto* watcher = new QFutureWatcher<edi::MagneticCandidateGraph>(this);
    connect(watcher, &QFutureWatcher<edi::MagneticCandidateGraph>::finished, this, [this, watcher, graph] {
        watcher->deleteLater();
        if (!magnetic_graph_ || graph != magnetic_graph_id_) return;
        magnetic_graph_ = watcher->result();
        emit magneticIrrepsFound(magneticGraphValue(*magnetic_graph_, graph, magnetic_graph_snapshot_, magnetic_graph_row_));
    });
    // Any search still going is for this same graph, whose answer is wanted.
    if (magnetic_graph_job_) magnetic_graph_job_->lend();
    auto job = std::make_shared<MagneticGraphJob>();
    magnetic_graph_job_ = job;
    watcher->setFuture(QtConcurrent::run(magneticPool(), [found = *magnetic_graph_, job]() mutable {
        if (!job->begin()) return found;
        const auto done = qScopeGuard([&job] { job->end(); });
        edi::find_magnetic_irreps(found);
        return found;
    }));
    return true;  // NOLINT(clang-analyzer-cplusplus.NewDeleteLeaks) the watcher is parented to this and deleteLater on finished
}

QString ProjectViewModel::magneticGroupMoments(int node) {
    if (!magnetic_graph_ || node < 0) return QString();
    try {
        return QString::fromStdString(edi::magnetic_candidate_moments(*magnetic_graph_, static_cast<std::size_t>(node)));
    } catch (const std::exception& refusal) {
        return QString::fromUtf8(refusal.what());
    }
}

namespace {
struct MagneticAddPreparation {
    std::shared_ptr<const edi::PreparedMagneticCandidates> prepared;
    std::vector<std::string> withoutIntensity;
    std::function<edi::Edit(edi::Project&)> publication;
};

MagneticAddPreparation prepareMagneticAdd(
    const edi::Project& project, int index, const edi::MagneticCandidateGraph& graph, const QList<int>& nodes,
    bool startMoments, bool chosenOrderOnly, const QList<int>& primaryChoices, bool symmetryModes, const crysta::SearchStop& stop = {},
    const std::function<void(std::size_t)>& progress = {}) {
    std::vector<std::size_t> picked;
    for (const int n : nodes) picked.push_back(static_cast<std::size_t>(n));
    if (symmetryModes && !primaryChoices.isEmpty() && primaryChoices.size() != nodes.size())
        throw std::invalid_argument("each added magnetic group needs its own order-parameter choice");
    std::vector<std::size_t> choices;
    for (const int c : primaryChoices) {
        if (c < 0) throw std::invalid_argument("no such order parameter");
        choices.push_back(static_cast<std::size_t>(c));
    }
    MagneticAddPreparation result;
    result.prepared = edi::prepare_magnetic_candidates(project, static_cast<std::size_t>(index), graph, picked,
                                                       startMoments, chosenOrderOnly, choices, stop, progress,
                                                       symmetryModes ? edi::MagneticParameters::SymmetryModes
                                                                     : edi::MagneticParameters::Moments);
    if (startMoments)
        result.withoutIntensity = edi::magnetic_candidates_without_intensity(project, *result.prepared, stop);
    return result;
}
}  // namespace

void ProjectViewModel::validateMagneticAdd(int graph) const {
    // The node indices, parent and ranked snapshot all belong to the same graph.
    const int index = magnetic_graph_structure_;
    if (!magnetic_graph_ || graph <= 0 || graph != magnetic_graph_id_ || index < 0 ||
        index >= static_cast<int>(project_->structures.size()))
        throw std::invalid_argument("the magnetic groups shown are no longer the ones found; find them again");
    if (magnetic_graph_snapshot_ != 0) {
        const auto held = k_snapshots_.find(magnetic_graph_snapshot_);
        if (held == k_snapshots_.end() || held->second->parent != index || !kSnapshotCurrent(magnetic_graph_snapshot_))
            throw std::invalid_argument("the data, the structures or the marked peaks changed since Find k; search again");
    }
}

bool ProjectViewModel::publishMagneticAdd(qint64 snapshot,
                                         const std::shared_ptr<const edi::PreparedMagneticCandidates>& prepared,
                                         const std::vector<std::string>& withoutIntensity, bool select, const edi::Edit& change) {
    const StepRecorder step(*this, change.footprint());
    QString error;
    try {
        adding_k_ = snapshot != 0;
        error = apply(change, true);
    } catch (const std::exception& refusal) {
        error = QString::fromUtf8(refusal.what());
        setLastError(error);
    }
    adding_k_ = false;
    if (!error.isEmpty()) {
        announceRefused(error);
        return false;
    }

    syncUndo();
    QStringList quiet;
    for (const std::string& name : withoutIntensity) {
        quiet.push_back(tr("%1: no magnetic intensity at the experiment's reflections; set the moments by hand")
                            .arg(QString::fromStdString(name)));
    }
    last_magnetic_note_ = quiet.join(QStringLiteral(" · "));
    last_magnetic_added_list_.clear();
    last_magnetic_added_full_order_.clear();
    for (std::size_t i = 0; i < prepared->size(); ++i) {
        last_magnetic_added_list_.push_back(QString::fromStdString(prepared->name(i)));
        last_magnetic_added_full_order_.push_back(prepared->full_order(i));
    }
    last_magnetic_added_ = prepared->empty() ? std::string() : prepared->name(0);
    if (!last_magnetic_note_.isEmpty()) emit information(last_magnetic_note_);
    if (select) setCurrentStructureIndex(static_cast<int>(structure_models_.size()) - static_cast<int>(prepared->size()));
    return true;
}

bool ProjectViewModel::addMagneticCandidates(int graph, const QList<int>& nodes, bool startMoments, bool select) {
    return addMagneticCandidates(graph, nodes, startMoments, false, QList<int>{}, select);
}

bool ProjectViewModel::addMagneticCandidates(int graph, const QList<int>& nodes, bool startMoments, bool chosenOrderOnly,
                                             const QList<int>& primaryChoices, bool select, bool symmetryModes) {
    if (heldForShownFit()) return false;
    try {
        validateMagneticAdd(graph);
        // NOLINTNEXTLINE(bugprone-unchecked-optional-access): validateMagneticAdd refused an empty graph
        const auto result = prepareMagneticAdd(*project_, magnetic_graph_structure_, *magnetic_graph_, nodes,
                                               startMoments, chosenOrderOnly, primaryChoices, symmetryModes);
        return publishMagneticAdd(magnetic_graph_snapshot_, result.prepared, result.withoutIntensity, select,
                                  edi::Edit::add_magnetic_candidates(*project_, result.prepared));
    } catch (const std::exception& refusal) {
        const QString error = QString::fromUtf8(refusal.what());
        setLastError(error);
        announceRefused(error);
        return false;
    }
}

// The watcher is parented to this and deletes itself on finished; the analyzer reports it on Windows.
// NOLINTBEGIN(clang-analyzer-cplusplus.NewDeleteLeaks)
int ProjectViewModel::startMagneticAdd(int graph, const QList<int>& nodes, bool startMoments, bool chosenOrderOnly,
                                       const QList<int>& primaryChoices, bool select, bool symmetryModes) {
    if (heldForShownFit()) {
        setLastError({});  // the popup shows it, and this one was just said
        return 0;
    }
    if (magnetic_add_job_) cancelMagneticAdd(magnetic_add_job_->request);
    const int request = ++magnetic_add_request_;
    try {
        validateMagneticAdd(graph);
        const int index = magnetic_graph_structure_;
        const qint64 snapshot = magnetic_graph_snapshot_;
        const edi::Project* identity = project_.get();
        auto source = std::make_shared<const edi::WorkSnapshot>(edi::snapshot_for_work(*project_));
        // NOLINTNEXTLINE(bugprone-unchecked-optional-access): validateMagneticAdd refused an empty graph
        auto candidates = std::make_shared<const edi::MagneticCandidateGraph>(*magnetic_graph_);
        auto job = std::make_shared<MagneticAddJob>();
        job->request = request;
        job->total = static_cast<std::size_t>(nodes.size());
        magnetic_add_job_ = job;

        using Result = std::variant<MagneticAddPreparation, QString>;
        auto* watcher = new QFutureWatcher<Result>(this);
        connect(watcher, &QFutureWatcher<Result>::finished, this,
                [this, watcher, job, graph, identity, snapshot, select] {
            watcher->deleteLater();
            if (magnetic_add_job_ != job) return;
            magnetic_add_job_.reset();
            QString error;
            try {
                if (project_.get() != identity)
                    throw std::invalid_argument("the project changed during magnetic preparation");
                validateMagneticAdd(graph);
                const Result result = watcher->result();
                if (const auto* refusal = std::get_if<QString>(&result)) {
                    error = *refusal;
                } else {
                    const auto& prepared = std::get<MagneticAddPreparation>(result);
                    if (publishMagneticAdd(snapshot, prepared.prepared, prepared.withoutIntensity, select,
                                           prepared.publication(*project_))) {
                        emit magneticCandidatesAdded(job->request, static_cast<int>(prepared.prepared->size()));
                        return;
                    }
                    emit magneticCandidatesRefused(job->request, lastError());
                    return;
                }
            } catch (const std::exception& refusal) {
                error = QString::fromUtf8(refusal.what());
            }
            setLastError(error);
            emit magneticCandidatesRefused(job->request, error);
        });
        watcher->setFuture(QtConcurrent::run(magneticPool(),
            [source, candidates, job, index, nodes, startMoments, chosenOrderOnly, primaryChoices, symmetryModes]() -> Result {
                try {
                    auto prepared = prepareMagneticAdd(source->project, index, *candidates, nodes, startMoments,
                                                       chosenOrderOnly, primaryChoices, symmetryModes, job->stop.get_token(),
                                                       [&job](std::size_t count) { job->completed.store(count); });
                    if (job->stop.stop_requested()) return QString();
                    job->validating.store(true);
                    prepared.publication = edi::Edit::prepare_magnetic_add(*source, *prepared.prepared);
                    return prepared;
                } catch (const std::exception& refusal) {
                    return QString::fromUtf8(refusal.what());
                }
            }));
    } catch (const std::exception& refusal) {
        if (magnetic_add_job_ && magnetic_add_job_->request == request) magnetic_add_job_.reset();
        setLastError(QString::fromUtf8(refusal.what()));
        return 0;
    }
    return request;
}
// NOLINTEND(clang-analyzer-cplusplus.NewDeleteLeaks)

void ProjectViewModel::cancelMagneticAdd(int request) {
    if (!magnetic_add_job_ || magnetic_add_job_->request != request) return;
    magnetic_add_job_->stop.request_stop();
    magnetic_add_job_.reset();
}

QString ProjectViewModel::magneticAddProgress(int request) const {
    if (!magnetic_add_job_ || magnetic_add_job_->request != request) return {};
    const auto& job = *magnetic_add_job_;
    if (job.validating.load()) return tr("Checking project constraints…");
    const std::size_t completed = job.completed.load();
    if (completed == job.total) return tr("Checking magnetic intensities…");
    return tr("Preparing magnetic structure %1 of %2…").arg(completed + 1).arg(job.total);
}

void ProjectViewModel::recordFitAdoption(std::shared_ptr<const edi::Project> kept) {
    fit_stamps_.clear();
    fit_stamps_source_ = std::move(kept);
}

const std::map<std::string, std::uint64_t>& ProjectViewModel::fitStamps() const {
    if (const auto source = std::exchange(fit_stamps_source_, nullptr)) {
        for (std::size_t i = 0; i < source->experiments.size(); ++i) {
            const auto& experiment = source->experiments[i];
            if (!experiment->data.has_value() || experiment->data->intensity_calc.empty()) continue;
            try {
                fit_stamps_[experiment->name] = edi::magnetic_fit_inputs_hash(*source, i);
            } catch (const std::exception&) {
            }
        }
    }
    return fit_stamps_;
}

int ProjectViewModel::magneticParentOf(int experiment) const {
    // The experiment's one enabled Crystal structure: -1 with none, -2 with several, so link order never
    // chooses.
    if (experiment < 0 || experiment >= static_cast<int>(project_->experiments.size())) return -1;
    int found = -1;
    for (const auto& link : project_->experiments[static_cast<std::size_t>(experiment)]->linked_structures) {
        if (!link->enabled.get()) continue;
        for (std::size_t s = 0; s < project_->structures.size(); ++s) {
            const auto& structure = project_->structures[s];
            // A lone link with no id names the lone structure, as crysta resolves it.
            const bool named = structure->name.value() == link->structure_id.value() ||
                               (link->structure_id.value().empty() && project_->structures.size() == 1);
            if (named && !edi::structure_magnetic(*structure)) {
                if (found >= 0) return -2;
                found = static_cast<int>(s);
            }
        }
    }
    return found;
}

QList<MagneticDataChoice> ProjectViewModel::magneticDataChoices(int index) const {
    QList<MagneticDataChoice> out;
    if (index < 0 || index >= static_cast<int>(project_->structures.size())) return out;
    const std::string parent = project_->structures[static_cast<std::size_t>(index)]->name.value();
    for (std::size_t i = 0; i < project_->experiments.size(); ++i) {
        const auto& experiment = project_->experiments[i];
        bool linked = false;
        for (const auto& link : experiment->linked_structures)
            linked = linked || (link->structure_id.value() == parent && link->enabled.get());
        if (!linked) continue;
        QString reason;
        const auto& stamps = fitStamps();
        const auto stamp = stamps.find(experiment->name);
        if (experiment->experiment_type.effective_sample_form() != edi::SampleFormEnum::POWDER) {
            reason = tr("a single-crystal experiment");
        } else if (stamp == stamps.end()) {
            reason = tr("fit this experiment with this structure and keep the fit first");
        } else {
            try {
                if (edi::magnetic_fit_inputs_hash(*project_, i) != stamp->second) reason = tr("the fit is out of date");
            } catch (const std::exception& refusal) {
                reason = QString::fromUtf8(refusal.what());
            }
        }
        out.push_back({static_cast<int>(i), QString::fromStdString(experiment->name), reason.isEmpty(), reason});
    }
    return out;
}

void ProjectViewModel::takeKSnapshot(int index, int experiment, std::vector<edi::MagneticPeak> peaks) {
    auto snapshot = std::make_shared<KSnapshot>();
    snapshot->parent = index;
    snapshot->parent_name = project_->structures[static_cast<std::size_t>(index)]->name.value();
    snapshot->parent_key = edi::magnetic_parent_key(*project_->structures[static_cast<std::size_t>(index)]);
    snapshot->experiment = experiment;
    snapshot->experiment_name = project_->experiments[static_cast<std::size_t>(experiment)]->name;
    snapshot->stamp = edi::magnetic_fit_inputs_hash(*project_, static_cast<std::size_t>(experiment));
    snapshot->peaks = std::move(peaks);
    k_snapshot_ = std::move(snapshot);
    stopPropagationSearch();
    ++k_search_;  // a search still running on an older snapshot is retired
}

namespace {
MagneticPeak peak_value(const edi::MagneticPeak& p) {
    return {p.x, p.d, p.tolerance, p.significance, p.half_width, p.on_allowed_reflection, p.suggested};
}
}  // namespace

QList<MagneticPeak> ProjectViewModel::magneticMarkCandidates(int index, int experiment) {
    QList<MagneticPeak> out;
    try {
        if (index < 0 || index >= static_cast<int>(project_->structures.size()))
            throw std::invalid_argument("the project has no such structure");
        for (const edi::MagneticPeak& p : edi::magnetic_mark_candidates(*project_, static_cast<std::size_t>(experiment),
                                                                         static_cast<std::size_t>(index)))
            out.push_back(peak_value(p));
    } catch (const std::exception& refusal) {
        setLastError(QString::fromUtf8(refusal.what()));
    }
    return out;
}

KSearchState ProjectViewModel::kSearch() const {
    KSearchState state;
    state.active = k_marks_.active;
    state.session = static_cast<int>(k_session_);
    state.experiment = k_marks_.experiment;
    state.parent = k_marks_.parent;
    state.note = k_marks_.note;
    for (const edi::MagneticPeak& p : k_marks_.candidates) state.candidates.push_back(peak_value(p));
    for (const int m : k_marks_.marks) state.marks.push_back(m);
    // A role per mark, from a search on exactly these marks; none before one.
    state.roles = k_marks_.roles.mid(0, static_cast<qsizetype>(k_marks_.marks.size()));
    return state;
}

void ProjectViewModel::setKNote(const QString& note) {
    k_marks_.note = note;
    emit kSearchChanged();
}

void ProjectViewModel::changeKMarks() {
    ++k_generation_;
    stopPropagationSearch();
    ++k_search_;  // a search still running belongs to marks that are about to change
    k_snapshots_.clear();  // every snapshot of the earlier marks is retired
    k_rows_.clear();
    k_row_roles_.clear();
}

void ProjectViewModel::setKSearchActive(bool on) {
    // Marking is a mode over the marks, never their owner (owner, 2026-11-27): stopping keeps every mark and row,
    // starting again continues with them, and only Clear empties the table. Suggestions are offered only when
    // marking starts with no marks. Stop ends the mode only: the rows, the marks and a ranked result's roles
    // stay.
    ++k_session_;
    if (!on) {
        k_marks_.active = false;
        k_marks_.note.clear();
        emit kSearchChanged();
        return;
    }
    const int experiment = currentExperimentIndex();
    const int parent = magneticParentOf(experiment);
    const int was_parent = k_marks_.parent;
    const std::string was_parent_name = k_marks_.parent_name;
    // Marks made on another bank, or on a bank since replaced at this place, are not these data's: the table starts
    // afresh here.
    const bool sameBank = k_marks_.experiment == experiment && experiment >= 0 &&
                          k_marks_.bank.lock().get() == project_->experiments[static_cast<std::size_t>(experiment)].get();
    if (!sameBank) {
        changeKMarks();
        k_marks_ = KMarks{};
    }
    k_marks_.active = true;
    k_marks_.experiment = experiment;
    k_marks_.parent = parent;
    k_marks_.parent_name = parent >= 0 ? project_->structures[static_cast<std::size_t>(parent)]->name.value() : std::string();
    if (parent == -2) {
        setKNote(tr("Several crystal structures are enabled here; disable all but the one to search k for."));
        return;
    }
    if (parent < 0) {
        setKNote(tr("Link and enable the crystal structure to search k for."));
        return;
    }
    if (!k_marks_.marks.empty()) {
        // The same marks under the same parent keep their search and its ranks; under another parent, or on changed
        // inputs (kRemeasure), they are a new search.
        if (parent != was_parent || k_marks_.parent_name != was_parent_name) changeKMarks();
        kRemeasure();
        setKNote(QString());
        return;
    }
    changeKMarks();
    try {
        k_marks_.bank = project_->experiments[static_cast<std::size_t>(experiment)];
        k_marks_.inputs = kInputs(experiment);
        k_marks_.candidates = edi::magnetic_mark_candidates(*project_, static_cast<std::size_t>(experiment),
                                                            static_cast<std::size_t>(parent));
    } catch (const std::exception& refusal) {
        k_marks_.candidates.clear();
        setKNote(QString::fromUtf8(refusal.what()));
        return;
    }
    // Pre-marked: every suggestion, a peak at a reflection the crystal's space group forbids or an excess the current
    // calculation leaves on an allowed one.
    for (std::size_t i = 0; i < k_marks_.candidates.size(); ++i)
        if (k_marks_.candidates[i].suggested) k_marks_.marks.push_back(static_cast<int>(i));
    setKNote(QString());
}

void ProjectViewModel::toggleKMarkAt(double x, double tolerance) {
    // Free marking: a click on a mark drops it; anywhere else it marks the nearest observed maximum within that peak's
    // half width, or the clicked position itself when none is near. It never refuses.
    if (!k_marks_.active || k_marks_.parent < 0) return;
    if (!kMarkingCurrent()) {  // its parent is no longer the one enabled crystal, as after an Add: start again
        setKSearchActive(false);
        return;
    }
    // A click removes a mark only inside its visible target, the chart's full-height hit window `tolerance` that turns
    // the line grey under the pointer; a peak's measured window is for acquiring a mark, not removing one.
    const int on_mark = kMarkAt(x, tolerance);
    if (on_mark >= 0) {
        changeKMarks();
        k_marks_.roles.clear();
        k_marks_.marks.erase(std::find(k_marks_.marks.begin(), k_marks_.marks.end(), on_mark));
        emit kSearchChanged();
        return;
    }
    // A click where the data are not measured or are excluded marks nothing and changes nothing: no snap from it,
    // no retired search.
    if (!kMeasurable(k_marks_.experiment, x)) return;
    // The highest measured maximum within the peak's window of the click, from the measured samples themselves, else
    // the clicked position: one definition of a measured maximum. A catalog candidate at exactly that position is
    // that candidate, so a suggestion keeps its identity; the smoothed detector never picks the point.
    int best = -1;
    try {
        const edi::MagneticPeak measured = edi::magnetic_peak_near(
            *project_, static_cast<std::size_t>(k_marks_.experiment), static_cast<std::size_t>(k_marks_.parent), x);
        for (std::size_t i = 0; i < k_marks_.candidates.size() && best < 0; ++i)
            if (std::abs(k_marks_.candidates[i].x - measured.x) <= 1e-9) best = static_cast<int>(i);
        // A suggestion taken up again by a click is the user's mark from then on: a re-measure follows the measured
        // samples for it, as for every click.
        if (best >= 0 && std::find(k_marks_.marks.begin(), k_marks_.marks.end(), best) == k_marks_.marks.end())
            k_marks_.candidates[static_cast<std::size_t>(best)].suggested = false;
        if (best < 0) {
            k_marks_.candidates.push_back(measured);
            best = static_cast<int>(k_marks_.candidates.size()) - 1;
        }
    } catch (const std::exception&) {
        return;  // outside the calibration's range: nothing to mark there
    }
    // A mark stands only where the data are measured and not excluded.
    if (!kMeasurable(k_marks_.experiment, k_marks_.candidates[static_cast<std::size_t>(best)].x)) return;
    // A peak already marked is that mark, not a second one: the click changes nothing.
    if (std::find(k_marks_.marks.begin(), k_marks_.marks.end(), best) != k_marks_.marks.end() ||
        kMarkAt(k_marks_.candidates[static_cast<std::size_t>(best)].x, 0.0) >= 0)
        return;
    changeKMarks();
    k_marks_.roles.clear();
    k_marks_.marks.push_back(best);
    std::sort(k_marks_.marks.begin(), k_marks_.marks.end(), [this](int a, int b) {
        return k_marks_.candidates[static_cast<std::size_t>(a)].x < k_marks_.candidates[static_cast<std::size_t>(b)].x;
    });
    emit kSearchChanged();
}

namespace {
// Whether a mark at `mark` is the one at `x`: within `reach` on the chart's axis, or at the same position.
bool same_k_mark(double mark, double x, double reach) {
    return std::abs(mark - x) <= std::max(reach, 1e-9);
}
}  // namespace

int ProjectViewModel::kMarkAt(double x, double reach) const {
    int found = -1;
    for (const int m : k_marks_.marks) {
        if (m < 0 || m >= static_cast<int>(k_marks_.candidates.size())) continue;
        const double at = k_marks_.candidates[static_cast<std::size_t>(m)].x;
        if (same_k_mark(at, x, reach) &&
            (found < 0 || std::abs(at - x) < std::abs(k_marks_.candidates[static_cast<std::size_t>(found)].x - x)))
            found = m;
    }
    return found;
}

void ProjectViewModel::showKRoles(qint64 id, int rank) {
    const auto rows = k_row_roles_.find(id);
    if (!kSnapshotCurrent(id) || rows == k_row_roles_.end() || rank < 0 ||
        rank >= static_cast<int>(rows->second.size()))
        return;
    k_marks_.roles = rows->second[static_cast<std::size_t>(rank)];
    emit kSearchChanged();
}

void ProjectViewModel::removeKMark(int index) {
    const auto at = std::find(k_marks_.marks.begin(), k_marks_.marks.end(), index);
    if (at == k_marks_.marks.end()) return;
    ++k_session_;  // a tap still waiting on the chart was made on the earlier marks: it is dropped
    changeKMarks();
    k_marks_.marks.erase(at);
    k_marks_.roles.clear();
    emit kSearchChanged();
}

void ProjectViewModel::clearKMarks() {
    if (k_marks_.marks.empty()) return;
    ++k_session_;  // a tap still waiting on the chart was made on the earlier marks: it is dropped
    changeKMarks();
    k_marks_.marks.clear();
    k_marks_.roles.clear();
    emit kSearchChanged();
}

void ProjectViewModel::retireKMarks() {
    // Any edit ends marking, keeping the marks (owner, 2026-11-27): the parent it admitted may no longer be the one
    // enabled crystal, so the next start, tap, snapshot or search admits it again (kMarkingCurrent). Every snapshot
    // and role of the earlier state retires. Add's own edit keeps its marks, roles and snapshot: Add reads that
    // snapshot after the edit, and the parent it disabled fails kMarkingCurrent at the next action anyway.
    if (k_marks_.experiment < 0 || adding_k_) return;
    changeKMarks();
    k_marks_.active = false;
    k_marks_.roles.clear();
    k_marks_.note.clear();
    emit kSearchChanged();
}

std::uint64_t ProjectViewModel::kInputs(int experiment) const {
    try {
        return edi::magnetic_fit_inputs_hash(*project_, static_cast<std::size_t>(experiment));
    } catch (const std::exception&) {
        return 0;
    }
}

bool ProjectViewModel::kMeasurable(int experiment, double at) const {
    if (experiment < 0 || experiment >= static_cast<int>(project_->experiments.size())) return false;
    const edi::BraggPdExperiment& bank = *project_->experiments[static_cast<std::size_t>(experiment)];
    if (!bank.data.has_value() || bank.data->axis().empty()) return false;
    const auto [lo, hi] = std::minmax_element(bank.data->axis().begin(), bank.data->axis().end());
    if (at < *lo || at > *hi) return false;
    return !edi::in_excluded_ranges(edi::unfitted_ranges(bank), at);
}

void ProjectViewModel::kRemeasure() {
    const int experiment = k_marks_.experiment;
    if (experiment < 0 || k_marks_.parent < 0 || experiment >= static_cast<int>(project_->experiments.size())) return;
    const std::uint64_t inputs = kInputs(experiment);
    if (inputs == k_marks_.inputs &&
        k_marks_.bank.lock().get() == project_->experiments[static_cast<std::size_t>(experiment)].get())
        return;
    // Each kept mark measured again where it stands, on the data and calibration it is now shown with: a mark now
    // outside the measured range or inside an excluded region goes; what a mark is (a suggestion, a measured
    // maximum, on an allowed line) comes from the detection on these data, not from the earlier one, and a mark no
    // detected peak matches is one placed by hand.
    std::vector<edi::MagneticPeak> fresh;
    try {
        fresh = edi::magnetic_mark_candidates(*project_, static_cast<std::size_t>(experiment),
                                              static_cast<std::size_t>(k_marks_.parent));
    } catch (const std::exception&) {
        fresh.clear();
    }
    // Each kept mark takes the nearest measured maximum within that peak's half width on the chart's axis that no
    // other mark took (reviews 25 and 26): two marks never collapse onto one peak, a residual excess is never a target,
    // and the window and the distance are in the same units.
    std::vector<edi::MagneticPeak> measured;
    std::vector<bool> used(fresh.size(), false);
    const auto taken = [&measured](double at) {
        return std::any_of(measured.begin(), measured.end(),
                           [at](const edi::MagneticPeak& p) { return same_k_mark(p.x, at, 0.0); });
    };
    for (const int m : k_marks_.marks) {
        const double x = k_marks_.candidates[static_cast<std::size_t>(m)].x;
        if (!kMeasurable(experiment, x)) continue;
        // A mark placed by a click is measured again as a click is, at the measured samples' maximum near it, never
        // remapped to the smoothed detector's pick; a suggestion follows the detection on these data.
        if (!k_marks_.candidates[static_cast<std::size_t>(m)].suggested) {
            try {
                const edi::MagneticPeak again = edi::magnetic_peak_near(
                    *project_, static_cast<std::size_t>(experiment), static_cast<std::size_t>(k_marks_.parent), x);
                if (!taken(again.x) && kMeasurable(experiment, again.x)) measured.push_back(again);
            } catch (const std::exception&) {
                // outside the calibration's range: that mark goes
            }
            continue;
        }
        std::size_t best = fresh.size();
        for (std::size_t f = 0; f < fresh.size(); ++f) {
            if (used[f] || !fresh[f].observed || std::abs(fresh[f].x - x) > std::max(fresh[f].half_width, 1e-9)) continue;
            if (best == fresh.size() || std::abs(fresh[f].x - x) < std::abs(fresh[best].x - x)) best = f;
        }
        if (best != fresh.size() && !taken(fresh[best].x)) {
            used[best] = true;
            measured.push_back(fresh[best]);
            continue;
        }
        if (taken(x)) continue;  // a second mark at a position already kept is the same mark
        try {
            measured.push_back(edi::magnetic_peak_at(*project_, static_cast<std::size_t>(experiment),
                                                     static_cast<std::size_t>(k_marks_.parent), x));
        } catch (const std::exception&) {
            // outside the calibration's range: that mark goes
        }
    }
    changeKMarks();
    k_marks_.candidates = std::move(measured);
    k_marks_.marks.clear();
    for (std::size_t i = 0; i < k_marks_.candidates.size(); ++i) k_marks_.marks.push_back(static_cast<int>(i));
    k_marks_.roles.clear();
    k_marks_.bank = project_->experiments[static_cast<std::size_t>(experiment)];
    k_marks_.inputs = inputs;
    emit kSearchChanged();
}

bool ProjectViewModel::kMarkingCurrent() const {
    // The same bank object too: a bank replaced at the same place is other data.
    const int experiment = k_marks_.experiment;
    if (experiment < 0 || experiment >= static_cast<int>(project_->experiments.size()) ||
        k_marks_.bank.lock().get() != project_->experiments[static_cast<std::size_t>(experiment)].get())
        return false;
    return k_marks_.parent >= 0 && k_marks_.experiment == currentExperimentIndex() &&
           magneticParentOf(k_marks_.experiment) == k_marks_.parent &&
           project_->structures[static_cast<std::size_t>(k_marks_.parent)]->name.value() == k_marks_.parent_name;
}

KSearchSnapshotHandle ProjectViewModel::kSnapshot() {
    if (k_marks_.marks.empty()) {
        setLastError(tr("mark at least one peak"));
        return {};
    }
    if (!kMarkingCurrent()) {
        if (k_marks_.active) setKSearchActive(false);
        setLastError(tr("the crystal structure to search k for is no longer the experiment's one enabled crystal"));
        return {};
    }
    // Marks of other data, calibration or mask are measured again before a search (reviews 23, 25 and 26); with the
    // inputs unchanged a free mark keeps its exact position. A tap never places one where the data are excluded.
    kRemeasure();
    if (k_marks_.marks.empty()) {
        setLastError(tr("mark at least one peak"));
        return {};
    }
    auto snapshot = std::make_shared<KSearchSnapshot>();
    snapshot->generation = k_generation_;
    snapshot->parent = k_marks_.parent;
    snapshot->experiment = k_marks_.experiment;
    const std::size_t parent = static_cast<std::size_t>(k_marks_.parent);
    const std::size_t experiment = static_cast<std::size_t>(k_marks_.experiment);
    try {
        snapshot->parent_name = project_->structures[parent]->name.value();
        snapshot->parent_key = edi::magnetic_parent_key(*project_->structures[parent]);
        snapshot->experiment_name = project_->experiments[experiment]->name;
        snapshot->inputs = edi::magnetic_fit_inputs_hash(*project_, experiment);
        snapshot->calculated = project_->experiments[experiment]->computed_current();
    } catch (const std::exception& refusal) {
        setLastError(QString::fromUtf8(refusal.what()));
        return {};
    }
    KSearchSnapshotHandle handle;
    for (const int m : k_marks_.marks) {
        snapshot->marks.push_back(k_marks_.candidates[static_cast<std::size_t>(m)]);
        handle.marks.push_back(peak_value(snapshot->marks.back()));
    }
    snapshot->id = ++k_next_snapshot_;
    // A newer Find k retires every older snapshot and the rows ranked for it.
    k_snapshots_.clear();
    k_rows_.clear();
    k_row_roles_.clear();
    k_marks_.roles.clear();
    k_snapshots_[snapshot->id] = snapshot;
    handle.id = snapshot->id;
    handle.parent = snapshot->parent;
    handle.experiment = snapshot->experiment;
    return handle;
}

bool ProjectViewModel::kSnapshotCurrent(qint64 id) const {
    const auto held = k_snapshots_.find(id);
    if (held == k_snapshots_.end()) return false;  // foreign, or retired with its marks
    const KSearchSnapshot& snapshot = *held->second;
    if (snapshot.generation != k_generation_ || !kMarkingCurrent() || k_marks_.parent != snapshot.parent ||
        k_marks_.experiment != snapshot.experiment)
        return false;
    if (snapshot.parent >= static_cast<int>(project_->structures.size()) ||
        snapshot.experiment >= static_cast<int>(project_->experiments.size()))
        return false;
    const edi::Structure& structure = *project_->structures[static_cast<std::size_t>(snapshot.parent)];
    const edi::BraggPdExperiment& bank = *project_->experiments[static_cast<std::size_t>(snapshot.experiment)];
    if (structure.name.value() != snapshot.parent_name || edi::magnetic_parent_key(structure) != snapshot.parent_key ||
        bank.name != snapshot.experiment_name || bank.computed_current() != snapshot.calculated)
        return false;
    try {
        return edi::magnetic_fit_inputs_hash(*project_, static_cast<std::size_t>(snapshot.experiment)) == snapshot.inputs;
    } catch (const std::exception&) {
        return false;
    }
}

QList<MagneticPeak> ProjectViewModel::magneticPeaks(int index, int experiment) {
    QList<MagneticPeak> out;
    k_snapshot_.reset();
    try {
        bool eligible = false;
        for (const MagneticDataChoice& choice : magneticDataChoices(index)) {
            if (choice.index == experiment) {
                if (!choice.eligible) throw std::invalid_argument(choice.reason.toStdString());
                eligible = true;
            }
        }
        if (!eligible) throw std::invalid_argument("the experiment does not link this structure");
        takeKSnapshot(index, experiment,
                      edi::magnetic_unexplained_peaks(*project_, static_cast<std::size_t>(experiment),
                                                      static_cast<std::size_t>(index)));
    } catch (const std::exception& refusal) {
        setLastError(QString::fromUtf8(refusal.what()));
        return out;
    }
    for (const edi::MagneticPeak& p : k_snapshot_->peaks) out.push_back(peak_value(p));
    return out;
}

void ProjectViewModel::stopPropagationSearch() noexcept {
    if (k_search_job_) k_search_job_->stop.request_stop();
}

void ProjectViewModel::cancelPropagationSearch(qint64 id) {
    if (k_search_job_ && k_search_job_->snapshot == id) stopPropagationSearch();
}

QString ProjectViewModel::propagationSearchProgress(qint64 id) const {
    if (!k_search_job_ || k_search_job_->snapshot != id) return tr("Searching…");
    const std::scoped_lock lock(k_search_job_->mutex);
    const auto& progress = k_search_job_->progress;
    const QString count = QString::number(static_cast<qulonglong>(progress.considered));
    if (progress.sets) {
        return tr("Checking %1-arm sets · %2 extensions examined")
            .arg(progress.members)
            .arg(count);
    }
    return tr("Finding propagation vectors · %1 candidates examined").arg(count);
}

void ProjectViewModel::findPropagationVectors(qint64 id, bool multi) {
    stopPropagationSearch();
    // A dialog may still want the groups being found, so that search goes on beside this one.
    if (magnetic_graph_job_) magnetic_graph_job_->lend();
    const unsigned search = ++k_search_;
    const QString stale =
        tr("The data, the structures or the marked peaks changed; mark the peaks again.");
    if (!kSnapshotCurrent(id)) {
        emit propagationVectorsRefused(stale, id);
        return;
    }
    const std::shared_ptr<const KSearchSnapshot> snapshot = k_snapshots_.at(id);
    const int index = snapshot->parent;
    const int experiment = snapshot->experiment;
    auto project = std::make_shared<const edi::Project>(*project_);
    auto job = std::make_shared<KSearchJob>();
    job->snapshot = id;
    k_search_job_ = job;
    using Result = std::variant<std::vector<edi::MagneticKRow>, QString>;
    auto* watcher = new QFutureWatcher<Result>(this);
    connect(watcher, &QFutureWatcher<Result>::finished, this,
            [this, watcher, search, id, stale, job] {
                watcher->deleteLater();
                if (k_search_job_ == job) k_search_job_.reset();
                if (job->stop.stop_requested() && kSnapshotCurrent(id)) return;
                // Settled on its own result or retirement: a later search, a change of the marks
                // or of the inputs refuses it.
                if (search != k_search_ || !kSnapshotCurrent(id)) {
                    emit propagationVectorsRefused(stale, id);
                    return;
                }
                const Result result = watcher->result();
                if (const auto* refusal = std::get_if<QString>(&result)) {
                    emit propagationVectorsRefused(*refusal, id);
                    return;
                }
                QList<KVectorRow> rows;
                const auto& found = std::get<std::vector<edi::MagneticKRow>>(result);
                std::vector<QStringList>& ranked = k_rows_[id];
                std::vector<QStringList>& ranked_roles = k_row_roles_[id];
                ranked.clear();
                ranked_roles.clear();
                for (const edi::MagneticKRow& r : found) {
                    KVectorRow row;
                    row.rank = static_cast<int>(rows.size());
                    row.k = QString::fromStdString(r.k);
                    row.label = QString::fromStdString(r.label);
                    row.stage = r.stage;
                    row.explained = static_cast<int>(r.explained);
                    row.misfit = r.worst_misfit;
                    row.equallyGood = r.equally_good;
                    row.verdict = QString::fromStdString(r.verdict);
                    row.parentCells = static_cast<int>(r.parent_cells);
                    row.undetermined = static_cast<int>(r.undetermined);
                    row.estimate = QString::fromStdString(r.estimate);
                    for (const std::string& role : r.roles)
                        row.roles.append(QString::fromStdString(role));
                    for (const std::string& member : r.members)
                        row.members.append(QString::fromStdString(member));
                    ranked.push_back(row.members.isEmpty() ? QStringList{row.k} : row.members);
                    ranked_roles.push_back(row.roles);
                    rows.push_back(std::move(row));
                }
                // No role is shown until the k dialog selects a row (showKRoles).
                emit propagationVectorsFound(rows, id);
            });
    // The task reads the marks through the shared snapshot: copying the vector into it could
    // throw.
    watcher->setFuture(QtConcurrent::run(
        magneticPool(), [project, experiment, index, snapshot, multi, job]() -> Result {
            try {
                return edi::magnetic_k_search(
                    *project, static_cast<std::size_t>(experiment),
                    static_cast<std::size_t>(index), snapshot->marks, multi, job->stop.get_token(),
                    [&job](const edi::MagneticKProgress& progress) {
                        const std::scoped_lock lock(job->mutex);
                        job->progress = progress;
                    },
                    10);
            } catch (const std::exception& refusal) {
                return QString::fromUtf8(refusal.what());
            }
        }));
}  // NOLINT(clang-analyzer-cplusplus.NewDeleteLeaks) the watcher is parented to this and
   // deleteLater on finished

void ProjectViewModel::loadScan() {
    evolution_ = new EvolutionViewModel(this);
    // The Evolution selector draws a parameter as the parameter table names it, then its full name, and searches both
    // (the owner, 2026-11-17; ParameterNames.pickerLine). A column no parameter has (a derived value) keeps its name.
    const auto find_column = [this](const QString& column, bool bank) -> ParameterItem* {
        const std::string wanted = column.toStdString();
        const std::string first = project_->experiments.empty() ? std::string() : project_->experiments.front()->name + ".";
        for (const edi::NamedSlot& slot : edi::named_slots(*project_)) {
            const std::string own = edi::scan_results_column(slot.unique_name);
            // A free parameter is listed by its own name, which its results column may shorten (an instrument's).
            const bool match = bank ? own.size() > first.size() && own.compare(0, first.size(), first) == 0 &&
                                          own.substr(first.size()) == wanted
                                    : own == wanted || slot.unique_name == wanted;
            if (!match) continue;
            return registry_->find(slot.parameter);
        }
        return nullptr;
    };
    evolution_->setFinder([find_column](const QString& column, bool bank) -> QObject* { return find_column(column, bank); });
    evolution_->setPlacer([this](const QStringList& columns, bool bank) {
        QHash<const QObject*, int> rows;
        for (const ParameterItem* item : registry_->items()) rows.insert(item, static_cast<int>(rows.size()));
        const std::string first = project_->experiments.empty() ? std::string() : project_->experiments.front()->name + ".";
        std::map<std::string, const ParameterItem*> items;
        for (const edi::NamedSlot& slot : edi::named_slots(*project_)) {
            const ParameterItem* item = registry_->find(slot.parameter);
            if (item == nullptr) continue;
            const std::string own = edi::scan_results_column(slot.unique_name);
            if (!bank) {
                items.emplace(slot.unique_name, item);
                items.emplace(own, item);
            } else if (own.starts_with(first)) {
                items.emplace(own.substr(first.size()), item);
            }
        }
        std::vector<EvolutionViewModel::Place> places;
        places.reserve(static_cast<std::size_t>(columns.size()));
        for (const QString& column : columns) {
            const auto found = items.find(column.toStdString());
            EvolutionViewModel::Place place{column.section(QLatin1Char('.'), 0, 0)};
            if (found != items.end()) place = {found->second->blockName(), rows.value(found->second, place.row)};
            places.push_back(std::move(place));
        }
        return places;
    });
    evolution_->setSibling([this](const QString& column, bool bank) -> QObject* {
        if (!edi::scan_derived_column(column.toStdString())) return nullptr;
        // The category's row the column is in, a bank's own in the first experiment.
        std::string prefix = column.left(column.lastIndexOf(QLatin1Char('.')) + 1).toStdString();
        if (bank && !project_->experiments.empty()) prefix = project_->experiments.front()->name + "." + prefix;
        for (const edi::NamedSlot& slot : edi::named_slots(*project_)) {
            if (!slot.unique_name.starts_with(prefix)) continue;
            if (ParameterItem* item = registry_->find(slot.parameter)) return item;
        }
        return nullptr;
    });
    // The search text, as ParameterNames.pickerText spells it: the short name and the full name.
    evolution_->setLabeller([find_column](const QString& column, bool bank) {
        // How well each point fits: χ² and the agreement factors, by what they measure.
        static const QList<QPair<QString, QString>> kFactors{
            {QStringLiteral("fit_result.reduced_chi_square"), tr("Reduced χ²")},
            {QStringLiteral("fit_result.chi_square"), tr("χ²")},
            {QStringLiteral("fit_result.r_p"), tr("Rp, profile R (%)")},
            {QStringLiteral("fit_result.r_wp"), tr("Rwp, weighted profile R (%)")},
            {QStringLiteral("fit_result.r_exp"), tr("Rexp, expected R (%)")},
            {QStringLiteral("fit_result.r_bragg."), tr("R_Bragg, %1 (%)")},
            {QStringLiteral("fit_result.r_mag."), tr("R_mag, %1 (%)")}};
        for (const auto& [prefix, text] : kFactors) {
            if (prefix.endsWith(QLatin1Char('.')) ? column.startsWith(prefix) : column == prefix) {
                const QString label = prefix.endsWith(QLatin1Char('.')) ? text.arg(column.mid(prefix.size())) : text;
                return label + QStringLiteral(" · ") + column;
            }
        }
        const std::string name = column.toStdString();
        if (edi::scan_derived_column(name)) {
            // The row it belongs to (a moment's atom, a linked structure) and its symbol, as its table's header has it.
            const QStringList parts = column.split(QLatin1Char('.'));
            const qsizetype last = parts.size() - 1;
            if (last >= 2) {
                const std::string uid = (parts[last - 2] + QLatin1Char('.') + parts[last]).toStdString();
                // A name the dictionary lacks takes the label registry's words; its raw item only if neither has it.
                const LabelForms* forms = find_label_forms(QString::fromStdString(uid));
                const QString symbol = edi::has_item(uid) ? label_case(QString::fromStdString(edi::shown_label(uid)))
                                       : forms != nullptr ? forms->long_text
                                                          : parts[last];
                const std::string_view units = edi::scan_derived_column_units(name);
                const QString dimension = units.empty() ? QString() : QStringLiteral(" (%1)").arg(QString::fromUtf8(units));
                return parts[last - 1] + QLatin1Char(' ') + symbol + dimension + QStringLiteral(" · ") + column;
            }
        }
        const ParameterItem* item = find_column(column, bank);
        if (item == nullptr) {
            // A coefficient of a model the phase no longer has, named as its parameter was.
            const auto kept = edi::coefficient_column(name);
            if (!kept) return QString();
            const QString uid = QString::fromStdString(kept->category) + QStringLiteral(".value");
            const ParameterNames* names = find_parameter_names(uid);
            const QString basis = QString::fromStdString(kept->basis);
            const QString symbol = names != nullptr ? QString(names->table).replace(QLatin1String("%1"), basis) : basis;
            return QString::fromStdString(kept->structure) + QLatin1Char(' ') + symbol +
                   QStringLiteral(" (%1)").arg(QString::fromStdString(edi::scan_column_units(name))) + QStringLiteral(" · ") + column;
        }
        const QString row = item->rowLabel().isEmpty() ? QString() : item->rowLabel() + QLatin1Char(' ');
        const QString units = item->displayUnits().isEmpty() ? QString() : QStringLiteral(" (%1)").arg(item->displayUnits());
        return row + item->tableName() + units + QStringLiteral(" · ") + item->fullName();
    });
    scan_views_ = new ScanViewModel(this);
    // A series' charts follow the chosen point and bank (the owner, 2026-11-16).
    const auto focus = [this] {
        if (series()) scan_views_->setSeriesFocus(current_dataset_, current_experiment_);
    };
    connect(this, &ProjectViewModel::currentBankChanged, this, focus);
    connect(this, &ProjectViewModel::currentExperimentIndexChanged, this, focus);
    connect(this, &ProjectViewModel::seriesChanged, this, focus);
    connect(this, &ProjectViewModel::edited, this, &ProjectViewModel::syncStructureMarks);
    connect(evolution_, &EvolutionViewModel::refused, this, [this](const QString& message) {
        setLastError(message);
        announceRefused(message);
    });
    // A linked scan's files and a linked file's cached copy are read when a fit or Download needs them, never here:
    // opening touches neither the network nor the data cache (I4). An HDF5 series' template holds its template point, read from the file the project links (ADR-0130).
    try {
        edi::prepare_hdf5_series(scan_template_ ? *scan_template_ : *project_);
    } catch (const std::exception& refusal) {
        setLastError(QString::fromUtf8(refusal.what()));
    }
    const edi::Project& project = *project_;
    scan_declaration_ = scanDeclaration(project);
    scan_series_file_ = seriesFile(project);
    // A dataset row a view shows gets its extract values read, if its results row has none: for every project, as a
    // scan declared later lists its datasets in the same rows.
    // A list's rows are read for their scan values while a shown list's delegates watch them (watchExperimentRow),
    // never on a row lookup alone (edi ADR-0102 rule 6).
    if (!project.sequential_fit.declared()) {
        return;
    }
    scan_columns_ = scanColumns(project);
    makeScanSession();
    ensureScanFolder();
    // Results set aside for a run that never wrote, by an app that ended, come back first.
    if (cleared_for_run_) putResultsBack();
    else takeSetAside();
    if (!results_missing_.isEmpty())  // said once a window can show it
        QMetaObject::invokeMethod(this, [this] { announceRefused(results_missing_); }, Qt::QueuedConnection);
    scan_refusal_ = scan_session_->load(project);
    // Results no run of the app described (no provenance file at all) are taken as this template's: an edit from
    // here marks them out of date, and the provenance is written with the next save. A provenance file that is
    // there but does not read is no such run: its results are shown out of date, and the reason given.
    if (scan_session_->run().invalid) {
        setLastError(scan_session_->run().error);
    } else if (scanProcessed()) {
        auto identity = templateIdentityOf(project);
        if (scan_session_->run().identity.empty()) {
            scan_session_->assumeIdentity(std::move(identity));
        } else {
            scan_session_->migrateRunIdentity(project, std::move(identity));
        }
    }
    syncScanAdmission();
}

std::string ProjectViewModel::seriesFile(const edi::Project& project) {
    const edi::BraggPdExperiment* series = edi::hdf5_series_experiment(project);
    if (series == nullptr) return {};
    // A file inside the project by its place there, which a Save as keeps; any other by its full path.
    std::string file = series->data_path;
    if (!file.empty()) {
        const std::string& base = project.scan_data_root.empty() ? project.path : project.scan_data_root;
        const QString full = QDir::cleanPath(QString::fromStdString(edi::linked_data_file(base, file)));
        if (outside_project(base, full)) file = full.toStdString();
    }
    return file + '\x1f' + series->data_url + '\x1f' + series->collection_id + '\x1f' + series->data_digest + '\x1f' +
           series->data_member;
}

std::string ProjectViewModel::scanDeclaration(const edi::Project& project) {
    const edi::SequentialFitConfig& scan = project.sequential_fit;
    // The prepared folder of a linked scan too, and the file a linked series is read from: the datasets are listed once
    // their files are in the cache (ADR-0130), and again when a Download replaces the sparse copy a series was read
    // from in blocks with the whole file.
    std::string declared = scan.data_dir + '\x1f' + scan.file_pattern + '\x1f' + (scan.reverse ? "1" : "0") + '\x1f' +
                           scan.template_file + '\x1f' + project.linked_scan_folder + '\x1f' +
                           project.linked_series_file + '\x1f' + seriesFile(project);
    for (const auto& bank : scan.experiments) {
        declared += '\x1e' + bank->experiment_id.value() + '\x1f' + bank->file_pattern.value();
    }
    for (const auto& rule : scan.extract) {
        declared += '\x1e' + rule->id.value() + '\x1f' + rule->target.value() + '\x1f' + rule->pattern.value() + '\x1f' +
                    (rule->required.get() ? "1" : "0");
    }
    return declared;
}

QStringList ProjectViewModel::scanColumns(const edi::Project& project) {
    QStringList columns;
    // The rule's name with a capital, as the other headers; its unit is in each cell, as the selectors show it (the
    // owner, 2026-11-17).
    for (const auto& rule : project.sequential_fit.extract) {
        QString id = QString::fromStdString(rule->id.value());
        if (!id.isEmpty()) id[0] = id[0].toUpper();
        columns.append(id);
    }
    return columns;
}

void ProjectViewModel::makeScanSession() {
    scan_session_ = new ScanSession(this);
    scan_session_->setListShown(!experiment_lists_shown_.empty());
    scan_session_->setRowDemanded([this](int row) { return experimentRowDemanded(row); });
    connect(scan_session_, &ScanSession::metadataLoaded, this, [this](int first, int last) {
        for (int index = first; index <= last; ++index) {
            syncDataset(index);
        }
        // The template's own point waits for its dataset's extracted value.
        evolution_->setTemplate(&scanTemplateOrModel());
        evolution_->syncParameters();
    });
}

void ProjectViewModel::ensureScanFolder() {
    if (!project_->path.empty() || !project_->scan_data_root.empty()) return;
    try {
        project_->scan_data_root = edi::fresh_archive_directory("scan-data");
        if (scan_template_) scan_template_->scan_data_root = project_->scan_data_root;
    } catch (const std::exception& problem) {
        setLastError(tr("A working folder for the datasets could not be made: %1").arg(QString::fromUtf8(problem.what())));
    }
}

void ProjectViewModel::followScanDeclaration(bool copied) {
    // The scan as the project declares it now, whichever door the edit came through (a page, an applied text, an
    // undo): a changed declaration lists its datasets, reads its results and extraction and is admitted again, as
    // opening the edited project does. A read the previous listing asked for delivers nothing (ScanSession::load).
    const std::string declared = scanDeclaration(*project_);
    if (declared == scan_declaration_) {
        return;
    }
    const bool anew = scan_declaration_.empty();  // linked again (declareDataFolder): the files can hold other data
    // What says which data are the scan's (scanDeclaration): the folder and the pattern, which come first, and what each
    // experiment reads, after them. A download changes only the places between.
    const auto data = [](const std::string& text) {
        const std::size_t rest = text.find('\x1e');
        return text.substr(0, text.find('\x1f', text.find('\x1f') + 1)) + (rest == std::string::npos ? "" : text.substr(rest));
    };
    std::string file = seriesFile(*project_);
    const bool otherFile = file != scan_series_file_;
    const bool downloaded = otherFile && !project_->linked_series_file.empty();
    if (!copied && ((otherFile && !downloaded) || data(declared) != data(scan_declaration_))) unwritten_outcome_.reset();
    scan_declaration_ = declared;
    scan_series_file_ = std::move(file);
    if (QStringList columns = scanColumns(*project_); columns != scan_columns_) {
        scan_columns_ = std::move(columns);
        emit scanColumnsChanged();
    }
    const edi::ScanDatasets listed = scan_session_ != nullptr ? scan_session_->datasets() : edi::ScanDatasets{};
    // What the model holds was read from a file of the old listing: it is not the shown dataset's any more, and a read
    // the old listing asked for delivers nothing (startViewRead).
    const auto forgetProjection = [this] {
        projected_dataset_ = -1;
        ++view_request_;
        view_applied_ = view_request_;
        publishCalculating();
    };
    if (!project_->sequential_fit.declared()) {
        forgetProjection();
        if (scan_session_ != nullptr) {
            evolution_->setTemplate(nullptr);
            evolution_->setScan(nullptr, project_.get(), {});
            scan_views_->setScan(nullptr, project_.get(), {});
            scan_session_->deleteLater();
            scan_session_ = nullptr;
        }
        scan_refusal_.clear();
        syncDatasets();
        return;
    }
    if (scan_session_ == nullptr) {
        makeScanSession();
    }
    ensureScanFolder();
    scan_refusal_ = scan_session_->load(*project_);
    emit missingDataFolderChanged();
    // Other files at the same rows (another folder or pattern, the order reversed): the shown dataset is read from its
    // new file. Rules that only extract other values keep the files, and the shown dataset only takes its new row.
    // Two HDF5 files of one name list the same rows, so the file itself is compared too.
    if (anew || otherFile || scan_session_->datasets().files != listed.files ||
        scan_session_->datasets().directory != listed.directory) {
        forgetProjection();
    }
    syncScanAdmission();
    showScanResults();
    // The dataset shown is read again from the new listing, the first one if the listing no longer reaches it.
    const int count = scan_ ? static_cast<int>(scan_session_->datasets().files.size()) : 0;
    if (current_dataset_ >= 0 && count > 0) {
        viewDataset(std::min(current_dataset_, count - 1), true);
    }
}

bool ProjectViewModel::series() const {
    return scan_ && scan_session_ != nullptr && scan_session_->datasets().joint();
}

const edi::ExperimentGroup* ProjectViewModel::selectedExperimentGroup() const {
    if (scan_ || current_group_ < 0 || current_group_ >= static_cast<int>(groups_.size())) return nullptr;
    return &groups_[static_cast<std::size_t>(current_group_)];
}

int ProjectViewModel::currentDatasetIndex() const {
    if (scan_) return current_dataset_;
    const auto* group = selectedExperimentGroup();
    if (group == nullptr || current_experiment_ < 0) return -1;
    const auto block = static_cast<std::size_t>(current_experiment_);
    const auto dataset = std::ranges::find_if(group->datasets, [block](const auto& item) {
        return std::ranges::find(item.blocks, block) != item.blocks.end();
    });
    return dataset == group->datasets.end() ? -1 : static_cast<int>(dataset - group->datasets.begin());
}

const edi::DatasetGroup* ProjectViewModel::selectedDataset() const {
    const int dataset = currentDatasetIndex();
    const auto* group = selectedExperimentGroup();
    return group != nullptr && dataset >= 0 ? &group->datasets[static_cast<std::size_t>(dataset)] : nullptr;
}

int ProjectViewModel::currentBank() const {
    if (series()) return current_experiment_;
    const auto* dataset = selectedDataset();
    if (dataset == nullptr || !dataset->banked) return -1;
    const auto bank = std::ranges::find(dataset->blocks, static_cast<std::size_t>(current_experiment_));
    return static_cast<int>(bank - dataset->blocks.begin());
}

int ProjectViewModel::bankBlock(int bank) const {
    if (bank < 0) return -1;
    if (series()) return bank < experiment_models_.size() ? bank : -1;
    const auto* dataset = selectedDataset();
    if (dataset == nullptr || !dataset->banked || bank >= static_cast<int>(dataset->blocks.size())) return -1;
    return static_cast<int>(dataset->blocks[static_cast<std::size_t>(bank)]);
}

void ProjectViewModel::setCurrentBank(int bank) {
    const int block = bankBlock(bank);
    if (block < 0 || block == current_experiment_) return;
    if (!series()) {
        setCurrentExperimentIndex(block);
        return;
    }
    current_experiment_ = block;
    emit currentBankChanged();
    publishCurrent();
}

void ProjectViewModel::showBlockOf(const BlockText* text) {
    for (int i = 0; i < structure_models_.size(); ++i) {
        if (structure_models_[i]->text() == text) return setCurrentStructureIndex(i);
    }
    for (int i = 0; i < experiment_models_.size(); ++i) {
        if (experiment_models_[i]->text() == text) return scan_ ? setCurrentBank(i) : setCurrentExperimentIndex(i);
    }
}

QStringList ProjectViewModel::bankLabels() const {
    QStringList labels;
    if (series()) {
        for (const ExperimentViewModel* experiment : experiment_models_) labels.append(experiment->name());
    } else if (const auto* dataset = selectedDataset(); dataset != nullptr && dataset->banked) {
        for (const std::size_t block : dataset->blocks) {
            if (const auto* experiment = experiment_models_.value(static_cast<int>(block))) {
                labels.append(experiment->name());
            }
        }
    }
    return labels;
}

QString ProjectViewModel::seriesName() const {
    if (!project_->experiment_sets.empty()) return QString::fromStdString(project_->experiment_sets.front()->id.value());
    if (const auto groups = edi::experiment_groups(*project_); groups.size() == 1) return QString::fromStdString(groups.front().name);
    if (!project_->structures.empty()) return QString::fromStdString(project_->structures.front()->name.value());
    return QString::fromStdString(project_->experiment().name);
}

QString ProjectViewModel::seriesVariable() const {
    return !series() || project_->sequential_fit.extract.empty() ? tr("Run") : extractedTitle();
}

QString ProjectViewModel::extractedTitle() const {
    if (project_->sequential_fit.extract.empty()) return {};
    const auto& extract = *project_->sequential_fit.extract.front();
    const QString unit = QString::fromStdString(edi::scan_target_unit(extract.target));
    const QString name = scan_columns_.value(0, QString::fromStdString(extract.id));
    return unit.isEmpty() || name.contains(unit) ? name : name + QStringLiteral(" (") + unit + u')';
}

int ProjectViewModel::seriesPointCount() const {
    if (!series()) return 0;
    const auto& datasets = scan_session_->datasets();
    return static_cast<int>(datasets.files.size() + datasets.incomplete.size());
}

QString ProjectViewModel::pointName(int point) const {
    if (!series() || point < 0 || point >= seriesPointCount()) return {};
    const auto& datasets = scan_session_->datasets();
    const auto at = static_cast<std::size_t>(point);
    if (at >= datasets.files.size()) return QString::fromStdString(datasets.incomplete[at - datasets.files.size()].key);
    const QString value = datasetRow(point).extracted.value(0);
    return value.isEmpty() ? QString::fromStdString(datasets.files[at]) : value;
}

QString ProjectViewModel::pointProblem(int point) const {
    if (!series()) return {};
    const auto& datasets = scan_session_->datasets();
    const auto at = static_cast<std::size_t>(point);
    if (point < 0 || at < datasets.files.size() || at >= datasets.files.size() + datasets.incomplete.size()) return {};
    return QString::fromStdString(datasets.incomplete[at - datasets.files.size()].reason);
}

void ProjectViewModel::syncBanks() {
    QList<BankListModel::Bank> banks;
    const int count = static_cast<int>(bankLabels().size());
    // A series' bank shows its own file of the run shown.
    const std::vector<std::string>* files = nullptr;
    if (series() && scan_session_ != nullptr) {
        const auto& points = scan_session_->datasets().point_files;
        if (current_dataset_ >= 0 && current_dataset_ < static_cast<int>(points.size()))
            files = &points[static_cast<std::size_t>(current_dataset_)];
    }
    for (int bank = 0; count > 1 && bank < count; ++bank) {
        const int block = bankBlock(bank);
        ExperimentViewModel* experiment = experiment_models_.value(block);
        if (experiment == nullptr) continue;
        QString file = experiment->dataFile();
        if (files != nullptr && block < static_cast<int>(files->size())) {
            file = QFileInfo(QString::fromStdString((*files)[static_cast<std::size_t>(block)])).fileName();
        } else if (file.isEmpty()) {
            // Data held in the project are in the experiment's own file.
            const auto& held = project_->experiments[static_cast<std::size_t>(block)];
            file = QFileInfo(QString::fromStdString(edi::experiment_file(*project_, held->name))).fileName();
        }
        banks.append({experiment->name(), experiment, block,
                      angle_text(edi::detector_angle(*project_->experiments[static_cast<std::size_t>(block)])), file});
    }
    bank_list_->setBanks(banks);
}

QList<int> ProjectViewModel::instrumentBlocks(int group) const {
    QList<int> blocks;
    if (series()) {
        for (int block = 0; block < experiment_models_.size(); ++block) blocks.append(block);
    } else if (!scan_ && group >= 0 && group < static_cast<int>(groups_.size())) {
        const auto& owner = groups_[static_cast<std::size_t>(group)];
        if (std::ranges::any_of(owner.datasets, [](const auto& dataset) { return dataset.blocks.size() > 1; })) {
            for (const std::size_t block : owner.blocks) blocks.append(static_cast<int>(block));
        } else {
            blocks.append(group == current_group_ ? current_experiment_ : static_cast<int>(owner.blocks.front()));
        }
    }
    return blocks;
}

InstrumentLoadPlan ProjectViewModel::planInstrumentLoad(const QString& path, const QList<int>& blocks) {
    InstrumentLoadPlan plan = matchInstrument(path, blocks);
    // Blocks below 0 are Create experiment's (newExperimentBlocks), whose dialog shows the refusal.
    if (new_ && !blocks.isEmpty() && blocks.front() < 0) {
        if (plan.error.isEmpty()) {
            new_->refused_instrument.reset();
            new_->instrument_refusal.clear();
            announceNew();
        } else {
            refuseNewInstrument(path, plan.error);
        }
    }
    return plan;
}

InstrumentLoadPlan ProjectViewModel::matchInstrument(const QString& path, const QList<int>& blocks) {
    InstrumentLoadPlan plan;
    planned_instrument_.reset();
    const bool fresh = new_ && !blocks.isEmpty() && blocks.front() < 0;
    const std::vector<ReadPreview>* patterns = fresh ? newPatterns() : nullptr;
    if (!fresh && userEditsShownFit()) {
        plan.error = shownFitEditRefusal();
        return plan;
    }
    const auto held = [&](int block) {
        if (fresh) return block < 0 && block >= -(patterns ? static_cast<int>(patterns->size()) : 1);
        return block >= 0 && block < static_cast<int>(project_->experiments.size());
    };
    const auto pattern = [&](int block) { return patterns ? &(*patterns)[static_cast<std::size_t>(-block - 1)] : nullptr; };
    if (blocks.isEmpty() || !std::ranges::all_of(blocks, held)) {
        plan.error = tr("The experiment is no longer in the project");
        return plan;
    }
    try {
        planned_instrument_ = std::make_shared<const edi::InstrumentFile>(edi::read_instrument_file(path.toStdString()));
    } catch (const std::exception& error) {
        const QString refusal = QString::fromUtf8(error.what());
        setLastError(refusal);
        plan.error = refusal;
        return plan;
    }
    planned_instrument_path_ = path;
    const edi::InstrumentFile& file = *planned_instrument_;
    const auto bank_label = [&](const std::string& name) {
        const QString text = QString::fromStdString(name);
        bool numbered = false;
        (void)text.toInt(&numbered);
        return numbered ? tr("Bank %1").arg(text) : text.isEmpty() ? QString::fromStdString(file.name) : text;
    };
    QStringList notes;
    std::vector<std::optional<double>> source_angles;
    for (const edi::InstrumentBank& bank : file.banks) {
        if (!bank.refusal.empty()) {
            notes.append(tr("%1 cannot be read: %2").arg(bank_label(bank.name), QString::fromStdString(bank.refusal)));
            continue;
        }
        const auto angle = edi::detector_angle(bank);
        source_angles.push_back(angle);
        const QString label = bank_label(bank.name);
        plan.sources.append({.bank = QString::fromStdString(bank.name),
                             .label = angle ? label + QStringLiteral(" · ") + angle_text(angle) : label});
    }
    if (plan.sources.isEmpty() && !notes.isEmpty()) {
        setLastError(notes.front());
        plan.error = notes.front();
        return plan;
    }
    // Each dataset's banks are matched among themselves: several datasets of one instrument share a file's banks.
    QList<QList<int>> datasets;
    if (blocks.size() == 1 || (!fresh && series())) {
        datasets.append(blocks);
    } else if (fresh) {
        std::map<std::string, qsizetype> files;
        for (const int block : blocks) {
            const auto [row, first] = files.try_emplace(pattern(block)->pattern.file, datasets.size());
            if (first) datasets.append(QList<int>{});
            datasets[row->second].append(block);
        }
    } else {
        for (const auto& group : groups_)
            for (const auto& dataset : group.datasets) {
                QList<int> members;
                for (const int block : blocks)
                    if (std::ranges::find(dataset.blocks, static_cast<std::size_t>(block)) != dataset.blocks.end())
                        members.append(block);
                if (!members.isEmpty()) datasets.append(members);
            }
    }
    for (const QList<int>& members : datasets) {
        std::vector<std::optional<double>> angles;
        for (const int block : members)
            angles.push_back(!fresh           ? edi::detector_angle(*project_->experiments[static_cast<std::size_t>(block)])
                             : pattern(block) ? edi::detector_angle(*pattern(block)->experiment)
                                              : std::nullopt);
        std::vector<edi::BankMatch> matches;
        if (blocks.size() == 1) {
            matches.push_back({edi::closest_detector_bank(angles.front(), source_angles)});
        } else {
            matches = edi::match_detector_banks(angles, source_angles);
        }
        for (qsizetype i = 0; i < members.size(); ++i) {
            const auto& match = matches[static_cast<std::size_t>(i)];
            const ExperimentViewModel* experiment = experiment_models_.value(members[i]);
            plan.banks.append({.block = members[i],
                               .name = experiment != nullptr ? experiment->name()
                                       : pattern(members[i])
                                           ? QString::fromStdString(pattern(members[i])->experiment->name.value())
                                           : newExperimentTarget() != nullptr ? newExperimentTarget()->name() : QString(),
                               .angle = angle_text(angles[static_cast<std::size_t>(i)]),
                               .source = match.source ? static_cast<int>(*match.source) : -1,
                               .unclear = match.unclear});
        }
    }
    if (const auto zero = edi::shared_zero(file)) {
        QStringList names;
        for (const std::string& name : zero->banks) names.append(bank_label(name));
        const QString stated = tr("%1 state the same zero offset, %2. FullProf writes its last pattern's zero into every bank")
                                   .arg(names.join(QStringLiteral(", ")), QString::number(zero->value));
        notes.append(zero->taken ? tr("%1, so check each bank's zero offset after loading.").arg(stated)
                                 : tr("%1, so each bank keeps its own zero offset.").arg(stated));
    }
    setLastError({});
    plan.direct = blocks.size() == 1 && file.banks.size() == 1;
    plan.file = QString::fromStdString(file.name);
    plan.notes = notes;
    return plan;
}

bool ProjectViewModel::loadInstrumentBanks(const QString& path, const QList<int>& blocks, const QStringList& banks) {
    const bool fresh = new_ && !blocks.isEmpty() && blocks.front() < 0;
    if (!fresh && heldForShownFit()) return false;
    const std::shared_ptr<const edi::InstrumentFile> file =
        planned_instrument_path_ == path ? std::exchange(planned_instrument_, nullptr) : nullptr;
    if (file == nullptr || blocks.isEmpty() || blocks.size() != banks.size()) return false;
    if (fresh) return chooseNewInstrument(path, file, blocks, banks);
    std::vector<edi::InstrumentBankLoad> loads;
    std::vector<std::pair<std::string, std::string>> names;  // each experiment's name and its bank of the file
    QStringList notes;
    for (qsizetype i = 0; i < blocks.size(); ++i) {
        if (blocks[i] < 0 || blocks[i] >= static_cast<int>(project_->experiments.size())) return false;
        loads.push_back({project_->experiments[static_cast<std::size_t>(blocks[i])].get(), banks[i].toStdString()});
        names.emplace_back(loads.back().experiment->name.value(), loads.back().bank);
        for (const edi::InstrumentBank& bank : file->banks) {
            const QString note = QString::fromStdString(bank.note);
            if (bank.name == loads.back().bank && !note.isEmpty() && !notes.contains(note)) notes.append(note);
        }
    }
    const QPointer<ProjectViewModel> self(this);
    const auto to_template = [names = std::move(names), file](edi::Project& project) {
        std::vector<edi::InstrumentBankLoad> own;
        for (const auto& [name, bank] : names) {
            const auto row = std::ranges::find_if(project.experiments, [&](const auto& held) { return held->name.value() == name; });
            if (row != project.experiments.end()) own.push_back({row->get(), bank});
        }
        edi::load_instrument_banks(own, *file);
    };
    const QString refusal = apply_undoable(edi::Edit::instrument_banks(std::move(loads), file), to_template);
    if (!refusal.isEmpty() || !self) return refusal.isEmpty();
    if (!notes.isEmpty()) emit information(notes.join(QLatin1Char('\n')));
    return true;
}

void ProjectViewModel::syncSeries() {
    ++series_revision_;
    syncBanks();
    emit seriesChanged();
    emit bankLabelsChanged();
    emit seriesNameChanged();
    emit seriesVariableChanged();
    emit seriesPointCountChanged();
}

bool ProjectViewModel::seriesMatches() const {
    // A scan of one experiment fits its template against each file; a series of joint fits fits every experiment
    // it names, in project order, against its file of each point (ADR-0088).
    if (scan_session_ == nullptr) return false;
    const std::vector<std::string>& named = scan_session_->datasets().experiments;
    if (named.empty()) return project_->experiments.size() == 1;
    if (named.size() != project_->experiments.size()) return false;
    for (std::size_t at = 0; at < named.size(); ++at) {
        if (project_->experiments[at]->name != named[at]) return false;
    }
    return true;
}

void ProjectViewModel::syncScanAdmission() {
    // A scan fits one template experiment against each listed file: with another experiment loaded beside it, or
    // no scan to list, the datasets are not shown and the scan modes do not run.
    const bool listed = scan_session_ != nullptr && !scan_session_->datasets().files.empty();
    const bool scan = listed && seriesMatches();
    if (scan != scan_) {
        scan_ = scan;
        if (!scan_) {
            current_dataset_ = -1;
            projected_dataset_ = -1;
            scan_template_.reset();
        }
        emit scanChanged();
        emit seriesModeChanged();
        // A scan starts on its template's row, so the selectors name a dataset from the start (the owner, 2026-11-04).
        if (scan_ && current_dataset_ < 0) {
            if (const int at = templateIndex(); at >= 0) {
                current_dataset_ = at;
                syncDataset(at);
                emit currentExperimentIndexChanged();
            }
        }
    }
}

QString ProjectViewModel::scanRefusal() const {
    if (scan_session_ == nullptr) {
        return tr("This project declares no scan (_sequential_fit)");
    }
    if (!seriesMatches()) {
        if (scan_session_->datasets().joint()) {
            return tr("The series of joint fits names %1 experiments; this project has %2")
                .arg(scan_session_->datasets().experiments.size())
                .arg(project_->experiments.size());
        }
        return tr("A scan fits one template experiment against each file; this project has %1 experiments")
            .arg(project_->experiments.size());
    }
    if (scan_session_->datasets().files.empty()) {
        return scan_refusal_.isEmpty() ? tr("The scan lists no data file") : scan_refusal_;
    }
    // A results file that does not read as this scan's is neither continued nor replaced by a run; Reset fits
    // clears it (one Undo step).
    if (!scan_session_->index().error.empty()) {
        return tr("The scan's results cannot be read (%1): Reset fits clears them")
            .arg(QString::fromStdString(scan_session_->index().error));
    }
    if (scan_session_->run().invalid) {
        return tr("The scan's run record cannot be read (%1): Reset fits clears it").arg(scan_session_->run().error);
    }
    return {};
}

int ProjectViewModel::templateIndex() const {
    // A scan that names no start dataset starts from its first, as the fit does.
    return scan_ ? scan_session_->place(edi::effective_scan_template_file(scanTemplateOrModel(), scan_session_->datasets())) : -1;
}

int ProjectViewModel::scanFittedCount(int count) const {
    int fitted = 0;
    for (int index = 0; index < count; ++index)
        if (dataset_fitted(datasetRow(index).outcome)) ++fitted;
    return fitted;
}

ExperimentListModel::Dataset ProjectViewModel::datasetRow(int index) const {
    ExperimentListModel::Dataset dataset;
    // A row the list still holds while the session already lists fewer files, or has ended (a re-list after save or
    // Undo, before the list follows), reads as empty.
    if (scan_session_ == nullptr) {
        return dataset;
    }
    const auto& files = scan_session_->datasets().files;
    if (index < 0 || static_cast<std::size_t>(index) >= files.size()) {
        return dataset;
    }
    dataset.file = QString::fromStdString(files[static_cast<std::size_t>(index)]);
    // A scan's dataset is named by its file's stem (T005 for T005.dat).
    dataset.name = QFileInfo(dataset.file).completeBaseName();
    dataset.is_template = files[static_cast<std::size_t>(index)] == edi::effective_scan_template_file(scanTemplateOrModel(), scan_session_->datasets());
    dataset.outcome = scan_session_->outcome(index);
    // A fitted dataset's χ² from its results row, as a single fit's reliability shows it.
    const auto& results = scan_session_->index().rows;
    if (static_cast<std::size_t>(index) < results.size() && results[static_cast<std::size_t>(index)].offset >= 0) {
        dataset.reliability = QString::fromStdString(edi::label("fit_result.reduced_chi_square") + " ") +
                              QString::fromStdString(edi::shown_text(
                                  "fit_result.reduced_chi_square", results[static_cast<std::size_t>(index)].reduced_chi_square));
    }
    if (const edi::FitReading single =
            edi::start_dataset_fit(scanTemplateOrModel(), files[static_cast<std::size_t>(index)]);
        single.held()) {
        dataset.outcome = recorded_outcome(single);
        if (single.of == edi::FitReading::Of::dataset) dataset.reliability = tr("as fitted, not checked on the saved values");
    }
    if (const std::vector<std::string>* values = scan_session_->extracted(index)) {
        std::size_t rule = 0;
        for (const auto& extract : project_->sequential_fit.extract) {
            QString value = rule < values->size() ? QString::fromStdString((*values)[rule]) : QString();
            const QString unit = QString::fromStdString(edi::scan_target_unit(extract->target));
            if (!value.isEmpty() && !unit.isEmpty()) {
                value += QStringLiteral(" ") + unit;
            }
            dataset.extracted.append(value);
            ++rule;
        }
    } else if (const QString error = scan_session_->metadataError(index); !error.isEmpty()) {
        // A file whose extract rules could not be read says so, rather than reading as one without values.
        dataset.extracted.append(tr("unreadable"));
    }
    return dataset;
}

void ProjectViewModel::syncDatasets() {
    syncDatasetRows();
    syncExperimentGroups();
}

namespace {
// The experiment type's chips in the Experiments table: the sample form, the probe, the beam mode and the scattering
// type, as tags.json names them (edi ADR-0134).
QVariantList type_tags(const ExperimentViewModel* experiment) {
    QVariantList tags;
    if (experiment == nullptr) return tags;
    const std::pair<QString, QString> values[] = {{QStringLiteral("sampleForm"), experiment->sampleFormToken()},
                                                  {QStringLiteral("probe"), experiment->radiationProbeToken()},
                                                  {QStringLiteral("beamMode"), experiment->beamModeToken()},
                                                  {QStringLiteral("scatteringType"), experiment->scatteringTypeToken()}};
    for (const auto& [family, value] : values) tags.append(tagChipMap(tagChip(family, value, value)));
    return tags;
}
}  // namespace

ExperimentListModel::Dataset ProjectViewModel::seriesRow(int index) const {
    ExperimentListModel::Dataset dataset = datasetRow(index);
    // A series' dataset is named by its matched data file's stem, not by its point key; the series is the experiment
    // (edi ADR-0134).
    dataset.is_template = false;
    if (scan_session_ == nullptr) {
        return dataset;
    }
    const auto& files = scan_session_->datasets().point_files;
    const auto at = static_cast<std::size_t>(index);
    if (at < files.size()) {
        if (files[at].size() == 1) dataset.name = QFileInfo(QString::fromStdString(files[at].front())).completeBaseName();
        dataset.file = files[at].size() == 1 ? QString::fromStdString(files[at].front())
                                             : tr("%1 banks").arg(files[at].size());
    }
    return dataset;
}

void ProjectViewModel::ensureNewStructureOptions() {
    if (new_structure_kind_options_ != nullptr) return;
    new_structure_kind_options_ = new OptionListModel(this);
    new_structure_kind_options_->setOptions({"crystal", "magnetic"}, "crystal",
                                            {tr("Crystal").toStdString(), tr("Magnetic").toStdString()});
    new_structure_calc_method_options_ = new OptionListModel(this);
    new_structure_calc_method_options_->setItemOptions("structure.calc_method", {"rietveld", "le_bail", "pawley"},
                                                       "rietveld");
}

void ProjectViewModel::recountScanFitted() {
    const int count = static_cast<int>(scan_session_->datasets().files.size());
    scan_fitted_.assign(static_cast<std::size_t>(count), 0);
    scan_fitted_total_ = 0;
    for (int index = 0; index < count; ++index)
        if (dataset_fitted(datasetRow(index).outcome)) {
            scan_fitted_[static_cast<std::size_t>(index)] = 1;
            ++scan_fitted_total_;
        }
}

ExperimentGroupListModel::Group ProjectViewModel::scanGroup() {
    ExperimentViewModel* experiment = experiment_models_.value(0);
    const int count = static_cast<int>(scan_session_->datasets().files.size());
    // The chip follows the fitting mode as set, on every page and after any fit (the owner, 2026-12-08).
    const QString group_mode = QString::fromStdString(edi::effective_fitting_mode(*project_));
    return {series() ? seriesName() : experiment != nullptr ? experiment->name() : QString(), experiment,
            experiment != nullptr ? experiment->fitOutcome() : QString(), count, type_tags(experiment), 0,
            group_mode, 0, scan_fitted_total_};
}

void ProjectViewModel::syncExperimentGroups() {
    QList<ExperimentGroupListModel::Group> rows;
    QList<ExperimentViewModel*> datasets;
    QList<int> blocks;
    if (scan_) {
        // A scan, or a series, is one experiment whose datasets are its files (or its runs).
        groups_.clear();
        ExperimentViewModel* experiment = experiment_models_.value(0);
        const int count = static_cast<int>(scan_session_->datasets().files.size());
        recountScanFitted();
        rows.append(scanGroup());
        current_group_ = 0;
        dataset_list_->setColumns(scan_columns_);
        if (!dataset_list_->showsDatasets(experiment, count)) {
            if (series())
                dataset_list_->setDatasets(experiment, count, [this](int index) { return seriesRow(index); });
            else
                dataset_list_->setDatasets(experiment, count, [this](int index) { return datasetRow(index); });
        } else {
            dataset_list_->datasetsChanged();
        }
        group_list_->setGroups(rows);
        syncBanks();
        emit bankLabelsChanged();
        return;
    }
    groups_ = edi::experiment_groups(*project_);
    current_group_ = edi::experiment_group_of(groups_, static_cast<std::size_t>(std::max(current_experiment_, 0)));
    if (current_experiment_ < 0) current_group_ = -1;
    for (const auto& group : groups_) {
        const int first = static_cast<int>(group.blocks.front());
        ExperimentViewModel* experiment = experiment_models_.value(first);
        // The group's fit outcome is its first fitted dataset's: of several banks the worst, as its own row shows it.
        QString outcome;
        int fitted = 0;
        for (const auto& dataset : group.datasets) {
            bool complete = true;
            edi::FitReading worst;
            for (const std::size_t block : dataset.blocks) {
                const auto* member = experiment_models_.value(static_cast<int>(block));
                const QString result = member != nullptr ? member->fitOutcome() : QString();
                complete &= dataset_fitted(result);
                const edi::FitReading fit = edi::experiment_fit(*project_, block);
                if (fit.ended && (!worst.ended || edi::outcome_rank(fit.status) > edi::outcome_rank(worst.status)))
                    worst = fit;
            }
            if (outcome.isEmpty()) outcome = recorded_outcome(worst);
            if (complete) ++fitted;
        }
        const int banks = group.datasets.size() == 1 && group.datasets.front().banked
                              ? static_cast<int>(group.blocks.size()) : 0;
        const bool banked = std::ranges::any_of(group.datasets, [](const auto& dataset) { return dataset.banked; });
        QString pending;
        for (const std::size_t block : group.blocks)
            if (pending.isEmpty()) pending = pendingDownload(*project_->experiments[block]);
        rows.append({QString::fromStdString(group.name), experiment, outcome, static_cast<int>(group.datasets.size()),
                     type_tags(experiment), first,
                     group.blocks.size() == 1 ? QStringLiteral("single")
                                                : QString::fromStdString(edi::effective_fitting_mode(*project_)),
                     first, fitted, banks, banked, pending,
                     group.blocks.size() == 1 && fitted == 1
                         ? QString::fromStdString(edi::reliability_text(*project_, group.blocks.front())) : QString()});
    }
    const auto* selected = selectedExperimentGroup();
    if (selected != nullptr) {
        for (const auto& dataset : selected->datasets) {
            const int block = static_cast<int>(dataset.blocks.front());
            if (ExperimentViewModel* member = experiment_models_.value(block)) {
                datasets.append(member);
                blocks.append(block);
            }
        }
        group_dataset_.insert(QString::fromStdString(selected->name), current_experiment_);
    }
    dataset_list_->setColumns({});
    dataset_list_->setExperiments(datasets, *project_, blocks, selected);
    group_list_->setGroups(rows);
    syncBanks();
    emit currentDatasetIndexChanged();
    emit bankLabelsChanged();
    emit currentBankChanged();
}

void ProjectViewModel::selectExperimentGroup(int group) {
    if (scan_ || group < 0 || group >= static_cast<int>(groups_.size())) return;
    const auto& members = groups_[static_cast<std::size_t>(group)].blocks;
    if (members.empty()) return;
    // The dataset last shown in that experiment, else its first.
    int block = static_cast<int>(members.front());
    const int remembered = group_dataset_.value(QString::fromStdString(groups_[static_cast<std::size_t>(group)].name), -1);
    if (remembered >= 0 && std::find(members.begin(), members.end(), static_cast<std::size_t>(remembered)) != members.end())
        block = remembered;
    setCurrentExperimentIndex(block);
}

void ProjectViewModel::syncDatasetRows() {
    syncScanAdmission();
    if (!scan_) {
        experiment_list_->setColumns({});
        experiment_list_->setExperiments(experiment_models_, *project_);
        syncPatternColours();
        return;
    }
    if (series()) {
        // Every run of a series is a row, as a scan lists its files (the owner, 2026-11-16): its recorded value in the
        // series variable's column, and in its Data file cell its one file or how many banks it has.
        const int runs = static_cast<int>(scan_session_->datasets().files.size());
        ExperimentViewModel* first = experiment_models_.value(0);
        experiment_list_->setColumns(scan_columns_);
        const auto row = [this](int index) { return seriesRow(index); };
        // Listed already: a run's own change comes one row at a time (syncDataset); every row is announced again only
        // when what all rows show changes (the series' name, the columns), never at each publication, which made the
        // table measure every run again at each followed point.
        const QString signature = seriesName() + QLatin1Char('|') + scan_columns_.join(QLatin1Char('|'));
        if (experiment_list_->showsDatasets(first, runs)) {
            if (signature != dataset_rows_signature_) {
                experiment_list_->datasetsChanged();
            }
        } else {
            experiment_list_->setDatasets(first, runs, row);
        }
        dataset_rows_signature_ = signature;
        syncSeries();
        syncPatternColours();
        return;
    }
    const int count = static_cast<int>(scan_session_->datasets().files.size());
    ExperimentViewModel* experiment = experiment_models_.value(0);
    experiment_list_->setColumns(scan_columns_);
    if (experiment_list_->showsDatasets(experiment, count)) {
        experiment_list_->datasetsChanged();
    } else {
        experiment_list_->setDatasets(experiment, count, [this](int index) { return datasetRow(index); });
    }
    if (experiment != nullptr) {
        experiment->setFitOutcome(current_dataset_ >= 0 && current_dataset_ < count ? datasetRow(current_dataset_).outcome
                                                                                    : QString());
    }
    syncPatternColours();
}

void ProjectViewModel::setColourScheme(const QString& scheme) {
    if (scheme != colour_scheme_) {
        colour_scheme_ = scheme;
        emit colourSchemeChanged();
        syncColourPositions();
    }
}

int ProjectViewModel::parameterNumber(const QString& uniqueName) const {
    const std::string name = uniqueName.toStdString();
    for (const edi::NamedSlot& slot : edi::named_slots(*project_)) {
        if (slot.unique_name == name) {
            return parameters_->numberOf(registry_->find(slot.parameter));
        }
    }
    return 0;
}

ParameterItem* ProjectViewModel::parameterNamed(const QString& uniqueName) const {
    ++name_lookups_for_test;
    const std::string name = uniqueName.toStdString();
    for (const edi::NamedSlot& slot : edi::named_slots(*project_)) {
        if (slot.unique_name == name) {
            return registry_->find(slot.parameter);
        }
    }
    return nullptr;
}

QList<ParameterItem*> ProjectViewModel::parametersNamed(const QStringList& uniqueNames) const {
    ++name_lookups_for_test;
    std::unordered_map<std::string, const edi::Parameter*> parameters;
    for (const edi::NamedSlot& slot : edi::named_slots(*project_)) parameters.try_emplace(slot.unique_name, slot.parameter);
    QList<ParameterItem*> items;
    items.reserve(uniqueNames.size());
    for (const QString& name : uniqueNames) {
        const auto found = parameters.find(name.toStdString());
        items.append(found != parameters.end() ? registry_->find(found->second) : nullptr);
    }
    return items;
}

int ProjectViewModel::colourPositionCount() const {
    int count = 1;
    for (const int position : experiment_colour_positions_ + structure_colour_positions_) {
        count = std::max(count, position + 1);
    }
    return count;
}

std::vector<std::size_t> ProjectViewModel::colourPositions() const {
    std::vector<std::size_t> out;
    for (const int position : experiment_colour_positions_ + structure_colour_positions_) {
        out.push_back(static_cast<std::size_t>(position));
    }
    return out;
}

QStringList ProjectViewModel::structureIcons() const {
    QStringList icons;
    for (const edi::StructureMark& mark : structure_marks_) {
        const std::string_view icon = edi::structure_icon(mark.magnetic);
        icons.append(QString::fromLatin1(icon.data(), static_cast<qsizetype>(icon.size())));
    }
    return icons;
}

void ProjectViewModel::syncStructureMarks() {
    const auto& structures = project_->structures;
    if (structures.size() != static_cast<std::size_t>(structure_models_.size())) return;
    // Matching parents reads whole structures: only another list, or a structure turned magnetic or crystal, asks again.
    bool same = marked_structures_ == structure_models_ && structure_marks_.size() == structures.size();
    for (std::size_t i = 0; same && i < structures.size(); ++i) {
        same = structure_marks_[i].magnetic == edi::structure_magnetic(*structures[i]);
    }
    if (!same) {
        std::vector<edi::StructureMark> marks = edi::structure_marks(*project_);
        // A parent found stays the parent while both exist, so fitting its cell does not change the child's colour.
        for (qsizetype i = 0; i < marked_structures_.size(); ++i) {
            const std::optional<std::size_t> held = structure_marks_[static_cast<std::size_t>(i)].parent;
            const qsizetype child = structure_models_.indexOf(marked_structures_[i]);
            if (!held || child < 0 || !marks[static_cast<std::size_t>(child)].magnetic) continue;
            const qsizetype parent = structure_models_.indexOf(marked_structures_[static_cast<qsizetype>(*held)]);
            if (parent >= 0 && !marks[static_cast<std::size_t>(parent)].magnetic) {
                marks[static_cast<std::size_t>(child)].parent = static_cast<std::size_t>(parent);
            }
        }
        marked_structures_ = structure_models_;
        if (marks != structure_marks_) {
            structure_marks_ = std::move(marks);
            emit structureMarksChanged();
        }
    }
    for (ExperimentViewModel* experiment : experiment_models_) experiment->setStructureMarks(structure_marks_);
}

void ProjectViewModel::syncColourPositions() {
    // Each block keeps its position while it exists; new ones, experiments first, take the next free ones (ADR-0038).
    std::vector<edi::FigureItem> items;
    QList<const QObject*> blocks;
    const auto add = [&](const QObject* block, edi::FigureKind kind) {
        const auto held = colour_positions_.constFind(block);
        items.push_back({kind, held == colour_positions_.cend() ? std::nullopt : std::optional<std::size_t>(*held)});
        blocks.append(block);
    };
    for (const ExperimentViewModel* experiment : experiment_models_) {
        add(experiment, edi::FigureKind::Experiment);
    }
    for (const StructureViewModel* structure : structure_models_) {
        add(structure, edi::FigureKind::Structure);
    }
    const std::vector<std::size_t> positions =
        edi::colour_positions(edi::colour_scheme_or_default(colour_scheme_.toStdString()), items);
    colour_positions_.clear();
    QList<int> experiments, structures;
    for (qsizetype i = 0; i < blocks.size(); ++i) {
        colour_positions_.insert(blocks[i], positions[static_cast<std::size_t>(i)]);
        const auto position = static_cast<int>(positions[static_cast<std::size_t>(i)]);
        (i < experiment_models_.size() ? experiments : structures).append(position);
    }
    if (experiments != experiment_colour_positions_ || structures != structure_colour_positions_) {
        const int count = colourPositionCount();
        const bool experiments_changed = experiments != experiment_colour_positions_;
        const bool structures_changed = structures != structure_colour_positions_;
        experiment_colour_positions_ = experiments;
        structure_colour_positions_ = structures;
        if (experiments_changed) {
            emit experimentColourPositionsChanged();
        }
        if (structures_changed) {
            emit structureColourPositionsChanged();
        }
        if (colourPositionCount() != count) {
            emit colourPositionCountChanged();
        }
        emit colourPositionsChanged();
        syncPatternColours();
    }
}

void ProjectViewModel::syncPatternColours() {
    // One colour per experiment on every page (edi::figure_colour at its position): a scan's template shows one
    // dataset at a time, in that dataset's colour, the datasets taking in order the positions the structures leave
    // free, as the Stacked view does.
    const std::vector<std::size_t> positions = colourPositions();
    for (int i = 0; i < experiment_models_.size(); ++i) {
        if (scan_ && i == 0) {
            const std::size_t files = scan_session_->datasets().files.size();
            std::vector<std::size_t> structures;
            for (const int position : structure_colour_positions_) {
                structures.push_back(static_cast<std::size_t>(position));
            }
            std::vector<std::size_t> datasets =
                edi::free_positions(edi::colour_scheme_or_default(colour_scheme_.toStdString()),
                                    edi::FigureKind::Experiment, files, structures);
            datasets.insert(datasets.end(), structures.begin(), structures.end());
            experiment_models_[i]->setColourPlace(static_cast<std::size_t>(std::max(current_dataset_, 0)), files,
                                                  std::move(datasets));
        } else {
            experiment_models_[i]->setColourPlace(std::nullopt, 0, positions);
        }
    }
}

void ProjectViewModel::syncDataset(int index) {
    if (!scan_ || index < 0 || index >= static_cast<int>(scan_session_->datasets().files.size())) {
        return;
    }
    experiment_list_->datasetChanged(index);
    if (dataset_list_->count() > index) dataset_list_->datasetChanged(index);
    // The experiment's fitted count follows its rows, kept one result at a time; its one row is listed again at most
    // once per turn of the event loop, as results come in batches. The datasets' own rows are not listed again.
    const std::size_t files = scan_session_->datasets().files.size();
    bool recount = scan_fitted_.size() != files;
    if (!recount) {
        const char now = dataset_fitted(datasetRow(index).outcome) ? 1 : 0;
        char& held = scan_fitted_[static_cast<std::size_t>(index)];
        if (now != held) {
            scan_fitted_total_ += now ? 1 : -1;
            held = now;
        } else {
            recount = false;
        }
    }
    if (!group_fit_refresh_pending_) {
        group_fit_refresh_pending_ = true;
        QMetaObject::invokeMethod(this, [this, recount] {
            group_fit_refresh_pending_ = false;
            if (retired_ || !scan_ || scan_session_ == nullptr || group_list_->count() == 0) return;
            if (recount || scan_fitted_.size() != scan_session_->datasets().files.size()) recountScanFitted();
            if (group_list_->text(0, QStringLiteral("fittedCount")).toInt() != scan_fitted_total_)
                group_list_->setGroups({scanGroup()});
        }, Qt::QueuedConnection);
    }
    if (series()) {
        if (scan_results_batch_ > 0) {
            series_owed_ = true;
            return;
        }
        ++series_revision_;
        emit seriesChanged();
        emit bankLabelsChanged();
        emit seriesNameChanged();
        emit seriesVariableChanged();
        emit seriesPointCountChanged();
        return;
    }
    if (index == current_dataset_) {
        if (ExperimentViewModel* experiment = experiment_models_.value(0)) {
            experiment->setFitOutcome(datasetRow(index).outcome);
        }
    }
}

edi::Edit::ScanValues ProjectViewModel::pointValues(int index) const {
    const std::vector<std::string> row = scan_session_->rowNow(*project_, index);  // first: it may read the index again
    return edi::scan_point_values(scanTemplateOrModel(), scan_session_->datasets(), scan_session_->index(), index, row,
                                  scan_session_->pointCheck(*project_, index));
}

edi::Edit::ScanIntensities ProjectViewModel::pointIntensities(const edi::Project& from,
                                                             const std::vector<std::string>& row) {
    // crysta names a point's intensity rows by its results.csv point cell.
    return edi::scan_point_intensities(from, row.empty() ? std::string() : row.front(), !row.empty());
}

std::pair<std::string, std::uint64_t> ProjectViewModel::seriesServing() const {
    return {project_->linked_series_file, project_->linked_series_serving};
}

void ProjectViewModel::watchScanDemand(const std::shared_ptr<edi::ScanDemand>& demand) {
    if (demand && scan_downloader_->demand() == demand) return;  // already watched from its list
    std::vector<std::vector<std::string>> datasets;
    if (demand) {
        try {
            const edi::ScanDatasets listed = edi::demand_datasets(*project_, *demand);
            if (listed.joint()) {
                datasets = listed.point_files;
            } else {
                datasets.reserve(listed.files.size());
                for (const std::string& file : listed.files) datasets.push_back({file});
            }
        } catch (const std::exception& refusal) {
            setLastError(QString::fromUtf8(refusal.what()));
        }
    }
    view_waits_download_ = -1;
    // setScan takes no scan for an empty list itself.
    scan_downloader_->setScan(demand, std::move(datasets));
    scan_downloader_->setShown(std::max(0, current_dataset_));
}

void ProjectViewModel::scanFilesArrived() {
    // A template file that could not be had when the scan opened is taken once it is here.
    edi::Project& target = scan_template_ ? *scan_template_ : *project_;
    if (const std::string file = edi::linked_template_file(target);
        !file.empty() && target.linked_scan_demand && target.linked_scan_demand != template_refused_ &&
        target.linked_scan_demand->local(file)) {
        const QPointer<ProjectViewModel> self(this);
        bool taken = true;
        try {
            edi::read_linked_template(target);
        } catch (const std::exception& refusal) {
            // Reported once; a file that came in the same batch is still shown below.
            template_refused_ = target.linked_scan_demand;
            taken = false;
            emit message(QString::fromUtf8(refusal.what()));
        }
        if (self && !retired_ && taken) publishPreparedScan();
        if (!self || retired_) return;
    }
    // The shown dataset's view refused for want of its files: shown again once they are here, or told why not.
    if (view_waits_download_ >= 0 && view_waits_download_ == current_dataset_ && scan_session_ != nullptr) {
        view_waits_download_ = -1;
        viewDatasetNow(current_dataset_, true);
    }
}

void ProjectViewModel::readDataset(DatasetView& view, const edi::ScanDatasets& datasets, int index,
                                   const std::vector<edi::BeamModeEnum>& modes, const edi::InstrumentPreset& known,
                                   const std::pair<std::string, std::uint64_t>& serving,
                                   const std::pair<std::string, std::string>& recorded) {
    const auto at = static_cast<std::size_t>(index);
    // A series an archive recorded is read only while its file is still the recorded one (ADR-0069).
    if (!recorded.first.empty()) (void)edi::checked_linked_file(recorded.first, recorded.second);
    // A series read in blocks is read through this project's own registration.
    const edi::nexus::ServingScope pin(serving.first, serving.second);
    if (!datasets.joint()) {
        view.data = edi::read_scan_dataset(datasets.directory, datasets.files.at(at), modes.at(0), known,
                                           datasets.series_digest);
        return;
    }
    const std::vector<std::string>& files = datasets.point_files.at(at);
    if (files.size() != modes.size()) {
        throw std::invalid_argument("the series point " + datasets.files.at(at) + " has " +
                                    std::to_string(files.size()) + " files for " + std::to_string(modes.size()) +
                                    " experiments");
    }
    for (std::size_t experiment = 0; experiment < files.size(); ++experiment) {
        view.series.push_back(edi::read_scan_dataset(datasets.directory, files[experiment], modes[experiment]));
    }
}

// The template's own wavelength and d-to-TOF conversion, which read an HDF5 series' axis as the fit reads it.
edi::InstrumentPreset ProjectViewModel::templateCalibration() const {
    return project_->experiments.empty() ? edi::InstrumentPreset{} : edi::experiment_calibration(project_->experiment());
}

std::vector<edi::BeamModeEnum> ProjectViewModel::beamModes() const {
    std::vector<edi::BeamModeEnum> modes;
    for (const auto& experiment : project_->experiments) {
        modes.push_back(experiment->effective_beam_mode());
    }
    return modes;
}

bool ProjectViewModel::viewDataset(int index, bool refresh) {
    // A view of another dataset replaces what a followed file waits to have drawn: its receipt is released
    // uncounted. The same dataset shown again (its row changed, the run settled) leaves it waiting.
    if (!follow_issuing_ && index != follow_index_) {
        followRendered(false);
    }
    // A scan writes nothing to the model, so its datasets can be shown while it runs; a single or joint fit's
    // model is not touched.
    if (retired_ || !scan_ || !scan_session_ || index < 0 || index >= static_cast<int>(scan_session_->datasets().files.size()) ||
        (index == current_dataset_ && !refresh && projected_dataset_ == index) || experiment_models_.isEmpty() ||
        (fit_ != nullptr && fit_->running() && !fit_->scanning())) {
        return false;
    }
    if (!scan_template_) {
        copyModelToTemplate();
    }
    // The dataset already shown, with nothing pending: only its results row changed (a new row, Reset, Undo, a
    // run's end), so it is shown again at once from its row, with no file to read.
    // A running parametric fit's iterate is drawn by a read, which calculates the pattern at its values (ADR-0116).
    const bool live = live_iterate_.has_value() && fit_ != nullptr && fit_->running();
    const bool finishing = fit_ != nullptr && fit_->scan_ending_.has_value();
    if (finishing) {
        fit_->scan_ending_->projection_dataset = index;
        fit_->scan_ending_->preview_generation = 0;
    }
    if (!live && !finishing && index == current_dataset_ && view_applied_ == view_request_ &&
        projected_dataset_ == index) {
        if (editing_) {
            // A declaration can refresh this view during publication. Apply its values once the editor is free.
            const auto request = view_request_;
            QMetaObject::invokeMethod(this, [this, index, request] {
                if (!retired_ && !editing_ && view_request_ == request && current_dataset_ == index)
                    viewDataset(index, true);
            }, Qt::QueuedConnection);
            return false;
        }
        viewDatasetNow(index, false);
        return true;
    }
    // One read at a time, and only the newest selection waits behind it: holding the selector or a fast Follow
    // leaves no queue of reads nobody will see.
    ++view_request_;
    view_wanted_ = index;
#if EDI_UI_INSTRUMENTATION
    tracePatternCaptureRequest(index);
#endif
    publishCalculating();
    // The selection moves at once; the model follows when the read arrives. Until then an edit and a single or joint
    // fit are refused (pendingRefusal), so none acts on the dataset shown before. Reset fits, Undo of a scan's
    // results, a scan's start and a save act on the results and the template, not on the shown model: they go
    // ahead, and the dataset is read again after them (an older read in flight is dropped), so no projection
    // captured before them is applied over what they changed.
    if (index != current_dataset_) {
        current_dataset_ = index;
        syncDataset(index);
        emit currentExperimentIndexChanged();
    }
    if (!view_reading_) {
        startViewRead();
    }
    return true;
}

#if EDI_UI_INSTRUMENTATION
void ProjectViewModel::tracePatternCaptureRequest(int index) {
    if (!ui_trace_series_work()) return;
    for (auto* experiment : experiment_models_) experiment->clearTracePatternWork();
    QJsonObject next;
    if (fit_ && fit_->scanning() && !fit_->scan_ending_ && !(follow_frame_ && follow_frame_->first == index)) {
        const auto* experiment = currentExperiment();
        const QString view = experiment ? experiment->traceShownPatternView() : QString();
        if (!view.isEmpty()) {
            next = {{"view", view}, {"builder", "pattern-capture"}, {"generation", static_cast<qint64>(view_request_)}};
        }
    }

    QJsonObject old = std::exchange(trace_pattern_capture_, next);
    if (next.isEmpty() || old.value("view") != next.value("view")) {
        if (!old.isEmpty()) EDI_UI_TRACE("request-withdrawn", old);
        if (!next.isEmpty()) EDI_UI_TRACE("request", next);
        return;
    }
    QJsonObject superseded = old;
    superseded.insert("replacement", next.value("generation"));
    ui_trace_group({{"request", next}, {"supersede", superseded}});
    if (old.value("generation").toInteger() != static_cast<qint64>(trace_pattern_capture_started_)) {
        EDI_UI_TRACE("cancel", old);
    }
}

QJsonObject ProjectViewModel::tracePatternCaptureStart(std::uint64_t request, bool captures_pattern) {
    if (trace_pattern_capture_.value("generation").toInteger() != static_cast<qint64>(request)) return {};
    if (!captures_pattern) {
        EDI_UI_TRACE("request-withdrawn", trace_pattern_capture_);
        trace_pattern_capture_ = {};
        return {};
    }
    trace_pattern_capture_started_ = request;
    return trace_pattern_capture_;
}
#endif

QString ProjectViewModel::pendingRefusal() const { return editReadinessRefusal(false); }

QString ProjectViewModel::operationRefusal() const {
    return operation_holds_ != 0 ? tr("The project is being saved: try again once the save is done") : QString();
}

QString ProjectViewModel::criticalEditRefusal(bool restoring, bool trial, bool ownSave, bool saving) const {
    if (retired_) return tr("This project owner has been replaced or closed");
    if (!results_missing_.isEmpty()) return results_missing_;
    if (!record_unsettled_.isEmpty()) return record_unsettled_;
    if (!ownSave && !saving)  // the project can still be saved to a folder that can be written
        if (const QString waiting = unappliedRefusal(); !waiting.isEmpty()) return waiting;
    if (!ownSave)
        if (const QString held = operationRefusal(); !held.isEmpty()) return held;
    // While an assistant trial is open only the trial itself edits: its own edits, its visible controls, its fit
    // and the rollback. Manual edits, Undo and Clear wait until it ends (edi ADR-0055).
    if (edit_notification_ || (fit_ && fit_->presenting_))
        return tr("The current project change is still being published");
    if (!trial && !(restoring && ((fit_ && fit_->restoring()) || reversing_)) && assistant_edit_ == 0 &&
        !widget_input_executing_)
        if (const QString lock = trialLockRefusal(); !lock.isEmpty()) return lock;
    if (editing_) return tr("The current project edit is still being published");
    if (refused_edit_ && !reversing_ && !restoring && !applying_view_ && !saving)  // a save waits for it
        return tr("The last change is being undone, as the pattern cannot be calculated with it: try again");
    if (fit_undo_invoking_ && (!fit_undo_input_ || fit_undo_input_->started))
        return tr("The current ordinary fit Undo is still being completed");
    if ((widget_input_ || widget_relation_input_ || widget_background_input_ || widget_file_input_ || widget_creation_input_) && !widget_input_executing_)
        return tr("The current visible native input is still being completed");
    if (edit_publication_failed_ && !restoring)
        return tr("An edit was applied but its presentation failed: Undo or reopen the project before further changes");
    return {};
}

bool ProjectViewModel::editRefusalPersistent() const {
    return retired_ || edit_publication_failed_ ||
        (view_applied_ == view_request_ && scan_ && current_dataset_ >= 0 && projected_dataset_ != current_dataset_);
}

QString ProjectViewModel::editReadinessRefusal(bool restoring, bool trial) const {
    if (const QString critical = criticalEditRefusal(restoring, trial); !critical.isEmpty()) return critical;
    // The model must hold the chosen dataset: not while its read is in flight, nor after a read that failed (the
    // model still holds the one before, whatever the selection says).
    if (view_applied_ != view_request_) {
        return tr("The chosen dataset is still being read");
    }
    if (scan_ && current_dataset_ >= 0 && projected_dataset_ != current_dataset_) {
        return tr("The chosen dataset could not be shown: choose it again, or another");
    }
    return {};
}

void ProjectViewModel::viewDatasetNow(int index, bool reread) {
    if (!follow_issuing_ && index != follow_index_) {
        followRendered(false);
    }
    // Read here, on the GUI thread, one dataset: the one a project opens on (`reread`), or the one already shown
    // when only its results row changed (its data are in the model, so no file is read). Nothing is left pending.
    const std::uint64_t request = ++view_request_;
    view_wanted_ = index;
    DatasetView view;
    try {
        view.values = pointValues(index);
        view.intensities = pointIntensities(scanTemplateOrModel(), scan_session_->rowNow(*project_, index));
        const auto& held = project_->experiment().data;
        if (reread || !held || scan_session_->datasets().joint()) {
            readDataset(view, scan_session_->datasets(), index, beamModes(), templateCalibration(), seriesServing(),
                        edi::recorded_series_link(*project_));
        } else {
            view.data = *held;
        }
    } catch (const ScanSession::PassNotTold&) {
        view_waits_pass_ = true;
        return;
    } catch (const edi::ScanFileNotLocal& waiting) {
        // Asked of the downloader first; shown when it has come (scanFilesArrived).
        view_waits_download_ = index;
        refuseDatasetView(request, index, QString::fromUtf8(waiting.what()), true);
        return;
    } catch (const std::exception& refusal) {
        refuseDatasetView(request, index, QString::fromUtf8(refusal.what()));
        return;
    }
    if (index != current_dataset_) {
        current_dataset_ = index;
        emit currentExperimentIndexChanged();
    }
    applyDatasetView(request, index, std::move(view));
}

const ProjectViewModel::StepExtra* ProjectViewModel::heldFitOf(
    const std::string& file, const std::vector<const edi::History::Step*>& steps) const {
    if (!scan_template_ || edi::single_fit_dataset(*scan_template_) != file) return nullptr;
    const auto fit = std::find_if(steps.rbegin(), steps.rend(), [](const edi::History::Step* step) {
        const StepExtra* extra = extraOf(step);
        return extra != nullptr && (extra->fit || extra->staged);
    });
    if (fit == steps.rend() || extraOf(*fit)->fitted_dataset != file) return nullptr;
    // A save rounds the values and the steps keep the fit's: made again on a copy, they change nothing only without one.
    try {
        edi::Project held(*scan_template_);
        edi::Project made(held);
        for (auto step = fit.base() - 1; step != steps.end(); ++step)
            edi::restore_slots(made, (*step)->changes, edi::Side::After, (*step)->folder);
        const bool same = edi::changed_slots(edi::capture(held, edi::Footprint::parameters()),
                                             edi::capture(made, edi::Footprint::parameters()))
                              .empty();
        return same ? extraOf(*fit) : nullptr;
    } catch (const std::exception&) {
        return nullptr;
    }
}

std::vector<const edi::History::Step*> ProjectViewModel::stepsBut(edi::History::Id going) const {
    std::vector<const edi::History::Step*> steps;
    for (const edi::History::Step& step : history_.undo_steps())
        if (step.id != going) steps.push_back(&step);
    return steps;
}

void ProjectViewModel::viewAfterStep(const std::vector<const edi::History::Step*>& steps) {
    const auto& files = scan_session_->datasets().files;
    const auto at = static_cast<std::size_t>(current_dataset_);
    if (const StepExtra* fit = at < files.size() ? heldFitOf(files[at], steps) : nullptr) {
        view_fitted_ = files[at];
        view_last_start_ = fit->last_start;
    }
    const auto shown = qScopeGuard([self = QPointer(this)] {
        if (self) self->view_fitted_.clear();
    });
    viewDatasetNow(current_dataset_, true);
}

void ProjectViewModel::startViewRead() {
    const std::uint64_t request = view_request_;
    const int index = view_wanted_;
    view_waits_pass_ = false;
    // The dataset's row is one line at its offset, checked again as it is read; its file, and a series point's
    // experiment rows, are read off the GUI thread (edi ADR-0089 point 7).
    edi::Edit::ScanValues values;
    bool live_values = false;  // the values are a running fit's latest iterate, not the published rows
    std::optional<edi::ParametricIterate::IteratePoint> live_point;  // that iterate's point: its own patterns
    const bool overlaid = scan_session_->datasets().joint();
    edi::SeriesPointCheck own_check;
    std::vector<std::string> own_row;
    try {
        own_row = scan_session_->rowNow(*project_, index);
        if (overlaid) {
            own_check = scan_session_->pointCheck(*project_, index);
        }
        values = edi::scan_dataset_values(scanTemplateOrModel(), scan_session_->index(), own_row);
        edi::overlay_point_starts(values, *project_, scan_session_->datasets().files, index);
        // A running parametric fit: the point's latest iterate values over its row's (ADR-0116), without s.u.
        if (live_iterate_ && (fit_ == nullptr || !fit_->running())) {
            live_iterate_.reset();
        }
        const auto& files = scan_session_->datasets().files;
        if (live_iterate_ && index >= 0 && index < static_cast<int>(files.size())) {
            for (const edi::ParametricIterate::IteratePoint& point : live_iterate_->points) {
                if (point.name != files[static_cast<std::size_t>(index)]) continue;
                live_values = true;
                live_point = point;
                values.not_physical = point.negative_roughness;
                // Only the values the view already holds: a name it does not know would make the view refuse,
                // leaving the pattern without its calculated curve.
                edi::overlay_live_values(values, point.values);
            }
        }
    } catch (const ScanSession::PassNotTold&) {
        view_waits_pass_ = true;
        return;
    } catch (const std::exception& refusal) {
        refuseDatasetView(request, index, QString::fromUtf8(refusal.what()));
        return;
    }
    // While a scan runs the worker is its own: a dataset shown gets its pattern calculated beside it, on a copy of
    // the template with the same values and data as the shown model, unless the scan's fit sent the followed file's
    // pattern with it (edi ADR-0029).
    // The template is shared with the worker, which makes its own copy: a run's template does not change, so one
    // snapshot serves every point (no copy of the whole project on the GUI thread per point).
    std::shared_ptr<const edi::Project> shown_from;
    if (fit_ != nullptr && fit_->scanning() && !fit_->scan_ending_ && !(follow_frame_ && follow_frame_->first == index)) {
        shown_from = templateSnapshot();
    }
#if EDI_UI_INSTRUMENTATION
    QJsonObject capture_work = tracePatternCaptureStart(request, shown_from != nullptr);
#endif
    const std::vector<edi::BeamModeEnum> modes = beamModes();
    const edi::InstrumentPreset known = templateCalibration();
    const std::pair<std::string, std::uint64_t> serving = seriesServing();
    const std::pair<std::string, std::string> recorded = edi::recorded_series_link(*project_);
    // The checked view the serving path names, kept until the queued read below has finished or been dropped.
    const std::shared_ptr<const void> serving_hold = project_->linked_series_file_hold;
    // A chart on d draws the shown dataset's d-spacing capture too.
    // On d for every experiment if any shows it, so a later experiment on d has its frame too.
    const bool d_spacing = std::any_of(experiment_models_.cbegin(), experiment_models_.cend(),
                                       [](const ExperimentViewModel* model) { return model->dSpacingWanted(); });
#ifndef __EMSCRIPTEN__
    // A file a followed scan has just fitted, its pattern sent with it, is read here, about a millisecond: the file is
    // applied in this event, with the current dataset it moves, so one frame draws both (edi ADR-0029). The browser
    // reads its files off the page's thread (edi ADR-0030).
    if (!editing_ && follow_frame_ && follow_frame_->first == index && !shown_from) {
        const edi::ScanDatasets& datasets = scan_session_->datasets();
        DatasetView view;
        view.values = std::move(values);
        try {
            // A running fit's iterate already holds the point's values: the published rows would put older ones back.
            if (!live_values) {
                // A dataset without values of its own (unfitted, refused) reads no bank rows either.
                if (!own_row.empty()) edi::overlay_series_point(view.values, *project_, datasets, index, own_check);
                edi::overlay_point_starts(view.values, *project_, datasets.files, index);
            }
            view.intensities = pointIntensities(scanTemplateOrModel(), own_row);
            readDataset(view, datasets, index, modes, known, serving, recorded);
        } catch (const std::exception& refusal) {
            view.error = QString::fromUtf8(refusal.what());
        }
        applyDatasetView(request, index, std::move(view));
        return;
    }
#endif
    view_reading_ = true;
    const QPointer<ProjectViewModel> self(this);
    // What a series point's values read beside its row: the project's paths, experiments and parameters, which the
    // template shares with the shown model (a view changes only values and data).
    // A Le Bail or Pawley scan reads the point's intensities over the template's rows too.
    const bool extracting = std::any_of(project_->structures.begin(), project_->structures.end(), [](const auto& structure) {
        try {
            return edi::extracts_intensities(*structure);
        } catch (const std::exception&) {
            return false;
        }
    });
    std::shared_ptr<const edi::Project> source =
        overlaid || extracting ? (scan_template_ ? templateSnapshot() : std::make_shared<const edi::Project>(*project_))
                               : nullptr;
    // The listing shared, not copied: 43 802 file names were copied on the GUI thread at every view read.
    run_in_background([self, request, index, own_check, live_values, live_point = std::move(live_point), shared = scan_session_->sharedDatasets(), modes = modes, known = known, serving = serving, recorded = recorded, serving_hold, d_spacing,
                       values = std::move(values), own_row = std::move(own_row), overlaid,
                       shown_from = std::move(shown_from), source = std::move(source)
#if EDI_UI_INSTRUMENTATION
                       , capture_work = std::move(capture_work)
#endif
    ]() mutable {
        const edi::ScanDatasets& datasets = *shared;
        DatasetView view;
        view.values = std::move(values);
        std::optional<edi::Project> shown;
        if (shown_from) shown = *shown_from;
        // A file not here yet is asked of the downloader, never waited for: a slow one would hold up every later view.
        edi::set_scan_reads_wait(false);
        const auto rewait = qScopeGuard([] { edi::set_scan_reads_wait(true); });
        try {
            if (source) {
                // A running fit's iterate already holds the point's values: the published rows would put older ones back.
                if (overlaid && !live_values) {
                    if (!own_row.empty()) edi::overlay_series_point(view.values, *source, datasets, index, own_check);
                    edi::overlay_point_starts(view.values, *source, datasets.files, index);
                }
                view.intensities = pointIntensities(*source, own_row);
            }
            readDataset(view, datasets, index, modes, known, serving, recorded);
            if (shown) {
#if EDI_UI_INSTRUMENTATION
                view.trace_capture_work = capture_work;
                if (!capture_work.isEmpty()) {
                    QJsonObject building = capture_work;
                    building.insert("scales", true);
                    EDI_UI_TRACE("build", building);
                }
                const auto built = qScopeGuard([&capture_work] {
                    if (!capture_work.isEmpty()) EDI_UI_TRACE("built", capture_work);
                });
#endif
                if (view.data) {
                    edi::Edit::scan_view(*shown, shown->experiment(), view.values, *view.data, view.intensities)();
                } else {
                    edi::Edit::series_view(*shown, view.values, view.series, view.intensities)();
                }
                edi::apply_relations(*shown);
                shown->calculate();
                // Every experiment of the point, each on its own axes: a selected later experiment of a series draws
                // its own pattern, never the first one's.
                edi::FitFrame frame;
                for (std::size_t e = 0; e < shown->experiments.size(); ++e) {
                    frame.push_back(edi::capture_pattern(*shown, e));
                    if (d_spacing) view.d_frames.push_back(edi::capture_pattern(*shown, e, edi::PatternAxis::DSpacing));
                }
                // A running fit's iterate holds the point's own calculated pattern on its fitted points: that is what
                // is drawn there, the experiment's slice of it by its place in the iterate, so the curve is the
                // accepted iteration's and never a later calculation's.
                if (live_point) {
                    for (std::size_t e = 0; e < frame.size(); ++e) {
                        const std::string& name = shown->experiments[e]->name;
                        const auto at = std::find(live_point->experiments.begin(), live_point->experiments.end(), name);
                        const std::size_t slot = at != live_point->experiments.end()
                                                     ? static_cast<std::size_t>(at - live_point->experiments.begin())
                                                     : (live_point->experiments.empty() && e == 0 ? 0 : std::numeric_limits<std::size_t>::max());
                        if (slot == std::numeric_limits<std::size_t>::max() || !frame[e].x || !frame[e].calc) continue;
                        // Points the iterate leaves out keep the calculation's value: the joined curve is physical
                        // only when both are.
                        const bool negative = live_point->negative_roughness || frame[e].calc.negative_roughness();
                        const std::size_t first = slot < live_point->offsets.size() ? live_point->offsets[slot] : 0;
                        const std::size_t end = slot + 1 < live_point->offsets.size() ? live_point->offsets[slot + 1]
                                                                                       : live_point->grid.size();
                        if (first > end || end > live_point->grid.size() || end > live_point->calculated.size()) continue;
                        const std::vector<double>& x = *frame[e].x;
                        std::vector<double> calc = *frame[e].calc;
                        std::vector<double> resid = frame[e].resid ? *frame[e].resid : std::vector<double>();
                        std::size_t i = 0;
                        for (std::size_t j = first; j < end; ++j) {
                            while (i < x.size() && x[i] < live_point->grid[j]) ++i;
                            if (i < x.size() && x[i] == live_point->grid[j] && i < calc.size()) {
                                if (!resid.empty() && frame[e].meas && i < resid.size()) {
                                    resid[i] = (*frame[e].meas)[i] - live_point->calculated[j];
                                }
                                calc[i] = live_point->calculated[j];
                            }
                        }
                        // The d projection of the same points takes the same accepted values, each where the
                        // projection puts it: reversed when the experiment's d falls as its native axis rises.
                        if (e < view.d_frames.size() && view.d_frames[e].calc) {
                            const bool reversed = edi::d_projection_reversed(*shown, e);
                            const bool same = !reversed;
                            if (view.d_frames[e].calc->size() == calc.size()) {
                                std::vector<double> d_calc(calc.size());
                                for (std::size_t k = 0; k < calc.size(); ++k) d_calc[same ? k : calc.size() - 1 - k] = calc[k];
                                view.d_frames[e].calc = {std::make_shared<const std::vector<double>>(std::move(d_calc)),
                                                          negative};
                                if (!resid.empty() && view.d_frames[e].resid && view.d_frames[e].resid->size() == resid.size()) {
                                    std::vector<double> d_resid(resid.size());
                                    for (std::size_t k = 0; k < resid.size(); ++k) d_resid[same ? k : resid.size() - 1 - k] = resid[k];
                                    view.d_frames[e].resid = std::make_shared<const std::vector<double>>(std::move(d_resid));
                                }
                            }
                        }
                        frame[e].calc = {std::make_shared<const std::vector<double>>(std::move(calc)), negative};
                        if (!resid.empty()) frame[e].resid = std::make_shared<const std::vector<double>>(std::move(resid));
                    }
                }
                view.frame = std::move(frame);
            }
        } catch (const edi::ScanFileNotLocal& waiting) {
            view.error = QString::fromUtf8(waiting.what());
            view.waits_download = true;
        } catch (const std::exception& refusal) {
            view.error = QString::fromUtf8(refusal.what());
        }
        QMetaObject::invokeMethod(
            QCoreApplication::instance(),
            [self, request, index, view = std::move(view), asked_row = std::move(own_row)
#if EDI_UI_INSTRUMENTATION
             , capture_work = std::move(capture_work)
#endif
            ]() mutable {
#if EDI_UI_INSTRUMENTATION
                if (!view.trace_capture_work.isEmpty()) EDI_UI_TRACE("result-arrival", view.trace_capture_work);
                if (self && self->trace_pattern_capture_started_ == request) {
                    self->trace_pattern_capture_started_ = 0;
                    if (self->trace_pattern_capture_ == capture_work) self->trace_pattern_capture_ = {};
                }
                if (!capture_work.isEmpty() && view.trace_capture_work.isEmpty()) {
                    EDI_UI_TRACE("request-refused", capture_work);
                }
#endif
                if (self.isNull()) {
#if EDI_UI_INSTRUMENTATION
                    if (!view.trace_capture_work.isEmpty()) EDI_UI_TRACE("discard", view.trace_capture_work);
#endif
                    return;
                }
                self->view_reading_ = false;
                if (self->view_applied_ == request) {
#if EDI_UI_INSTRUMENTATION
                    if (!view.trace_capture_work.isEmpty()) EDI_UI_TRACE("discard", view.trace_capture_work);
#endif
                    return;  // applied already
                }
                if (request != self->view_request_) {
#if EDI_UI_INSTRUMENTATION
                    if (!view.trace_capture_work.isEmpty()) EDI_UI_TRACE("discard", view.trace_capture_work);
#endif
                    // A newer selection came while this one was read: it is read now, this one dropped.
                    if (self->scan_ && self->view_applied_ != self->view_request_) {
                        self->startViewRead();
                    }
                    return;
                }
                // The run replaced the results while they were read: the dataset is read again from the new ones.
                if (!view.error.isEmpty() && !view.waits_download && self->scanRowMoved(index, asked_row)) {
                    self->startViewRead();
                    return;
                }
                // Asked of the downloader; shown when it has come (scanFilesArrived).
                if (view.waits_download) self->view_waits_download_ = index;
                self->applyDatasetView(request, index, std::move(view));
            },
            Qt::QueuedConnection);
    });
}

bool ProjectViewModel::scanRowMoved(int index, const std::vector<std::string>& asked) {
    if (!scan_ || scan_session_ == nullptr) return false;
    try {
        return scan_session_->rowNow(*project_, index) != asked;
    } catch (const ScanSession::PassNotTold&) {
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

void ProjectViewModel::readWaitingView() {
    if (!retired_ && scan_ && std::exchange(view_waits_pass_, false) && view_applied_ != view_request_) startViewRead();
}

void ProjectViewModel::refuseDatasetView(std::uint64_t request, int index, const QString& refusal, bool awaited) {
    const PublicationScope publication(*this);
    if (retired_ || request != view_request_) return;
#if EDI_UI_INSTRUMENTATION
    if (trace_pattern_capture_.value("generation").toInteger() == static_cast<qint64>(request)) {
        EDI_UI_TRACE("request-refused", trace_pattern_capture_);
        trace_pattern_capture_ = {};
    }
#endif
    view_applied_ = request;
    setLastError(refusal);
    syncFitMarks(FitMarks::Changed);  // the point before it stays on view
    if (retired_) return;
    publishCalculating();
    // A file still downloading is shown when it comes: nothing to tell the user.
    if (!retired_ && (fit_ == nullptr || !fit_->finishScanProjection(request, index, false, refusal)) && !awaited) {
        announceRefused(refusal);
    }
}

// The reflections the project's files hold are those of the template's dataset, and are shown with no other.
void ProjectViewModel::showCarriedReflections(int index) {
    if (!scan_template_) return;
    const bool own = index == templateIndex();
    for (std::size_t at = 0; at < std::min(project_->experiments.size(), scan_template_->experiments.size()); ++at) {
        auto& shown = project_->experiments[at]->carried_reflections;
        if (own) shown = scan_template_->experiments[at]->carried_reflections;
        else shown.reset();
    }
}

void ProjectViewModel::applyDatasetView(std::uint64_t request, int index, DatasetView view) {
#if EDI_UI_INSTRUMENTATION
    bool capture_delivered = false;
    const auto observe_capture = qScopeGuard([&view, &capture_delivered] {
        if (!view.trace_capture_work.isEmpty() && !capture_delivered) EDI_UI_TRACE("discard", view.trace_capture_work);
    });
#endif
    if (request != view_request_) {
        return;
    }
    // A save holds the project: the dataset stays chosen and is read again once the save lets go (edi ADR-0069).
    if (operation_holds_ != 0) return;
    const PublicationScope publication(*this);
    bool applied = false;
    bool awaiting_preview = false;
    const auto finish_scan = qScopeGuard([this, request, index, &applied, &awaiting_preview] {
        if (fit_ != nullptr && !awaiting_preview) fit_->finishScanProjection(request, index, applied);
    });
    view_applied_ = request;
    // The fit's pattern of a followed file goes with that file's view, and only while the scan runs or its patterns
    // are drawn after it.
    if (follow_frame_ && follow_frame_->first == index && fit_ != nullptr && (fit_->scanning() || fit_->catchingUp()) &&
        !view.frame) {
        view.frame = std::move(follow_frame_->second);
    }
    follow_frame_.reset();
    // A followed file is counted and the next one asked for once the chart is drawn with it, or released undrawn
    // when this read ends without it; any other view lets a followed scan move to its newest finished file.
    const bool followed = index == follow_index_ && !follow_file_.empty();
    if (followed && fit_ != nullptr && fit_->running() && fit_->scanning() && !fit_->scan_ending_ && !patternShown()) {
        // No pattern chart is shown: the file is not applied, and the next one is asked for when a chart is.
        followRendered(false);
        return;
    }
    const auto shown = qScopeGuard([this, followed, &applied] {
        if (followed) {
            if (applied) {
                awaitRender();
            } else {
                followRendered(false);
            }
        } else if (fit_ != nullptr) {
            fit_->followShown();
        }
    });
    if (!scan_ || (fit_ != nullptr && fit_->running() && !fit_->scanning())) {
        publishCalculating();
        return;
    }
    if (!view.data && view.series.empty()) {
        refuseDatasetView(request, index,
                          view.error.isEmpty() ? tr("The chosen dataset could not be shown") : view.error,
                          view.waits_download);
        return;
    }
    edi::Project& project = *project_;
    // Showing a dataset is not an edit: the project's modified state stays as it was.
    const bool modified = modified_;
    applying_view_ = true;
    showCarriedReflections(index);
    const QString error =
        view.data && !view_fitted_.empty() && scan_template_
            ? apply(edi::Edit::fitted_view(project, project.experiment(), std::make_shared<edi::Project>(*scan_template_),
                                           std::move(*view.data), view_fitted_, view_last_start_),
                    false)
        : view.data ? apply(edi::Edit::scan_view(project, project.experiment(), std::move(view.values), std::move(*view.data),
                                               std::move(view.intensities)),
                          false)
                  : apply(edi::Edit::series_view(project, std::move(view.values), std::move(view.series),
                                                 std::move(view.intensities)),
                          false);
    applying_view_ = false;
    setModified(modified, true);
    if (!error.isEmpty()) {
        showCarriedReflections(projected_dataset_);
        refuseDatasetView(request, index, error);
        return;
    }
    // A followed scan may have marked newer files while this one was read: the current dataset stays the newest
    // finished one, and only the pattern shown is this file's (edi ADR-0029).
    if (fit_ == nullptr || !(fit_->following() || fit_->catchingUp())) {
        current_dataset_ = index;
    }
    const bool newly_shown = std::exchange(projected_dataset_, index) != index;
    syncFitMarks(FitMarks::Renewed);
    if (retired_) return;
    syncUndoBlocked();
    syncDataset(index);
    if (series()) syncBanks();
    publishCurrent();
    if (retired_) return;
    if (newly_shown) tellZeroCounts(index);
    if (fit_ && fit_->scan_ending_) {
        // Keep the last drawn pattern until the preview publishes the final dataset and its calculation together.
        fit_->scan_ending_->preview_generation = preview_->newest_request();
        awaiting_preview = true;
    } else if (view.frame) {
#if EDI_UI_INSTRUMENTATION
        const auto* experiment = currentExperiment();
        const bool intended = !view.trace_capture_work.isEmpty() && experiment &&
                              experiment->traceShownPatternView() == view.trace_capture_work.value("view").toString();
        showFitFrame(*view.frame, std::move(view.d_frames), intended ? view.trace_capture_work : QJsonObject{});
        experiment = currentExperiment();
        capture_delivered = intended && experiment &&
                            experiment->tracePatternWork(edi::PatternAxis::Native) == view.trace_capture_work;
        if (capture_delivered) EDI_UI_TRACE("deliver", view.trace_capture_work);
#else
        showFitFrame(*view.frame, std::move(view.d_frames));
#endif
    } else {
        if (!view.error.isEmpty()) {
            setLastError(view.error);
        }
        // The chart shows the dataset the model now holds at once, its calculation not current until the next one
        // arrives: never one file's points while the model holds another's (the template's at a scan's first swap,
        // or an earlier followed file's when a finished scan settles on its last file, which comes with no frame).
        // Every experiment of a joint series, as another than the one in view can be chosen before that.
        for (ExperimentViewModel* experiment : experiment_models_) {
            if (experiment == currentExperiment() || series()) experiment->capturePattern();
        }
    }
    applied = true;
#if EDI_UI_INSTRUMENTATION
    trace_applied_dataset_ = index;
#endif
}

void ProjectViewModel::tellZeroCounts(int index) {
    const edi::ScanDatasets& datasets = scan_session_->datasets();
    const auto at = static_cast<std::size_t>(index);
    const auto zeros = [](const edi::BraggPdExperiment& experiment) {
        return experiment.data && edi::only_zero_counts(experiment.data->intensity_meas.get());
    };
    QStringList files;
    if (!datasets.joint()) {
        if (zeros(project_->experiment())) files.append(QString::fromStdString(datasets.files.at(at)));
    } else {
        const std::vector<std::string>& banks = datasets.point_files.at(at);
        for (std::size_t bank = 0; bank < banks.size() && bank < project_->experiments.size(); ++bank)
            if (zeros(*project_->experiments[bank])) files.append(QString::fromStdString(banks[bank]));
    }
    if (files.isEmpty()) return;
    const QString told = tr("%1: every count is zero, so the points are shown and no fit uses them").arg(files.join(QStringLiteral(", ")));
    // From the event loop: a project being opened shows its dataset before Messages listens to it.
    QMetaObject::invokeMethod(this, [this, told] { if (!retired_) emit message(told); }, Qt::QueuedConnection);
}

void ProjectViewModel::syncOutOfDate() {
    // While a fit runs its results are written for the template held now: the check, which hashes the whole project as
    // saved, waits until the fit ends instead of running at every result (a GUI-thread stall per point of a series).
    if (fit_->running()) {
        out_of_date_held_ = true;
        return;
    }
    out_of_date_held_ = false;
    // Results are out of date when the provenance the run wrote names another template than the one held now.
    // Results from a provenance file that does not read, or from more than one template, are out of date too.
    const bool stale = scan_ && scanProcessed() && scan_session_->outOfDate(
        [this] { return templateIdentityOf(scanTemplateOrModel()); });
    fit_->setOutOfDate(stale);
    evolution_->setOutOfDate(stale);
}

std::string ProjectViewModel::templateFiles(const edi::Project& held) const {
    if (!scan_ || scan_session_ == nullptr) return {};
    const edi::ScanDatasets& datasets = scan_session_->datasets();
    const std::string file = edi::effective_scan_template_file(held, datasets);
    const int index = scan_session_->place(file);
    if (index < 0) return {};
    std::string files = datasets.directory + '\x1f' + datasets.series_digest + '\x1f' + file;
    if (datasets.joint())
        for (const std::string& each : datasets.point_files.at(static_cast<std::size_t>(index))) files += '\x1f' + each;
    return files;
}

void ProjectViewModel::readTemplateFiles() {
    if (!scan_template_) return;
    edi::Project& held = *scan_template_;
    const std::string files = templateFiles(held);
    if (files.empty() || files == template_files_) return;
    template_files_ = files;
    DatasetView read;
    try {
        readDataset(read, scan_session_->datasets(), scan_session_->place(edi::effective_scan_template_file(held, scan_session_->datasets())),
                    beamModes(), templateCalibration(), seriesServing(), edi::recorded_series_link(*project_));
        if (read.data) read.series.push_back(std::move(*read.data));
    } catch (const std::exception& problem) {
        // Not readable or not downloaded yet: no data then, rather than another file's. The next edit tries again.
        qCInfo(lcApp, "the scan's template could not be read: %s", problem.what());
        template_files_.clear();
        read.series.clear();
    }
    const auto measured = [](const edi::PdDataBase& data) {
        return std::tie(data.two_theta.get(), data.time_of_flight.get(), data.intensity_meas.get(), data.intensity_meas_su.get());
    };
    for (std::size_t at = 0; at < held.experiments.size(); ++at) {
        edi::BraggPdExperiment& experiment = *held.experiments[at];
        if (at < read.series.size() && experiment.data && measured(*experiment.data) == measured(read.series[at])) continue;
        experiment.carried_reflections.reset();  // saved with the data of the file before
        if (at < read.series.size()) experiment.data = std::move(read.series[at]);
        else experiment.data.reset();
        experiment.calculation_only = false;
    }
    // Written outside the template's own editor: what was made of it before is made again.
    identityMemoFor(&held).reset();
    template_snapshot_.reset();
    report_template_snapshot_.reset();
    markTemplateChanged();
}

void ProjectViewModel::promoteShownToTemplate() {
    // An edit at a shown dataset reaches the template, over the template's own data file (edi ADR-0017 §19).
    if (!scan_template_) return;
    if (const auto step = std::exchange(template_step_, nullptr)) {
        // Undo and Redo: the step is the template's own, so the shown dataset's side of it is not added.
        edi::Project restored = *scan_template_;
        step(restored);
        scan_template_ = std::move(restored);
        readTemplateFiles();
        shown_before_edit_.reset();
        return;
    }
    edi::Project promoted = promotedTemplate();
    if (template_change_) template_change_(promoted);
    scan_template_ = std::move(promoted);
    shown_before_edit_.reset();
}

void ProjectViewModel::noteShownBeforeEdit() {
    if (!scan_template_ || shown_before_edit_) return;  // a drag's first step noted it
    ShownBeforeEdit& held = shown_before_edit_.emplace();
    held.parts = edi::capture(*project_, edi::Footprint::document());
    held.members = project_->fit_result.fitted().members;
    for (const edi::NamedSlot& slot : edi::named_slots(*project_)) {
        held.at.emplace(slot.parameter, held.rows.size());
        held.rows.push_back({slot.unique_name, *slot.parameter});
    }
}

edi::Project ProjectViewModel::promotedTemplate() {
    // Only what the edit changed at the shown dataset goes to the template: the rest there is the dataset's.
    edi::Project& kept_template = scan_template_ ? *scan_template_ : *project_;
    edi::Project promoted = kept_template;
    if (!shown_before_edit_) return promoted;
    const ShownBeforeEdit& was = *shown_before_edit_;
    edi::restore_slots(promoted, edi::changed_slots(was.parts, edi::capture(*project_, edi::Footprint::document())),
                       edi::Side::After, edi::link_folder(*project_));
    std::map<std::string, const edi::Parameter*> kept;
    for (const edi::NamedSlot& slot : edi::named_slots(kept_template)) kept.emplace(slot.unique_name, slot.parameter);
    std::map<std::string, std::size_t> named;
    for (std::size_t at = 0; at < was.rows.size(); ++at) named.emplace(was.rows[at].name, at);
    // Each parameter now, and the one it was: the same object, else the one of its name, else the one at its place with
    // the same field, as a rename leaves it.
    struct Now {
        const ShownBeforeEdit::Row* was = nullptr;
        bool changed = false;
    };
    std::map<std::string, Now> now;
    const std::vector<edi::NamedSlot> shown = edi::named_slots(*project_);
    const auto field = [](const std::string& name) { return name.substr(name.rfind('.') + 1); };
    for (std::size_t at = 0; at < shown.size(); ++at) {
        const edi::NamedSlot& slot = shown[at];
        const ShownBeforeEdit::Row* row = nullptr;
        if (const auto same = was.at.find(slot.parameter); same != was.at.end()) row = &was.rows[same->second];
        if (row != nullptr && field(row->name) != field(slot.unique_name)) row = nullptr;
        if (const auto same = named.find(slot.unique_name); row == nullptr && same != named.end())
            row = &was.rows[same->second];
        if (row == nullptr && shown.size() == was.rows.size() && field(was.rows[at].name) == field(slot.unique_name))
            row = &was.rows[at];
        if (row == nullptr) continue;
        const edi::Parameter& before = row->parameter;
        const edi::Parameter& is = *slot.parameter;
        now[slot.unique_name] = {row, before.value.get() != is.value.get() || before.free.get() != is.free.get() ||
                                          before.uncertainty.get() != is.uncertainty.get() ||
                                          before.start_value.get() != is.start_value.get() ||
                                          before.start_uncertainty.get() != is.start_uncertainty.get()};
    }
    // The list the shown model holds is its point's: the template keeps its own, under the names there are now and
    // without the rows the edit ended.
    std::map<std::string, std::string> renamed;
    for (const auto& [name, each] : now) renamed.emplace(each.was->name, name);
    const auto shown_had = [&was](const std::string& name) {
        return std::ranges::any_of(was.members, [&name](const auto& row) { return row.unique_name == name; });
    };
    // An edit that ended the fit's result, as another data folder does, ended its list too.
    const bool ended = edi::recorded_fit(kept_template).held() && !edi::recorded_fit(promoted).held();
    std::vector<edi::FittedParameter> members;
    if (!ended) promoted.fit_result.members_recorded = kept_template.fit_result.members_recorded;
    for (edi::FittedParameter& row : ended ? std::vector<edi::FittedParameter>() : kept_template.fit_result.fitted().members) {
        const auto found = renamed.find(row.unique_name.value());
        if (found == renamed.end()) continue;  // the edit removed the parameter
        if (shown_had(row.unique_name.value()) && project_->fit_result.member(found->second) == nullptr) continue;
        row.unique_name = found->second;
        members.push_back(row);
    }
    promoted.fit_result.set_members(members);
    const bool points = scanProcessed();
    for (const edi::NamedSlot& slot : edi::named_slots(promoted)) {
        const auto found = now.find(slot.unique_name);
        if (found == now.end()) continue;
        const auto held = kept.find(found->second.was->name);
        if (held == kept.end()) continue;
        edi::Parameter& own = *slot.parameter;
        const edi::Parameter& its = *held->second;
        if (!found->second.changed) own.free = its.free.get();
        // While the scan has results the shown values are a point's: an edited one is a start, not the template's.
        if (!found->second.changed || points) {
            own.value = its.value.get();
            own.given = its.given;
            own.uncertainty = its.uncertainty.get();
            own.start_value = its.start_value.get();
            own.start_uncertainty = its.start_uncertainty.get();
        }
    }
    // Every experiment keeps the template's own file: a series point showed one file of each.
    const std::size_t count = std::min(promoted.experiments.size(), kept_template.experiments.size());
    for (std::size_t at = 0; at < count; ++at) {
        promoted.experiments[at]->data = kept_template.experiments[at]->data;
        promoted.experiments[at]->calculation_only = kept_template.experiments[at]->calculation_only;
    }
    return promoted;
}

edi::Capture ProjectViewModel::captureRecorded(const edi::Footprint& footprint) {
    // A drag's edits reach the template at its release; the step holds what they make of it.
    if (scan_template_ && template_promotion_held_) {
        edi::Project promoted = promotedTemplate();
        return edi::capture(promoted, footprint);
    }
    return edi::capture(scan_template_ ? *scan_template_ : *project_, footprint);
}

std::vector<edi::Slot> ProjectViewModel::readAgain(std::vector<edi::Slot> changes, edi::Side side, QString& refusal) {
    std::vector<edi::DataRead> read;
    try {
        for (const edi::DataToRead& each : edi::data_to_read(changes, side))
            read.push_back({each.entity, edi::read_again(*each.source)});
    } catch (const std::exception& problem) {
        refusal = QString::fromUtf8(problem.what());
        return changes;
    }
    return read.empty() ? changes : edi::with_data(std::move(changes), side, read);
}

void ProjectViewModel::settleHeld() {
    // What a held slider deferred, done once: the template takes the shown values, and the scan's results learn
    // whether they are out of date (edi ADR-0070).
    if (std::exchange(template_promotion_held_, false) && scan_template_) promoteShownToTemplate();
    if (std::exchange(template_change_held_, false)) markTemplateChanged();
    if (std::exchange(modified_held_, false)) {
        --revision_;  // setModified counts it again: the drag's edits are announced as one change
        setModified(true, true);
    }
}

void ProjectViewModel::markTemplateChanged() {
    if (!scan_) {
        return;
    }
    syncOutOfDate();
}

QString ProjectViewModel::prepareScan(bool fresh, bool refit) {
    const PublicationScope publication(*this);
    if (const QString critical = criticalEditRefusal(false, fit_ && fit_->fitWriting()); !critical.isEmpty()) return critical;
    if (fit_ != nullptr && fit_->running()) return tr("A fit is running");
    if (const QString refusal = scanRefusal(); !refusal.isEmpty()) return refusal;
    if (project_->path.empty() && project_->scan_data_root.empty())
        return tr("The project has no working directory: load a project or save it first");
    editing_ = true;
    const auto release = qScopeGuard([this] { editing_ = false; });
    cleared_for_run_.reset();
    unwritten_outcome_.reset();
    // The run's template is the copy the scan fits from, made now if no dataset was shown yet (viewDataset makes it
    // then): its identity is memoised on that copy, so the run's end finds it unchanged without a save to hash.
    if (scan_ && !scan_template_) copyModelToTemplate();
    run_identity_ = templateIdentityOf(scanTemplateOrModel());
    previous_run_.reset();
    run_took_row_ = false;
    run_wrote_ = false;
    if (const QString refusal = scan_session_->noteFiles(*project_, run_note_.emplace()); !refusal.isEmpty()) {
        run_note_.reset();
        return refusal;
    }
    scan_session_->beginRun();
    // Whether a run over retained rows continues them or fits every file anew is the scan's own decision (crysta's
    // drivers report it before the first fit; scanPassDecided).
    if (!fresh) {
        if (!refit) previous_run_ = scan_session_->run();
        return {};
    }
    ScanSession::Cleared taken;
    if (const QString refusal = scan_session_->clearFiles(*project_, taken); !refusal.isEmpty()) {
        scan_session_->endRun();
        run_note_.reset();
        if (!taken.files.empty()) {
            cleared_for_run_ = std::move(taken);
            putResultsBack();
        }
        return refusal;
    }
    if (taken.files.empty() && taken.lost.empty()) return {};
    cleared_for_run_ = std::move(taken);  // with none left, the record of those lost comes back if the run writes nothing
    // The run's own first change is counted from the cleared folder.
    if (const QString refusal = scan_session_->noteFiles(*project_, run_note_.emplace()); !refusal.isEmpty()) {
        scan_session_->endRun();
        run_note_.reset();
        putResultsBack();
        return refusal;
    }
    return {};
}

void ProjectViewModel::scanNotStarted() {
    if (scan_session_ != nullptr) scan_session_->endRun();
    run_note_.reset();
    previous_run_.reset();
    if (!cleared_for_run_) return;
    putResultsBack();
}

void ProjectViewModel::putResultsBack() {
    if (!cleared_for_run_ || scan_session_ == nullptr) return;
    QString kept;
    const QString refusal = scan_session_->putBack(*project_, *cleared_for_run_, &kept);
    if (refusal.isEmpty()) {
        cleared_for_run_.reset();
        if (!kept.isEmpty()) tellKeptResults(tr("A fit of this scan ended before its first dataset."), {kept});
        if (std::exchange(results_missing_, {}).isEmpty() || retired_) return;
        setLastError({});
        showReturnedResults();
        return;
    }
    if (retired_) {
        // The next opening puts them back (ScanSession::setAside).
        results_tried_ = true;
        qCWarning(lcApp, "the scan's results are kept in %s: %s", cleared_for_run_->aside.c_str(), qPrintable(refusal));
        return;
    }
    const bool told = !results_missing_.isEmpty();
    results_missing_ =
        cleared_for_run_->aside.empty()
            ? tr("The scan's results could not be put back (%1). The project cannot be changed or saved until they are "
                 "back; this is tried again every few seconds.")
                  .arg(refusal)
            : tr("The scan's results, set aside for a fit that did not start, could not be put back (%1). They "
                 "are kept in %2. The project cannot be changed or saved until they are back; this is tried "
                 "again every few seconds.")
                  .arg(refusal, QDir::toNativeSeparators(QString::fromStdString(cleared_for_run_->aside)));
    QTimer::singleShot(2000, this, [this] { putResultsBack(); });
    if (told) return;
    const QPointer<ProjectViewModel> self(this);
    setLastError(results_missing_);
    if (self && !retired_) announceRefused(results_missing_);
    if (self && !retired_) syncUndoBlocked();
}

void ProjectViewModel::takeSetAside() {
    if (retired_ || cleared_for_run_ || scan_session_ == nullptr) return;
    ScanSession::SetAside aside = scan_session_->setAside(*project_);
    if (results_missing_.isEmpty()) {  // once, not on each new try
        const auto say = [this](const QString& text, const QStringList& places) {
            if (places.isEmpty()) return;
            // Said once a window can show it.
            QMetaObject::invokeMethod(
                this,
                [this, said = text.arg(places.join(QStringLiteral(", ")))] {
                    if (!retired_) emit message(said);
                },
                Qt::QueuedConnection);
        };
        say(tr("Fit results set aside are kept only in folders of the project itself. This is a link or a "
               "file, so it was left as it is: %1"),
            aside.foreign);
        say(tr("An earlier version of edi left fit results in %1. They were kept, as they may be the only "
               "ones: delete the folder if you do not need them."),
            aside.earlier);
    }
    tellKeptResults({}, aside.kept);
    if (!aside.why.isEmpty()) {
        results_missing_ = tr("The scan's results are set aside and cannot be shown yet: %1. The project cannot be "
                              "changed or saved until they are back; this is tried again every few seconds.")
                               .arg(aside.why);
        QTimer::singleShot(2000, this, [this] { takeSetAside(); });
        return;
    }
    if (aside.results) {
        cleared_for_run_ = std::move(aside.results);
        putResultsBack();
        return;
    }
    if (std::exchange(results_missing_, {}).isEmpty()) return;
    // The other app's run wrote results of its own, or put these back.
    setLastError({});
    showReturnedResults();
}

void ProjectViewModel::tellKeptResults(const QString& reason, const QStringList& places) {
    QStringList untold;
    for (const QString& place : places)
        if (!kept_told_.contains(place)) untold << place;
    if (untold.isEmpty()) return;
    kept_told_ << untold;
    // A .zip stores no set-aside results, and its project works in a temporary folder (edi ADR-0137 point 5).
    const QString where =
        edi::in_archive_directories(edi::link_folder(*project_))
            ? tr("Earlier results of this scan are in %1 only until the project is closed. To keep them, copy them from "
                 "there or save the project to a folder.")
            : tr("Earlier results of this scan are kept in %1");
    // Said once a window can show it.
    QMetaObject::invokeMethod(
        this,
        [this, said = (reason.isEmpty() ? reason : reason + QLatin1Char(' ')) + where.arg(untold.join(QStringLiteral(", ")))] {
            if (!retired_) emit message(said);
        },
        Qt::QueuedConnection);
}

void ProjectViewModel::tellMovedResults(const QDir& before) {
    QStringList moved;
    for (const QString& told : std::exchange(kept_told_, {})) {
        const QString now = QDir(QString::fromStdString(edi::link_folder(*project_)))
                                .filePath(before.relativeFilePath(QDir::fromNativeSeparators(told)));
        if (QFileInfo::exists(now)) moved << QDir::toNativeSeparators(QDir::cleanPath(now));
    }
    tellKeptResults(tr("The project works in another folder now."), moved);
}

void ProjectViewModel::showReturnedResults() {
    if (!retired_) reloadScanResults();
    // The chosen dataset could not be shown while the project was held.
    if (!retired_ && current_dataset_ >= 0 && projected_dataset_ != current_dataset_) viewDataset(current_dataset_, true);
    if (!retired_) syncUndoBlocked();
}

QString ProjectViewModel::scanAdmitted() {
    // The worker has yet to check its start, so the results stay set aside until it reports a row
    // (runChangedFiles).
    if (!cleared_for_run_) return {};
    const PublicationScope publication(*this);
    QString warning = tr("The scan preparation changed the project, but its presentation failed. Reopen it before further changes.");
    editing_ = true;
    const auto release = qScopeGuard([this] { editing_ = false; });
    try {
        reloadScanResults();
        if (retired_) return tr("The scan preparation owner was replaced");
    } catch (...) { holdPublicationFailure(warning); return warning; }
    return {};
}

void ProjectViewModel::scanPassDecided(bool new_pass) {
    // Every row is fitted anew, so nothing of the earlier run counts. The run is an edit from the first result file it
    // changes (runChangedFiles): stopped before that, it has changed nothing.
    if (new_pass) previous_run_.reset();
    if (scan_session_ != nullptr) scan_session_->passDecided(new_pass);
    readWaitingView();
}

void ProjectViewModel::checkRunFiles() {
    if (!retired_ && run_note_ && fit_ != nullptr && fit_->running()) (void)runChangedFiles(false);
}

std::optional<bool> ProjectViewModel::runWroteFiles() const {
    if (run_wrote_) return true;
    QByteArray now;
    if (!scan_session_->noteFiles(*project_, now).isEmpty()) return std::nullopt;
    return run_note_.has_value() && now != *run_note_;
}

void ProjectViewModel::holdUnreadRun(const ScanSession::Run& provenance) {
    const bool told = !results_missing_.isEmpty();
    results_missing_ = tr("The scan's result files cannot be read, so it is not known what the fit changed. The project "
                          "cannot be changed or saved until they can be read; this is tried again every few seconds.");
    QTimer::singleShot(2000, this, [this, provenance] { settleUnreadRun(provenance); });
    if (told) return;
    const QPointer<ProjectViewModel> self(this);
    setLastError(results_missing_);
    if (self && !retired_) announceRefused(results_missing_);
    if (self && !retired_) syncUndoBlocked();
}

void ProjectViewModel::settleUnreadRun(const ScanSession::Run& provenance) {
    if (retired_ || !run_note_ || scan_session_ == nullptr) return;
    const std::optional<bool> wrote = runWroteFiles();
    if (!wrote) {
        holdUnreadRun(provenance);
        return;
    }
    const PublicationScope publication(*this);
    results_missing_.clear();
    setLastError({});
    if (retired_) return;
    const bool took = run_took_row_ || provenance.outcome.isEmpty();
    if (*wrote && (took || !cleared_for_run_)) {
        (void)runChangedFiles(true);
        if (retired_) return;
        if (!took) {
            unwritten_outcome_ = provenance.outcome;
        } else if (const QString refusal = scan_session_->writeRun(*project_, provenance);
                   !refusal.isEmpty()) {
            setLastError(refusal);
        }
    } else {
        run_note_.reset();
        if (cleared_for_run_) returnResults();
    }
    if (retired_) return;
    if (results_missing_.isEmpty()) showReturnedResults();
    else syncUndoBlocked();
}

void ProjectViewModel::returnResults() {
    if (!cleared_for_run_ || scan_session_ == nullptr) return;
    (void)scan_session_->reindex(*project_);
    if (scan_session_->index().fitted == 0 && scan_session_->index().error.empty()) {
        putResultsBack();
        return;
    }
    // Rows this run did not report: another window's, or its own before it failed.
    const QString kept = ScanSession::keepCleared(*project_, *cleared_for_run_);
    cleared_for_run_.reset();
    if (!retired_) setModified(true, true);
    if (!retired_) tellKeptResults(tr("The scan holds results this fit did not report."), {kept});
}

bool ProjectViewModel::runChangedFiles(bool certain) {
    if (!run_note_) return true;
    // Files that cannot be read show no change; a row the run completed is certain. Results set
    // aside wait for that.
    if (!certain && (cleared_for_run_ || !runWroteFiles().value_or(false))) return false;
    run_note_.reset();
    run_wrote_ = true;
    if (fit_ != nullptr) fit_->noteRunChangedFiles();
    if (cleared_for_run_) ScanSession::dropCleared(*cleared_for_run_);
    cleared_for_run_.reset();
    commitRun({});
    const PublicationScope publication(*this);
    syncUndo();
    // Not announced as an edit: the run that made it goes on.
    if (!retired_ && !std::exchange(modified_, true)) emit modifiedChanged();
    return true;
}

void ProjectViewModel::commitRun(std::vector<edi::Slot> changes) {
    edi::History::Step step;
    step.changes = std::move(changes);
    // The results it replaced go with every record of a fit, whether or not the model holds one now.
    edi::Slot& record = step.changes.emplace_back();
    record.section = edi::Section::FitRecord;
    step.folder = edi::link_folder(*project_);
    commitOneWay(std::move(step), history_.revision());
    one_ways_.pop_back();  // no calculation decides it
}

QString ProjectViewModel::resetScan() {
    const PublicationScope publication(*this);
    if (const QString critical = criticalEditRefusal(); !critical.isEmpty()) return critical;
    if (fit_ != nullptr && fit_->running()) return tr("A fit is running");
    if (scan_session_ == nullptr) return scanRefusal();
    // Nothing brings the results back, and a change that is refused could no longer be undone behind the reset.
    if (edit_calculation_) return tr("The last change is still being calculated: try again once it is done");
    QString warning = tr("The scan reset changed the project, but its presentation failed.\nReopen it before further changes.");
    const edi::Capture before = edi::capture(*project_, edi::Footprint::loaded());
    bool cleared = false;
    editing_ = true;
    const auto release = qScopeGuard([this] { editing_ = false; });
    ScanSession::Cleared taken;
    if (const QString refusal = scan_session_->clearFiles(*project_, taken, false); !refusal.isEmpty()) {
        if (!taken.files.empty()) {
            cleared_for_run_ = std::move(taken);
            putResultsBack();
            if (retired_) return refusal;
        }
        setLastError(refusal);
        return refusal;
    }
    cleared = !taken.files.empty() || !taken.lost.empty();  // a loss let go of is a change to save
    unwritten_outcome_.reset();
    try {
        project_->fit_result = {};
        if (scan_template_) scan_template_->fit_result = {};
        // Reset returns to the template: the points' starts go with the results.
        project_->sequential_fit.starts = {};
        if (scan_template_) scan_template_->sequential_fit.starts = {};
        std::vector<edi::Slot> changes =
            edi::changed_slots(before, edi::capture(*project_, edi::Footprint::loaded()));
        const bool changed = cleared || !changes.empty();
        if (changed) commitRun(std::move(changes));
        syncCorrelations();
        if (retired_) return tr("The scan reset owner was replaced");
        syncUndo();
        if (retired_) return tr("The scan reset owner was replaced");
        if (changed) setModified(true, true);
        if (retired_) return tr("The scan reset owner was replaced");
        reloadScanResults();
        if (retired_) return tr("The scan reset owner was replaced");
        if (current_dataset_ >= 0) {
            const QPointer<ProjectViewModel> self(this);
            const int index = current_dataset_;
            QMetaObject::invokeMethod(this, [self, index] {
                if (self && !self->retired_ && self->current_dataset_ == index) self->viewDataset(index, true);
            }, Qt::QueuedConnection);
        }
    } catch (...) { holdPublicationFailure(warning); return warning; }
    return {};
}

void ProjectViewModel::reloadScanResults() {
    const PublicationScope publication(*this);
    if (retired_) return;
    if (scan_session_ == nullptr) {
        return;
    }
    if (const QString refusal = scan_session_->reindex(*project_); !refusal.isEmpty()) {
        setLastError(refusal);
        announceRefused(refusal);
        if (retired_) return;
    }
    showScanResults();
    if (retired_) return;
    report_->refresh();  // whichever file of the set changed, and whatever its length
}

void ProjectViewModel::showScanResults() {
    dataset_rows_signature_.clear();  // new results or a new template: every row again
    syncDatasets();
    evolution_->setTemplate(&scanTemplateOrModel());
    evolution_->setScan(scan_session_, project_.get(), extractedTitle());
    // The template's point needs its file's extracted values even when its row is not on screen.
    scan_session_->want(templateIndex(), true);
    // A reload clears the session's demand while the shown lists keep their rows: the watched rows are asked again.
    wantWatchedRows();
    scan_views_->setScan(scan_session_, project_.get(), extractedTitle());
    ScanSession::Run provenance = scan_session_->run();
    if (!scan_session_->index().other_folder.empty()) {
        // The last run was of the other folder's files.
        provenance.outcome.clear();
        provenance.seconds = -1.0;
    }
    if (unwritten_outcome_) provenance.outcome = *unwritten_outcome_;
    if (!scan_session_->index().error.empty()) {
        // A refused read has no rows to summarise: no summary is built from it, the refusal is shown instead.
        fit_->showScanRefused(QString::fromStdString(scan_session_->index().error), provenance.outcome,
                              provenance.seconds);
        syncOutOfDate();
        if (retired_) return;
        return;
    }
    // A single fit the run record names is shown while the project holds it; one that went with its data leaves the rows.
    const bool single = provenance.last_single && (edi::recorded_fit(*project_).held() || edi::recorded_fit(scanTemplateOrModel()).held());
    fit_->showScan(scanSummary(provenance.outcome, provenance.seconds), !single);
    if (retired_) return;
    syncOutOfDate();
    if (retired_) return;
}

ScanSummary ProjectViewModel::scanSummary(const QString& run_outcome, double seconds) const {
    ScanSummary summary;
    summary.files = static_cast<int>(scan_session_->datasets().files.size());
    summary.cut_row = scan_session_->index().cut_row;
    summary.seconds = seconds;
    // The saved record is this run's unless the run wrote nothing or was of another folder's files.
    if (!unwritten_outcome_ && scan_session_->index().other_folder.empty())
        if (const edi::FitReading fit = edi::recorded_fit(*project_); fit.of == edi::FitReading::Of::series) {
            summary.data_points = fit.n_data_points;
            summary.free_parameters = fit.n_free_parameters;
        }
    // The worst file's outcome: Not physical, then Refused, then Max iterations, then No step, then Not converged (no
    // reason recorded), else Success.
    static const QStringList severity{QStringLiteral("notPhysical"), QStringLiteral("refused"),
                                      QStringLiteral("maxIterations"),
                                      QStringLiteral("noStep"), QStringLiteral("notConverged")};
    QString worst;
    const auto& rows = scan_session_->index().rows;
    bool first = true;
    for (std::size_t index = 0; index < rows.size(); ++index) {
        summary.negative_points += static_cast<long long>(rows[index].negative_points);
        if (rows[index].skipped) {
            ++summary.skipped;
        }
        if (rows[index].offset < 0) {
            continue;
        }
        ++summary.fitted;
        ++(rows[index].converged ? summary.ok : summary.failed);
        // The profile factors its row holds: each bank's for a series of several, else pooled.
        const auto& agreement = rows[index].agreement;
        const bool banks =
            std::ranges::count_if(agreement, [](const auto& each) { return !each.experiment.empty(); }) > 1;
        for (const edi::ScanFileRecord::Factors& factors : agreement) {
            if (banks == factors.experiment.empty()) continue;
            if (!std::isfinite(factors.rp) || !std::isfinite(factors.rwp)) continue;
            const bool start = !summary.factors;
            summary.rp_min = start ? factors.rp : std::min(summary.rp_min, factors.rp);
            summary.rp_max = start ? factors.rp : std::max(summary.rp_max, factors.rp);
            summary.rwp_min = start ? factors.rwp : std::min(summary.rwp_min, factors.rwp);
            summary.rwp_max = start ? factors.rwp : std::max(summary.rwp_max, factors.rwp);
            summary.factors = true;
        }
        const double chi2 = rows[index].reduced_chi_square;
        if (!std::isnan(chi2)) {  // a refused file has none
            summary.chi_min = first ? chi2 : std::min(summary.chi_min, chi2);
            summary.chi_max = first ? chi2 : std::max(summary.chi_max, chi2);
            first = false;
        }
        const QString outcome = scan_session_->outcome(static_cast<int>(index));
        summary.reason_lost |= rows[index].refusal == edi::kReasonNotWritten;
        const qsizetype rank = severity.indexOf(outcome);
        if (rank >= 0 && (worst.isEmpty() || rank < severity.indexOf(worst))) {
            worst = outcome;
        }
    }
    if (summary.fitted == 0) {
        // A run that failed or was stopped before its first file still says so; one that skipped every file it
        // reached is complete when it reached them all.
        if (run_outcome == QLatin1String("failed") || run_outcome == QLatin1String("stopped")) {
            summary.outcome = run_outcome;
        } else if (summary.skipped > 0) {
            summary.outcome = summary.skipped >= summary.files ? QStringLiteral("skipped") : QStringLiteral("stopped");
        }
        return summary;
    }
    // The run's own outcome when this app ran it (Failed, Stopped); otherwise the worst file's, a run that left
    // files unfitted reading as stopped part way.
    if (run_outcome == QLatin1String("failed") || run_outcome == QLatin1String("stopped")) {
        summary.outcome = run_outcome;
    } else if (summary.fitted + summary.skipped < summary.files) {
        summary.outcome = QStringLiteral("stopped");
    } else {
        summary.outcome = worst.isEmpty() ? QStringLiteral("success") : worst;
    }
    return summary;
}

void ProjectViewModel::endScanResults() {
    if (scan_results_batch_ > 0) --scan_results_batch_;
    if (scan_results_batch_ > 0 || !std::exchange(series_owed_, false) || retired_) return;
    ++series_revision_;
    emit seriesChanged();
    emit bankLabelsChanged();
    emit seriesNameChanged();
    emit seriesVariableChanged();
    emit seriesPointCountChanged();
}

int ProjectViewModel::scanFileFitted(const edi::ScanFileRecord& record, QString& refusal) {
    if (scan_session_ == nullptr) {
        return -1;
    }
    run_took_row_ = true;
    // The event's own row: checked and indexed where the driver appended it, never read from the moving tail.
    const int index = scan_session_->addRow(*project_, record.cells, record.termination, refusal);
    if (index < 0) return -1;
    scan_session_->keepAgreement(index, record.factors);
    syncDataset(index);
    evolution_->addRow(index, record.cells);
    adoptScanFileResult(scan_session_->datasets().files[static_cast<std::size_t>(index)], record.result);
    if (index == current_dataset_) {
        syncCorrelations();
    }
    // The shown dataset got its result: it is shown again with it.
    if (index == current_dataset_ && !(fit_ != nullptr && fit_->following())) {
        viewDataset(index, true);
    }
    return index;
}

void ProjectViewModel::markScanFile(const std::string& file) {
    const int index = scan_ && scan_session_ != nullptr ? scan_session_->place(file) : -1;
    if (index < 0 || index == current_dataset_) {
        return;
    }
    current_dataset_ = index;
    syncDataset(index);
    emit currentExperimentIndexChanged();
}

void ProjectViewModel::followScanFile(const std::string& file, std::uint64_t token) {
    // Each file as it is fitted: a lookup by name and one read, off the GUI thread.
    if (const int index = scan_session_ != nullptr ? scan_session_->place(file) : -1; index >= 0) {
        handFollowed(index, file, token);
        follow_issuing_ = true;
        viewDataset(index, true);
        follow_issuing_ = false;
    } else if (fit_ != nullptr) {
        fit_->followRendered(token, file, false);
    }
}

void ProjectViewModel::showParametricIterate(const edi::ParametricIterate& iterate) {
    if (evolution_ != nullptr) {
        evolution_->showIterate(iterate);
    }
    live_iterate_ = iterate;
    // Evolution places each point on its dataset's extracted value (a temperature, say), read only when asked: the
    // points of a running parametric fit ask for theirs, and the chart redraws as they come in (metadataLoaded).
    if (scan_session_ != nullptr) {
        for (const edi::ParametricIterate::IteratePoint& point : iterate.points) {
            const int dataset = scan_session_->place(point.name);
            if (dataset >= 0 && scan_session_->extracted(dataset) == nullptr) scan_session_->want(dataset, true);
        }
    }
    // The first round (iteration 0) goes as an Independent fit's files do: while it is followed, the shown dataset is
    // the point that finished last, drawn from its own entry below.
    if (iterate.iteration == 0 && !iterate.points.empty() && fit_ != nullptr && fit_->following() &&
        scan_session_ != nullptr) {
        if (const int latest = scan_session_->place(iterate.points.back().name);
            latest >= 0 && latest != current_dataset_) {
            viewDataset(latest, true);
            if (retired_) return;
        }
    }
    // The selection stays where it is: the shown dataset is drawn again with its point's values from this iterate.
    if (scan_session_ != nullptr && current_dataset_ >= 0 && patternShown()) {
        const auto& files = scan_session_->datasets().files;
        if (current_dataset_ < static_cast<int>(files.size())) {
            const std::string& file = files[static_cast<std::size_t>(current_dataset_)];
            for (const edi::ParametricIterate::IteratePoint& point : iterate.points) {
                if (point.name == file) {
                    viewDataset(current_dataset_, true);
                    break;
                }
            }
        }
    }
}

void ProjectViewModel::followScanFrame(const std::string& file, const edi::FitFrame& frame, std::uint64_t token) {
    // The file's data are still read off the GUI thread for the model; its pattern is the one given.
    if (const int index = scan_session_ != nullptr ? scan_session_->place(file) : -1; index >= 0) {
        handFollowed(index, file, token);
        follow_frame_.emplace(index, frame);
        follow_issuing_ = true;
        viewDataset(index, true);
        follow_issuing_ = false;
    } else if (fit_ != nullptr) {
        fit_->followRendered(token, file, false);
    }
}

void ProjectViewModel::followScanSelection(const std::string& file, std::uint64_t token) {
    const int index = scan_ && scan_session_ != nullptr ? scan_session_->place(file) : -1;
    if (index < 0) {
        if (fit_ != nullptr) {
            fit_->followRendered(token, file, false);
        }
        return;
    }
    handFollowed(index, file, token);
    follow_selection_ = true;
    if (index != current_dataset_) {
        current_dataset_ = index;
        syncDataset(index);
        emit currentExperimentIndexChanged();
    }
    awaitRender();
}

namespace {

constexpr int kRenderWaitMs = 2000;

// The window the chart is drawn in: the app's application window, or a test's only Qt Quick window.
QQuickWindow* chart_window() {
    QQuickWindow* shown = nullptr;
    for (QWindow* window : QGuiApplication::topLevelWindows()) {
        auto* quick = qobject_cast<QQuickWindow*>(window);
        if (quick == nullptr) {
            continue;
        }
        if (quick->inherits("QQuickApplicationWindow")) {
            return quick;
        }
        if (shown == nullptr && quick->isVisible()) {
            shown = quick;
        }
    }
    return shown;
}

}  // namespace

void ProjectViewModel::handFollowed(int index, const std::string& file, std::uint64_t token) {
    followRendered(false);  // an earlier file still waiting is not counted
    follow_index_ = index;
    follow_file_ = file;
    follow_token_ = token;
    follow_generation_ = 0;
    follow_selection_ = false;
    const ExperimentViewModel* experiment = currentExperiment();
    follow_before_ = experiment != nullptr ? experiment->patternGeneration() : 0;
    render_swaps_ = -1;
    render_wait_.start(kRenderWaitMs);
}

bool ProjectViewModel::presentedFollowed() const {
    // Presented as the current dataset: it still is.
    if (follow_selection_) {
        // As the current dataset on a shown Stacked view or Map.
        return current_dataset_ == follow_index_ && scanViewShown();
    }
    // The model still holds the followed dataset, and a shown chart has drawn its pattern (the one its application
    // set, or a later calculation of the same dataset).
    const ExperimentViewModel* experiment = currentExperiment();
    return experiment != nullptr && experiment->patternShown() && follow_generation_ != 0 &&
           projected_dataset_ == follow_index_ && experiment->presentedGeneration() >= follow_generation_;
}

void ProjectViewModel::setExperimentListShown(QObject* view, bool shown) {
    if (shown) {
        experiment_lists_shown_.insert(view);
    } else {
        experiment_lists_shown_.erase(view);
    }
    if (scan_session_ != nullptr) scan_session_->setListShown(!experiment_lists_shown_.empty());
    wantWatchedRows();
}

void ProjectViewModel::watchExperimentRow(QObject* view, int row, bool on) {
    auto& rows = experiment_rows_watched_[view];
    if (on) {
        rows.insert(row);
    } else if (const auto at = rows.find(row); at != rows.end()) {
        rows.erase(at);
    }
    if (rows.empty()) experiment_rows_watched_.erase(view);
    if (on && experiment_lists_shown_.contains(view) && scan_ && scan_session_ != nullptr) scan_session_->want(row);
}

bool ProjectViewModel::experimentRowDemanded(int row) const {
    for (const auto& [view, rows] : experiment_rows_watched_) {
        if (experiment_lists_shown_.contains(view) && rows.contains(row)) return true;
    }
    return false;
}

void ProjectViewModel::wantWatchedRows() {
    if (!scan_ || scan_session_ == nullptr) return;
    for (const auto& [view, rows] : experiment_rows_watched_) {
        if (!experiment_lists_shown_.contains(view)) continue;
        for (const int row : rows) scan_session_->want(row);
    }
}

void ProjectViewModel::setScanViewShown(QObject* view, bool shown) {
    const bool was = scanViewShown();
    if (shown) {
        scan_views_shown_.insert(view);
    } else {
        scan_views_shown_.erase(view);
    }
    if (scanViewShown() != was && fit_ != nullptr) {
        fit_->patternShownChanged();
    }
}

bool ProjectViewModel::patternShown() const {
    const ExperimentViewModel* experiment = currentExperiment();
    return experiment != nullptr && experiment->patternShown();
}

void ProjectViewModel::awaitRender() {
    // The application must have set a new pattern: one that failed leaves the previous file's on the chart.
    const ExperimentViewModel* experiment = currentExperiment();
    const std::uint64_t generation = experiment != nullptr ? experiment->patternGeneration() : 0;
    follow_generation_ = generation != follow_before_ ? generation : 0;
    QQuickWindow* window = chart_window();
    if (window == nullptr || !presentedFollowed()) {
        followRendered(false);
        return;
    }
    if (!render_connection_) {
        // The pattern is in the scene now, so the next frame synchronises it. Its file name and count change at the
        // start of that frame, on this thread before its polish and synchronisation, so the name a user reads changes in
        // the frame that shows the file's points (edi ADR-0029). The receipt that releases the next file comes once that
        // frame is synchronised: the render thread signals it, and it reaches this thread after the frame has taken the
        // points, so the next file is applied while the render thread draws this one, never in the same frame.
        render_connection_ = connect(window, &QQuickWindow::afterAnimating, this, [this] {
            if (!render_armed_.exchange(false) || render_swaps_ <= 0) {
                return;
            }
            if (!presentedFollowed()) {
                // Hidden, or another pattern replaced it, before its frame: not drawn.
                followRendered(false);
                return;
            }
            // This frame synchronises the file's points: its name and count go with them now, and the receipt that
            // releases the next file once the frame has taken them.
            render_token_.store(follow_token_);
            render_synced_.store(true);
            if (fit_ != nullptr) {
                fit_->followPresented(follow_token_, follow_file_);
            }
        });
        render_sync_connection_ = connect(
            window, &QQuickWindow::afterSynchronizing, this,
            [this] {
                // The receipt names the hand-over its frame took: by the time it reaches this thread another file may
                // have been handed over, and that one has not been drawn.
                if (render_synced_.exchange(false)) {
                    const std::uint64_t token = render_token_.load();
                    QMetaObject::invokeMethod(
                        this,
                        [this, token] {
                            if (token == follow_token_ && render_swaps_ > 0) {
                                followRendered(presentedFollowed());
                            }
                        },
                        Qt::QueuedConnection);
                }
            },
            Qt::DirectConnection);
    }
    render_swaps_ = 1;
    render_armed_.store(true);
    render_wait_.start(kRenderWaitMs);
    window->update();
}

void ProjectViewModel::followRendered(bool drawn) {
    if (follow_file_.empty()) {
        return;
    }
    const std::string file = std::move(follow_file_);
    const std::uint64_t token = follow_token_;
    follow_file_.clear();
    follow_index_ = -1;
    follow_token_ = 0;
    follow_generation_ = 0;
    follow_selection_ = false;
    render_swaps_ = -1;
    render_armed_.store(false);
    render_synced_.store(false);
    render_wait_.stop();
    if (fit_ != nullptr) {
        fit_->followRendered(token, file, drawn);
    }
}

bool ProjectViewModel::scanProcessed() const {
    // A scan ran when a file has a row or was skipped: an all-skipped scan has results to describe too.
    return scan_session_ != nullptr && scan_session_->index().fitted + scan_session_->index().skipped > 0;
}

void ProjectViewModel::settleScan() {
    if (scan_session_ != nullptr) {
        scan_session_->reindex(*project_);
    }
}

bool ProjectViewModel::scanEnded(edi::FitStatus status, double seconds, const QString& projection_refusal) {
    if (scan_session_ == nullptr) {
        if (!projection_refusal.isEmpty()) fit_->showScanRefused(projection_refusal, {}, seconds);
        return false;
    }
    scan_session_->endRun();
    readWaitingView();
    // What the engine warned of during the scan (parameters it leaves undetermined, among others), once each, as a
    // single fit's are at its end: a scan ends here and never through FitViewModel::finished.
    tellEngineWarnings();
    settleTemplateRows();  // the template file's saved rows, held while the scan ran
    // The run's provenance: the template it fitted from, its time and outcome, kept beside the results.
    const QString final_outcome = status == edi::FitStatus::ERROR       ? QStringLiteral("failed")
                                  : status == edi::FitStatus::CANCELLED ? QStringLiteral("stopped")
                                                                        : QString();
    // A Continue: the total time adds this run's to the earlier ones' (unknown if theirs is), and rows from another
    // template than this run's leave the scan mixed (out of date) until Reset fits and a complete run replace them.
    ScanSession::Run provenance{run_identity_, seconds, final_outcome, false};
    if (previous_run_) {
        provenance.seconds = previous_run_->seconds >= 0.0 ? previous_run_->seconds + seconds : -1.0;
        provenance.mixed = previous_run_->mixed || previous_run_->invalid || previous_run_->identity != run_identity_;
    }
    previous_run_.reset();
    // A run that reached its end without a row skipped every dataset it had.
    const bool finished = final_outcome.isEmpty() && runWroteFiles().value_or(false);
    const bool wrote = runChangedFiles(finished);
    // Rows of an earlier run keep its time, outcome and template until this run takes a dataset
    // itself.
    const bool took = wrote && (run_took_row_ || finished);
    if (!wrote && run_note_ && !runWroteFiles()) {
        holdUnreadRun(provenance);
        if (retired_) return false;
    } else if (!wrote) {
        run_note_.reset();  // it wrote nothing, so the project and the record of the run before stay as they were
        if (cleared_for_run_) {
            returnResults();
            if (retired_) return false;
            (void)scan_session_->reindex(*project_);
        }
    } else {
        if (took) {
            if (const QString refusal = scan_session_->writeRun(*project_, provenance);
                !refusal.isEmpty())
                setLastError(refusal);
        }
        setModified(true, true);
    }
    if (!scan_session_->index().error.empty()) {
        // The results did not read whole: the datasets, the evolution and the counts stay as last accepted, and the
        // refusal is the state shown until a full read succeeds.
        fit_->showScanRefused(QString::fromStdString(scan_session_->index().error), final_outcome, provenance.seconds);
        return false;
    }
    if (!projection_refusal.isEmpty()) {
        fit_->showScanRefused(projection_refusal, {}, provenance.seconds);
        if (!retired_) syncOutOfDate();
        return false;
    }
    // A run that took no dataset still says how it ended.
    unwritten_outcome_ = took ? std::nullopt : std::optional(final_outcome);
    showScanResults();
    if (retired_) return false;
    report_->refresh();
    return !retired_;
}

void ProjectViewModel::setAdjusting(bool adjusting) {
    if (adjusting == adjusting_) {
        return;
    }
    adjusting_ = adjusting;
    // Released after a drag: everything the steps left runs once, now, before the charts draw their full view
    // (edi ADR-0070). A calculation still running publishes its part when it arrives.
    if (!adjusting && std::exchange(adjusted_, false) && !retired_) {
        const PublicationScope publication(*this);
        const QPointer<ProjectViewModel> self(this);
        const bool moved = modified_held_;  // else a calculation came while the slider was held, and the user changed nothing
        closeDragUndo();
        try {
            syncUndo();
            if (retired_) return;
            completeSymmetry();
            settleHeld();
            if (retired_) return;
            if (preview_->busy()) {
                // The calculation still running carries the release: when it arrives, the edit's publication and its
                // own run as one (published).
                release_owed_ = true;
            } else {
                // The edit's publication and the calculation's, as one: the fields, the texts and the report once.
                release_owed_ = false;
                releasing_ = true;
                released_registry_ = false;
                released_texts_due_ = false;
                {
                    const auto released = qScopeGuard([self] { if (self) self->releasing_ = false; });
                    publish(false);
                    if (retired_) return;
                    published(adjust_result_);
                    if (retired_) return;
                }
                if (std::exchange(released_texts_due_, false)) refreshTextsAndReport();
                if (retired_) return;
            }
            if (moved) notifyProjectEdited();
            if (retired_) return;
        } catch (...) {
            // The drag's values and its Undo step stand; what follows them could not be shown.
            if (self) holdPublicationFailure(tr("The edit was applied, but its presentation could not be completed.\nUndo or reopen the project before further changes."));
            return;
        }
    }
    for (ExperimentViewModel* experiment : experiment_models_) {
        experiment->setAdjusting(adjusting);
    }
    emit adjustingChanged();
}

void ProjectViewModel::scanCaughtUp() {
    // The last pattern drawn was the newest dataset's, its row read as it was applied: nothing to show again.
    if (scan_session_ == nullptr || !scan_session_->index().error.empty() ||
        (projected_dataset_ == current_dataset_ && view_applied_ == view_request_)) {
        return;
    }
    viewDataset(std::max(0, current_dataset_), true);
}

void ProjectViewModel::removeStructure(int index) {
    if (index < 0 || index >= structure_models_.size()) {
        return;
    }
    edi::Project& project = *project_;
    // The experiments that link the structure lose the link (and any texture row for it) in the same step.
    const std::string name = project.structures[static_cast<std::size_t>(index)]->name.value();
    const std::string spelled = name.empty() ? std::string("structure") : name;
    QStringList linking;
    for (const auto& experiment : project.experiments) {
        for (const auto& link : experiment->linked_structures) {
            const std::string id = link->structure_id.value();
            // A link switched off takes no part in the calculation, so losing it needs no note.
            if (link->enabled.get() && (id.empty() ? std::string("structure") : id) == spelled) {
                linking.append(QString::fromStdString(experiment->name));
            }
        }
    }
    const StepRecorder step(*this, edi::Footprint::document());
    const QString error = apply(edi::Edit::remove_structure(project, static_cast<std::size_t>(index)), true);
    if (!error.isEmpty()) {
        announceRefused(error);
        return;
    }
    syncUndo();
    if (!linking.isEmpty()) {
        emit information(tr("Structure '%1' removed, with its link from %n experiment(s): %2", nullptr,
                            static_cast<int>(linking.size()))
                             .arg(QString::fromStdString(name), linking.join(QStringLiteral(", "))));
    }
    qCInfo(lcApp, "structure removed");
}

int ProjectViewModel::structureIndex(const QString& name) const {
    const std::string wanted = name.toStdString();
    for (std::size_t i = 0; i < project_->structures.size(); ++i) {
        if (project_->structures[i]->name == wanted) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

QList<ExperimentViewModel*> ProjectViewModel::singleCrystalExperiments() const {
    const bool all = experiment_models_.size() > 1 &&
                     std::all_of(experiment_models_.begin(), experiment_models_.end(), [](const ExperimentViewModel* model) {
                         return model->sampleForm() == ExperimentViewModel::SingleCrystal;
                     });
    return all ? experiment_models_ : QList<ExperimentViewModel*>{};
}

QQmlListProperty<ExperimentViewModel> ProjectViewModel::singleCrystalExperimentList() {
    // Read-only, from the rule above at every read.
    return {this, nullptr,
            [](QQmlListProperty<ExperimentViewModel>* list) -> qsizetype {
                return static_cast<ProjectViewModel*>(list->object)->singleCrystalExperiments().size();
            },
            [](QQmlListProperty<ExperimentViewModel>* list, qsizetype index) -> ExperimentViewModel* {
                return static_cast<ProjectViewModel*>(list->object)->singleCrystalExperiments().value(index);
            }};
}

bool ProjectViewModel::scanRefitsDatasets() const {
    // As the fit itself decides: a start edited on a fitted dataset, or one of a fixed parameter the results have no
    // column for yet, fits every dataset anew; a joint fit of the scan always does.
    const edi::Project& scan = scanTemplateOrModel();
    if (edi::fit_kind(scan) == "parametric") return true;
    if (scan_session_ == nullptr || scan.sequential_fit.starts.empty()) return false;
    edi::Project held(scan);
    const std::vector<edi::NamedSlot> slots_of = edi::named_slots(held);
    const std::vector<std::string>& files = scan_session_->datasets().files;
    return std::ranges::any_of(scan.sequential_fit.starts, [&](const auto& start) {
        const auto file = std::ranges::find(files, start->point.value());
        // By the index, whose files are checked first (refuseChangedResults): a row read here could be a newer file's.
        const auto& rows = scan_session_->index().rows;
        const auto at = static_cast<std::size_t>(file - files.begin());
        if (at < rows.size() && rows[at].offset >= 0) return true;
        const std::string& name = start->parameter_unique_name.value();
        const auto& inputs = scan_session_->index().inputs;
        if (std::ranges::any_of(inputs, [&](const auto& input) { return input.name == name; })) return false;
        return std::ranges::any_of(slots_of, [&](const edi::NamedSlot& slot) {
            return slot.unique_name == name && !slot.parameter->free.get();
        });
    });
}

bool ProjectViewModel::asksOneWay() const {
    return isSignalConnected(QMetaMethod::fromSignal(&ProjectViewModel::oneWayAsked));
}

bool ProjectViewModel::agreedOneWay(OneWayAsk ask) {
    // Every removal and replacement of data asks here, so none is offered while a shown fit holds the project.
    if (heldForShownFit()) return false;
    if (!asksOneWay()) return true;
    QByteArray target = ask.target();
    if (const auto agreed = std::exchange(one_way_agreed_, std::nullopt);
        agreed && agreed->name == ask.name && agreed->target == target)
        return true;
    const int question = ++one_way_question_;
    const QString name = ask.name;
    const QString title = ask.title;
    const QString consequence = ask.consequence;
    one_way_asked_.emplace(question, std::pair{std::move(ask), std::move(target)});
    emit oneWayAsked(question, name, title, consequence);
    return false;
}

void ProjectViewModel::answerOneWay(int question, bool yes) {
    const PublicationScope publication(*this);
    const auto found = one_way_asked_.find(question);
    if (retired_ || found == one_way_asked_.end()) return;
    const auto [ask, target] = std::move(found->second);
    one_way_asked_.erase(found);
    if (!yes) {
        if (ask.declined) ask.declined();
        return;
    }
    // Asked before a shown fit began, and answered during it.
    if (!takesChanges()) {
        if (ask.declined) ask.declined();
        return;
    }
    const QPointer<ProjectViewModel> self(this);
    one_way_agreed_ = OneWayAnswer{ask.name, target};
    ask.proceed();
    if (self) one_way_agreed_.reset();
}

QByteArray ProjectViewModel::measuredTarget(const std::vector<std::size_t>& blocks) const {
    QByteArray target;
    for (const std::size_t block : blocks) {
        if (block >= project_->experiments.size()) continue;
        const edi::ExperimentBase& held = *project_->experiments[block];
        target += QByteArray::number(static_cast<qulonglong>(held.entity.value())) + ' ' +
                  QByteArray::fromStdString(edi::columns_digest(edi::measured_columns(held))) + '\n';
    }
    return target;
}

QByteArray ProjectViewModel::resultsTarget() const {
    QByteArray note;
    if (scan_session_ != nullptr) (void)scan_session_->noteFiles(*project_, note);
    return note;
}

void ProjectViewModel::tellRemovedNames(const edi::Edit& change) {
    const edi::RemovedNames* const gone = change.removed_names();
    if (gone == nullptr || gone->empty()) return;
    const QString names = QString::fromStdString(gone->text());
    if (std::exchange(told_removed_names_, {}) == names) return;
    const QString told = tr("Removed with it: %1.").arg(names);
    if (recording_ != nullptr) recording_->keepRemovedNames(told);
    emit information(told);
}

bool ProjectViewModel::mayRemove(const std::vector<std::size_t>& blocks, bool dataset, std::function<void()> retry) {
    told_removed_names_.clear();
    if (!blocksHoldMeasuredData(blocks)) return true;
    const auto names = [this, blocks] {
        return QString::fromStdString(edi::names_of_experiments(*project_, blocks).text());
    };
    const QString going = names();
    const bool agreed = agreedOneWay({dataset ? QStringLiteral("datasets.removeData") : QStringLiteral("experiments.removeData"),
                         dataset ? tr("Remove the dataset") : tr("Remove the experiment"),
                         going.isEmpty() ? tr("Its measured data are removed with it.")
                                         : tr("Its measured data are removed with it, and so are %1.").arg(going),
                         [this, blocks, names] { return measuredTarget(blocks) + names().toUtf8(); },
                         std::move(retry), {}});
    if (agreed && asksOneWay()) told_removed_names_ = going;
    return agreed;
}

bool ProjectViewModel::losesData(const ExperimentViewModel* experiment) const {
    return project_->sequential_fit.declared() || holdsMeasuredData(experiment);
}

ProjectViewModel::OneWayAsk ProjectViewModel::replacingAsk(ExperimentViewModel* experiment,
                                                               std::function<void()> proceed) {
    const bool scan = project_->sequential_fit.declared();
    const QPointer<ExperimentViewModel> target(experiment);
    return {scan ? QStringLiteral("datasets.replaceScan") : QStringLiteral("datasets.replaceData"),
            scan ? tr("Replace the scan") : tr("Replace measured data"),
            scan ? tr("This project is a scan. Loading measured data replaces its scan.")
                 : tr("Loading measured data replaces the data of this experiment."),
            [this, target, scan] {
                if (scan) return QByteArray::fromStdString(project_->sequential_fit.data_dir) + '\n' + resultsTarget();
                const int at = target ? static_cast<int>(experiment_models_.indexOf(target)) : -1;
                return at < 0 ? QByteArray() : measuredTarget({static_cast<std::size_t>(at)});
            },
            std::move(proceed), {}};
}

void ProjectViewModel::askReplacing(ExperimentViewModel* experiment, const QJSValue& proceed) {
    replacing_agreed_.reset();
    if (!takesChanges()) return;
    const auto go = [proceed] {
        if (proceed.isCallable()) (void)proceed.call();
    };
    if (!losesData(experiment)) return go();
    OneWayAsk ask = replacingAsk(experiment, {});
    // Agreed for the data as they were asked about: a load over others asks again.
    ask.proceed = [this, asked = ask.target(), go] {
        replacing_agreed_ = asked;
        go();
    };
    if (agreedOneWay(ask)) ask.proceed();
}

bool ProjectViewModel::mayReplace(ExperimentViewModel* experiment, bool joining, const QList<QUrl>& files,
                                  std::function<void()> retry) {
    if (loading_new_ > 0) return true;  // the new experiment holds nothing to replace
    // A project that is no scan takes the data beside what it has when it joins it.
    if (widget_file_input_ || !losesData(experiment) || (joining && !project_->sequential_fit.declared())) return true;
    // cppcheck-suppress unusedVariable ; the browser's copies of the files stay while it is held
    OneWayAsk ask = replacingAsk(experiment, {});
    // An answer is for one load, whose entries may each ask: the first of them takes it for the rest (LoadEntry).
    const QByteArray asked = ask.target();
    if (assistant_edit_ == 0 && replacing_agreed_) replacing_used_ = std::exchange(replacing_agreed_, std::nullopt);
    if (replacing_used_ && *replacing_used_ == asked) return true;
    ask.proceed = [this, asked, held = WebFiles::heldBy(files), retry = std::move(retry)] {
        const LoadEntry entry(*this);
        replacing_used_ = asked;
        retry();
    };
    return agreedOneWay(std::move(ask));
}

void ProjectViewModel::removeExperiment(int index) {
    if (index < 0 || index >= experiment_models_.size()) return;
    if (mayRemove({static_cast<std::size_t>(index)}, false, [this, index] { removeExperiment(index); }))
        eraseExperiment(index);
}

void ProjectViewModel::eraseExperiment(int index) {
    if (index < 0 || index >= experiment_models_.size()) {
        return;
    }
    edi::Project& project = *project_;
    if (const QString refusal = apply(edi::Edit::erase_experiment(project, static_cast<std::size_t>(index)), true);
        !refusal.isEmpty()) {
        announceRefused(refusal);
        return;
    }
    qCInfo(lcApp, "experiment removed");
}

bool ProjectViewModel::holdsMeasuredData(const ExperimentViewModel* experiment) const {
    const edi::ExperimentBase* held = experiment == nullptr ? nullptr : experiment->experiment();
    return held != nullptr && !held->calculation_only && (held->data || held->reflections);
}

bool ProjectViewModel::groupHoldsMeasuredData(int group) const {
    return group >= 0 && group < static_cast<int>(groups_.size()) &&
           blocksHoldMeasuredData(groups_[static_cast<std::size_t>(group)].blocks);
}

bool ProjectViewModel::datasetHoldsMeasuredData(int row) const {
    const auto* group = selectedExperimentGroup();
    return group != nullptr && row >= 0 && row < static_cast<int>(group->datasets.size()) &&
           blocksHoldMeasuredData(group->datasets[static_cast<std::size_t>(row)].blocks);
}

bool ProjectViewModel::blocksHoldMeasuredData(const std::vector<std::size_t>& blocks) const {
    return std::any_of(blocks.begin(), blocks.end(), [this](std::size_t block) {
        if (block >= project_->experiments.size()) return false;
        const edi::ExperimentBase& held = *project_->experiments[block];
        return !held.calculation_only && (held.data || held.reflections);
    });
}

void ProjectViewModel::removeExperimentGroup(int group) {
    if (scan_ || group < 0 || group >= static_cast<int>(groups_.size())) return;
    const std::vector<std::size_t> blocks = groups_[static_cast<std::size_t>(group)].blocks;
    if (mayRemove(blocks, false, [this, group] { removeExperimentGroup(group); })) removeExperimentBlocks(blocks);
}

void ProjectViewModel::removeDataset(int row) {
    const auto* group = selectedExperimentGroup();
    if (group == nullptr || row < 0 || row >= static_cast<int>(group->datasets.size())) return;
    const std::vector<std::size_t> blocks = group->datasets[static_cast<std::size_t>(row)].blocks;
    if (mayRemove(blocks, true, [this, row] { removeDataset(row); })) removeExperimentBlocks(blocks);
}

void ProjectViewModel::removeExperimentBlocks(const std::vector<std::size_t>& members) {
    if (members.size() == 1) {
        eraseExperiment(static_cast<int>(members.front()));
        return;
    }
    // Every dataset of the experiment in one edit.
    edi::Project& project = *project_;
    std::vector<const edi::ExperimentBase*> gone;
    for (const std::size_t dataset : members)
        if (dataset < project.experiments.size()) gone.push_back(project.experiments[dataset].get());
    if (const QString refusal = apply(edi::Edit::erase_experiments(project, std::move(gone)), true); !refusal.isEmpty()) {
        announceRefused(refusal);
        return;
    }
    qCInfo(lcApp, "experiment removed with its datasets");
}

void ProjectViewModel::pinTimestamps(const QString& timestamp) {
    // A demo seam, not an edit: the modified state stays as it was.
    const bool modified = modified_;
    edi::Project& project = *project_;
    apply(edi::Edit::timestamps(project, timestamp.toStdString()), false);
    setModified(modified, true);
}

void ProjectViewModel::captureWidgetEditProof(WidgetEditProof& proof,const edi::Edit::AppliedResult& applied) noexcept {
    try {
        proof.after.reset();
        if(!applied.editor_before || !applied.editor_after || proof.before.edits!=applied.editor_before ||
            proof.before.edits_at!=applied.editor_before_epoch)return;
        auto after=edi::work_stamps(*project_);
        // Match the exact identity recorded by this editor application before
        // trace/publication. Global Epoch allocation has no dense +1 meaning.
        if(after.edits==applied.editor_after && after.edits_at==applied.editor_after_epoch)
            proof.after=std::move(after);
    }catch(...) {} // Actual applied/published outcome remains factual if capture fails.
}
std::shared_ptr<ProjectViewModel::WidgetRelationInput> ProjectViewModel::prepareWidgetRelations(const ProjectEditor::RelationAction& action) {
    if (const QString refusal = editReadinessRefusal(false); !refusal.isEmpty()) throw std::runtime_error(refusal.toStdString());
    auto input = std::make_shared<WidgetRelationInput>();
    input->expected = action;
    input->proof.before=edi::work_stamps(*project_);
    input->outcome.message = tr("The original relation control did not commit");
    widget_relation_input_ = input;
    return input;
}
void ProjectViewModel::finishWidgetRelations(const std::shared_ptr<WidgetRelationInput>& input) noexcept {
    if (widget_relation_input_ == input) widget_relation_input_.reset();
}
QString ProjectViewModel::apply_relation_control(const edi::Edit& change, const ProjectEditor::RelationAction& action) {
    const PublicationScope publication(*this);
    const auto input = widget_relation_input_;
    if (!input) return apply_relation_edit(change);
    if (input->consumed || input->expected.kind != action.kind || input->expected.row != action.row ||
        input->expected.text != action.text || input->expected.enabled != action.enabled || input->expected.expression != action.expression)
        return tr("A different relation control cannot enter the original native event");
    input->consumed = true;
    const QPointer<ProjectViewModel> self(this);
    const bool previous = widget_input_executing_;
    widget_input_executing_ = true;
    const auto release = qScopeGuard([self, previous] { if (self) self->widget_input_executing_ = previous; });
    input->outcome = applyRecordedEdit(change, true);
    if(self && !retired_ && widget_relation_input_==input && input->outcome.applied && input->outcome.published)
        captureWidgetEditProof(input->proof,input->applied_result);
    return input->outcome.applied ? QString{} : input->outcome.message;
}

std::shared_ptr<ProjectViewModel::WidgetParameterInput> ProjectViewModel::prepareWidgetValue(const edi::Parameter& parameter, double value) {
    if (const QString pending = editReadinessRefusal(false); !pending.isEmpty()) throw std::runtime_error(pending.toStdString());
    auto input = std::make_shared<WidgetParameterInput>();
    input->field = WidgetParameterInput::Field::Value; input->parameter = &parameter; input->value = value;
    input->outcome.message = tr("The visible parameter input was not committed");
    widget_input_ = input;
    return input;
}
std::shared_ptr<ProjectViewModel::WidgetParameterInput> ProjectViewModel::prepareWidgetFree(const edi::Parameter& parameter, bool free) {
    if (const QString pending = editReadinessRefusal(false); !pending.isEmpty()) throw std::runtime_error(pending.toStdString());
    auto input = std::make_shared<WidgetParameterInput>();
    input->field = WidgetParameterInput::Field::Free; input->parameter = &parameter; input->free = free;
    input->outcome.message = tr("The visible free-flag input was not committed");
    widget_input_ = input;
    return input;
}
std::shared_ptr<ProjectViewModel::WidgetParameterInput> ProjectViewModel::prepareWidgetFreeGroup(std::vector<const edi::Parameter*> members, bool free) {
    if (const QString pending=editReadinessRefusal(false);!pending.isEmpty())throw std::runtime_error(pending.toStdString());
    if(members.empty())throw std::invalid_argument("The original free-header set is empty");
    for(const auto* member:members) {
        const auto* item=registry_->find(member);
        if(!item || (free && (!item->isFittable() || !item->isRefinable())) || std::count(members.begin(),members.end(),member)!=1)
            throw std::invalid_argument("The original free-header member changed");
    }
    auto input=std::make_shared<WidgetParameterInput>();input->field=WidgetParameterInput::Field::FreeGroup;
    input->members=std::move(members);input->free=free;input->outcome.message=tr("The original free-header action did not commit");
    widget_input_=input;return input;
}
void ProjectViewModel::finishWidgetInput(const std::shared_ptr<WidgetParameterInput>& input) noexcept {
    if (widget_input_ == input) widget_input_.reset(); // Never detach a replacement input.
}
std::optional<ProjectViewModel::ShownPoint> ProjectViewModel::shownPoint() const {
    // While a scan has results, a value edit is the shown point's start for the next Fit.
    if (!scan_ || !scan_template_ || scan_session_ == nullptr || !scanProcessed() || current_dataset_ < 0) {
        return std::nullopt;
    }
    const std::vector<std::string>& files = scan_session_->datasets().files;
    if (current_dataset_ >= static_cast<int>(files.size())) return std::nullopt;
    return ShownPoint{files[static_cast<std::size_t>(current_dataset_)]};
}

void ProjectViewModel::announceUnfittedEdits() {
    const auto pending = static_cast<int>(project_->sequential_fit.starts.size());
    if (pending == 1) emit information(tr("1 edit not yet fitted will not be kept"));
    if (pending > 1) emit information(tr("%1 edits not yet fitted will not be kept").arg(pending));
}

void ProjectViewModel::dropUsedStarts(const std::vector<std::uint64_t>& used) {
    const std::set<std::uint64_t> gone(used.begin(), used.end());
    const auto drop = [&gone](edi::ItemVec<edi::ParametricFitStart>& starts) {
        bool changed = false;
        for (std::size_t i = starts.size(); i-- > 0;) {
            if (gone.contains(starts[i]->serial)) {
                starts.erase_at(i);
                changed = true;
            }
        }
        return changed;
    };
    bool changed = drop(project_->sequential_fit.starts);
    if (scan_template_ && drop(scan_template_->sequential_fit.starts)) {
        changed = true;
        identityMemoFor(&*scan_template_).reset();
        template_snapshot_.reset();
    }
    // A scan run that has written is an edit already, and these go with it.
    if (changed) setModified(true, fit_ != nullptr && fit_->scanning() && !run_note_);
}

edi::Edit ProjectViewModel::valueEdit(edi::Parameter& parameter, double value, const std::string& text) {
    if (const std::optional<ShownPoint> point = shownPoint()) {
        const std::vector<edi::NamedParameter> named = edi::named_parameters(*project_);
        // A shared parameter's start is the series' one start, under its group's listed name.
        const bool shared = edi::parametric_shared(*project_, parameter);
        const edi::Parameter* named_by = shared ? edi::shared_listed(*project_, parameter) : &parameter;
        for (const edi::NamedParameter& each : named) {
            if (each.parameter != named_by) continue;
            return edi::Edit::point_start(*project_, parameter, point->point, each.unique_name, value, shared, text);
        }
    }
    // No results: the value is the template's, through write_values (a group of one when not shared).
    return edi::Edit::group_value(*project_, parameter, value, text);
}

QString ProjectViewModel::assign_parameter_value(edi::Parameter& parameter, double value, const std::string& text) {
    if (const auto refusal = value_refusal(parameter); !refusal.isEmpty()) return refusal;
    // The X-ray pair as this value leaves it in every experiment it reaches (a shared group), refused as loading the
    // saved file would refuse it (edi ADR-0126). The edit's own write_values checks the same writes again.
    edi::ValueWrites writes;
    for (const edi::Parameter* member : edi::shared_group(*project_, parameter)) writes.emplace_back(member, value);
    if (const std::string pair = edi::value_write_refusal(project_.get(), writes); !pair.empty()) {
        const QString refusal = QString::fromStdString(pair);
        if (!retired_) setLastError(refusal);
        return refusal;
    }
    const PublicationScope publication(*this);
    const auto input = widget_input_;
    if (!input) {
        QString pending = fit_ != nullptr && fit_->running() && !(applying_view_ && fit_->scanning())
            ? tr("The project cannot be edited while a fit is running") : editReadinessRefusal(false);
        if (!pending.isEmpty()) {
            if (!retired_) setLastError(pending);
            return pending;
        }
        // Equal values outside the admissible range must still reach the original refusal; confirming a start value
        // nobody set yet (Parameter::placeholder, edi ADR-0126) is a write, whatever the number, and so is the same
        // number typed in other digits.
        if (parameter.value.get() == value && !parameter.placeholder && (text.empty() || text == parameter.given) && (!parameter.spec ||
            !(value < parameter.spec->range.min || value > parameter.spec->range.max))) return {};
        if (const QString refusal = wavelengthRefusal(parameter, value); !refusal.isEmpty()) {
            if (!retired_) setLastError(refusal);
            return refusal;
        }
        const EditOutcome result = applyRecordedEdit(valueEdit(parameter, value, text), false);
        if (!retired_ && !result.applied) setLastError(result.message);
        return result.applied ? QString{} : result.message;
    }
    if (input->consumed || input->parameter != &parameter || input->field != WidgetParameterInput::Field::Value || input->value != value)
        return tr("A different parameter input cannot enter the current native event");
    input->consumed = true;
    if (const QString refusal = wavelengthRefusal(parameter, value); !refusal.isEmpty()) {
        input->outcome = EditOutcome{false, false, refusal};
        return refusal;
    }
    // Each value set together is checked as the one of the field, before any is written.
    std::vector<std::pair<edi::Parameter*, double>> fields;
    for (const auto& [member, to] : input->together) {
        const auto entries = edi::parameter_entries(*project_);
        const auto found = std::ranges::find(entries, member, &edi::ParameterEntry::parameter);
        QString refusal = found == entries.end() ? tr("A parameter Auto fit sets is no longer in the project") : value_refusal(*member);
        if (refusal.isEmpty()) refusal = wavelengthRefusal(*member, to);
        if (!refusal.isEmpty()) {
            input->outcome = EditOutcome{false, false, refusal};
            return refusal;
        }
        for (edi::Parameter* copy : edi::shared_group(*project_, *found->parameter)) fields.emplace_back(copy, to);
    }
    widget_input_executing_ = true;
    const QPointer<ProjectViewModel> self(this);
    const auto release = qScopeGuard([self] { if (self) self->widget_input_executing_ = false; });
    input->outcome = applyRecordedEdit(fields.empty() ? valueEdit(parameter, value, text) : edi::Edit::values(fields, project_.get()), false);
    return input->outcome.applied ? QString{} : input->outcome.message;
}

QString ProjectViewModel::wavelengthRefusal(const edi::Parameter& parameter, double value) const {
    // The write itself refuses a first wavelength of 0 or below (check_enterable). The second is 0 where there is none,
    // which changes the lists too, so it is asked about as any other value.
    const bool second = parameter.spec == &edi::spec::instrument_wavelength_2;
    if ((parameter.spec != &edi::spec::instrument_wavelength && !second) || !std::isfinite(value)) return {};
    if (!(value > 0.0) && !(second && value == 0.0)) return {};
    const std::string refusal = edi::wavelength_refusal(*project_, parameter, value);
    if (refusal.empty()) return {};
    QString text = QString::fromStdString(refusal);
    text[0] = text[0].toUpper();
    return text;
}
QString ProjectViewModel::assign_parameter_free(edi::Parameter& parameter, bool free) {
    if (const auto refusal = free_refusal(); !refusal.isEmpty()) return refusal;
    const PublicationScope publication(*this);
    const QPointer<ProjectViewModel> marked(this);
    free_flag_edit_ = true;
    const auto unmark = qScopeGuard([marked] { if (marked) marked->free_flag_edit_ = false; });
    const auto input = widget_input_;
    if (!input) {
        QString pending = fit_ != nullptr && fit_->running() && !(applying_view_ && fit_->scanning())
            ? tr("The project cannot be edited while a fit is running") : editReadinessRefusal(false);
        if (!pending.isEmpty()) {
            if (!retired_) setLastError(pending);
            return pending;
        }
        if (parameter.free.get() == free) return {};
        const EditOutcome result = applyRecordedEdit(edi::Edit::group_free(*project_, parameter, free), false);
        if (!retired_ && !result.applied) setLastError(result.message);
        return result.applied ? QString{} : result.message;
    }
    if (input->consumed || input->parameter != &parameter || input->field != WidgetParameterInput::Field::Free || input->free != free)
        return tr("A different free-flag input cannot enter the current native event");
    input->consumed = true;
    widget_input_executing_ = true;
    const QPointer<ProjectViewModel> self(this);
    const auto release = qScopeGuard([self] { if (self) self->widget_input_executing_ = false; });
    input->outcome = applyRecordedEdit(edi::Edit::group_free(*project_, parameter, free), false);
    return input->outcome.applied ? QString{} : input->outcome.message;
}

bool ProjectViewModel::parameter_shared(const edi::Parameter& parameter) const {
    if (shared_marks_) return shared_marks_->contains(&parameter);
    return edi::parametric_shared(*project_, parameter);
}

const edi::Parameter* ProjectViewModel::parameter_shared_leader(const edi::Parameter& parameter) const {
    if (shared_marks_) {
        const auto found = shared_marks_->find(&parameter);
        return found != shared_marks_->end() ? found->second.leader : nullptr;
    }
    return edi::shared_leader(*project_, parameter);
}

int ProjectViewModel::parameter_share_count(const edi::Parameter& parameter) const {
    std::size_t copies = 0;
    if (shared_marks_) {
        const auto found = shared_marks_->find(&parameter);
        if (found == shared_marks_->end()) return 0;
        copies = found->second.copies;
    } else {
        if (!edi::parametric_shared(*project_, parameter)) return 0;
        // shared_group only lists the copies; nothing is written.
        copies = edi::shared_group(const_cast<edi::Project&>(*project_), const_cast<edi::Parameter&>(parameter)).size();
    }
    // A scan's shared value is one value for every dataset of the scan.
    if (copies <= 1 && scan_session_ != nullptr) return static_cast<int>(scan_session_->datasets().files.size());
    return static_cast<int>(copies);
}

QString ProjectViewModel::parameter_share_refusal(const edi::Parameter& parameter) const {
    if (share_refusals_) {
        const auto found = share_refusals_->find(&parameter);
        return found != share_refusals_->end() ? QString::fromStdString(found->second)
                                               : tr("only a parameter a fit can vary can be shared");
    }
    return QString::fromStdString(edi::share_refusal(*project_, parameter));
}

QString ProjectViewModel::assign_parameter_shared(edi::Parameter& parameter, bool shared) {
    if (const auto refusal = free_refusal(); !refusal.isEmpty()) return refusal;
    const PublicationScope publication(*this);
    if (edi::parametric_shared(*project_, parameter) == shared) return {};
    QString pending = fit_ != nullptr && fit_->running() ? tr("The project cannot be edited while a fit is running")
                                                         : editReadinessRefusal(false);
    if (!pending.isEmpty()) {
        if (!retired_) setLastError(pending);
        return pending;
    }
    // The same write as the bulk Shared action (ADR-0116 decision 13): while the scan has results, a newly shared group
    // takes the clicked copy's value as the series' one start.
    std::vector<std::string> names;
    for (const edi::NamedSlot& slot : edi::named_slots(*project_)) {
        if (slot.parameter == &parameter) names.push_back(slot.unique_name);
    }
    if (names.empty()) return tr("Only a parameter of the project can be shared");
    std::optional<std::string> at;
    if (const std::optional<ShownPoint> point = shownPoint()) at.emplace(point->point);
    const EditOutcome result =
        applyRecordedEdit(edi::Edit::parameters_shared(*project_, std::move(names), shared, std::move(at)), false);
    if (!retired_ && !result.applied) setLastError(result.message);
    return result.applied ? QString{} : result.message;
}

QString ProjectViewModel::apply(const edi::Edit& change, bool structural) {
    const PublicationScope publication(*this);
    const EditOutcome result = applyEdit(change, structural);
    if (!retired_ && !result.applied) setLastError(result.message);
    return result.applied ? QString{} : result.message;
}

QString ProjectViewModel::apply_undoable(const edi::Edit& change, const std::function<void(edi::Project&)>& to_template) {
    const QPointer<ProjectViewModel> self(this);
    const StepRecorder step(*this, change.footprint());
    template_change_ = to_template;
    const auto changed = qScopeGuard([self] {
        if (self) self->template_change_ = nullptr;
    });
    QString error = apply(change, true);
    if (!self || retired_ || !error.isEmpty()) return error;
    syncUndo();
    return {};
}

QString ProjectViewModel::apply_mode_edit(const edi::Edit& change, const QStringList& families) {
    const PublicationScope publication(*this);
    const QPointer<ProjectViewModel> self(this);
    if (const QString pending = userEditRefusal(change); !pending.isEmpty()) return pending;
    const auto warning =
        tr("The mode edit was applied and Undo retained, but its presentation was incomplete");
    const StepRecorder step(*this, change.footprint());
    EditOutcome result = applyEdit(change, true);
    if (!self || retired_) return result.applied ? QString{} : result.message;
    const bool publishing_before = std::exchange(editing_, true);
    const auto release = qScopeGuard([self, publishing_before] {
        if (self) self->editing_ = publishing_before;
    });
    try {
        syncUndo();
    } catch (...) {
        if (!result.applied) throw;
        holdPublicationFailure(warning);
    }
    if (self && !retired_ && result.applied && !families.isEmpty()) {
        emit information(tr("Mode families changed (%1). Their previous fit starts and relations were discarded. "
                            "Fit Undo can still restore other parameters.").arg(families.join(QStringLiteral(", "))));
    }
    return result.applied ? QString{} : result.message;
}

void ProjectViewModel::announce_mode_reference_change(const QStringList& families) {
    if (!retired_ && !families.isEmpty()) {
        emit information(tr("The structure changed while these modes were off (%1). "
                            "Their amplitudes now use the edited structure as their reference.")
                             .arg(families.join(QStringLiteral(", "))));
    }
}

bool ProjectViewModel::unsettledDataFull() const {
    // Each keeps the data it replaced until its calculation is accepted: one always may, more within the bounds.
    if (one_ways_.empty()) return false;
    std::size_t held = 0;
    for (const OneWayEdit& each : one_ways_) held += each.earlier.bytes() + edi::History::bytes(each.step);
    return one_ways_.size() >= history_.limits().steps || held > history_.limits().bytes;
}

QString ProjectViewModel::pendingFullRefusal() const {
    return action_from_ == history_.revision() && edit_calculation_ && (history_.pending_full() || unsettledDataFull())
               ? tr("The last changes are still being calculated: try again after that")
               : QString();
}

bool ProjectViewModel::oneWayUndecided() const {
    return (edit_calculation_ || refused_edit_) && !one_ways_.empty() && one_ways_.back().to == history_.revision();
}

namespace {

// The settings of the whole project, which a scan's template has in common with the dataset shown.
void copy_project_settings(edi::Project& to, const edi::Project& from) {
    to.metadata = from.metadata;
    to.fitting_mode = from.fitting_mode;
    to.descent = from.descent;
    to.minimizer_max_iterations = from.minimizer_max_iterations;
    to.minimizer_chi_square_tolerance = from.minimizer_chi_square_tolerance;
    to.minimizer_stop_rules = from.minimizer_stop_rules;
    to.minimizer_shift_tolerance = from.minimizer_shift_tolerance;
    to.minimizer_moments_near_zero = from.minimizer_moments_near_zero;
    to.su_rule = from.su_rule;
    to.report_html = from.report_html;
    to.report_pdf = from.report_pdf;
    to.report_cif = from.report_cif;
    to.report_html_offline = from.report_html_offline;
    to.report_excluded = from.report_excluded;
    to.correlation_threshold = from.correlation_threshold;
    to.pattern_x_axis = from.pattern_x_axis;
    to.evolution_error_bars = from.evolution_error_bars;
    to.evolution_range = from.evolution_range;
    to.sequential_fit.extract = from.sequential_fit.extract;
    to.sequential_fit.parallel_fits = from.sequential_fit.parallel_fits;
    to.sequential_fit.save_patterns = from.sequential_fit.save_patterns;
}

}  // namespace

void ProjectViewModel::refreshBackgroundEstimates(edi::Edit::AppliedResult* applied_result,
                                                  const std::map<std::string, std::vector<double>>& fitted) {
    std::vector<std::pair<std::string, std::string>> reasons;
    const auto due = edi::due_backgrounds(fitted, *project_);
    std::vector<std::string> replaced;  // a fitted background the new estimate took the place of (ADR-0040)
    try {
        edi::Edit::AppliedResult followup;
        preview_->apply(edi::Edit::refresh_background_estimates(*project_, &reasons),nullptr,applied_result?&followup:nullptr);
        if(applied_result && applied_result->editor_after) {
            if(applied_result->editor_after==followup.editor_before && applied_result->editor_after_epoch==followup.editor_before_epoch) {
                applied_result->editor_after=followup.editor_after;applied_result->editor_after_epoch=followup.editor_after_epoch;
            }else applied_result->editor_after.reset(); // An intervening external edit cannot join the original chain.
        }
        replaced = edi::replaced_backgrounds(due, *project_);
    } catch (const std::exception& refusal) {
        emit message(QString::fromUtf8(refusal.what()));
    }
    for (const auto& [name, reason] : reasons) {
        postAutoModelReason(name, reason);
    }
    for (const std::string& name : replaced) emit information(fittedBackgroundReplaced(QString::fromStdString(name)));
}

// The one line for it, whether an edit, a load or opening the project estimated again.
QString ProjectViewModel::fittedBackgroundReplaced(const QString& name, const QString& note) {
    return note.isEmpty() ? tr("%1: the measured data or the estimate settings changed, so the background was "
                               "estimated again and its fitted values were replaced.").arg(name)
                          : tr("%1: the measured data or the estimate settings changed, so the background was "
                               "estimated again and its fitted values were replaced (%2).").arg(name, note);
}

void ProjectViewModel::noteOpenedBackgrounds() {
    const QPointer<ProjectViewModel> self(this);
    for (const std::string& name : std::exchange(replaced_on_opening_, {})) {
        emit information(fittedBackgroundReplaced(QString::fromStdString(name)));
        if (!self) return;
    }
}

void ProjectViewModel::settleAppliedEdit(int load) {
    // A load's publication applied: its copied folder is the project's from here, whatever is announced next
    // (edi ADR-0126, the copy's states).
    if (load != 0) settleApplied(load);
    holdCacheEntries();  // a load or a link edit names other entries now
    if (fit_) fit_->invalidateFitUndo();
}

void ProjectViewModel::templateFollowsEdit(bool structural) {
    if (scan_template_ && applying_setting_) {
        copy_project_settings(*scan_template_, *project_);
        // Written outside the template's own editor: what was made of it before is made again.
        identityMemoFor(&*scan_template_).reset();
        template_snapshot_.reset();
    } else if (scan_template_ && adjusting_ && !structural) {
        // A drag step: the template takes the shown values once, on release (edi ADR-0070).
        template_promotion_held_ = true;
    } else if (scan_template_) {
        promoteShownToTemplate();
    }
    // The results' outdated state follows any change of the template's identity, the minimizer's settings included.
    // A drag step leaves that to the release: the identity serialises the whole project (edi ADR-0070).
    if (adjusting_ && !structural) template_change_held_ = true;
    else markTemplateChanged();
}

ProjectViewModel::EditOutcome ProjectViewModel::writeEdit(const edi::Edit& change, bool structural, bool restoring) {
    const PublicationScope publication(*this);
    EditOutcome result;
    // Own the post-write warning before the write, including if exception formatting fails.
    const QString applied_warning = tr("The edit was applied, but its presentation could not be completed.\nUndo or reopen the project before further changes.");
    result.message = tr("The project edit was refused before changing the model");
    const auto refuse = [&result](const QString& message) {
        result.message = message;
        return result;
    };
    // A user's edit that is refused leaves the assistant's trial as it was.
    const auto trial = qScopeGuard([held = QPointer(this), &result] {
        if (held && !result.applied) held->returnToTrial(std::exchange(held->trial_left_, nullptr));
    });
    // First, so that the reason is the same while a stage of the shown fit calculates and between two of them.
    if (!restoring)
        if (const QString held = holdForShownFit(change); !held.isEmpty()) return refuse(held);
    const bool scan_projection = applying_view_ && fit_ != nullptr && fit_->scanning();
    if (fit_ != nullptr && fit_->running() && !scan_projection)
        return refuse(runningFitRefusal());
    // Reentrancy and an uncertain prior publication are unconditional fences,
    // including while a scan projection is being applied. Only a real Undo may
    // recover the publication fence; dataset readiness remains authoritative.
    if (const QString critical = criticalEditRefusal(restoring, scan_projection); !critical.isEmpty())
        return refuse(critical);
    if (const QString pending = editReadinessRefusal(restoring);
        !applying_view_ && !locating_missing_ && !pending.isEmpty())
        return refuse(pending);
    if (!restoring && !applying_view_)
        if (const QString full = pendingFullRefusal(); !full.isEmpty()) return refuse(full);
    const QPointer<ProjectViewModel> self(this);
    editing_ = true;
    const auto release = qScopeGuard([self] { if (self) self->editing_ = false; });
    // An edit that leaves the aliases or constraints unable to hold (one names an atom a removed or replaced
    // structure no longer has) says so in a popup once; the calculation and the s.u. that need them refuse until
    // the relation is fixed or the edit undone.
    const auto relations = qScopeGuard([self, &result, &change, structural] {
        if (self && structural && result.applied) self->announceBrokenRelations();
        if (self && result.applied) self->tellRemovedNames(change);
    });
    pending_structural_ = structural;
    const auto relation_input = widget_input_executing_ ? widget_relation_input_ : nullptr;
    const auto background_input = widget_input_executing_ ? widget_background_input_ : nullptr;
    const auto parameter_input = widget_input_executing_ ? widget_input_ : nullptr;
    const auto file_input = widget_input_executing_ ? widget_file_input_ : nullptr;
    const auto creation_input = widget_input_executing_ ? widget_creation_input_ : nullptr;
    auto* applied_result = creation_input && creation_input->consumed ? &creation_input->applied_result
        : file_input && file_input->consumed ? &file_input->applied_result
        : relation_input && relation_input->consumed ? &relation_input->applied_result : relation_result_;
    const auto fit_undo_input = fit_undo_invoking_ && fit_undo_input_ && fit_undo_input_->consumed && !fit_undo_input_->started ? fit_undo_input_ : nullptr;
    if (fit_undo_input) fit_undo_input->started = true;
    bool* applied = fit_undo_input ? &fit_undo_input->outcome.applied : creation_input && creation_input->consumed ? &creation_input->outcome.applied
        : file_input && file_input->consumed ? &file_input->outcome.applied
        : relation_input && relation_input->consumed ? &relation_input->outcome.applied
        : background_input && background_input->consumed ? &background_input->outcome.applied
        : parameter_input && parameter_input->consumed ? &parameter_input->outcome.applied : estimate_receipt_ ? &estimate_receipt_->applied : &result.applied;
    // The load whose publication this edit is, taken before the edit runs: a load its notifications start publishes
    // under its own id and never under this one.
    const int load = publishing_load_;
    const auto noted = qScopeGuard([self] {
        if (self && !self->template_promotion_held_) self->shown_before_edit_.reset();
    });
    // A step Undo or Redo puts back, or the Undo of a fit: an estimate due then is due again, so the state comes back
    // as it was.
    const bool restores = restoring || (fit_ != nullptr && fit_->restoring());
    try {
        if (!applying_view_ && !applying_setting_) noteShownBeforeEdit();
        // Before the edit, which can take the fitted rows away itself, as another background type does. Showing another
        // dataset replaces nothing.
        const auto fitted = restores || applying_view_ ? std::map<std::string, std::vector<double>>{}
                                                       : edi::fitted_backgrounds(*project_);
        const int missing = missing_parts(*project_);
        const DisplacementTypes types = displacement_types(*project_);
        const std::uint64_t asked = preview_->newest_request();
        if (!calculated_once_ && !uncalculated_ && !applying_view_)
            uncalculated_ = std::make_unique<edi::Project>(*project_);
        if (restores) preview_->restore(change, applied, applied_result);
        else preview_->apply(change, applied, applied_result);
        result.applied = *applied;
        // A change the user made to a project that calculates, data loaded into it included: its calculation decides
        // whether it stays. Opening a project adds no undo step, so a project that cannot be calculated keeps it.
        // A listener of the edit can have closed the project, whose preview is gone then: nothing waits for it.
        // What a shown Auto fit sets for its next fit is judged by that fit: widths held at zero, one of them or the last
        // of several, may leave a project that cannot be calculated.
        const bool for_next_fit = parameter_input && parameter_input->next_fit;
        if (result.applied && self && !retired_ && !restoring && !applying_view_ && !scan_projection && !for_next_fit &&
            (!calculation_refused_ || edit_calculation_)) {
            // An edit no calculation reads, with none due, has nothing to wait for.
            if ((preview_->newest_request() != asked && calculation_reads(*project_, change.footprint())) || edit_calculation_ ||
                refused_edit_ || load != 0) {
                EditCalculation next;
                next.from = action_from_;
                next.generation = preview_->newest_request();
                next.load = load != 0;
                next.missing = missing;
                next.types = types;
                next.trial = std::exchange(trial_left_, nullptr);
                awaitCalculation(std::move(next));
            }
        }
        if (result.applied) settleAppliedEdit(load);
        if (result.applied && !restoring) endShownFitForEdit();
        if (!self || retired_) { result.message = applied_warning; return result; }
        // ADR-0040: an experiment in auto background mode re-estimates its points once an edit changed its data or
        // settings, so the calculation the edit starts reads them; a hand edit of a point makes it manual. The edit
        // stands whatever the estimate does; a refusal is reported.
        if (!restores && edi::background_estimates_due(*project_)) {
            pending_structural_ = true;
            refreshBackgroundEstimates(applied_result, fitted);
            if (!self || retired_) { result.message = applied_warning; return result; }
        }
        // An admitted edit while a scan dataset is shown (edi ADR-0017 §19): a project-wide setting goes to the
        // template too; an edit of the experiment or the structures makes the shown values the template's, over the
        // template's own data file. A refused edit never gets here. A stopped scan is then started afresh.
        if (!applying_view_) {
            templateFollowsEdit(structural);
            if (!self || retired_) { result.message = applied_warning; return result; }
        }
        setLastError({});
        if (!self || retired_) { result.message = applied_warning; return result; }
        // A drag step keeps its revision current without announcing it (`edited` starts the browser's recovery
        // timer); the release announces the change once.
        const bool dragged = adjusting_ && !structural && !widget_input_executing_;
        if (dragged) {
            ++revision_;
            modified_held_ = true;
        } else {
            setModified(true, true);
        }
        if (!self || retired_) { result.message = applied_warning; return result; }
        publishCalculating();
        if (!self || retired_) { result.message = applied_warning; return result; }
        edit_publication_failed_ = false;
        if (!dragged) notifyProjectEdited();  // a drag tells them once, on release
        if (!self || retired_) { result.message = applied_warning; return result; }
        result.published = true;
        result.message.clear();
    } catch (...) {
        result.applied = *applied;
        if (result.applied) settleAppliedEdit(load);
        if (!self || retired_) {
            result.message = result.applied ? applied_warning : result.message;
            return result;
        }
        if (result.applied) {
            // Completion/request/Qt observers may fail AFTER the actual closed edit.
            // Its exact Undo footprint already belongs to the history, never a rollback.
            finishRecordedEdit();
            edit_publication_failed_ = true;
            result.message = applied_warning;
            try { setModified(true, true); } catch (...) { /* actual edit/Undo stay owned */ }
            if (self && !retired_) try { notifyProjectEdited(); } catch (...) { /* fence remains authoritative */ }
        } else {
            try { throw; }
            catch (const std::exception& error) {
                try { result.message = (creation_input || file_input) ? original_input_error(error.what()) : QString::fromUtf8(error.what()); } catch (...) { /* prepared refusal */ }
            } catch (...) { /* prepared refusal */ }
        }
        if (self && !retired_) try { setLastError(result.message); } catch (...) { /* prepared result still returns to its owner */ }
    }
    return result;
}

QString ProjectViewModel::applyUndo(const edi::Edit& change, bool structural) {
    const auto input = fit_undo_input_;
    if (input) {
        if (!fit_undo_invoking_ || !input->consumed || input->started || !fitUndoAvailable() ||
            input->attempt != fit_->undo_attempt_) return tr("The latest adopted fit is no longer undoable");
    }
    const EditOutcome result = applyEdit(change, structural, true);
    if (input) {
        input->outcome.applied = result.applied;
        input->outcome.published = result.published;
    }
    return result.applied ? QString{} : result.message;
}

QString ProjectViewModel::apply_setting(const edi::Edit& change) {
    const PublicationScope publication(*this);
    applying_setting_ = true;
    const QString refusal = apply(change, false);
    applying_setting_ = false;
    return refusal;
}

QString ProjectViewModel::apply_extract_rules(const edi::Edit& change) {
    const PublicationScope publication(*this);
    const QPointer<ProjectViewModel> self(this);
    QString refusal = apply_setting(change);
    if (!self || retired_) return refusal;
    syncUndo();
    return refusal;
}

QString ProjectViewModel::apply_unread(const edi::Edit& change) {
    // A scan's template follows an experiment edit as `apply` makes it.
    if (scan_template_) {
        return apply(change, false);
    }
    if (const QString held = holdForShownFit(change); !held.isEmpty()) return held;
    if (fit_ != nullptr && fit_->running()) {
        const QString message = runningFitRefusal();
        setLastError(message);
        return message;
    }
    if (const QString pending = pendingRefusal(); !pending.isEmpty()) {
        setLastError(pending);
        return pending;
    }
    const PublicationScope publication(*this);
    if (const QString full = pendingFullRefusal(); !full.isEmpty()) {
        setLastError(full);
        return full;
    }
    StepRecorder step(*this, change.footprint());
    try {
        preview_->apply_setting(change);
    } catch (const std::exception& refusal) {
        const QString message = QString::fromUtf8(refusal.what());
        setLastError(message);
        return message;
    }
    step.written();
    endShownFitForEdit();
    syncUndo();
    setLastError({});
    setModified(true, true);
    publish(false);
    return {};
}

QString ProjectViewModel::value_refusal(const edi::Parameter& parameter) const {
    for (const auto& experiment : project_->experiments) {
        const std::vector<const edi::Parameter*> owned = edi::estimated_background_values(*experiment);
        if (std::find(owned.begin(), owned.end(), &parameter) != owned.end()) {
            return estimated_background_refusal(*experiment);
        }
    }
    return {};
}

QString ProjectViewModel::free_refusal() const {
    return has_measured_data(*project_) ? QString()
                                        : tr("a fit needs measured data, and no experiment in this project has any");
}

QString ProjectViewModel::apply_background_edit(const edi::ExperimentBase& experiment, const edi::Edit& change,
                                                bool structural) {
    if (const QString refusal = estimated_background_refusal(experiment); !refusal.isEmpty()) {
        setLastError(refusal);
        return refusal;
    }
    return apply(change, structural);
}

QString ProjectViewModel::apply_report_setting(const edi::Edit& change, bool during_fit) {
    const PublicationScope publication(*this);
    const auto refuse = [this](const QString& refusal) {
        setLastError(refusal);
        return refusal;
    };
    if (const QString held = holdForShownFit(change); !held.isEmpty()) return refuse(held);
    if (const QString critical = criticalEditRefusal(); !critical.isEmpty()) return refuse(critical);
    const QString warning = tr("The report setting was applied and Undo retained, but its presentation failed");
    if (const QString full = pendingFullRefusal(); !full.isEmpty()) return refuse(full);
    auto extra = std::make_shared<StepExtra>();
    extra->report = true;
    StepRecorder step(*this, change.footprint(), std::move(extra));
    QString refusal = write_report_settings(change, false, during_fit);
    if (retired_) return refusal;
    if (!refusal.isEmpty()) return refuse(refusal);
    step.written();
    endShownFitForEdit();
    try { syncUndo(); }
    catch (...) { holdPublicationFailure(warning); }
    return refusal;
}

QString ProjectViewModel::write_report_settings(const edi::Edit& change, bool restoring, bool during_fit) {
    const PublicationScope publication(*this);
    if (const QString critical = criticalEditRefusal(restoring); !critical.isEmpty()) return critical;
    // A view toggle may change while a fit runs (edi ADR-0017 §19): no calculation reads it.
    if (!during_fit && fit_ != nullptr && fit_->running()) return runningFitRefusal();
    const QString warning = tr("The report setting was applied, but its presentation failed.\nUndo or reopen before further changes.");
    bool applied = false;
    editing_ = true;
    const auto release = qScopeGuard([this] { editing_ = false; });
    try {
        preview_->apply_setting(change);
        applied = true;
        if (fit_) fit_->invalidateFitUndo();
        notifyProjectEdited();
        if (retired_) return {};
        if (scan_template_) edi::Edit::report_settings(*scan_template_, edi::report_settings_state(*project_))();
        setLastError({});
        if (retired_) return {};
        setModified(true, true);
        if (retired_) return {};
        publishMetadata();
        if (retired_) return {};
        syncCorrelations();
        if (retired_) return {};
        saved_files_.reset();
        discovered_files_.reset();
        invalidateTexts();
        if (retired_) return {};
        report_->refresh();
        if (!retired_) edit_publication_failed_ = false;
        return {};
    } catch (const std::exception& error) {
        if (applied) { holdPublicationFailure(warning); return {}; }
        const QString refusal = QString::fromUtf8(error.what());
        setLastError(refusal);
        return refusal;
    } catch (...) {
        if (applied) { holdPublicationFailure(warning); return {}; }
        throw;
    }
}

ProjectViewModel::StepRecorder::StepRecorder(ProjectViewModel& owner, const edi::Footprint& changes,
                                             std::shared_ptr<StepExtra> extra)
    // An edit sets more than it names: the relations and the symmetry carry one value to others, and an automatic
    // background is estimated again.
    : owner_(&owner), changes_(changes | edi::Footprint::parameters()), extra_(std::move(extra)),
      from_(owner.history_.revision()) {
    outer_ = owner.recording_;
    joined_ = outer_ != nullptr;
    if (joined_) {
        outer_->widen(changes);
        return;
    }
    owner.closeDragUndo();  // this change is not the drag's
    // The assistant's first edit after an accepted fit opens its trial, before anything is changed.
    if (owner.assistant_edit_ != 0 && owner.fit_ != nullptr && owner.fit_->opensTrial()) {
        owner.openTrial();
        opened_trial_ = owner.history_.trial_open();
    }
    // In a scan the step is the template's: which dataset is shown is a view (edi ADR-0149).
    before_ = owner.captureRecorded(changes_);
    if (owner.scan_template_) shown_before_ = edi::capture(*owner.project_, changes_);
    folder_ = edi::link_folder(*owner.project_);
    owner.recording_ = this;
    if (const edi::History::Step* cause = owner.history_.next_undo();
        owner.follow_up_ && cause != nullptr && cause->to == from_ && cause->folder == folder_) {
        // What follows from a step goes back with it.
        follows_ = true;
        cause_ = cause->changes;
        step_ = cause->id;
        owner.action_from_ = cause->from;
    } else if (owner.follow_up_ && (cause == nullptr || cause->to != from_)) {
        // It follows from an edit no step holds.
        one_way_ = true;
        start_ = from_;
        if (!owner.one_ways_.empty() && owner.one_ways_.back().to == from_) {
            cause_ = owner.one_ways_.back().step.changes;
            owner.action_from_ = from_ = owner.one_ways_.back().from;
        }
    }
}

ProjectViewModel::StepRecorder::~StepRecorder() {
    if (owner_.isNull() || owner_->retired_ || joined_) return;
    written();
    detach();
    owner_->readTemplateFiles();  // not in the step: Undo reads the file before again
    if (opened_trial_ && owner_->history_.trial_open() && owner_->history_.revision() == from_) {
        owner_->history_.accept_trial();  // the edit changed nothing
        owner_->trial_opening_.reset();
        owner_->syncUndo();
    }
    owner_->awaitWithEarlier();
    owner_->settleHistory();
}

void ProjectViewModel::StepRecorder::widen(const edi::Footprint& changes) {
    if (joined_) {
        outer_->widen(changes);
        return;
    }
    before_.widen(owner_->captureRecorded(changes));
    if (shown_before_) shown_before_->widen(edi::capture(*owner_->project_, changes));
    changes_ = changes_ | changes;
}

void ProjectViewModel::StepRecorder::keepRemovedNames(const QString& told) {
    edi::History::Step* const step = owner_.isNull() || step_ == 0 ? nullptr : owner_->history_.find(step_);
    if (!extra_ && (step == nullptr || step->extra == nullptr)) extra_ = std::make_shared<StepExtra>();
    if (step != nullptr && step->extra == nullptr) step->extra = extra_;
    (step != nullptr ? static_cast<StepExtra&>(*step->extra) : *extra_).removed_names = told;
}

void ProjectViewModel::StepRecorder::detach() noexcept {
    if (!owner_.isNull() && owner_->recording_ == this) owner_->recording_ = nullptr;
}

void ProjectViewModel::StepRecorder::written() noexcept {
    if (owner_.isNull() || joined_) return;
    edi::History& history = owner_->history_;
    try {
        std::vector<edi::Slot> changes = edi::changed_slots(before_, owner_->captureRecorded(changes_));
        // The template takes an edit after the shown model: a step noted in between is the template's now.
        if (extra_ && !changes.empty()) extra_->shown_only = false;
        if (changes.empty() && shown_before_ && owner_->scan_template_) {
            // The shown model alone took it, such as a view the template has no copy of.
            changes = edi::changed_slots(*shown_before_, edi::capture(*owner_->project_, changes_));
            if (!changes.empty()) {
                if (!extra_) extra_ = std::make_shared<StepExtra>();
                extra_->shown_only = true;
            }
        }
        if (follows_) {
            if (changes.empty() && history.revision() == from_) return;
            std::vector<edi::Slot> all = edi::joined_slots(cause_, changes);
            const edi::History::Step* const held = history.find(step_);
            if ((edi::takes_data_out(all) || (!owner_->sealData(all) && edi::adds_data(all))) && held != nullptr &&
                held->to == history.revision()) {
                // The step and what follows from it hold data no step may: together they are one-way.
                edi::History::Step step;
                step.changes = std::move(all);
                step.folder = folder_;
                step.extra = held->extra;
                const edi::History::Revision from = held->from;
                if (!history.take_back(step_)) return;
                step_ = 0;
                follows_ = false;
                one_way_ = true;
                owner_->commitOneWay(std::move(step), from);
                from_ = from;
                one_way_to_ = history.revision();
                return;
            }
            if (history.revision() == from_) (void)history.extend(step_, std::move(all));
            else (void)history.amend(step_, std::move(all));
            return;
        }
        // Data no file can give again is not kept in a step: the edit is one-way (edi ADR-0149), and says so.
        const bool kept = !one_way_ && keeps_data_ && owner_->sealData(changes);
        const bool taken = !kept && edi::takes_data_out(changes);
        const bool unread = !one_way_ && !kept && !taken && !owner_->sealData(changes) && edi::adds_data(changes);
        if (one_way_ || unread || taken) {
            if (unread && !no_way_back_said_) {
                no_way_back_said_ = true;
                QMetaObject::invokeMethod(
                    owner_.data(),
                    [owner = owner_] {
                        if (!owner || owner->retired_) return;
                        emit owner->message(ProjectViewModel::tr(
                            "The data has no file it can be read from again, so this cannot be undone."));
                    },
                    Qt::QueuedConnection);
            }
            if (step_ != 0 && !history.take_back(step_)) return;
            step_ = 0;
            const bool follows = !cause_.empty();
            // Another change came first, so this one is no longer the newest.
            if (changes.empty() || history.revision() != (one_way_to_ ? *one_way_to_ : one_way_ ? start_ : from_)) return;
            one_way_ = true;
            edi::History::Step step;
            step.changes = follows ? edi::joined_slots(cause_, changes) : std::move(changes);
            step.folder = folder_;
            step.extra = extra_;
            if (!extra_ && follows && !owner_->one_ways_.empty()) step.extra = owner_->one_ways_.back().step.extra;
            owner_->commitOneWay(std::move(step), from_);
            one_way_to_ = history.revision();
            return;
        }
        if (step_ != 0) {
            (void)history.amend(step_, std::move(changes));
            return;
        }
        // Another step came first, so this change is no longer the newest.
        if (changes.empty() || history.revision() != from_) return;
        edi::History::Step step;
        step.changes = std::move(changes);
        step.folder = folder_;
        step.extra = extra_;
        step.assistant = owner_->assistant_edit_ != 0;
        step_ = history.commit(std::move(step));
    } catch (...) {
        // Without this step the older ones would be undone on a state they did not make.
        qCWarning(lcApp, "an edit could not be recorded, so Undo starts again from here");
        history.clear();
    }
}

void ProjectViewModel::commitOneWay(edi::History::Step step, edi::History::Revision from) {
    // It takes the assistant's trial over, whoever made it.
    if (history_.trial_open()) {
        fit_->dropCandidate();
        if (edit_calculation_ && edit_calculation_->from == from && !edit_calculation_->trial)
            edit_calculation_->trial = std::exchange(trial_left_, nullptr);
    }
    // Written again as more of one edit is: counted from the same steps.
    const bool again =
        !one_ways_.empty() && one_ways_.back().from == from && one_ways_.back().to == history_.revision();
    edi::History earlier = again ? std::move(one_ways_.back().earlier) : history_;
    if (again) one_ways_.pop_back();
    edi::History next = earlier;
    std::vector<edi::History::Step> older = next.undo_steps();
    // A fit stays as the values it changed: the record and the start it went back to are no longer shown.
    for (edi::History::Step& each : older) {
        const StepExtra* extra = extraOf(&each);
        if (extra == nullptr || !(extra->fit || extra->staged)) continue;
        auto values = std::make_shared<StepExtra>();
        values->fitted_values = true;
        each.extra = std::move(values);
    }
    edi::Project& state = scan_template_ ? *scan_template_ : *project_;
    next.commit_one_way(edi::History::after_one_way(std::move(older), state, step.changes));
    const edi::History::Revision to = next.revision();
    history_ = std::move(next);
    one_ways_.push_back({std::move(earlier), std::move(step), from, to});
}

bool ProjectViewModel::sealData(std::vector<edi::Slot>& changes) const {
    return edi::seal_data(changes, [this](const edi::MeasuredColumns& columns) {
        const auto found = data_sources_.find(edi::columns_digest(columns));
        return found != data_sources_.end() ? found->second : nullptr;
    });
}

ProjectViewModel::Reread ProjectViewModel::experimentFileReread() const {
    // Read beside the structures the project has now, which the files' experiments link.
    auto beside = std::make_shared<edi::Project>();
    std::vector<edi::ItemVec<edi::Structure>::Ptr> structures;
    for (const auto& structure : project_->structures)
        structures.push_back(std::make_shared<edi::Structure>(*structure));
    beside->structures.assign(std::move(structures));
    return [beside](const std::string& path) { return edi::load_experiment_edi_files(*beside, {path}); };
}

void ProjectViewModel::noteExperimentFilePlaces(const std::vector<edi::BraggPdExperiment>& loaded,
                                                const std::vector<std::string>& paths) {
    const Reread read = experimentFileReread();
    // Each file is a place for each experiment: Redo takes only the one whose data are the same.
    for (const edi::BraggPdExperiment& experiment : loaded)
        for (const std::string& path : paths) noteDataPlace(experiment, path, read);
}

void ProjectViewModel::noteProjectPlaces() {
    // Just read or just written, the project's own experiment files give the data each experiment holds. A scan's
    // datasets are read from its folder by the scan itself.
    const edi::Project& project = *project_;
    if (scan_template_ || project.sequential_fit.declared()) return followScanPlaces();
    if (project.path.empty()) return;
    const Reread read = experimentFileReread();
    for (const auto& experiment : project.experiments) {
        const std::filesystem::path file =
            std::filesystem::path(project.path) / edi::experiment_file(project, experiment->name.value());
        std::error_code missing;
        if (std::filesystem::is_regular_file(file, missing)) noteDataPlace(*experiment, file.string(), read);
    }
}

std::string ProjectViewModel::scanFilePath(const edi::Project& project, const std::string& file) {
    const std::filesystem::path root = project.scan_data_root.empty() ? project.path : project.scan_data_root;
    if (const edi::BraggPdExperiment* series = edi::hdf5_series_experiment(project))
        return series->data_path.empty() ? project.linked_series_file
                                         : edi::linked_data_file(root.string(), series->data_path);
    return (root / project.sequential_fit.data_dir / file).lexically_normal().string();
}

void ProjectViewModel::noteScanPlace(const edi::Project& project, const std::string& file) {
    if (file.empty() || project.experiments.size() != 1 || !project.experiment().data) return;
    auto shell = std::make_shared<edi::Project>(project);
    shell->experiment().data.reset();
    const bool series = edi::hdf5_series_experiment(project) != nullptr;
    noteDataPlace(project.experiment(), scanFilePath(project, file), [shell, file, series](const std::string& path) {
        edi::Project read(*shell);
        const std::filesystem::path from(path);
        if (series) {
            read.experiment().data_path = path;
        } else {
            read.sequential_fit.data_dir = from.parent_path().string();
        }
        edi::set_scan_template_file(read, series ? file : from.filename().string());
        // An earlier version read a zero uncertainty, of a point that was not measured, as 1, and its projects hold that.
        edi::BraggPdExperiment earlier(read.experiment());
        std::vector<double> su = earlier.data->intensity_meas_su.get();
        std::ranges::replace(su, 0.0, 1.0);
        earlier.data->intensity_meas_su = std::move(su);
        return std::vector<edi::BraggPdExperiment>{read.experiment(), std::move(earlier)};
    });
}

void ProjectViewModel::followScanPlaces() {
    const edi::Project& project = scanTemplateOrModel();
    for (auto& [digest, source] : data_sources_) {
        std::vector<edi::DataPlace> found;
        for (const edi::DataPlace& place : source->places) {
            const std::string name = std::filesystem::path(place.path).filename().string();
            edi::DataPlace copy = place;
            copy.path = scanFilePath(project, name);
            const bool known =
                std::ranges::any_of(source->places, [&](const auto& each) { return each.path == copy.path; });
            std::error_code missing;
            // The file is hashed when it is read: one that is not the same data is passed over then.
            if (!known && std::filesystem::file_size(copy.path, missing) == place.bytes && !missing)
                found.push_back(std::move(copy));
        }
        source->places.insert(source->places.begin(), found.begin(), found.end());
    }
}

ProjectViewModel::Reread ProjectViewModel::fileReread(const edi::BraggPdExperiment& base, bool take_file_name,
                                                     const edi::DatasetBanks& banks) {
    edi::BraggPdExperiment bare = edi::without_columns(base);
    // A single crystal is known by its reflections: with none at all its file would be read as a pattern.
    if (base.reflections) bare.reflections.emplace();
    auto on = std::make_shared<const edi::BraggPdExperiment>(std::move(bare));
    return [on, take_file_name, banks](const std::string& path) {
        edi::DataKind kind = edi::data_kind(*on);
        kind.defer_axis = true;
        edi::PlainDataLoad read =
            edi::experiment_with_read(*on, edi::read_data_file(kind, path, path), take_file_name, banks);
        std::vector<edi::BraggPdExperiment> out;
        out.push_back(std::move(read.experiment));
        for (auto& more : read.more) out.push_back(std::move(more));
        return out;
    };
}

edi::DataPlace ProjectViewModel::placeOf(const edi::BraggPdExperiment& loaded, const std::string& path, Reread reread) {
    const auto shell = std::make_shared<const edi::BraggPdExperiment>(edi::without_columns(loaded));
    const std::string wanted = edi::columns_digest(edi::measured_columns(loaded));
    const auto read = [reread = std::move(reread), shell, wanted](const std::string& from) {
        std::vector<edi::BraggPdExperiment> all = reread(from);
        edi::MeasuredColumns first;
        for (std::size_t at = 0; at < all.size(); ++at) {
            // As the load left it: its axis converted with the experiment's own calibration.
            edi::BraggPdExperiment one(*shell);
            one.data = std::move(all[at].data);
            one.reflections = std::move(all[at].reflections);
            one.carried_reflections = std::move(all[at].carried_reflections);
            one.carried_calculation = all[at].carried_calculation;
            one.pending_axis = all[at].pending_axis;
            edi::convert_pending_axis(one);
            edi::MeasuredColumns columns = edi::measured_columns(one);
            if (edi::columns_digest(columns) == wanted) return columns;
            if (at == 0) first = std::move(columns);
        }
        return first;
    };
    return edi::data_place(path, edi::measured_columns(loaded), read);
}

std::optional<edi::DataPlace> ProjectViewModel::checkedPlace(const edi::BraggPdExperiment& loaded,
                                                             const std::string& path, Reread reread) {
    // Kept only if reading it now gives the data again: a route that cannot, keeps the data in the step instead.
    try {
        edi::DataSource one;
        one.places.push_back(placeOf(loaded, path, std::move(reread)));
        if (edi::columns_digest(edi::read_again(one)) != one.places.front().columns) return std::nullopt;
        return std::move(one.places.front());
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

void ProjectViewModel::noteDataPlace(const edi::BraggPdExperiment& loaded, const std::string& path, Reread reread) {
    // The file was just read or written for this data: hashed, not read again.
    try {
        noteDataPlace(loaded, placeOf(loaded, path, std::move(reread)));
    } catch (const std::exception&) {  // NOLINT(bugprone-empty-catch): with no place the step keeps the data
    }
}

void ProjectViewModel::noteDataPlace(const edi::ExperimentBase& experiment, edi::DataPlace place) {
    const edi::MeasuredColumns columns = edi::measured_columns(experiment);
    if (columns.empty() || place.columns != edi::columns_digest(columns)) return;
    // One source for the same data, which the steps share: a place found later (a save) serves the steps recorded
    // before it too. Changed only here, on the GUI thread.
    auto& source = data_sources_[place.columns];
    if (!source) source = std::make_shared<edi::DataSource>();
    std::erase_if(source->places, [&place](const edi::DataPlace& each) { return each.path == place.path; });
    source->places.insert(source->places.begin(), std::move(place));
}

void ProjectViewModel::noteFitStart() {
    fit_start_ = captureRecorded(edi::Footprint::document());
    fit_shown_start_.reset();
    fit_template_before_.reset();
    project_->fitted_dataset.clear();
    if (!scan_ || projected_dataset_ < 0) return;
    // A series of joint fits has no template file (crysta refuses one), so a point fit never names one.
    if (scan_session_->datasets().joint()) {
        if (scan_template_) fit_shown_start_ = edi::capture(*project_, edi::Footprint::document());
        return;
    }
    TemplateState& held = fit_template_before_.emplace();
    held.template_file = scanTemplateOrModel().sequential_fit.template_file;
    held.stash = scan_template_;
    held.run_file_known = scan_session_->runFile(*project_, held.run_file);
    held.run = scan_session_->run();
    held.pairs_file = scan_session_->datasets().files[static_cast<std::size_t>(projected_dataset_)];
    project_->fitted_dataset = held.pairs_file;
    const edi::FitResultRecord& record = scanTemplateOrModel().fit_result;
    held.results = record.scan_results;
    for (const auto& row : record.correlations)
        if (!row->file_path.empty()) held.rows.push_back(*row);
}

std::map<std::string, std::array<std::uint64_t, 3>> ProjectViewModel::writeIds() const {
    std::map<std::string, std::array<std::uint64_t, 3>> ids;
    for (const edi::NamedSlot& slot : edi::named_slots(*project_))
        ids[slot.unique_name] = {slot.parameter->value.written(), slot.parameter->uncertainty.written(),
                                 slot.parameter->free.written()};
    return ids;
}

void ProjectViewModel::noteShownEdit(ShownEdit edit) {
    fit_->stagedWrote(edit.owned);
    const edi::History::Id made = newestStep();
    if (made == edit.newest || made == 0) return;  // it changed nothing a step holds
    StagedWrite write{made, std::move(edit.before), edi::capture_relations(*project_), {}, false};
    std::set<std::string> changed;
    for (const auto& state : write.before.parameters) changed.insert(state.unique_name);
    const auto ids = writeIds();
    for (const auto& name : changed)
        if (const auto found = ids.find(name); found != ids.end()) write.written[name] = found->second;
    std::map<const edi::Parameter*, std::string> names;
    for (const auto& slot : edi::named_slots(*project_))
        if (changed.count(slot.unique_name) != 0) names.emplace(slot.parameter, slot.unique_name);
    for (const auto& entry : edi::parameter_entries(*project_))
        if (const auto named = names.find(entry.parameter); named != names.end())
            for (const bool uncertainty : {false, true})
                if (std::ranges::find(edit.owned, std::pair{entry.path, uncertainty}) != edit.owned.end())
                    write.fits.emplace(named->second, uncertainty ? 1 : 0);
    // This write may also have rewritten, at an equal value, a field an earlier one of the playback's wrote (relations
    // are completed on each edit): still its own. Field by field, as the rollback reads them.
    const auto same = [](const auto& a, const auto& b, std::size_t field) {
        return field == 0 ? a.value == b.value : field == 1 ? a.uncertainty == b.uncertainty : a.free == b.free;
    };
    const auto state = [](const edi::RelationsUndo& rows, const std::string& name) {
        return std::find_if(rows.parameters.begin(), rows.parameters.end(),
                            [&](const auto& each) { return each.unique_name == name; });
    };
    for (auto& earlier : staged_writes_)
        for (auto& [name, held] : earlier.written) {
            const auto then = state(earlier.after, name);
            const auto now = state(write.after, name);
            const auto found = ids.find(name);
            if (then == earlier.after.parameters.end() || now == write.after.parameters.end() || found == ids.end())
                continue;
            const auto prior = state(write.before, name);
            for (std::size_t field = 0; field < 3; ++field)
                if (same(*then, *now, field) && (prior == write.before.parameters.end() || same(*prior, *now, field)))
                    held[field] = found->second[field];
        }
    write.next_fit = widget_input_ && widget_input_->next_fit;
    staged_writes_.push_back(std::move(write));
}

void ProjectViewModel::rebaseStep(edi::History::Id id, const StepRebase& rebase) {
    const edi::History::Step* step = history_.find(id);
    if (step == nullptr || step->changes.empty()) return;
    try {
        // Each side of the step on a copy of the project: the copies differ only in what the step holds.
        edi::Project before(*project_), after(*project_);
        edi::restore_slots(before, step->changes, edi::Side::Before, step->folder);
        edi::restore_slots(after, step->changes, edi::Side::After, step->folder);
        auto related_before = edi::capture_relations(before), related_after = edi::capture_relations(after);
        rebase(related_before, related_after);
        edi::Edit::restore_relations(before, std::move(related_before))();
        edi::Edit::restore_relations(after, std::move(related_after))();
        const auto everything = edi::Footprint::document();
        auto changes = edi::changed_slots(edi::capture(before, everything), edi::capture(after, everything));
        history_.revise([&](edi::History::Step& each) {
            if (each.id == id) each.changes = changes;
            return true;
        });
    } catch (const std::exception& error) {
        // A step that cannot be put on a copy (a part it names has gone) is left as it is.
        qCInfo(lcApp, "undo step %llu kept as it was: %s", static_cast<unsigned long long>(id), error.what());
    }
}

QString ProjectViewModel::shownFitRefusal() const {
    return staged_fit_hold_ ? tr("Auto fit is still running: press Stop, or wait until it has finished, before you "
                                 "undo or redo")
                            : QString();
}

QString ProjectViewModel::shownFitEditRefusal() {
    return tr("Auto fit is still running, and until it ends only values, Free flags and settings can be changed: "
              "press Stop, or wait until it has finished, before you make this change");
}

bool ProjectViewModel::userEditsShownFit() const {
    // The fit's own steps, a view of the project and a change being taken back are not the user's edits.
    return staged_fit_hold_ && !applying_view_ && !reversing_ && !widget_input_executing_ && assistant_edit_ == 0 &&
           (fit_ == nullptr || !(fit_->restoring() || fit_->fitWriting()));
}

void ProjectViewModel::endShownFitForEdit() {
    if (userEditsShownFit() && shown_fit_edited_) shown_fit_edited_();
}

bool ProjectViewModel::heldForShownFit() {
    if (!userEditsShownFit()) return false;
    announceRefusal(shownFitEditRefusal());
    return true;
}

bool ProjectViewModel::takesShownAct() const {
    return !editing_ && !edit_notification_ && !(fit_ && fit_->presenting_);
}

QString ProjectViewModel::holdForShownFit(const edi::Edit& change) {
    if (!change.is_in_place()) return heldForShownFit() ? shownFitEditRefusal() : QString();
    // Between a value set for the next fit and that fit, the project may be one no pattern can be calculated for, and a
    // change of the user's could not be judged.
    const auto last = std::find_if(staged_writes_.rbegin(), staged_writes_.rend(),
                                   [](const StagedWrite& write) { return write.stage || write.next_fit; });
    if (last == staged_writes_.rend() || !last->next_fit || !userEditsShownFit()) return {};
    announceRefusal(shownStageRefusal());
    return shownStageRefusal();
}

QString ProjectViewModel::shownStageRefusal() {
    return tr("Auto fit is calculating: press Stop, or wait until it has finished, before you make this change");
}

QString ProjectViewModel::runningFitRefusal() {
    if (!userEditsShownFit()) return tr("The project cannot be edited while a fit is running");
    announceRefusal(shownStageRefusal());
    return shownStageRefusal();
}

QString ProjectViewModel::userEditRefusal(const edi::Edit& change) {
    const QString held = holdForShownFit(change);
    return held.isEmpty() ? editReadinessRefusal(false) : held;
}

QString ProjectViewModel::notYetShown(const QString& reason) {
    return reason == shownFitEditRefusal() || reason == shownStageRefusal() ? QString() : reason;
}

void ProjectViewModel::openShownFit(std::function<void()> edited) {
    staged_fit_hold_ = true;
    shown_fit_edited_ = std::move(edited);
    staged_writes_.clear();
    staged_undo_.reset();
    staged_start_ = fit_->starting_.before;
    staged_first_ = history_.open_shown();
    syncUndoBlocked();
}

bool ProjectViewModel::shownFitStep(const edi::History::Step& step, edi::History::Id cleanup) const {
    const StepExtra* extra = extraOf(&step);
    return step.assistant || step.id == cleanup || (extra != nullptr && extra->staged_back) ||
           std::any_of(staged_writes_.begin(), staged_writes_.end(),
                       [&step](const StagedWrite& write) { return !write.stage && write.step == step.id; });
}

void ProjectViewModel::endShownFit(bool restored, edi::History::Id cleanup) {
    const auto start = std::exchange(staged_start_, nullptr);
    // An Undo that was offered and not clicked: the one step made here takes its place.
    const bool offered = !restored && stagedUndoReady();
    staged_undo_.reset();
    staged_fit_hold_ = false;
    shown_fit_edited_ = nullptr;
    if (history_.shown_open()) {
        history_.end_shown([this, cleanup](const edi::History::Step& step) { return shownFitStep(step, cleanup); });
        if (!restored && start) {
            // What differs from the start with the user's own steps on it is the shown fit's still.
            edi::History::Step left;
            left.folder = edi::link_folder(*project_);
            left.assistant = true;
            const auto everything = edi::Footprint::document();
            try {
                edi::Project expected(*start);
                for (const edi::History::Step& step : history_.undo_steps())
                    if (step.id >= staged_first_) edi::restore_slots(expected, step.changes, edi::Side::After, step.folder);
                left.changes = edi::changed_slots(edi::capture(expected, everything), edi::capture(*project_, everything));
                std::erase_if(left.changes, [](const edi::Slot& slot) { return slot.section == edi::Section::Data; });
                if (offered) {
                    auto extra = std::make_shared<StepExtra>();
                    extra->staged_back = true;
                    left.extra = std::move(extra);
                }
                const edi::History::Id id = history_.commit(std::move(left));
                history_.settle(id);
                if (offered) staged_undo_ = id;
            } catch (const std::exception& error) {
                qCInfo(lcApp, "what a shown fit left is in no undo step: %s", error.what());
                unrecorded_change_ = true;
            }
        }
    }
    staged_writes_.clear();
    if (retired_) return;
    settleHistory();
    markFromHistory();
    if (!retired_) syncUndo();
}

QString ProjectViewModel::adoptFit(bool staged, bool accepted) {
    template_refitted_ = false;
    if (!fit_start_) return {};
    const edi::Capture start = std::move(*fit_start_);
    fit_start_.reset();
    const auto shown = std::exchange(fit_shown_start_, std::nullopt);
    const auto held = std::exchange(fit_template_before_, std::nullopt);
    edi::History::Step step;
    step.folder = edi::link_folder(*project_);
    auto extra = std::make_shared<StepExtra>();
    extra->fit = !staged;
    extra->staged = staged;
    if (shown) {
        extra->shown_only = true;
        extra->shown_dataset = projected_dataset_;
    }
    if (held) {
        // A single fit updates the seed values without moving the start of the scan (edi ADR-0017 §19).
        const std::string& file = held->pairs_file;
        project_->sequential_fit.template_file = held->template_file;
        // The fit used the shown file. Keep the start file's measured pattern when saving the new seed.
        if (held->stash && projected_dataset_ != templateIndex()) {
            const auto& base = held->stash->experiment();
            scan_template_ = *project_;
            scan_template_->experiment().data = base.data;
            scan_template_->experiment().carried_reflections = base.carried_reflections;
            scan_template_->experiment().calculation_only = base.calculation_only;
            scan_template_->fitted_dataset.clear();
        } else {
            scan_template_.reset();
        }
        // Keep the new correlations under the file the fit actually measured.
        std::vector<edi::FitParameterCorrelation> rows;
        for (const auto& row : project_->fit_result.correlations) {
            if (row->file_path.empty()) {
                rows.push_back(*row);
                rows.back().file_path = file;
            }
        }
        project_->shown_dataset = project_->shown_not_physical = false;  // the values shown are this fit's now
        project_->fit_result.scan_results = held->results;
        project_->fit_result.scan_results.erase(file);
        edi::hold_template_rows(project_->fit_result, rows, held->rows, file);
        if (scan_template_) scan_template_->fit_result = project_->fit_result;
        StepExtra::RunRecord& record = extra->run.emplace();
        record.known = held->run_file_known;
        record.before = {held->run_file, held->run};
        record.after = {held->run_file, held->run};
        record.after.run.last_single = true;
        record.after.run.single_file = file;
        extra->fitted_dataset = file;
        extra->last_start = edi::next_fit_start_serial();
        // Whether a run came before: the record that was there tells, never its optional time.
        record.after.run.first = held->run_file ? held->run.first : true;
        if (scanProcessed()) record.after.text = ScanSession::encodeRun(record.after.run);
    }
    step.changes = shown ? edi::changed_slots(*shown, edi::capture(*project_, edi::Footprint::document()))
                         : edi::changed_slots(start, captureRecorded(edi::Footprint::document()));
    step.extra = extra;
    if (held && scanProcessed()) {
        std::optional<std::string> earlier;
        QString why;
        const auto written = scan_session_->replaceRunFile(*project_, extra->run->after.text, earlier, why);
        if (written != ScanSession::Written::Published) {
            // The fit is not taken: the project goes back to what the fit found, and the result waits.
            edi::Project before(*fit_->starting_.before);
            keepSavedPlace(before);
            edi::Edit::replace_project(*project_, std::move(before)).as_held()();
            scan_template_ = held->stash;
            unapplied_ = UnappliedFit{std::move(step), why, accepted};
            if (written == ScanSession::Written::Unsettled)
                holdForRecord(extra->run->after.text, why, [this](bool published, const QString& reason) {
                    if (published) return applyUnappliedFit();
                    if (unapplied_ && !reason.isEmpty()) unapplied_->why = reason;
                    emit unappliedFitChanged();
                });
            return tr("The fit was not applied, as the scan's run record could not be written: %1").arg(why);
        }
        if (!std::exchange(extra->run->known, true)) extra->run->before.text = std::move(earlier);
    }
    if (held) {
        scan_session_->rememberRun(extra->run->after.run);
        template_refitted_ = true;
    }
    step.assistant = fit_->adoptingAssistantFit();
    // A shown staged fit: its playback's steps, and any made between them, go for the one step it is, which leads
    // from the project it began on.
    if (history_.shown_open()) {
        history_.keep_shown();
        staged_writes_.clear();
        staged_undo_.reset();
    }
    history_.settle(history_.commit(std::move(step)));  // the fit calculated it
    syncUndo();
    return {};
}

QString ProjectViewModel::unappliedRefusal() const {
    if (!unapplied_ || applying_unapplied_) return {};
    return tr("The last fit is not applied yet: click its status to try again or to discard it");
}

void ProjectViewModel::applyUnappliedFit() {
    const PublicationScope publication(*this);
    if (retired_ || !unapplied_ || !record_unsettled_.isEmpty()) return;
    if (const QString refusal = operationRefusal(); !refusal.isEmpty()) return setLastError(refusal);
    // The kept step goes to the redo side, and is redone: the same way, and the same checks, as any other.
    const edi::History before = history_;
    const QPointer<ProjectViewModel> self(this);
    applying_unapplied_ = true;
    const auto applied = qScopeGuard([self] { if (self) self->applying_unapplied_ = false; });
    const edi::History::Id id = history_.commit(unapplied_->step);
    history_.settle(id);
    history_.undone(id);
    redo();
    if (!self || retired_) return;
    if (newestStep() != id) {
        history_ = before;
        syncUndo();
        if (!retired_ && record_unsettled_.isEmpty()) emit unappliedFitChanged();  // asked again, with the reason
        return;
    }
    const bool accepted = unapplied_ && unapplied_->accepted;
    unapplied_.reset();
    if (accepted) fit_->acceptProject();
    emit unappliedFitChanged();
    if (!retired_) syncUndoBlocked();
}

void ProjectViewModel::discardUnappliedFit() {
    const PublicationScope publication(*this);
    if (retired_ || !unapplied_ || applying_unapplied_ || !record_unsettled_.isEmpty()) return;
    unapplied_.reset();
    showScanResults();
    if (retired_) return;
    emit unappliedFitChanged();
    if (!retired_) syncUndoBlocked();
}

void ProjectViewModel::holdForRecord(const std::optional<std::string>& wanted, const QString& why,
                                     std::function<void(bool, const QString&)> settled) {
    const bool told = !record_unsettled_.isEmpty();
    record_wanted_ = wanted;
    record_settled_ = std::move(settled);
    record_unsettled_ =
        tr("The scan's run record, analysis/scan-run.json in %1, was not written whole: %2. The project cannot be "
           "changed or saved until that is settled; this is tried again every few seconds, and when the project is "
           "opened.")
            .arg(QDir::toNativeSeparators(QString::fromStdString(project_->path)), why);
    QTimer::singleShot(2000, this, [this] { settleRecord(); });
    if (told) return;
    // Said from the event loop: a fit that ends here is still publishing.
    QMetaObject::invokeMethod(
        this,
        [this] {
            if (retired_ || record_unsettled_.isEmpty()) return;
            const QPointer<ProjectViewModel> self(this);
            setLastError(record_unsettled_);
            announceRefused(record_unsettled_);
            if (self && !retired_) syncUndoBlocked();
        },
        Qt::QueuedConnection);
}

void ProjectViewModel::settleRecord() {
    const PublicationScope publication(*this);
    if (retired_ || record_unsettled_.isEmpty()) return;
    QString why;
    const auto written = scan_session_->settleRunFile(*project_, record_wanted_, why);
    if (written == ScanSession::Written::Unsettled) return holdForRecord(record_wanted_, why, record_settled_);
    record_unsettled_.clear();
    setLastError({});
    if (!retired_) syncUndoBlocked();
    if (retired_) return;
    if (const auto settled = std::exchange(record_settled_, nullptr))
        settled(written == ScanSession::Written::Published, why);
}

bool ProjectViewModel::putRunRecord(StepExtra& extra, const std::vector<edi::Slot>& changes, edi::Side side,
                                    const std::string& folder) {
    if (!extra.run || !extra.run->known) return true;
    const bool undo = side == edi::Side::Before;
    const auto refuse = [&](const QString& refusal) {
        if (applying_unapplied_ && unapplied_) {
            unapplied_->why = refusal;
            return false;
        }
        announce(refusal);
        return false;
    };
    if (const QString pending = editReadinessRefusal(true); !pending.isEmpty()) return refuse(pending);
    // The record is written once and never taken back, so the project must be able to follow it.
    try {
        edi::Project shown(*project_);
        edi::restore_slots(shown, changes, side, folder);
        if (scan_template_) {
            edi::Project other(*scan_template_);
            edi::restore_slots(other, changes, side, folder);
        }
    } catch (const std::exception& problem) {
        return refuse(QString::fromUtf8(problem.what()));
    }
    auto& target = undo ? extra.run->before : extra.run->after;
    auto& other = undo ? extra.run->after : extra.run->before;
    std::optional<std::string> earlier;
    if (!writeRunRecord(target.text, earlier, [this, undo] {
            if (unapplied_) applyUnappliedFit();
            else if (undo) this->undo();
            else redo();
        }))
        return false;
    if (earlier != target.text) other.text = std::move(earlier);
    return true;
}

bool ProjectViewModel::writeRunRecord(const std::optional<std::string>& wanted, std::optional<std::string>& earlier,
                                      std::function<void()> settled) {
    QString why;
    const auto written = scan_session_->replaceRunFile(*project_, wanted, earlier, why);
    if (written == ScanSession::Written::Published) return true;
    if (written == ScanSession::Written::Unsettled) {
        holdForRecord(wanted, why, [this, settled = std::move(settled)](bool published, const QString&) {
            if (published) settled();
            else if (unapplied_) emit unappliedFitChanged();
        });
        return false;
    }
    if (applying_unapplied_ && unapplied_) {
        unapplied_->why = why;
        return false;
    }
    announce(tr("The scan's run record, analysis/scan-run.json, could not be written, so nothing was changed: %1")
                 .arg(why));
    return false;
}

void ProjectViewModel::announce(const QString& refusal) {
    const QPointer<ProjectViewModel> self(this);
    setLastError(refusal);
    if (self && !retired_) announceRefused(refusal);
}

void ProjectViewModel::openTrial() {
    // An edit whose calculation is due would lose what its refusal gives back: the trial's steps then join the others.
    if (history_.trial_open() || !history_.settled()) return;
    TrialOpening opening;
    if (scan_template_) opening.scan_template = std::make_shared<const edi::Project>(*scan_template_);
    if (std::optional<std::string> text; scan_ && scan_session_ != nullptr && scan_session_->runFile(*project_, text))
        opening.run = StepExtra::RunRecord::State{std::move(text), scan_session_->run()};
    trial_opening_ = std::move(opening);
    history_.open_trial();
}

void ProjectViewModel::leaveTrial() {
    if (!history_.trial_open()) return;
    trial_left_ = std::make_shared<LeftTrial>(LeftTrial{history_, fit_->trialState()});
    // The edit taking it over may have its step already: the trial it gives back has not.
    if (const edi::History::Step* taking = history_.next_undo();
        publication_depth_ != 0 && taking != nullptr && taking->from == action_from_ && !taking->assistant)
        (void)trial_left_->history.take_back(taking->id);
    history_.accept_trial();
    // Left as the edit that takes it over is announced, after its calculation became due: a refusal gives it back.
    if (edit_calculation_ && edit_calculation_->from == action_from_ && !edit_calculation_->trial)
        edit_calculation_->trial = std::exchange(trial_left_, nullptr);
}

void ProjectViewModel::returnToTrial(const std::shared_ptr<LeftTrial>& left) {
    if (!left) return;
    left->history.follow(history_);
    history_ = left->history;
    fit_->setTrialState(left->state);
}

bool ProjectViewModel::putTrialRecord(std::function<void()> again) {
    if (!history_.trial_open() || !trial_opening_ || !trial_opening_->run) return true;
    std::optional<std::string> earlier;
    return writeRunRecord(trial_opening_->run->text, earlier, std::move(again));
}

void ProjectViewModel::showTrialRecord() {
    if (!trial_opening_) return;
    const TrialOpening opening = std::move(*trial_opening_);
    trial_opening_.reset();
    if (!opening.run || !scan_) return;
    scan_session_->rememberRun(opening.run->run);
    dataset_rows_signature_.clear();
    if (current_dataset_ >= 0) viewDatasetNow(current_dataset_, true);
    if (!retired_) showScanResults();
}

void ProjectViewModel::markFromHistory() {
    const bool modified = unrecorded_change_ || history_.modified();
    if (std::exchange(modified_, modified) != modified) emit modifiedChanged();
}

void ProjectViewModel::keepDescriptions(edi::Project& project, const edi::Project& from) {
    for (const auto field : {&edi::ProjectMetadata::name, &edi::ProjectMetadata::title,
                             &edi::ProjectMetadata::description, &edi::ProjectMetadata::authors})
        project.metadata.*field = from.metadata.*field;
}

void ProjectViewModel::showRunRecord(const StepExtra& extra, edi::Side side) {
    if (!extra.run) return;
    scan_session_->rememberRun((side == edi::Side::Before ? extra.run->before : extra.run->after).run);
    publishTemplate(true);
    if (!retired_) showScanResults();
}

void ProjectViewModel::recordOpenedFit() {
    // The file keeps the start of its last fit: one step, worked out on a copy. Nothing older is known.
    if (!fit_->canUndo()) return syncUndo();
    const edi::Project& held = scanTemplateOrModel();
    edi::Project earlier(held);
    // The start cannot be worked out while a constraint does not hold: the step then only says so (savedFitRefusal).
    const bool holds = edi::relation_problems(held).empty();
    if (holds) edi::restore_fit_start(earlier);
    if (scan_) {
        // The scan's own results are not that fit's.
        earlier.fit_result.scan_results = held.fit_result.scan_results;
        const std::string fitted = edi::single_fit_dataset(held);
        std::vector<edi::ItemVec<edi::FitParameterCorrelation>::Ptr> rows(earlier.fit_result.correlations.begin(),
                                                                          earlier.fit_result.correlations.end());
        for (const auto& row : held.fit_result.correlations)
            if (!row->file_path.empty() && row->file_path.value() != fitted)
                rows.push_back(std::make_shared<edi::FitParameterCorrelation>(*row));
        earlier.fit_result.correlations.assign(std::move(rows));
    }
    edi::History::Step step;
    step.changes = edi::changed_slots(edi::capture(earlier, edi::Footprint::document()),
                                      captureRecorded(edi::Footprint::document()));
    step.folder = edi::link_folder(*project_);
    auto extra = std::make_shared<StepExtra>();
    extra->fit = true;
    extra->constraint_fails = !holds;
    // A dataset's fit is named in the scan's run record: Undo takes that back to the run before it, Redo names it
    // again.
    if (scan_ && scan_session_->run().last_single) {
        StepExtra::RunRecord& record = extra->run.emplace();
        record.known = scan_session_->runFile(*project_, record.after.text);
        record.after.run = scan_session_->run();
        // A record that says the single fit came first is its own, before any run, and Undo takes it away; any
        // other keeps the run it names. Its time is optional and tells neither.
        if (!record.after.run.first) {
            record.before.run = record.after.run;
            record.before.run.last_single = false;
            record.before.run.single_file.clear();
            if (record.after.text) record.before.text = ScanSession::encodeRun(record.before.run);
        }
    }
    step.extra = std::move(extra);
    history_.settle(history_.commit(std::move(step)));
    history_.mark_saved();  // it is what the file holds
    syncUndo();
}

void ProjectViewModel::finishRecordedEdit() noexcept {
    if (recording_ != nullptr) recording_->written();
}

void ProjectViewModel::closeDragUndo() noexcept {
    drag_undo_.reset();  // let go where it started: the step goes
}

ProjectViewModel::EditOutcome ProjectViewModel::applyRecordedEdit(const edi::Edit& change, bool structural) {
    if (const QString pending = userEditRefusal(change); !pending.isEmpty())
        return {false, false, pending};
    const QPointer<ProjectViewModel> self(this);
    const bool before = std::exchange(recorded_edit_, true);
    const auto scope = qScopeGuard([self, before] { if (self) self->recorded_edit_ = before; });
    return applyEdit(change, structural);
}

ProjectViewModel::EditOutcome ProjectViewModel::applyEdit(const edi::Edit& change, bool structural, bool restoring) {
    // Undo puts a step back, and a view or an edit with no footprint changes nothing that is saved.
    if (restoring || applying_view_ || change.footprint().empty()) return writeEdit(change, structural, restoring);
    if (recording_ != nullptr) {
        recording_->widen(change.footprint());
        return writeEdit(change, structural, false);
    }
    const PublicationScope publication(*this);
    const QPointer<ProjectViewModel> self(this);
    const QString warning = tr("The edit was applied and Undo retained, but its presentation could not be completed");
    // One drag is one Undo step (edi ADR-0070): its first step records the project as the drag found it, the rest add
    // nothing, and the release trims that record to what the whole drag changed.
    const bool dragging = adjusting_ && !structural && !widget_input_executing_;
    if (dragging && drag_undo_ && drag_undo_->step() != 0 && drag_undo_->step() == newestStep()) {
        // A later move adds no step of its own: its change is the drag's, counted from before the drag's step, so a
        // refused calculation at the release undoes the whole drag.
        action_from_ = history_.next_undo()->from;
        return writeEdit(change, false, false);
    }
    std::shared_ptr<StepExtra> extra;
    if (applying_setting_) {
        extra = std::make_shared<StepExtra>();
        extra->setting = true;
    }
    // An edit that shows the staged fit (its playback's tick or relation, while it holds the project) is noted.
    std::optional<ShownEdit> shown;
    if (staged_fit_hold_ && !dragging && (widget_input_executing_ || assistant_edit_ != 0))
        shown = ShownEdit{fit_->stagedOwned(), edi::capture_relations(*project_), newestStep()};
    auto step = std::make_unique<StepRecorder>(*this, change.footprint(), std::move(extra));
    EditOutcome result = writeEdit(change, structural, false);
    if (!self || retired_) return result;
    if (result.applied && dragging) {
        step->detach();
        drag_undo_ = std::move(step);
    }
    step.reset();
    if (shown && result.applied) noteShownEdit(std::move(*shown));
    try { syncUndo(); }
    catch (...) {
        if (result.applied) {
            edit_publication_failed_ = true;
            result.published = false;
            result.message = warning;
            holdPublicationFailure(warning);
        } else throw;
    }
    return result;
}

ProjectViewModel::EditOutcome ProjectViewModel::populateEmptyProject(const std::shared_ptr<edi::EmptyProjectPopulation>& prepared) {
    const PublicationScope publication(*this);
    if (const QString pending = editReadinessRefusal(false); !pending.isEmpty()) return {false, false, pending};
    if (!edi::empty_for_population(*project_)) return {false, false, tr("The current project is no longer empty")};
    const auto edit = edi::Edit::populate_empty_project(*project_, prepared);
    const QPointer<ProjectViewModel> self(this);
    const QString warning = tr("The scientific graph was added and Undo retained, but its presentation was incomplete");
    const StepRecorder step(*this, edit.footprint());
    EditOutcome result = applyEdit(edit, true);
    if (!self || retired_) return result;
    try {
        if (prepared->committed()) {
            // Same explicit selection as the ordinary separate block imports.
            setCurrentStructureIndex(0);
            if (retired_) return result;
            setCurrentExperimentIndex(0);
            if (retired_) return result;
        }
        syncUndo();
    }
    catch (...) {
        if (!prepared->committed()) throw;
        result.applied = true; result.published = false; result.message = warning;
        edit_publication_failed_ = true; holdPublicationFailure(warning);
    }
    return result;
}

std::shared_ptr<ProjectViewModel::WidgetBackgroundInput> ProjectViewModel::prepareWidgetBackground(
    edi::ExperimentBase& experiment, const edi::BackgroundPointInput& expected) {
    if (const QString refusal = editReadinessRefusal(false); !refusal.isEmpty()) throw std::runtime_error(refusal.toStdString());
    auto input = std::make_shared<WidgetBackgroundInput>(); input->experiment = &experiment; input->expected = expected;
    if (expected.action != edi::BackgroundPointInput::Action::Add) {
        const auto row = std::find_if(experiment.background.begin(), experiment.background.end(),
            [&](const auto& point) { return point->id.value() == expected.id; });
        if (row == experiment.background.end()) throw std::invalid_argument("The original background member is unavailable");
        input->row = row->get();
    }
    input->outcome.message = tr("The original background control did not commit");
    widget_background_input_ = input; return input;
}
std::shared_ptr<ProjectViewModel::WidgetBackgroundInput> ProjectViewModel::prepareWidgetBackgroundRename(
    edi::ExperimentBase& experiment, edi::LineSegment& point, const std::string& id) {
    if (const QString refusal = editReadinessRefusal(false); !refusal.isEmpty()) throw std::runtime_error(refusal.toStdString());
    if (!currentExperiment() || currentExperiment()->experiment() != &experiment) throw std::invalid_argument("The original background experiment changed");
    auto input = std::make_shared<WidgetBackgroundInput>();
    input->experiment = &experiment; input->row = &point; input->rename = true; input->expected.id = id;
    input->outcome.message = tr("The original background ID control did not commit");
    widget_background_input_ = input; return input;
}
std::shared_ptr<ProjectViewModel::WidgetBackgroundInput> ProjectViewModel::prepareWidgetBackgroundNames(edi::ExperimentBase& experiment) {
    if(const QString pending=editReadinessRefusal(false);!pending.isEmpty())throw std::runtime_error(pending.toStdString());
    if(!currentExperiment() || currentExperiment()->experiment()!=&experiment)throw std::invalid_argument("The original background experiment changed");
    auto input=std::make_shared<WidgetBackgroundInput>();input->names=true;input->experiment=&experiment;
    input->members.reserve(experiment.background.size());
    for(const auto& point:experiment.background)input->members.push_back(point.get());
    input->outcome.message=tr("The original position-derived IDs action did not commit");widget_background_input_=input;return input;
}
void ProjectViewModel::finishWidgetBackground(const std::shared_ptr<WidgetBackgroundInput>& input) noexcept {
    if (widget_background_input_ == input) widget_background_input_.reset();
}
ProjectViewModel::EditOutcome ProjectViewModel::changeBackgroundPoint(
    edi::ExperimentBase& experiment, const edi::BackgroundPointInput& request, bool native_bounded) {
    const PublicationScope publication(*this);
    const QPointer<ProjectViewModel> self(this);
    const auto input = widget_background_input_;
    EditOutcome result;
    result.message = tr("The background point operation was refused");
    const bool previous = widget_input_executing_;
    std::shared_ptr<edi::BackgroundPointChange> prepared;
    try {
        using Limits = edi::assistant::Limits;
        if (input) {
            const auto& expected = input->expected;
            if (input->rename || input->consumed || input->experiment != &experiment || request.action != expected.action || request.id != expected.id ||
                (request.action != edi::BackgroundPointInput::Action::Remove && (request.position != expected.position ||
                 request.intensity != expected.intensity || request.free != expected.free)))
                throw std::invalid_argument("The actual background control differs from its original request");
            if (request.action != edi::BackgroundPointInput::Action::Add &&
                std::none_of(experiment.background.begin(), experiment.background.end(), [&](const auto& point) {
                    return point.get() == input->row && point->id.value() == request.id;
                })) throw std::invalid_argument("The original background member was replaced");
            input->consumed = true; widget_input_executing_ = true;
        }
        const auto release = qScopeGuard([self, previous] { if (self) self->widget_input_executing_ = previous; });
        // The point's cell in the table changes its position alone: that is an edit in place, as in a shown fit.
        const auto held = input || request.action != edi::BackgroundPointInput::Action::Update
            ? experiment.background.end()
            : std::find_if(experiment.background.begin(), experiment.background.end(),
                           [&](const auto& point) { return point->id.value() == request.id; });
        // The assistant's own request keeps the points sorted, so it writes the whole list (ADR-0059).
        const bool moved = !native_bounded && held != experiment.background.end() && (*held)->intensity.value.get() == request.intensity &&
                           (*held)->intensity.free.get() == request.free;
        const auto edit = moved ? edi::Edit::background_position(**held, request.position)
                                : edi::Edit::background_point(*project_, {});
        if (const QString refusal = userEditRefusal(edit); !refusal.isEmpty()) { result.message = refusal; if (input) input->outcome = result; return result; }
        if (!currentExperiment() || currentExperiment()->experiment() != &experiment)
            throw std::invalid_argument("The requested background bank is not the selected experiment");
        // Native packet/source/domain policy is caller-owned. Ordinary manual
        // simulation/extrapolation and stored keys use this same Edit/Undo path.
        const auto unbounded = std::numeric_limits<std::size_t>::max();
        // Every edit of the assistant's, shown on the table or not, keeps the points sorted. The row a shown one appends
        // first is the table's own and lies outside the measured range until its values are typed.
        const bool sorted = native_bounded || (input && request.action == edi::BackgroundPointInput::Action::Update);
        prepared = edi::prepare_background_point(*project_, experiment, request,
            sorted ? Limits::stream_items : unbounded, sorted ? Limits::id_bytes : unbounded,
            sorted ? edi::assistant::SelectedFileLimits::collection_bytes / sizeof(double) : unbounded,
            sorted ? Limits::stream_items : unbounded, sorted);
        if (input && request.action != edi::BackgroundPointInput::Action::Remove) {
            const auto row = std::find_if(prepared->after.begin(), prepared->after.end(),
                [&](const auto& point) { return point->id.value() == request.id; });
            if (row == prepared->after.end()) throw std::invalid_argument("The prepared background row is unavailable");
            input->result_row = row->get(); // Exact preowned replacement, before any model callback.
        }
        const auto written = moved ? edit : edi::Edit::background_point(*project_, prepared);
        const StepRecorder step(*this, written.footprint());
        result = applyEdit(written, true);
        if (input) input->outcome = result; // Actual committed/applied latch before presentation/readback.
        if (!self || retired_) return result;
        try { syncUndo(); }
        catch (...) {
            if (!result.applied) throw;
            result.published = false; result.message = tr("The background edit and Undo are retained; final presentation was incomplete");
            holdPublicationFailure(result.message);
        }
    } catch (...) {
        if (input && input->outcome.applied) result = input->outcome;
        if (prepared && prepared->committed) result.applied = true;
        if (!result.applied) {
            QString reason;
            try {
                throw;
            } catch (const std::exception& error) {
                reason = QString::fromUtf8(error.what());
            } catch (...) {
                reason = tr("unknown error");
            }
            result.message = tr("The background edit was refused: %1").arg(reason);
        }
        else { result.published = false; result.message = tr("The background edit was applied; final presentation was not confirmed"); }
    }
    if (input) input->outcome = result;
    return result;
}
ProjectEditor::BackgroundOutcome ProjectViewModel::edit_background_point(edi::ExperimentBase& experiment, const edi::BackgroundPointInput& request) {
    const QPointer<ProjectViewModel> self(this);
    const auto result = changeBackgroundPoint(experiment, request);
    if (self && !retired_ && !result.applied) setLastError(result.message);
    return {result.applied, result.published, result.message};
}
QString ProjectViewModel::rename_background_point(edi::ExperimentBase& experiment, edi::LineSegment& point, const std::string& id) {
    // The cell shows the last error as its reason; a rename that is taken leaves none.
    const auto refuse = [this](const QString& reason) { setLastError(reason); return reason; };
    if (const QString refusal = estimated_background_refusal(experiment); !refusal.isEmpty()) return refuse(refusal);
    const PublicationScope publication(*this);
    const auto input = widget_background_input_;
    const QPointer<ProjectViewModel> original(this);
    const bool previous = widget_input_executing_;
    if (input) {
        if (!input->rename || input->consumed || input->experiment != &experiment || input->row != &point || input->expected.id != id)
            return refuse(tr("A different background ID cannot enter the original control"));
        input->consumed = true; widget_input_executing_ = true;
    }
    const auto release = qScopeGuard([original, previous] { if (original) original->widget_input_executing_ = previous; });
    const edi::Edit edit = edi::Edit::background_id(point, id);
    if (const QString refusal = userEditRefusal(edit); !refusal.isEmpty()) return refuse(refusal);
    if (!currentExperiment() || currentExperiment()->experiment() != &experiment ||
        std::none_of(project_->experiments.begin(), project_->experiments.end(), [&](const auto& bank) { return bank.get() == &experiment; }))
        return refuse(tr("The background experiment was replaced or is not selected"));
    bool found = false;
    for (const auto& row : experiment.background) {
        found = found || row.get() == &point;
    }
    if (!found) return refuse(tr("The exact background row was replaced"));
    const QPointer<ProjectViewModel> self(this);
    const StepRecorder step(*this, edit.footprint());
    EditOutcome result = applyEdit(edit, true);
    if (input) input->outcome = result;
    if (!self || retired_) return result.applied ? QString{} : result.message;
    try { syncUndo(); } catch (...) { if (!result.applied) throw; holdPublicationFailure(tr("The background rename and Undo are retained")); }
    return refuse(result.applied ? QString{} : result.message);
}

void ProjectViewModel::forgetFreedMarks() {
    if (analysis_ != nullptr) analysis_->constraints()->forgetFreed();
}

// The tables tell of every change of their rows, and most leave this as it was.
void ProjectViewModel::rows_waiting_changed() {
    const bool waiting = rowsWaiting();
    if (std::exchange(rows_waited_, waiting) != waiting) emit rowsWaitingChanged();
}

bool ProjectViewModel::rowsWaiting() const {
    return (analysis_ != nullptr && analysis_->constraints()->holdsTyped()) ||
           std::ranges::any_of(experiment_models_, [](const ExperimentViewModel* experiment) { return experiment->excludedRegions()->holdsTyped(); });
}

QString ProjectViewModel::questionRefusal() const {
    if (analysis_ != nullptr && analysis_->constraints()->asking()) return analysis_->constraints()->questionRefusal();
    for (const ExperimentViewModel* experiment : experiment_models_)
        if (experiment->excludedRegions()->asking()) return experiment->excludedRegions()->questionRefusal();
    return {};
}

void ProjectViewModel::cancelQuestions() {
    if (analysis_ != nullptr) analysis_->constraints()->answer(false);
    for (const ExperimentViewModel* experiment : std::as_const(experiment_models_)) experiment->excludedRegions()->answer(false);
}

bool ProjectViewModel::leaveEntries() {
    const QPointer<ProjectViewModel> self(this);
    std::vector<QPointer<EntryTableModel>> tables;
    if (analysis_ != nullptr) tables.emplace_back(analysis_->constraints());
    for (const ExperimentViewModel* experiment : std::as_const(experiment_models_)) tables.emplace_back(experiment->excludedRegions());
    bool out = false;
    for (const QPointer<EntryTableModel>& table : tables) {
        if (!table) continue;
        const bool applied = table->leaveAll();
        if (!self) return false;
        if (table && table->asking()) return false;
        out = out || !applied;
    }
    if (out) emit rowsLeftOut();
    return true;
}

ProjectEditor::RelationOutcome ProjectViewModel::append_constraint(edi::Project& project, edi::ParameterConstraint&& complete, const ProjectEditor::RelationAction& action) {
    const PublicationScope publication(*this);
    if (&project != project_.get()) return {false, false, tr("The constraint project changed")};
    const auto input = widget_relation_input_;
    if (input) {
        if (input->consumed || input->expected.kind != RelationAction::Kind::ConstraintAppend || action.kind != input->expected.kind ||
            action.text != input->expected.text || action.expression != input->expected.expression || action.enabled != input->expected.enabled)
            return {false, false, tr("A different constraint control cannot enter the original native event")};
        input->consumed = true; // Before factory/history entry; no retry after entry.
        const QPointer<ProjectViewModel> self(this);
        const bool previous = widget_input_executing_;
        widget_input_executing_ = true;
        const auto release = qScopeGuard([self, previous] { if (self) self->widget_input_executing_ = previous; });
        input->outcome = applyRecordedEdit(edi::Edit::constraint_append(project, complete), true);
        return {input->outcome.applied, input->outcome.published, input->outcome.message, input->applied_result.constraint};
    }
    // A manual commit uses the same early pin without installing native input.
    edi::Edit::AppliedResult pin;
    auto* const previous = relation_result_;
    if (previous) return {false, false, tr("A constraint commit is already in progress")};
    // The guard below restores relation_result_ before pin goes out of scope.
    // cppcheck-suppress danglingLifetime
    relation_result_ = &pin;
    const QPointer<ProjectViewModel> self(this);
    const auto release = qScopeGuard([self, previous] { if (self) self->relation_result_ = previous; });
    const auto result = applyRecordedEdit(edi::Edit::constraint_append(project, complete), true);
    if (self && !retired_ && !result.applied) setLastError(result.message);
    return {result.applied, result.published, result.message, pin.constraint};
}

QString ProjectViewModel::apply_relation_edit(const edi::Edit& change) {
    const PublicationScope publication(*this);
    if (widget_relation_input_) return tr("A different relation action cannot enter the original native control");
    const EditOutcome result = applyRecordedEdit(change, true);
    if (!retired_ && !result.applied) setLastError(result.message);
    return result.applied ? QString{} : result.message;
}

QString ProjectViewModel::rename_structure(edi::Structure& structure, const std::string& name) {
    const PublicationScope publication(*this);
    const QPointer<ProjectViewModel> self(this);
    const StepRecorder step(*this, edi::Footprint::document());
    const QString refusal = apply_creation_control(edi::Edit::structure_name(structure, name), true,
        {CreationAction::Kind::StructureName,&structure,{},QString::fromStdString(name)});
    if (!self || retired_) return refusal;
    if (refusal.isEmpty()) syncUndo();
    return refusal;
}

QString ProjectViewModel::apply_calc_method(edi::Structure& structure, const std::string& token) {
    const PublicationScope publication(*this);
    const QPointer<ProjectViewModel> self(this);
    // The switch and the scale starts it gives are one Undo step (edi ADR-0114 §2), which puts back the structures, the
    // links with their scales and the extracted intensities as they were.
    const StepRecorder step(*this, edi::Footprint::document());
    auto outcome = std::make_shared<edi::CalcMethodOutcome>();
    const QString refusal = apply(edi::Edit::calc_method(*project_, structure, token, outcome), true);
    if (!self || retired_) return refusal;
    if (refusal.isEmpty()) {
        syncUndo();
        for (const std::string& experiment : outcome->unscaled) {
            emit message(tr("%1: no scale start could be worked out for the structure %2 after the switch to "
                            "Rietveld, so its scale is kept")
                             .arg(QString::fromStdString(experiment), QString::fromStdString(structure.name.value())));
        }
    }
    return refusal;
}

QString ProjectViewModel::rename_experiment(edi::Project& project, edi::ExperimentBase& experiment,
                                            const std::string& name) {
    const PublicationScope publication(*this);
    const QPointer<ProjectViewModel> self(this);
    const StepRecorder step(*this, edi::Footprint::document());
    const QString refusal = apply_creation_control(edi::Edit::rename_experiment(project, experiment, name), true,
        {CreationAction::Kind::ExperimentName, &experiment, {}, QString::fromStdString(name)});
    if (!self || retired_) return refusal;
    if (refusal.isEmpty()) syncUndo();
    return refusal;
}

bool ProjectViewModel::fitUndoAvailable() const {
    const StepExtra* newest = extraOf(history_.next_undo());
    const bool trial = newest != nullptr && newest->trial_restore != 0;
    // One a shown fit could not click stays for a later click, while nothing newer is on the project.
    if ((staged_undo_ && staged_fit_hold_) || stagedUndoReady() || trial)
        return !retired_ && !editing_ && !calculating() && fit_ && !fit_->running() && !fit_->nativeRunning() &&
            !fit_->presenting_ && can_undo_ && (trial || stagedUndoReady()) && criticalEditRefusal(true, true).isEmpty() &&
            editReadinessRefusal(true, true).isEmpty();
    return !retired_ && !editing_ && !calculating() && fit_ && !fit_->running() && !fit_->nativeRunning() &&
        !fit_->presenting_ && fit_->undo_attempt_ && fit_->undo_attempt_ == fit_->latest_attempt_ &&
        !edi::fits_a_scan(*project_) && can_undo_ && fit_->canUndo() &&
        extraOf(history_.next_undo()) != nullptr && extraOf(history_.next_undo())->fit &&
        criticalEditRefusal(true).isEmpty() && editReadinessRefusal(true).isEmpty();
}
std::shared_ptr<ProjectViewModel::FitUndoInput> ProjectViewModel::prepareFitUndo() {
    if (fit_undo_input_ || !fitUndoAvailable()) throw std::runtime_error("The latest adopted fit is not undoable");
    auto input = std::make_shared<FitUndoInput>();
    input->attempt = fit_->undo_attempt_;
    input->step = newestStep();
    fit_undo_input_ = input;
    emit undoPreparedChanged();
    return input;
}
void ProjectViewModel::finishFitUndo(const std::shared_ptr<FitUndoInput>& input) noexcept {
    if (!input || fit_undo_input_ != input) return;
    fit_undo_input_.reset();
    try { emit undoPreparedChanged(); } catch (...) {}
}

namespace {

bool holds_section(const std::vector<edi::Slot>& changes, edi::Section section) {
    return std::any_of(changes.begin(), changes.end(),
                       [section](const edi::Slot& slot) { return slot.section == section; });
}

}  // namespace

bool ProjectViewModel::showFitRecordPutBack(bool rows) {
    const QPointer<ProjectViewModel> self(this);
    if (scan_template_) scan_template_->fit_result.scan_results = project_->fit_result.scan_results;
    if (rows && scan_session_ != nullptr) {
        showScanResults();
        if (!self || retired_) return false;
    }
    if (fit_ != nullptr) {
        fit_->sync();
        if (!self || retired_) return false;
        // A scan shows its rows, or the single fit its run record names (showScanResults).
        if (!scan_) fit_->showRestoredRecord();
        if (!self || retired_) return false;
    }
    syncCorrelations();
    if (!self || retired_) return false;
    syncFitMarks(FitMarks::Renewed);
    return self && !retired_;
}

bool ProjectViewModel::putStepBack(const edi::Edit& edit, const StepExtra* extra, bool& done, EditOutcome* staged_back) {
    const QPointer<ProjectViewModel> self(this);
    if (extra != nullptr && extra->report) {
        done = write_report_settings(edit, true).isEmpty();
    } else {
        // As the edit went in: a setting leaves a shown dataset out of the template.
        const bool setting = std::exchange(applying_setting_, extra != nullptr && extra->setting);
        if (staged_back != nullptr) fit_undo_invoking_ = true;
        const EditOutcome went = applyEdit(edit, !applying_setting_, true);
        done = went.applied;
        if (staged_back != nullptr) *staged_back = went;
        if (!self) return false;
        applying_setting_ = setting;
    }
    return !self.isNull();
}

std::optional<std::vector<edi::Slot>> ProjectViewModel::stepChangesReadAgain(const edi::History::Step& step,
                                                                             edi::Side side,
                                                                             const QString& refusal_text) {
    QString unreadable;
    std::vector<edi::Slot> changes = readAgain(step.changes, side, unreadable);
    if (!unreadable.isEmpty()) {
        const QString message = refusal_text.arg(unreadable);
        setLastError(message);
        announceRefused(message);
        return std::nullopt;
    }
    return changes;
}

bool ProjectViewModel::undoStep(edi::History::Id going, const std::shared_ptr<edi::History::Extra>& step_extra,
                                bool& undone, QString& edited, EditOutcome* staged_back) {
    const QPointer<ProjectViewModel> self(this);
    const auto* extra = static_cast<const StepExtra*>(step_extra.get());
    const edi::History::Step& step = *history_.next_undo();
    bool fit_record = holds_section(step.changes, edi::Section::FitRecord) ||
                      holds_section(step.changes, edi::Section::FitShare);
    const bool data = holds_section(step.changes, edi::Section::Data) ||
                      holds_section(step.changes, edi::Section::Scan);
    const std::optional<std::vector<edi::Slot>> read = stepChangesReadAgain(
        step, edi::Side::Before, tr("Undo needs the measured data from its file again, which cannot be read: %1"));
    if (!read) return false;
    const std::vector<edi::Slot>& changes = *read;
    const edi::Edit edit = edi::Edit::restore_step(*project_, changes, edi::Side::Before, step.folder);
    // What changed again in the project's own record since a text was applied stays.
    std::vector<std::pair<std::string edi::ProjectMetadata::*, std::string>> newer;
    if (extra != nullptr && extra->metadata) {
        for (const auto field : {&edi::ProjectMetadata::name, &edi::ProjectMetadata::title,
                                 &edi::ProjectMetadata::description, &edi::ProjectMetadata::authors}) {
            if (project_->metadata.*field != (*extra->metadata).*field)
                newer.emplace_back(field, project_->metadata.*field);
        }
    }
    if (extra != nullptr) edited = extra->file;
    const bool to_template = goesToTemplate(extra);
    if (to_template)
        template_step_ = [&changes, folder = step.folder](edi::Project& project) {
            edi::restore_slots(project, changes, edi::Side::Before, folder);
        };
    if (!putStepBack(edit, extra, undone, staged_back)) return false;
    template_step_ = nullptr;
    // cppcheck-suppress identicalConditionAfterEarlyExit ; the calls above can delete it
    if (retired_) return false;
    if (undone && !newer.empty()) {
        for (auto& [field, value] : newer) {
            if (scan_template_) scan_template_->metadata.*field = value;
            project_->metadata.*field = std::move(value);
        }
        publishMetadata();
        if (!self || retired_) return false;
    }
    // The project put back shows the run of the change; the chosen one's view is made again.
    if (undone && to_template && scan_ && current_dataset_ >= 0) viewAfterStep(stepsBut(going));
    if (!self || retired_) return false;
    // A load clears the fit: none recorded means none before it, and one held now describes the loaded data.
    if (undone && extra != nullptr && extra->loaded && !fit_record && edi::recorded_fit(*project_).held()) {
        edi::clear_fit_result(*project_);
        fit_record = true;
    }
    if (undone && fit_record) {
        // A step with a run record shows the rows once that record is back (showRunRecord).
        if (!showFitRecordPutBack(extra == nullptr || !extra->run)) return false;
    }
    if (undone && data) {
        syncLoadState();
        syncDatasets();
    }
    if (undone && extra != nullptr && extra->shown_experiment >= 0 &&
        extra->shown_experiment < static_cast<int>(experiment_models_.size()))
        setCurrentExperimentIndex(extra->shown_experiment);
    if (!self) return false;
    return true;
}

bool ProjectViewModel::undoFitStep(edi::History::Id going, const StepExtra* extra, bool whole_trial, bool& undone) {
    const QPointer<ProjectViewModel> self(this);
    const std::vector<edi::Slot> changes = history_.next_undo()->changes;
    const bool to_template = goesToTemplate(extra);
    if (to_template)
        template_step_ = [this, &changes, whole_trial,
                          folder = history_.next_undo()->folder](edi::Project& project) {
            if (!whole_trial || !trial_opening_)
                return edi::restore_slots(project, changes, edi::Side::Before, folder);
            const edi::Project opened = trial_opening_->scan_template ? *trial_opening_->scan_template : *project_;
            project = opened;
            keepSavedPlace(project);
            keepDescriptions(project, opened);
        };
    fit_undo_invoking_ = true;
    undone = fit_->undo();
    if (!self) return false;
    template_step_ = nullptr;
    // cppcheck-suppress identicalConditionAfterEarlyExit ; the calls above can delete it
    if (retired_) return false;
    if (undone && to_template && scan_ && current_dataset_ >= 0) viewAfterStep(stepsBut(going));
    return true;
}

void ProjectViewModel::endDueCalculation(const EditCalculation& due) {
    const QPointer<ProjectViewModel> self(this);
    if (due.copy) due.copy->copy.release();
    QMetaObject::invokeMethod(
        this, [self, ended = due] { if (self) self->settleEdits(ended, tr("The change was undone")); },
        Qt::QueuedConnection);
    // The change before it is still undecided: the calculation of the project put back decides it.
    if (due.earlier && !edit_calculation_) {
        edit_calculation_ = *due.earlier;
        edit_calculation_->generation = preview_->newest_request();
    }
}

void ProjectViewModel::undo() {
    const PublicationScope publication(*this);
    if (fit_undo_invoking_) return; // A completed/retired prearm never becomes a nested manual Undo.
    closeDragUndo();
    const auto input = fit_undo_input_;
    if (input) {
        if (input->consumed || fit_undo_invoking_ || !fitUndoAvailable() || input->attempt != fit_->undo_attempt_ ||
            input->step != newestStep()) return;
        input->consumed = true;
    } else if (staged_fit_hold_ && !reversing_) {
        setLastError(shownFitRefusal());
        return;
    }
    const QPointer<ProjectViewModel> self(this);
    const auto release_input = qScopeGuard([self, input] {
        if (self && (!self->fit_undo_input_ || self->fit_undo_input_ == input)) self->fit_undo_invoking_ = false;
    });
    if (const QString critical = criticalEditRefusal(true); !critical.isEmpty()) { setLastError(critical); return; }
    if (refused_edit_ && !reversing_ && !input) {
        // The change to undo is the refused one, whose reversal is queued: it goes back now, as if never made.
        reverseRefusedEdit();
        return;
    }
    if (!reversing_ && oneWayUndecided()) {  // the steps before it are its rollback's until then
        syncUndoBlocked();
        if (!retired_) setLastError(undo_blocked_);
        return;
    }
    syncUndo();
    if (retired_) return;
    if (!can_undo_) {
        return;
    }
    if (const QString refusal = savedFitRefusal(); !refusal.isEmpty()) {
        setLastError(refusal);
        announceRefused(refusal);
        return;
    }
    if (input && (fit_undo_input_ != input || !fitUndoAvailable() || input->attempt != fit_->undo_attempt_)) return;
    // The newest record is kept until its reversal succeeds: a refused restore (a parameter it names was
    // removed or renamed since) leaves it in place, with the refusal as the message. A fit's undo can drop
    // its own entry on the way (its start state is gone once restored), so only a record still there goes.
    const edi::History::Id going = newestStep();
    const std::shared_ptr<edi::History::Extra> step_extra = history_.next_undo()->extra;  // kept while it is put back
    const auto* extra = static_cast<const StepExtra*>(step_extra.get());
    const bool fitted = extra != nullptr && (extra->fit || extra->staged);
    // The change whose calculation is still due is the step going back: set aside, so the edit that puts the step
    // back does not count it as an earlier action's, which would end its loads as loaded.
    std::optional<EditCalculation> due;
    if (edit_calculation_ && oneStepFrom(edit_calculation_->from)) due = std::exchange(edit_calculation_, std::nullopt);
    // A refused Undo, whichever way it returns, leaves it waiting for its calculation.
    const auto keep_due = qScopeGuard([self, &due] {
        ProjectViewModel* const model = self.data();
        if (model != nullptr && due && !model->edit_calculation_) model->edit_calculation_ = std::move(due);
    });
    bool undone = false;
    QString edited;  // a Text-tab apply's file, when that is what goes back
    // An Undo the assistant's fit that failed offered: the accepted project comes back, as the trial's restore does.
    if (extra != nullptr && extra->trial_restore != 0) {
        fit_undo_invoking_ = bool(input);
        undone = fit_->restoreAccepted(extra->trial_restore);
        if (!self || retired_) return;
        if (input && undone) input->outcome.applied = input->outcome.published = true;
        if (undone && history_.find(going) != nullptr) history_.drop(going);
        syncUndo();
        return;
    }
    // The Undo a shown staged fit offered for a result it did not keep: what goes back is the fit's own still.
    const bool staged_back = input && stagedUndoReady();
    const auto shown_owned = staged_back ? fit_->stagedOwned() : std::vector<std::pair<std::string, bool>>{};
    auto shown_before = staged_back ? edi::capture_relations(*project_) : edi::RelationsUndo{};
    const auto shown_were = staged_back ? writeIds() : std::map<std::string, std::array<std::uint64_t, 3>>{};
    const bool whole_trial = input && !staged_back && fit_->undoesTrial();
    if (whole_trial || (extra != nullptr && extra->run)) {
        const edi::History::Step& step = *history_.next_undo();
        const bool ready = whole_trial ? putTrialRecord([] {})
                                       : putRunRecord(static_cast<StepExtra&>(*step_extra), step.changes,
                                                      edi::Side::Before, step.folder);
        if (!self || retired_) return;
        if (!ready) return syncUndo();
        if (input && (fit_undo_input_ != input || !fitUndoAvailable() || input->attempt != fit_->undo_attempt_)) return;
    }
    // The assistant's Undo goes back to the accepted state, which its trial can be several steps from.
    if (extra == nullptr || !(extra->fit && input)) {
        if (!undoStep(going, step_extra, undone, edited, staged_back ? &input->outcome : nullptr)) return;
    } else {
        if (!undoFitStep(going, extra, whole_trial, undone)) return;
    }
    if (!self || retired_) return;
    if (staged_back && undone) {
        // What went back is the shown fit's own still.
        fit_->stagedWrote(shown_owned);
        // The step writes every field of the parts it holds, the Free boxes the playback ticked among them: one that
        // was the playback's before it is the playback's after.
        const auto now = writeIds();
        for (auto& write : staged_writes_)
            for (auto& [name, held] : write.written) {
                const auto was = shown_were.find(name), is = now.find(name);
                if (was == shown_were.end() || is == now.end()) continue;
                for (std::size_t field = 0; field < held.size(); ++field)
                    if (held[field] == was->second[field]) held[field] = is->second[field];
            }
        std::erase_if(staged_writes_, [going](const auto& write) { return !write.stage && write.step == going; });
        staged_writes_.push_back({going, std::move(shown_before), edi::capture_relations(*project_), {}, true});
        staged_undo_.reset();
        if (!self || retired_) return;
    }
    if (whole_trial && undone) {
        showTrialRecord();
        if (!self) return;
    } else if (extra != nullptr && extra->run) {
        if (undone) showRunRecord(*extra, edi::Side::Before);
        else if (extra->run->known) holdPublicationFailure(tr("The fit's Undo changed the scan's run record but not the project: reopen the project"));
        if (!self) return;
    }
    if (retired_) return;
    // A fit's own Undo can have dropped its step on the way.
    if (undone && newestStep() == going) {
        history_.undone(going);
        if (fitted && !input) fit_->followHistory();
    }
    if (undone) followLinkedLoad(going, false);
    if (!self || retired_) return;
    // Back at what was last saved, the project has nothing left to save.
    if (undone && modified_ && !unrecorded_change_ && !history_.modified()) {
        modified_ = false;
        emit modifiedChanged();
        if (!self || retired_) return;
    }
    // That change went back: its loads end here, not loaded, and a copied folder goes with them, so the calculation
    // of the project put back answers none of them.
    if (due && undone && newestStep() != going) {
        endDueCalculation(*due);
        due.reset();
    }
    syncUndo();
    // A Text-tab edit taken back: the file's warnings are those of the state restored.
    if (undone && !edited.isEmpty() && !retired_) reportFileWarnings(edited);
}

void ProjectViewModel::refreshCategories() {
    if (retired_) return;
    // Each block's generated groups follow its file as it is now (invalidateTexts).
    for (StructureViewModel* structure : structure_models_) {
        structure->categories()->refresh();
        if (retired_) return;
    }
    for (ExperimentViewModel* experiment : experiment_models_) {
        experiment->categories()->refresh();
        if (retired_) return;
    }
    analysis_->categories()->refresh();
    if (retired_) return;
    categories_->refresh();
    if (retired_) return;
    report_categories_->refresh();
}

void ProjectViewModel::syncCategories() {
    // The standard uncertainties have their designed group here, the report's settings theirs on the Report page.
    categories_->setCategories({edi::Category{"su_format"}, edi::Category{"report"}},
                               [this] { return metadata_text_->discoveryText().toStdString(); });
    // The report's settings have their designed group on the Report page; what else its file holds (the saved
    // reports) gets a group made from the dictionary there.
    report_categories_->setCategories({edi::Category{"report"}}, [this] { return report_text_->text().toStdString(); });
}

void ProjectViewModel::showStructureView() {
    // One set of view settings for every structure, the project's: switching structures keeps them, and a change is
    // saved in project.edi.
    showing_view_ = true;
    structure_view_options_->setFromView(project_->structure_view.get());
    showing_view_ = false;
}

void ProjectViewModel::keepStructureView() {
    const PublicationScope publication(*this);
    if (showing_view_) {
        return;
    }
    std::map<std::string, std::string> view = structure_view_options_->toView();
    // A setting the file does not save yet (a polyhedra item crysta's dictionary lacks) changes nothing here.
    if (view == project_->structure_view.get()) {
        return;
    }
    const edi::Edit change = edi::Edit::structure_view(*project_, std::move(view));
    if (!holdForShownFit(change).isEmpty()) return showStructureView();
    QString refusal = criticalEditRefusal();
    if (refusal.isEmpty()) refusal = pendingFullRefusal();
    if (!refusal.isEmpty()) {
        showStructureView();
        announceRefused(refusal);
        return;
    }
    StepRecorder step(*this, change.footprint());
    editing_ = true;
    const auto release = qScopeGuard([this] { editing_ = false; });
    notifyProjectEdited();
    if (retired_) return;
    change();
    step.written();
    endShownFitForEdit();
    saved_files_.reset();
    discovered_files_.reset();
    invalidateTexts();
    setModified(true, true);
    syncUndo();
}

namespace {
// How many lines `text` has: one per line break, and one more for a last line without one.
int line_count(const std::string& text) {
    return static_cast<int>(std::count(text.begin(), text.end(), '\n')) + (!text.empty() && !text.ends_with('\n') ? 1 : 0);
}

// The line of the text as the Text tab shows it that `line` of the text the reader read falls on. The read text is
// the shown one with the CIF 2.0 heading put back and each block's output categories appended (BlockText::withOutputs),
// and an experiment file of several blocks is read a block at a time, each with the heading (edi ADR-0134), so `line`
// counts within block `block`. A line among the appended outputs counts as the block's last shown line. 0 when the
// two texts do not have the same blocks.
int shown_line(const std::string& applied, const std::string& shown, int block, int line) {
    const std::vector<std::string> applied_blocks = edi::data_block_sections(applied);
    const std::vector<std::string> shown_blocks = edi::data_block_sections(shown);
    if (applied_blocks.size() != shown_blocks.size() || block < 0 || static_cast<std::size_t>(block) >= shown_blocks.size())
        return 0;
    const bool heading = edi::has_cif2_heading(applied) && !edi::has_cif2_heading(shown);
    // The heading is the first line of the first block's text and is put before every later block the reader reads.
    int within = line - (heading ? 1 : 0);
    int before = 0;
    for (int k = 0; k < block; ++k) before += line_count(shown_blocks[static_cast<std::size_t>(k)]);
    return before + std::clamp(within, 1, std::max(1, line_count(shown_blocks[static_cast<std::size_t>(block)])));
}

// `refusal` with its "CIF line N: " naming the shown text's line instead: the block the reader stopped in is the first
// whose text it refuses on its own. A refusal of a value names no line; the edit without which `read` says it no more
// gives it (`current` is the file as it is now).
QString with_shown_line(QString refusal, const std::string& applied, const std::string& shown, const std::string& file,
                        const std::string& current, const edi::TextReader& read = {}) {
    static const QRegularExpression cif_line(QStringLiteral("CIF line (\\d+): "));
    const QRegularExpressionMatch match = cif_line.match(refusal);
    if (!match.hasMatch()) {
        std::optional<edi::UnappliedItem> item;
        try {
            item = edi::text_refusal_item(applied, current, refusal.toStdString(),
                                          file.starts_with("structures/") || file.starts_with("experiments/"), read);
        } catch (const std::exception&) {
            return refusal;  // a text the lexer refuses is refused with its line
        }
        const int line = item ? shown_line(applied, shown, item->block, item->line) : 0;
        if (line <= 0) return refusal;
        const QString prefix = QString::fromStdString(file) + QStringLiteral(": ");
        const qsizetype at = refusal.startsWith(prefix) ? prefix.size() : 0;
        return refusal.left(at) + QCoreApplication::translate("ProjectViewModel", "Line %1: ").arg(line) + refusal.mid(at);
    }
    const std::vector<std::string> blocks = edi::data_block_sections(applied);
    int block = 0;
    if (blocks.size() > 1) {
        const bool experiment = file.starts_with("experiments/");
        for (std::size_t k = 0; k < blocks.size(); ++k) {
            const std::string text = k == 0 || !edi::has_cif2_heading(applied) ? blocks[k] : edi::with_cif2_heading_line(blocks[k]);
            if (!edi::text_block_refusal(text, file, experiment).empty()) {
                block = static_cast<int>(k);
                break;
            }
        }
    }
    const int line = shown_line(applied, shown, block, match.captured(1).toInt());
    if (line <= 0) return refusal;
    return refusal.left(match.capturedStart()) + QCoreApplication::translate("ProjectViewModel", "Line %1: ").arg(line) +
           refusal.mid(match.capturedEnd());
}

// Why `applied_text` is not applied when it names a category edi does not know; `shown` is the text as the tab shows it.
std::optional<QString> unknown_category_refusal(const QString& file, const std::string& applied_text, const std::string& shown,
                                                const std::function<QString(const char*)>& read_refusal) {
    // The structure reader also holds imported ISODISTORT loops. The readback below checks those items.
    const bool structure_file = file.startsWith(QStringLiteral("structures/"));
    const bool block_file = structure_file || file.startsWith(QStringLiteral("experiments/"));
    // The scan reads the text with the lexer (text_tag_items), which refuses a text it cannot read (an unterminated
    // quoted value, say) as the reader below would: that refusal, with its line, is the answer then, whatever the
    // category names say.
    try {
        for (const std::string& id : edi::text_category_ids(applied_text)) {
            // What the program records can have no label (_edi_parent_identity); typed, recorded_item_refusal names it.
            if (!(structure_file && id.starts_with("iso_")) && !edi::category_is_recorded(id) && edi::category_label(id).empty()) {
                // The category's first tag as the lexer reads it, so a comment spelling it earlier does not count.
                const std::vector<edi::UnappliedItem> tags = edi::text_tag_items(applied_text, block_file);
                const std::string prefix = edi::ascii_lower("_" + id + ".");
                const auto tag = std::find_if(tags.begin(), tags.end(), [&prefix](const edi::UnappliedItem& item) { return item.name.starts_with(prefix); });
                const int line = tag == tags.end() ? 0 : shown_line(applied_text, shown, tag->block, tag->line);
                const QString refusal = ProjectViewModel::tr("Unknown category '_%1'").arg(QString::fromStdString(id));
                return line > 0 ? ProjectViewModel::tr("Line %1: ").arg(line) + refusal : refusal;
            }
        }
    } catch (const std::exception& refusal) {
        return read_refusal(refusal.what());
    }
    return std::nullopt;
}

// Why the text as typed is not applied when it holds what only a fit, the program or an import writes: read before the
// project's own rows are joined to it, as a block without such rows would take the typed ones. `typed` has the file's
// CIF 2.0 heading, `shown` is what the tab shows. A text the lexer refuses is left to the reader.
std::optional<QString> recorded_item_refusal(const QString& file, const std::string& typed, const std::string& shown) {
    const bool block_file = file.startsWith(QStringLiteral("structures/")) || file.startsWith(QStringLiteral("experiments/"));
    try {
        for (const edi::UnappliedItem& item : edi::text_tag_items(typed, block_file)) {
            if (!edi::category_is_recorded(item.name.substr(1, item.name.find('.') - 1))) continue;
            return ProjectViewModel::tr("Line %1: ").arg(shown_line(typed, shown, item.block, item.line)) +
                   ProjectViewModel::tr("%1 is written by a fit, an import or the program, so this text cannot set it")
                       .arg(QString::fromStdString(item.name));
        }
    } catch (const std::exception&) {
        return std::nullopt;
    }
    return std::nullopt;
}

// The structures that hold fewer extracted intensities than before though they still extract them: a new symmetry joined
// some (edi::rekey_extracted_intensities).
struct JoinedIntensities {
    QString structure;
    std::size_t before = 0, after = 0;
};
std::vector<JoinedIntensities> joined_intensities(const edi::Project& project, const edi::Project& read) {
    const auto rows_of = [](const edi::Project& held, const std::string& structure) {
        std::size_t rows = 0;
        for (const auto& experiment : held.experiments)
            rows += static_cast<std::size_t>(std::ranges::count_if(experiment->extracted_intensities, [&](const auto& row) { return row->structure_id.value() == structure; }));
        return rows;
    };
    std::vector<JoinedIntensities> joined;
    for (const auto& structure : read.structures) {
        const std::string& name = structure->name.value();
        const std::size_t before = rows_of(project, name), after = rows_of(read, name);
        if (after > 0 && after < before) joined.push_back({QString::fromStdString(name), before, after});
    }
    return joined;
}

// Why the project does not take the text's blocks: a changed name, or a changed type of a measured experiment.
std::optional<QString> changed_block_refusal(const edi::Project& project, const edi::Project& read) {
    // A block keeps its name: a rename is made on its page, where its references follow it.
    const auto names = [](const auto& blocks) {
        QStringList out;
        for (const auto& block : blocks) {
            out.append(QString::fromStdString(block->name.value()));
        }
        return out;
    };
    if (names(read.structures) != names(project.structures) || names(read.experiments) != names(project.experiments)) {
        return ProjectViewModel::tr("A block's name is changed on its page, not in the text");
    }
    // An experiment's fixed categories keep their values, whichever surface wrote the text (edi::fixed_categories).
    for (std::size_t index = 0; index < project.experiments.size(); ++index) {
        const edi::ExperimentBase& held = *project.experiments[index];
        const edi::ExperimentType& was = held.experiment_type;
        const edi::ExperimentType& now = read.experiments[index]->experiment_type;
        const bool fixed = !edi::fixed_categories(held).empty();
        if (fixed && (was.effective_sample_form() != now.effective_sample_form() ||
                      was.effective_beam_mode() != now.effective_beam_mode() ||
                      was.effective_radiation_probe() != now.effective_radiation_probe() ||
                      was.effective_scattering_type() != now.effective_scattering_type())) {
            return ProjectViewModel::tr("The type of experiment '%1' is fixed once it holds measured data")
                .arg(QString::fromStdString(held.name.value()));
        }
    }
    return std::nullopt;
}
}  // namespace

std::optional<QString> ProjectViewModel::unappliedItemsRefusal(const edi::Project& read, const QString& file,
                                                               const std::string& applied_text, const std::string& shown,
                                                               const edi::ModeFamilyTextResult& mode_families,
                                                               const std::function<QString(const char*)>& read_refusal) const {
    // An item the read project does not write back (one no reader takes, in any category) is refused, not lost.
    // An item given twice is refused too: which one would apply is not the user's to guess.
    try {
        const edi::UnappliedItems refused =
            edi::unapplied_items(read, file.toStdString(), applied_text,
                                 file == QLatin1String("reports/report.edi") ? edi::report_settings_text(*project_)
                                                                             : savedFile(file.toStdString()),
                                 mode_families);
        // Each item under its own block, in the text's order: "_a, _b" for a file of one block, "block d1: _a; block
        // d2: _c" for one of several, so no item is listed under another block's name.
        const auto listed = [](const std::vector<edi::UnappliedItem>& items) {
            QStringList parts;
            for (std::size_t i = 0; i < items.size();) {
                const edi::UnappliedItem& first = items[i];
                QStringList names;
                for (; i < items.size() && items[i].block == first.block; ++i) names.append(QString::fromStdString(items[i].name));
                parts.append(first.block_name.empty() ? names.join(QStringLiteral(", "))
                                                      : tr("block %1: %2").arg(QString::fromStdString(first.block_name), names.join(QStringLiteral(", "))));
            }
            return parts.join(QStringLiteral("; "));
        };
        // The check says which block the first item is in and its line there; the line is mapped to the shown text.
        const auto at_item = [&](const edi::UnappliedItem& item, const QString& refusal) {
            const int line = shown_line(applied_text, shown, item.block, item.line);
            return line > 0 ? tr("Line %1: ").arg(line) + refusal : refusal;
        };
        if (!refused.unknown.empty()) {
            return at_item(refused.unknown.front(), tr("Not an item this file holds: %1").arg(listed(refused.unknown)));
        }
        if (!refused.repeated.empty()) {
            return at_item(refused.repeated.front(), tr("An item given more than once: %1").arg(listed(refused.repeated)));
        }
    } catch (const std::exception& refusal) {
        return read_refusal(refusal.what());
    }
    return std::nullopt;
}

bool ProjectViewModel::agreedToChangeData(const QString& file, const QString& given, const QString& shown_text,
                                          const std::vector<std::string>& changed_data) {
    const auto target = [this, changed_data, file, given] {
        std::vector<std::size_t> blocks;
        for (std::size_t at = 0; at < project_->experiments.size(); ++at)
            if (std::ranges::find(changed_data, project_->experiments[at]->name.value()) != changed_data.end())
                blocks.push_back(at);
        return measuredTarget(blocks) + file.toUtf8() + '\n' +
               QCryptographicHash::hash(given.toUtf8(), QCryptographicHash::Sha256);
    };
    // Who asked for the text goes on, or stays, with the outcome (whenTextSettled).
    const auto settled = std::make_shared<QJSValue>();
    const auto tell = [settled](const QString& outcome) {
        if (!settled->isCallable()) return false;
        (void)QJSValue(*settled).call({QJSValue(outcome)});
        return true;
    };
    const auto again = [this, file, given, shown_text, settled, tell] {
        const QPointer<ProjectViewModel> self(this);
        // NOLINTNEXTLINE(clang-analyzer-core.CallAndMessage): the analyzer takes this object for null; it is the one running
        const QString refusal = applyText(file, given, shown_text);
        if (!self || retired_) return;
        if (text_asked_) {  // the data changed since and it asks anew, or its calculation is due
            if (text_settled_) *text_settled_ = *settled;
            return;
        }
        if (tell(refusal) || refusal.isEmpty() || !self || retired_) return;
        setLastError(refusal);
        announceRefused(refusal);
    };
    const auto declined = [this, settled, tell] {
        if (text_settled_ == settled) text_asked_ = false;
        (void)tell(tr("The measured data were kept, so the text is not applied"));
    };
    if (!agreedOneWay({QStringLiteral("text.replaceData"), tr("Change the measured data"),
                       tr("The text changes or removes measured data."), target, again, declined})) {
        text_settled_ = settled;
        text_asked_ = true;
        return false;
    }
    return true;
}

void ProjectViewModel::tellTextOnceCalculated(const QString& file) {
    if (edit_calculation_ && edit_calculation_->from == action_from_) {
        // The text stands once its calculation is accepted: who applied it is told then (whenTextSettled).
        const auto settled = std::make_shared<QJSValue>();
        edit_calculation_->told.push_back([this, file, settled](const QString& refusal) {
            if (text_settled_ == settled) text_asked_ = false;
            keepTextRefusal(file, refusal);
            if (settled->isCallable()) (void)QJSValue(*settled).call({QJSValue(refusal)});
        });
        text_settled_ = settled;
        text_asked_ = true;
    }
}

QString ProjectViewModel::applyText(const QString& file, const QString& given, const QString& shown) {
    const QPointer<ProjectViewModel> self(this);
    const QString refusal = applyTextRefusal(file, given, shown);
    // A text that waits for the user's answer, or for its calculation, is not refused (textApplyAsked).
    if (self && !retired_) keepTextRefusal(file, text_asked_ ? QString() : refusal);
    return refusal;
}

// Messages carries the refusal while the edit stands (edi ADR-0017 §7); an applied text takes the file's entry away.
void ProjectViewModel::keepTextRefusal(const QString& file, const QString& refusal) {
    if (text_refusals_.value(file) == refusal) return;
    if (refusal.isEmpty()) {
        text_refusals_.remove(file);
    } else {
        text_refusals_.insert(file, refusal);
    }
    emit textRefusalsChanged();
}

void ProjectViewModel::dropTextRefusal(const QString& file) { keepTextRefusal(file, {}); }

QString ProjectViewModel::applyTextRefusal(const QString& file, const QString& given, const QString& shown_text) {
    text_asked_ = false;
    if (heldForShownFit()) return shownFitEditRefusal();
    // The Text tab never shows the CIF 2.0 heading (BlockText): a text without it gets the file's back, so a CIF2
    // list in it still reads.
    const bool headed = edi::has_cif2_heading(savedFile(file.toStdString()));
    const auto as_read = [headed](const QString& text) { return headed ? edi::with_cif2_heading_line(text.toStdString()) : text.toStdString(); };
    const std::string applied_text = as_read(given);
    // A refusal names the line of the text as the tab shows it, when the tab gave that text.
    const std::string shown = shown_text.isEmpty() ? given.toStdString() : shown_text.toStdString();
    const edi::TextReader read_again = [&](const std::string& text) {
        std::vector<std::string> said;
        std::vector<std::string> modes, data;
        edi::ModeFamilyTextResult families;
        try {
            (void)edi::project_with_file_text(
                *project_, file.toStdString(), text,
                edi::SourcedWarningSink([&](const std::string&, const std::string& warning) { said.push_back(warning); }),
                &modes, &families, &data);
        } catch (const std::exception& refusal) {
            said.push_back(refusal.what());
        }
        return said;
    };
    const auto read_refusal = [&](const char* what) {
        return with_shown_line(QString::fromUtf8(what), applied_text, shown, file.toStdString(),
                               savedFile(file.toStdString()), read_again);
    };
    if (const auto refusal = unknown_category_refusal(file, applied_text, shown, read_refusal)) return *refusal;
    if (const auto refusal = recorded_item_refusal(file, as_read(shown_text), shown)) return *refusal;
    // What the reader only warns about in this file (an item it does not know, a value it reads in another way) is
    // not applied either: the text is applied only as it is read. A warning about another file (a value of another
    // block outside its range, say) does not block this one: it goes to Messages, once, and leaves when it no longer
    // occurs. A warning no one file is the source of counts as this file's.
    std::optional<edi::Project> read;
    QStringList warnings;
    QStringList other_files;
    QStringList other_texts;
    std::vector<std::string> changed_modes;
    edi::ModeFamilyTextResult mode_families;
    std::vector<std::string> changed_data;
    const std::string applied = file.toStdString();
    try {
        read = edi::project_with_file_text(
            *project_, applied, applied_text,
            edi::SourcedWarningSink([&](const std::string& source, const std::string& warning) {
                if (source.empty() || source == applied) {
                    warnings.append(QString::fromStdString(warning));
                } else {
                    other_files.append(QString::fromStdString(source));
                    other_texts.append(QString::fromStdString(warning));
                }
            }), &changed_modes, &mode_families, &changed_data);
    } catch (const std::exception& refusal) {
        return read_refusal(refusal.what());
    }
    if (!warnings.isEmpty()) {
        for (QString& warning : warnings) warning = with_shown_line(warning, applied_text, shown, file.toStdString(), savedFile(file.toStdString()), read_again);
        return warnings.join(QLatin1Char('\n'));
    }
    if (const auto refusal = unappliedItemsRefusal(*read, file, applied_text, shown, mode_families, read_refusal)) return *refusal;
    if (const auto refusal = changed_block_refusal(*project_, *read)) return *refusal;
    auto extra = std::make_shared<StepExtra>();
    extra->file = file;
    if (!changed_data.empty()) {
        if (!agreedToChangeData(file, given, shown_text, changed_data))
            return tr("Confirm the change of the measured data to apply this text");
        edi::clear_fit_result(*read);  // it described the data as they were
    }
    const std::vector<JoinedIntensities> joined = joined_intensities(*project_, *read);
    const StepRecorder step(*this, edi::Footprint::loaded(), extra);
    QString error = apply(edi::Edit::replace_project(*project_, std::move(*read)).as_held(), true);
    if (!error.isEmpty()) {
        return error;
    }
    syncFitMarks(FitMarks::Renewed);
    if (file == QLatin1String("project.edi")) extra->metadata = project_->metadata;
    tellTextOnceCalculated(file);
    syncUndo();
    if (retired_) return {};
    // Messages follow the state the project took, never a refused one.
    QStringList rebased;
    for (const auto& family : mode_families.rebased) rebased.append(QString::fromStdString(family));
    announce_mode_reference_change(rebased);
    if (retired_) return {};
    for (const auto& [structure, before, after] : joined) {
        emit information(tr("The new symmetry of '%1' makes reflections equal: its %2 extracted intensities are now %3, each joined one the mean.")
                             .arg(structure).arg(before).arg(after));
        if (retired_) return {};
    }
    if (!changed_modes.empty()) {
        QStringList families;
        for (const auto& family : changed_modes) families.append(QString::fromStdString(family));
        emit information(tr("The text replaced mode bases (%1). Previous fit starts and relations for those bases were discarded.")
                             .arg(families.join(QStringLiteral(", "))));
        if (retired_) return {};
    }
    emit fileWarnings(file, other_files, other_texts);
    return {};
}

void ProjectViewModel::reportFileWarnings(const QString& file) {
    QStringList files;
    QStringList texts;
    const std::string relative = file.toStdString();
    try {
        edi::project_with_file_text(*project_, relative, savedFile(relative),
                                    edi::SourcedWarningSink([&](const std::string& source, const std::string& warning) {
                                        files.append(QString::fromStdString(source.empty() ? relative : source));
                                        texts.append(QString::fromStdString(warning));
                                    }));
    } catch (const std::exception&) {
        return;  // a state the reader refuses leaves Messages as they are
    }
    emit fileWarnings(file, files, texts);
}

void ProjectViewModel::keepSavedPlace(edi::Project& earlier) const {
    if (!project_->path.empty()) {
        // Saved since: what it links is found from the folder the last save wrote, what it holds is in that folder.
        if (earlier.path != project_->path || (!earlier.scan_data_root.empty() && project_->scan_data_root.empty()))
            edi::adopt_save_location(earlier, project_->path);
        // A scan linked online names a folder of the project that is not there (check_linked_scan_declaration), and a
        // save can have put copies in the one it named.
        if (edi::linked_scan_experiment(earlier) != nullptr) {
            const std::string named = earlier.sequential_fit.data_dir;
            const QDir root(QString::fromStdString(project_->path));
            for (int n = 2; root.exists(QString::fromStdString(earlier.sequential_fit.data_dir)); ++n)
                earlier.sequential_fit.data_dir = named + "_" + std::to_string(n);
        }
    }
    earlier.metadata = project_->metadata;
}

QString ProjectViewModel::restoreProject(const edi::Project& accepted) {
    const PublicationScope publication(*this);
    // Automatic rollback must leave a failed publication for Undo to recover.
    if (const QString pending = editReadinessRefusal(false, true); !pending.isEmpty()) return pending;
    // A trial's own steps go with it, so its end is no step.
    const bool trial = history_.trial_open();
    std::optional<StepRecorder> step;
    if (!trial) step.emplace(*this, edi::Footprint::loaded());
    edi::Project restored(accepted);
    keepSavedPlace(restored);
    if (trial) {
        keepDescriptions(restored, accepted);
        if (scan_template_ && trial_opening_)
            template_step_ = [this, held = trial_opening_->scan_template, &accepted](edi::Project& project) {
                project = held ? *held : accepted;
                keepSavedPlace(project);
                keepDescriptions(project, held ? *held : accepted);
            };
    }
    const QPointer<ProjectViewModel> self(this);
    const auto result = applyEdit(edi::Edit::replace_project(*project_, std::move(restored)).as_held(), true, true);
    if (!self) return {};
    template_step_ = nullptr;
    QString error = result.applied ? QString{} : result.message;
    if (!error.isEmpty()) return error;
    syncUndo();
    return {};
}

void ProjectViewModel::syncUndo() {
    if (retired_) return;
    // Nothing is undone while a fit runs, as nothing is edited then. A fit only the shown model took is gone from it
    // once another dataset is shown.
    const bool running = fit_ != nullptr && fit_->running();
    const auto elsewhere = [this](const edi::History::Step* step) {
        const StepExtra* extra = extraOf(step);
        return extra != nullptr && extra->shown_dataset >= 0 && extra->shown_dataset != projected_dataset_;
    };
    while (!running && elsewhere(history_.next_undo())) history_.drop(newestStep());
    const bool can_undo = !running && history_.next_undo() != nullptr;
    const QString undo_label = can_undo ? stepLabel(history_.next_undo()) : QString();
    const bool undo_named = std::exchange(undo_label_, undo_label) != undo_label;
    if (std::exchange(can_undo_, can_undo) != can_undo) emit canUndoChanged();
    if (retired_) return;
    if (undo_named) emit undoLabelChanged();
    if (retired_) return;
    const bool can_redo = !running && history_.next_redo() != nullptr && !elsewhere(history_.next_redo());
    const QString redo_label = can_redo ? stepLabel(history_.next_redo()) : QString();
    const bool redo_named = std::exchange(redo_label_, redo_label) != redo_label;
    if (std::exchange(can_redo_, can_redo) != can_redo) emit canRedoChanged();
    if (retired_) return;
    if (redo_named) emit redoLabelChanged();
    if (!retired_) syncUndoBlocked();
}

void ProjectViewModel::syncUndoBlocked() {
    if (retired_) return;
    QString blocked = !results_missing_.isEmpty()    ? results_missing_
                      : !record_unsettled_.isEmpty() ? record_unsettled_
                      : unapplied_                   ? unappliedRefusal()
                                                      : operationRefusal();
    if (fit_ != nullptr && (fit_->running() || fit_->waitingForData()))
        blocked = tr("A fit is running: wait for it to finish, or stop it, before you undo or redo");
    else if (blocked.isEmpty() && staged_fit_hold_)
        blocked = shownFitRefusal();
    else if (blocked.isEmpty() && !refused_edit_ && !reversing_ && oneWayUndecided())
        blocked = tr("The last change is still being calculated: it cannot be undone");
    else if (blocked.isEmpty() && fit_ != nullptr && fit_->trialLocks())
        blocked = trialLockRefusal();
    else if (blocked.isEmpty() && view_applied_ != view_request_)
        blocked = tr("The chosen dataset is still being read");
    else if (blocked.isEmpty() && scan_ && current_dataset_ >= 0 && projected_dataset_ != current_dataset_)
        blocked = tr("The chosen dataset could not be shown: choose it again, or another");
    if (blocked == undo_blocked_) return;
    undo_blocked_ = blocked;
    emit undoBlockedChanged();
}

QString ProjectViewModel::stepLabel(const edi::History::Step* step) {
    const StepExtra* extra = extraOf(step);
    if (step->assistant) {
        edi::History::Step own = *step;
        own.assistant = false;
        return tr("%1 (assistant)").arg(stepLabel(&own));
    }
    if (step->partly && (extra == nullptr || !extra->fitted_values)) {
        edi::History::Step whole = *step;
        whole.partly = false;
        return tr("%1 (partly)").arg(stepLabel(&whole));  // an edit with no way back took some of it
    }
    if (extra != nullptr && (extra->fit || extra->staged || extra->staged_back || extra->trial_restore != 0))
        return tr("Fit");
    if (extra != nullptr && extra->fitted_values) return tr("Fitted values");
    if (extra != nullptr && extra->created) return tr("Create experiment");
    if (extra != nullptr && extra->loaded) return tr("Load data");
    if (extra != nullptr && !extra->file.isEmpty()) return tr("Text edit");
    if (extra != nullptr && extra->report) return tr("Report settings");
    std::set<edi::Section> sections;
    for (const edi::Slot& slot : step->changes) sections.insert(slot.section);
    if (sections.size() != 1) return tr("Edit");
    // A section that is one dictionary category is named as the category is.
    const auto title = [](const char* category) { return QString::fromStdString(edi::category_label(category)); };
    switch (*sections.begin()) {
        case edi::Section::Order: return tr("Structures and experiments");
        case edi::Section::Metadata: return tr("Project details");
        case edi::Section::Settings: return tr("Fit settings");
        case edi::Section::StructureView: return tr("Structure view");
        case edi::Section::Report: case edi::Section::ReportFiles: return title("report");
        case edi::Section::Charts: return tr("Charts");
        case edi::Section::Scan: return tr("Scan");
        case edi::Section::Relations: return tr("Aliases and constraints");
        case edi::Section::Sets: return title("experiment_set");
        case edi::Section::FitRecord: return tr("Fit results");
        case edi::Section::StructureName: case edi::Section::ExperimentName: return tr("Name");
        case edi::Section::Cell: return title("cell");
        case edi::Section::Sites: return title("atom_site");
        case edi::Section::Magnetic: return tr("Magnetic structure");
        case edi::Section::Peak: return title("peak_profile");
        case edi::Section::Instrument: return title("instrument");
        case edi::Section::Links: return title("linked_structure");
        case edi::Section::Background: return title("background");
        case edi::Section::Exclusions: return title("excluded_region");
        case edi::Section::Data: case edi::Section::DataSource: return title("data");
        default: return tr("Edit");
    }
}

void ProjectViewModel::redo() {
    const PublicationScope publication(*this);
    if (fit_undo_invoking_) return;
    if (staged_fit_hold_) { setLastError(shownFitRefusal()); return; }
    closeDragUndo();
    if (const QString critical = criticalEditRefusal(true); !critical.isEmpty()) { setLastError(critical); return; }
    if (refused_edit_) return reverseRefusedEdit();
    syncUndo();
    if (retired_ || !can_redo_) return;
    const QPointer<ProjectViewModel> self(this);
    const edi::History::Step& step = *history_.next_redo();
    const edi::History::Id going = step.id;
    const std::shared_ptr<edi::History::Extra> step_extra = step.extra;  // kept while it is put back
    const auto* extra = static_cast<const StepExtra*>(step_extra.get());
    const std::string folder = step.folder;
    // Data a load brought is not held by the step: it is read again from its file, which must still give it.
    const std::optional<std::vector<edi::Slot>> read = stepChangesReadAgain(
        step, edi::Side::After, tr("Redo needs the measured data from its file again, which cannot be read: %1"));
    if (!read) return;
    const std::vector<edi::Slot>& changes = *read;
    const bool fit_record =
        holds_section(changes, edi::Section::FitRecord) || holds_section(changes, edi::Section::FitShare);
    const bool data = holds_section(changes, edi::Section::Data) || holds_section(changes, edi::Section::Scan);
    const edi::Edit edit = edi::Edit::restore_step(*project_, changes, edi::Side::After, folder);
    const bool to_template = goesToTemplate(extra);
    if (to_template)
        template_step_ = [&changes, folder](edi::Project& project) {
            edi::restore_slots(project, changes, edi::Side::After, folder);
        };
    if (extra != nullptr && extra->run) {
        const bool ready = putRunRecord(static_cast<StepExtra&>(*step_extra), changes, edi::Side::After, folder);
        if (!self || retired_) return;
        if (!ready) {
            template_step_ = nullptr;
            return syncUndo();
        }
    }
    bool redone = false;
    EditCalculation again;  // a step whose calculation was never accepted is refused as the edit was
    again.from = step.from;
    again.redo = true;
    again.missing = missing_parts(*project_);
    again.types = displacement_types(*project_);
    const std::uint64_t asked = preview_->newest_request();
    if (!putStepBack(edit, extra, redone)) return;
    template_step_ = nullptr;
    // cppcheck-suppress identicalConditionAfterEarlyExit ; the calls above can delete it
    if (retired_) return;
    if (redone && to_template && scan_ && current_dataset_ >= 0) {
        const edi::History::Step* const back = history_.next_redo();
        if (back != nullptr && back->id == going) {
            std::vector<const edi::History::Step*> steps = stepsBut(0);
            steps.push_back(back);
            viewAfterStep(steps);
        } else {
            viewDatasetNow(current_dataset_, true);
        }
    }
    if (!self || retired_) return;
    if (redone && fit_record) {
        // A step with a run record shows the rows once that record is back (showRunRecord).
        if (!showFitRecordPutBack(extra == nullptr || !extra->run)) return;
    }
    if (redone && data) {
        syncLoadState();
        syncDatasets();
    }
    if (!self || retired_) return;
    if (extra != nullptr && extra->run) {
        if (redone) showRunRecord(*extra, edi::Side::After);
        else if (extra->run->known) holdPublicationFailure(tr("The fit's Redo changed the scan's run record but not the project: reopen the project"));
        if (!self || retired_) return;
    }
    if (redone && history_.next_redo() != nullptr && history_.next_redo()->id == going) {
        history_.redone(going);
        if (extra != nullptr && (extra->fit || extra->staged)) fit_->followHistory();
        // The run record is not written back, so a refused calculation leaves the redone fit with its error.
        const bool stays = extra != nullptr && extra->run;
        if (edit_calculation_ || (!stays && !calculation_refused_ && preview_->newest_request() != asked)) {
            again.generation = preview_->newest_request();
            awaitCalculation(std::move(again));
        }
        followLinkedLoad(going, true);
        if (!self || retired_) return;
    }
    // At what was last saved, the project has nothing left to save; anywhere else it has.
    const bool modified = unrecorded_change_ || history_.modified();
    if (redone && modified != modified_) {
        modified_ = modified;
        emit modifiedChanged();
        if (!self || retired_) return;
    }
    syncUndo();
    if (self && !retired_ && redone && extra != nullptr && !extra->removed_names.isEmpty()) emit information(extra->removed_names);
}

void ProjectViewModel::setModified(bool modified, bool recorded) {
    if(retired_)return;
    if (modified && !recorded) unrecorded_change_ = true;
    // The state is committed before anything is announced: an observer of `edited` reads it as it now is.
    const bool changed = modified != modified_;
    modified_ = modified;
    if (modified) {
        // Showing another dataset is no edit: a fit, save or download that started before it goes on.
        if (!applying_view_) ++revision_;
        retireKMarks();  // the marks describe the project before this edit
        emit edited();
        if (retired_) return;
    }
    if (changed) emit modifiedChanged();
}


void ProjectViewModel::workIn(const QString& folder) {
    project_->path = folder.toStdString();
    project_->metadata.path = project_->path;
    project_->scan_data_root.clear();
    // A scan fits its template, set aside while a dataset is shown: it works in the same folder.
    if (scan_template_) {
        scan_template_->path = project_->path;
        scan_template_->metadata.path = project_->path;
        scan_template_->scan_data_root.clear();
    }
    emit pathChanged();
}

QString ProjectViewModel::trialLockRefusal() const {
    return fit_ != nullptr && fit_->trialOpen()
               ? tr("The assistant is trying a change.\nLet it finish or press Stop before editing or saving the project.")
               : QString();
}

QString ProjectViewModel::savedFitRefusal() const {
    const StepExtra* newest = extraOf(history_.next_undo());
    return newest != nullptr && newest->constraint_fails
               ? tr("To undo the saved fit, first repair the constraint that does not hold, or switch it off and correct "
                    "the values it set. Then save the project and open it again. Undo restores only the start values the "
                    "file holds.")
               : QString();
}

QString ProjectViewModel::saveRefusal() const { return saveRefusal(false); }

bool ProjectViewModel::fitHoldsProject() const {
    return editing_ || edit_notification_ || staged_fit_hold_ ||
           (fit_ != nullptr && (fit_->running() || fit_->presenting_ || fit_->finishing() || fit_->trialOpen()));
}

QString ProjectViewModel::setAsideRefusal() const {
    if (staged_fit_hold_) return tr("Auto fit is still running: start the tutorial once it has finished");
    if (fit_ != nullptr && fit_->trialOpen())
        return tr("The assistant is trying a change: start the tutorial once it has finished");
    return {};
}

QString ProjectViewModel::saveRefusal(bool admitted) const {
    if ((editing_ && !admitted) || edit_notification_ || (fit_ && fit_->presenting_))
        return tr("The current project change is still being published");
    if (staged_fit_hold_) return tr("Auto fit is still running: save once it has finished");
    if (!results_missing_.isEmpty()) return results_missing_;
    if (!record_unsettled_.isEmpty()) return record_unsettled_;
    if (assistant_edit_ == 0)
        if (const QString lock = trialLockRefusal(); !lock.isEmpty()) return lock;
    // A running fit owns the project's output (a scan appends its results there): nothing is saved under it.
    if (fit_ != nullptr && fit_->running()) {
        return tr("The project cannot be saved while a fit is running");
    }
    // A fit that just ended is still publishing its results: a save waits until it is done.
    if (fit_ != nullptr && fit_->finishing()) return tr("The project cannot be saved while a fit is being finished");
    return {};
}

QString ProjectViewModel::prepareSave(bool admitted) {
    // The scan's results files changed since the app read them: what it shows of them is another generation's, so they
    // are read again, and this save is refused with that said (one results generation for the project and its summary).
    // Results lost from an opened archive's folder are no other generation: a save into the archive refuses them by name,
    // and a save under a new name goes on without them (edi::require_project_files).
    if (saveRefusal(admitted).isEmpty() && scan_session_ != nullptr) {
        const std::string file = "analysis/" + scan_session_->changedFile(*project_).toStdString();
        const std::vector<std::string> lost = edi::lost_scan_results(edi::link_folder(*project_));
        if (std::ranges::find(lost, file) != lost.end())
            reloadScanResults();
        else if (const QString changed = refuseChangedResults(
                     tr("analysis/%1 changed on disk since edi read it, so the project was not saved.\nIts results were "
                        "read again: check them, then save again."));
                 !changed.isEmpty())
            return changed;
    }
    return saveRefusal(admitted);
}

QString ProjectViewModel::refuseChangedResults(const QString& refusal) {
    if (scan_session_ == nullptr) return {};
    const QString file = scan_session_->changedFile(*project_);
    if (file.isEmpty()) return {};
    reloadScanResults();
    return refusal.arg(file);
}

void ProjectViewModel::apply_follow_up(const std::function<void()>& edit) {
    const QPointer<ProjectViewModel> receiver(this);
    const bool before = std::exchange(follow_up_, true);
    const auto scope = qScopeGuard([receiver, before] {
        if (receiver) receiver->follow_up_ = before;
    });
    edit();
}

void ProjectViewModel::notifyProjectEdited(std::uint64_t origin) {
    const QPointer<ProjectViewModel> receiver(this);
    const auto previous=project_edit_origin_;project_edit_origin_=origin;
    const auto notifying=edit_notification_;edit_notification_=true;
    const auto scope=qScopeGuard([receiver,previous,notifying]{if(receiver){receiver->project_edit_origin_=previous;receiver->edit_notification_=notifying;}});
    trial_left_.reset();
    emit projectEdited();
}

QString ProjectViewModel::stageScan(const edi::Project& staged, StagedScan& scan, bool carriedResults) {
    if (scan_session_ == nullptr) {
        return {};
    }
    settleHeld();
    scan.listing = std::make_shared<ScanSession>(nullptr);
    // What the project will read there, read now: the folder's listing, and the shown dataset's values over the
    // staged copy, which is what the template takes.
    const edi::Project& open = scan_template_ ? *scan_template_ : *project_;
    const bool same = carriedResults && !open.path.empty() && scan_session_->changedFile(open).isEmpty();
    scan.refusal = scan.listing->load(staged, same ? scan_session_ : nullptr);
    // The writer carries recorded runs. A scan that had no record can still have an identity held by the App, and a
    // single dataset's fit its own record, before any scan ran too.
    ScanSession::Run run = scan_session_->run();
    const bool single = !run.single_file.empty();
    if (single && run.identity.empty()) run.identity = templateIdentityOf(staged);
    // The save rounds the template's values. Results current for the template stay current for the one saved.
    bool moved = false;
    if (!single && scanProcessed() && !run.identity.empty() &&
        !scan_session_->outOfDate([this] { return templateIdentityOf(scanTemplateOrModel()); })) {
        std::string identity = ScanSession::templateIdentity(staged);
        moved = identity != scan.listing->run().identity;
        run.identity = std::move(identity);
    }
    if (!run.identity.empty() && !scan.listing->run().invalid &&
        (single || moved || (scanProcessed() && scan.listing->run().identity.empty()))) {
        if (const QString refusal = scan.listing->writeRun(staged, run); !refusal.isEmpty()) {
            return refusal;
        }
        scan.wroteRun = true;
    }
    if (scan_template_ && current_dataset_ >= 0 && project_->experiment().data && scan.refusal.isEmpty()) {
        try {
            const std::vector<std::string> own_row = scan.listing->row(staged, current_dataset_);
            scan.shown = edi::scan_point_values(staged, scan.listing->datasets(), scan.listing->index(),
                                                current_dataset_, own_row,
                                                scan.listing->pointCheck(staged, current_dataset_));
            scan.shownIntensities = pointIntensities(staged, own_row);
        } catch (const std::exception& refusal) {
            return QString::fromUtf8(refusal.what());
        }
    }
    return {};
}

void ProjectViewModel::takeStaged(const QString& directory, const edi::Project& staged, StagedScan scan) {
    const PublicationScope publication(*this);
    if (retired_) return;
    const bool previous_editing = editing_;
    editing_ = true;
    const auto release_editing = qScopeGuard([this, previous_editing] { editing_ = previous_editing; });
    // The staged save already wrote, adopted and calculated what the project takes: nothing here reads or writes a
    // file, so nothing can refuse after the save was published.
    edi::Project& saved = scan_template_ ? *scan_template_ : *project_;
    const QDir before(QString::fromStdString(edi::link_folder(*project_)));
    const auto tell_moved = qScopeGuard([this, before, folder = QDir(directory)] {
        if (!retired_ && !kept_told_.isEmpty() && before != folder) tellMovedResults(before);
    });
    std::optional<edi::Project> linkedState;
    if (scan.includedData) linkedState = *project_;
    saved.metadata = staged.metadata;
    edi::adopt_save_location(saved, directory.toStdString());
    if (scan_template_) {
        // The shown dataset's project moves as the template does, its linked files included.
        edi::adopt_save_location(*project_, directory.toStdString());
        project_->metadata = scan_template_->metadata;
    }
    if (linkedState) pointAtIncluded(staged);
    const bool changed = edi::adopt_values(saved, staged);
    project_->fitted_dataset.clear();  // the values are the rounded ones now, not the fit's
    // The project keeps the reason it cannot be calculated: forgotten, it would undo the next edit.
    std::string refusal = calculation_refusal_;
    edi::EngineWarningReading reading;
    const auto calculate = [&](edi::Project& project) {
        std::string why;
        const std::shared_ptr<void> known = edi::hold_known_warnings(project);
        try {
            project.calculate(edi::DueEstimates::Defer);
        } catch (const std::exception& refused) {
            why = refused.what();
        }
        if (&project == project_.get()) refusal = why;
    };
    // A shown dataset is the template with that dataset's values over it, as a view builds it: built again over the
    // template the save adopted.
    if (scan_template_ && scan.shown && !project_->experiments.empty()) {
        const bool shown_single_fit = current_dataset_ >= 0 && current_dataset_ == projected_dataset_ && scan.listing &&
                                      scan.listing->place(edi::single_fit_dataset(saved)) == current_dataset_;
        if (shown_single_fit) {
            // A single fit's start values belong to the shown fit. A scan-row projection would erase them.
            edi::adopt_values(*project_, staged);
            calculate(*project_);
        } else if (const auto& shown_data = project_->experiment().data; shown_data) {
            edi::Edit::scan_view(*project_, project_->experiment(), std::move(*scan.shown), *shown_data,
                                 std::move(scan.shownIntensities))();
            calculate(*project_);
        }
    }
    if (changed) {
        // Calculated with due background estimates deferred, as the staged save was (ADR-0040).
        calculate(saved);
    }
    // The rounded values can give a warning the fitted ones did not: said here, once, as no fit ends after a save.
    for (const std::string& warning : reading.take()) {
        if (const QString text = QString::fromStdString(warning); !scan.warnings.contains(text)) scan.warnings << text;
    }
    if (changed || scan.shown) {
        syncFitMarks(FitMarks::Adopted);
        if (retired_) return;
        // The save may have named the scan's folder anew, but its data are the same: how the last run ended still holds.
        const auto outcome = unwritten_outcome_;
        publish(false);
        if (retired_) return;
        unwritten_outcome_ = outcome;
        // The save's own calculation reaches the charts as a preview's does.
        published(edi::PreviewResult{0, refusal});
    }
    setLastError({});
    emit pathChanged();
    if (scan_session_ != nullptr && scan.listing) {
        scan_session_->take(*scan.listing);
        scan_refusal_ = scan.refusal;
        syncScanAdmission();
        showScanResults();
    }
    publishMetadata();
    saved_files_.reset();
    discovered_files_.reset();
    invalidateTexts();
    report_->refresh();
    unrecorded_change_ = false;
    history_.mark_saved();
    noteProjectPlaces();
    setModified(false);
    // edi wrote the results files with the project: they are the set it knows now, also after a Save As.
    if (scan_session_ != nullptr) scan_session_->adoptWrittenSet(*project_);
    // The shown dataset was built again above; a read still in flight is dropped and read again.
    viewAfterSave(false);
    // The staged save included the linked data: the project reads what it wrote from here on.
    if (linkedState && !retired_) adoptIncludedData(*linkedState, scan.included);
    // What was saved is the new accepted baseline, as after a folder Save (edi ADR-0055).
    if (fit_ != nullptr && !retired_) fit_->saved();
    for (const QString& warning : std::as_const(scan.warnings)) {
        if (retired_) return;
        if (engine_told_.contains(warning)) continue;
        engine_told_ << warning;
        emit message(warning);
    }
    if (!retired_ && !scan.unsaved.isEmpty()) emit message(scan.unsaved);
}

void ProjectViewModel::tellCalculationWarnings() {
    if (!calculated_once_) return;
    if (!std::exchange(opened_told_, true)) return tellEngineWarnings();
    if (fit_ != nullptr && fit_->running()) return;  // said at its end
    std::vector<std::string> ended;
    const std::vector<std::string> notes = edi::take_calculation_notes(project_->message_scope, ended);
    for (const std::string& note : ended) {
        const QString text = QString::fromStdString(note);
        engine_told_.removeAll(text);
        emit messageEnded(text);
    }
    for (const std::string& note : notes) {
        const QString text = QString::fromStdString(note);
        if (engine_told_.contains(text)) continue;
        engine_told_ << text;
        emit message(text);
    }
}

void ProjectViewModel::tellEngineWarnings() {
    engine_told_.clear();
    // First what is no longer true, so that a line said again below stays.
    std::vector<std::string> ended;
    std::vector<std::string> notes;
    if (project_ != nullptr) notes = edi::take_calculation_notes(project_->message_scope, ended);
    for (const std::string& note : ended) emit messageEnded(QString::fromStdString(note));
    for (const std::string& note : notes) engine_told_ << QString::fromStdString(note);
    for (const std::string& warning : edi::take_engine_warnings()) engine_told_ << QString::fromStdString(warning);
    for (const QString& warning : QStringList(engine_told_)) emit message(warning);
}

void ProjectViewModel::viewAfterSave(bool shown) {
    if (!scan_ || !scan_template_) {
        return;
    }
    // The newest selection is read again: its values are taken from the template when that read starts, so after the
    // save, and the read already in flight, which took them before, delivers nothing.
    if (view_applied_ != view_request_ && view_wanted_ >= 0) {
        viewDataset(view_wanted_, true);
    } else if (shown && current_dataset_ >= 0) {
        viewDataset(current_dataset_, true);
    }
}

void ProjectViewModel::publishTemplate(bool recorded) {
    const PublicationScope publication(*this);
    if (retired_) return;
    // The template designation or the template itself changed: the texts a save writes, the dataset tags and the
    // results' outdated state follow.
    setModified(true, recorded);
    if (retired_) return;
    saved_files_.reset();
    discovered_files_.reset();
    invalidateTexts();
    if (retired_) return;
    report_->refresh();
    if (retired_) return;
    markTemplateChanged();
    if (retired_) return;
    dataset_rows_signature_.clear();  // new results or a new template: every row again
    syncDatasets();
    if (retired_) return;
    emit templateIndexChanged();
    if (retired_) return;
}

void ProjectViewModel::publish(bool structural) {
    // An automatic background a fit or a calculation estimated has new rows.
    if (registry_->backgroundReplaced(*project_)) structural = true;
    ++model_revision_;  // every publication: modelSnapshot is made again
    if (structural) {
        drag_undo_.reset();  // the parameters it names may be gone; its full record still restores them by name
        // The publication below checks the spelling; checking it here as well saved the whole project to text twice.
        registry_->setSpellingDeferred(true);
        registry_->rebuild(*project_);
        registry_->setSpellingDeferred(false);
        syncBlocks();
        showStructureView();  // an apply or an undo can change what the structure saved
    }
    // During a slider drag only the calculation, the charts and the values the drag moves follow each step; nothing else
    // is announced until the release publishes the change once (ADR-0070). A Save in between still writes the newest
    // values: its files are made when read.
    if (adjusting_ && !structural) {
        registry_->publishValues();
        if (retired_) return;
        saved_files_.reset();
        discovered_files_.reset();
        adjusted_ = true;
        return;
    }
    // A shown dataset or point changes values only: no category comes or goes, and what a save writes is made off
    // the GUI thread (refreshTextsLater, refreshSpellingLater).
    const bool view = applying_view_ && !structural;
    view_calculation_ = view;
    const bool fitted = fit_publication_ && !structural;
    // A free flag changes how few fields are written, and spelling them saved the whole project on the GUI thread
    // twice per click (here and when its calculation lands): it is made off the GUI thread, as a view's is.
    const bool free_flag = free_flag_edit_ && !structural;
    free_flag_calculation_ = free_flag;
    registry_->setSpellingDeferred(view || fitted || free_flag);
    syncFitMarks(FitMarks::Changed);
    if (retired_) return;
    publishRegistry();
    registry_->setSpellingDeferred(false);
    if (view || fitted || free_flag) refreshSpellingLater();
    followScanDeclaration();
    for (StructureViewModel* structure : structure_models_) {
        structure->sync();
    }
    for (ExperimentViewModel* experiment : experiment_models_) {
        if (view) experiment->syncValues();
        else experiment->sync();
        if (retired_) return;
    }
    structure_list_->setStructures(structure_models_);
    if (retired_) return;
    // A scan's rows change with its results and its template, not with an edit or a dataset shown: those are
    // updated one row at a time (syncDataset). Other rows are listed again once their models are synced, since
    // syncBlocks listed a structural change with the names from before it (a rename).
    if (!scan_) {
        syncDatasets();
        if (retired_) return;
    }
    analysis_->sync();
    if (retired_) return;
    evolution_->setTemplate(&scanTemplateOrModel());
    if (scan_session_ != nullptr && scan_) {
        scan_session_->want(templateIndex(), true);  // the template may have changed to a file not read yet
    }
    evolution_->syncParameters();
    if (retired_) return;
    syncCorrelations();
    if (retired_) return;
    syncParameterTable(false);  // the report is refreshed below, once everything it reads is published
    if (retired_) return;
    publishMetadata();
    if (retired_) return;
    // What a save writes changed now, not at the recalculation: a Text read in this same turn sees it.
    if (view) {
        refreshTextsLater();
    } else {
        saved_files_.reset();
        // The discovered files give the sidebar its generated groups, which only a structural change adds or removes:
        // a fit's result for each followed run changes values, and remaking them saved the whole project on the GUI
        // thread once a run.
        // A free flag is written inside its value's text, so it adds no group and no row: freeing or fixing the
        // parameters of a large project one by one saved it whole on the GUI thread after every click.
        if (fitted) makeDiscoveredLater();
        else if (structural || ((fit_ == nullptr || !fit_->running()) && !free_flag_edit_)) discovered_files_.reset();
        refreshTextsAndReport();
    }
    if (retired_) return;
    if (fit_ != nullptr) {
        fit_->sync();
        if (retired_) return;
    }
}

void ProjectViewModel::adoptScanFileResult(const std::string& file,
                                           const std::shared_ptr<const edi::ScanFileResult>& result) {
    // The template dataset in effect (declared, else the first file), whose pairs the record keeps (edi ADR-0034).
    const std::string template_file =
        scan_session_ != nullptr ? edi::effective_scan_template_file(scanTemplateOrModel(), scan_session_->datasets())
                                 : scanTemplateOrModel().sequential_fit.template_file;
    // While a scan runs, the template file's saved rows (a rebuild of the whole correlation loop) wait for its end:
    // the views read the file's own table meanwhile, and nothing saves during a run (edi ADR-0089 point 7).
    if (fit_ != nullptr && fit_->scanning() && !template_file.empty() && file == template_file) {
        project_->fit_result.scan_results[file] = result;
        if (scan_template_) {
            scan_template_->fit_result.scan_results[file] = result;
        }
        template_rows_owed_ = template_file;
        return;
    }
    edi::adopt_scan_file_result(project_->fit_result, file, result, template_file);
    if (scan_template_) {
        edi::adopt_scan_file_result(scan_template_->fit_result, file, result, template_file);
    }
}

void ProjectViewModel::settleTemplateRows() {
    if (template_rows_owed_.empty()) return;
    const std::string file = std::exchange(template_rows_owed_, std::string());
    for (edi::FitResultRecord* record :
         {&project_->fit_result, scan_template_ ? &scan_template_->fit_result : nullptr}) {
        if (record == nullptr) continue;
        if (const auto found = record->scan_results.find(file); found != record->scan_results.end()) {
            edi::adopt_scan_file_result(*record, file, found->second, file);
        }
    }
}

void ProjectViewModel::syncCorrelations() {
    const PublicationScope publication(*this);
    if (retired_) return;
    if (correlations_ == nullptr) {
        return;
    }
    // The level is the project's `_correlation_chart.threshold`, so it is saved, undone and reported as one.
    correlations_->setThreshold(project_->correlation_threshold);
    // The chart leaves out hidden parameters and the shown bank's disabled phases, live, saved and scan pairs alike.
    correlations_->setExcluded(edi::correlation_hidden_names(
        *project_, current_experiment_ >= 0 ? std::optional<std::size_t>(current_experiment_) : std::nullopt));
    if (retired_) return;
    if (scan_) {
        const std::vector<std::string>& files = scan_session_->datasets().files;
        const bool shown = current_dataset_ >= 0 && current_dataset_ < static_cast<int>(files.size());
        // ADR-0034: the shown dataset's table when its fit made one; else the rows read with it; else none.
        const edi::FitResultRecord& record = scanTemplateOrModel().fit_result;
        const std::string file = shown ? files[static_cast<std::size_t>(current_dataset_)] : std::string();
        if (const auto found = record.scan_results.find(file); shown && found != record.scan_results.end()) {
            if (found->second && found->second->correlations) {
                correlations_->setTable(*found->second->correlations);
                if (retired_) return;
            } else if (found->second && !found->second->read_rows.empty()) {
                correlations_->setRows(file, found->second->read_rows);
                if (retired_) return;
            } else {
                correlations_->setRows(file, {});
                if (retired_) return;
            }
            return;
        }
        std::vector<std::shared_ptr<const edi::FitParameterCorrelation>> rows;
        for (const auto& row : record.correlations) {
            if (shown && row->file_path.value() == file) {
                rows.push_back(row);
            }
        }
        if (!rows.empty()) {
            correlations_->setRows(file, rows);
            if (retired_) return;
            return;
        }
        // A series of joint fits keeps one matrix, the last run it fitted (crysta tags it with that run): any other run
        // names where it is (the owner, 2026-11-17).
        if (series()) {
            std::string kept;
            for (const auto& row : record.correlations) {
                if (!row->file_path.value().empty()) {
                    kept = row->file_path.value();
                    break;
                }
            }
            const auto at = std::find(files.begin(), files.end(), kept);
            QString absent = tr("No correlations");
            if (at != files.end()) {
                const int owner = static_cast<int>(at - files.begin());
                absent = tr("Correlations are kept only for the last run fitted, %1 %2 · %3")
                             .arg(seriesVariable()).arg(owner + 1).arg(pointName(owner));
            }
            correlations_->setRows(file, {}, absent);
            if (retired_) return;
            return;
        }
        // A save keeps only the template dataset's correlations (the owner, 2026-10-12): a dataset fitted before the
        // project was opened has none here.
        QString absent;
        if (shown && file != edi::effective_scan_template_file(scanTemplateOrModel(), scan_session_->datasets())) {
            const QString outcome = scan_session_->outcome(current_dataset_);
            // A fit of this dataset alone has its outcome beside the scan's rows, not in them.
            const bool alone = edi::single_fit_dataset(scanTemplateOrModel()) == file;
            if (alone || (!outcome.isEmpty() && outcome != QStringLiteral("skipped"))) {
                absent = tr("Correlations are kept only for the template dataset");
            }
        }
        correlations_->setRows(file, {}, absent);
        if (retired_) return;
        return;
    }
    const ExperimentViewModel* experiment = currentExperiment();
    correlations_->setRecord(*project_, current_experiment_,
                             experiment != nullptr && !experiment->fitOutcome().isEmpty());
                             if (retired_) return;
}

void ProjectViewModel::publishFit(bool recorded) {
    const PublicationScope publication(*this);
    if (retired_) return;
    // The fitted values, uncertainties and fit start, and the pattern of the fitted state the fit's own last
    // calculation left (edi::FitJob): the parameter table, the blocks and the texts, then the patterns. The edit's and
    // the calculation's publications run as one, as a release's: the fields, texts and report once.
    const QPointer<ProjectViewModel> self(this);
    releasing_ = true;
    released_registry_ = false;
    released_texts_due_ = false;
    fit_publication_ = true;
    const auto released = qScopeGuard([self] {
        if (self) self->releasing_ = self->fit_publication_ = false;
    });
    syncFitMarks(FitMarks::Ended);
    publish(false);
    if (retired_) return;
    QString error;
    for (const auto& experiment : project_->experiments) {
        if (!experiment->computed_current()) {
            error = tr("The fitted model cannot be calculated");
        }
    }
    if (!error.isEmpty()) {
        // The engine's own reason, from a calculation of a copy (every refusal names its reason; the owner,
        // 2026-10-21).
        try {
            edi::Project probe = *project_;
            probe.calculate();
        } catch (const std::exception& refusal) {
            // The part that has data was fitted: the rest only waits for its data, as published() says.
            error = QString::fromUtf8(refusal.what());
            if (uncalculated_notice(*project_, refusal.what()).isEmpty())
                error = tr("The fitted model cannot be calculated: %1").arg(error);
        }
    }
    published(edi::PreviewResult{preview_->newest_request(), error.toStdString()});
    if (retired_) return;
    releasing_ = fit_publication_ = false;
    if (std::exchange(released_texts_due_, false)) refreshTextsAndReport();
    if (retired_) return;
    setModified(true, recorded);
    if (retired_) return;
}

// A finished plain fit is judged on its result as the staged fit judges a stage (edi ADR-0152; the owner, 2026-12-18):
// a value that is not physical is red in its cell while it stands, and Messages names it in plain words.
struct ProjectViewModel::FitJudgement {
    std::map<QString, ParameterRegistry::FitWarning> warnings;
    QStringList messages;

    auto parts() && { return std::pair(std::move(warnings), std::move(messages)); }
};

void ProjectViewModel::clearRefusal() {
    refusal_warnings_.clear();
    refusal_messages_.clear();
}

// The shown result's marks and, on parameters it does not mark, those of the fit refused since.
void ProjectViewModel::showFitWarnings() {
    auto warnings = fit_warnings_;
    warnings.insert(refusal_warnings_.begin(), refusal_warnings_.end());
    registry_->setFitWarnings(*project_, std::move(warnings));
}

ProjectViewModel::FitJudgement ProjectViewModel::judgeFit(const std::set<std::string>& varied, bool refused) {
    FitJudgement judged;
    auto& [warnings, messages] = judged;
    // The results window says a finished fit's findings below its tables (edi ADR-0045), so Messages does not repeat
    // them. A refused fit has no such window, and a scan's window sums up its files.
    const bool noted = !refused && scan_session_ == nullptr && edi::recorded_fit(*project_).of == edi::FitReading::Of::own_values;
    const auto item_of = [this](const std::string& path) -> const ParameterItem* {
        const QString wanted = QString::fromStdString(path);
        for (const ParameterItem* item : registry_->items())
            if (item->path() == wanted) return item;
        return nullptr;
    };
    // Said even when no shown parameter stands for the path (nothing to paint red then): a finding is never dropped.
    const auto mark = [&](const std::string& path, const QString& message) {
        const ParameterItem* item = item_of(path);
        if (item != nullptr && item->parameter() != nullptr) warnings[item->path()] = {item->parameter()->value.get(), message};
        return item;
    };
    const auto warn = [&](const std::string& path, const QString& message) {
        const ParameterItem* item = mark(path, message);
        if (noted) return;
        messages.append(tr("After the fit, %1: %2.").arg(item != nullptr ? item->fullName() : QString::fromStdString(path), message));
    };
    try {
        // What the fit warned of is said once, with its atoms, value and uncertainty.
        std::set<std::string> told;
        if (!refused) {
            std::vector<edi::FitValueWarning> rows;
            if (fit_ != nullptr)
                for (const edi::FitValueWarning& row : fit_->valueWarnings()) {
                    const ParameterItem* item = item_of(row.path);
                    if (item != nullptr && item->parameter() != nullptr && item->parameter()->value.get() == row.value) rows.push_back(row);
                }
            // A reopened project keeps the values and not the warnings.
            for (edi::FitValueWarning& row : edi::negative_displacements(*project_, varied, true))
                if (std::ranges::none_of(rows, [&](const auto& other) { return std::ranges::find(other.paths, row.path) != other.paths.end(); }))
                    rows.push_back(std::move(row));
            for (const edi::FitValueWarning& row : rows) {
                if (!noted) messages.append(tr("After the fit, %1").arg(QString::fromStdString(row.message)));
                told.insert(row.paths.begin(), row.paths.end());
            }
        }
        for (const std::string& failure : edi::fit_value_failures(*project_)) {
            const auto colon = failure.find(':');
            const std::string kind = failure.substr(0, colon), path = failure.substr(colon + 1);
            if (kind == "scale") warn(path, tr("the scale is not positive"));
            else if (kind == "adp_iso" && told.contains(path)) mark(path, tr("the displacement is negative"));
            else if (kind == "adp_iso") warn(path, tr("the displacement is negative"));
            else if (kind == "occupancy") warn(path, tr("the occupancy is outside 0 to 1"));
            else if (kind == "extinction") warn(path, tr("the extinction is negative"));
            else if (kind == "non_finite") warn(path, tr("the value is not a number"));
        }
        // Every failing experiment and phase (edi ADR-0152): its own terms red, one line each. A finding names its
        // experiment and phase besides its terms (`bank:` and `phase:` ride with the paths), so one with no term to
        // mark (a cell moved the width, crysta cannot evaluate it, no shown parameter stands for a path) is still
        // said, in words, where it belongs.
        for (const std::string& width : edi::fit_width_check(*project_, varied, fit_ != nullptr ? fit_->judgedWidths() : nullptr)) {
            if (width.starts_with("check_unavailable:width:")) {
                messages.append(tr("After the fit, %1: the peak widths could not be checked.")
                                    .arg(QString::fromStdString(width.substr(width.rfind(':') + 1))));
                continue;
            }
            const std::string kind = width.substr(0, width.find(':'));
            if (kind != "width_gauss" && kind != "width_lorentz" && kind != "width") continue;
            const QString reason = kind == "width_gauss" ? tr("the Gaussian width squared is not positive somewhere in the fitted range")
                                   : kind == "width_lorentz" ? tr("the Lorentzian width is not positive somewhere in the fitted range")
                                                             : tr("a peak width is not valid somewhere in the fitted range");
            QStringList names;
            QString bank;
            QString phase;
            for (const QString& path : QString::fromStdString(width.substr(width.find(':') + 1)).split(u' ', Qt::SkipEmptyParts)) {
                if (path.startsWith(QStringLiteral("bank:"))) {
                    bank = path.mid(5);
                    continue;
                }
                if (path.startsWith(QStringLiteral("phase:"))) {
                    phase = path.mid(6);
                    continue;
                }
                const ParameterItem* item = item_of(path.toStdString());
                if (item == nullptr || item->parameter() == nullptr) continue;
                warnings[item->path()] = {item->parameter()->value.get(), reason};
                names.append(item->fullName());
            }
            if (noted) continue;
            const QString terms = names.join(QStringLiteral(", "));
            if (!names.isEmpty())
                messages.append(phase.isEmpty() ? tr("After the fit, %1: %2.").arg(terms, reason)
                                                : tr("After the fit, %1 (phase %2): %3.").arg(terms, phase, reason));
            else if (!phase.isEmpty())
                messages.append(tr("After the fit, %1, phase %2: %3.").arg(bank, phase, reason));
            else
                messages.append(tr("After the fit, %1: %2.").arg(bank.isEmpty() ? QString::fromStdString(width.substr(width.find(':') + 1)) : bank, reason));
        }
        if (!refused && edi::widths_unjudged(*project_))
            messages.append(tr("This result does not say which parameters its fit varied, so its peak widths cannot be judged "
                               "before a new fit."));
    } catch (const std::exception&) {
        // A project the check cannot read is judged by its calculation alone.
    }
    for (const ParameterItem* item : registry_->items()) {
        if (!item->outsideRange() || warnings.contains(item->path())) continue;
        messages.append(tr("After the fit, %1 is outside its documented range, %2 to %3.")
                            .arg(item->fullName(), QString::number(item->minimum()), QString::number(item->maximum())));
    }
    return judged;
}

// The values and data `shown` is judged on, told without copying either: one number over the parameters' values, and the
// identity every write to an experiment's data renews.
void ProjectViewModel::markFitShown(FitMarksOf& shown) const {
    std::uint64_t digest = 14695981039346656037ULL;
    const auto mix = [&digest](std::uint64_t word) { digest = (digest ^ word) * 1099511628211ULL ^ (digest >> 32U); };
    const auto take = [&mix](auto& part) {
        mix(std::hash<std::string>{}(std::string(part.name.value())));
        for (const edi::Parameter* parameter : part.parameters()) mix(std::bit_cast<std::uint64_t>(parameter->value.get()));
    };
    for (const auto& structure : project_->structures) take(*structure);
    for (const auto& experiment : project_->experiments) {
        take(*experiment);
        shown.data.push_back(experiment->data ? experiment->data->written.value() : 0);
        if (experiment->reflections) shown.data.push_back(experiment->reflections->intensity_meas.written());
    }
    // An excluded region or reflection changes which points the result is of.
    if (shown.held)
        for (const std::size_t index : edi::fit_points_changed(*project_)) mix(index + 1);
    if (shown.held)
        for (const std::size_t index : edi::fit_weights_changed(*project_)) mix(~static_cast<std::uint64_t>(index));
    // And so does another model, in which no value of the above need move.
    if (shown.held) mix(edi::fit_inputs_changed(*project_).model ? 1 : 0);
    shown.values = digest;
    // The result itself: a new fit may end on the same values with others varied or with other uncertainties.
    digest = 14695981039346656037ULL;
    mix(project_->fit_result.members_recorded ? 1 : 0);
    for (const auto& row : project_->fit_result.members) {
        const crysta::Uncertainty& su = row->uncertainty.get();
        mix(std::hash<std::string>{}(row->unique_name.value()));
        mix(std::bit_cast<std::uint64_t>(row->value.get()));
        mix(su.is_known() ? std::bit_cast<std::uint64_t>(*su) : 1);
    }
    shown.members = digest;
}

// Which held result the page shows: the project's, or in a scan the shown point's.
ProjectViewModel::FitMarksOf ProjectViewModel::shownFit() const {
    if (!scan_ || scan_session_ == nullptr) {
        // Only a fit of the values the project holds judges them (edi ADR-0154).
        const edi::FitReading fit = edi::recorded_fit(*project_);
        if (fit.of != edi::FitReading::Of::own_values) return {};
        return {true, -1, fit.fitting_time.value_or(0.0), fit.reduced_chi_square.value_or(-1.0), fit.iterations.value_or(0)};
    }
    const int dataset = projected_dataset_ >= 0 ? projected_dataset_ : templateIndex();
    FitMarksOf shown{false, dataset};
    if (dataset < 0) return shown;
    const auto at = static_cast<std::size_t>(dataset);
    const auto& files = scan_session_->datasets().files;
    if (scan_session_->run().last_single && at < files.size() && scan_session_->run().single_file == files[at]) {
        if (const edi::FitReading fit = edi::start_dataset_fit(scanTemplateOrModel(), files[at]); fit.held())
            return {true, dataset, fit.fitting_time.value_or(0.0), fit.reduced_chi_square.value_or(-1.0),
                    fit.iterations.value_or(0)};
    }
    const auto& rows = scan_session_->index().rows;
    if (at >= rows.size() || rows[at].offset < 0) return shown;
    const double chi2 = rows[at].reduced_chi_square;
    shown.held = true;
    shown.reduced_chi_square = std::isnan(chi2) ? -1.0 : chi2;
    return shown;
}

void ProjectViewModel::syncFitMarks(FitMarks why) {
    // Redo of a fit of the start's own dataset: the project is the start itself again, its values the fit's.
    if (scan_ && !scan_template_ && edi::recorded_fit(*project_).of == edi::FitReading::Of::own_values)
        project_->shown_dataset = project_->shown_not_physical = false;
    const bool ended = why == FitMarks::Ended || why == FitMarks::Refused;
    // A running fit keeps the marks of the result before it, and a point is judged once its data stand with its values.
    if (!ended && (applying_view_ || (fit_ != nullptr && fit_->running()))) return;
    if (why == FitMarks::Calculated && !fit_marks_due_) return;
    FitMarksOf shown = shownFit();
    // The marks and lines hold for the result, the values and the data they were judged on, whatever changed them. The
    // settings of the next fit, the Free boxes among them, are no part of that.
    if (shown.held || why == FitMarks::Refused || !fit_messages_.isEmpty() || !refusal_messages_.isEmpty()) markFitShown(shown);
    // A refused fit gave no result, so the shown one's marks stay. What it was varying, taken as it was admitted, says
    // which widths are why, beside those marks and in Messages, while the values and data it was refused at stand.
    if (why == FitMarks::Refused) {
        clearRefusal();
        try {
            const std::optional<std::set<std::string>> attempted = fit_->attempted();
            if (attempted) {
                const std::vector<std::string> widths = edi::fit_width_check(*project_, *attempted);
                if (std::ranges::any_of(widths, [](const std::string& width) { return width.starts_with("width"); }))
                    std::tie(refusal_warnings_, refusal_messages_) = judgeFit(*attempted, true).parts();
            }
            for (const QString& line : fit_messages_) refusal_messages_.removeAll(line);
        } catch (const std::exception&) {  // NOLINT(bugprone-empty-catch) — the refusal itself says what is wrong
        }
        refusal_of_ = shown;
        showFitWarnings();
        if (shown == fit_marks_of_ && !fit_marks_due_) {
            emit fitChecked();
            return;
        }
    } else if (!refusal_messages_.isEmpty() && (why == FitMarks::Ended || why == FitMarks::Renewed || (why == FitMarks::Changed && !(shown == refusal_of_)))) {
        clearRefusal();
        showFitWarnings();
        emit fitChecked();
        if (retired_) return;
    }
    if ((why == FitMarks::Changed || why == FitMarks::Adopted) && shown == fit_marks_of_) return;
    if (fit_ != nullptr) {
        QStringList changed;
        if (shown.held)
            for (const std::string& name : edi::changed_since_fit_names(*project_)) changed << QString::fromStdString(name);
        fit_->setChangedSinceFit(changed);
        if (retired_) return;
    }
    FitJudgement judged;
    bool due = false;
    if (why == FitMarks::Ended || shown.held) {
        // The judgement reads where the reflections are, so a result shown before its calculation waits for it.
        due = !ended && why != FitMarks::Calculated &&
              std::ranges::any_of(project_->experiments, [](const auto& experiment) {
                  return experiment->data && !experiment->calculation_only && !experiment->computed_current();
              });
        if (!due) judged = judgeFit(edi::marked_by_fit(*project_), false);
    }
    if (why == FitMarks::Adopted) refusal_of_ = shown;
    fit_marks_of_ = std::move(shown);
    fit_marks_due_ = due;
    fit_warnings_ = std::move(judged.warnings);
    showFitWarnings();
    fit_messages_ = std::move(judged.messages);
    emit fitChecked();
}

void ProjectViewModel::showFitFrame(const edi::FitFrame& frame, std::vector<edi::PatternSource> d_frames,
                                    const QJsonObject& work) {
    const PublicationScope publication(*this);
    if (retired_) return;
    const int count = std::min(static_cast<int>(experiment_models_.size()), static_cast<int>(frame.size()));
    for (int i = 0; i < count; ++i) {
        const auto at = static_cast<std::size_t>(i);
        experiment_models_[i]->showPattern(frame[at], at < d_frames.size() ? std::optional(std::move(d_frames[at]))
                                                                             : std::nullopt, work);
    }
}

void ProjectViewModel::restorePatterns() {
    const PublicationScope publication(*this);
    if (retired_) return;
    for (ExperimentViewModel* experiment : experiment_models_) {
        experiment->capturePattern();
        if (retired_) return;
    }
}

void ProjectViewModel::completeSymmetry() {
    // A parameter the space group fixes or ties shows the value symmetry implies (edi ADR-0019): after a
    // load and after every edit the model's dependents are re-derived from its independent values, through
    // the completion a fit itself applies. A structure crysta cannot resolve keeps what it holds — the
    // calculation says why.
    edi::apply_relations(*project_);
    // What a fit can vary follows the same loads and edits, never a fit's frames (ADR-0053).
    edi::refresh_fittability(*project_);
    // A pending scan edit names its parameter: one a structural edit removed or renamed, or a relation now sets, has
    // nothing left for the next fit to start, so it goes.
    const auto prune = [](edi::Project& project) {
        auto& starts = project.sequential_fit.starts;
        if (starts.empty()) return;
        std::set<std::string> startable;
        for (const edi::NamedSlot& slot : edi::named_slots(project)) {
            if (slot.parameter != nullptr && slot.parameter->dependence == edi::Dependence::Independent) {
                startable.insert(slot.unique_name);
            }
        }
        for (std::size_t i = starts.size(); i-- > 0;) {
            if (!startable.contains(starts[i]->parameter_unique_name.value())) starts.erase_at(i);
        }
    };
    prune(*project_);
    if (scan_template_) prune(*scan_template_);
}

void ProjectViewModel::syncParameterTable(bool refresh_report) {
    const PublicationScope publication(*this);
    if (retired_) return;
    // The Analysis table follows the fitting mode (owner, 2026-09-29; edi ADR-0019): a joint fit varies
    // every experiment's parameters together, so all are listed; a scan mode (sequential, independent)
    // fits one experiment at a time, so only the selected experiment's are, beside the structures'. A series' point
    // fits all its banks together, so every bank of the current dataset is listed (the owner,
    // 2026-12-09).
    const ExperimentViewModel* selected = currentExperiment();
    const bool scan = edi::fits_a_scan(*project_);
    QString scope = scan && selected != nullptr && !series() ? selected->name() : QString();
    // Single over several experiments fits the shown one alone (edi ADR-0081 point 5).
    if (fit_ != nullptr) fit_->noteShownExperiment();
    if (const auto shown = edi::single_fit_index(*project_))
        scope = QString::fromStdString(project_->experiments[*shown]->name.value());
    parameters_->setExperimentScope(scope);
    // The extracted intensities this fit holds, in the scope's experiments, which the status bar names apart from the
    // rows (edi ADR-0114 §5).
    const edi::IntensityCounts intensities = edi::extracted_intensity_counts(*project_, scope.toStdString());
    parameters_->setIntensityCounts(intensities.pawley, intensities.le_bail);
    // In that experiment's view, the structures it does not enable are not shown, even when another enables them. The
    // structure rows follow the same experiments as the experiment rows: a series' point lists every bank, so a structure
    // any of them enables is shown.
    QSet<QString> unscoped;
    if (!scope.isEmpty()) {
        for (const auto& experiment : project_->experiments) {
            if (QString::fromStdString(experiment->name.value()) != scope) continue;
            for (const auto& structure : project_->structures) {
                const bool enabled = std::any_of(experiment->linked_structures.begin(), experiment->linked_structures.end(),
                                                 [&structure, this](const auto& link) {
                                                     // A lone link with no id names the lone structure.
                                                     return link->enabled.get() &&
                                                            (link->structure_id.value() == structure->name.value() ||
                                                             (link->structure_id.value().empty() &&
                                                              project_->structures.size() == 1));
                                                 });
                if (!enabled) unscoped.insert(QString::fromStdString(structure->name.value()));
            }
        }
    }
    parameters_->setScopeHiddenStructures(unscoped);
    parameters_->sync();
    // The Stacked and Map tabs show a joint fit's experiments too (edi ADR-0041; the owner, 2026-10-22), taken again
    // after every edit, which may have switched the mode or changed the data; a scan's datasets are set by the scan.
    // Its regions follow the edit too: an Undo puts a calculation back and makes none, which would tell them.
    if (scan_views_ != nullptr) {
        if (scan_) scan_views_->followRegions(project_.get());
        else scan_views_->setJoint(project_.get());
    }
    // The report keeps its composed text and counts this table's rows: a selection that changes the rows
    // changes the report in the same step. The status bar and the Analysis table bind the model itself.
    if (refresh_report && report_ != nullptr) {
        report_->refresh();
        if (retired_) return;
    }
}

void ProjectViewModel::invalidateTexts() {
    const PublicationScope publication(*this);
    invalidateSnapshots();
    if (retired_) return;
    for (ExperimentViewModel* experiment : experiment_models_) {
        experiment->text()->invalidate();
        if (retired_) return;
    }
    for (StructureViewModel* structure : structure_models_) {
        structure->text()->invalidate();
        if (retired_) return;
    }
    analysis_->text()->invalidate();
    if (retired_) return;
    metadata_text_->invalidate();
    if (retired_) return;
    report_text_->invalidate();
    if (retired_) return;
    project_text_->invalidate();
    if (retired_) return;
    // A file's categories follow it too: a calculation adds the computed ones, a first appearance setting or a saved
    // report its own.
    refreshCategories();
}

void ProjectViewModel::syncBlocks() {
    const PublicationScope publication(*this);
    if (retired_) return;
    // One view-model per core block, matched by identity: kept while the block exists, created for a
    // new one, removed (after the lists drop it) for a gone one — never a reset (I5).
    QList<QObject*> gone;
    {
        QList<StructureViewModel*> next;
        for (std::size_t i = 0; i < project_->structures.size(); ++i) {
            edi::Structure& block = *project_->structures[i];
            StructureViewModel* found = nullptr;
            for (StructureViewModel* model : structure_models_) {
                found = model->structure() == &block ? model : found;
            }
            next.append(found != nullptr ? found : new StructureViewModel(savedFileFunction(), project_->structures[i], *this, *registry_, this));
        }
        for (StructureViewModel* model : structure_models_) {
            if (!next.contains(model)) {
                gone.append(model);
            }
        }
        structure_models_ = next;
    }
    {
        QList<ExperimentViewModel*> next;
        for (std::size_t i = 0; i < project_->experiments.size(); ++i) {
            edi::ExperimentBase& block = *project_->experiments[i];
            ExperimentViewModel* found = nullptr;
            for (ExperimentViewModel* model : experiment_models_) {
                found = model->experiment() == &block && model->madeForType() ? model : found;
            }
            if (found == nullptr) {
                found = new ExperimentViewModel(savedFileFunction(), *project_, project_->experiments[i], *this, *registry_, this);
                found->pattern()->setMissingData(missingDataReason(block));
                connect(found, &ExperimentViewModel::information, this, &ProjectViewModel::information);
                // A followed scan waits for a shown pattern chart; one shown again asks for the next pattern.
                connect(found, &ExperimentViewModel::patternShownChanged, this, [this, found] {
                    if (fit_ != nullptr && found == currentExperiment()) {
                        fit_->patternShownChanged();
                        if (retired_) return;
                    }
                });
            }
            next.append(found);
        }
        for (ExperimentViewModel* model : experiment_models_) {
            if (!next.contains(model)) {
                gone.append(model);
            }
        }
        experiment_models_ = next;
    }
    emit experimentModelsChanged();  // a sample form may have changed too
    syncColourPositions();
    syncStructureMarks();
    syncLoadState();
    if (retired_) return;
    structure_list_->setStructures(structure_models_);
    if (retired_) return;
    syncDatasets();
    if (retired_) return;
    const int structures = static_cast<int>(structure_models_.size());
    const int experiments = static_cast<int>(experiment_models_.size());
    if (current_structure_ >= structures) {
        current_structure_ = structures - 1;
    }
    if (current_experiment_ >= experiments) {
        current_experiment_ = experiments - 1;
    }
    if (report_ != nullptr) {  // not during construction: the constructor records the first state
        publishCurrent();
        if (retired_) return;
        if (canLoadStructure() != published_can_load_structure_) {
            published_can_load_structure_ = canLoadStructure();
            emit canLoadStructureChanged();
            if (retired_) return;
        }
        if (canCreateExperiment() != published_can_create_experiment_) {
            published_can_create_experiment_ = canCreateExperiment();
            emit canCreateExperimentChanged();
            if (retired_) return;
        }
    }
    for (QObject* model : gone) {
        model->deleteLater();
        if (retired_) return;
    }
}

void ProjectViewModel::published(const edi::PreviewResult& result) {
    const PublicationScope publication(*this);
    if (retired_) return;
    const bool finishing_scan = fit_ != nullptr && fit_->scan_ending_.has_value();
    const auto view_request = view_applied_;
    if (finishing_scan && result.generation != fit_->scan_ending_->preview_generation) return;
    if (adjusting_) {
        // A drag step: the charts only (edi ADR-0070). No change is announced: the fields and the listeners of a
        // calculation (messages, tables, the session) hear of it once, on release.
        for (ExperimentViewModel* experiment : experiment_models_) experiment->capturePattern(false);
        saved_files_.reset();  // a save writes the calculated pattern too
        adjust_result_ = result;
        adjusted_ = true;
        publishCalculating();
        return;
    }
    if (std::exchange(release_owed_, false) && !releasing_) {
        // The calculation a release left running: the edit's publication and this one run together, once.
        const QPointer<ProjectViewModel> self(this);
        releasing_ = true;
        released_registry_ = false;
        released_texts_due_ = false;
        {
            const auto released = qScopeGuard([self] { if (self) self->releasing_ = false; });
            publish(false);
            if (retired_) return;
            published(result);
            if (retired_) return;
        }
        if (std::exchange(released_texts_due_, false)) refreshTextsAndReport();
        return;
    }
    if (registry_->backgroundReplaced(*project_)) {
        publish(true);
        if (retired_) return;
    }
    const bool view = std::exchange(view_calculation_, false);
    const bool spell_later = std::exchange(free_flag_calculation_, false) || view;
    syncFitMarks(FitMarks::Calculated);
    if (retired_) return;
    registry_->setSpellingDeferred(spell_later);
    publishRegistry();
    registry_->setSpellingDeferred(false);
    if (retired_) return;
    if (spell_later) refreshSpellingLater();
    // Refused only because other experiments have no measured data yet: their data are loaded one after another, so the
    // change stays.
    const QString waiting = uncalculated_notice(*project_, result.refusal);
    // The calculation of a change the user just made, refused: the change goes back once this is published. Held as
    // refused from here, so nothing told of the refusal can edit before that.
    std::optional<EditCalculation> kept;  // the changes this calculation keeps
    // Refused only for constraints between displacement values of two kinds.
    const bool mixed = !result.codes.empty() &&
        std::ranges::all_of(result.codes, [](const std::string& code) { return code == edi::kMixedDisplacementCode; });
    bool refused = false;
    if (edit_calculation_ && result.generation >= edit_calculation_->generation) {
        // A project still being built, such as a single crystal before its structure, keeps the edit (edi ADR-0149).
        // So does an edit that added a part it lacked, and one of a project that could not be calculated before it.
        // A changed displacement type stays while a constraint ties its atom to one of another kind: a tied pair is
        // moved from B to U one atom at a time (edi ADR-0024).
        const auto retyped = [&] {
            const DisplacementTypes now = displacement_types(*project_);
            for (const EditCalculation* each = &*edit_calculation_; each != nullptr; each = each->earlier.get())
                if (changed_type(each->types, now)) return true;
            return false;
        };
        const bool other_kind = mixed && retyped();
        if (!result.refusal.empty() && waiting.isEmpty() && !finishing_scan && !other_kind &&
            missing_parts(*project_) >= edit_calculation_->missing && !refused_as_incomplete(*project_) &&
            !refusedAsOpened()) {
            // The reversal is queued once the refusal is announced: an Undo queued by a listener comes first.
            edit_calculation_->reason = QString::fromStdString(result.refusal);
            refused_edit_ = std::exchange(edit_calculation_, std::nullopt);
            refused = true;
        } else {
            kept = std::exchange(edit_calculation_, std::nullopt);
            settleHistory();
        }
    }
    calculation_refused_ = !result.refusal.empty() && waiting.isEmpty() && !refused_as_incomplete(*project_);
    calculation_refusal_ = result.refusal;
    if (result.generation != 0) {
        calculated_once_ = true;
        uncalculated_.reset();
    }
    // The project holds the calculation now (or its refusal, with every computed category cleared): the
    // tables, the charts, the texts and the report follow, once.
    QString error = waiting.isEmpty() ? QString::fromStdString(result.refusal) : waiting;
    if (mixed && waiting.isEmpty() && !refused) error += QLatin1Char(' ') + tr("Calculation and fitting are paused.");
    for (ExperimentViewModel* experiment : experiment_models_) {
        experiment->pattern()->setMissingData(missingDataReason(*experiment->experiment()));
        experiment->pattern()->calculated(error);
        experiment->capturePattern();
        experiment->syncEstimate();
    }
    // ADR-0022: the transaction published every structure's geometry; each structure view re-presents from
    // its captured source, here on the owner thread.
    for (StructureViewModel* structure : structure_models_) {
        structure->captureScene();
        if (retired_) return;
    }
    scan_views_->setConversion(project_.get());  // a scan's d axis follows the calculation, as the pattern chart's
    if (view) {
        refreshTextsLater();
    } else {
        saved_files_.reset();  // a save writes the calculated pattern too
        refreshTextsAndReport();
    }
    if (retired_) return;
    publishCalculating();
    if (retired_) return;
    emit recalculated();
    if (retired_) return;
    if (refused && refused_edit_) queueReversal(0);
    if (finishing_scan)
        fit_->finishScanProjection(view_request, projected_dataset_, error.isEmpty(), error);
    if (kept) settleEdits(*kept, {});
    if (!retired_) tellDecided();
}

void ProjectViewModel::settleEdits(const EditCalculation& newest, const QString& refusal) {
    // The changes a calculation keeps are all those that waited for it, the oldest first; a refusal ends one.
    std::vector<EditCalculation> ended{newest};
    if (refusal.isEmpty())
        for (const EditCalculation* each = newest.earlier.get(); each != nullptr; each = each->earlier.get())
            ended.insert(ended.begin(), *each);
    const QPointer<ProjectViewModel> self(this);
    if (new_) new_->settling_refusal = refusal;
    for (const EditCalculation& each : ended) {
        for (const int load : each.loads) {
            if (!self || retired_) return;
            emit dataLoadSettled(load, refusal.isEmpty());
        }
        for (const auto& told : each.told) {
            if (!self || retired_) return;
            told(refusal);
        }
    }
}

bool ProjectViewModel::awaitsLoad(int load) const {
    const auto held = [load](const std::optional<EditCalculation>& newest) {
        for (const EditCalculation* each = newest ? &*newest : nullptr; each != nullptr; each = each->earlier.get())
            if (std::ranges::find(each->loads, load) != each->loads.end()) return true;
        return false;
    };
    return held(edit_calculation_) || held(refused_edit_);
}

bool ProjectViewModel::refusedAsOpened() const {
    if (!uncalculated_) return false;
    edi::Project opened(*uncalculated_);
    try {
        opened.calculate();
    } catch (const std::exception& refused) {
        return uncalculated_notice(opened, refused.what()).isEmpty() && !refused_as_incomplete(opened);
    }
    return false;
}

void ProjectViewModel::awaitCalculation(EditCalculation next) {
    std::optional<EditCalculation> before = std::exchange(edit_calculation_, std::nullopt);
    if (before && before->from == next.from) {
        // A later edit of the same action, such as the switch to Joint after a load, keeps what the load holds.
        next.load = next.load || before->load;
        next.copy = std::move(before->copy);
        next.loads = std::move(before->loads);
        next.told = std::move(before->told);
        next.missing = before->missing;
        next.types = std::move(before->types);
        next.earlier = std::move(before->earlier);
        if (before->trial) next.trial = std::move(before->trial);
    } else if (before) {
        next.earlier = std::make_shared<EditCalculation>(std::move(*before));
    }
    edit_calculation_ = std::move(next);
}

void ProjectViewModel::awaitWithEarlier() {
    // A change no calculation reads, such as a chart's setting, made over one still being calculated: refused, that one
    // goes back, so this one goes back before it.
    if (retired_ || !edit_calculation_ || reversing_ || publication_depth_ == 0 ||
        edit_calculation_->from == action_from_ || history_.revision() == action_from_) return;
    EditCalculation next;
    next.from = action_from_;
    next.generation = preview_->newest_request();
    next.missing = missing_parts(*project_);
    next.types = displacement_types(*project_);
    next.trial = std::exchange(trial_left_, nullptr);
    awaitCalculation(std::move(next));
}

void ProjectViewModel::settleHistory() {
    if (retired_ || edit_calculation_ || refused_edit_ || recording_ != nullptr || reversing_) return;
    if (const edi::History::Step* newest = history_.next_undo())
        history_.settle(newest->id);
    one_ways_.clear();
    tellDecided();
}

void ProjectViewModel::whenEditsDecided(std::function<void()> then) {
    decided_.push_back(std::move(then));
    tellDecided();
}

void ProjectViewModel::tellDecided() {
    if (decided_.empty() || editUndecided()) return;
    // Queued: this runs inside the publication that decided the change.
    QMetaObject::invokeMethod(
        this,
        [this] {
            if (retired_ || editUndecided()) return;
            const QPointer<ProjectViewModel> self(this);
            for (const auto& then : std::exchange(decided_, {})) {
                if (!self || self->retired_) return;
                then();
            }
        },
        Qt::QueuedConnection);
}

void ProjectViewModel::undoRefusedEdit(EditCalculation edit, const QString& reason) {
    // Queued, as Undo is an edit and this runs inside a publication. Only a change that added one undo step of its
    // own goes back, and only if nothing changed the project since; otherwise the chart says why it is empty.
    edit.reason = reason;
    refused_edit_ = std::move(edit);
    queueReversal(0);
}

void ProjectViewModel::queueReversal(int delay) {
    const auto reverse = [self = QPointer(this), serial = ++refused_serial_] {
        if (self && !self->retired_ && self->refused_serial_ == serial) self->reverseRefusedEdit();
    };
    if (delay == 0) QMetaObject::invokeMethod(this, reverse, Qt::QueuedConnection);
    else QTimer::singleShot(delay, this, reverse);
}

QString ProjectViewModel::valuesTakenBack(const std::map<std::string, double>& tried) const {
    constexpr qsizetype most = 4;
    QStringList values;
    qsizetype more = 0;
    for (const auto& entry : edi::parameter_entries(*project_)) {
        const auto was = tried.find(entry.path);
        const double now = entry.parameter->value.get();
        if (was == tried.end() || was->second == now) continue;
        if (values.size() == most) ++more;
        else values.append(QStringLiteral("%1 went back to %2 (tried %3)").arg(QString::fromStdString(entry.path),
                               QString::number(now, 'g', 10), QString::number(was->second, 'g', 10)));
    }
    if (more > 0) values.append(QStringLiteral("and %1 more").arg(more));
    return values.join(QStringLiteral(", "));
}

void ProjectViewModel::reverseRefusedEdit() {
    if (retired_ || !refused_edit_ || reversing_) return;
    const QPointer<ProjectViewModel> self(this);
    // A save, a fit or a dataset being read ends first: until then nothing is undone.
    if (operation_holds_ != 0 || editing_ || edit_notification_ || view_applied_ != view_request_ ||
        (fit_ != nullptr && (fit_->running() || fit_->presenting_ || fit_->finishing()))) {
        queueReversal(50);
        return;
    }
    const EditCalculation edit = std::move(*refused_edit_);
    refused_edit_.reset();
    reversing_ = true;
    const auto reversed = qScopeGuard([self] {
        if (!self) return;
        self->reversing_ = false;
        self->settleHistory();
    });
    // An edit with no way back goes back as a step of the history there was before it.
    std::optional<OneWayEdit> one_way;
    edi::History adjusted;
    if (!one_ways_.empty() && one_ways_.back().from == edit.from && one_ways_.back().to == history_.revision()) {
        one_way = std::move(one_ways_.back());
        one_ways_.pop_back();
        one_way->earlier.follow(history_);  // a save meanwhile holds the change that now goes back
        adjusted = std::exchange(history_, one_way->earlier);
        history_.commit(one_way->step);
    }
    const auto settle_history = [&](bool taken_back) {
        if (!one_way) return;
        history_ = taken_back ? std::move(one_way->earlier) : std::move(adjusted);
        syncUndo();
    };
    // It is no longer the newest change, so it stays. A dataset read in between is no change.
    if (!oneStepFrom(edit.from)) {
        settle_history(false);
        if (!self || retired_) return;
        settleEdits(edit, {});
        return;
    }
    const StepExtra* last = extraOf(history_.next_undo());
    const bool loaded = edit.load || (last != nullptr && last->loaded);
    // The stacks go back as the edit found them, the redo steps and any step the bounds took included.
    edi::History found = history_;
    const edi::History::Id going = newestStep();
    const std::uint64_t asked = preview_->newest_request();
    // The assistant's own step, unless it was the user who did it again.
    const bool assistants = !edit.redo && history_.next_undo() != nullptr && history_.next_undo()->assistant;
    const QString step = assistants ? stepLabel(history_.next_undo()) : QString();
    std::map<std::string, double> tried;
    if (assistants)
        for (const auto& entry : edi::parameter_entries(*project_)) tried.emplace(entry.path, entry.parameter->value.get());
    undo();
    // cppcheck-suppress nullPointerRedundantCheck ; the calls above can delete it
    if (!self || retired_) return;
    const bool taken_back = history_.revision() == edit.from;
    // A refused Redo leaves its step to be redone, as it found it.
    if (taken_back && !one_way && !edit.redo && found.take_back(going)) history_ = std::move(found);
    settle_history(taken_back);
    if (!self || retired_) return;
    if (taken_back) returnToTrial(edit.trial);
    // The mark from the history put back.
    const bool modified = unrecorded_change_ || history_.modified();
    if (modified != modified_) {
        modified_ = modified;
        emit modifiedChanged();
        if (!self || retired_) return;
    }
    syncUndo();
    if (!self || retired_) return;
    if (!taken_back) {
        settleEdits(edit, {});
        return;
    }
    // The project it went back to could be calculated, or its own change still waits to be decided.
    calculation_refused_ = false;
    calculation_refusal_.clear();
    if (edit.copy) edit.copy->copy.release();
    if (edit.earlier && !edit_calculation_) {
        // The change before it has not been decided: by the calculation the reversal asked for, or, with none, now.
        EditCalculation earlier = *edit.earlier;
        if (preview_->newest_request() != asked) {
            earlier.generation = preview_->newest_request();
            edit_calculation_ = std::move(earlier);
        } else {
            undoRefusedEdit(std::move(earlier), edit.reason);
        }
    }
    const QString outcome = loaded ? tr("The data were not loaded, as the pattern cannot be calculated with them: %1")
                                   : tr("The change was undone, as the pattern cannot be calculated with it: %1");
    announceRefused(outcome.arg(edit.reason));
    if (self && !retired_ && assistants) {
        // A step that moved no value (a Free box, a relation, a structure, a load) is named as Undo names it.
        const QString values = valuesTakenBack(tried);
        emit assistantChangeTakenBack(values.isEmpty() ? QStringLiteral("the step \"%1\" went back").arg(step) : values, edit.reason);
    }
    // Each load ends here, on its own receipt: taken back, with its folder removed.
    if (self) settleEdits(edit, edit.reason);
}

void ProjectViewModel::publishRegistry() {
    // A release publishes the edit and the calculation together: the fields are formatted once.
    if (releasing_ && std::exchange(released_registry_, true)) return;
    // Every field asks whether its parameter is shared and why it cannot be: answered from one walk of the project, not
    // one per field.
    share_refusals_ = edi::share_refusals(*project_);
    shared_marks_ = edi::shared_marks(*project_);
    const auto forget = qScopeGuard([this] {
        share_refusals_.reset();
        shared_marks_.reset();
    });
    registry_->publish(*project_);
}

void ProjectViewModel::refreshTextsAndReport() {
    if (releasing_) {
        released_texts_due_ = true;
        return;
    }
    invalidateTexts();
    if (retired_) return;
    report_->refresh();
}

void ProjectViewModel::publishCalculating() {
    if (retired_) return;
    // A dataset view on its way is a calculation too: the shown state is not the newest until it arrives.
    const bool calculating = (preview_ != nullptr && preview_->busy()) || view_applied_ != view_request_;
    if (calculating != calculating_) {
        calculating_ = calculating;
        emit calculatingChanged();
    }
    syncUndoBlocked();
}

namespace {
// After a save of `project` refused: the refusal, and the files of a save without the experiments linking a structure
// the project lacks, which refuse it, so only their blocks show the refusal.
ProjectViewModel::SavedFiles refused_save(const edi::Project& project, const std::string& refusal) {
    ProjectViewModel::SavedFiles saved{{}, refusal};
    try {
        edi::Project resolved = project;
        for (std::size_t index = resolved.experiments.size(); index-- > 0;) {
            const auto& links = resolved.experiments[index]->linked_structures;
            const bool missing = std::any_of(links.begin(), links.end(), [&resolved](const auto& link) {
                const std::string& id = link->structure_id.value();
                return !id.empty() && std::none_of(resolved.structures.begin(), resolved.structures.end(),
                                                   [&id](const auto& structure) { return structure->name.value() == id; });
            });
            if (missing) {
                resolved.experiments.erase_at(index);
            }
        }
        if (resolved.experiments.size() < project.experiments.size()) {
            saved.files = edi::project_edi_files(resolved);
        }
    } catch (const std::exception&) {  // NOLINT(bugprone-empty-catch) — the whole save's refusal stands
    }
    return saved;
}

std::string file_of(const ProjectViewModel::SavedFiles& saved, const std::string& relative) {
    for (const auto& [path, body] : saved.files) {
        if (path == relative) {
            return body;
        }
    }
    if (!saved.refusal.empty()) {
        throw std::runtime_error(saved.refusal);
    }
    return {};
}
}  // namespace

const std::vector<std::pair<std::string, std::string>>& ProjectViewModel::savedFiles() const {
    // One save of the whole project serves every Text tab until the next change (D7). It is of the model the pages
    // show: while a scan dataset is shown, that dataset's values, though a save writes the template (edi ADR-0015).
    if (!saved_files_.has_value()) {
        try {
            saved_files_ = SavedFiles{edi::project_edi_files(*project_), {}};
        } catch (const std::exception& refusal) {
            saved_files_ = refused_save(*project_, refusal.what());
        }
    }
    if (!saved_files_->refusal.empty()) {
        throw std::runtime_error(saved_files_->refusal);
    }
    return saved_files_->files;
}

std::string ProjectViewModel::discoveredFile(const std::string& relative) const {
    // A copy is never current, so its save calculates nothing and writes no computed category: what the sidebar's
    // generated groups are found from. A calculation leaves it as it is; an edit makes it again.
    if (!discovered_files_.has_value()) {
        const edi::Project copy = *project_;
        try {
            discovered_files_ = SavedFiles{edi::project_edi_files(copy), {}};
        } catch (const std::exception& refusal) {
            discovered_files_ = refused_save(copy, refusal.what());
        }
    }
    return file_of(*discovered_files_, relative);
}

std::shared_ptr<const edi::Project> ProjectViewModel::modelSnapshot() const {
    if (!model_snapshot_ || model_snapshot_revision_ != model_revision_ || model_snapshot_epoch_ != snapshot_epoch_ ||
        !edi::unchanged_since(*project_, model_snapshot_stamps_)) {
        model_snapshot_ = std::make_shared<const edi::Project>(*project_);
        model_snapshot_revision_ = model_revision_;
        model_snapshot_epoch_ = snapshot_epoch_;
        model_snapshot_stamps_ = edi::work_stamps(*project_);
    }
    return model_snapshot_;
}

std::shared_ptr<const edi::Project> ProjectViewModel::reportSnapshot() const {
    if (!scan_template_) return modelSnapshot();
    if (!report_template_snapshot_ || report_template_revision_ != model_revision_ ||
        report_template_epoch_ != snapshot_epoch_) {
        report_template_snapshot_ = std::make_shared<const edi::Project>(*scan_template_);
        report_template_revision_ = model_revision_;
        report_template_epoch_ = snapshot_epoch_;
    }
    return report_template_snapshot_;
}

namespace {
// Whether `copy` reads its data where `live` does. A save that copies linked data in, or writes to another place, moves
// them without a change of the model, so the work stamps do not tell.
bool same_data_places(const edi::Project& live, const edi::Project& copy) {
    const auto places = [](const edi::Project& each) {
        return std::tie(each.path, each.scan_data_root, each.sequential_fit.data_dir, each.linked_scan_folder,
                        each.linked_scan_demand, each.linked_series_file, each.linked_series_serving);
    };
    return places(live) == places(copy) &&
           std::ranges::equal(live.experiments, copy.experiments, [](const auto& a, const auto& b) {
               return std::tie(a->data_path, a->data_member, a->data_digest, a->data_url, a->collection_id) ==
                      std::tie(b->data_path, b->data_member, b->data_digest, b->data_url, b->collection_id);
           });
}
}  // namespace

std::shared_ptr<const edi::Project> ProjectViewModel::templateSnapshot() const {
    if (!scan_template_) return nullptr;
    if (!template_snapshot_ || !edi::unchanged_since(*scan_template_, template_snapshot_stamps_) ||
        !same_data_places(*scan_template_, *template_snapshot_)) {
        template_snapshot_ = std::make_shared<const edi::Project>(*scan_template_);
        template_snapshot_stamps_ = edi::work_stamps(*scan_template_);
    }
    return template_snapshot_;
}

std::optional<ProjectViewModel::IdentityMemo>& ProjectViewModel::identityMemoFor(const edi::Project* project) const {
    return identity_memos_[project == project_.get() ? 0 : 1];
}

std::string ProjectViewModel::templateIdentityOf(const edi::Project& project) const {
    std::optional<IdentityMemo>& memo = identityMemoFor(&project);
    if (memo && memo->project == &project && edi::unchanged_since(project, memo->stamps)) {
        return memo->identity;
    }
    memo = IdentityMemo{&project, edi::work_stamps(project), ScanSession::templateIdentity(project)};
    return memo->identity;
}

void ProjectViewModel::copyModelToTemplate() {
    scan_template_ = *project_;
    template_files_ = templateFiles(*scan_template_);
    const std::optional<IdentityMemo>& model = identityMemoFor(project_.get());
    if (model && model->project == project_.get() && edi::unchanged_since(*project_, model->stamps)) {
        identityMemoFor(&*scan_template_) = IdentityMemo{&*scan_template_, edi::work_stamps(*scan_template_), model->identity};
    }
}

void ProjectViewModel::refreshTextsLater() {
    if (fit_ != nullptr && fit_->running()) {
        if (!texts_coalesce_.isActive()) texts_coalesce_.start();
        return;
    }
    texts_coalesce_.stop();
    makeTextsLater();
}

void ProjectViewModel::makeTextsLater() {
    // From an uncalculated copy, as discoveredFile's: the values are the shown ones; a computed category waits for the
    // next publication that is not a view.
    const auto copy = modelSnapshot();
    const edi::WorkStamps stamps = edi::work_stamps(*project_);
    const std::uint64_t request = ++texts_request_;
    const QPointer<ProjectViewModel> self(this);
    run_in_background([self, copy, stamps = stamps, request] {
        // A background step must not throw: a failure leaves the shown texts to the next publication.
        try {
        SavedFiles files;
        std::string identity;
        try {
            files = SavedFiles{edi::project_edi_files(*copy), {}};
            // Compute the scan identity here so a fit can start without serializing on the GUI thread.
            identity = ScanSession::templateIdentity(*copy);
        } catch (const std::exception& refusal) {
            files = refused_save(*copy, refusal.what());
        }
        QMetaObject::invokeMethod(
            QCoreApplication::instance(),
            [self, stamps = stamps, request, files = std::move(files), identity = std::move(identity)]() mutable {
                try {
                    if (self.isNull() || self->retired_ || request != self->texts_request_ ||
                        !edi::unchanged_since(*self->project_, stamps)) {
                        return;  // a newer view or an edit came meanwhile: its own publication covers it
                    }
                    // The texts come from an uncalculated copy, which a save leaves the calculated categories out of. A
                    // structure's are taken from the project itself, whose save writes them, and kept until its geometry
                    // is calculated again (the tables of the atoms and the moments in the cell).
                    for (auto& [name, text] : files.files) {
                        for (const auto& held : self->project_->structures) {
                            if (!held->geometry_source || std::filesystem::path(edi::entity_path("", "structure", held->name)).generic_string() != name) continue;
                            const void* source = held->geometry_source.get();
                            const auto kept = self->structure_texts_.find(name);
                            if (kept != self->structure_texts_.end() && kept->second.first == source) {
                                text = kept->second.second;
                            } else {
                                // Saving the project to write one block calculates every pattern (8.5 s on a 32-point
                                // series), so it runs on a copy in the background; the copy's text shows until then.
                                self->makeStructureTextLater(name, held->name.value(), source);
                            }
                        }
                    }
                    self->saved_files_ = std::move(files);
                    if (!identity.empty()) {
                        self->identityMemoFor(self->project_.get()) = IdentityMemo{self->project_.get(), stamps, std::move(identity)};
                    }
                    // These are the texts of a dataset shown, which no edit changed. A series' report is made from its
                    // template and results, not from that dataset; another report whose figures are being taken for a
                    // save is made again once it has ended.
                    if ((self->scan_template_ && !self->report_->behind()) || self->report_->holdRefresh()) self->invalidateTexts();
                    else self->refreshTextsAndReport();
                } catch (...) {
                }
            },
            Qt::QueuedConnection);
        } catch (...) {
        }
    });
}

void ProjectViewModel::makeDiscoveredLater() {
    // Until they come the groups found before the fit stay: they name the same categories.
    const auto copy = modelSnapshot();
    const edi::WorkStamps stamps = edi::work_stamps(*project_);
    const std::uint64_t request = ++discovered_request_;
    const QPointer<ProjectViewModel> self(this);
    run_in_background([self, copy, stamps = stamps, request] {
        try {
        SavedFiles files;
        try {
            files = SavedFiles{edi::project_edi_files(*copy), {}};
        } catch (const std::exception& refusal) {
            files = refused_save(*copy, refusal.what());
        }
        QMetaObject::invokeMethod(
            QCoreApplication::instance(),
            [self, stamps = stamps, request, files = std::move(files)]() mutable {
                try {
                    if (self.isNull() || self->retired_ || request != self->discovered_request_) return;
                    if (!edi::unchanged_since(*self->project_, stamps)) {
                        self->discovered_files_.reset();  // changed meanwhile: made when next read
                        return;
                    }
                    self->discovered_files_ = std::move(files);
                    self->refreshCategories();
                } catch (...) {
                }
            },
            Qt::QueuedConnection);
        } catch (...) {
        }
    });
}

void ProjectViewModel::makeStructureTextLater(const std::string& file, const std::string& structure, const void* source) {
    if (const auto pending = structure_text_pending_.find(file); pending != structure_text_pending_.end() && pending->second == source)
        return;
    structure_text_pending_[file] = source;
    const auto copy = std::make_shared<const edi::Project>(*project_);
    const QPointer<ProjectViewModel> self(this);
    run_in_background([self, copy, file, structure, source] {
        std::string text;
        bool made = false;
        const bool off_gui = QThread::currentThread() != QCoreApplication::instance()->thread();
        try {
            text = edi::block_edi_text(*copy, edi::BlockKind::STRUCTURE, structure);
            made = true;
        } catch (...) {
        }
        QMetaObject::invokeMethod(
            QCoreApplication::instance(),
            [self, file, source, made, off_gui, text = std::move(text)]() mutable {
                if (self.isNull() || self->retired_) return;
                const auto pending = self->structure_text_pending_.find(file);
                if (pending == self->structure_text_pending_.end() || pending->second != source) return;
                self->structure_text_pending_.erase(pending);
                // Taken only while the structure still has the geometry it was written from; the texts are made again
                // with it, as a newer publication would.
                for (const auto& held : self->project_->structures) {
                    if (held->geometry_source.get() != source) continue;
                    if (made) {
                        self->structure_texts_made_off_gui_ += off_gui ? 1 : 0;
                        self->structure_texts_[file] = {source, std::move(text)};
                        self->makeTextsLater();
                    }
                    return;
                }
            },
            Qt::QueuedConnection);
    });
}

void ProjectViewModel::refreshSpellingLater() {
    if (fit_ != nullptr && fit_->running()) {
        if (!spelling_coalesce_.isActive()) spelling_coalesce_.start();
        return;
    }
    spelling_coalesce_.stop();
    makeSpellingLater();
}

void ProjectViewModel::makeSpellingLater() {
    const auto copy = modelSnapshot();
    const edi::WorkStamps stamps = edi::work_stamps(*project_);
    const std::uint64_t request = ++spelling_request_;
    const QPointer<ProjectViewModel> self(this);
    run_in_background([self, copy, stamps = stamps, request] {
        // As above: nothing here may throw; the next publication spells the fields.
        try {
        std::optional<edi::SaveSpelling> spelling;
        try {
            spelling = edi::input_spelling(*copy);
        } catch (const std::exception&) {
            spelling.reset();  // the next publication that is not a view spells the fields
        }
        QMetaObject::invokeMethod(
            QCoreApplication::instance(),
            [self, stamps = stamps, request, spelling = std::move(spelling)] {
                try {
                    if (self.isNull() || self->retired_ || !spelling || request != self->spelling_request_ ||
                        !edi::unchanged_since(*self->project_, stamps)) {
                        return;
                    }
                    // As publishRegistry: what is shared is answered from one walk, not one per field.
                    self->share_refusals_ = edi::share_refusals(*self->project_);
                    self->shared_marks_ = edi::shared_marks(*self->project_);
                    const auto forget = qScopeGuard([self] {
                        if (!self) return;
                        self->share_refusals_.reset();
                        self->shared_marks_.reset();
                    });
                    self->registry_->applySpelling(*self->project_, *spelling);
                } catch (...) {
                }
            },
            Qt::QueuedConnection);
        } catch (...) {
        }
    });
}

SavedFile ProjectViewModel::savedFileFunction() const {
    return {[this](const std::string& relative) { return savedFile(relative); },
            [this](const std::string& relative) { return discoveredFile(relative); }};
}

std::string ProjectViewModel::savedFile(const std::string& relative) const {
    // A block the save could not write shows why; the others show their text (savedFiles).
    try {
        savedFiles();
    } catch (const std::exception&) {  // NOLINT(bugprone-empty-catch) — file_of throws it for a block without a file
    }
    if (!saved_files_) return {};
    return file_of(*saved_files_, relative);
}

void ProjectViewModel::setLastError(const QString& reason) {
    if (retired_) return;
    const QString error = notYetShown(reason);
    if (error != last_error_) {
        last_error_ = error;
        emit lastErrorChanged();
    }
}

}  // namespace edi_app
