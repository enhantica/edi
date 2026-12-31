// SPDX-License-Identifier: BSD-3-Clause
#include "parameter_table_model.hpp"

#include <cmath>

#include <QPointer>
#include <algorithm>
#include <tuple>

#include "category_list_model.hpp"
#include "parameter_item.hpp"
#include "parameter_registry.hpp"

namespace edi_app {

namespace {
const QStringList kRoles{"parameter", "path",  "blockKind", "blockName", "category", "rowLabel", "name",
                         "displayName", "value", "uncertainty", "hasUncertainty", "free", "minimum",
                         "maximum", "units", "refinable", "fittable", "fitReason", "fitGroup", "sharedFollower"};
// The full name the table's tooltip shows (cosio.cell.length_a), which the name filter finds too.
// Whether a row is a shared group's other copy, read from the item itself, as its Shared box is: the row's own copy
// of the flag can be older than the item's.
bool shared_copy(const QVariant& parameter) {
    const auto* item = qobject_cast<ParameterItem*>(parameter.value<QObject*>());
    return item != nullptr && item->isSharedFollower();
}
QString full_name(const QVariant& parameter) {
    const auto* item = qobject_cast<ParameterItem*>(parameter.value<QObject*>());
    return item != nullptr ? item->fullName() : QString();
}
// One predicate serves menu counts and filtering, so parent groups include all their children.
bool matches_group(const QString& group, const QString& kind, const QString& category, const QString& name) {
    if (group.isEmpty()) return true;
    if (group == QLatin1String("@structure")) return kind == QLatin1String("structure");
    if (group == QLatin1String("@experiment")) return kind == QLatin1String("experiment");
    if (group == QLatin1String("@atoms")) return category == QLatin1String("atom_site") || category == QLatin1String("atom_site_aniso");
    if (group == QLatin1String("@coordinates")) return category == QLatin1String("atom_site") && name.startsWith(QLatin1String("fract_"));
    if (group == QLatin1String("@occupancies")) return category == QLatin1String("atom_site") && name == QLatin1String("occupancy");
    if (group == QLatin1String("@displacement")) return category == QLatin1String("atom_site_aniso") || (category == QLatin1String("atom_site") && name.startsWith(QLatin1String("adp_")));
    if (group == QLatin1String("@peakBroadening")) return category == QLatin1String("instrument_profile") && name.startsWith(QLatin1String("broad_"));
    if (group == QLatin1String("@peakMixing")) return category == QLatin1String("peak_profile") && name.startsWith(QLatin1String("mixing_"));
    if (group == QLatin1String("@peakAsymmetry")) return category == QLatin1String("instrument_profile") &&
        (name.startsWith(QLatin1String("asym_")) || name.startsWith(QLatin1String("rise_")) || name.startsWith(QLatin1String("decay_")));
    return category == group;
}
}  // namespace

ParameterTableModel::ParameterTableModel(ParameterRegistry& registry, QObject* parent)
    : RowTableModel(kRoles, parent), registry_(registry) {
    sync();
}

void ParameterTableModel::setExperimentScope(const QString& experiment) {
    experiment_scope_ = experiment;
}

void ParameterTableModel::setIntensityCounts(int pawley, int le_bail) {
    if (pawley != pawley_) {
        pawley_ = pawley;
        emit pawleyCountChanged();
    }
    if (le_bail != le_bail_) {
        le_bail_ = le_bail;
        emit leBailCountChanged();
    }
}

void ParameterTableModel::setFitCounts(std::optional<std::pair<int, int>> counts) {
    if (counts == fit_counts_) return;
    fit_counts_ = counts;
    sync();
}

void ParameterTableModel::sync() {
    QList<Row> rows;
    int free_count = 0;
    int not_fittable_count = 0;
    bool any_uncertainty = false;
    QList<int> group_counts{0, 0, 0, 0};
    for (ParameterItem* item : registry_.items()) {
        if (!experiment_scope_.isEmpty() && item->blockKind() == QLatin1String("experiment") &&
            item->blockName() != experiment_scope_) {
            continue;  // a scan mode fits one experiment at a time: another experiment's parameter
        }
        // What a Le Bail or Pawley fit does not use (crysta's method-idle mark: a structure's atom sites, displacements
        // and moments, its link's scale) is not listed; its value and flag stay and come back with Rietveld (edi
        // ADR-0114; the owner, 2026-11-28).
        if (item->isMethodIdle()) continue;
        if (item->isHidden()) continue;
        if (item->blockKind() == QLatin1String("structure") && scope_hidden_structures_.contains(item->blockName()))
            continue;  // a structure the scoped experiment does not enable // a disabled linked structure's or link's
        free_count += item->isFree() ? 1 : 0;
        // An s.u. the column would show: one read or fitted, above zero (an unset or zero one shows nothing).
        any_uncertainty = any_uncertainty || (item->hasUncertainty() && std::isfinite(item->uncertainty()) && item->uncertainty() > 0.0);
        not_fittable_count += !item->isFree() && !item->isFittable() ? 1 : 0;
        rows.append({item,
                     {QVariant::fromValue<QObject*>(item), item->path(), item->blockKind(), item->blockName(),
                      item->category(), item->rowLabel(), item->name(), item->displayName(), item->value(),
                      item->uncertainty(), item->hasUncertainty(), item->isFree(), item->minimum(), item->maximum(),
                      item->displayUnits(), item->isRefinable(), item->isFittable(), item->fitReason(),
                      item->fitGroup(), item->isSharedFollower()}});
        if (!item->isFree() && item->fitGroup() > 0) {
            ++group_counts[item->fitGroup() - 1];
        }
    }
    const QPointer<ParameterTableModel> self(this);
    ++syncing_;
    setTableRows(rows);
    if (!self) return;
    if (--syncing_ == 0) emit synced();
    if (!self) return;
    // Free, fixed (could be freed) and not fittable partition the rows (edi ADR-0053).
    int fixed_count = count() - free_count - not_fittable_count;
    if (fit_counts_) std::tie(free_count, fixed_count) = *fit_counts_;
    if (free_count != free_count_) {
        free_count_ = free_count;
        emit freeCountChanged();
    }
    if (fixed_count != fixed_count_) {
        fixed_count_ = fixed_count;
        emit fixedCountChanged();
    }
    if (any_uncertainty != any_uncertainty_) {
        any_uncertainty_ = any_uncertainty;
        emit anyUncertaintyChanged();
    }
    if (not_fittable_count != not_fittable_count_) {
        not_fittable_count_ = not_fittable_count;
        emit notFittableCountChanged();
    }
    if (group_counts != group_counts_) {
        group_counts_ = group_counts;
        emit groupCountsChanged();
    }
}

int ParameterTableModel::numberOf(const ParameterItem* parameter) const {
    for (int row = 0; parameter != nullptr && row < count(); ++row) {
        if (keyAt(row) == parameter) {
            return row + 1;
        }
    }
    return 0;
}

bool ParameterTableModel::setRole(int row, const QString& role, const QVariant& value) {
    auto* item = const_cast<ParameterItem*>(static_cast<const ParameterItem*>(keyAt(row)));
    if (item == nullptr) {
        return false;
    }
    if (role == QLatin1String("value")) {
        item->setValue(value.toDouble());
    } else if (role == QLatin1String("free")) {
        item->setFree(value.toBool());
    } else {
        return false;
    }
    return item->lastError().isEmpty();
}

ParameterFilterModel::ParameterFilterModel(QObject* parent) : QSortFilterProxyModel(parent) {}

void ParameterFilterModel::setSourceModel(QAbstractItemModel* source) {
    for (const auto& connection : source_connections_) {
        disconnect(connection);
    }
    source_connections_.clear();
    QSortFilterProxyModel::setSourceModel(source);
    if (source != nullptr) {
        source_connections_.append(connect(source, &QAbstractItemModel::modelReset, this, [this] { followSource(false); }));
        source_connections_.append(connect(source, &QAbstractItemModel::rowsInserted, this, [this] { followSource(false); }));
        source_connections_.append(connect(source, &QAbstractItemModel::rowsRemoved, this, [this] { followSource(false); }));
        // A change of values only (a fit's step, an edit) leaves every picker and count as it is: only the roles the
        // filters read rebuild them, so a fit no longer scans every row at each change (ADR-0102 rule 2).
        source_connections_.append(connect(source, &QAbstractItemModel::dataChanged, this,
                                           [this](const QModelIndex&, const QModelIndex&, const QList<int>& roles) {
                                               if (affectsFilters(roles)) followSource(true);
                                           }));
        // A fit's end changes the free flag of many rows: the pickers were rebuilt and the whole table filtered again for
        // each of them (ADR-0102 rule 4).
        if (const auto* table = qobject_cast<ParameterTableModel*>(source))
            source_connections_.append(connect(table, &ParameterTableModel::synced, this, [this] {
                if (refresh_owed_) followSource(filter_owed_);
            }));
    }
    refresh_owed_ = filter_owed_ = false;
    refresh();
}

void ParameterFilterModel::followSource(bool filter_again) {
    if (const auto* table = qobject_cast<const ParameterTableModel*>(sourceModel()); table != nullptr && table->syncing()) {
        refresh_owed_ = true;
        filter_owed_ = filter_owed_ || filter_again;
        return;
    }
    refresh_owed_ = filter_owed_ = false;
    refresh();
    if (!filter_again) return;
    // The proxy re-filters a changed row only for its own filter role, so a role this filter reads (a parameter becoming
    // a shared copy) asks for it here.
    beginFilterChange();
    endFilterChange(Direction::Rows);
}

namespace {

// A datablock entry's key: its kind and name.
QString datablock_key(const QString& kind, const QString& name) { return kind + QLatin1Char(':') + name; }

bool matches_datablock(const QString& key, const QString& kind, const QString& name) {
    return key.isEmpty() || key == datablock_key(kind, name);
}

}  // namespace

bool ParameterFilterModel::affectsFilters(const QList<int>& roles) const {
    if (roles.isEmpty() || sourceModel() == nullptr) return true;  // unnamed roles: any may have changed
    static const QList<QByteArray> kRead{"free",      "fittable",  "fitGroup", "path",    "displayName",
                                         "blockKind", "blockName", "category", "name", "sharedFollower"};
    const auto names = sourceModel()->roleNames();
    return std::any_of(roles.cbegin(), roles.cend(), [&](int role) { return kRead.contains(names.value(role)); });
}

// Only the rows the show-filters leave, so every picker counts what the table can show. A count is of the rows the
// table lists: what the name and the free/fixed filters leave as well (`listed`). Which entries there are follows
// every row, so typing a name never takes away the category chosen.
struct FilterRow {
    QString kind, block, category, name;
    bool free = false;
    bool fittable = true;
    bool named = true;
    bool listed = true;
};

QList<FilterRow> ParameterFilterModel::shownRows() const {
    QList<FilterRow> rows;
    if (sourceModel() != nullptr) {
        const auto roles = sourceModel()->roleNames();
        const auto value = [&](int row, const char* role) {
            return sourceModel()->data(sourceModel()->index(row, 0), roles.key(role));
        };
        for (int row = 0; row < sourceModel()->rowCount(); ++row) {
            const bool free = value(row, "free").toBool();
            const bool fittable = value(row, "fittable").toBool();
            if (!shownByGroup(free, value(row, "fitGroup").toInt()) || shared_copy(value(row, "parameter"))) {
                continue;
            }
            const bool named = name_filter_.isEmpty() ||
                               full_name(value(row, "parameter")).contains(name_filter_, Qt::CaseInsensitive) ||
                               value(row, "path").toString().contains(name_filter_, Qt::CaseInsensitive) ||
                               value(row, "displayName").toString().contains(name_filter_, Qt::CaseInsensitive);
            const bool kept = variability_ == All || (variability_ == Free && free) ||
                              (variability_ == Fixed && !free && fittable) ||
                              (variability_ == NotFittable && !free && !fittable);
            rows.append({value(row, "blockKind").toString(), value(row, "blockName").toString(),
                         value(row, "category").toString(), value(row, "name").toString(), free, fittable, named,
                         named && kept});
        }
    }
    return rows;
}

namespace {

// The entries of one picker: their filter keys, and what the menu shows of each.
struct FilterEntries {
    QStringList keys;
    QList<CategoryGroup> groups;
};

// The datablocks: all, then every structure, then every experiment, in page order.
FilterEntries datablock_entries(const QList<FilterRow>& rows) {
    FilterEntries entries;
    entries.keys.append(QString());
    const auto listed = static_cast<int>(std::count_if(rows.begin(), rows.end(), [](const FilterRow& row) { return row.listed; }));
    entries.groups.append(CategoryGroup{{}, ParameterFilterModel::tr("All datablocks (%1)").arg(listed), {}, false, listed, {}, {}});
    for (const QString& kind : {QStringLiteral("structure"), QStringLiteral("experiment")}) {
        for (const FilterRow& row : rows) {
            const QString key = datablock_key(kind, row.block);
            if (row.kind != kind || entries.keys.contains(key)) continue;
            const auto count = std::count_if(rows.begin(), rows.end(), [&](const FilterRow& other) {
                return other.listed && other.kind == kind && other.block == row.block;
            });
            entries.keys.append(key);
            entries.groups.append(CategoryGroup{key, QStringLiteral("%1 (%2)").arg(row.block).arg(count),
                                                kind == QLatin1String("structure") ? QStringLiteral("ed:structure")
                                                                                   : QStringLiteral("ed:experiment"),
                                                false, static_cast<int>(count), kind, row.block});
        }
    }
    return entries;
}

// How many of the rows a category entry stands for, or only those of them the table lists.
int group_count(const QList<FilterRow>& rows, const QString& key, bool only_listed = false) {
    int count = 0;
    for (const FilterRow& row : rows) {
        count += (!only_listed || row.listed) && matches_group(key, row.kind, row.category, row.name) ? 1 : 0;
    }
    return count;
}

// Adds a category entry with its count, unless it stands for no row; all categories are always there.
void add_entry(FilterEntries& entries, const QList<FilterRow>& rows, const QString& key, const QString& title,
               const QString& icon, bool datablock = false) {
    if (group_count(rows, key) == 0 && !key.isEmpty()) return;
    const int count = group_count(rows, key, true);
    entries.keys.append(key);
    entries.groups.append(
        CategoryGroup{key, title + QStringLiteral(" (%1)").arg(count), icon, datablock, count, {}, {}});
}

// A subset must narrow its category; otherwise its second menu entry adds no choice.
void add_subset(FilterEntries& entries, const QList<FilterRow>& rows, const QString& parent, const QString& key,
                const QString& title, const QString& icon) {
    if (group_count(rows, key) < group_count(rows, parent)) add_entry(entries, rows, key, title, icon);
}

// The atom sites as one entry, with the coordinates, occupancies and displacements that narrow it.
void add_atom_entries(FilterEntries& entries, const QList<FilterRow>& rows) {
    add_entry(entries, rows, QStringLiteral("@atoms"),
              category_presentation(QStringLiteral("atom_site")).title,
              category_presentation(QStringLiteral("atom_site")).icon);
    add_subset(entries, rows, QStringLiteral("@atoms"), QStringLiteral("@coordinates"),
               ParameterFilterModel::tr("Atomic coordinates"), QStringLiteral("ed:site-position"));
    add_subset(entries, rows, QStringLiteral("@atoms"), QStringLiteral("@occupancies"),
               ParameterFilterModel::tr("Atomic occupancies"), QStringLiteral("ed:occupancy"));
    add_subset(entries, rows, QStringLiteral("@atoms"), QStringLiteral("@displacement"),
               category_presentation(QStringLiteral("atom_site_aniso")).title,
               category_presentation(QStringLiteral("atom_site_aniso")).icon);
}

// A category under its title, or under its own name in words when it has none.
void add_category(FilterEntries& entries, const QList<FilterRow>& rows, const QString& category) {
    const auto presentation = category_presentation(category);
    QString title = presentation.title;
    if (title.isEmpty()) { title = category; title.replace(QLatin1Char('_'), QLatin1Char(' ')); }
    add_entry(entries, rows, category, title, presentation.icon);
}

// One block kind as a whole, then its categories in the order of the rows; a structure's mode categories come last.
void add_kind_entries(FilterEntries& entries, const QList<FilterRow>& rows, const QString& kind) {
    add_entry(entries, rows, QLatin1Char('@') + kind,
              kind == QLatin1String("structure") ? ParameterFilterModel::tr("Structure")
                                                 : ParameterFilterModel::tr("Experiment"),
              kind == QLatin1String("structure") ? QStringLiteral("ed:structure") : QStringLiteral("ed:experiment"),
              true);
    QStringList seen;
    for (const FilterRow& row : rows) {
        if (row.kind != kind || seen.contains(row.category)) continue;
        seen.append(row.category);
        if (std::ranges::any_of(kModeCategoryOrder,
                                [&](std::string_view id) { return row.category == QLatin1StringView(id.data(), static_cast<qsizetype>(id.size())); })) {
            continue;
        }
        if (row.category == QLatin1String("atom_site") || row.category == QLatin1String("atom_site_aniso")) {
            if (seen.contains(QStringLiteral("@atoms"))) continue;
            seen.append(QStringLiteral("@atoms"));
            add_atom_entries(entries, rows);
            continue;
        }
        add_category(entries, rows, row.category);
        if (row.category == QLatin1String("instrument_profile")) {
            add_subset(entries, rows, row.category, QStringLiteral("@peakBroadening"),
                       ParameterFilterModel::tr("Peak broadening"), QStringLiteral("ed:peak-width"));
            add_subset(entries, rows, row.category, QStringLiteral("@peakAsymmetry"),
                       ParameterFilterModel::tr("Peak asymmetry"), QStringLiteral("ed:asymmetric-peak"));
        } else if (row.category == QLatin1String("peak_profile")) {
            add_subset(entries, rows, row.category, QStringLiteral("@peakMixing"),
                       ParameterFilterModel::tr("Peak mixing"), QStringLiteral("ed:mixed-peak"));
        }
    }
    if (kind == QLatin1String("structure")) {
        for (const std::string_view id : kModeCategoryOrder) {
            const QString key = QString::fromLatin1(id.data(), static_cast<qsizetype>(id.size()));
            const auto presentation = category_presentation(key);
            add_entry(entries, rows, key, presentation.title, presentation.icon);
        }
    }
}

// The categories of the selected datablocks' rows: all, then each block kind with its own.
FilterEntries category_entries(const QList<FilterRow>& rows) {
    FilterEntries entries;
    add_entry(entries, rows, {}, ParameterFilterModel::tr("All categories"), {});
    for (const QString& kind : {QStringLiteral("structure"), QStringLiteral("experiment")}) {
        add_kind_entries(entries, rows, kind);
    }
    // Any additional block kind remains selectable when the parameter walk grows.
    for (const FilterRow& row : rows) {
        if (row.kind == QLatin1String("structure") || row.kind == QLatin1String("experiment") || entries.keys.contains(row.category)) continue;
        add_category(entries, rows, row.category);
    }
    return entries;
}

// The parameters the datablock, the category and the name leave: all, free, fixed (could be freed), not fittable.
QList<int> variability_counts(const QList<FilterRow>& rows, const QString& category) {
    QList<int> counts{0, 0, 0, 0};
    for (const FilterRow& row : rows) {
        if (!row.named || !matches_group(category, row.kind, row.category, row.name)) continue;
        ++counts[0];
        ++counts[row.free ? 1 : row.fittable ? 2 : 3];
    }
    return counts;
}

}  // namespace

void ParameterFilterModel::refresh() {
    const QList<FilterRow> rows = shownRows();

    auto [datablocks, datablock_groups] = datablock_entries(rows);
    if (!datablocks.contains(datablock_filter_)) {
        beginFilterChange();
        datablock_filter_.clear();
        endFilterChange(Direction::Rows);
        emit datablockFilterChanged();
    }
    QList<FilterRow> scoped;
    for (const FilterRow& row : rows) {
        if (matches_datablock(datablock_filter_, row.kind, row.block)) scoped.append(row);
    }

    auto [categories, groups] = category_entries(scoped);
    if (!categories.contains(category_filter_)) {
        beginFilterChange();
        category_filter_.clear();
        endFilterChange(Direction::Rows);
        emit categoryFilterChanged();
    }

    QList<int> counts = variability_counts(scoped, category_filter_);

    const bool datablocks_changed = datablocks != datablocks_;
    const bool datablock_groups_changed = datablock_groups != datablock_groups_;
    const bool keys_changed = categories != categories_;
    const bool groups_changed = groups != category_groups_;
    const bool counts_changed = counts != variability_counts_;
    datablocks_ = std::move(datablocks);
    datablock_groups_ = std::move(datablock_groups);
    categories_ = std::move(categories);
    category_groups_ = std::move(groups);
    variability_counts_ = std::move(counts);
    if (datablocks_changed) emit datablocksChanged();
    if (datablock_groups_changed) emit datablockGroupsChanged();
    if (keys_changed) emit categoriesChanged();
    if (groups_changed) emit categoryGroupsChanged();
    if (counts_changed) emit variabilityCountsChanged();
}

void ParameterFilterModel::setDatablockFilter(const QString& datablock) {
    if (datablock != datablock_filter_) {
        beginFilterChange();
        datablock_filter_ = datablock;
        endFilterChange(Direction::Rows);
        emit datablockFilterChanged();
        refresh();
    }
}

QString ParameterFilterModel::categoryFor(const ParameterItem* parameter) const {
    if (!parameter || parameter->category()==QLatin1String("cell")) return {};
    const CategoryGroup* best=nullptr;
    for (const auto& group:category_groups_)
        if(!group.key.isEmpty() && matches_group(group.key,parameter->blockKind(),parameter->category(),parameter->name()) &&
            (!best || group.count<=best->count))best=&group;
    return best?best->key:QString{};
}
void ParameterFilterModel::setCategoryFilter(const QString& category) {
    if (category != category_filter_) {
        beginFilterChange();
        category_filter_ = category;
        endFilterChange(Direction::Rows);
        emit categoryFilterChanged();
        refresh();
    }
}

void ParameterFilterModel::clearFilters() {
    setNameFilter({});
    setVariability(All);
    setCategoryFilter({});
    setDatablockFilter({});
}

QString ParameterFilterModel::text(int row, const QString& role) const {
    if (sourceModel() == nullptr || row < 0 || row >= rowCount()) {
        return {};
    }
    return data(index(row, 0), sourceModel()->roleNames().key(role.toUtf8())).toString();
}

void ParameterFilterModel::setNameFilter(const QString& filter) {
    if (filter != name_filter_) {
        beginFilterChange();
        name_filter_ = filter;
        endFilterChange(Direction::Rows);
        emit nameFilterChanged();
        refresh();
    }
}

ParameterItem* ParameterFilterModel::parameterAt(int row) const {
    if (sourceModel() == nullptr || row < 0 || row >= rowCount()) {
        return nullptr;
    }
    const int role = sourceModel()->roleNames().key("parameter");
    return qobject_cast<ParameterItem*>(data(index(row, 0), role).value<QObject*>());
}

int ParameterFilterModel::rowOf(ParameterItem* parameter) const {
    if (parameter == nullptr) {
        return -1;
    }
    for (int row = 0; row < rowCount(); ++row) {
        if (parameterAt(row) == parameter) {
            return row;
        }
    }
    return -1;
}

bool ParameterFilterModel::shows(ParameterItem* parameter) const {
    return rowOf(parameter) >= 0;
}

bool ParameterFilterModel::inDatablock(const ParameterItem* parameter) const {
    return parameter != nullptr && matches_datablock(datablock_filter_, parameter->blockKind(), parameter->blockName());
}

bool ParameterFilterModel::shownByGroup(bool free, int group) const {
    // What a fit can vary is always shown, and so is a value marked free (the owner, 2026-10-26).
    return free || group <= 0 || group > static_cast<int>(shown_groups_.size()) || shown_groups_[group - 1];
}

void ParameterFilterModel::setShownGroup(int group, bool shown) {
    if (group <= 0 || group > static_cast<int>(shown_groups_.size()) || shown_groups_[group - 1] == shown) {
        return;
    }
    beginFilterChange();
    shown_groups_[group - 1] = shown;
    endFilterChange(Direction::Rows);
    emit shownGroupsChanged();
    refresh();
}

void ParameterFilterModel::setVariability(Variability variability) {
    if (variability != variability_) {
        beginFilterChange();
        variability_ = variability;
        endFilterChange(Direction::Rows);
        emit variabilityChanged();
        refresh();
    }
}

QList<ParameterItem*> ParameterFilterModel::shownUnder(const QString& category) const {
    QList<ParameterItem*> shown;
    if (sourceModel() == nullptr) return shown;
    const int role = sourceModel()->roleNames().key("parameter");
    for (int row = 0; row < sourceModel()->rowCount(); ++row) {
        if (!acceptsRow(row, {}, category)) continue;
        if (auto* item = qobject_cast<ParameterItem*>(sourceModel()->data(sourceModel()->index(row, 0), role).value<QObject*>())) {
            shown.append(item);
        }
    }
    return shown;
}

bool ParameterFilterModel::filterAcceptsRow(int source_row, const QModelIndex& source_parent) const {
    return acceptsRow(source_row, source_parent, category_filter_);
}

bool ParameterFilterModel::acceptsRow(int source_row, const QModelIndex& source_parent, const QString& category) const {
    const QModelIndex index = sourceModel()->index(source_row, 0, source_parent);
    const QHash<int, QByteArray> roles = sourceModel()->roleNames();
    const auto value = [&](const char* name) { return sourceModel()->data(index, roles.key(name)); };
    if (!matches_datablock(datablock_filter_, value("blockKind").toString(), value("blockName").toString()) ||
        !matches_group(category, value("blockKind").toString(), value("category").toString(), value("name").toString())) {
        return false;
    }
    const bool free = value("free").toBool();
    const bool fittable = value("fittable").toBool();
    // A shared group shows as its leader's one row, as a user constraint hides its dependents.
    if (!shownByGroup(free, value("fitGroup").toInt()) || shared_copy(value("parameter"))) {
        return false;
    }
    if ((variability_ == Free && !free) || (variability_ == Fixed && (free || !fittable)) ||
        (variability_ == NotFittable && (free || fittable))) {
        return false;
    }
    return name_filter_.isEmpty() || full_name(value("parameter")).contains(name_filter_, Qt::CaseInsensitive) ||
           value("path").toString().contains(name_filter_, Qt::CaseInsensitive) ||
           value("displayName").toString().contains(name_filter_, Qt::CaseInsensitive);
}

}  // namespace edi_app
