// SPDX-License-Identifier: BSD-3-Clause
#include "online_search.hpp"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QLoggingCategory>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPointer>
#include <QRegularExpression>
#include <QTimer>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <numeric>
#include <optional>
#include <stdexcept>
#include <utility>

#include "background.hpp"
#include "experiment_view_model.hpp"
#include "edi/ascii_text.hpp"
#include "edi/nexus.hpp"
#include "edi/online_fetch.hpp"
#include "edi/online_link.hpp"
#include "edi/online_location.hpp"
#include "file_places.hpp"
#include "online_fetch.hpp"
#include "online_sources.hpp"
#include "project_view_model.hpp"

namespace edi_app {
namespace {
// A refusal that begins with the file's name, shown as it is.
struct NamedRefusal : std::invalid_argument {
    using std::invalid_argument::invalid_argument;
};
}  // namespace

namespace {

QString field_hint(const QString& key) {
    static const QHash<QString, QString> hints{
        {QStringLiteral("formula"), QCoreApplication::translate("OnlineSearch", "any order: LaCoO3, La Co O3")},
        {QStringLiteral("elements"), QCoreApplication::translate("OnlineSearch", "all of them: La Co O")},
        {QStringLiteral("space_group"), QCoreApplication::translate("OnlineSearch", "Hermann-Mauguin: P m -3 m")},
        {QStringLiteral("radiation"), QCoreApplication::translate("OnlineSearch", "neutron or xray")},
        {QStringLiteral("technique"), QCoreApplication::translate("OnlineSearch", "powder, single crystal, time-of-flight…")},
        {QStringLiteral("address"), QCoreApplication::translate("OnlineSearch", "https://… of a file or folder")},
    };
    return hints.value(key);
}

// The source id while a web address the user types is read instead of a collection (ADR-0130). No list offers it.
QString web_source() { return QStringLiteral("web"); }

// A file's format by its extension, as the collection names formats; empty for one edi does not load.
std::string format_of(const std::string& name) {
    const auto dot = name.rfind('.');
    if (dot == std::string::npos) return {};
    std::string extension = name.substr(dot + 1);
    extension = edi::ascii_lower(std::move(extension));
    const QString type = u'.' + QString::fromStdString(extension);
    const bool known = extension == "cif" || extension == "edi" || text_data_types().contains(type) ||
                       (edi::nexus::available() && hdf5_data_types().contains(type));
    return known ? extension : std::string();
}

// Whether a page of `kind` loads a file of `format`: structures and experiments from .edi or CIF, as From file… takes
// them, measured data from the types From file… takes (an instrument file, published beside the tutorials' data, is
// not one).
bool kind_takes(const std::string& kind, const std::string& format) {
    if (format.empty()) return false;
    if (kind == "structure" || kind == "experiment") return format == "edi" || format == "cif";
    return format != "cif" && format != "edi" && format != "irf";
}

// Whether a found entry belongs on a measured-data page: a collection lists its tutorial instrument file with the data
// it is published beside, and an observation loader cannot read it. Structures and experiments keep their entries.
bool entry_loads_on(const std::string& kind, const edi::online::Entry& entry) {
    if (kind != "data") return true;
    return std::all_of(entry.files.begin(), entry.files.end(),
                       [&kind](const edi::online::File& file) { return kind_takes(kind, file.format); });
}

Q_LOGGING_CATEGORY(lcSearch, "edi.online.search")

constexpr int kChunk = 100;  // COD entries loaded at once (the owner, 2026-11-04)

// A journal name as the abbreviation table is keyed: letters and digits only, in lower case, so punctuation and
// spacing differences between COD's spelling and the list's do not matter.
QString journal_key(const QString& name) {
    QString key;
    for (const QChar c : name)
        if (c.isLetterOrNumber()) key += c.toLower();
    return key;
}

edi::online::Query query_from(const QHash<QString, QString>& values) {
    edi::online::Query q;
    const auto s = [&values](const char* key) { return values.value(QLatin1String(key)).toStdString(); };
    q.id = s("id");
    q.name = s("name");
    q.formula = s("formula");
    q.elements = s("elements");
    q.space_group = s("space_group");
    q.radiation = s("radiation");
    q.technique = s("technique");
    q.instrument = s("instrument");
    return q;
}

OnlineEntry entry_value(const edi::online::Entry& e) {
    OnlineEntry out;
    out.id = QString::fromStdString(e.id);
    out.kind = QString::fromStdString(e.kind);
    out.name = QString::fromStdString(e.name);
    out.formula = QString::fromStdString(e.formula);
    out.spaceGroup = QString::fromStdString(e.space_group);
    out.radiation = QString::fromStdString(e.radiation);
    out.technique = QString::fromStdString(e.technique);
    out.instrument = QString::fromStdString(e.instrument);
    out.source = QString::fromStdString(e.source);
    out.format = e.files.empty() ? QString() : QString::fromStdString(e.files.front().format);
    out.description = QString::fromStdString(e.description);
    for (const std::string& id : e.structures) out.structureIds.append(QString::fromStdString(id));
    return out;
}


}  // namespace

int OnlineResultsModel::rowCount(const QModelIndex& parent) const { return parent.isValid() ? 0 : static_cast<int>(entries_.size()); }

QVariant OnlineResultsModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() < 0 || static_cast<std::size_t>(index.row()) >= entries_.size()) return {};
    const edi::online::Entry& e = entries_[static_cast<std::size_t>(index.row())];
    switch (role) {
        case IdRole: return QString::fromStdString(e.id);
        case KindRole: return QString::fromStdString(e.kind);
        case NameRole: return QString::fromStdString(e.name);
        case DescriptionRole: return QString::fromStdString(e.description);
        case FormulaRole: return QString::fromStdString(e.formula);
        case SpaceGroupRole: return QString::fromStdString(e.space_group);
        case HasCellRole: return e.cell.size() == 6;
        case CellARole: return e.cell.size() == 6 ? e.cell[0] : 0.0;
        case CellBRole: return e.cell.size() == 6 ? e.cell[1] : 0.0;
        case CellCRole: return e.cell.size() == 6 ? e.cell[2] : 0.0;
        case CellAlphaRole: return e.cell.size() == 6 ? e.cell[3] : 0.0;
        case CellBetaRole: return e.cell.size() == 6 ? e.cell[4] : 0.0;
        case CellGammaRole: return e.cell.size() == 6 ? e.cell[5] : 0.0;
        case RadiationRole: return QString::fromStdString(e.radiation);
        case TechniqueRole: return QString::fromStdString(e.technique);
        case InstrumentRole: return QString::fromStdString(e.instrument);
        case SourceRole: return QString::fromStdString(e.source);
        case ReferenceRole:
        case ReferenceStyledRole: {
            const edi::online::Reference parts = edi::online::reference_parts(e, journalShown(e.journal).toStdString());
            const QString authors = QString::fromStdString(parts.authors), where = QString::fromStdString(parts.where);
            if (role == ReferenceRole) return authors.isEmpty() ? where : where.isEmpty() ? authors : authors + QStringLiteral(", ") + where;
            // Styled text for the table's cell: the authors in italic.
            const QString italic = authors.isEmpty() ? QString() : QStringLiteral("<i>%1</i>").arg(authors.toHtmlEscaped());
            return italic.isEmpty() ? where.toHtmlEscaped() : where.isEmpty() ? italic : italic + QStringLiteral(", ") + where.toHtmlEscaped();
        }
        case ReferenceUrlRole: return QString::fromStdString(edi::online::reference_url(e));
        default: return {};
    }
}

QHash<int, QByteArray> OnlineResultsModel::roleNames() const {
    return {{IdRole, "id"},           {KindRole, "kind"},           {NameRole, "name"},           {FormulaRole, "formula"},
            {SpaceGroupRole, "spaceGroup"}, {HasCellRole, "hasCell"},   {CellARole, "cellA"},         {CellBRole, "cellB"},
            {CellCRole, "cellC"},         {CellAlphaRole, "cellAlpha"}, {CellBetaRole, "cellBeta"},   {CellGammaRole, "cellGamma"},
            {RadiationRole, "radiation"}, {TechniqueRole, "technique"}, {InstrumentRole, "instrument"}, {SourceRole, "source"},
            {ReferenceRole, "reference"},   {ReferenceUrlRole, "referenceUrl"}, {ReferenceStyledRole, "referenceStyled"},
            {DescriptionRole, "description"}};
}

void OnlineResultsModel::setJournalAbbreviations(QHash<QString, QString> byName) {
    journals_ = std::move(byName);
    if (!entries_.empty())
        emit dataChanged(index(0), index(static_cast<int>(entries_.size()) - 1), {ReferenceRole, ReferenceStyledRole});
}

QString OnlineResultsModel::journalShown(const std::string& journal) const {
    const QString name = QString::fromStdString(journal);
    return journals_.value(journal_key(name), name);
}

void OnlineResultsModel::append(std::vector<edi::online::Entry> entries) {
    if (entries.empty()) return;
    const int first = static_cast<int>(entries_.size());
    beginInsertRows({}, first, first + static_cast<int>(entries.size()) - 1);
    entries_.insert(entries_.end(), std::make_move_iterator(entries.begin()), std::make_move_iterator(entries.end()));
    endInsertRows();
    emit countChanged();
}

void OnlineResultsModel::assign(std::vector<edi::online::Entry> entries) {
    beginResetModel();
    entries_ = std::move(entries);
    endResetModel();
    emit countChanged();
}

const edi::online::Entry* OnlineResultsModel::at(int row) const {
    return row >= 0 && static_cast<std::size_t>(row) < entries_.size() ? &entries_[static_cast<std::size_t>(row)] : nullptr;
}

int OnlineChoiceModel::rowCount(const QModelIndex& parent) const { return parent.isValid() ? 0 : static_cast<int>(choices_.size()); }

QVariant OnlineChoiceModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= choices_.size()) return {};
    const Choice& c = choices_[index.row()];
    switch (role) {
        case KeyRole: return c.key;
        case NameRole: return c.name;
        case HintRole: return c.hint;
        case OptionsRole: return c.options;
        default: return {};
    }
}

QHash<int, QByteArray> OnlineChoiceModel::roleNames() const {
    return {{KeyRole, "key"}, {NameRole, "name"}, {HintRole, "hint"}, {OptionsRole, "options"}};
}

QStringList OnlineChoiceModel::optionsAt(int row) const { return row >= 0 && row < choices_.size() ? choices_[row].options : QStringList(); }

QString OnlineChoiceModel::hintAt(int row) const { return row >= 0 && row < choices_.size() ? choices_[row].hint : QString(); }

int OnlineChoiceModel::indexOfKey(const QString& key) const {
    for (int i = 0; i < choices_.size(); ++i)
        if (choices_[i].key == key) return i;
    return -1;
}

QString OnlineChoiceModel::keyAt(int row) const { return row >= 0 && row < choices_.size() ? choices_[row].key : QString(); }

void OnlineChoiceModel::assign(QList<Choice> choices) {
    beginResetModel();
    choices_ = std::move(choices);
    endResetModel();
    emit countChanged();
}

OnlineSearch::OnlineSearch(OnlineSourcesModel* sources, QObject* parent)
    : QObject(parent), sources_(sources), results_(new OnlineResultsModel(this)), sources_model_(new OnlineChoiceModel(this)),
      fields_model_(new OnlineChoiceModel(this)) {
    if (sources_) connect(sources_, &OnlineSourcesModel::sourcesChanged, this, [this] {
        refreshSources();
        // A source disabled or removed in Preferences leaves the selection: the first still offered, or none.
        if (!source_id_.isEmpty() && !eligible(source_id_)) setSourceId(sources_model_->keyAt(0));
        // The same source at another address is another catalogue: nothing of the earlier one stays or still arrives.
        if (catalogue() != catalogue_) {
            reset();
            refreshFields();
        }
    });
    // Connected before any receiver, so the message comes before the load's own.
    const auto tell = [this](QObject* project, QObject* target, const QList<QUrl>& files) {
        const QStringList names = std::exchange(unsaved_names_, {});
        if (auto* const to = qobject_cast<ProjectViewModel*>(project); to != nullptr && !names.isEmpty())
            to->noteLeftOut(target, files, left_out_of_folder(unsaved_folder_files(names)));
    };
    connect(this, &OnlineSearch::fileReady, this,
            [tell](const QString&, const QUrl& file, const OnlineEntry&, QObject* project, QObject* target) { tell(project, target, {file}); });
    connect(this, &OnlineSearch::filesReady, this,
            [tell](const QList<QUrl>& files, QObject* project, QObject* target) { tell(project, target, files); });
    refreshSources();
    refreshFields();
}

void OnlineSearch::refreshSources() {
    QList<OnlineChoiceModel::Choice> choices;
    if (sources_)
        for (const OnlineSourcesModel::Source& s : sources_->sourcesFor(kind_)) choices.append({s.id, s.name, {}});
    sources_model_->assign(std::move(choices));
    emit sourcesChanged();
}

QString OnlineSearch::catalogue() const {
    return (QStringList{kind_, source_id_} + (sources_ ? sources_->urlsOf(source_id_) : QStringList())).join(u'\n');
}

void OnlineSearch::refreshFields() {
    catalogue_ = catalogue();
    field_values_.clear();
    const QStringList bases = sources_ ? sources_->urlsOf(source_id_) : QStringList();
    const auto cached = indexes_.value(bases.join(u'\n'));
    buildFields(sources_ && !codService(sources_->urlOf(source_id_)) ? cached.get() : nullptr);
}

void OnlineSearch::buildFields(const edi::online::Index* index) {
    choices_known_ = index != nullptr;
    QStringList keys;
    if (source_id_ == web_source()) {
        fields_model_->assign({{QStringLiteral("address"), {}, field_hint(QStringLiteral("address")), {}}});
        emit fieldsChanged();
        return;
    }
    // Structures take the same fields from every source (the owner, 2026-11-04); for COD, Name is its free-text search.
    if (kind_ == QStringLiteral("structure")) keys = {QStringLiteral("id"), QStringLiteral("name"), QStringLiteral("formula"), QStringLiteral("elements"), QStringLiteral("space_group")};
    else keys = {QStringLiteral("id"), QStringLiteral("name"), QStringLiteral("formula"), QStringLiteral("elements"), QStringLiteral("radiation"), QStringLiteral("technique"), QStringLiteral("instrument")};
    QList<OnlineChoiceModel::Choice> choices;
    for (const QString& key : keys) {
        OnlineChoiceModel::Choice choice{key, {}, field_hint(key), {}};
        // Radiation and technique are selectors over the collection's own values (the owner, 2026-11-04).
        if (index != nullptr && (key == QStringLiteral("radiation") || key == QStringLiteral("technique"))) {
            const std::string kind = kind_.toStdString();
            for (const edi::online::Entry& e : index->entries) {
                if (e.kind != kind) continue;
                const QString value = QString::fromStdString(key == QStringLiteral("radiation") ? e.radiation : e.technique);
                if (!value.isEmpty() && !choice.options.contains(value)) choice.options.append(value);
            }
            choice.options.sort(Qt::CaseInsensitive);
        }
        choices.append(std::move(choice));
    }
    fields_model_->assign(std::move(choices));
    emit fieldsChanged();
}

void OnlineSearch::prepare() {
    if (!sources_) return;
    const QString base = sources_->urlOf(source_id_);
    if (base.isEmpty() || codService(base)) return;
    withIndex(sources_->urlsOf(source_id_), [this, generation = generation_](const edi::online::Index* index, const QString&, bool) {
        if (index != nullptr && generation == generation_) buildFields(index);
    });
}

void OnlineSearch::setField(const QString& key, const QString& value) { field_values_.insert(key, value); }

OnlineSearch::~OnlineSearch() = default;

void OnlineSearch::setKind(const QString& kind) {
    if (kind_ == kind) return;
    kind_ = kind;
    emit kindChanged();
    refreshSources();
    reset();
    if (sources_model_->indexOfKey(source_id_) < 0) setSourceId(sources_model_->keyAt(0));
    else refreshFields();
}

void OnlineSearch::setSourceId(const QString& id) {
    if (source_id_ == id) return;
    source_id_ = id;
    reset();
    refreshFields();
    emit sourceIdChanged();
    emit sourceNameChanged();
}

QString OnlineSearch::sourceName() const {
    if (source_id_ == web_source()) return tr("Web address");
    return sources_ ? sources_->nameOf(source_id_) : QString();
}


QString OnlineSearch::alternativeName() const { return sources_ ? sources_->nameOf(alternative_id_) : QString(); }

bool OnlineSearch::eligible(const QString& id) const {
    if (id == web_source()) return true;
    if (!sources_ || id.isEmpty()) return false;
    for (const OnlineSourcesModel::Source& s : sources_->sourcesFor(kind_))
        if (s.id == id) return true;
    return false;
}

bool OnlineSearch::codService(const QString& url) const {
    return sources_ && sources_->isCod(source_id_) && !QUrl(url).isLocalFile() && QUrl(url).scheme() != QStringLiteral("file");
}

void OnlineSearch::search() {
    const QHash<QString, QString> values = field_values_;
    if (!sources_) return;
    const bool web = source_id_ == web_source();
    const QString base = web ? QString() : sources_->urlOf(source_id_);
    if ((base.isEmpty() && !web) || !eligible(source_id_)) {
        fail(tr("Choose a source first"), false);
        return;
    }
    loadJournals();
    const int generation = nextGeneration();
    forgetPaging();
    message_.clear();
    detail_.clear();
    unreachable_ = false;
    alternative_id_.clear();
    emit messageChanged();
    emit detailChanged();
    emit unreachableChanged();
    emit alternativeIdChanged();
    emit alternativeNameChanged();
    results_->assign({});
    searched_ = false;
    emit searchedChanged();
    if (generation != generation_) return;  // ended by a reader of the above
    setBusy(true);
    if (web) {
        ownLoad(address_project_, address_target_);  // from here on, so one gone while the address resolves ends it
        if (ended(generation)) return;
        searchAddress(values.value(QStringLiteral("address")), generation);
        return;
    }
    edi::online::Query query;
    try {
        query = query_from(values);
        if (!query.formula.empty()) edi::online::hill_formula(query.formula);
        if (!query.elements.empty()) edi::online::element_list(query.elements);
    } catch (const std::exception& error) {
        fail(QString::fromUtf8(error.what()), false);
        if (generation == generation_ && !choices_known_) prepare();  // a reader of the message may have ended it
        return;
    }
    if (codService(base)) {
        // COD searched its metadata for the Name already (`text`); the other fields are checked here on each answer.
        // The service holds eight element slots and no result filter of its own: the whole query is applied to the
        // mapped answer, so nothing typed is silently dropped.
        chunk_rest_ = query;
        chunk_rest_.name.clear();
        chunk_rest_.formula_exact = true;  // COD's own formula search is exact; the collection's is amount-free
        chunk_base_ = base;
        const std::string root = base.toStdString();
        // The count first; up to 100 matches load at once, a longer answer by its id list, 100 at a time (the owner,
        // 2026-11-04).
        fetch(QUrl(QString::fromStdString(edi::online::cod_search_url(root, query, "count"))),
              // NOLINTNEXTLINE(bugprone-exception-escape): only libc++'s container growth past max_size() raises length_error here
              [this, generation, query, root](const QByteArray& bytes, const QString& error, bool unreachable) {
                  if (generation != generation_) return;
                  if (!error.isEmpty()) {
                      fail(error, unreachable);
                      return;
                  }
                  bool numeric = false;
                  const int count = QString::fromUtf8(bytes).trimmed().toInt(&numeric);
                  if (!numeric || count < 0) {
                      fail(tr("%1 answered with no count").arg(sourceName()), false);
                      return;
                  }
                  total_ = count;
                  pagingChanged();
                  if (count <= kChunk) {
                      fetch(QUrl(QString::fromStdString(edi::online::cod_search_url(root, query))),
                            [this, generation](const QByteArray& data, const QString& failure, bool offline) {
                                if (generation != generation_) return;
                                if (!failure.isEmpty()) {
                                    fail(failure, offline);
                                    return;
                                }
                                try {
                                    std::vector<edi::online::Entry> found = codAnswer(data);
                                    total_ = static_cast<int>(found.size());
                                    finish(std::move(found));
                                } catch (const std::exception& problem) {
                                    fail(QString::fromUtf8(problem.what()), false);
                                }
                            });
                      return;
                  }
                  fetch(QUrl(QString::fromStdString(edi::online::cod_search_url(root, query, "lst"))),
                        [this, generation](const QByteArray& data, const QString& failure, bool offline) {
                            if (generation != generation_) return;
                            if (!failure.isEmpty()) {
                                fail(failure, offline);
                                return;
                            }
                            pending_ids_.clear();
                            for (const QByteArray& line : data.split('\n')) {
                                const QByteArray id = line.trimmed();
                                if (!id.isEmpty()) pending_ids_.push_back(id.toStdString());
                            }
                            total_ = static_cast<int>(pending_ids_.size());
                            pagingChanged();
                            loadChunk(generation, true);
                        });
              });
        return;
    }
    withIndex(sources_->urlsOf(source_id_), [this, generation, query](const edi::online::Index* index, const QString& error, bool unreachable) {
        if (generation != generation_) return;
        if (index == nullptr) {
            fail(error, unreachable);
            return;
        }
        if (!choices_known_) buildFields(index);
        if (generation != generation_) return;  // ended by a reader of the new choices
        std::vector<edi::online::Entry> found;
        for (const edi::online::Entry* entry : edi::online::search(*index, kind_.toStdString(), query)) found.push_back(*entry);
        finish(std::move(found));
    });
}

void OnlineSearch::searchAddress(const QString& address, int generation) {
    auto resolve = std::make_shared<edi::online::Resolve>(address.toStdString());
    auto step = std::make_shared<std::function<void()>>();
    // The step holds itself weakly, here and below: only a request under way keeps it, so it is freed once it ends.
    const std::weak_ptr<std::function<void()>> itself = step;
    // NOLINTNEXTLINE(clang-analyzer-cplusplus.NewDeleteLeaks): the std::function owns the lambda; the analyzer does not follow libc++'s release of it
    *step = [this, generation, resolve, itself] {
        const std::shared_ptr<std::function<void()>> running = itself.lock();
        if (!running || ended(generation)) return;
        if (resolve->done()) {
            if (!resolve->ok()) {
                fail(QString::fromStdString(resolve->error()), resolve->unreachable());
                return;
            }
            try {
                // The index just read is the one its entries' linked structures come from.
                if (const edi::online::Location& found = resolve->location(); found.index)
                    indexes_.insert(QString::fromStdString(found.index_base), std::make_shared<edi::online::Index>(*found.index));
                finish(webEntries(resolve->location()));
                if (ended(generation)) return;
                unsaved_names_ = unsavedNames(resolve->location());
                loadFound(resolve->location().index.has_value());
            } catch (const NamedRefusal& error) {
                fail(QString::fromUtf8(error.what()), false, true);
            } catch (const std::exception& error) {
                fail(QString::fromUtf8(error.what()), false);
            }
            return;
        }
        fetch(QUrl(QString::fromStdString(resolve->url())),
              [this, generation, resolve, running](const QByteArray& bytes, const QString& error, bool unreachable) {
                  if (ended(generation)) return;
                  if (error.isEmpty())
                      resolve->answered(bytes.toStdString());
                  else
                      resolve->failed(error.toStdString(), unreachable);
                  (*running)();
              });
    };
    (*step)();
}

std::string OnlineSearch::webFormat(const std::string& name, bool folder) const {
    const std::string kind = kind_.toStdString();
    if (kind != "data") {
        std::string format = format_of(name);
        return kind_takes(kind, format) ? format : std::string();
    }
    const bool crystal = address_target_ != nullptr &&
                         address_target_->property("sampleFormToken").toString() == QStringLiteral("single crystal");
    // Every file of the folder its name calls a measurement: which of them load is known once they are here.
    // Reflections beside powder patterns are FullProf's results.
    const edi::MeasuredFileType type = edi::measured_file_type(name);
    if (type == edi::MeasuredFileType::None || (folder && !crystal && type == edi::MeasuredFileType::Reflections)) return {};
    return QFileInfo(QString::fromStdString(name)).suffix().toLower().toStdString();
}

QStringList OnlineSearch::unsavedNames(const edi::online::Location& location) const {
    QStringList names;
    for (const std::string& name : location.left_out)
        if (!webFormat(name, true).empty()) names.append(QString::fromStdString(name));
    return names;
}

std::vector<edi::online::Entry> OnlineSearch::webEntries(const edi::online::Location& location) const {
    const std::string kind = kind_.toStdString();
    const std::string host = QUrl(QString::fromStdString(location.link_url)).host().toStdString();
    std::vector<edi::online::Entry> entries;
    if (location.index) {
        // A folder serving an edi index is a collection: its entries, each file at its full address.
        for (const edi::online::Entry* found : edi::online::search(*location.index, kind, {})) {
            edi::online::Entry entry = *found;
            for (edi::online::File& file : entry.files) file.path = edi::online::location_url(location.index_base, file.path);
            entry.folder_url = location.link_url;
            entry.index_base = location.index_base;
            entries.push_back(std::move(entry));
        }
        return entries;
    }
    std::vector<edi::online::File> taken;
    for (const edi::online::LocatedFile& file : location.files) {
        const std::string format = webFormat(file.name, location.folder);
        if (format.empty()) continue;
        taken.push_back({file.url, format, file.sha256, file.bytes});
        edi::online::Entry entry;
        entry.id = file.name;
        entry.kind = kind;
        entry.name = file.name;
        entry.source = host;
        if (location.folder) entry.folder_url = location.link_url;
        entry.files = {taken.back()};
        entries.push_back(std::move(entry));
    }
    if (location.folder && kind == "data" && taken.size() > 1) {
        // A folder of measured data is also one row of all its files, loaded as a scan or as datasets.
        edi::online::Entry folder;
        const std::string path = location.link_url.substr(0, location.link_url.find_last_not_of('/') + 1);
        folder.id = path.substr(path.rfind('/') + 1);
        folder.kind = kind;
        folder.name = tr("%1 · %2 files").arg(QString::fromStdString(folder.id)).arg(taken.size()).toStdString();
        folder.source = host;
        folder.folder_url = location.link_url;
        folder.files = std::move(taken);
        entries.insert(entries.begin(), std::move(folder));
    }
    if (entries.empty()) {
        std::vector<std::string> unsaved;
        for (const QString& name : unsavedNames(location)) unsaved.push_back(name.toStdString());
        if (!unsaved.empty()) throw std::invalid_argument(edi::online::left_out_names_text(unsaved));
        // What the address does name, and where that loads. In a folder a .txt or .dat can be anything, such as a read me.
        const LoadPlace place = kind == "structure" ? LoadPlace::Structures : kind == "experiment" ? LoadPlace::Experiments : LoadPlace::Datasets;
        QString elsewhere;
        for (const edi::online::LocatedFile& file : location.files) {
            const WrongPlace wrong = wrong_place(QString::fromStdString(file.name), place, FileAt::Web);
            if (!location.folder || !wrong.any_text) elsewhere = wrong.text;
            if (!elsewhere.isEmpty()) break;
        }
        if (location.folder)
            throw std::invalid_argument("the folder holds no file this page loads" +
                                        (elsewhere.isEmpty() ? std::string() : ". " + elsewhere.toStdString()));
        if (elsewhere.isEmpty()) throw std::invalid_argument("this page does not load that kind of file");
        throw NamedRefusal(elsewhere.toStdString());
    }
    return entries;
}

std::vector<edi::online::Entry> OnlineSearch::codAnswer(const QByteArray& bytes) const {
    edi::online::Index answered;
    answered.schema = "edi-data-index/1";
    answered.entries = edi::online::cod_entries(bytes.toStdString());
    std::vector<edi::online::Entry> found;
    for (const edi::online::Entry* e : edi::online::search(answered, kind_.toStdString(), chunk_rest_)) found.push_back(*e);
    return found;
}

void OnlineSearch::loadChunk(int generation, bool first) {
    if (pending_ids_.empty() || loading_more_) return;
    loading_more_ = true;
    chunk_error_.clear();
    pagingChanged();
    const std::size_t n = std::min<std::size_t>(kChunk, pending_ids_.size());
    const std::vector<std::string> ids(pending_ids_.begin(), pending_ids_.begin() + static_cast<std::ptrdiff_t>(n));
    fetch(QUrl(QString::fromStdString(edi::online::cod_details_url(chunk_base_.toStdString(), ids))),
          [this, generation, n, first](const QByteArray& bytes, const QString& error, bool) {
              if (generation != generation_) return;
              loading_more_ = false;
              std::vector<edi::online::Entry> found;
              try {
                  if (!error.isEmpty()) throw std::runtime_error(error.toStdString());
                  found = codAnswer(bytes);
              } catch (const std::exception& problem) {
                  // The rows shown stay; the line under them offers the chunk again.
                  chunk_error_ = QString::fromUtf8(problem.what());
                  if (first) setBusy(false);
                  pagingChanged();
                  return;
              }
              pending_ids_.erase(pending_ids_.begin(), pending_ids_.begin() + static_cast<std::ptrdiff_t>(n));
              if (first) {
                  finish(std::move(found));
              } else {
                  results_->append(std::move(found));
                  if (const auto it = memory_.find(catalogue()); it != memory_.end()) it->entries = results_->entries();
              }
              if (const auto it = memory_.find(catalogue()); it != memory_.end()) it->pending = pending_ids_;
              pagingChanged();
          });
}

void OnlineSearch::pagingChanged() {
    emit totalChanged();
    emit checkedChanged();
    emit moreAvailableChanged();
    emit loadingMoreChanged();
    emit chunkErrorChanged();
}

void OnlineSearch::loadMore() {
    if (busy_ || loading_more_ || pending_ids_.empty()) return;
    loadChunk(generation_, !searched_);
}

void OnlineSearch::useAlternative() {
    if (alternative_id_.isEmpty()) return;
    setSourceId(alternative_id_);
}

namespace {
// The 4xx status a site answered, from a download's message; empty for any other failure.
QString refused_status(const QString& message) {
    static const QRegularExpression answered(QStringLiteral(" answered (4\\d\\d)$"));
    return answered.match(message).captured(1);
}
// The site knows no such file (any more).
bool gone_status(const QString& status) { return status == QStringLiteral("404") || status == QStringLiteral("410"); }
// A file its folder still lists and the site no longer has joins those that cannot be read.
void leave_out_gone(FolderLeftOut& left, const QString& name) {
    left.names.append(name);
    if (left.why.isEmpty()) left.why = QCoreApplication::translate("OnlineSearch", "%1 is listed but no longer at the address").arg(name);
}

// Where one request's file `name` is written: beside the request's others, as a series of joint fits reads one folder.
// Two entries with one file name never overwrite each other: the second goes into a folder of its own.
QString download_path(QTemporaryDir& downloads, const QString& name) {
    const QDir root(downloads.path());
    for (int n = 0;; ++n) {
        const QDir folder(root.filePath(QString::number(n)));
        if (folder.exists(name)) continue;
        root.mkpath(folder.path());
        return folder.filePath(name);
    }
}

// Empty with the reason when it could not be written.
QString write_download(QTemporaryDir& downloads, const QString& name, const QByteArray& bytes, QString& error) {
    const QString path = download_path(downloads, name);
    QFile out(path);
    if (!out.open(QIODevice::WriteOnly) || out.write(bytes) != bytes.size()) {
        error = QCoreApplication::translate("OnlineSearch", "The download could not be written to %1").arg(path);
        return {};
    }
    out.close();
    return QString(path);
}
}  // namespace

namespace {
std::vector<edi::DataKind> kinds_for(const QPointer<QObject>& target) {
    const auto* experiment = qobject_cast<const ExperimentViewModel*>(target.data());
    return folder_data_kinds(experiment != nullptr ? experiment->experiment() : nullptr);
}

// Where the measured-data file `f` comes from. A collection's file keeps its entry `id` and digest; a web address's its URL
// and the `folder` whose row it is, if any (ADR-0130).
CollectionOrigin file_origin(const edi::online::File& f, bool web, const QString& id, const QString& folder) {
    if (web) return CollectionOrigin{{}, QString::fromStdString(f.sha256), QString::fromStdString(f.path), folder};
    return CollectionOrigin{id, QString::fromStdString(f.sha256), {}, {}};
}

// One file to download: the entry it belongs to, where it is, what its index records of it, and the linked structure it
// holds (empty for the entry's own file).
struct EntryFile {
    QString entry, path, name, digest, structure;
    long long bytes = -1;
};

// Adds the first file of `e` to the files to download; `base` is where a web address's index lists it.
void want_file(QList<EntryFile>& wanted, const edi::online::Entry& e, const QString& structure, const std::string& base = {}) {
    const edi::online::File& f = e.files.front();
    const QString path = QString::fromStdString(base.empty() ? f.path : edi::online::location_url(base, f.path));
    wanted.append({QString::fromStdString(e.id), path, QString::fromStdString(edi::online::file_name(f)), QString::fromStdString(f.sha256), structure, f.bytes});
}

// Adds the structures `ids` that the experiment `own` links, as `index` lists them. The first one it does not list ends
// this and is returned.
std::optional<QString> want_structures(QList<EntryFile>& wanted, const edi::online::Index& index, const edi::online::Entry& own, const QStringList& ids) {
    for (const QString& id : ids) {
        const std::string wantedId = id.toStdString();
        const auto found = std::find_if(index.entries.begin(), index.entries.end(), [&wantedId](const edi::online::Entry& e) { return e.id == wantedId; });
        if (found == index.entries.end() || found->files.empty()) return id;
        want_file(wanted, *found, id, own.index_base);  // a web address's files are named by their full URLs
    }
    return std::nullopt;
}
}  // namespace

void OnlineSearch::refuseEntry(const OnlineEntry& fields, const QString& name, const QString& structure, const QString& problem,
                               bool unreachable, bool listed) {
    if (listed && !unreachable && gone_status(refused_status(problem))) {
        FolderLeftOut left;
        leave_out_gone(left, name);
        failFolder(left);
    } else if (!structure.isEmpty())
        fail(tr("%1 needs the structure %2, which could not be loaded: %3").arg(fields.name.isEmpty() ? fields.id : fields.name, structure, problem), false);
    else
        fail(problem, unreachable);
}

void OnlineSearch::checkOnlyFile(int generation, const std::shared_ptr<QList<QUrl>>& files, const QPointer<QObject>& target,
                                 const std::function<void()>& ready) {
    run_in_background([self = QPointer<OnlineSearch>(this), generation, files, ready, kinds = kinds_for(target)] {
        QList<CollectionOrigin> none;
        const FolderLeftOut left = keep_folder_measurements(kinds, *files, none);
        QMetaObject::invokeMethod(QCoreApplication::instance(), [self, generation, files, left, ready] {
            if (!self || self->ended(generation)) return;
            if (files->isEmpty())
                self->failFolder(left);
            else
                ready();
        }, Qt::QueuedConnection);
    });
}

void OnlineSearch::load(int row, QObject* project, QObject* target) {
    const edi::online::Entry* entry = results_->at(row);
    if (entry == nullptr || entry->files.empty() || !sources_) return;
    if (!eligible(source_id_)) {
        fail(tr("Choose a source first"), false);
        return;
    }
    if (entry->kind == "data" && entry->files.size() > 1) {
        // A folder's row: its files go to Load N datasets as, as several chosen rows do, each naming the entry, so a
        // scan of them can link the entry whole (ADR-0130).
        downloadFiles(entry->files, QStringList(static_cast<qsizetype>(entry->files.size()), QString::fromStdString(entry->id)),
                      QString::fromStdString(entry->folder_url), project, target, true, !entry->index_base.empty());
        return;
    }
    const QPointer<QObject> requestProject(project), requestTarget(target);
    ownLoad(project, target);
    const bool newTarget = target == nullptr;
    const QStringList bases = locations();
    OnlineEntry fields = entry_value(*entry);
    if (entry->kind == "data")
        fields.origin = file_origin(entry->files.front(), source_id_ == web_source(), QString::fromStdString(entry->id), {});
    const QString kind = QString::fromStdString(entry->kind);
    const int generation = generation_;
    // The only data file of a folder, which its name alone chose.
    const bool listed = entry->kind == "data" && !entry->folder_url.empty() && entry->index_base.empty();
    // The files to download, the experiment's linked structures first (their entries are in the same index), then
    // the entry's own; each checked against the index's size and digest before it reaches a loader.
    auto wanted = std::make_shared<QList<EntryFile>>();
    const auto start = [this, generation, fields, kind, bases, requestProject, requestTarget, newTarget, wanted, listed] {
        setBusy(true);
        const int count = static_cast<int>(wanted->size());
        auto files = std::make_shared<QList<QUrl>>();
        auto origin = std::make_shared<CollectionOrigin>(fields.origin);
        auto step = std::make_shared<std::function<void()>>();
        const std::weak_ptr<std::function<void()>> itself = step;
        const auto folder = std::make_shared<QTemporaryDir>();
        *step = [this, generation, fields, kind, bases, requestProject, requestTarget, newTarget, wanted, files, origin, itself, folder, listed, count] {
            const std::shared_ptr<std::function<void()>> running = itself.lock();
            if (!running || ended(generation)) return;
            if (wanted->isEmpty()) {
                const auto ready = [this, generation, fields, kind, files, origin, requestProject, requestTarget, newTarget, folder] {
                    setBusy(false);
                    if (ended(generation)) return;  // a busyChanged listener cancelled or replaced the request
                    OnlineEntry delivered = fields;
                    delivered.origin = *origin;
                    delivered.structureFiles = *files;
                    delivered.structureFiles.removeLast();
                    const QUrl own = files->last();
                    delivered_folders_.push_back(folder);
                    emit fileReady(kind, own, delivered, requestProject.data(), requestTarget.data(), newTarget);
                };
                if (!listed) {
                    ready();
                    return;
                }
                checkOnlyFile(generation, files, requestTarget, ready);
                return;
            }
            const EntryFile next = wanted->takeFirst();
            startFile(generation, next.name, count - static_cast<int>(wanted->size()), count);
            fetchToFile(bases, next.entry, next.path, next.bytes, next.digest, next.name, folder,
                        [this, generation, fields, next, files, origin, running, listed](const QString& written, const QString& problem, bool unreachable, const Relisted& now) {
                if (ended(generation)) return;
                if (!problem.isEmpty()) {
                    refuseEntry(fields, next.name, next.structure, problem, unreachable, listed);
                    return;
                }
                if (next.structure.isEmpty()) relist(*origin, now);
                files->append(QUrl::fromLocalFile(written));
                (*running)();
            });
        };
        (*step)();
    };
    if (entry->structures.empty()) {
        want_file(*wanted, *entry, {});
        start();
        return;
    }
    // A full experiment brings the structures it links (the owner, 2026-11-04): their entries come from the index.
    const QStringList ids = fields.structureIds;
    const edi::online::Entry own = *entry;
    // NOLINTNEXTLINE(bugprone-exception-escape): only libc++'s container growth past max_size() raises length_error here
    withIndex(own.index_base.empty() ? bases : QStringList{QString::fromStdString(own.index_base)},
              [this, generation, ids, own, wanted, start](const edi::online::Index* index, const QString& error, bool unreachable) {
        if (ended(generation)) return;
        if (index == nullptr) {
            fail(error, unreachable);
            return;
        }
        if (const std::optional<QString> missing = want_structures(*wanted, *index, own, ids)) {
            fail(tr("%1 needs the structure %2, which the collection does not list").arg(QString::fromStdString(own.name.empty() ? own.id : own.name), *missing), false);
            return;
        }
        want_file(*wanted, own, {});
        start();
    });
}

void OnlineSearch::loadAddress(const QString& address, QObject* project, QObject* target) {
    setSourceId(web_source());
    setField(QStringLiteral("address"), address.trimmed());
    address_project_ = project;
    address_target_ = target;
    search();
}

void OnlineSearch::loadFound(bool collection) {
    const int rows = results_->rowCount();
    const edi::online::Entry* first = results_->at(0);
    if (first == nullptr) {
        fail(tr("This address has nothing to load here"), false);
    } else if (collection && rows > 1) {
        // A whole collection is searched, not loaded.
        fail(tr("This address is a collection of %1 entries. Add it to the online sources in Preferences and choose From online database…").arg(rows), false);
    } else if (rows == 1 || first->files.size() > 1) {
        load(0, address_project_, address_target_);
    } else {
        QList<int> all(rows);
        std::iota(all.begin(), all.end(), 0);
        loadMany(all, address_project_, address_target_);
    }
}

void OnlineSearch::loadMany(const QList<int>& rows, QObject* project, QObject* target) {
    if (!sources_ || rows.isEmpty()) return;
    if (!eligible(source_id_)) {
        fail(tr("Choose a source first"), false);
        return;
    }
    std::vector<edi::online::File> files;
    QStringList ids;
    const edi::online::Entry* scan = nullptr;  // an entry of several files
    bool single = false;
    for (const int row : rows) {
        const edi::online::Entry* entry = results_->at(row);
        if (entry == nullptr || entry->files.empty()) continue;
        if (entry->files.size() > 1) scan = entry;
        else single = true;
        // Every file of the entry, each naming it.
        for (const edi::online::File& file : entry->files) {
            files.push_back(file);
            ids.append(QString::fromStdString(entry->id));
        }
    }
    if (scan != nullptr && single) {
        // One scan's files and unrelated ones make neither one scan nor a set of datasets.
        fail(tr("%1 is one scan of %2 files: load it on its own, not together with single files")
                 .arg(QString::fromStdString(scan->name.empty() ? scan->id : scan->name)).arg(scan->files.size()), false);
        return;
    }
    downloadFiles(files, ids, {}, project, target);
}

QStringList OnlineSearch::locations() const {
    // A web address's files are named by their full URLs.
    if (source_id_ == web_source() || !sources_) return {QString()};
    return sources_->urlsOf(source_id_);
}

FolderLeftOut keep_folder_measurements(const std::vector<edi::DataKind>& kinds, QList<QUrl>& files, QList<CollectionOrigin>& origins) {
    FolderLeftOut left;
    for (qsizetype i = files.size() - 1; i >= 0; --i) {
        const std::string path = files.at(i).toLocalFile().toStdString();
        std::string why;
        for (const edi::DataKind& kind : kinds) {
            std::string refusal = edi::folder_measurement_refusal(kind, path);
            if (refusal.empty()) {
                why.clear();
                break;
            }
            if (why.empty()) why = std::move(refusal);
        }
        if (why.empty()) continue;
        left.names.prepend(files.at(i).fileName());
        left.why = QString::fromStdString(why);
        files.removeAt(i);
        if (i < origins.size()) origins.removeAt(i);
    }
    return left;
}

namespace {
// Whether a link to the folder of the loaded `files` lists one of those `left` out again: every file of an index's entry,
// else those of one type.
bool lists_again(const QStringList& left, const QList<QUrl>& files, bool indexed) {
    return std::ranges::any_of(left, [&](const QString& name) {
        return indexed || std::ranges::any_of(files, [&name](const QUrl& kept) {
            return QFileInfo(kept.fileName()).suffix().compare(QFileInfo(name).suffix(), Qt::CaseInsensitive) == 0;
        });
    });
}

// The entry of a folder's one readable file, as a file at its own address has it.
OnlineEntry only_file_entry(const QUrl& file, const CollectionOrigin& origin) {
    OnlineEntry only;
    only.kind = QStringLiteral("data");
    only.id = only.name = file.fileName();
    only.origin = origin;
    only.origin.folder.clear();
    return only;
}
}  // namespace

void OnlineSearch::sortFolderFiles(int generation, const std::shared_ptr<QList<QUrl>>& files, const std::shared_ptr<QList<CollectionOrigin>>& origins,
                                   const QStringList& gone_names, const QPointer<QObject>& requestProject, const QPointer<QObject>& requestTarget,
                                   const std::shared_ptr<QTemporaryDir>& folder, bool indexed, const std::function<void()>& ready) {
    // NOLINTNEXTLINE(clang-analyzer-cplusplus.NewDeleteLeaks): the std::function owns the lambda; the analyzer does not follow libc++'s release of it
    run_in_background([self = QPointer<OnlineSearch>(this), generation, files, origins, gone_names, ready, requestProject, requestTarget, folder,
                       kinds = kinds_for(requestTarget), indexed] {
        FolderLeftOut left = keep_folder_measurements(kinds, *files, *origins);
        for (const QString& name : gone_names) leave_out_gone(left, name);
        QMetaObject::invokeMethod(QCoreApplication::instance(), [self, generation, files, origins, left, ready, requestProject, requestTarget, folder, indexed] {
            if (!self || self->ended(generation)) return;
            if (files->isEmpty()) {
                self->failFolder(left);
                return;
            }
            if (auto* const to = qobject_cast<ProjectViewModel*>(requestProject.data()); to != nullptr && !left.names.isEmpty())
                to->noteLeftOut(requestTarget, *files, left_out_of_folder(left.names));
            if (!self || self->ended(generation)) return;
            if (files->size() > 1) {
                const bool cut = lists_again(left.names, *files, indexed);
                for (CollectionOrigin& origin : *origins) {
                    origin.partial = cut;
                    origin.left_out = static_cast<int>(left.names.size());
                }
                ready();
                return;
            }
            // One readable file loads as a single file does, with no question about datasets.
            const OnlineEntry only = only_file_entry(files->front(), origins->front());
            self->setBusy(false);
            if (!self || self->ended(generation)) return;
            self->delivered_folders_.push_back(folder);
            emit self->fileReady(only.kind, files->front(), only, requestProject.data(), requestTarget.data(), false);
        }, Qt::QueuedConnection);
    });
}

void OnlineSearch::downloadFiles(const std::vector<edi::online::File>& chosen, const QStringList& ids, const QString& folder_url,
                                 QObject* project, QObject* target, bool whole, bool indexed) {
    struct Wanted {
        QString path, name, digest;
        long long bytes = -1;
    };
    auto wanted = std::make_shared<QList<Wanted>>();
    auto origins = std::make_shared<QList<CollectionOrigin>>();
    const bool web = source_id_ == web_source();
    for (std::size_t i = 0; i < chosen.size(); ++i) {
        const edi::online::File& f = chosen[i];
        wanted->append({QString::fromStdString(f.path), QString::fromStdString(edi::online::file_name(f)), QString::fromStdString(f.sha256), f.bytes});
        origins->append(file_origin(f, web, i < static_cast<std::size_t>(ids.size()) ? ids.at(static_cast<qsizetype>(i)) : QString(), folder_url));
    }
    if (wanted->isEmpty()) return;
    const QPointer<QObject> requestProject(project), requestTarget(target);
    ownLoad(project, target);
    const QStringList bases = locations();
    const int generation = generation_;
    auto files = std::make_shared<QList<QUrl>>();
    const auto changed = std::make_shared<bool>(false);  // a file was accepted as a newer index records it
    const auto gone_files = std::make_shared<QStringList>();  // listed by a web folder, and no longer there
    auto step = std::make_shared<std::function<void()>>();
    const std::weak_ptr<std::function<void()>> itself = step;
    const auto folder = std::make_shared<QTemporaryDir>();
    const int count = static_cast<int>(wanted->size());
    if (!web) indexed = true;  // a collection's entry
    setBusy(true);
    const bool measurements = whole && kind_ == QStringLiteral("data");
    *step = [this, generation, bases, wanted, files, itself, requestProject, requestTarget, folder, origins, changed, gone_files, measurements, indexed, count] {
        const std::shared_ptr<std::function<void()>> running = itself.lock();
        if (!running || ended(generation)) return;
        if (wanted->isEmpty()) {
            const auto ready = [this, generation, files, requestProject, requestTarget, origins, folder] {
                setBusy(false);
                if (ended(generation)) return;  // a busyChanged listener cancelled or replaced the request
                delivered_folders_.push_back(folder);
                for (CollectionOrigin& origin : *origins) origin.left_out += static_cast<int>(unsaved_names_.size());
                emit filesReady(*files, requestProject.data(), requestTarget.data(), *origins);
            };
            // A folder's or an entry's files are chosen by what they hold now that they are here, as those of a folder on
            // this computer.
            const auto sort = [this, generation, files, origins, gone_files, ready, requestProject, requestTarget, folder, indexed] {
                sortFolderFiles(generation, files, origins, *gone_files, requestProject, requestTarget, folder, indexed, ready);
            };
            const std::function<void()> next_step = measurements ? std::function<void()>(sort) : std::function<void()>(ready);
            if (*changed) checkOneListing(bases, *files, *origins, next_step);
            else next_step();
            return;
        }
        const Wanted next = wanted->takeFirst();
        startFile(generation, next.name, count - static_cast<int>(wanted->size()), count);
        fetchToFile(bases, origins->at(files->size()).id, next.path, next.bytes, next.digest, next.name, folder,
                    [this, generation, files, origins, changed, gone_files, running, name = next.name, listed = measurements && !indexed](const QString& written, const QString& problem, bool unreachable, const Relisted& now) {
            if (ended(generation)) return;
            // A listing can name a file that is gone: the rest of the folder still loads. An index vouches for its files.
            if (listed && !unreachable && gone_status(refused_status(problem))) {
                gone_files->append(name);
                origins->removeAt(files->size());
                (*running)();
                return;
            }
            if (!problem.isEmpty()) {
                fail(problem, unreachable);
                return;
            }
            relist((*origins)[files->size()], now);
            *changed = *changed || now.has_value();
            files->append(QUrl::fromLocalFile(written));
            (*running)();
        });
    };
    (*step)();
}

void OnlineSearch::relist(CollectionOrigin& origin, const Relisted& now) {
    if (now) origin.digest = QString::fromStdString(now->sha256);
}

void OnlineSearch::checkOneListing(const QStringList& bases, const QList<QUrl>& files, const QList<CollectionOrigin>& origins,
                                   const std::function<void()>& done) {
    // The index the last changed file was accepted from, kept since.
    withIndex(bases, [this, bases, generation = generation_, files, origins, done](const edi::online::Index* index, const QString& error, bool unreachable) {
        if (ended(generation)) return;
        if (index == nullptr) {
            fail(error, unreachable);
            return;
        }
        std::map<QString, std::map<QString, QString>> held;  // per entry, its files' digests by name
        for (qsizetype i = 0; i < files.size(); ++i) held[origins.at(i).id][files.at(i).fileName()] = origins.at(i).digest;
        for (const auto& [id, members] : held) {
            const edi::online::Entry* entry = edi::online::find(*index, id.toStdString());
            std::map<QString, QString> listed;
            if (entry != nullptr)
                for (const edi::online::File& file : entry->files)
                    listed[QString::fromStdString(edi::online::file_name(file))] = QString::fromStdString(file.sha256);
            if (listed != members) {
                indexes_.remove(bases.join(u'\n'));  // the next search reads the listing afresh
                fail(tr("%1 changed in the collection while it was downloaded: search again and select it again").arg(id), false);
                return;
            }
        }
        done();
    });
}

void OnlineSearch::cancelLoads() {
    // Every request in flight ends here: it neither writes nor reports (edi ADR-0069 operations).
    nextGeneration();
    setBusy(false);
}

void OnlineSearch::ownLoad(QObject* project, QObject* target) {
    load_project_ = project;
    load_target_ = target;
    load_for_project_ = project != nullptr;
    load_for_target_ = target != nullptr;
    for (QMetaObject::Connection& watch : load_watch_) disconnect(watch);
    const auto* owner = qobject_cast<const ProjectViewModel*>(project);
    if (owner == nullptr) return;
    // A download ends as soon as what it is for goes, not at its next answer.
    const auto left = [this] {
        if (!gone()) return;
        const int ended_at = nextGeneration();
        QMetaObject::invokeMethod(this, [this, ended_at] {
            if (ended_at == generation_) setBusy(false);
        }, Qt::QueuedConnection);
    };
    load_watch_ = {connect(owner, &ProjectViewModel::closed, this, left),
                   connect(owner, &ProjectViewModel::experimentModelsChanged, this, left),
                   connect(owner, &ProjectViewModel::newExperimentTargetChanged, this, left)};
}

// The project a load is for closed, or its experiment left that project.
bool OnlineSearch::gone() const {
    const auto* project = qobject_cast<const ProjectViewModel*>(load_project_.data());
    return (load_for_project_ && (load_project_.isNull() || (project != nullptr && project->retired()))) ||
           (load_for_target_ && (load_target_.isNull() ||
                                 (project != nullptr && load_target_ != project->newExperimentTarget() &&
                                  !project->experimentModels().contains(load_target_.data()))));
}

// Whether a load's step has nothing left to do: a newer request or Cancel ended it, or the project it was for closed or
// its experiment left that project. Such a load neither writes nor reports (edi ADR-0069 operations).
bool OnlineSearch::ended(int generation) {
    if (generation != generation_) return true;
    if (!gone()) return false;
    cancelLoads();
    return true;
}

int OnlineSearch::nextGeneration() {
    unsaved_names_.clear();
    ownLoad(nullptr, nullptr);
    stop_->stop();
    stop_ = std::make_shared<FetchStop>();
    const int generation = ++generation_;
    // A stopped request never answers, so what it was showing ends here.
    clearProgress();
    if (loading_more_) {
        loading_more_ = false;
        emit loadingMoreChanged();
    }
    return generation;
}

void OnlineSearch::forgetPaging() {
    pending_ids_.clear();
    total_ = -1;
    chunk_error_.clear();
    pagingChanged();
}

void OnlineSearch::reset() {
    nextGeneration();
    forgetPaging();
    results_->assign({});
    message_.clear();
    unreachable_ = false;
    alternative_id_.clear();
    searched_ = false;
    setBusy(false);
    emit messageChanged();
    emit detailChanged();
    emit unreachableChanged();
    emit alternativeIdChanged();
    emit alternativeNameChanged();
    emit searchedChanged();
}

void OnlineSearch::finish(std::vector<edi::online::Entry> entries) {
    const std::string kind = kind_.toStdString();
    entries.erase(std::remove_if(entries.begin(), entries.end(),
                                 [&kind](const edi::online::Entry& entry) { return !entry_loads_on(kind, entry); }),
                  entries.end());
    if (pending_ids_.empty()) total_ = static_cast<int>(entries.size());
    // This kind and source's last search, for the session: recall brings it back when the popup opens again.
    memory_.insert(catalogue(), Remembered{field_values_, entries, -1, pending_ids_, total_, chunk_base_, chunk_rest_});
    results_->assign(std::move(entries));
    searched_ = true;
    setBusy(false);
    emit searchedChanged();
    pagingChanged();
}

bool OnlineSearch::recall() {
    const auto it = memory_.constFind(catalogue());
    if (it == memory_.constEnd()) {
        reset();
        return false;
    }
    reset();
    field_values_ = it->fields;
    pending_ids_ = it->pending;
    total_ = it->total;
    chunk_base_ = it->base;
    chunk_rest_ = it->rest;
    results_->assign(it->entries);
    searched_ = true;
    emit searchedChanged();
    pagingChanged();
    return true;
}

void OnlineSearch::clear() {
    memory_.remove(catalogue());
    field_values_.clear();
    const int cleared = generation_ + 1;
    reset();
    if (!choices_known_ && cleared == generation_) prepare();  // not when a reader of the reset began something else
}

QStringList OnlineSearch::fieldKeys() const { return field_values_.keys(); }

void OnlineSearch::rememberSelection(int row) {
    const auto it = memory_.find(catalogue());
    if (it != memory_.end()) it->selected = row;
}

int OnlineSearch::rememberedSelection() const {
    const auto it = memory_.constFind(catalogue());
    return it == memory_.constEnd() ? -1 : it->selected;
}

void OnlineSearch::loadJournals() {
    if (journals_requested_ || !sources_) return;
    // The table lives in the EasyDiffraction collection (generated from JabRef's lists); with that source disabled
    // the references show the journals' full names.
    const QString collection = QStringLiteral("easydiffraction");
    bool enabled = false;
    for (const OnlineSourcesModel::Source& s : sources_->sourcesFor(QStringLiteral("structure"))) enabled = enabled || s.id == collection;
    const QStringList bases = enabled ? sources_->urlsOf(collection) : QStringList();
    if (bases.isEmpty()) return;
    journals_requested_ = true;
    // Read once for the session, so no search's Cancel stops it.
    fetch_from(this, network_, bases, QStringLiteral("journal-abbreviations.json"), edi::online::kMetadataBytes,
               [this](const QByteArray& bytes, const QString& error, bool) {
        if (!error.isEmpty()) {
            qCInfo(lcSearch, "journal abbreviations not read: %s", qPrintable(error));
            return;
        }
        const QJsonObject table = QJsonDocument::fromJson(bytes).object().value(QStringLiteral("abbreviations")).toObject();
        QHash<QString, QString> byName;
        for (auto it = table.constBegin(); it != table.constEnd(); ++it)
            if (it.value().isString() && !it.value().toString().isEmpty()) byName.insert(journal_key(it.key()), it.value().toString());
        qCInfo(lcSearch, "journal abbreviations: %lld", static_cast<long long>(byName.size()));
        results_->setJournalAbbreviations(std::move(byName));
    });
}

void OnlineSearch::failFolder(const FolderLeftOut& left) {
    const QString unsaved = unsaved_names_.isEmpty() ? QString() : QLatin1Char('\n') + unsaved_folder_files(unsaved_names_);
    fail(tr("The folder holds no data files edi can read"), false, false, unread_folder(left) + unsaved);
}

void OnlineSearch::fail(const QString& message, bool unreachable, bool named, const QString& detail) {
    // A plain sentence in the popup; what exactly failed stays in `detail`, a tool tip.
    const bool web = source_id_ == web_source();
#ifdef Q_OS_WASM
    // The browser hides why: no connection, or a site that lets no other page read its files (GitHub's release files).
    const QString unreached = tr("This site cannot be reached or does not let web apps read it. Use the desktop app.");
#else
    const QString unreached = tr("The address cannot be reached");
#endif
    // What a site answers for a web address, in words; its status code stays in the tool tip.
    const QString status = web && !unreachable ? refused_status(message) : QString();
    // A page that lists no files (a site's start page, a release page) is no folder to the user either.
    const bool unlisted = web && message.startsWith(QStringLiteral("the address serves neither"));
    const bool missing = unlisted || gone_status(status);
    if (unreachable) message_ = web ? unreached : tr("%1 cannot be reached").arg(sourceName());
    else if (missing) message_ = tr("No file or folder was found at this address");
    else if (!status.isEmpty()) message_ = tr("The site does not let this address be read");
    else message_ = web && !named && !message.isEmpty() ? message.left(1).toUpper() + message.mid(1) : message;
    detail_ = unreachable || unlisted || !status.isEmpty() ? message : detail;
    unreachable_ = unreachable;
    alternative_id_.clear();
    if (unreachable && sources_ && !web) {
        // Another enabled source for this kind, the first that is not the one that failed.
        for (const OnlineSourcesModel::Source& s : sources_->sourcesFor(kind_)) {
            if (s.id != source_id_) {
                alternative_id_ = s.id;
                break;
            }
        }
    }
    setBusy(false);
    emit messageChanged();
    emit detailChanged();
    emit unreachableChanged();
    emit alternativeIdChanged();
    emit alternativeNameChanged();
}

void OnlineSearch::setBusy(bool busy) {
    if (busy_ == busy) return;
    busy_ = busy;
    clearProgress();
    emit busyChanged();
}

void OnlineSearch::clearProgress() {
    progress_file_ = progress_files_ = 0;
    if (!progress_.isEmpty()) {
        progress_.clear();
        emit progressChanged();
    }
    if (progress_share_ >= 0) {
        progress_share_ = -1;
        emit progressShareChanged();
    }
}

void OnlineSearch::startFile(int generation, const QString& name, int index, int count) {
    if (generation != generation_ || !busy_) return;
    progress_file_ = index;
    progress_files_ = count;
    showProgress(generation, name, 0, -1);
}

void OnlineSearch::showProgress(int generation, const QString& name, qint64 received, qint64 total) {
    if (generation != generation_ || !busy_) return;
    const auto megabytes = [](qint64 bytes) { return QString::number(static_cast<double>(bytes) / 1e6, 'f', 1); };
    // A folder's file says which of how many it is.
    const QString file = progress_files_ > 1 ? tr("%1 (%2 of %3)").arg(name).arg(progress_file_).arg(progress_files_) : name;
    const QString text = total > 0 ? tr("Downloading %1: %2 of %3 MB").arg(file, megabytes(received), megabytes(total))
                                   : tr("Downloading %1: %2 MB").arg(file, megabytes(received));
    const double share = total > 0 ? std::clamp(static_cast<double>(received) / static_cast<double>(total), 0.0, 1.0) : -1.0;
    if (share != progress_share_) {
        progress_share_ = share;
        emit progressShareChanged();
    }
    if (text == progress_) return;
    progress_ = text;
    emit progressChanged();
}

QUrl OnlineSearch::fileUrl(const QString& base, const QString& path) const { return joined_url(base, path); }

void OnlineSearch::withIndex(const QStringList& bases, const std::function<void(const edi::online::Index*, const QString&, bool)>& done) {
    const QString key = bases.join(u'\n');
    if (const auto cached = indexes_.value(key)) {
        done(cached.get(), {}, false);
        return;
    }
    // NOLINTNEXTLINE(clang-analyzer-cplusplus.NewDeleteLeaks): the std::function owns the lambda; the analyzer does not follow libc++'s release of it
    fetchFrom(bases, QStringLiteral("index.json"), [this, key, done, asked = ++index_asked_](const QByteArray& bytes, const QString& error, bool unreachable) {
        if (!error.isEmpty()) {
            done(nullptr, error, unreachable);
            return;
        }
        try {
            auto index = std::make_shared<edi::online::Index>(edi::online::parse_index(bytes.toStdString()));
            if (int& read = index_read_[key]; asked > read) {
                read = asked;
                indexes_.insert(key, index);
            } else if (const auto newer = indexes_.value(key)) {
                index = newer;  // this reply was overtaken by that of a later request
            }
            done(index.get(), {}, false);
        } catch (const std::exception& problem) {
            done(nullptr, QString::fromUtf8(problem.what()), false);
        }
    });
}

void OnlineSearch::fetch(const QUrl& url, const Bytes& done, std::uint64_t limit) {
    fetch_url(this, network_, url, limit, done, {}, stop_);
}
void OnlineSearch::fetchFrom(const QStringList& bases, const QString& path, const Bytes& done, std::uint64_t limit,
                             const std::function<void(qint64, qint64)>& progress) {
    fetch_from(this, network_, bases, path, limit, done, progress, stop_);
}

// A file checked against the size and digest its index records. One that disagrees may come from a collection
// published after the index was read: the index is read again and the file once more before the download is refused.
void OnlineSearch::fetchToFile(const QStringList& bases, const QString& entry, const QString& path, long long bytes, const QString& digest,
                               const QString& name, const std::shared_ptr<QTemporaryDir>& folder, const Written& done) {
    if (!folder->isValid()) {
        done({}, tr("No temporary folder for the download"), false, {});
        return;
    }
#if !defined(__EMSCRIPTEN__)
    // A web address's file on the desktop is written to the download folder as it arrives, never more than its
    // recorded size (or the bound for an unknown size), and checked there: it never sits in memory whole.
    if (bases.size() == 1 && bases.front().isEmpty()) {
        const std::string into = download_path(*folder, name).toStdString();
        const QPointer<OnlineSearch> self(this);
        // Told a few times a second; a closed window or a newer request stops the download.
        const auto wanted = std::make_shared<std::atomic<bool>>(true);
        // Cancel ends the transfer at its next piece, and nothing is checked or kept after it.
        const int key = stop_->on_stop([wanted] { *wanted = false; });
        const DownloadGoing going = [self, wanted, name, generation = generation_,
                                     told = std::chrono::steady_clock::time_point{}](qint64 received, qint64 total) mutable {
            const auto now = std::chrono::steady_clock::now();
            if (now - told >= std::chrono::milliseconds(200)) {
                told = now;
                QMetaObject::invokeMethod(QCoreApplication::instance(), [self, wanted, name, generation, received, total] {
                    if (!self || self->ended(generation)) *wanted = false;
                    else self->showProgress(generation, name, received, total);
                }, Qt::QueuedConnection);
            }
            return wanted->load();
        };
        // NOLINTNEXTLINE(clang-analyzer-cplusplus.NewDeleteLeaks): the std::function owns the lambda; the analyzer does not follow libc++'s release of it
        run_in_background([self, path, bytes, digest, name, into, done, going, wanted, key, stop = stop_, generation = generation_] {
            const edi::online::FileReply reply = download_watched(path.toStdString(), into, edi::online::body_bound(bytes), going);
            QString problem;
            bool unreachable = false;
            if (!wanted->load()) {
                QFile::remove(QString::fromStdString(into));
                QMetaObject::invokeMethod(QCoreApplication::instance(), [stop, key] { stop->forget(key); }, Qt::QueuedConnection);
                return;
            }
            if (!reply.ok) {
                problem = QString::fromStdString(reply.error);
                unreachable = reply.outage;
            } else if (bytes >= 0 && reply.bytes != static_cast<std::uint64_t>(bytes)) {
                problem = tr("%1 has %2 bytes, not the %3 the index records").arg(name).arg(reply.bytes).arg(bytes);
            } else if (!digest.isEmpty() &&
                       QString::fromStdString(edi::online::file_sha256(into)).compare(digest, Qt::CaseInsensitive) != 0) {
                problem = tr("%1 does not match the digest the index records").arg(name);
            }
            if (!problem.isEmpty()) QFile::remove(QString::fromStdString(into));
            QMetaObject::invokeMethod(QCoreApplication::instance(), [self, problem, unreachable, into, done, stop, key, generation] {
                stop->forget(key);
                if (!self || stop->stopped() || self->ended(generation)) return;
                done(problem.isEmpty() ? QString::fromStdString(into) : QString(), problem, unreachable, {});
            }, Qt::QueuedConnection);
        });
        return;
    }
#endif
    // A collection's file (or any file in the browser): read within its recorded size, checked, then written.
    fetchChecked(bases, entry, path, bytes, digest, name, [this, generation = generation_, folder, name, done](const QByteArray& data, const QString& error, bool unreachable, const Relisted& now) {
        if (ended(generation)) return;
        QString problem = error;
        QString written;
        if (problem.isEmpty()) written = write_download(*folder, name, data, problem);
        done(written, problem, unreachable && error == problem, now);
    });
}

void OnlineSearch::fetchChecked(const QStringList& bases, const QString& entry, const QString& path, long long bytes, const QString& digest, const QString& name,
                                const std::function<void(const QByteArray&, const QString&, bool, const Relisted&)>& done) {
    // NOLINTNEXTLINE(clang-analyzer-cplusplus.NewDeleteLeaks): the std::function owns the lambda; the analyzer does not follow libc++'s release of it
    fetchFrom(bases, path, [this, generation = generation_, bases, entry, path, bytes, digest, name, done](const QByteArray& data, const QString& error, bool unreachable) {
        if (ended(generation)) return;
        if (!error.isEmpty()) {
            done({}, error, unreachable, {});
            return;
        }
        const QString problem = content_problem(data, bytes, digest, name);
        if (problem.isEmpty()) {
            done(data, {}, false, {});
            return;
        }
        // Read again below within the size the fresh index records.
        indexes_.remove(bases.join(u'\n'));
        withIndex(bases, [this, bases, id = entry.toStdString(), path, name, problem, done](const edi::online::Index* index, const QString&, bool) {
            const std::string wanted = path.toStdString();
            std::optional<edi::online::File> listed;
            if (index != nullptr)
                for (const edi::online::Entry& each : index->entries)
                    for (const edi::online::File& file : each.files)
                        if (!listed && file.path == wanted && (id.empty() || each.id == id)) listed = file;
            if (!listed) {
                done({}, problem, false, {});
                return;
            }
            const edi::online::File file = *listed;
            // NOLINTNEXTLINE(bugprone-exception-escape): only libc++'s container growth past max_size() raises length_error here
            fetchFrom(bases, path, [file, name, done](const QByteArray& refetched, const QString& failure, bool offline) {
                if (!failure.isEmpty()) {
                    done({}, failure, offline, {});
                    return;
                }
                const QString again = content_problem(refetched, file.bytes, QString::fromStdString(file.sha256), name);
                if (again.isEmpty()) done(refetched, {}, false, file);
                else done({}, again, false, {});
            }, edi::online::body_bound(file.bytes));
        });
    }, edi::online::body_bound(bytes),
              [this, generation = generation_, name](qint64 received, qint64 total) { showProgress(generation, name, received, total); });
}

}  // namespace edi_app
