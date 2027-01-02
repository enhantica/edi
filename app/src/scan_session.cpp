// SPDX-License-Identifier: BSD-3-Clause
#include "scan_session.hpp"
#include "scan_view_model.hpp"
#include "edi/pattern_export.hpp"

#include <QCryptographicHash>
#include <QCoreApplication>
#include <QDir>
#include <QFuture>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QMetaObject>
#include <QPointer>
#include <algorithm>
#include <type_traits>
#include <chrono>
#include <cmath>
#include <limits>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <string_view>
#include <stdexcept>

#include "background.hpp"
#include "crysta/project_output.hpp"
#include "crysta/results_publication.hpp"
#include "edi/io.hpp"
#include "edi/project_archive.hpp"

namespace edi_app {
namespace {

namespace fs = std::filesystem;

fs::path working_root(const edi::Project& project) {
    const auto& root = project.path.empty() ? project.scan_data_root : project.path;
    if (root.empty()) throw std::invalid_argument("the scan has no working directory");
    return fs::path(root);
}

fs::path analysis_dir(const edi::Project& project) { return working_root(project) / "analysis"; }

// A series of joint fits' bank rows are its results too (ADR-0132), and so are a Le Bail or Pawley scan's intensities:
// cleared with the point rows, so every file always comes from the same run.
// The files one results generation is stamped by, the run record last (writeRun updates its entry alone).
const char* const kStampedFiles[] = {"results.csv", "results_experiments.csv", "scan-notes.csv", "results-provenance.csv",
                                     "scan-run.json"};
const char* const kResultFiles[] = {"results.csv",     "results-provenance.csv",  "scan-run.json",
                                    "scan-notes.csv",  "results_experiments.csv", "results_intensities.csv",
                                    "results_intensity_counts.csv"};

// A file's bytes; nullopt when it does not exist; throws when it exists and cannot be read, or is not a regular
// file (a directory would otherwise read as an empty file and be put back as one).
std::optional<std::string> read_file(const fs::path& path) {
    std::error_code error;
    const fs::file_status link = fs::symlink_status(path, error);
    if (link.type() == fs::file_type::not_found) {
        return std::nullopt;
    }
    if (link.type() == fs::file_type::none) {
        throw std::runtime_error("cannot tell whether " + path.string() + " exists: " + error.message());
    }
    if (!fs::is_regular_file(fs::status(path, error))) {
        throw std::runtime_error(path.string() + " is there but is not a regular file");
    }
    std::ifstream input(path, std::ios::binary);
    std::string bytes((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    if (!input && !input.eof()) {
        throw std::runtime_error("cannot read " + path.string());
    }
    return bytes;
}

// Writes `text` to `path` whole, through a temporary renamed over it; or removes `path` for nullopt. Scan files are
// project output (ADR-0039) and live in <project>/analysis/.
void put_file(const fs::path& path, const std::optional<std::string>& text) {
    const std::string root = path.parent_path().parent_path().string();
    if (!text) {
        crysta::output::remove_file(root, path.string());
        return;
    }
    crysta::output::replace_file(root, path.string(), *text);
}

std::vector<std::string> split(const std::string& line) {
    std::vector<std::string> cells(1);
    for (const char character : line) {
        if (character == ',') {
            cells.emplace_back();
        } else if (character != '\r') {
            cells.back() += character;
        }
    }
    return cells;
}

}  // namespace

ScanSession::ScanSession(QObject* parent) : QObject(parent) {}

ScanSession::~ScanSession() {
    stopMetadata();
    stopDataCheck();
}

// Whether the extract rules read the same values from the same files in both.
static bool same_extraction(const edi::ScanDatasets& a, const edi::Project* source_a, const edi::ScanDatasets& b,
                            const edi::Project* source_b) {
    if (source_a == nullptr || source_b == nullptr || a.files != b.files || a.point_files != b.point_files ||
        fs::path(a.directory).lexically_normal() != fs::path(b.directory).lexically_normal()) {
        return false;
    }
    return std::equal(source_a->sequential_fit.extract.begin(), source_a->sequential_fit.extract.end(),
                      source_b->sequential_fit.extract.begin(), source_b->sequential_fit.extract.end(),
                      [](const auto& x, const auto& y) {
                          return x->id == y->id && x->target == y->target && x->pattern == y->pattern &&
                                 x->required == y->required;
                      });
}

QString ScanSession::load(const edi::Project& project, const ScanSession* same_results) {
    stopMetadata();
    stopDataCheck();
    bank_rule_ = {};
    // Every listing, a refused one included, ends the previous one's demand: its queues, the rows in flight and the
    // generation a read still under way delivers to, so nothing runs against the index this load replaces.
    wanted_.clear();
    template_wanted_.clear();
    metadata_errors_.clear();
    loaded_.clear();
    ++metadata_generation_;
    reading_ = false;
    try {
        datasets_ = edi::scan_datasets(project);
        ++datasets_revision_;
    } catch (const std::exception& refusal) {
        datasets_ = {};
        ++datasets_revision_;
        places_.clear();
        metadata_.clear();
        asked_.clear();
        in_flight_.clear();
        source_.reset();
        index_ = std::make_shared<edi::ScanResultIndex>();
        return QString::fromUtf8(refusal.what());
    }
    places_ = edi::scan_places(datasets_);
    metadata_.assign(datasets_.files.size(), std::nullopt);
    asked_.assign(datasets_.files.size(), false);
    in_flight_.assign(datasets_.files.size(), false);
    source_ = std::make_shared<const edi::Project>(project);
    try {
        if (same_results != nullptr && same_results->whole_index_ && same_results->index().error.empty() &&
            same_results->index().other_folder.empty() && same_results->source_ != nullptr &&
            same_results->source_->sequential_fit.data_dir == project.sequential_fit.data_dir &&
            same_extraction(datasets_, source_.get(), same_results->datasets_, same_results->source_.get())) {
            const crysta::PublicationReadLock reading(analysis_dir(project));
            index_ = same_results->index_;  // copied when a row is written (writableIndex)
            whole_index_ = true;
            readRun(project);
            noteIndexedStamp(project);
            return {};
        }
        readRun(project);
        return reindex(project);
    } catch (const std::exception& refusal) {
        refuseIndex(refusal.what());  // the datasets stay listed; only their results cannot be read
        return QString::fromUtf8(refusal.what());
    }
}

void ScanSession::relocate(std::shared_ptr<const edi::Project> snapshot,const QString& from,const QString& to) {
    if(!source_)return;
    const auto root=fs::path(from.toStdString()).lexically_normal();
    const auto directory=fs::path(datasets_.directory).lexically_normal();
    const auto relative=directory.lexically_relative(root);
    if(!relative.empty() && !relative.is_absolute() && *relative.begin()!="..")
    {
        datasets_.directory=(fs::path(to.toStdString())/relative).lexically_normal().string();
        ++datasets_revision_;
    }
    source_=std::move(snapshot);
}

void ScanSession::take(ScanSession& listing) {
    stopMetadata();
    stopDataCheck();
    // A save changes no data file: the values read from them stay, and no file is opened again for them.
    const bool kept = same_extraction(datasets_, source_.get(), listing.datasets_, listing.source_.get());
    datasets_ = std::move(listing.datasets_);
    ++datasets_revision_;
    places_ = std::move(listing.places_);
    index_ = std::exchange(listing.index_, std::make_shared<edi::ScanResultIndex>());
    whole_index_ = std::exchange(listing.whole_index_, false);
    bank_rule_ = std::move(listing.bank_rule_);
    run_ = std::move(listing.run_);
    source_ = std::move(listing.source_);
    if (!kept) {
        metadata_.assign(datasets_.files.size(), std::nullopt);
        loaded_.clear();
    }
    asked_.assign(datasets_.files.size(), false);
    for (const int dataset : loaded_) asked_[static_cast<std::size_t>(dataset)] = true;
    in_flight_.assign(datasets_.files.size(), false);
    wanted_.clear();
    template_wanted_.clear();
    metadata_errors_.clear();
    // A new generation, as a listing is: a read still in flight from before delivers nothing.
    ++metadata_generation_;
    reading_ = false;
}

QString ScanSession::readRun(const edi::Project& project) {
    std::optional<std::string> bytes;
    try { bytes = read_file(analysis_dir(project) / "scan-run.json"); }
    catch (const std::exception& refusal) {
        run_ = {};
        run_.invalid = true;
        run_.error = QStringLiteral("analysis/scan-run.json: %1").arg(QString::fromUtf8(refusal.what()));
        return run_.error;
    }
    const QString refusal = decodeRun(bytes, run_);
    if (migrated_run_ && run_.identity == migrated_run_->before) {
        run_.identity = migrated_run_->after;
    }
    return refusal;
}

bool ScanSession::outOfDate(const std::function<std::string()>& templateIdentity) const {
    return run_.invalid || run_.mixed ||
           (!run_.identity.empty() && run_.identity != templateIdentity());
}

void ScanSession::migrateRunIdentity(const edi::Project& project, std::string current) {
    if (migrated_run_ || run_.invalid || run_.identity.empty() || run_.identity == current) {
        return;
    }
    try {
        if (edi::saved_scan_template_identity(project) == run_.identity) {
            migrated_run_.emplace(MigratedRunIdentity{run_.identity, std::move(current)});
            run_.identity = migrated_run_->after;
        }
    } catch (const std::exception&) {
        // An unreadable source cannot prove the run's template. Keep the existing stale status.
    }
}

void ScanSession::migrateRunBytes(std::optional<std::string>& bytes) const {
    if (!migrated_run_ || !bytes) {
        return;
    }
    if (auto replaced = edi::replace_scan_run_template(*bytes, migrated_run_->before, migrated_run_->after)) {
        *bytes = std::move(*replaced);
    }
}

QString ScanSession::decodeRun(const std::optional<std::string>& bytes, Run& run) {
    run = {};
    const auto invalid = [&run](const QString& why) {
        run = {};
        run.invalid = true;
        run.error = QStringLiteral("analysis/scan-run.json: %1").arg(why);
        return run.error;
    };
    if (!bytes) {
        return {};
    }
    QJsonParseError parse;
    const QJsonDocument document = QJsonDocument::fromJson(QByteArray::fromStdString(*bytes), &parse);
    if (parse.error != QJsonParseError::NoError || !document.isObject()) {
        return invalid(QStringLiteral("not a JSON object"));
    }
    const QJsonObject object = document.object();
    const QJsonValue identity = object.value(QStringLiteral("template"));
    const QJsonValue last = object.value(QStringLiteral("last"));
    const QJsonValue outcome = object.value(QStringLiteral("outcome"));
    const QJsonValue file = object.value(QStringLiteral("single_file"));
    const QJsonValue seconds = object.value(QStringLiteral("seconds"));
    const QJsonValue mixed = object.value(QStringLiteral("mixed"));
    const QJsonValue first = object.value(QStringLiteral("first"));
    static const QStringList outcomes{QString(), QStringLiteral("success"), QStringLiteral("maxIterations"),
                                      QStringLiteral("noStep"), QStringLiteral("notPhysical"),
                                      QStringLiteral("notConverged"),
                                      QStringLiteral("stopped"), QStringLiteral("failed")};
    if (!identity.isString() || identity.toString().isEmpty()) {
        return invalid(QStringLiteral("no template identity"));
    }
    if (!last.isString() || (last.toString() != QLatin1String("scan") && last.toString() != QLatin1String("single"))) {
        return invalid(QStringLiteral("no last fit kind"));
    }
    if (!outcome.isString() || !outcomes.contains(outcome.toString())) {
        return invalid(QStringLiteral("an unknown outcome"));
    }
    if (!seconds.isUndefined() && (!seconds.isDouble() || !std::isfinite(seconds.toDouble()) || seconds.toDouble() < 0.0)) {
        return invalid(QStringLiteral("a time that is not a finite non-negative number"));
    }
    if (!mixed.isUndefined() && !mixed.isBool()) {
        return invalid(QStringLiteral("a mixed flag that is not true or false"));
    }
    if (!file.isUndefined() && (!file.isString() || last.toString() != QLatin1String("single"))) {
        return invalid(QStringLiteral("a dataset without a single fit"));
    }
    if (!first.isUndefined() && (!first.isBool() || last.toString() != QLatin1String("single"))) {
        return invalid(QStringLiteral("a first fit that is not a single fit"));
    }
    run.first = first.toBool();
    run.identity = identity.toString().toStdString();
    run.single_file = file.toString().toStdString();
    run.last_single = last.toString() == QLatin1String("single");
    run.outcome = outcome.toString();
    run.seconds = seconds.isUndefined() ? -1.0 : seconds.toDouble();
    run.mixed = mixed.toBool(false);
    return {};
}

QString ScanSession::reindex(const edi::Project& project, bool writing) {
    stopDataCheck();
    // The old index goes first: a scan's two indexes at once would double what it holds at the end of a run.
    index_ = std::make_shared<edi::ScanResultIndex>();
    whole_index_ = false;
    bank_rule_ = {};  // made again from the project as it is now, when first asked
    {
        // The index and its generation stamp under one hold of the publication lock: both describe one set.
        const crysta::PublicationReadLock reading(analysis_dir(project));
        index_ = std::make_shared<edi::ScanResultIndex>(edi::index_scan_results(project, datasets_, places_, writing));
        // The run record with them, read again: a stamp is taken only of what the session now holds.
        readRun(project);
        noteIndexedStamp(project);
        whole_index_ = !writing;
    }
    return QString::fromStdString(index().error);
}

std::vector<std::optional<std::pair<std::uintmax_t, std::filesystem::file_time_type>>> ScanSession::stampOf(
    const edi::Project& project) const {
    // Every file of the set the readers take together: the points, the banks, the notes, the old conditions.
    std::vector<std::optional<std::pair<std::uintmax_t, std::filesystem::file_time_type>>> stamp;
    for (const char* name : kStampedFiles) {
        std::error_code error;
        const std::filesystem::path path = analysis_dir(project) / name;
        const std::uintmax_t size = std::filesystem::file_size(path, error);
        const std::filesystem::file_time_type time = error ? std::filesystem::file_time_type{}
                                                           : std::filesystem::last_write_time(path, error);
        stamp.push_back(error ? std::nullopt : std::optional(std::make_pair(size, time)));
    }
    return stamp;
}

void ScanSession::noteIndexedStamp(const edi::Project& project) {
    indexed_stamp_ = stampOf(project);
    stamped_dir_ = analysis_dir(project);
}

QString ScanSession::changedFile(const edi::Project& project) const {
    // Read under the publication lock, as the index was: a publication is either wholly before or wholly after.
    // Nothing read yet (a linked scan reopened cold, its data not here): nothing shown can be another generation's.
    if (indexed_stamp_.empty()) return {};
    const crysta::PublicationReadLock reading(analysis_dir(project));
    const auto now = stampOf(project);
    QString gone;  // told only when no other file changed
    for (std::size_t at = 0; at < now.size(); ++at) {
        if (at < indexed_stamp_.size() && now[at] == indexed_stamp_[at]) continue;
        if (now[at]) return QString::fromLatin1(kStampedFiles[at]);
        if (gone.isEmpty()) gone = QString::fromLatin1(kStampedFiles[at]);
    }
    return gone;
}

void ScanSession::adoptWrittenSet(const edi::Project& project) {
    const crysta::PublicationReadLock reading(analysis_dir(project));
    noteIndexedStamp(project);
}

void ScanSession::refuseIndex(const std::string& why) {
    // What was read before the refusal is not adopted: the index is refused as a full read would refuse it.
    edi::ScanResultIndex refused;
    refused.error = why;
    refused.rows.resize(datasets_.files.size());
    whole_index_ = false;
    index_ = std::make_shared<edi::ScanResultIndex>(std::move(refused));
}

int ScanSession::place(const std::string& file) const {
    const auto found = places_.find(file);
    return found == places_.end() ? -1 : static_cast<int>(found->second);
}

void ScanSession::keepAgreement(int dataset, const std::vector<edi::ScanFileRecord::Factors>& sent) {
    const auto place = static_cast<std::size_t>(dataset);
    if (dataset < 0 || place >= index().rows.size() || sent.size() <= index().rows[place].agreement.size()) return;
    writableIndex().rows[place].agreement = sent;
}

int ScanSession::addRow(const edi::Project& project, const std::vector<std::string>& cells,
                        const std::string& termination, QString& error) {
    const int dataset = indexRow(project, cells, termination, error);
    if (dataset >= 0 && own_run_) own_run_->told[static_cast<std::size_t>(dataset)] = edi::scan_row_digest(cells);
    return dataset;
}

int ScanSession::indexRow(const edi::Project& project, const std::vector<std::string>& cells,
                          const std::string& termination, QString& error) {
    if (!index().error.empty()) {
        error = QString::fromStdString(index().error);
        return -1;
    }
    if (index().header.empty()) {
        // The run's first row: the header is on disk now, before it (the run is still writing).
        reindex(project, true);
        const int dataset = cells.size() == index().header.size() ? place(edi::scan_row_file(index(), cells)) : -1;
        if (!index().error.empty() || dataset < 0 || index().rows[static_cast<std::size_t>(dataset)].offset < 0) {
            refuseIndex(index().error.empty() ? "analysis/results.csv does not hold the row just written"
                                             : index().error);
            error = QString::fromStdString(index().error);
            return -1;
        }
        return dataset;
    }
    // The run's own row read from a whole file read now: the set it published replaced the one indexed.
    const auto reread = [&]() -> int {
        reindex(project, true);
        const int place_now = cells.size() == index().header.size() ? place(edi::scan_row_file(index(), cells)) : -1;
        if (!index().error.empty() || place_now < 0 ||
            index().rows[static_cast<std::size_t>(place_now)].digest != edi::scan_row_digest(cells)) {
            refuseIndex(index().error.empty() ? "analysis/results.csv does not hold the row just written" : index().error);
            error = QString::fromStdString(index().error);
            return -1;
        }
        return place_now;
    };
    // A row wider than the indexed header: the run rewrote the file with columns an older file lacked (a Continue
    // of a scan saved before them), so the file is read again before the row is checked.
    if (cells.size() != index().header.size()) return reread();
    try {
        auto [dataset, row] = edi::scan_row_facts(project, places_, index(), cells);
        // A new pass has emptied the file: the other rows have gone, also where its first row equals the earlier one, as
        // in a fit of an unchanged scan, or has none before it.
        if (own_run_ && own_run_->new_pass.value_or(false) && own_run_->told.empty()) return reread();
        // The run's first row took the place of those of all changed files.
        if (index().changed > 0) return reread();
        if (index().rows[dataset].offset >= 0) {
            if (index().rows[dataset].digest == edi::scan_row_digest(cells)) {
                // Indexed already (the run's first row caught up with the file, or the run published the same row
                // again): the run's own set is the one on disk now, so its banks are checked as a new row's are and
                // its stamp is adopted.
                if (datasets_.joint()) {
                    edi::SeriesPointCheck check = pointCheck(project, static_cast<int>(dataset));
                    check.recorded = true;
                    check.succeeded = row.converged;
                    edi::check_series_point_rows(project, datasets_.files[dataset], check);
                }
                const crysta::PublicationReadLock reading(analysis_dir(project));
                noteIndexedStamp(project);
                return static_cast<int>(dataset);
            }
            // The run's own event brings other cells for a row indexed before: the run published a whole new set (a
            // Joint fit replaces every row at once), so that set is read now.
            // Only the run's own events come here; a change made outside still meets the refusal on read.
            return reread();
        }
        // A series point's experiment rows are written before its results row: checked here as a full read checks
        // them, so a damaged row is refused live as on reopen.
        if (datasets_.joint()) {
            edi::SeriesPointCheck check = pointCheck(project, static_cast<int>(dataset));
            check.recorded = true;
            check.succeeded = row.converged;
            edi::check_series_point_rows(project, datasets_.files[dataset], check);
        }
        // The notes the run appended since the last row come first (files skipped before this one, its own note):
        // crysta notes a file before appending its row. A refusal there refuses the index below.
        edi::ScanResultIndex& noting = writableIndex();
        noting.notes_end = edi::read_scan_notes(project, places_, noting, noting.notes_end, true);
        // crysta appends the cells joined by commas and a line break: the row starts where the file ended.
        std::int64_t length = 1;
        for (const std::string& cell : cells) {
            length += static_cast<std::int64_t>(cell.size()) + 1;
        }
        row.offset = index().end;
        row.digest = edi::scan_row_digest(cells);
        row.termination = termination;
        // What the notes say about the file stays; a file with a row is fitted, whatever an earlier run noted (the
        // full index's rule), so it leaves the skipped count.
        const edi::ScanResultIndex::Row& noted = index().rows[dataset];
        row.noted = noted.noted;
        row.negative_points = noted.negative_points;
        row.refusal = noted.refusal;
        if (noted.skipped) {
            --writableIndex().skipped;
        }
        writableIndex().end += length - 1;
        noteIndexedStamp(project);
        writableIndex().rows[dataset] = std::move(row);
        ++writableIndex().fitted;
        return static_cast<int>(dataset);
    } catch (const std::exception& refusal) {
        refuseIndex(refusal.what());
        error = QString::fromStdString(index().error);
        return -1;
    }
}

const edi::SeriesBankRule& ScanSession::bankRule(const edi::Project& project) const {
    if (bank_rule_.empty() && datasets_.joint()) {
        bank_rule_ = edi::SeriesBankRule(project);
    }
    return bank_rule_;
}

edi::SeriesPointCheck ScanSession::pointCheck(const edi::Project& project, int place) const {
    if (place < 0 || !datasets_.joint()) {
        return {};
    }
    return edi::series_point_check(bankRule(project), datasets_, index(), static_cast<std::size_t>(place));
}

std::vector<std::string> ScanSession::row(const edi::Project& project, int dataset) const {
    if (dataset < 0 || !edi::scan_row_fitted(index(), static_cast<std::size_t>(dataset))) {
        return {};
    }
    // The header and the row are read under one hold of the publication lock, so both are the same set's.
    const crysta::PublicationReadLock reading(analysis_dir(project));
    if (!edi::scan_state_present(analysis_dir(project) / "results.csv", "analysis/results.csv")) {
        throw std::invalid_argument("analysis/results.csv changed under the app: it is no longer there");
    }
    {
        std::ifstream input(analysis_dir(project) / "results.csv", std::ios::binary);
        std::string header;
        if (!std::getline(input, header) || split(header) != index().header) {
            throw std::invalid_argument("analysis/results.csv changed under the app: its header is not the one read "
                                        "before");
        }
    }
    std::vector<std::string> cells = edi::read_scan_row(project, index().rows[static_cast<std::size_t>(dataset)].offset);
    const std::string& expected = datasets_.files[static_cast<std::size_t>(dataset)];
    if (cells.size() != index().header.size() || edi::scan_row_file(index(), cells) != expected) {
        throw std::invalid_argument("analysis/results.csv changed under the app: the row for '" + expected +
                                    "' is no longer where it was");
    }
    // Same place and same file, but other cells: the results were published again since this index was read (a
    // fit elsewhere, an Undo's restore), so its counts and facts are another generation's. Refused, never mixed.
    if (edi::scan_row_digest(cells) != index().rows[static_cast<std::size_t>(dataset)].digest) {
        throw std::invalid_argument("analysis/results.csv changed under the app: the row for '" + expected +
                                    "' is not the one read before");
    }
    // Checked again as it was when indexed: a row edited since is refused, never shown in part.
    if (edi::scan_row_facts(project, places_, index(), cells).first != static_cast<std::size_t>(dataset)) {
        throw std::invalid_argument("analysis/results.csv changed under the app: the row for '" + expected +
                                    "' names another file");
    }
    return cells;
}

std::vector<std::string> ScanSession::rowNow(const edi::Project& project, int dataset) {
    if (!own_run_) return row(project, dataset);
    // One set from the first look to the last: the run replaces its files under the same lock.
    const crysta::PublicationReadLock reading(analysis_dir(project));
    try {
        return row(project, dataset);
    } catch (const std::exception&) {
        if (!changedOnDisk(project)) throw;
    }
    followRun(project, *own_run_);
    return row(project, dataset);
}

void ScanSession::followRun(const edi::Project& project, const OwnRun& run) {
    if (!run.new_pass) throw PassNotTold("the run has yet to tell whether it fits every dataset anew");
    edi::ScanResultIndex now = edi::index_scan_results(project, datasets_, places_, true);
    if (!now.error.empty()) throw std::invalid_argument(now.error);
    for (std::size_t at = 0; at < index().rows.size() && at < now.rows.size(); ++at) {
        const edi::ScanResultIndex::Row& was = index().rows[at];
        edi::ScanResultIndex::Row& is = now.rows[at];
        const bool same = is.offset >= 0 && is.digest == was.digest;
        const auto told = run.told.find(at);
        // A new pass replaces the rows of the earlier run, never one of its own; a Continue replaces none.
        if (told != run.told.end() ? is.offset < 0 || is.digest != told->second
                                         : was.offset >= 0 && !same && !*run.new_pass) {
            throw std::invalid_argument("analysis/results.csv changed under the app: the row for '" + datasets_.files[at] +
                                        "' is not the one read before");
        }
        if (same) is.agreement = was.agreement;  // the run's events bring more than the files hold
    }
    index_ = std::make_shared<edi::ScanResultIndex>(std::move(now));
    whole_index_ = false;
    bank_rule_ = {};
    noteIndexedStamp(project);
}

constexpr std::size_t kDataCheckReads = 16;       // files read per background task
constexpr std::size_t kDataCheckCompared = 2000;  // and files whose size and time alone are compared

struct ScanSession::DataCheck {
    std::atomic<bool> stop{false};
    std::optional<edi::ScanFileMemory> memory;  // read by the first background task, used by one task at a time
    std::vector<bool> changed;                  // by dataset place
};

void ScanSession::stopDataCheck() {
    if (data_check_) data_check_->stop.store(true);
    data_check_.reset();
}

void ScanSession::checkData() {
    stopDataCheck();
    if (source_ == nullptr || index().digest < 0 || index().fitted == 0 || datasets_.series) return;
    data_check_ = std::make_shared<DataCheck>();
    data_check_->changed.resize(index().rows.size(), false);
    checkDataFrom(0, data_check_);
}

void ScanSession::checkDataFrom(std::size_t place, const std::shared_ptr<DataCheck>& check) {
    // A few files at a time: in the browser a batch runs between two events of the window.
    std::vector<std::pair<std::size_t, std::string>> batch;  // places with the digest their fit recorded
    std::size_t next = place;
    for (; next < index().rows.size() && batch.size() < kDataCheckCompared; ++next)
        if (const std::string& fitted = index().rows[next].file_digest; !fitted.empty()) batch.emplace_back(next, fitted);
    if (batch.empty()) {
        data_check_.reset();
        run_in_background([check] {
            if (check->memory) check->memory->save();
        });
        const bool whole = whole_index_;  // no row is written here
        const bool moved = edi::mark_changed_rows(*source_, writableIndex(), check->changed);
        whole_index_ = whole;
        if (moved) emit dataChecked();
        return;
    }
    const QPointer<ScanSession> self(this);
    // NOLINTNEXTLINE(bugprone-exception-escape): only libc++'s container growth past max_size() raises length_error here
    run_in_background([self, check, next, batch = std::move(batch), datasets = sharedDatasets()]() mutable {
        if (!check->memory) check->memory.emplace(*datasets);
        std::size_t read = 0;
        for (const auto& [each, fitted] : batch) {
            if (check->stop.load() || read >= kDataCheckReads) {
                next = each;
                break;
            }
            const std::string now = check->memory->digest(*datasets, each, read);
            check->changed[each] = !now.empty() && now != fitted;
        }
        if (check->stop.load()) {
            check->memory->save();  // a stopped check goes on from here the next time
            return;
        }
        QMetaObject::invokeMethod(
            QCoreApplication::instance(),
            [self, check, next] {
                if (!self.isNull() && !check->stop.load())
                    self->checkDataFrom(next, check);
                else
                    run_in_background([check] { check->memory->save(); });
            },
            Qt::QueuedConnection);
    });
}

void ScanSession::keepRows(const std::vector<std::string>& kept) {
    stopDataCheck();
    std::vector<bool> keeps(index().rows.size(), false);
    for (const std::string& file : kept)
        if (const int at = place(file); at >= 0) keeps[static_cast<std::size_t>(at)] = true;
    edi::ScanResultIndex& now = writableIndex();
    now.changed = 0;
    for (std::size_t at = 0; at < now.rows.size(); ++at) {
        now.rows[at].changed = now.rows[at].offset >= 0 && !keeps[at];
        if (now.rows[at].changed) ++now.changed;
    }
}

QString ScanSession::outcome(int dataset) const {
    if (dataset >= 0 && dataset < static_cast<int>(index().rows.size()) && index().rows[static_cast<std::size_t>(dataset)].skipped) {
        return QStringLiteral("skipped");
    }
    if (dataset < 0 || dataset >= static_cast<int>(index().rows.size()) || index().rows[static_cast<std::size_t>(dataset)].offset < 0) {
        return {};
    }
    if (index().rows[static_cast<std::size_t>(dataset)].changed) return QStringLiteral("outdated");
    // From the row's own facts: converged, else the reason crysta's ledger recorded when the file was fitted; a row
    // fitted before the ledger recorded reasons did not converge for a reason no one knows now.
    const edi::ScanResultIndex::Row& row = index().rows[static_cast<std::size_t>(dataset)];
    if (row.converged) {
        return QStringLiteral("success");
    }
    if (row.termination == "refused" || !row.refusal.empty()) {
        return QStringLiteral("refused");
    }
    if (row.termination == "max_iter_exhausted") {
        return QStringLiteral("maxIterations");
    }
    if (row.termination == "no_accepted_step") {
        return QStringLiteral("noStep");
    }
    if (row.termination == "not_physical") {
        return QStringLiteral("notPhysical");
    }
    return QStringLiteral("notConverged");
}

std::string ScanSession::encodeRun(const Run& run) {
    QJsonObject object{{QStringLiteral("template"), QString::fromStdString(run.identity)},
                       {QStringLiteral("outcome"), run.outcome},
                       {QStringLiteral("last"), run.last_single ? QStringLiteral("single") : QStringLiteral("scan")},
                       {QStringLiteral("mixed"), run.mixed}};
    if (!run.single_file.empty())
        object.insert(QStringLiteral("single_file"), QString::fromStdString(run.single_file));
    if (run.first && run.last_single) object.insert(QStringLiteral("first"), true);
    if (run.seconds >= 0.0) {
        object.insert(QStringLiteral("seconds"), run.seconds);
    }
    return QJsonDocument(object).toJson().toStdString();
}

QString ScanSession::writeRun(const edi::Project& project, const Run& run) {
    run_ = run;
    try {
        put_file(analysis_dir(project) / "scan-run.json", encodeRun(run));
    } catch (const std::exception& refusal) {
        return QString::fromUtf8(refusal.what());
    }
    noteRunStamp(project);
    return {};
}

void ScanSession::noteRunStamp(const edi::Project& project) {
    // edi wrote the open project's run record itself: its stamp follows, the other files' stay as read. A record
    // written elsewhere (a staged copy) leaves the open project's baseline as it is.
    if (analysis_dir(project) == stamped_dir_) {
        const auto now = stampOf(project);
        if (indexed_stamp_.size() == now.size()) indexed_stamp_.back() = now.back();
    }
}

std::string ScanSession::templateIdentity(const edi::Project& project) {
    return edi::scan_template_identity(project);
}

namespace {

// The run record waits here while the Undo of a single fit replaces it, so a failure can put it back; a failure that
// cannot leaves it here, and the refusal says so. One directory per replacement, never reused.
fs::path set_aside_dir(const edi::Project& project, const std::string& name = {}) {
    const fs::path place = working_root(project) / ScanSession::setAsidePlace().toStdString();
    return name.empty() ? place : place / name;
}

std::string fresh_name(const char* kind) {
    static int serial = 0;
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    return std::string(kind) + "-" + std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(now).count()) +
           "-" + std::to_string(++serial);
}

// The first of `steps`, each inside the one before, that is there but is not a folder itself: a link, or a file. Empty
// when every step is a real folder, or one is missing.
fs::path foreign_step(std::initializer_list<fs::path> steps) {
    for (const fs::path& step : steps) {
        std::error_code error;
        const fs::file_status status = fs::symlink_status(step, error);
        if (status.type() == fs::file_type::not_found) return {};
        if (!fs::is_directory(status)) return step;
    }
    return {};
}

// Held by the app that set the folder aside until it is settled: none while another running app has it.
std::shared_ptr<QLockFile> hold_aside(const fs::path& aside) {
    auto held = std::make_shared<QLockFile>(QString::fromStdString((aside / "held.lock").string()));
    held->setStaleLockTime(0);  // however long the run takes; only an app that ended loses it
    return held->tryLock() ? held : nullptr;
}

// A set-aside folder that cannot be removed stays where it is: its name is never taken again (fresh_name), so nothing
// is written into it later. One reached through a link is not the project's own: it stays too, and the next opening
// says so.
void drop_set_aside(const fs::path& aside) {
    const fs::path place = aside.parent_path();
    if (!foreign_step({place.parent_path(), place, aside}).empty()) return;
    std::error_code error;
    (void)crysta::output::remove_all(aside, error);
    (void)crysta::output::remove(place, error);  // once nothing is set aside
}

// The rows of a results file under its header; none when it is no regular file.
std::ptrdiff_t result_rows(const fs::path& results) {
    std::error_code error;
    if (fs::symlink_status(results, error).type() != fs::file_type::regular) return 0;
    std::ifstream in(results, std::ios::binary);
    std::ptrdiff_t lines = 0;
    for (std::string line; std::getline(in, line);) lines += line.find(',') != std::string::npos ? 1 : 0;
    return std::max<std::ptrdiff_t>(lines - 1, 0);
}

// What the versions up to 26.20 set aside for an Undo, and left behind when they ended: the results a Reset or a new run
// took away ("taken-"), and those an Undo put others in place of ("replaced-").
bool earlier_set_aside(const std::string& name) { return name.starts_with("taken-") || name.starts_with("replaced-"); }

// Whether `aside` holds result files and nothing else: no link, no folder, no file edi did not put there.
bool only_result_files(const fs::path& aside) {
    for (const auto& each : fs::directory_iterator(aside)) {
        const std::string name = each.path().filename().string();
        if (fs::symlink_status(each.path()).type() != fs::file_type::regular ||
            std::ranges::none_of(kResultFiles, [&name](const char* known) { return name == known; }))
            return false;
    }
    return true;
}

// A parametric fit publishes the result files as one set: one it interrupted is settled first, and reading the files
// holds its publication lock shared, so no fit swaps the set meanwhile. Clearing them (a fresh run, Reset fits)
// changes the set, so it holds the lock alone: no reader or second Reset meets it.
template <typename Lock>
void hold_results(const edi::Project& project, std::optional<Lock>& held) {
    const fs::path directory = analysis_dir(project);
    crysta::recover_publication(directory);
    held.emplace(directory);
}

}  // namespace

QString ScanSession::noteFiles(const edi::Project& project, QByteArray& note) const {
    const fs::path directory = analysis_dir(project);
    note.clear();
    try {
        std::optional<crysta::PublicationReadLock> held;
        hold_results(project, held);
        for (const char* name : kResultFiles) {
            const std::optional<std::string> text = read_file(directory / name);
            if (text) {
                const QByteArrayView bytes(text->data(), qsizetype(text->size()));
                note += QByteArray::number(bytes.size()) + ' ' +
                        QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex();
            }
            note += '\n';
        }
    } catch (const std::exception& refusal) {
        return QString::fromUtf8(refusal.what());
    }
    return {};
}

std::optional<bool> ScanSession::readNewResults(const edi::Project& project) {
    if (!fs::exists(analysis_dir(project) / "results.csv")) return false;
    try {
        const edi::ScanResultIndex index = edi::index_scan_results(project, edi::scan_datasets(project));
        if (!index.error.empty()) return std::nullopt;
        return index.fitted + index.unlisted > 0 || !index.other_folder.empty();
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

QString ScanSession::putBack(const edi::Project& project, const Cleared& taken, QString* kept) {
    try {
        const crysta::output::ProjectLock locked(working_root(project));
        crysta::output::recover_project_writes(working_root(project));
        if (taken.found && holdsNewResults(project)) {
            const QString place = keepCleared(project, taken);
            if (kept != nullptr) *kept = place;
            return {};
        }
        // What the run wrote before its first dataset goes.
        std::vector<std::string> removed;
        for (const char* name : kResultFiles) {
            const std::string path = (analysis_dir(project) / name).string();
            if (fs::exists(path) && std::ranges::none_of(taken.files, [&](const auto& file) {
                    return file.first == path;
                }))
                removed.push_back(path);
        }
        edi::change_project_files(working_root(project).string(), taken.files, removed);
        edi::note_scan_results(working_root(project).string(), taken.lost);
    } catch (const std::exception& refusal) {
        return QString::fromUtf8(refusal.what());
    }
    dropCleared(taken);
    run_ = taken.run;
    return {};
}

QString ScanSession::keepCleared(const edi::Project& project, const Cleared& taken, bool replaced) {
    if (taken.held) taken.held->unlock();
    fs::path place = taken.aside;
    const std::string name = place.filename().string();
    // Under its old name the next opening would put it back, also after Reset fits. Beside a damaged table it may
    // (ADR-0017 section 19).
    if (name.starts_with("results-") && (replaced || readNewResults(project).value_or(false))) {
        const fs::path named = place.parent_path() / ("kept-" + name.substr(8));
        std::error_code error;
        crysta::output::rename(place, named, error);
        if (!error) place = named;
    }
    return QDir::toNativeSeparators(QString::fromStdString(place.string()));
}

void ScanSession::dropCleared(const Cleared& taken) {
    if (taken.held) taken.held->unlock();
    if (!taken.aside.empty()) drop_set_aside(fs::path(taken.aside));
}

void ScanSession::leaveSetAsideOut(const std::string& folder) {
    const fs::path place = fs::path(folder) / setAsidePlace().toStdString();
    if (!foreign_step({place.parent_path()}).empty()) return;
    std::error_code error;
    // A link or a file in its place goes alone, and what the link names stays.
    if (foreign_step({place}).empty()) (void)crysta::output::remove_all(place, error);
    else (void)crysta::output::remove(place, error);
    if (error) throw fs::filesystem_error("cannot leave out the results set aside", place, error);
}

ScanSession::SetAside ScanSession::setAside(const edi::Project& project) const {
    SetAside answer;
    if (project.path.empty() && project.scan_data_root.empty()) return answer;
    const fs::path directory = analysis_dir(project);
    const fs::path place = set_aside_dir(project);
    // Only folders of the project's own are taken up. A link, or a file in their place, stays as it is.
    const auto foreign = [&answer](const fs::path& step) {
        answer.foreign.append(QDir::toNativeSeparators(QString::fromStdString(step.string())));
    };
    try {
        if (!fs::exists(fs::symlink_status(place))) return answer;
        if (const fs::path step = foreign_step({directory, place}); !step.empty()) {
            foreign(step);
            return answer;
        }
        std::vector<fs::path> left, earlier;
        for (const auto& each : fs::directory_iterator(place)) {
            const std::string name = each.path().filename().string();
            if (earlier_set_aside(name)) {
                earlier.push_back(each.path());
                continue;
            }
            const bool kept = name.starts_with("kept-");
            if (!kept && !name.starts_with("results-")) continue;
            if (!foreign_step({each.path()}).empty()) foreign(each.path());
            else if (!kept) left.push_back(each.path());
            else answer.kept.append(QDir::toNativeSeparators(QString::fromStdString(each.path().string())));
        }
        // No Undo reaches these any more. They go when the project's own results have as many rows, or when they hold
        // nothing; what else is there may be the only result of a file, so it stays and the app says where.
        std::ranges::sort(earlier);
        const std::ptrdiff_t rows = earlier.empty() ? 0 : result_rows(directory / "results.csv");
        for (const fs::path& aside : earlier) {
            if (foreign_step({aside}).empty() && (fs::is_empty(aside) || (rows > 0 && only_result_files(aside) &&
                                                                    result_rows(aside / "results.csv") <= rows)))
                drop_set_aside(aside);
            else
                answer.earlier.append(QDir::toNativeSeparators(QString::fromStdString(aside.string())));
        }
        if (!fs::exists(fs::symlink_status(place))) return answer;
        std::ranges::sort(left);  // the newest last
        const bool replaced = !left.empty() && holdsNewResults(project);
        for (auto aside = left.rbegin(); aside != left.rend(); ++aside) {
            const bool wanted = !answer.results && !replaced;
            const bool holds = std::ranges::any_of(
                kResultFiles, [&](const char* name) { return fs::exists(*aside / name); });
            Cleared taken;
            taken.found = true;
            taken.aside = aside->string();
            taken.held = hold_aside(*aside);
            if (!taken.held) {
                if (wanted && holds) {
                    answer.why = tr("another edi is starting a fit of this scan and has them set aside in %1")
                                     .arg(QDir::toNativeSeparators(QString::fromStdString(taken.aside)));
                    return answer;
                }
                continue;
            }
            if (wanted && holds) {
                for (const char* name : kResultFiles)
                    if (std::optional<std::string> text = read_file(*aside / name))
                        taken.files.emplace_back((directory / name).string(), std::move(*text));
                const auto record = std::ranges::find(taken.files, (directory / "scan-run.json").string(),
                                                      &std::pair<std::string, std::string>::first);
                if (record != taken.files.end()) (void)decodeRun(record->second, taken.run);
                answer.results = std::move(taken);
                continue;
            }
            // Whose the results there now are is not known.
            if (holds) {
                answer.kept.append(keepCleared(project, taken, answer.results.has_value()));
                continue;
            }
            dropCleared(taken);
        }
    } catch (const std::exception& problem) {  // what cannot be read stays where it is
        answer.results.reset();
        answer.why = QString::fromUtf8(problem.what());
    }
    return answer;
}

bool ScanSession::holdsResults(const edi::Project& project) const {
    // The run record alone may be a single fit's.
    std::error_code none;
    return std::ranges::any_of(kResultFiles, [&](const char* name) {
        return name != std::string_view("scan-run.json") && fs::exists(analysis_dir(project) / name, none);
    });
}

QString ScanSession::clearFiles(const edi::Project& project, Cleared& taken, bool keep) {
    taken = {};
    const fs::path directory = analysis_dir(project);
    std::optional<crysta::PublicationWriteLock> held;
    // ADR-0137: one write set under the project's lock takes the result files away, all of them or none.
    std::optional<crysta::output::ProjectLock> locked;
    std::vector<std::pair<std::string, std::string>> texts;
    bool writing = false;
    try {
        locked.emplace(working_root(project));
        crysta::output::recover_project_writes(working_root(project));
        hold_results(project, held);
        taken.lost = edi::lost_scan_results(working_root(project).string());
        std::vector<std::string> removed;
        for (const char* name : kResultFiles) {
            std::optional<std::string> text = read_file(directory / name);
            if (!text) continue;
            removed.push_back((directory / name).string());
            texts.emplace_back(removed.back(), std::move(*text));
        }
        std::vector<std::pair<std::string, std::string>> copies;
        if (keep && !removed.empty()) {
            const fs::path aside = set_aside_dir(project, fresh_name("results"));
            taken.aside = aside.string();
            // A link on the way becomes a folder of the project's own first, as for every file a write set places.
            crysta::output::own_folder(aside, working_root(project));
            taken.held = hold_aside(aside);
            if (!taken.held) throw std::runtime_error("the copy of the scan's results could not be locked");
            for (const auto& [path, text] : texts)
                copies.emplace_back((aside / fs::path(path).filename()).string(), text);
        }
        writing = !removed.empty();
        if (writing) edi::change_project_files(working_root(project).string(), copies, removed);
        taken.files = std::move(texts);
    } catch (const std::exception& refusal) {
        const QString why = QString::fromUtf8(refusal.what());
        // What the folder holds decides whether the write failed whole (edi ADR-0149).
        bool whole = !writing;
        if (writing) {
            try {
                crysta::output::recover_project_writes(working_root(project));
                whole = std::ranges::all_of(texts, [](const auto& each) { return read_file(each.first) == each.second; });
            } catch (const std::exception&) {
                whole = false;
            }
        }
        if (whole) {
            dropCleared(taken);
            taken = {};
        } else {
            taken.files = std::move(texts);
            taken.run = run_;
        }
        return why;
    }
    edi::note_scan_results(working_root(project).string());  // nothing is expected of a Reset, nor of a run in its place
    taken.run = std::exchange(run_, {});
    return {};
}

bool ScanSession::runFile(const edi::Project& project, std::optional<std::string>& bytes) const {
    try {
        bytes = read_file(analysis_dir(project) / kResultFiles[2]);
        migrateRunBytes(bytes);
        return true;
    } catch (const std::exception&) {
        bytes.reset();
        return false;  // there, but unreadable: not the same as absent
    }
}

QString ScanSession::putRunFile(const edi::Project& project, const std::optional<std::string>& bytes) {
    try {
        put_file(analysis_dir(project) / kResultFiles[2], bytes);  // a write set: it owns the folder under its journal
    } catch (const std::exception& refusal) {
        return QString::fromUtf8(refusal.what());
    }
    readRun(project);
    return {};
}

QString ScanSession::swapRunFile(const edi::Project& project, const std::optional<std::string>& bytes,
                                 std::string& kept) {
    const fs::path record = analysis_dir(project) / kResultFiles[2];
    const fs::path aside = set_aside_dir(project, fresh_name("run"));
    // ADR-0137: the new record and a copy of the earlier one, kept for restoreRunFile, as one write set.
    try {
        const crysta::output::ProjectLock locked(working_root(project));
        crysta::output::recover_project_writes(working_root(project));
        const std::optional<std::string> earlier = read_file(record);
        std::vector<std::pair<std::string, std::string>> files;
        std::vector<std::string> removed;
        if (bytes) files.emplace_back(record.string(), *bytes);
        else removed.push_back(record.string());
        if (earlier) files.emplace_back((aside / kResultFiles[2]).string(), *earlier);
        edi::change_project_files(working_root(project).string(), files, removed);
    } catch (const std::exception& refusal) {
        return QString::fromUtf8(refusal.what());
    }
    kept = aside.string();
    readRun(project);
    return {};
}

void ScanSession::dropRunFile(const std::string& kept) {
    drop_set_aside(fs::path(kept));
}

QString ScanSession::restoreRunFile(const edi::Project& project, const std::string& kept) {
    const fs::path record = analysis_dir(project) / kResultFiles[2];
    const fs::path aside(kept);
    // ADR-0137: the earlier record back, or none when there was none, as one write set.
    try {
        const crysta::output::ProjectLock locked(working_root(project));
        crysta::output::recover_project_writes(working_root(project));
        const std::optional<std::string> earlier = read_file(aside / kResultFiles[2]);
        std::vector<std::pair<std::string, std::string>> files;
        std::vector<std::string> removed{(aside / kResultFiles[2]).string()};
        if (earlier) files.emplace_back(record.string(), *earlier);
        else removed.push_back(record.string());
        edi::change_project_files(working_root(project).string(), files, removed);
    } catch (const std::exception& refusal) {
        readRun(project);
        return QStringLiteral("%1; the newer run record is kept in %2")
            .arg(QString::fromUtf8(refusal.what()), QString::fromStdString(aside.string()));
    }
    drop_set_aside(aside);
    readRun(project);
    return {};
}

ScanSession::Written ScanSession::settleRunFile(const edi::Project& project, const std::optional<std::string>& want,
                                                QString& why) {
    const fs::path root = working_root(project);
    try {
        const crysta::output::ProjectLock locked(root);
        crysta::output::recover_project_writes(root);
        const bool there = read_file(analysis_dir(project) / kResultFiles[2]) == want;
        if (there) noteRunStamp(project);
        return there ? Written::Published : Written::Refused;
    } catch (const std::exception& problem) {
        why = QString::fromUtf8(problem.what());
        return Written::Unsettled;
    }
}

ScanSession::Written ScanSession::replaceRunFile(const edi::Project& project, const std::optional<std::string>& want,
                                                 std::optional<std::string>& earlier, QString& why) {
    const fs::path root = working_root(project);
    const fs::path record = analysis_dir(project) / kResultFiles[2];
    std::optional<crysta::output::ProjectLock> locked;
    try {
        locked.emplace(root);
        crysta::output::recover_project_writes(root);
        earlier = read_file(record);
    } catch (const std::exception& problem) {
        why = QString::fromUtf8(problem.what());
        return Written::Refused;  // nothing was written
    }
    if (earlier == want) return Written::Published;
    std::vector<std::pair<std::string, std::string>> files;
    std::vector<std::string> removed;
    if (want) files.emplace_back(record.string(), *want);
    else removed.push_back(record.string());
    try {
        edi::change_project_files(root.string(), files, removed);
    } catch (const std::exception& problem) {
        why = QString::fromUtf8(problem.what());
    }
    // What happened is what the folder holds, whatever the writer said (edi ADR-0149).
    try {
        crysta::output::recover_project_writes(root);
        const std::optional<std::string> now = read_file(record);
        if (now == want) {
            noteRunStamp(project);
            return Written::Published;
        }
        if (now == earlier) return Written::Refused;
        if (why.isEmpty()) why = tr("the file holds something else");
    } catch (const std::exception& problem) {
        if (why.isEmpty()) why = QString::fromUtf8(problem.what());
    }
    return Written::Unsettled;
}

const std::vector<std::string>* ScanSession::extracted(int dataset) const {
    if (dataset < 0 || dataset >= static_cast<int>(datasets_.files.size())) {
        return nullptr;
    }
    if (index().rows[static_cast<std::size_t>(dataset)].offset >= 0) {
        return &index().rows[static_cast<std::size_t>(dataset)].extracted;
    }
    const auto& metadata = metadata_[static_cast<std::size_t>(dataset)];
    return metadata.has_value() ? &*metadata : nullptr;
}

const std::vector<std::string>* ScanSession::listExtracted(int dataset) const {
    if (dataset < 0 || dataset >= static_cast<int>(metadata_.size())) return nullptr;
    const auto& metadata = metadata_[static_cast<std::size_t>(dataset)];
    return metadata.has_value() ? &*metadata : nullptr;
}

QString ScanSession::metadataError(int dataset) const {
    const auto found = metadata_errors_.find(dataset);
    return found == metadata_errors_.end() ? QString() : found->second;
}

namespace {
constexpr std::size_t kMetadataBatch = 64;     // files read per background task
constexpr std::size_t kMetadataQueue = 256;    // requests waiting; older ones are dropped and asked again when shown
constexpr std::size_t kMetadataCache = 4096;   // datasets holding read values; the oldest are dropped first
}  // namespace

void ScanSession::want(int dataset, bool forTemplate) {
    if (dataset < 0 || dataset >= static_cast<int>(asked_.size()) ||
        index().rows[static_cast<std::size_t>(dataset)].offset >= 0 || source_ == nullptr ||
        source_->sequential_fit.extract.empty()) {
        return;
    }
    // A row being read now arrives by that read (metadataLoaded), whoever asked: never a second read.
    if (in_flight_[static_cast<std::size_t>(dataset)]) return;
    // The template's values are read whatever is shown: a row a list asked for first is promoted, unless it is read.
    if (asked_[static_cast<std::size_t>(dataset)] &&
        (!forTemplate || metadata_[static_cast<std::size_t>(dataset)].has_value() ||
         std::find(template_wanted_.begin(), template_wanted_.end(), dataset) != template_wanted_.end())) {
        return;
    }
    asked_[static_cast<std::size_t>(dataset)] = true;
    if (forTemplate) {
        // Promoted out of the list's queue, so it is read once.
        wanted_.erase(std::remove(wanted_.begin(), wanted_.end(), dataset), wanted_.end());
        template_wanted_.push_back(dataset);
        if (!reading_) QMetaObject::invokeMethod(this, &ScanSession::readWanted, Qt::QueuedConnection);
        return;
    }
    if (wanted_.empty() && !reading_ && list_shown_) {
        QMetaObject::invokeMethod(this, &ScanSession::readWanted, Qt::QueuedConnection);
    }
    wanted_.push_back(dataset);
    // The newest requests are the rows on screen now; the oldest past the bound are forgotten until shown again.
    if (wanted_.size() > kMetadataQueue) {
        const std::size_t drop = wanted_.size() - kMetadataQueue;
        for (std::size_t i = 0; i < drop; ++i) {
            asked_[static_cast<std::size_t>(wanted_[i])] = false;
        }
        wanted_.erase(wanted_.begin(), wanted_.begin() + static_cast<std::ptrdiff_t>(drop));
    }
}

void ScanSession::setListShown(bool shown) {
    if (shown == list_shown_) return;
    list_shown_ = shown;
    if (list_shown_ && !wanted_.empty() && !reading_) {
        QMetaObject::invokeMethod(this, &ScanSession::readWanted, Qt::QueuedConnection);
    }
}

void ScanSession::readWanted() {
    // The template's first, whatever is shown; a list's rows only while a list shows them, checked at each batch.
    std::vector<int>& queue = !template_wanted_.empty() ? template_wanted_ : wanted_;
    if (queue.empty() || reading_ || (&queue == &wanted_ && !list_shown_)) {
        return;
    }
    if (!metadata_stop_) {
        metadata_stop_ = std::make_shared<std::atomic<bool>>(false);
    }
    const std::shared_ptr<std::atomic<bool>> stop = metadata_stop_;
    const std::shared_ptr<const edi::Project> source = source_;
    const std::string directory = datasets_.directory;
    const std::uint64_t generation = metadata_generation_;
    // The newest batch first: the rows on screen now.
    // A list's rows only while still in the current demand: the others are forgotten until a list shows them again.
    if (&queue == &wanted_ && row_demanded_) {
        std::vector<int> kept;
        for (const int row : wanted_) {
            if (row_demanded_(row)) {
                kept.push_back(row);
            } else if (std::find(template_wanted_.begin(), template_wanted_.end(), row) == template_wanted_.end()) {
                asked_[static_cast<std::size_t>(row)] = false;
            }
        }
        wanted_ = std::move(kept);
        if (wanted_.empty()) return;
    }
    const std::size_t take = std::min(kMetadataBatch, queue.size());
    std::vector<std::pair<int, std::string>> batch;
    for (std::size_t i = queue.size() - take; i < queue.size(); ++i) {
        const auto row = static_cast<std::size_t>(queue[i]);
        // Read already, or by a batch under way: nothing more to read for it.
        if (metadata_[row].has_value() || in_flight_[row]) continue;
        in_flight_[row] = true;
        // A series' row is a point key; its values come from its first experiment's file, as the charts read them.
        batch.emplace_back(queue[i], datasets_.joint() ? datasets_.point_files.at(row).front() : datasets_.files[row]);
    }
    queue.resize(queue.size() - take);
    if (batch.empty()) {
        QMetaObject::invokeMethod(this, &ScanSession::readWanted, Qt::QueuedConnection);
        return;
    }
    reading_ = true;
    std::vector<int> rows;
    rows.reserve(batch.size());
    for (const auto& entry : batch) rows.push_back(entry.first);
    // Each file is read once, for its extract rules only; the values reach this session only while it exists.
    const QPointer<ScanSession> self(this);
    // NOLINTNEXTLINE(bugprone-exception-escape): only libc++'s container growth past max_size() raises length_error here
    run_in_background([self, stop, source, directory, generation, rows = std::move(rows), batch = std::move(batch)] {
        struct Read {
            int dataset{};
            std::vector<std::string> values;
            QString error;
        };
        std::vector<Read> done;
        for (const auto& [dataset, file] : batch) {
            if (stop->load()) {
                break;
            }
            ++listFileReads();
            try {
                done.push_back({dataset, edi::scan_extract_values(*source, directory, file), {}});
            } catch (const std::exception& refusal) {
                done.push_back({dataset, {}, QString::fromUtf8(refusal.what())});
            }
        }
        QMetaObject::invokeMethod(
            QCoreApplication::instance(),
            [self, stop, generation, rows, done = std::move(done)]() mutable {
                if (self.isNull() || generation != self->metadata_generation_) {
                    return;  // a read of an earlier listing: its results and its running state are not this one's
                }
                self->reading_ = false;
                // Every row of the batch, the ones a stop never reached included.
                for (const int row : rows) self->in_flight_[static_cast<std::size_t>(row)] = false;
                if (stop->load()) {
                    self->readWanted();
                    return;
                }
                int first = std::numeric_limits<int>::max(), last = -1;
                for (Read& read : done) {
                    const auto index = static_cast<std::size_t>(read.dataset);
                    if (read.error.isEmpty()) {
                        self->metadata_[index] = std::move(read.values);
                        self->loaded_.push_back(read.dataset);
                    } else {
                        // A failed read is named, and not tried again until the scan is listed again.
                        self->metadata_errors_[read.dataset] = read.error;
                    }
                    first = std::min(first, read.dataset);
                    last = std::max(last, read.dataset);
                }
                while (self->loaded_.size() > kMetadataCache) {
                    const auto oldest = static_cast<std::size_t>(self->loaded_.front());
                    self->loaded_.pop_front();
                    self->metadata_[oldest].reset();
                    self->asked_[oldest] = false;
                }
                if (last >= 0) {
                    emit self->metadataLoaded(first, last);
                }
                self->readWanted();
            },
            Qt::QueuedConnection);
    });
}

void ScanSession::stopMetadata() {
    if (metadata_stop_) {
        metadata_stop_->store(true);
        metadata_stop_.reset();
    }
}

edi::ScanResultIndex& ScanSession::writableIndex() {
    // A change in place while a reader holds the current copy (indexSnapshot) goes into a copy of its own, made at
    // most once per copy handed out: the writes after it change that copy in place. A replacement of the whole index
    // (load, reindex, a refusal) takes a new one and copies nothing.
    if (index_.use_count() > 1) index_ = std::make_shared<edi::ScanResultIndex>(*index_);
    whole_index_ = false;
    return *index_;
}

}  // namespace edi_app
