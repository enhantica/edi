// SPDX-License-Identifier: BSD-3-Clause
#include "category_list_model.hpp"

#include <QHash>
#include <QMetaMethod>
#include <QScopedValueRollback>
#include <QSet>
#include <algorithm>
#include <limits>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>

#include "edi/display.hpp"

namespace edi_app {

bool category_read_only(const QString& id) {
    static const QSet<QString> bookkeeping{QStringLiteral("iso_magneticmodenorm"), QStringLiteral("iso_deltamoment"),
                                           QStringLiteral("iso_moment"), QStringLiteral("iso_magneticmodematrix")};
    return edi::category_is_output(id.toStdString()) || bookkeeping.contains(id);
}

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
        {QStringLiteral("iso_displacivemode"), {T::Basic}},
        {QStringLiteral("iso_occupancymode"), {T::Basic}},
        {QStringLiteral("iso_strainmode"), {T::Basic}},
        {QStringLiteral("iso_rotationalmode"), {T::Basic}},
        {QStringLiteral("atom_site_moment"), {T::Basic}},
        {QStringLiteral("data_range"), {T::Basic}},       {QStringLiteral("instrument"), {T::Basic}},
        // Peak profile: the profile, the instrument's part and each phase's microstructure in one group (owner,
        // 2026-12-06). Its Extra part: the cutoff (owner, 2026-12-10).
        {QStringLiteral("peak_profile"), {T::Basic, true}},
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
        // ISODISTORT's bookkeeping in a mode CIF, which the user only reads (category_read_only).
        {QStringLiteral("iso_deltamoment"), {T::Info}}, {QStringLiteral("iso_magneticmodematrix"), {T::Info}},
        {QStringLiteral("iso_magneticmodenorm"), {T::Info}}, {QStringLiteral("iso_moment"), {T::Info}},
        // What the program writes (the dictionary marks it output, so category_read_only puts it on Info anyway).
        {QStringLiteral("atom_sites_cartn_transform"), {T::Info}}, {QStringLiteral("data"), {T::Info}},
        {QStringLiteral("data_source"), {T::Info}}, {QStringLiteral("edi"), {T::Info}},
        {QStringLiteral("expanded_atom_site"), {T::Info}}, {QStringLiteral("expanded_atom_site_moment"), {T::Info}},
        {QStringLiteral("fit_parameter_correlation"), {T::Info}}, {QStringLiteral("fit_result"), {T::Info}},
        {QStringLiteral("fit_result_bank"), {T::Info}}, {QStringLiteral("fit_result_phase"), {T::Info}},
        {QStringLiteral("fit_result_parameter"), {T::Info}}, {QStringLiteral("fit_start_state"), {T::Info}},
        {QStringLiteral("geom_bond"), {T::Info}}, {QStringLiteral("pd_calc"), {T::Info}},
        {QStringLiteral("pd_calc_overall"), {T::Info}}, {QStringLiteral("refln"), {T::Info}},
        {QStringLiteral("report_file"), {T::Info}}, {QStringLiteral("space_group_symop"), {T::Info}},
        {QStringLiteral("space_group_symop_magn_centering"), {T::Info}},
        {QStringLiteral("space_group_symop_magn_operation"), {T::Info}},
        // Every other category of the model, on Extra: settings, the program's records and blocks that show no group.
        {QStringLiteral("absorption"), {T::Extras}}, {QStringLiteral("surface_roughness"), {T::Extras}},
        {QStringLiteral("alias"), {T::Extras}},
        {QStringLiteral("atom_type_scat"), {T::Extras}}, {QStringLiteral("calculator"), {T::Extras}},
        {QStringLiteral("carried_refln"), {T::Extras}}, {QStringLiteral("constraint"), {T::Extras}},
        {QStringLiteral("correlation_chart"), {T::Extras}}, {QStringLiteral("edi_crystal_identity"), {T::Extras}},
        {QStringLiteral("edi_k_selection"), {T::Extras}}, {QStringLiteral("edi_parent_identity"), {T::Extras}},
        {QStringLiteral("evolution_chart"), {T::Extras}}, {QStringLiteral("excluded_reflection"), {T::Extras}},
        {QStringLiteral("experiment"), {T::Extras}}, {QStringLiteral("experiment_set"), {T::Extras}},
        {QStringLiteral("experiment_set_member"), {T::Extras}}, {QStringLiteral("extracted_intensity"), {T::Extras}},
        {QStringLiteral("geom"), {T::Extras}}, {QStringLiteral("geom_bond_rule"), {T::Extras}},
        {QStringLiteral("instrument_correction"), {T::Extras}},
        {QStringLiteral("instrument_file"), {T::Extras}}, {QStringLiteral("instrument_file_item"), {T::Extras}},
        {QStringLiteral("instrument_profile"), {T::Extras}}, {QStringLiteral("instrument_profile_table"), {T::Extras}},
        {QStringLiteral("irrep"), {T::Extras}}, {QStringLiteral("magnetic_form_factor"), {T::Extras}},
        {QStringLiteral("microstructure"), {T::Extras}}, {QStringLiteral("microstructure_shape"), {T::Extras}},
        {QStringLiteral("microstructure_size_coefficient"), {T::Extras}},
        {QStringLiteral("microstructure_strain_coefficient"), {T::Extras}},
        {QStringLiteral("parametric_fit_shared"), {T::Extras}}, {QStringLiteral("parametric_fit_start"), {T::Extras}},
        {QStringLiteral("parent_space_group"), {T::Extras}}, {QStringLiteral("pattern_chart"), {T::Extras}},
        {QStringLiteral("peak_correction"), {T::Extras}}, {QStringLiteral("preferred_orientation"), {T::Extras}},
        {QStringLiteral("project"), {T::Extras}}, {QStringLiteral("project_experiment"), {T::Extras}},
        {QStringLiteral("project_structure_view"), {T::Extras}},
        {QStringLiteral("reflns"), {T::Extras}}, {QStringLiteral("rendering_plot"), {T::Extras}},
        {QStringLiteral("report"), {T::Extras}}, {QStringLiteral("scattering_length"), {T::Extras}},
        {QStringLiteral("scattering_source"), {T::Extras}}, {QStringLiteral("sequential_fit_experiment"), {T::Extras}},
        {QStringLiteral("space_group_magn_transforms"), {T::Extras}},
        {QStringLiteral("special_reflection"), {T::Extras}}, {QStringLiteral("structure"), {T::Extras}},
        {QStringLiteral("structure_view"), {T::Extras}}, {QStringLiteral("su_format"), {T::Extras}},
    };
    // What the program writes and the user only reads goes on Info (edi ADR-0118): the categories the dictionary marks
    // output, the ones the Text tab shows under Everything but not under Editable, and the magnetic group's derived
    // symbols. A single crystal's reflections keep their include and exclude control on Extra (ExperimentPage).
    const bool info = category_read_only(id) || id == QStringLiteral("space_group_magn_symbols");
    // Every category of the model has its place above (tools/checks/category_tiers.py); one the dictionary adds later
    // sits on Extra until it is given one.
    const Place place = info ? Place{T::Info} : places.value(id, {T::Extras});
    const std::string key = id.toStdString();
    const QString icon = QString::fromStdString(edi::category_icon(key));
    // Extra's peak group holds only the cutoff, so it is not read as a second profile group.
    const QString extras_title = id == QStringLiteral("peak_profile")               ? QObject::tr("Peak cutoff")
                                 : id == QStringLiteral("linked_structure") ? QObject::tr("Phase ratios")
                                                                            : QString();
    // The magnetic space group's derived symbols, one CIF category with the BNS group but a group of their own on
    // Extra (edi ADR-0078).
    const bool symbols = id == QStringLiteral("space_group_magn_symbols");
    // The lower d of each linked magnetic structure's reflections: columns of the linked structures, a group of their
    // own on Extra (the owner, 2026-12-10).
    if (id == QStringLiteral("magnetic_reflections")) {
        return {T::Extras,
                QObject::tr("Magnetic reflections"),
                QString::fromStdString(edi::category_icon("atom_site_moment")),
                false,
                QObject::tr("Down to which d each linked magnetic structure's reflections are calculated"),
                false,
                false,
                QString()};
    }
    return {place.tier,
            symbols ? QObject::tr("Magnetic group symbols") : QString::fromStdString(edi::category_label(key)),
            symbols ? QStringLiteral("ed:magnetic-group-symbols") : icon.isEmpty() ? QStringLiteral("question") : icon,
            place.extras_part,
            QString::fromStdString(edi::category_tooltip(key)),
            place.needs_data,
            place.extras_needs_data,
            extras_title};
}

namespace {
// Mode groups follow the structure's other groups (ADR-0078).
std::tuple<int, int, std::size_t> sidebar_order(std::string_view id) {
    const auto mode = std::find(kModeCategoryOrder.begin(), kModeCategoryOrder.end(), id);
    if (mode != kModeCategoryOrder.end()) {
        return {2, static_cast<int>(mode - kModeCategoryOrder.begin()), 0};
    }

    // Beyond every category the dictionary declares, with room for two.
    static constexpr std::size_t kAfterDeclared = std::numeric_limits<std::size_t>::max() - 1;
    static constexpr std::string_view kAfterCrystal[] = {"space_group_magn",
                                                         "parent_propagation_vector",
                                                         "atom_site_moment",
                                                         "magnetic_form_factor",
                                                         "parent_space_group",
                                                         "space_group_magn_transforms",
                                                         "space_group_symop_magn_operation",
                                                         "space_group_symop_magn_centering",
                                                         "expanded_atom_site_moment",
                                                         "space_group_magn_symbols"};
    const auto* found = std::find(std::begin(kAfterCrystal), std::end(kAfterCrystal), id);
    if (found != std::end(kAfterCrystal))
        return {1, static_cast<int>(found - std::begin(kAfterCrystal)), 0};
    // Analysis Extra keeps the fitting groups together: Aliases and Constraints follow the fitting mode's own groups.
    if (id == "alias" || id == "constraint") {
        const int mode_groups = edi::category_order("sequential_fit_extract").first;
        return {0, mode_groups, id == "alias" ? kAfterDeclared : kAfterDeclared + 1};
    }
    const auto [order, declared] = edi::category_order(id);
    return {0, order, declared};
}

// A category another group shows: the experiment type is edited in the Experiments explorer, a structure's saved view
// (`_structure_view`) in Extra's Appearance group, and the instrument profile and the microstructure loops in the Peak
// profile group.
bool shown_elsewhere(std::string_view id) {
    static constexpr std::string_view kShownElsewhere[] = {
        "experiment_type",    "structure_view",       "instrument_profile",
        "microstructure",     "microstructure_shape", "microstructure_size_coefficient",
        "microstructure_strain_coefficient"};
    return std::find(std::begin(kShownElsewhere), std::end(kShownElsewhere), id) != std::end(kShownElsewhere);
}

// The sidebar's order (sidebar_order), so the app keeps no order of its own beyond the magnetic groups' and the
// relations'. A category shown elsewhere has no sidebar group.
std::vector<const edi::Category*> presentation_order(const std::vector<edi::Category>& categories) {
    std::vector<const edi::Category*> ordered;
    for (const edi::Category& category : categories) {
        if (!shown_elsewhere(category.id)) {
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
    // which the Correlations tab shows. Nor the list of what the fit varied and the states Undo needs: the parameter
    // tables mark the fitted values, and the Undo button reads the states. The bond settings and the bonds they give
    // have a designed group of their own
    // (the structure lists `geom`). Nor what another group shows (shown_elsewhere). The magnetic form factors have
    // their own group, which the core lists for a magnetic structure. The parent group gets a group in Extra with both
    // its transforms, the one to the magnetic cell included; Main shows it only when it differs from the space group.
    // A structure's calculation method is chosen in the Structures table (edi ADR-0114). The core lists the joint-fit
    // weights where there is something to weigh; the file holds them for every joint fit.
    static const char* const kNotGenerated[] = {"geom", "edi", "calculator", "atom_sites_cartn_transform",
                                                "pd_calc_overall", "pd_block", "fit_parameter_correlation",
                                                "fit_result_parameter", "fit_start_state",
                                                "magnetic_form_factor", "geom_bond", "structure", "joint_fit"};
    const auto generates = [this](const std::string& id) {
        return !shown_elsewhere(id) &&
               std::find(std::begin(kNotGenerated), std::end(kNotGenerated), id) == std::end(kNotGenerated) &&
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
