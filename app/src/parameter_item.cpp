// SPDX-License-Identifier: BSD-3-Clause
#include "parameter_item.hpp"
#include "label_case.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <optional>
#include <set>
#include <unordered_map>

#include <QRegularExpression>
#include <QStringList>
#include <limits>

#include "category_list_model.hpp"
#include "edi/display.hpp"
#include "label_registry.hpp"
#include "edi/fit_sequence.hpp"
#include "edi/fittability.hpp"
#include "edi/parameter_spec.hpp"
#include "edi/report.hpp"
#include "edi/report_model.hpp"
#include "crysta/dictionary_items.hpp"
#include "crysta/su_format.hpp"
#include "project_editor.hpp"
#include "project_view_model.hpp"

namespace edi_app {

namespace {
// Whether `refusal` is check_admissible's for a value of `spec`.
bool refuses_range(const QString& refusal, const edi::ParameterSpec& spec) {
    return refusal.startsWith(QString::fromUtf8(spec.name) + QLatin1String(" value ")) &&
           refusal.contains(QLatin1String(" is outside the declared admissible range ["));
}

QString range_text(const edi::ParameterSpec& spec, const QString& name, const QString& units) {
    const auto [least, most] = spec.range;
    try {
        edi::check_enterable(&spec, least);
    } catch (const std::invalid_argument& entry) {
        return QString::fromUtf8(entry.what());  // a wavelength is above 0, which its range does not say
    }
    const auto limit = [&units](double number) {
        const QString text = QString::number(number);
        return units.isEmpty() ? text : text + QLatin1Char(' ') + units;
    };
    if (std::isinf(most)) return QObject::tr("%1 must be at least %2").arg(name, limit(least));
    if (std::isinf(least)) return QObject::tr("%1 must be at most %2").arg(name, limit(most));
    return QObject::tr("%1 must lie between %2 and %3").arg(name, QString::number(least), limit(most));
}
}  // namespace

QString field_refusal(const QString& refusal, const edi::ParameterSpec* spec, const QString& name,
                      const QString& units) {
    if (spec != nullptr && refuses_range(refusal, *spec)) return range_text(*spec, name, units);
    // A moment component can also get its value from another field, through symmetry or a constraint.
    for (const edi::ParameterSpec* each :
         {&edi::spec::atom_site_moment_crystalaxis_x, &edi::spec::atom_site_moment_crystalaxis_y,
          &edi::spec::atom_site_moment_crystalaxis_z, &edi::spec::instrument_wavelength,
          &edi::spec::instrument_wavelength_2, &edi::spec::instrument_wavelength_2_to_1_ratio}) {
        if (!refuses_range(refusal, *each)) continue;
        const std::string uid = std::string(each->category) + '.' + each->name;
        return range_text(*each, label_case(QString::fromStdString(edi::shown_label(uid))),
                          QString::fromStdString(edi::units_label(uid)));
    }
    return refusal;
}

ParameterItem::ParameterItem(const edi::ParameterEntry& entry, ProjectEditor& editor, QObject* parent)
    : QObject(parent),
      editor_(editor),
      parameter_(entry.parameter),
      value_(entry.parameter->value),
      uncertainty_(entry.parameter->uncertainty),
      free_(entry.parameter->free),
      refinable_(entry.refinable),
      path_(QString::fromStdString(entry.path)),
      block_kind_(QString::fromStdString(entry.block_kind)),
      block_name_(QString::fromStdString(entry.block_name)),
      category_(QString::fromStdString(entry.category)),
      row_label_(QString::fromStdString(entry.row_label)),
      name_(QString::fromStdString(entry.name)),
      coefficient_label_(QString::fromStdString(entry.coefficient_label)) {
    const edi::ParameterSpec* spec = entry.parameter->spec;
    uid_ = spec != nullptr ? QStringLiteral("%1.%2").arg(QString::fromUtf8(spec->category), QString::fromUtf8(spec->name))
                           : category_ + QLatin1Char('.') + name_;
    // Every name the parameter shows comes from crysta's dictionary through the core's bridge.
    display_name_ = spec != nullptr ? QString::fromStdString(edi::shown_label(uid_.toStdString())) : name_;
    display_units_ = spec != nullptr ? QString::fromStdString(edi::units_label(uid_.toStdString(), entry.coefficient_label)) : QString();
    // The field's title follows the label rule; the display name stays as the dictionary writes it.
    applyNames(!coefficient_label_.isEmpty() ? coefficient_label_
               : spec != nullptr             ? label_case(QString::fromStdString(edi::shown_label(uid_.toStdString())))
                                             : name_);
    minimum_ = spec != nullptr ? spec->range.min : -std::numeric_limits<double>::infinity();
    maximum_ = spec != nullptr ? spec->range.max : std::numeric_limits<double>::infinity();
    category_icon_ = category_presentation(category_).icon;
    full_name_ = block_name_ + QLatin1Char('.') + category_ + (row_label_.isEmpty() ? QString() : QLatin1Char('.') + row_label_) + QLatin1Char('.') + name_;
}

ParameterItem::ParameterItem(const edi::DescriptorEntry& entry, ProjectEditor& editor, QObject* parent)
    : QObject(parent),
      editor_(editor),
      own_(std::make_unique<edi::Parameter>(entry.value)),
      parameter_(own_.get()),
      value_(entry.value),
      uncertainty_(crysta::Uncertainty::none()),
      free_(false),
      refinable_(false),
      fittable_(false),
      fit_reason_(QString::fromStdString(edi::fit_reason(edi::FitBlocker::Descriptor))),
      fit_group_(FixedSetting),
      path_(QString::fromStdString(entry.path)),
      uid_(QString::fromStdString(entry.uid)),
      block_kind_(QString::fromStdString(entry.block_kind)),
      block_name_(QString::fromStdString(entry.block_name)),
      category_(QString::fromStdString(entry.category)),
      row_label_(QString::fromStdString(entry.row_label)),
      name_(QString::fromStdString(entry.name)),
      display_name_(QString::fromStdString(edi::shown_label(entry.uid))),
      display_units_(QString::fromStdString(edi::units_label(entry.uid))) {
    applyNames(label_case(display_name_));
    minimum_ = -std::numeric_limits<double>::infinity();
    maximum_ = std::numeric_limits<double>::infinity();
    category_icon_ = category_presentation(category_).icon;
    full_name_ = block_name_ + QLatin1Char('.') + category_ + (row_label_.isEmpty() ? QString() : QLatin1Char('.') + row_label_) + QLatin1Char('.') + name_;
}

void ParameterItem::setFittability(bool fittable, const QString& reason, int group, bool method_idle, bool computed) {
    if (fit_group_ != group) {
        fit_group_ = group;
        emit fitGroupChanged();
    }
    if (computed_ != computed) {
        computed_ = computed;
        emit computedChanged();
    }
    if (fittable_ != fittable) {
        fittable_ = fittable;
        emit fittableChanged();
    }
    if (method_idle_ != method_idle) {
        method_idle_ = method_idle;
        emit methodIdleChanged();
    }
    if (fit_reason_ != reason) {
        fit_reason_ = reason;
        emit fitReasonChanged();
    }
}

void ParameterItem::setDescriptorValue(double value) {
    if (own_ != nullptr) {
        own_->value = value;
    }
}

void ParameterItem::setBlockIndex(int index) {
    if (block_index_ != index) {
        block_index_ = index;
        emit blockIndexChanged();
    }
}

void ParameterItem::setElementSymbol(const QString& symbol) {
    if (element_symbol_ != symbol) {
        element_symbol_ = symbol;
        emit elementSymbolChanged();
    }
}

void ParameterItem::applyNames(const QString& base) {
    base_name_ = base;
    QString sidebar = base;
    QString table = base;
    QString full;
    if (const ParameterNames* names = find_parameter_names(uid_, variant_); names != nullptr) {
        const auto filled = [&base](QString text) { return text.replace(QLatin1String("%1"), base); };
        sidebar = filled(names->sidebar);
        table = filled(names->table);
        full = filled(names->full);
    }
    if (short_name_ != sidebar) {
        short_name_ = sidebar;
        emit shortNameChanged();
    }
    if (table_name_ != table) {
        table_name_ = table;
        emit tableNameChanged();
    }
    if (full_text_ != full) {
        full_text_ = full;
        emit toolTipChanged();
    }
}

void ParameterItem::setLabel(const QString& name, const QString& units) {
    applyNames(label_case(name));
    if (display_units_ != units) {
        display_units_ = units;
        emit displayUnitsChanged();
    }
}

void ParameterItem::setVariant(const QString& variant) {
    if (variant_ != variant) {
        variant_ = variant;
        applyNames(base_name_);
        emit sliderStepChanged();
        emit toolTipChanged();
    }
}

QString ParameterItem::toolTip() const {
    if (!full_text_.isEmpty()) return full_text_;
    if (parameter_->spec == nullptr && own_ == nullptr) {
        return {};
    }
    return QString::fromStdString(edi::tooltip(uid_.toStdString(), variant_.toStdString()));
}

void ParameterItem::setSpelling(const std::string& rule, bool exact) {
    if (su_rule_ != rule || exact_ != exact) {
        su_rule_ = rule;
        exact_ = exact;
        refreshFileText();
    }
}

void ParameterItem::refreshFileText() {
    // Empty for a parameter the dictionary does not know; a page then shows the value itself.
    if (own_ == nullptr) given_ = parameter_->given;
    QString value;
    QString su;
    QString edit;
    QString saved;
    bool shows_file_text = true;
    // Each number in its shorter form, as every parameter table writes it (ADR-0017 §21): a value with an s.u. keeps its
    // rounding, one without has three significant digits outside 0.001 to 1000.
    if (own_ != nullptr) {
        const std::string text = edi::display_text(uid_.toStdString(), value_);
        value = QString::fromStdString(edi::table_number(value_, text, true));
        edit = QString::fromStdString(edi::edit_text(value_));
    } else if (parameter_->spec != nullptr && !su_rule_.empty()) {
        const edi::FileText text = edi::file_text(*parameter_, su_rule_, exact_);
        const double number = parameter_->value.get();
        const crysta::Uncertainty& uncertainty = parameter_->uncertainty.get();
        const double table_su = tableUncertainty();
        const bool mode_amplitude = category_.startsWith(QLatin1String("iso_")) &&
                                    category_.endsWith(QLatin1String("mode"));
        // An editor starts from the stored number, also where the file spells it with fewer digits.
        // One the save writes as it was given starts as that text.
        const bool as_given = uncertainty.value_or(0.0) == 0.0 && edi::holds_given(*parameter_);
        edit = QString::fromStdString(as_given ? parameter_->given : edi::edit_text(number));
        saved = edit;
        if (table_su != 0.0) {
            // A value the save writes with every digit (a cell that rounded would not load) still reads rounded by
            // its s.u., as every other fitted value does; the save keeps the exact text.
            edi::FileText rounded = exact_ ? edi::file_text(*parameter_, su_rule_) : text;
            // The file gives a fixed value no s.u.; the table shows that of the fit that varied it.
            if (rounded.su.empty()) rounded = edi::fitted_text(uid_.toStdString(), number, table_su, su_rule_);
            const auto [shown, shown_su] = edi::table_value_su(number, rounded.value, rounded.su, true, su_rule_);
            // The field shows the file's text only when the file spells the value as the field shows it; the exact
            // save keeps more digits than the rounded display, so an assistant told "the file's text" would read a
            // spelling the file does not hold.
            if (exact_ || text.su.empty()) shows_file_text = text.value == shown && text.su == shown_su;
            // A size or strain coefficient's field has the power of ten its file has.
            const crysta::FileNumbers numbers(isCoefficient());
            saved = QString::fromStdString(edi::file_text(*parameter_, su_rule_, exact_).value);
            value = QString::fromStdString(shown);
            su = QString::fromStdString(shown_su);
        } else if (mode_amplitude) {
            // A mode amplitude by its display format, five decimals, as the Structure page's modes table shows it: the
            // file's six significant digits of a small amplitude would not fit the Value column at the table's size.
            value = QString::fromStdString(edi::table_number(number, edi::display_text(uid_.toStdString(), number), true));
        } else {
            // A table has its own number of digits, whatever text the file holds.
            value = QString::fromStdString(
                edi::table_number(number, !as_given ? text.value
                                          : exact_  ? edi::shortest_text(number)
                                                    : edi::file_text(uid_.toStdString(), number), true));
        }
        // The word stands for an s.u. the fit could not compute where nothing can be hovered, as in the report (owner records
        // 2026-11-08, 2026-12-20); a cell shows the warning icon instead.
        if (suUndefined()) su = QString::fromUtf8(edi::kUndefinedSu.data(), static_cast<qsizetype>(edi::kUndefinedSu.size()));
        // A crystallite shape or spheroid chosen with no size broadening starts so large that it adds none (1e12 nm,
        // 1e9 µm, edi's select_sample_broadening); its sizes read ∞ rather than that number (owner records 2026-12-06).
        if ((uid_.startsWith(QLatin1String("microstructure_shape.length_")) && number >= 1.e11) ||
            (category_ == QLatin1String("microstructure_size_coefficient") &&
             (coefficient_label_ == QLatin1String("D_perp") || coefficient_label_ == QLatin1String("D_par")) &&
             number >= 1.e8)) {
            value = QStringLiteral("∞");
        }
    }
    if (saved.isEmpty()) saved = edit;
    shows_file_text_ = shows_file_text;
    if (value != file_value_ || edit != file_edit_value_) {
        file_value_ = value;
        file_edit_value_ = edit;
        emit fileValueChanged();
        emit fileEditValueChanged();
    }
    if (saved != file_saved_value_) {
        file_saved_value_ = saved;
        emit fileSavedValueChanged();
    }
    if (su != file_su_) {
        file_su_ = su;
        emit fileSuChanged();
    }
    refreshStart();
}

namespace {
// What the project's fit says of its parameters: the names it varied and the correlation marks (edi::su_marks), made
// again only when that fit's result or a value it gave changes: every item of the table asks after a fit.
struct FitSays {
    std::set<std::string> varied;
    std::unordered_map<const edi::Parameter*, edi::SuMarks> marks;
    edi::UndeterminedNames undetermined;  // those without an uncertainty, as its results list them
};
const FitSays& fit_says(const edi::Project& project) {
    struct Cache {
        const edi::Project* project = nullptr;
        const void* rows = nullptr;
        std::size_t count = 0;
        std::vector<edi::FittedParameter> members;
        std::vector<std::string> shown;
        std::vector<std::string> rank;
        decltype(edi::FitResultRecord::rank_without_data) without;
        std::set<const edi::Parameter*> free;  // where the result does not say what its fit varied
        bool listed = false;
        std::uint64_t values = 0;
        FitSays says;
    };
    static Cache cache;
    const auto& rows = project.fit_result.correlations;
    const void* first = rows.size() == 0 ? nullptr : static_cast<const void*>(rows.begin()->get());
    const bool listed = edi::names_fitted(project);
    std::vector<edi::FittedParameter> members = project.fit_result.fitted().members;
    std::uint64_t values = 14695981039346656037ULL;
    std::set<const edi::Parameter*> free;
    const auto take = [&values, &free, listed](auto& part) {
        for (const edi::Parameter* parameter : part.parameters()) {
            if (!listed && parameter->free.get()) free.insert(parameter);
            values = (values ^ std::bit_cast<std::uint64_t>(parameter->value.get())) * 1099511628211ULL;
        }
    };
    for (const auto& structure : project.structures) take(*structure);
    for (const auto& experiment : project.experiments) {
        take(*experiment);
        // The names of its background points.
        const auto add = [&values](double value) { values = (values ^ std::bit_cast<std::uint64_t>(value)) * 1099511628211ULL; };
        for (const auto& point : experiment->background) add(point->position.get());
    }
    if (cache.project != &project || cache.rows != first || cache.count != rows.size() || cache.listed != listed ||
        cache.members != members || cache.shown != project.fit_result.shown_fitted_names || cache.rank != project.fit_result.rank_undetermined || cache.without != project.fit_result.rank_without_data || cache.free != free ||
        cache.values != values) {
        cache.project = &project;
        cache.rows = first;
        cache.count = rows.size();
        cache.members = std::move(members);
        cache.shown = project.fit_result.shown_fitted_names;
        cache.rank = project.fit_result.rank_undetermined;
        cache.without = project.fit_result.rank_without_data;
        cache.free = std::move(free);
        cache.listed = listed;
        cache.values = values;
        cache.says = {edi::marked_now(const_cast<edi::Project&>(project)), edi::su_marks(project),
                      edi::undetermined_names(project, [](const edi::Parameter& one) { return parameter_short_name(one).toStdString(); })};
    }
    return cache.says;
}
}  // namespace

// The s.u. a table shows, 0 for none: the value's own, or for one saved fixed after its fit, which the file writes
// without, that of the fit's list while it has the fitted value (edi ADR-0152).
double ParameterItem::tableUncertainty() const {
    const crysta::Uncertainty& own = parameter_->uncertainty.get();
    if (!own.is_none()) return own.value_or(0.0);
    const edi::Project* project = own_ == nullptr ? editor_.currentProject() : nullptr;
    if (project == nullptr || parameter_->free.get() || !project->fit_result.shown_fitted_names.empty()) return 0.0;
    const std::string name = full_name_.toStdString();
    const edi::FittedParameter* member = project->fit_result.member(name);
    if (member == nullptr || !fit_says(*project).varied.contains(name)) return 0.0;
    return member->uncertainty.get().value_or(0.0);
}

void ParameterItem::refreshStart() {
    // The report's fit table cells (report_model.cpp): the start in the item's display format, the change in % of it
    // with its direction apart, so the percentages align on their last digit and the arrow is drawn as an icon.
    QString start;
    QString change;
    int direction = 0;
    if (own_ == nullptr && parameter_->spec != nullptr) {
        if (const std::optional<double> before = parameter_->start_value.get(); before.has_value()) {
            const std::string text = edi::display_text(uid_.toStdString(), *before, variant_.toStdString());
            start = QString::fromStdString(edi::table_number(*before, text, true));
            const double value = parameter_->value.get();
            change = QString::fromStdString(edi::display_exponents(edi::change_percent(value, *before)));
            if (!change.isEmpty()) direction = value > *before ? 1 : -1;
        }
    }
    // The s.u.'s red and its reasons, for a parameter the fit varied, whatever is free for the next one.
    QStringList reasons;
    if (const double su = tableUncertainty(); own_ == nullptr && parameter_->spec != nullptr && su != 0.0) {
        if (const edi::Project* project = editor_.currentProject(); project != nullptr) {
            const FitSays& says = fit_says(*project);
            const crysta::DictionaryItem* item = crysta::find_dictionary_item(uid_.toStdString());
            if (parameter_->dependence == edi::Dependence::Independent && item != nullptr && !item->near_zero &&
                std::fabs(su) > std::fabs(parameter_->value.get()) &&
                says.varied.contains(full_name_.toStdString())) {
                reasons << QString::fromStdString(edi::su_poor_text());
            }
            if (const auto mark = says.marks.find(parameter_); mark != says.marks.end() && !mark->second.partner.empty()) {
                reasons << QString::fromStdString(edi::su_correlated_text(mark->second));
            }
        }
    }
    if (suUndefined()) {
        QString note = QString::fromUtf8(edi::kUndefinedSuNote.data(), static_cast<qsizetype>(edi::kUndefinedSuNote.size()));
        // The advice only where the fit's rank shows the data cannot tell it apart.
        QString advice;
        const edi::Project* project = editor_.currentProject();
        if (parameter_->dependence != edi::Dependence::Independent) {
            note += tr(": it follows from a parameter whose s.u. is undetermined.");
        } else if (project != nullptr && edi::su_rank_undetermined(project->fit_result, full_name_.toStdString())) {
            advice = QString::fromStdString(edi::rank_note_of(fit_says(*project).undetermined, *parameter_, project->fit_result.rank_deficiency));
        }
        reasons << note;
        if (!advice.isEmpty()) reasons << tr("Not determined: %1").arg(advice);
    }
    const QString reason = reasons.join(QLatin1Char('\n'));
    if (start != start_text_ || change != change_text_ || direction != change_direction_ || reason != su_reason_) {
        start_text_ = start;
        change_text_ = change;
        change_direction_ = direction;
        su_reason_ = reason;
        emit startTextChanged();
        emit changeTextChanged();
        emit changeDirectionChanged();
        emit suFlaggedChanged();
        emit suReasonChanged();
        emit suUndefinedChanged();  // an undefined s.u. always carries its own reason, so it changes with it
    }
}

double ParameterItem::sliderStep() const {
    if (parameter_->spec == nullptr) {
        return 0.0;
    }
    // A size or strain coefficient steps by its kind's scale near zero, where its own digits give no step.
    if (isCoefficient()) return edi::display_step(uid_.toStdString(), std::max(std::abs(value_), sliderFloor()));
    return edi::display_step(*parameter_, variant_.toStdString());
}

QString ParameterItem::displayText(double value) const {
    if (parameter_->spec == nullptr) {
        return {};
    }
    QString text = QString::fromStdString(edi::shown_text(uid_.toStdString(), value, variant_.toStdString()));
    // The limits are round numbers (sliderLower, sliderUpper), so trailing zeros only pad them: 10.2500 reads 10.25.
    // Only a plain decimal is trimmed; a value written with a power of ten keeps its digits.
    static const QRegularExpression plain(QStringLiteral("^-?[0-9]+\\.[0-9]+$"));
    if (plain.match(text).hasMatch()) {
        while (text.endsWith(QLatin1Char('0'))) text.chop(1);
        if (text.endsWith(QLatin1Char('.'))) text.chop(1);
    }
    return text;
}

void ParameterItem::setPhaseIndex(int index) {
    if (phase_index_ != index) {
        phase_index_ = index;
        emit phaseIndexChanged();
    }
}

void ParameterItem::setRefinable(bool refinable) {
    if (refinable_ != refinable) {
        refinable_ = refinable;
        emit refinableChanged();
    }
}

void ParameterItem::setDomainWarning(const QString& warning) {
    if (domain_warning_ != warning) {
        domain_warning_ = warning;
        emit domainWarningChanged();
    }
}

void ParameterItem::setEstimated(bool estimated) {
    if (estimated_ != estimated) {
        estimated_ = estimated;
        emit estimatedChanged();
    }
}

void ParameterItem::setPlaceholder(bool placeholder) {
    if (placeholder_ != placeholder) {
        placeholder_ = placeholder;
        emit placeholderChanged();
    }
}

namespace {
// The refusal of a write to a parameter symmetry holds (edi ADR-0019). The pages disable such a field, so
// this answers only a caller that writes anyway.
QString symmetry_refusal() { return QObject::tr("the space group fixes this parameter or ties it to another"); }
}  // namespace

void ParameterItem::setTypedValue(const QString& text, double value) { assign(value, text.trimmed().toStdString()); }

void ParameterItem::setSliderValue(double value, double lower, double upper) {
    if (!std::isfinite(value)) return;
    // Worked out by the program: the six digits of a computed value (ADR-0152), and a limit is taken as it is.
    const double set = std::min(std::max(crysta::round_plain(value), lower), upper);
    if (set != value_) assign(set, set == crysta::round_plain(set) ? std::string(edi::kComputedText) : std::string());
}

void ParameterItem::assign(double value, const std::string& text) {
    if (own_ != nullptr) {
        setLastError(tr("a descriptor: its value is edited on its page"));
        return;
    }
    if (!refinable_) {
        setLastError(symmetry_refusal());
        return;
    }
    // Asked of the project as it is now, not of `estimated`, which follows the mode only at the next publish.
    if (const QString refusal = editor_.value_refusal(*parameter_); !refusal.isEmpty()) {
        setLastError(refusal);
        return;
    }
    edi::Parameter* parameter = parameter_;
    const edi::ParameterSpec* spec = parameter->spec;
    setLastError(field_refusal(editor_.assign_parameter_value(*parameter, value, text), spec, short_name_, display_units_));
}

void ParameterItem::setFree(bool free) {
    // A flag is set only where a fit can vary it; one set before a change that blocked it can still be cleared.
    if (free && !fittable_) {
        setLastError(tr("Cannot be fitted: %1").arg(fit_reason_));
        return;
    }
    if (!refinable_) {
        setLastError(symmetry_refusal());
        return;
    }
    if (const QString refusal = editor_.free_refusal(); !refusal.isEmpty()) {
        setLastError(refusal);
        return;
    }
    edi::Parameter* parameter = parameter_;
    setLastError(editor_.assign_parameter_free(*parameter, free));
}

void ParameterItem::setShared(bool shared) {
    // Shared and Free are independent; a parameter that cannot be shared says why (edi ADR-0116).
    if (const QString refusal = own_ == nullptr ? editor_.parameter_share_refusal(*parameter_) : tr("a setting");
        shared && !refusal.isEmpty()) {
        setLastError(tr("Cannot be shared: %1").arg(refusal));
        return;
    }
    edi::Parameter* parameter = parameter_;
    setLastError(editor_.assign_parameter_shared(*parameter, shared));
}

int ParameterItem::readNumbers() {
    int changed = 0;
    if (parameter_->value != value_) {
        value_ = parameter_->value;
        changed |= ValueField;
    }
    if (parameter_->uncertainty != uncertainty_) {
        uncertainty_ = parameter_->uncertainty;
        changed |= UncertaintyField;
    }
    return changed;
}

void ParameterItem::announceNumbers(int changed, bool was_outside, bool had_uncertainty) {
    if ((changed & ValueField) != 0) {
        emit valueChanged();
        emit sliderStepChanged();
        if (outsideRange() != was_outside) {
            emit outsideRangeChanged();
        }
    }
    if ((changed & UncertaintyField) != 0) {
        emit uncertaintyChanged();
        if (had_uncertainty != uncertainty_.has_value()) {
            emit hasUncertaintyChanged();
        }
    }
}

void ParameterItem::publishValue() {
    const bool was_outside = outsideRange();
    const bool had_uncertainty = uncertainty_.has_value();
    const int changed = readNumbers();
    if (changed == 0) {
        if (parameter_->given != given_) refreshFileText();
        return;
    }
    announceNumbers(changed, was_outside, had_uncertainty);
    refreshFileText();
}

int ParameterItem::publish() {
    const bool was_outside = outsideRange();
    const bool had_uncertainty = uncertainty_.has_value();
    int changed = readNumbers();
    if (parameter_->free != free_) {
        free_ = parameter_->free;
        changed |= FreeField;
    }
    if (const bool shared = own_ == nullptr && editor_.parameter_shared(*parameter_); shared != shared_) {
        shared_ = shared;
        changed |= SharedField;
    }
    if (const edi::Parameter* leader = own_ == nullptr ? editor_.parameter_shared_leader(*parameter_) : nullptr;
        (leader != nullptr && leader != parameter_) != shared_follower_) {
        shared_follower_ = !shared_follower_;
        changed |= SharedField;
    }
    if (const int count = shared_ ? editor_.parameter_share_count(*parameter_) : 0; count != share_count_) {
        share_count_ = count;
        changed |= SharedField;
    }
    if (const QString reason = own_ == nullptr ? editor_.parameter_share_refusal(*parameter_) : tr("a setting");
        reason != share_reason_) {
        share_reason_ = reason;
        changed |= SharedField;
    }
    announceNumbers(changed, was_outside, had_uncertainty);
    if ((changed & FreeField) != 0) {
        emit freeChanged();
    }
    if ((changed & SharedField) != 0) {
        emit sharedChanged();
        emit shareCountChanged();
        emit shareReasonChanged();
        emit sharedFollowerChanged();
    }
    // A symmetry change alters how a value is written without changing it, so the text is read again each time.
    refreshFileText();
    refreshStart();
    return changed;
}

void ParameterItem::setLastError(const QString& reason) {
    const QString error = ProjectViewModel::notYetShown(reason);
    if (error != last_error_) {
        last_error_ = error;
        emit lastErrorChanged();
    }
}

namespace {
// The Analysis slider's half width around a lattice constant's value, in Å (the owner, 2026-10-04).
constexpr double kLatticeConstantSliderHalfWidth = 0.05;

// The slider's smallest half width by parameter kind (the owner, 2026-11-17: a zero 2θ offset slid only ±0.001): a
// step a user would try first, so one drag shows the effect. Elsewhere the half width is half the value, never less
// than this; `name` matches the item name or its start.
//
// | kind                               | items                                   | unit      | min half width | why                                        |
// |------------------------------------|-----------------------------------------|-----------|----------------|--------------------------------------------|
// | 2θ offset (constant wavelength)    | instrument.calib_twotheta_offset        | deg       | 0.1            | the owner's ±0.1; zero errors are ~0.01-0.1 |
// | sample displacement, transparency  | instrument.calib_sample_*               | deg       | 0.1            | the same size of 2θ shift                  |
// | TOF zero shift                     | instrument.calib_d_to_tof_offset        | µs        | 5              | zero shifts are a few µs                   |
// | TOF DIFC                           | instrument.calib_d_to_tof_linear        | µs/Å      | 10             | about 0.1 % of a typical DIFC              |
// | TOF DIFA, reciprocal               | instrument.calib_d_to_tof_quadratic, …_reciprocal | µs/Å², µs·Å | 1     | small corrections around 0                 |
// | wavelength                         | instrument.setup_wavelength, …_2        | Å         | 0.01           | a calibration is known to ~0.001-0.01 Å     |
// | wavelength intensity ratio         | instrument.setup_wavelength_2_to_1_ratio| —         | 0.05           | Kα2/Kα1 is about 0.5                       |
// | polarization coefficient           | instrument.setup_polarization_coefficient | —       | 0.1            | between 0 and 1                            |
// | monochromator 2θ                   | instrument.setup_monochromator_twotheta | deg       | 1              | a geometry angle                           |
// | cell angles                        | cell.angle_*                            | deg       | 0.5            | a small distortion                         |
// | fractional coordinates             | atom_site.fract_*                       | —         | 0.01           | 0.05-0.1 Å in a 5-10 Å cell                |
// | occupancy                          | atom_site.occupancy                     | —         | 0.1            | a tenth of the 0-1 range                   |
// | displacement B                     | atom_site.adp_iso, atom_site_aniso.*    | Å²        | 0.5            | B is usually 0.2-2 Å²                      |
// | displacement U                     | atom_site.adp_iso, atom_site_aniso.*    | Å²        | 0.005          | U = B/8π², usually 0.003-0.03 Å²           |
// | displacement β                     | atom_site_aniso.*                       | —         | 0.001          | β is dimensionless and small               |
// | magnetic moments                   | atom_site_moment.crystalaxis_*          | μB        | 0.5            | moments are 0-5 μB                         |
// | peak width U, V, W                 | instrument_profile.broad_gauss_u, _v, _w              | deg²      | 0.05           | typical values are ±0.01-0.5               |
// | peak width X, Y                    | instrument_profile.broad_lorentz_x, _y                | deg       | 0.05           | typical values are 0-0.3                   |
// | size and strain                    | microstructure size and strain widths  | —         | 0.01           | small broadening terms                     |
// | Stephens strain S_HKL              | microstructure_strain_coefficient.value | Å⁻⁴       | 1e-9           | LaMnO3 of 3T2 has 6.5e-9                   |
// | platelet, needle, harmonics        | microstructure_size_coefficient.value   | Å⁻¹       | 1e-4           | a breadth of 1e-3 is a size of 100 nm      |
// | size in the quadratic form b_HKL   | microstructure_size_coefficient.value   | Å⁻³       | 1e-5           | the breadth over d², d of a few Å          |
// | spheroid D⊥, D‖                    | microstructure_size_coefficient.value   | µm        | 0.01           | sizes are 0.01-1 µm                        |
// | size tensor S11, S22, …            | microstructure_size_coefficient.value   | µm⁻²      | 1              | a size of 1 µm                             |
// | asymmetry (FCJ S/L, D/L)           | instrument_profile.asym_fcj_*                         | —         | 0.01           | typical values are 0.005-0.05              |
// | asymmetry (Bérar-Baldinozzi)       | instrument_profile.asym_bb_a*, _b*                  | —         | 0.05           | typical values are ±0.01-0.2               |
// | pseudo-Voigt mixing                | peak_profile.mixing_eta_*                       | —, 1/deg  | 0.1            | η runs from 0 to 1                         |
// | TOF Gaussian width                 | instrument_profile.broad_gauss_sigma_*                | µs², …    | 1              | values are 0-100 in their units            |
// | TOF Lorentzian width               | instrument_profile.broad_lorentz_gamma_*              | µs, …     | 1              | values are 0-10 in their units             |
// | TOF rise and decay                 | instrument_profile.rise_alpha_*, decay_beta_*    | —         | 0.01           | values are 0.01-1                          |
// | background                         | background.intensity, background.coef   | counts    | 1              | at least one count; larger values use half |
// | scale                              | linked_structure.scale                  | —         | 0.001          | scales span decades: half the value rules  |
// | extinction coefficients            | extinction.coefficient*                 | —         | 0.01           | small corrections                          |
// | extinction radii                   | extinction.domain_radius, crystal_radius| μm, mm    | 0.1            | a tenth of a unit                          |
// | mosaic spread                      | extinction.mosaic_spread                | rad⁻¹     | 0.01           | small corrections                          |
// | absorption                         | absorption.mu_r, absorption.abscor1     | —, Å⁻¹    | 0.1            | μR is usually 0-2                          |
// | surface roughness                  | surface_roughness.*                     | —         | 0.05           | dimensionless, usually below 1             |
// | lattice constants                  | cell.length_*                           | Å         | 0.05 (fixed)   | the owner, 2026-10-04: always ±0.05 Å      |
// | anything else                      |                                         |           | 0.001          | the earlier floor                          |
struct SliderFloor {
    const char* category;
    const char* name;
    double half_width;
};
constexpr SliderFloor kSliderFloors[] = {
    {"instrument", "calib_twotheta_offset", 0.1},
    {"instrument", "calib_sample_", 0.1},
    {"instrument", "calib_d_to_tof_offset", 5.0},
    {"instrument", "calib_d_to_tof_linear", 10.0},
    {"instrument", "calib_d_to_tof_quadratic", 1.0},
    {"instrument", "calib_d_to_tof_reciprocal", 1.0},
    {"instrument", "setup_wavelength_2_to_1_ratio", 0.05},
    {"instrument", "setup_wavelength", 0.01},
    {"instrument", "setup_polarization_coefficient", 0.1},
    {"instrument", "setup_monochromator_twotheta", 1.0},
    {"cell", "angle_", 0.5},
    {"atom_site", "fract_", 0.01},
    {"atom_site", "occupancy", 0.1},
    {"atom_site_moment", "crystalaxis_", 0.5},
    {"instrument_profile", "broad_gauss_sigma_", 1.0},
    {"instrument_profile", "broad_lorentz_gamma_", 1.0},
    {"microstructure", "size_gauss", 0.01},
    {"microstructure", "strain_gauss", 0.01},
    {"microstructure", "size_lorentz", 0.01},
    {"microstructure", "strain_lorentz", 0.01},
    {"instrument_profile", "broad_gauss_", 0.05},
    {"instrument_profile", "broad_lorentz_", 0.05},
    {"instrument_profile", "asym_fcj_", 0.01},
    {"instrument_profile", "asym_bb_", 0.05},
    {"peak_profile", "mixing_eta_", 0.1},
    {"instrument_profile", "rise_alpha_", 0.01},
    {"instrument_profile", "decay_beta_", 0.01},
    {"background", "intensity", 1.0},
    {"background", "coef", 1.0},
    {"extinction", "coefficient", 0.01},
    {"extinction", "domain_radius", 0.1},
    {"extinction", "crystal_radius", 0.1},
    {"extinction", "mosaic_spread", 0.01},
    {"absorption", "mu_r", 0.1},
    {"absorption", "abscor1", 0.1},
    {"surface_roughness", "", 0.05},
};
constexpr double kDefaultSliderFloor = 1e-3;
}  // namespace

double ParameterItem::sliderFloor() const {
    if ((category_ == QLatin1String("atom_site") && name_ == QLatin1String("adp_iso")) ||
        (category_ == QLatin1String("atom_site_aniso") && name_.startsWith(QLatin1String("adp_")))) {
        // The site's declared type decides the size: its symbol is the label (B, U or β).
        return short_name_.startsWith(QLatin1Char('U'), Qt::CaseInsensitive) ? 0.005
               : short_name_.startsWith(QChar(0x03B2)) || short_name_.startsWith(QLatin1String("beta")) ? 0.001
                                                                                                       : 0.5;
    }
    if (isCoefficient()) {
        if (category_ == QLatin1String("microstructure_strain_coefficient")) return 1e-9;
        switch (coefficient_label_.at(0).unicode()) {
            case 'b': return 1e-5;
            case 'D': return 0.01;
            case 'S': return 1.0;
            default: return 1e-4;
        }
    }
    for (const SliderFloor& floor : kSliderFloors) {
        if (category_ == QLatin1String(floor.category) && name_.startsWith(QLatin1String(floor.name))) {
            return floor.half_width;
        }
    }
    return kDefaultSliderFloor;
}

double ParameterItem::sliderHalfWidth() const {
    if (category_ == QLatin1String("cell") && name_.startsWith(QLatin1String("length_"))) {
        return kLatticeConstantSliderHalfWidth;
    }
    return std::max(std::abs(value_) * 0.5, sliderFloor());
}

double ParameterItem::sliderLower() const {
    return edi::slider_limits(value_, sliderHalfWidth(), sliderStep(), minimum_, maximum_).first;
}

double ParameterItem::sliderUpper() const {
    return edi::slider_limits(value_, sliderHalfWidth(), sliderStep(), minimum_, maximum_).second;
}

QString parameter_short_name(const edi::Parameter& parameter) {
    if (parameter.spec == nullptr) return QString();
    const QString uid = QStringLiteral("%1.%2").arg(QString::fromUtf8(parameter.spec->category), QString::fromUtf8(parameter.spec->name));
    const QString base = label_case(QString::fromStdString(edi::shown_label(uid.toStdString())));
    const ParameterNames* names = find_parameter_names(uid);
    return names != nullptr ? QString(names->table).replace(QLatin1String("%1"), base) : base;
}

bool ParameterItem::suUndefined() const {
    return own_ == nullptr && parameter_ != nullptr && edi::su_undetermined(*parameter_);
}

}  // namespace edi_app

