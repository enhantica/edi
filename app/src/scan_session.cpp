// SPDX-License-Identifier: BSD-3-Clause
#include "scan_session.hpp"
#include "scan_view_model.hpp"

#include <QCoreApplication>
#include <QCryptographicHash>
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
#include <iterator>
#include <string_view>
#include <stdexcept>

#include "background.hpp"
#include "crysta/project_output.hpp"
#include "crysta/results_publication.hpp"
#include "edi/io.hpp"

namespace edi_app {
namespace {

namespace fs = std::filesystem;

fs::path working_root(const edi::Project& project) {
    const auto& root = project.path.empty() ? project.scan_data_root : project.path;
    if (root.empty()) throw std::invalid_argument("the scan has no working directory");
    return fs::path(root);
}

fs::path analysis_dir(const edi::Project& project) { return working_root(project) / "analysis"; }

// The scan's files are written into the project's own analysis/ folder: a link standing at it, or at its set-aside
// folder, is first replaced by a folder of the project's own, so nothing behind the link is written.
void own_analysis_dir(const edi::Project& project) {
    crysta::output::own_folder(analysis_dir(project), working_root(project));
    crysta::output::own_folder(analysis_dir(project) / ".edi-set-aside", working_root(project));
}

// A series of joint fits' bank rows are its results too (ADR-0132), and so are a Le Bail or Pawley scan's intensities:
// taken, set aside and put back with the point rows, so every file always comes from the same run.
// The files one results generation is stamped by, the run record last (writeRun updates its entry alone).
const char* const kStampedFiles[] = {"results.csv", "results_experiments.csv", "scan-notes.csv", "results-provenance.csv",
                                     "scan-run.json"};
const char* const kResultFiles[] = {"results.csv",     "results-provenance.csv",  "scan-run.json",
                                    "scan-notes.csv",  "results_experiments.csv", "results_intensities.csv",
                                    "results_intensity_counts.csv"};
constexpr int kResultFileCount = 7;

std::optional<std::string>* slot(ScanSession::Files& files, int which) {
    return which == 0   ? &files.results
           : which == 1 ? &files.provenance
           : which == 2 ? &files.run
           : which == 3 ? &files.skipped
           : which == 4 ? &files.experiments
           : which == 5 ? &files.intensities
                        : &files.intensity_counts;
}

const std::optional<std::string>* slot(const ScanSession::Files& files, int which) {
    return which == 0   ? &files.results
           : which == 1 ? &files.provenance
           : which == 2 ? &files.run
           : which == 3 ? &files.skipped
           : which == 4 ? &files.experiments
           : which == 5 ? &files.intensities
                        : &files.intensity_counts;
}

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

ScanSession::~ScanSession() { stopMetadata(); }

QString ScanSession::load(const edi::Project& project) {
    stopMetadata();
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
    readRun(project);
    return reindex(project);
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
    datasets_ = std::move(listing.datasets_);
    ++datasets_revision_;
    places_ = std::move(listing.places_);
    index_ = std::exchange(listing.index_, std::make_shared<edi::ScanResultIndex>());
    bank_rule_ = std::move(listing.bank_rule_);
    run_ = std::move(listing.run_);
    source_ = std::move(listing.source_);
    metadata_.assign(datasets_.files.size(), std::nullopt);
    asked_.assign(datasets_.files.size(), false);
    in_flight_.assign(datasets_.files.size(), false);
    wanted_.clear();
    template_wanted_.clear();
    metadata_errors_.clear();
    loaded_.clear();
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
        const auto original = edi::legacy_scan_template_files(project);
        if (!original.empty() && templateIdentity(original) == run_.identity) {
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
    auto document = QJsonDocument::fromJson(QByteArray::fromStdString(*bytes));
    auto record = document.object();
    const auto key = QStringLiteral("template");
    if (record.value(key).toString().toStdString() == migrated_run_->before) {
        record.insert(key, QString::fromStdString(migrated_run_->after));
        document.setObject(record);
        *bytes = document.toJson().toStdString();
    }
}

ScanSession::Run ScanSession::runForSave(const edi::Project& source, const edi::Project& staged) const {
    Run saved = run_;
    if (migrated_run_ && saved.identity == migrated_run_->after &&
        saved.identity == templateIdentity(source)) {
        saved.identity = templateIdentity(staged);
    }
    return saved;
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
    const QJsonValue seconds = object.value(QStringLiteral("seconds"));
    const QJsonValue mixed = object.value(QStringLiteral("mixed"));
    static const QStringList outcomes{QString(), QStringLiteral("success"), QStringLiteral("maxIterations"),
                                      QStringLiteral("noStep"), QStringLiteral("notConverged"),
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
    run.identity = identity.toString().toStdString();
    run.last_single = last.toString() == QLatin1String("single");
    run.outcome = outcome.toString();
    run.seconds = seconds.isUndefined() ? -1.0 : seconds.toDouble();
    run.mixed = mixed.toBool(false);
    return {};
}

QString ScanSession::reindex(const edi::Project& project, bool writing) {
    // The old index goes first: a scan's two indexes at once would double what it holds at the end of a run.
    index_ = std::make_shared<edi::ScanResultIndex>();
    bank_rule_ = {};  // made again from the project as it is now, when first asked
    {
        // The index and its generation stamp under one hold of the publication lock: both describe one set.
        const crysta::PublicationReadLock reading(analysis_dir(project));
        index_ = std::make_shared<edi::ScanResultIndex>(edi::index_scan_results(project, datasets_, places_, writing));
        // The run record with them, read again: a stamp is taken only of what the session now holds.
        readRun(project);
        noteIndexedStamp(project);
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
    const crysta::PublicationReadLock reading(analysis_dir(project));
    const auto now = stampOf(project);
    for (std::size_t at = 0; at < now.size(); ++at) {
        if (at >= indexed_stamp_.size() || now[at] != indexed_stamp_[at]) {
            return QString::fromLatin1(kStampedFiles[at]);
        }
    }
    return {};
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
    index_ = std::make_shared<edi::ScanResultIndex>(std::move(refused));
}

int ScanSession::place(const std::string& file) const {
    const auto found = places_.find(file);
    return found == places_.end() ? -1 : static_cast<int>(found->second);
}

int ScanSession::addRow(const edi::Project& project, const std::vector<std::string>& cells,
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
    try {
        auto [dataset, row] = edi::scan_row_facts(project, places_, index(), cells);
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
            // Joint fit replaces every row at once), so that set is read now, before anything reads a row of it.
            // Only the run's own events come here; a change made outside still meets the refusal on read.
            reindex(project, true);
            const int place_now = cells.size() == index().header.size() ? place(edi::scan_row_file(index(), cells)) : -1;
            if (!index().error.empty() || place_now < 0 ||
                index().rows[static_cast<std::size_t>(place_now)].digest != edi::scan_row_digest(cells)) {
                refuseIndex(index().error.empty() ? "analysis/results.csv does not hold the row just written" : index().error);
                error = QString::fromStdString(index().error);
                return -1;
            }
            return place_now;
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
    if (dataset < 0 || dataset >= static_cast<int>(index().rows.size()) || index().rows[static_cast<std::size_t>(dataset)].offset < 0) {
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

QString ScanSession::outcome(int dataset) const {
    if (dataset >= 0 && dataset < static_cast<int>(index().rows.size()) && index().rows[static_cast<std::size_t>(dataset)].skipped) {
        return QStringLiteral("skipped");
    }
    if (dataset < 0 || dataset >= static_cast<int>(index().rows.size()) || index().rows[static_cast<std::size_t>(dataset)].offset < 0) {
        return {};
    }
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
    return QStringLiteral("notConverged");
}

QString ScanSession::writeRun(const edi::Project& project, const Run& run) {
    run_ = run;
    QJsonObject object{{QStringLiteral("template"), QString::fromStdString(run.identity)},
                       {QStringLiteral("outcome"), run.outcome},
                       {QStringLiteral("last"), run.last_single ? QStringLiteral("single") : QStringLiteral("scan")},
                       {QStringLiteral("mixed"), run.mixed}};
    if (run.seconds >= 0.0) {
        object.insert(QStringLiteral("seconds"), run.seconds);
    }
    try {
        own_analysis_dir(project);
        put_file(analysis_dir(project) / "scan-run.json", QJsonDocument(object).toJson().toStdString());
    } catch (const std::exception& refusal) {
        return QString::fromUtf8(refusal.what());
    }
    // edi wrote the open project's run record itself: its stamp follows, the other files' stay as read. A record
    // written elsewhere (a staged copy) leaves the open project's baseline as it is.
    if (analysis_dir(project) == stamped_dir_) {
        const auto now = stampOf(project);
        if (indexed_stamp_.size() == now.size()) indexed_stamp_.back() = now.back();
    }
    return {};
}

std::string ScanSession::templateIdentity(const edi::Project& project) {
    // The name, title and description (project.edi), the fitting mode and the report's settings (reports/report.edi
    // and analysis.edi's two chart items) are not the template: changing them leaves the results current. Neither are the fits' parameter correlations, a scan's own included (the
    // `_fit_parameter_correlation` loop, its last category), nor its results (`_fit_result`, `_fit_result_bank`,
    // `_fit_parameter`). The minimizer's settings are part of it: rows fitted under
    // another bound or descent are another generation.
    // Hashed from a copy, which is never calculated: a save of a calculated project adds its computed columns and
    // categories (and a newer schema version), so the same inputs would hash differently before and after a
    // calculation, e.g. the shown model at a scan's start against the template copy at its end.
    const edi::Project inputs = project;  // NOLINT(performance-unnecessary-copy-initialization): see above.
    return templateIdentity(edi::project_edi_files(inputs));
}

std::string ScanSession::templateIdentity(const std::vector<std::pair<std::string, std::string>>& files) {
    QCryptographicHash hash(QCryptographicHash::Sha256);
    const auto add = [&hash](std::string_view line) {
        hash.addData(QByteArrayView(line.data(), static_cast<qsizetype>(line.size())));
        hash.addData(QByteArrayView("\n", 1));
    };
    for (const auto& [path, body] : files) {
        if (path == "project.edi" || path == "reports/report.edi") {
            continue;
        }
        hash.addData(QByteArrayView(path.data(), static_cast<qsizetype>(path.size())));
        hash.addData(QByteArrayView("\0", 1));
        std::size_t start = 0;
        bool correlations = false;
        // Blank lines and a `loop_` line wait for the next line: the correlation loop takes them with it.
        std::vector<std::string_view> pending;
        while (start < body.size()) {
            const std::size_t end = std::min(body.find('\n', start), body.size());
            const std::string_view line(body.data() + start, end - start);
            start = end + 1;
            // A fit's results (its summary, its banks, the start values it began from) are what a run writes, not
            // the template it ran from: a finished scan leaves its results current.
            // Nor is the Shared list (ADR-0116 decision 13): sharing changes how the next fit continues, not which
            // results are current, so it never removes the rows a next fit continues from.
            if (line.starts_with("_fit_parameter_correlation.") || line.starts_with("_fit_parameter.") ||
                line.starts_with("_fit_result.") || line.starts_with("_fit_result_bank.") ||
                line.starts_with("_parametric_fit_shared.")) {
                correlations = true;
                pending.clear();
                continue;
            }
            // A chart item takes the blank lines before it along, so a project hashes as it did without one.
            if (line.starts_with("_correlation_chart.") || line.starts_with("_pattern_chart.") ||
                line.starts_with("_evolution_chart.")) {
                pending.clear();
                continue;
            }
            if (correlations && !line.empty()) {
                continue;
            }
            correlations = false;
            if (line.empty() || line == "loop_") {
                pending.push_back(line);
                continue;
            }
            for (const std::string_view held : pending) {
                add(held);
            }
            pending.clear();
            if (!line.starts_with("_fitting_mode.")) {
                add(line);
            }
        }
        for (const std::string_view held : pending) {
            add(held);
        }
    }
    return hash.result().toHex().toStdString();
}

namespace {

// The earlier result files wait here while they are replaced, so a failure can always put them back; a failure that
// cannot leaves them here, and the refusal says so.
// One directory per replacement, never reused: the files a fresh run or Reset fits took stay there until an Undo puts
// them back, so they are on disk whatever fails later.
fs::path set_aside_dir(const edi::Project& project, const std::string& name) {
    return analysis_dir(project) / ".edi-set-aside" / name;
}

std::string fresh_name(const char* kind) {
    static int serial = 0;
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    return std::string(kind) + "-" + std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(now).count()) +
           "-" + std::to_string(++serial);
}

// Renames `from` over `to`. The source is proven first, and nothing is removed before the rename, which replaces
// `to` in one step: a failure leaves both as they were.
void move_file(const fs::path& from, const fs::path& to) {
    std::error_code error;
    if (!fs::exists(from, error)) {
        throw std::runtime_error("cannot move " + from.string() + ": it is not there");
    }
    crysta::output::rename(from, to, error);
    if (error) {
        throw std::runtime_error("cannot move " + from.string() + " to " + to.string() + ": " + error.message());
    }
}

// Moves the present result files aside, recording in `moved` each one that moved; a failure throws with `moved`
// telling the caller, which alone undoes them, what to move back.
void set_aside(const edi::Project& project, const ScanSession::Files& present, const fs::path& aside,
               std::vector<int>& moved) {
    moved.reserve(kResultFileCount); // Every successful rename can be recorded without a later allocation.
    const fs::path directory = analysis_dir(project);
    crysta::output::own_folder(aside, working_root(project));
    for (int which = 0; which < kResultFileCount; ++which) {
        if (*slot(present, which)) {
            move_file(directory / kResultFiles[which], aside / kResultFiles[which]);
            moved.push_back(which);
        }
    }
}

// Moves back what `moved` says went aside; false when one could not (it stays aside).
bool move_back(const edi::Project& project, const fs::path& aside, const std::vector<int>& moved) {
    bool all = true;
    for (const int which : moved) {
        try {
            move_file(aside / kResultFiles[which], analysis_dir(project) / kResultFiles[which]);
        } catch (const std::exception&) {
            all = false;
        }
    }
    return all;
}

// A set-aside folder that cannot be removed stays where it is: its name is never taken again (fresh_name), so nothing
// is written into it later.
void drop_set_aside(const fs::path& aside) {
    std::error_code error;
    (void)crysta::output::remove_all(aside, error);
}

// A staged file that cannot be removed stays: the next write at its name removes it first, or refuses
// (write_temporary_file), so it is never written through.
void drop_staged(const fs::path& directory, int which) {
    std::error_code error;
    (void)crysta::output::remove(directory / (std::string(kResultFiles[which]) + ".edi-staged"), error);
}

QString kept_aside(const fs::path& aside, const std::exception& refusal) {
    return QStringLiteral("%1; the earlier result files are kept in %2")
        .arg(QString::fromUtf8(refusal.what()), QString::fromStdString(aside.string()));
}

// A parametric fit publishes the result files as one set: one it interrupted is settled first, and copying the files
// holds its publication lock shared, so no fit swaps the set meanwhile. Taking them away or putting them back (Reset
// fits, its Undo) changes the set, so it holds the lock alone: no reader or second Reset meets it.
template <typename Lock>
void hold_results(const edi::Project& project, std::optional<Lock>& held) {
    const fs::path directory = analysis_dir(project);
    crysta::recover_publication(directory);
    held.emplace(directory);
}

}  // namespace

QString ScanSession::copyFiles(const edi::Project& project, Files& copied) {
    const fs::path directory = analysis_dir(project);
    copied = {};
    try {
        std::optional<crysta::PublicationReadLock> held;
        hold_results(project, held);
        for (int which = 0; which < kResultFileCount; ++which) {
            *slot(copied, which) = read_file(directory / kResultFiles[which]);
        }
        migrateRunBytes(copied.run);
    } catch (const std::exception& refusal) {
        return QString::fromUtf8(refusal.what());
    }
    return {};
}

QString ScanSession::takeFiles(const edi::Project& project, Files& taken) {
    const fs::path directory = analysis_dir(project);
    taken = {};
    std::optional<crysta::PublicationWriteLock> held;
    try {
        hold_results(project, held);
        for (int which = 0; which < kResultFileCount; ++which) {
            *slot(taken, which) = read_file(directory / kResultFiles[which]);
        }
        migrateRunBytes(taken.run);
    } catch (const std::exception& refusal) {
        return QString::fromUtf8(refusal.what());
    }
    // Set aside, all or none, and kept there until an Undo puts them back (the caller holds the bytes too).
    const fs::path aside = set_aside_dir(project, fresh_name("taken"));
    std::string kept = aside.string(); // Own the post-rename recovery path before the first move.
    std::vector<int> moved;
    try {
        own_analysis_dir(project);
        set_aside(project, taken, aside, moved);
    } catch (const std::exception& refusal) {
        if (!move_back(project, aside, moved)) {
            return kept_aside(aside, refusal);
        }
        drop_set_aside(aside);
        return QString::fromUtf8(refusal.what());
    }
    taken.kept = std::move(kept);
    run_ = {};
    return {};
}

QString ScanSession::putFiles(const edi::Project& project, const Files& files, bool* committed) {
    if (committed) *committed = false;
    // Parse/copy and own every bounded rename receipt before touching staging.
    Run restored;
    (void)decodeRun(files.run, restored);
    std::vector<int> staged, moved_aside, moved_in;
    staged.reserve(kResultFileCount);
    moved_aside.reserve(kResultFileCount);
    moved_in.reserve(kResultFileCount);
    const fs::path directory = analysis_dir(project);
    Files current;
    std::optional<crysta::PublicationWriteLock> held;
    try {
        own_analysis_dir(project);
        hold_results(project, held);
        for (int which = 0; which < kResultFileCount; ++which) {
            *slot(current, which) = read_file(directory / kResultFiles[which]);
        }
    } catch (const std::exception& refusal) {
        return QString::fromUtf8(refusal.what());
    }
    const fs::path aside = set_aside_dir(project, fresh_name("replaced"));
    const fs::path captured = files.kept.empty() ? fs::path{} : fs::path(files.kept);
    // 1. The wanted files written beside their places; a failure here changes nothing.
    const Files& wanted = files;
    try {
        for (int which = 0; which < kResultFileCount; ++which) {
            if (const std::optional<std::string>& text = *slot(wanted, which)) {
                const fs::path path = directory / (std::string(kResultFiles[which]) + ".edi-staged");
                staged.push_back(which);
                const auto& saved = project.link()->saved_scan_names;
                const bool point = which == 0;
                const bool bank = which == 4;
                const bool written = saved && (point || bank)
                                         ? crysta::output::write_temporary_file(
                                               path, edi::canonical_scan_csv(*saved, bank, *text))
                                         : crysta::output::write_temporary_file(path, *text);
                if (!written) {
                    throw std::runtime_error("cannot write " + path.string());
                }
            }
        }
    } catch (const std::exception& refusal) {
        for (const int which : staged) {
            drop_staged(directory, which);
        }
        return QString::fromUtf8(refusal.what());
    }
    // 2. The present files set aside; 3. the staged ones moved in. A failure puts the earlier ones back.
    try {
        set_aside(project, current, aside, moved_aside);
        for (const int which : staged) {
            move_file(directory / (std::string(kResultFiles[which]) + ".edi-staged"), directory / kResultFiles[which]);
            moved_in.push_back(which);
        }
    } catch (const std::exception& refusal) {
        // Undone here alone, exactly as far as it went: the files moved in go back to their staged names (the bytes
        // to put back stay on disk), then the files set aside return.
        bool whole = true;
        for (const int which : moved_in) {
            try {
                move_file(directory / kResultFiles[which], directory / (std::string(kResultFiles[which]) + ".edi-staged"));
            } catch (const std::exception&) {
                whole = false;
            }
        }
        whole = move_back(project, aside, moved_aside) && whole;
        if (!whole) {
            return kept_aside(aside, refusal);
        }
        for (const int which : staged) {
            drop_staged(directory, which);
        }
        drop_set_aside(aside);
        return QString::fromUtf8(refusal.what());
    }
    // All actual result files have committed. The caller must finish its already
    // prepared model restore even if later cleanup/presentation cannot complete.
    if (committed) *committed = true;
    static_assert(std::is_nothrow_move_assignable_v<Run>);
    run_ = std::move(restored);
    // Put back: the replaced files and the copies kept when these were taken go.
    drop_set_aside(aside);
    if (!files.kept.empty()) {
        drop_set_aside(captured);
    }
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
        own_analysis_dir(project);
        put_file(analysis_dir(project) / kResultFiles[2], bytes);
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
    std::error_code error;
    const bool present = fs::exists(record, error);
    try {
        own_analysis_dir(project);
        crysta::output::own_folder(aside, working_root(project));
        if (present) {
            move_file(record, aside / kResultFiles[2]);
        }
    } catch (const std::exception& refusal) {
        drop_set_aside(aside);
        return QString::fromUtf8(refusal.what());
    }
    try {
        put_file(record, bytes);
    } catch (const std::exception& refusal) {
        if (present) {
            try {
                move_file(aside / kResultFiles[2], record);
            } catch (const std::exception&) {
                return QStringLiteral("%1; the run record is kept in %2")
                    .arg(QString::fromUtf8(refusal.what()), QString::fromStdString(aside.string()));
            }
        }
        drop_set_aside(aside);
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
    try {
        own_analysis_dir(project);
        std::error_code error;
        if (fs::exists(aside / kResultFiles[2], error)) {
            move_file(aside / kResultFiles[2], record);  // replaces the earlier record in one step
        } else {
            put_file(record, std::nullopt);  // there was none before the swap
        }
    } catch (const std::exception& refusal) {
        readRun(project);
        return QStringLiteral("%1; the newer run record is kept in %2")
            .arg(QString::fromUtf8(refusal.what()), QString::fromStdString(aside.string()));
    }
    drop_set_aside(aside);
    readRun(project);
    return {};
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
    return *index_;
}

}  // namespace edi_app
