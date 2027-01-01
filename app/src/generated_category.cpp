// SPDX-License-Identifier: BSD-3-Clause
#include "generated_category.hpp"
#include "category_list_model.hpp"
#include "label_case.hpp"
#include "label_registry.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include <QCoreApplication>
#include <QLocale>
#include <QScopeGuard>

#include "crysta/dictionary_items.hpp"
#include "edi/display.hpp"
#include "edi/io.hpp"

namespace edi_app {

void GeneratedRows::setRows(QList<QStringList> rows) {
    beginResetModel();
    rows_ = std::move(rows);
    endResetModel();
}

int GeneratedRows::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : static_cast<int>(rows_.size());
}

QVariant GeneratedRows::data(const QModelIndex& index, int role) const {
    return index.isValid() && role == Qt::UserRole && index.row() < rows_.size() ? QVariant(rows_.at(index.row()))
                                                                                   : QVariant();
}

QHash<int, QByteArray> GeneratedRows::roleNames() const { return {{Qt::UserRole, "values"}}; }

GeneratedCategory::GeneratedCategory(QObject* parent) : QObject(parent) {}

void GeneratedCategory::setSource(BlockText* source) {
    if (source == source_) {
        return;
    }
    if (source_ != nullptr) {
        disconnect(source_, nullptr, this, nullptr);
    }
    source_ = source;
    if (source_ != nullptr) {
        connect(source_, &BlockText::textChanged, this, &GeneratedCategory::read);
    }
    emit sourceChanged();
    read();
}

void GeneratedCategory::setCategoryId(const QString& id) {
    if (id != id_) {
        id_ = id;
        emit categoryIdChanged();
        read();
    }
}

namespace {

// The items whose value is a parameter's unique name (`tb2ti2o7.atom_site.O1.fract_x`). The dictionary types them as
// strings, so they are declared here, the one list every generated table reads.
bool names_parameter(const std::string& uid) {
    static const std::set<std::string> items = {"alias.parameter_unique_name",
                                                "fit_parameter_correlation.parameter_unique_name_i",
                                                "fit_parameter_correlation.parameter_unique_name_j"};
    return items.contains(uid);
}

// A derived coordinate the calculation leaves at a rounding error from zero (2.38e-16 Å) is written as 0, so it
// shows as 0 at the column's precision. The limit is 1e-10 of the longest cell edge for Cartesian values and 1e-10
// for fractional ones.
void zero_coordinate_noise(edi::TextCategory& category, const std::string& block_text) {
    double longest = 1.0;
    const edi::TextCategory cell = edi::text_category(block_text, "cell");
    for (std::size_t column = 0; column < cell.names.size(); ++column) {
        if (cell.names[column].starts_with("length_") && !cell.rows.empty() && column < cell.rows[0].size()) {
            const double length = std::strtod(cell.rows[0][column].c_str(), nullptr);
            if (std::isfinite(length)) longest = std::max(longest, std::abs(length));
        }
    }
    for (std::size_t column = 0; column < category.names.size(); ++column) {
        const std::string& name = category.names[column];
        const bool cartesian = name.starts_with("cartn_");
        if (!cartesian && !name.starts_with("fract_")) continue;
        const double limit = cartesian ? 1e-10 * longest : 1e-10;
        for (std::vector<std::string>& row : category.rows) {
            if (column >= row.size() || row[column].empty()) continue;
            char* end = nullptr;
            const double value = std::strtod(row[column].c_str(), &end);
            if (end != row[column].c_str() && *end == '\0' && value != 0.0 && std::abs(value) < limit) row[column] = "0";
        }
    }
}

QVariantList option_identities(const QList<OptionListModel*>& options) {
    QVariantList identities;
    for (OptionListModel* options_model : options) {
        identities.append(QVariant::fromValue(static_cast<QObject*>(options_model)));
    }
    return identities;
}

}  // namespace

namespace {
// A parameter's value as a file writes it, by the reader's own rule; none for any other text.
std::optional<edi::Parameter> parameter_of(const QString& token) {
    try {
        return edi::parse_edi_parameter(token.toStdString(), {});
    } catch (const std::exception&) {
        return std::nullopt;
    }
}
}  // namespace

bool GeneratedCategory::isCount(int column) const {
    return edi::item_dtype(uids_.value(column).toStdString()) == "int";
}

bool GeneratedCategory::isFree(const QString& token) const {
    const auto parameter = parameter_of(token);
    return parameter && parameter->free.get();
}

QString GeneratedCategory::withoutFreeMark(const QString& token) const {
    const auto parameter = parameter_of(token);
    return parameter && parameter->free.get() && parameter->uncertainty.get().is_none() ? token.chopped(2) : token;
}

QString GeneratedCategory::withFreeMark(const QString& typed) const {
    const auto parameter = parameter_of(typed);
    if (!parameter || parameter->free.get()) return typed;
    const QString marked = typed + QStringLiteral("()");
    // The mark goes with plain digits, never with a power of ten.
    return parameter_of(marked) ? marked
                                : QString::number(parameter->value.get(), 'f', QLocale::FloatingPointShortest) + QStringLiteral("()");
}

QList<GeneratedCell> GeneratedCategory::cells() const {
    QList<GeneratedCell> cells;
    for (qsizetype column = 0; column < names_.size(); ++column) {
        const crysta::DictionaryItem* item = crysta::find_dictionary_item(uids_.value(column).toStdString());
        cells.append({names_.at(column), static_cast<int>(column), item != nullptr && item->parameter,
                      kinds_.value(column, QStringLiteral("text")), uids_.value(column)});
    }
    return cells;
}

namespace {

// The atoms in the cell number shared positions in `cluster_id`; with no position shared it only repeats the row
// number, so the column shows only when some position is shared.
void hide_column(edi::TextCategory& category, std::size_t column) {
    category.names.erase(category.names.begin() + static_cast<std::ptrdiff_t>(column));
    for (std::vector<std::string>& row : category.rows) {
        if (column < row.size()) row.erase(row.begin() + static_cast<std::ptrdiff_t>(column));
    }
}

void hide_unshared_positions(edi::TextCategory& category) {
    const auto at = std::find(category.names.begin(), category.names.end(), "cluster_id");
    if (at != category.names.end()) {
        const auto column = static_cast<std::size_t>(at - category.names.begin());
        std::set<std::string> seen;
        bool shared = false;
        for (const std::vector<std::string>& row : category.rows) {
            shared = shared || (column < row.size() && !seen.insert(row[column]).second);
        }
        if (!shared) hide_column(category, column);
    }
}

// The checksum of a fit's points is for edi to compare; to a reader it says nothing.
void hide_fitted_points(edi::TextCategory& category) {
    const auto at = std::find(category.names.begin(), category.names.end(), "points_digest");
    if (at != category.names.end()) hide_column(category, static_cast<std::size_t>(at - category.names.begin()));
}

// A file spells some names as CIF does (`name_H-M_alt`, `IT_number`), so the item is found by its `.edi` name,
// compared as CIF compares names, and the dictionary's uid is used from there; the name is kept as written.
// A mode CIF's ISODISTORT names are whole tags (`_iso_magneticmodenorm_ID`), found as written.
std::string item_uid(const std::string& id, const std::string& name) {
    const crysta::DictionaryItem* item = crysta::find_dictionary_item_by_edi_name(std::string("_").append(id).append(".").append(name));
    if (item == nullptr && name.starts_with('_')) item = crysta::find_dictionary_item_by_edi_name(name);
    return item != nullptr ? item->uid : std::string(id).append(".").append(name);
}

QString item_label(const std::string& uid, const std::string& name, bool known) {
    // A name the dictionary does not hold (a loop's key, `experiment_id`) reads as words: "Experiment".
    QString shown = QString::fromStdString(known ? edi::shown_label(uid) : name);
    if (!known) {
        shown.replace(u'_', u' ');
        if (shown.endsWith(QStringLiteral(" id"))) shown.chop(3);
    }
    // The app's label for the item where it has one (app/data/labels.tsv), as every designed group reads it.
    const LabelForms* forms = known ? find_label_forms(QString::fromStdString(uid)) : nullptr;
    return forms != nullptr && !forms->long_text.isEmpty() ? forms->long_text : label_case(shown);
}

// The item whose options a result item repeats the token of, so it shows that option's label; empty for any other item.
std::string repeated_item(const std::string& uid) {
    if (uid == "fit_result.descent") return "minimizer.descent";
    if (uid == "fit_result.profile_function") return "peak_profile.function";
    if (uid == "fit_result.background_function") return "background.type";
    return {};
}

struct ResultWord {
    std::string token;
    std::string label;
};

// The words of a result item whose tokens are no dictionary options: what ended the fit, and what it minimized, as the
// minimizer's settings and the fit's outcome name them (FitOutcomes).
std::vector<ResultWord> result_words(const std::string& uid) {
    const auto outcome = [](const char* word) { return QCoreApplication::translate("FitOutcomes", word).toStdString(); };
    if (uid == "fit_result.stopping_rule") {
        // In the report's words.
        std::vector<ResultWord> words;
        for (const edi::DisplayOption& rule : edi::stopping_rules()) words.push_back({rule.token, rule.label});
        return words;
    }
    if (uid == "fit_result.objective_name") return {{"chi_square", edi::label("fit_result_bank.chi_square")}};
    if (uid == "fit_result.exit_reason" || uid == "fit_result_bank.exit_reason")
        return {{"done", outcome("Success")},           {"max_iter", outcome("Max iterations")},
                {"no_step", outcome("No step")},        {"not_physical", outcome("Not physical")},
                {"cancelled", outcome("Stopped")},      {"superseded", outcome("Superseded")},
                {"error", outcome("Failed")}};
    return {};
}

// A calculated cell holding a parameter's unique name is named as the Analysis table names the parameter; a
// calculated choice or flag is text to read and copy, not a disabled control (edi ADR-0118).
QString item_kind(const std::string& uid, const std::string& dtype, bool output) {
    return output && names_parameter(uid)                   ? QStringLiteral("parameter")
           : output && (!repeated_item(uid).empty() || !result_words(uid).empty()) ? QStringLiteral("readout")
           : output && (dtype == "enum" || dtype == "bool") ? QStringLiteral("readout")
           : dtype == "enum"                                ? QStringLiteral("choice")
           : dtype == "bool"                                ? QStringLiteral("flag")
           : dtype == "float" || dtype == "int"             ? QStringLiteral("number")
                                                            : QStringLiteral("text");
}

QList<QStringList> shown_rows(const edi::TextCategory& category) {
    QList<QStringList> rows;
    for (const std::vector<std::string>& row : category.rows) {
        QStringList values;
        for (const std::string& value : row) {
            values.append(QString::fromStdString(value));
        }
        rows.append(values);
    }
    return rows;
}

}  // namespace

OptionListModel* GeneratedCategory::selectorOptions(const std::string& uid) {
    OptionListModel*& held = options_by_uid_[QString::fromStdString(uid)];
    if (held == nullptr) {
        std::vector<std::string> tokens;
        held = new OptionListModel(this);
        if (const std::vector<ResultWord> words = result_words(uid); !words.empty()) {
            std::vector<std::string> labels;
            for (const ResultWord& word : words) {
                tokens.push_back(word.token);
                labels.push_back(word.label);
            }
            held->setOptions(tokens, {}, labels);
            return held;
        }
        for (const edi::DisplayOption& option : edi::options(uid)) {
            tokens.push_back(option.token);
        }
        held->setItemOptions(uid, tokens);
    }
    return held;
}

void GeneratedCategory::rememberNotified() {
    const auto remember = [this](const char* name, const QVariant& value) {
        if (!property_notifications_.contains(name)) property_notifications_[name] = value;
    };
    remember("loop", QVariant::fromValue(loop_));
    remember("output", QVariant::fromValue(output_));
    remember("names", QVariant::fromValue(names_));
    remember("labels", QVariant::fromValue(labels_));
    remember("units", QVariant::fromValue(units_));
    remember("descriptions", QVariant::fromValue(descriptions_));
    remember("setByProgram", QVariant::fromValue(set_by_program_));
    remember("kinds", QVariant::fromValue(kinds_));
    remember("options", option_identities(options_));
    remember("cells", QVariant::fromValue(cells()));
}

void GeneratedCategory::notifyChanges(const QPointer<GeneratedCategory>& receiver, quint64 publication) {
    const auto current = [&] {
        return receiver && publication != 0 && receiver->notification_publication_ == publication;
    };
    const auto publish = [&](const char* name, const QVariant& value, void (GeneratedCategory::*signal)()) {
        if (!current() || receiver->property_notifications_.value(name) == value) return;
        receiver->property_notifications_[name] = value;
        emit(receiver.data()->*signal)();
    };
    if (!current()) return;
    publish("loop", QVariant::fromValue(receiver->loop_), &GeneratedCategory::loopChanged);
    if (!current()) return;
    publish("output", QVariant::fromValue(receiver->output_), &GeneratedCategory::outputChanged);
    if (!current()) return;
    publish("names", QVariant::fromValue(receiver->names_), &GeneratedCategory::namesChanged);
    if (!current()) return;
    publish("labels", QVariant::fromValue(receiver->labels_), &GeneratedCategory::labelsChanged);
    if (!current()) return;
    publish("units", QVariant::fromValue(receiver->units_), &GeneratedCategory::unitsChanged);
    if (!current()) return;
    publish("descriptions", QVariant::fromValue(receiver->descriptions_), &GeneratedCategory::descriptionsChanged);
    if (!current()) return;
    publish("setByProgram", QVariant::fromValue(receiver->set_by_program_),
            &GeneratedCategory::setByProgramChanged);
    if (!current()) return;
    // A field reads its value through value(), which this signal has it read again.
    emit receiver->rowCountChanged();
    if (!current()) return;
    publish("kinds", QVariant::fromValue(receiver->kinds_), &GeneratedCategory::kindsChanged);
    if (!current()) return;
    publish("options", option_identities(receiver->options_), &GeneratedCategory::optionsChanged);
    if (!current()) return;
    publish("cells", QVariant::fromValue(receiver->cells()), &GeneratedCategory::cellsChanged);
}

void GeneratedCategory::read() {
    const QPointer<GeneratedCategory> receiver(this);
    // A value is signalled against the one last signalled, once the read is complete and only by the latest read, so
    // a read started from a notification never has an older one signal after it. What did not change is not
    // signalled; the values always are (rowCount).
    rememberNotified();
    quint64 publication = 0;
    const auto propertyNotifications =
        qScopeGuard([receiver, &publication] { notifyChanges(receiver, publication); });
    const std::string id = id_.toStdString();
    edi::TextCategory category =
        source_ != nullptr && !id.empty() ? edi::text_category(source_->blockText(), id) : edi::TextCategory{};
    if (id == "expanded_atom_site") {
        hide_unshared_positions(category);
    }
    if (id == "expanded_atom_site" && source_ != nullptr) {
        zero_coordinate_noise(category, source_->blockText());
    }
    if (id == "fit_result_bank") hide_fitted_points(category);
    publication = ++notification_publication_;
    if (publication == 0) publication = ++notification_publication_;
    loop_ = category.loop;
    // The magnetic operators and centrings follow the magnetic space group, so they are shown read-only, as the
    // symmetry operators are (edi ADR-0078; the owner, 2026-11-03).
    output_ = category_read_only(QString::fromStdString(id)) || id == "space_group_symop_magn_operation" ||
              id == "space_group_symop_magn_centering";
    names_.clear();
    uids_.clear();
    labels_.clear();
    units_.clear();
    descriptions_.clear();
    set_by_program_.clear();
    kinds_.clear();
    options_.clear();
    for (const std::string& name : category.names) {
        const std::string uid = item_uid(id, name);
        const bool known = edi::has_item(uid);
        names_.append(QString::fromStdString(name));
        uids_.append(QString::fromStdString(uid));
        labels_.append(item_label(uid, name, known));
        units_.append(QString::fromStdString(known ? edi::units_label(uid) : std::string()));
        descriptions_.append(QString::fromStdString(known ? edi::shown_description(uid) : std::string()));
        // The control the dictionary's type asks for: a selector shows its options, as every designed selector does.
        const std::string dtype = edi::item_dtype(uid);
        const std::string repeated = repeated_item(uid);
        options_.append(!repeated.empty() ? selectorOptions(repeated)
                        : dtype == "enum" || !result_words(uid).empty() ? selectorOptions(uid) : nullptr);
        kinds_.append(item_kind(uid, dtype, output_));
        if (edi::item_is_set_by_program("_" + uid)) {
            set_by_program_.append(QString::fromStdString(name));
        }
    }
    rows_->setRows(shown_rows(category));
}

QString GeneratedCategory::editedText(int row, const QString& name, const QString& value) const {
    if (source_ == nullptr || row < 0) {
        return {};
    }
    // In a file of several datasets the edit stays in this one's block.
    return QString::fromStdString(source_->withBlockText(edi::with_text_value(source_->blockText(), id_.toStdString(),
                                                                              static_cast<std::size_t>(row),
                                                                              name.toStdString(), value.toStdString())));
}

}  // namespace edi_app
