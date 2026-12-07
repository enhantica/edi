// SPDX-License-Identifier: BSD-3-Clause
#include "category_list_model.hpp"

#include <QHash>
#include <QMetaMethod>
#include <QScopedValueRollback>
#include <algorithm>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>

#include "edi/display.hpp"

namespace edi_app {

CategoryPresentation category_presentation(const QString& id) {
    using T = CategoryListModel::Tier;
    // Titles and icons are crysta's dictionary's, through the core's bridge, which the report reads too; the app keeps
    // only where a category sits: the Basic or the Extras group, and whether it also shows in Extras.
    struct Place {
        T tier{};
        bool extras_part = false;
        bool needs_data = false;
        bool extras_needs_data = false;
    };
    static const QHash<QString, Place> places{
        {QStringLiteral("metadata"), {T::Basic}},         {QStringLiteral("space_group"), {T::Basic}},
        {QStringLiteral("cell"), {T::Basic}},             {QStringLiteral("atom_site"), {T::Basic}},
        {QStringLiteral("atom_site_aniso"), {T::Basic}},  {QStringLiteral("experiment_type"), {T::Basic}},
        // The magnetic structure's Main groups (edi ADR-0078); its operators, parent group and form factors are Extra.
        {QStringLiteral("space_group_magn"), {T::Basic}},
        {QStringLiteral("parent_propagation_vector"), {T::Basic}},
        // The magnetic symmetry modes on Main, grouped by irrep with editable amplitudes (edi ADR-0078; the owner,
        // 2026-11-30).
        {QStringLiteral("iso_magneticmode"), {T::Basic}},
        // A Mode-based structure's mode types and each type's modes (edi ADR-0078).
        {QStringLiteral("iso_mode_type"), {T::Basic}},
        {QStringLiteral("iso_displacivemode"), {T::Basic}},
        {QStringLiteral("iso_occupancymode"), {T::Basic}},
        {QStringLiteral("iso_strainmode"), {T::Basic}},
        {QStringLiteral("iso_rotationalmode"), {T::Basic}},
        {QStringLiteral("atom_site_moment"), {T::Basic}},
        {QStringLiteral("data_range"), {T::Basic}},       {QStringLiteral("instrument"), {T::Basic}},
        // Peak profile: the profile and its cutoff, the instrument's part and each phase's microstructure in one group
        // (owner, 2026-12-06).
        {QStringLiteral("peak"), {T::Basic}},
        {QStringLiteral("background"), {T::Basic}},
        // The estimate's settings, of use only with measured data (the owner, 2026-10-27).
        {QStringLiteral("background_estimate"), {T::Extras, false, true}},
        // Its Extra part: whether the experiment set shares this experiment's phase ratios (edi ADR-0087).
        {QStringLiteral("linked_structure"), {T::Basic, true}},
        {QStringLiteral("excluded_region"), {T::Basic, false, true}},
        {QStringLiteral("extinction"), {T::Basic}},
        // What only a fit uses: hidden without measured data (the owner, 2026-10-27).
        {QStringLiteral("minimizer"), {T::Extras, false, true}},
        {QStringLiteral("fitting_mode"), {T::Extras, false, true}},
        {QStringLiteral("refine_ls"), {T::Extras, false, true}},
        {QStringLiteral("joint_fit"), {T::Extras, false, true}},
        {QStringLiteral("sequential_fit"), {T::Extras, false, true}},
        {QStringLiteral("sequential_fit_extract"), {T::Extras, false, true}},
        {QStringLiteral("fit_parameter"), {T::Extras, false, true}},
    };
    // What the program writes and the user only reads goes on Info (edi ADR-0118): the categories the dictionary marks
    // output, the ones the Text tab shows under Everything but not under Editable, and the magnetic group's derived
    // symbols. A single crystal's reflections keep their include and exclude control on Extra (ExperimentPage).
    const bool info = edi::category_is_output(id.toStdString()) || id == QStringLiteral("space_group_magn_symbols");
    const Place place = info ? Place{T::Info} : places.value(id, {T::Extras});
    const std::string key = id.toStdString();
    const QString icon = QString::fromStdString(edi::category_icon(key));
    // Extra's peak group holds only the cutoff, so it is not read as a second profile group.
    const QString extras_title = id == QStringLiteral("peak")               ? QObject::tr("Peak cutoff")
                                 : id == QStringLiteral("linked_structure") ? QObject::tr("Phase ratios")
                                                                            : QString();
    // The magnetic space group's derived symbols, one CIF category with the BNS group but a group of their own on
    // Extra (edi ADR-0078).
    const bool symbols = id == QStringLiteral("space_group_magn_symbols");
    // The one Peak profile group holds the instrument and the microstructure (owner, 2026-12-06), so its title drops
    // the dictionary's "· Instrument". Atom-based or Mode-based by each mode type: the app's own group, no CIF category.
    const bool mode_types = id == QStringLiteral("iso_mode_type");
    const QString title = symbols                       ? QObject::tr("Magnetic group symbols")
                          : mode_types                  ? QObject::tr("Mode types")
                          : id == QStringLiteral("peak") ? QObject::tr("Peak profile")
                                                         : QString::fromStdString(edi::category_label(key));
    return {place.tier,
            title,
            symbols ? QStringLiteral("ed:magnetic-group-symbols") : mode_types ? QStringLiteral("wave-square") : icon.isEmpty() ? QStringLiteral("question") : icon,
            place.extras_part,
            QString::fromStdString(edi::category_tooltip(key)),
            place.needs_data,
            place.extras_needs_data,
            extras_title};
}

namespace {
// Where a category stands on its tab: crystal groups first, in the dictionary's order (its order number, the files'
// order), then the magnetic ones in the app's order, so no magnetic group sits between crystal ones (the owner,
// 2026-11-30): on Main the magnetic group, propagation vectors, symmetry modes and moments; on Extra the form
// factors, the parent group and the setting transforms; on Info the operators, centring vectors, moments in the
// cell and the group symbols. Categories the dictionary does not order keep the core's order, after the ordered
// crystal ones.
std::tuple<int, int, std::size_t> sidebar_order(std::string_view id) {
    static constexpr std::string_view kMagnetic[] = {"space_group_magn",
                                                     "parent_propagation_vector",
                                                     "iso_magneticmode",
                                                     "atom_site_moment",
                                                     "magnetic_form_factor",
                                                     "parent_space_group",
                                                     "space_group_magn_transforms",
                                                     "space_group_symop_magn_operation",
                                                     "space_group_symop_magn_centering",
                                                     "expanded_atom_site_moment",
                                                     "space_group_magn_symbols"};
    const auto* found = std::find(std::begin(kMagnetic), std::end(kMagnetic), id);
    if (found != std::end(kMagnetic)) return {1, static_cast<int>(found - std::begin(kMagnetic)), 0};
    const auto [order, declared] = edi::category_order(id);
    return {0, order, declared};
}

// The sidebar's order (sidebar_order), so the app keeps no order of its own beyond the magnetic groups'. A category
// shown elsewhere has no sidebar group: the experiment type is edited in the Experiments explorer, and a
// structure's saved view (`_structure_view`) in Extra's Appearance group, and the microstructure loops in the
// Peak profile group.
std::vector<const edi::Category*> presentation_order(const std::vector<edi::Category>& categories) {
    // A Magnetic structure's parent space group has its own group on Extra (edi ADR-0078).
    static const char* const kShownElsewhere[] = {"experiment_type", "structure_view", "microstructure", "microstructure_shape",
                                                  "microstructure_size_coefficient",
                                                  "microstructure_strain_coefficient"};
    std::vector<const edi::Category*> ordered;
    for (const edi::Category& category : categories) {
        if (std::find(std::begin(kShownElsewhere), std::end(kShownElsewhere), category.id) == std::end(kShownElsewhere)) {
            ordered.push_back(&category);
        }
    }
    std::stable_sort(ordered.begin(), ordered.end(), [](const edi::Category* a, const edi::Category* b) {
        return sidebar_order(a->id) < sidebar_order(b->id);
    });
    return ordered;
}
}  // namespace

CategoryListModel::CategoryListModel(QObject* parent) : QAbstractListModel(parent) {}

void CategoryListMirror::setSource(CategoryListModel* source) {
    if (source_ == source) {
        return;
    }
    for (const auto& connection : {reset_, inserted_, removed_, changed_}) {
        disconnect(connection);
    }
    source_ = source;
    if (source_ != nullptr) {
        reset_ = connect(source_, &QAbstractItemModel::modelReset, this, &CategoryListMirror::follow);
        inserted_ = connect(source_, &QAbstractItemModel::rowsInserted, this, &CategoryListMirror::follow);
        removed_ = connect(source_, &QAbstractItemModel::rowsRemoved, this, &CategoryListMirror::follow);
        changed_ = connect(source_, &QAbstractItemModel::dataChanged, this, &CategoryListMirror::follow);
    }
    follow();
    emit sourceChanged();
}

void CategoryListMirror::follow() {
    if (source_ != nullptr) {
        mirror(*source_);
    } else {
        setCategories({});
    }
}

bool CategoryListModel::observed() const {
    const auto connected = [this](auto signal) { return isSignalConnected(QMetaMethod::fromSignal(signal)); };
    return connected(&QAbstractItemModel::rowsInserted) || connected(&QAbstractItemModel::rowsRemoved) ||
           connected(&QAbstractItemModel::rowsMoved) || connected(&QAbstractItemModel::dataChanged) ||
           connected(&QAbstractItemModel::modelReset) || connected(&CategoryListModel::countChanged);
}

void CategoryListModel::settle() const {
    if (!owed_) return;
    auto* self = const_cast<CategoryListModel*>(this);
    const QScopedValueRollback quiet(self->quiet_, true);
    self->setCategories(std::vector<edi::Category>(categories_), std::function<std::string()>(text_),
                        std::function<std::vector<edi::Category>()>(calculated_));
}

void CategoryListModel::refresh() {
    setCategories(std::vector<edi::Category>(categories_), std::function<std::string()>(text_),
                  std::function<std::vector<edi::Category>()>(calculated_));
}

void CategoryListModel::setCategories(const std::vector<edi::Category>& categories,
                                      const std::function<std::string()>& text,
                                      const std::function<std::vector<edi::Category>()>& calculated) {
    categories_ = categories;
    text_ = text;
    calculated_ = calculated;
    if (!quiet_ && !observed()) {
        owed_ = true;
        return;
    }
    owed_ = false;
    // The Atomic displacement and Magnetic moments groups list every atom site, so their headers count the sites.
    int sites = 0;
    for (const edi::Category& category : categories) {
        if (category.id == "atom_site") {
            sites = static_cast<int>(category.rows);
        }
    }
    std::vector<Row> target;
    for (const edi::Category* shown : presentation_order(categories)) {
        const edi::Category& category = *shown;
        const bool per_site = category.id == "atom_site_aniso" || category.id == "atom_site_moment";
        target.push_back({QString::fromStdString(category.id), per_site ? sites : static_cast<int>(category.rows),
                          category.is_loop, category.admitted});
        // An experiment's background carries its estimate settings (`_background_estimate`), a category of its own
        // with its own group; the core lists them with the background.
        if (category.id == "background") {
            target.push_back({QStringLiteral("background_estimate"), 0, false, true});
        }
    }
    std::vector<Row> generated;
    // Only what a user sets or reads gets a group (the owner, 2026-10-27): not the file header, the Cartesian
    // transform, the calculator (there is one), the curves' presentation order, the block list or the correlations,
    // which the Correlations tab shows. The bond settings and the bonds they give have a designed group of their own
    // (the structure lists `geom`), and the type is shown elsewhere.
    // Nor what another group shows: a structure's saved view (Appearance). The magnetic form factors have their own
    // group, which the core lists for a magnetic structure. The parent group gets a group in Extra with both its
    // transforms, the one to the magnetic cell included; Main shows it only when it differs from the space group.
    // A structure's calculation method is chosen in the Structures table (edi ADR-0114).
    static const char* const kNotGenerated[] = {"geom",     "experiment_type",           "edi",
                                                "calculator", "atom_sites_cartn_transform", "pd_calc_overall",
                                                "pd_block", "fit_parameter_correlation", "structure_view",
                                                "magnetic_form_factor", "geom_bond", "structure"};
    const auto generates = [this](const std::string& id) {
        return std::find(std::begin(kNotGenerated), std::end(kNotGenerated), id) == std::end(kNotGenerated) &&
               std::find(hidden_.begin(), hidden_.end(), id) == hidden_.end() && !edi::category_label(id).empty();
    };
    if (text) {
        const std::string saved = text();
        for (const std::string& id : edi::text_category_ids(saved)) {
            if (!generates(id)) {
                continue;
            }
            const edi::TextCategory category = edi::text_category(saved, id);
            generated.push_back({QString::fromStdString(id),
                                 category.loop ? static_cast<int>(category.rows.size()) : 0, category.loop, true});
        }
    }
    if (calculated) {
        for (const edi::Category& category : calculated()) {
            const QString id = QString::fromStdString(category.id);
            const bool listed = std::any_of(generated.begin(), generated.end(), [&id](const Row& row) { return row.id == id; });
            if (!listed && generates(category.id)) {
                generated.push_back({id, static_cast<int>(category.rows), category.is_loop, true});
            }
        }
    }
    for (const Row& row : generated) {
        const bool listed = std::any_of(target.begin(), target.end(), [&row](const Row& held) { return held.id == row.id; });
        // A file's `data` loop is the core's measured data or calculation range.
        const bool data = row.id == QLatin1String("data") &&
                          std::any_of(target.begin(), target.end(), [](const Row& held) {
                              return held.id == QLatin1String("data_range");
                          });
        if (!listed && !data) {
            target.push_back(row);
        }
    }
    std::stable_sort(target.begin(), target.end(), [](const Row& a, const Row& b) {
        return sidebar_order(a.id.toStdString()) < sidebar_order(b.id.toStdString());
    });
    applyRows(target);
}

void CategoryListModel::applyRows(const std::vector<Row>& target) {
    if (quiet_) {
        rows_ = target;
        return;
    }
    const std::size_t before = rows_.size();
    const auto find = [](const std::vector<Row>& rows, const QString& id, std::size_t from) {
        for (std::size_t i = from; i < rows.size(); ++i) {
            if (rows[i].id == id) {
                return static_cast<int>(i);
            }
        }
        return -1;
    };
    for (int i = static_cast<int>(rows_.size()) - 1; i >= 0; --i) {
        if (find(target, rows_[static_cast<std::size_t>(i)].id, 0) < 0) {
            beginRemoveRows(QModelIndex(), i, i);
            rows_.erase(rows_.begin() + i);
            endRemoveRows();
        }
    }
    for (std::size_t i = 0; i < target.size(); ++i) {
        if (i < rows_.size() && rows_[i].id == target[i].id) {
            if (rows_[i].items != target[i].items) {
                rows_[i].items = target[i].items;
                const QModelIndex at = index(static_cast<int>(i));
                emit dataChanged(at, at, {ItemCountRole});
            }
            continue;
        }
        const int found = find(rows_, target[i].id, i);
        const int row = static_cast<int>(i);
        if (found < 0) {
            beginInsertRows(QModelIndex(), row, row);
            rows_.insert(rows_.begin() + row, target[i]);
            endInsertRows();
        } else {
            beginMoveRows(QModelIndex(), found, found, QModelIndex(), row);
            const Row moved = rows_[static_cast<std::size_t>(found)];
            rows_.erase(rows_.begin() + found);
            rows_.insert(rows_.begin() + row, moved);
            endMoveRows();
            if (rows_[i].items != target[i].items) {
                rows_[i].items = target[i].items;
                emit dataChanged(index(row), index(row), {ItemCountRole});
            }
        }
    }
    if (rows_.size() != before) {
        emit countChanged();
    }
}

bool CategoryListModel::contains(const QString& categoryId) const {
    settle();
    for (const Row& row : rows_) {
        if (row.id == categoryId) {
            return true;
        }
    }
    return false;
}

int CategoryListModel::itemCount(const QString& categoryId) const {
    settle();
    for (const Row& row : rows_) {
        if (row.id == categoryId) {
            return row.items;
        }
    }
    return 0;
}

int CategoryListModel::rowCount(const QModelIndex& parent) const {
    settle();
    return parent.isValid() ? 0 : static_cast<int>(rows_.size());
}

QVariant CategoryListModel::data(const QModelIndex& index, int role) const {
    settle();
    if (!index.isValid() || index.row() >= static_cast<int>(rows_.size())) {
        return {};
    }
    const Row& row = rows_[static_cast<std::size_t>(index.row())];
    const CategoryPresentation presentation = category_presentation(row.id);
    switch (role) {
        case CategoryIdRole: return row.id;
        case TierRole:
            return presentation.tier == Basic    ? QStringLiteral("Basic")
                   : presentation.tier == Extras ? QStringLiteral("Extras")
                                                 : QStringLiteral("Info");
        case TitleRole:
        case Qt::DisplayRole: return presentation.title;
        case IconRole: return presentation.icon;
        case ItemCountRole: return row.items;
        case IsLoopRole: return row.is_loop;
        case AdmittedRole: return row.admitted;
        case ExtrasPartRole: return presentation.extras_part;
        case ToolTipRole: return presentation.tool_tip;
        case NeedsDataRole: return presentation.needs_data;
        case ExtrasNeedsDataRole: return presentation.extras_needs_data;
        case ExtrasTitleRole: return presentation.extras_title;
        default: return {};
    }
}

QHash<int, QByteArray> CategoryListModel::roleNames() const {
    return {{CategoryIdRole, "categoryId"}, {TierRole, "tier"},           {TitleRole, "title"},
            {IconRole, "icon"},             {ItemCountRole, "itemCount"}, {IsLoopRole, "isLoop"},
            {AdmittedRole, "admitted"}, {ExtrasPartRole, "extrasPart"}, {ToolTipRole, "toolTip"},
            {NeedsDataRole, "needsData"},   {ExtrasNeedsDataRole, "extrasNeedsData"}, {ExtrasTitleRole, "extrasTitle"}};
}

std::vector<const edi::Category*> category_presentation_order(const std::vector<edi::Category>& categories) {
    return presentation_order(categories);
}

}  // namespace edi_app
