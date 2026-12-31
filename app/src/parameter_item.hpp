// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_APP_PARAMETER_ITEM_HPP
#define EDI_APP_PARAMETER_ITEM_HPP

#include <QObject>
#include <QString>
#include <QtQml/qqmlregistration.h>

#include <memory>
#include <string>
#include <utility>

#include "edi/parameter_walk.hpp"

namespace edi_app {

class ProjectEditor;

// The core's `refusal` as a field shows it. A range refusal names the item as the file does (length_a); here it has the
// `name` and `units` of the field, whose parameter is `spec`, or the dictionary's for a moment component and the values
// a load asks for. Any other refusal is returned as it is.
QString field_refusal(const QString& refusal, const edi::ParameterSpec* spec = nullptr, const QString& name = {},
                      const QString& units = {});

// One core parameter as the pages see it: every view of the parameter binds this one object.
// Writes go through the core (assign_value, D5); the registry publishes the core state after
// every change and each property signals only when its own value changed (I3).
class ParameterItem : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("A ParameterItem belongs to an open project")
    Q_PROPERTY(double value READ value WRITE setValue NOTIFY valueChanged)
    Q_PROPERTY(double uncertainty READ uncertainty NOTIFY uncertaintyChanged)
    Q_PROPERTY(bool hasUncertainty READ hasUncertainty NOTIFY hasUncertaintyChanged)
    Q_PROPERTY(bool free READ isFree WRITE setFree NOTIFY freeChanged)
    // ADR-0116: whether the parametric fit gives this parameter one value for every point; checking it also frees it.
    Q_PROPERTY(bool shared READ isShared WRITE setShared NOTIFY sharedChanged)
    // Why it cannot be shared ("already one value for all experiments"), empty when it can.
    Q_PROPERTY(QString shareReason READ shareReason NOTIFY shareReasonChanged)
    // How many values the shared value stands for (its badge's tooltip); 0 when not shared.
    Q_PROPERTY(int shareCount READ shareCount NOTIFY shareCountChanged)
    // Shared, and not its group's leader: the Analysis page shows the group as the leader's one row.
    Q_PROPERTY(bool sharedFollower READ isSharedFollower NOTIFY sharedFollowerChanged)
    // False while the space group fixes the parameter or ties it to another (edi ADR-0019), and for a
    // descriptor that is no parameter: a page shows it disabled, with the value symmetry implies.
    Q_PROPERTY(bool refinable READ isRefinable NOTIFY refinableChanged)
    // Whether a fit of the project can vary it, by crysta's rule (edi ADR-0053); when not, fitReason says why. The
    // free toggle is enabled while it is fittable or free, so a flag set before a change can still be cleared.
    Q_PROPERTY(bool fittable READ isFittable NOTIFY fittableChanged)
    Q_PROPERTY(QString fitReason READ fitReason NOTIFY fitReasonChanged)
    // Idle because a Le Bail or Pawley structure's method does not use it (its atoms, its link's scale): drawn fixed with
    // its Free box disabled whatever its flag, which waits for a switch back to Rietveld (edi ADR-0114).
    Q_PROPERTY(bool methodIdle READ isMethodIdle NOTIFY methodIdleChanged)
    // Which group of rows no fit can vary it belongs to, the Analysis table's show-filters (FitGroup); None when
    // fittable.
    Q_PROPERTY(int fitGroup READ fitGroup NOTIFY fitGroupChanged)
    // In the constraint group because crysta computes it from other values (an anisotropic site's Iso/eq), not
    // because a user constraint names it: its mark is the square root, not the head and shoulders (edi ADR-0116 §8).
    Q_PROPERTY(bool computed READ isComputed NOTIFY computedChanged)
    // True for an auto-mode background's point intensity or term coefficient (ADR-0040): the estimate owns the value,
    // so a page shows it locked and a value write refuses; it can still be freed or fixed.
    Q_PROPERTY(bool estimated READ isEstimated NOTIFY estimatedChanged)
    // A start value nobody set yet (Parameter::placeholder, edi ADR-0126): the editor writes the shown spelling too.
    Q_PROPERTY(bool placeholder READ isPlaceholder NOTIFY placeholderChanged)
    // Why the value is non-physical though in range (an anisotropic tensor with a negative eigenvalue); empty if not.
    Q_PROPERTY(QString domainWarning READ domainWarning NOTIFY domainWarningChanged)
    Q_PROPERTY(QString lastError READ lastError NOTIFY lastErrorChanged)
    Q_PROPERTY(QString path READ path CONSTANT)
    Q_PROPERTY(QString fullName READ fullName NOTIFY fullNameChanged)
    Q_PROPERTY(QString uid READ uid CONSTANT)
    Q_PROPERTY(QString blockKind READ blockKind CONSTANT)
    Q_PROPERTY(QString blockName READ blockName CONSTANT)
    Q_PROPERTY(QString category READ category CONSTANT)
    // The row as the name shows it: an atom id or a row index, or for a mode amplitude its irrep.
    Q_PROPERTY(QString rowLabel READ rowLabel NOTIFY rowLabelChanged)
    // A mode amplitude's type and full ISODISTORT name, which its name's tooltip adds; empty for any other parameter.
    Q_PROPERTY(QString modeLabel READ modeLabel NOTIFY modeLabelChanged)
    Q_PROPERTY(QString name READ name CONSTANT)
    Q_PROPERTY(QString displayName READ displayName CONSTANT)
    // An ADP parameter's symbol and units follow its site's declared type (edi::adp_display).
    Q_PROPERTY(QString shortName READ shortName NOTIFY shortNameChanged)
    // The parameter's short name in the Analysis table, after its block, category and row (the owner's names).
    Q_PROPERTY(QString tableName READ tableName NOTIFY tableNameChanged)
    Q_PROPERTY(QString displayUnits READ displayUnits NOTIFY displayUnitsChanged)
    Q_PROPERTY(double minimum READ minimum CONSTANT)
    Q_PROPERTY(double maximum READ maximum CONSTANT)
    // The value lies outside [minimum, maximum] (the owner, 2026-10-02): a fit writes its values unchecked, as
    // the CLI's does, and the tables show such a value in red, as diffraction-lib's table of fitted parameters
    // does.
    Q_PROPERTY(bool outsideRange READ outsideRange NOTIFY outsideRangeChanged)
    // The Analysis table's iconified name (edi ADR-0017 §8): the block's place in its list (its colour),
    // the category's icon, and for an atom site the site's element (the atom icon's colour).
    Q_PROPERTY(int blockIndex READ blockIndex NOTIFY blockIndexChanged)
    Q_PROPERTY(QString categoryIcon READ categoryIcon CONSTANT)
    Q_PROPERTY(QString elementSymbol READ elementSymbol NOTIFY elementSymbolChanged)
    // For a parameter one phase owns (its scale, its texture) in a project of several structures, the place
    // of that structure in the project's list (its colour); -1 otherwise.
    Q_PROPERTY(int phaseIndex READ phaseIndex NOTIFY phaseIndexChanged)
    // The value and its s.u. as the project file and the Text tab spell them under the project's rule
    // (edi::file_text): what a field, the slider and the Analysis table show. The s.u. is empty without one.
    Q_PROPERTY(QString fileValue READ fileValue NOTIFY fileValueChanged)
    Q_PROPERTY(QString fileSu READ fileSu NOTIFY fileSuChanged)
    // The file's value as typed into a field to edit it: plain digits, never a power of ten written as ×10.
    Q_PROPERTY(QString fileEditValue READ fileEditValue NOTIFY fileEditValueChanged)
    // The value as the parameter popup shows it (the owner, 2026-12-10): with an s.u., rounded as the .edi writes it,
    // without the bracket; without one, every digit as loaded or typed. Plain digits, never ×10.
    Q_PROPERTY(QString fileSavedValue READ fileSavedValue NOTIFY fileSavedValueChanged)
    // The value before the last fit and how far the fit moved it, as the report's fit table writes them (start and
    // change, owner record 2026-11-10); both empty before a fit.
    Q_PROPERTY(QString startText READ startText NOTIFY startTextChanged)
    Q_PROPERTY(QString changeText READ changeText NOTIFY changeTextChanged)
    // The change's direction: 1 up, -1 down, 0 none.
    Q_PROPERTY(int changeDirection READ changeDirection NOTIFY changeDirectionChanged)
    // After a fit, a free parameter's s.u. is red when the fit determines it poorly or it is strongly correlated with
    // another (edi::su_marks, edi ADR-0085); the reason says which, one line each.
    Q_PROPERTY(bool suFlagged READ suFlagged NOTIFY suFlaggedChanged)
    Q_PROPERTY(QString suReason READ suReason NOTIFY suReasonChanged)
    // The last fit could not compute its s.u.: the cell shows the warning icon alone, the reason on hover.
    Q_PROPERTY(bool suUndefined READ suUndefined NOTIFY suUndefinedChanged)
    // One unit of the last digit the item's display format shows: the slider's step (edi::display_step).
    Q_PROPERTY(double sliderStep READ sliderStep NOTIFY sliderStepChanged)
    // The item's label for its variant and its `.edi` name, as a field's and a cell's tooltip names it (edi ADR-0051);
    // empty for a parameter the dictionary does not know.
    Q_PROPERTY(QString toolTip READ toolTip NOTIFY toolTipChanged)

   public:
    enum Field { ValueField = 1, UncertaintyField = 2, FreeField = 4, SharedField = 8 };
    // The Analysis table's groups of rows no fit can vary, by crysta's reason (the owner, 2026-10-26): a value no fitted
    // experiment measures or crysta cannot vary yet, one symmetry fixes, one a constraint sets, a descriptor.
    enum FitGroup { NoGroup = 0, NotMeasured = 1, BySymmetry = 2, ByConstraint = 3, FixedSetting = 4 };
    Q_ENUM(FitGroup)

    ParameterItem(const edi::ParameterEntry& entry, ProjectEditor& editor, QObject* parent);
    // A descriptor that is no parameter (edi::model_descriptors): its value is shown, never typed or fitted.
    ParameterItem(const edi::DescriptorEntry& entry, ProjectEditor& editor, QObject* parent);

    double value() const { return value_; }
    void setValue(double value) { assign(value, {}); }
    // The value as typed into a field: a save writes these digits.
    Q_INVOKABLE void setTypedValue(const QString& text, double value);
    // The value a slider between `lower` and `upper` is moved to.
    Q_INVOKABLE void setSliderValue(double value, double lower, double upper);
    double uncertainty() const { return uncertainty_.value_or(0.0); }
    bool hasUncertainty() const { return uncertainty_.has_value(); }
    bool isFree() const { return free_; }
    void setFree(bool free);
    bool isShared() const { return shared_; }
    bool isSharedFollower() const { return shared_follower_; }
    QString shareReason() const { return share_reason_; }
    int shareCount() const { return share_count_; }
    void setShared(bool shared);
    bool isRefinable() const { return refinable_; }
    bool isFittable() const { return fittable_; }
    QString fitReason() const { return fit_reason_; }
    int fitGroup() const { return fit_group_; }
    bool isComputed() const { return computed_; }
    bool isMethodIdle() const { return method_idle_; }
    // Set by the registry at each publish from the parameter's mark (edi::refresh_fittability).
    void setFittability(bool fittable, const QString& reason, int group, bool method_idle = false, bool computed = false);
    bool isDescriptorValue() const { return own_ != nullptr; }
    // A descriptor row's value, as the model holds it now; set by the registry before each publish.
    void setDescriptorValue(double value);
    // Set by the registry at each rebuild and publish: a space-group edit changes it while the parameter
    // stays shown.
    void setRefinable(bool refinable);
    // A parameter of a disabled linked structure or link, which no parameters view lists (edi::Project::hidden_parameters).
    bool isHidden() const { return hidden_; }
    void setHidden(bool hidden) { hidden_ = hidden; }
    bool isEstimated() const { return estimated_; }
    bool isPlaceholder() const { return placeholder_; }
    // Set by the registry at each publish, as the mode changes while the parameter stays shown.
    void setEstimated(bool estimated);
    void setPlaceholder(bool placeholder);
    QString domainWarning() const { return domain_warning_; }
    void setDomainWarning(const QString& warning);
    QString lastError() const { return last_error_; }
    QString path() const { return path_; }
    // A parameter's full name, as the .edi files name it and an alias refers to it: the datablock's own name, the
    // category, the row's id in a loop and the item (d20.instrument_profile.broad_gauss_v, lbco.atom_site.La.fract_x; the owner,
    // 2026-11-24). The core's own name for a parameter (setFullName); a descriptor's is made of its parts. Never the
    // path (structure.atom_sites[La].fract_x), which the Python API reads.
    QString fullName() const { return full_name_; }
    void setFullName(const QString& name) {
        if (full_name_ == name) return;
        full_name_ = name;
        emit fullNameChanged();
    }
    QString uid() const { return uid_; }
    bool suUndefined() const;
    QString blockKind() const { return block_kind_; }
    QString blockName() const { return block_name_; }
    QString category() const { return category_; }
    QString rowLabel() const { return row_label_; }
    QString modeLabel() const { return mode_label_; }
    void setModeName(const QString& row, const QString& name, const QString& label) {
        if (row_label_ != row) {
            row_label_ = row;
            emit rowLabelChanged();
        }
        if (short_name_ != name) {
            short_name_ = name;
            emit shortNameChanged();
        }
        if (table_name_ != name) {
            table_name_ = name;
            emit tableNameChanged();
        }
        if (mode_label_ != label) {
            mode_label_ = label;
            emit modeLabelChanged();
        }
    }
    QString name() const { return name_; }
    QString displayName() const { return display_name_; }
    // The title of the parameter's sidebar field (Length a, Gauss U), from app/data/parameter_names.tsv; the
    // dictionary's name for a parameter with no row there.
    QString shortName() const { return short_name_; }
    QString tableName() const { return table_name_; }
    QString displayUnits() const { return display_units_; }
    // Whether the parameter is a size or strain coefficient, named by its basis label.
    bool isCoefficient() const { return !coefficient_label_.isEmpty(); }
    double minimum() const { return minimum_; }
    double maximum() const { return maximum_; }
    bool outsideRange() const { return value_ < minimum_ || value_ > maximum_; }
    // The Analysis slider spans the value ± this half width, set when a parameter is selected or its value is
    // committed: a lattice constant's kLatticeConstantSliderHalfWidth (0.05 Å; the owner, 2026-10-04); any
    // other parameter's half its magnitude, at least sliderFloor.
    Q_INVOKABLE double sliderHalfWidth() const;
    // The slider's limits, value ± sliderHalfWidth rounded outward to a whole unit and kept inside minimum and
    // maximum (edi::slider_limits).
    Q_INVOKABLE double sliderLower() const;
    Q_INVOKABLE double sliderUpper() const;
    // The smallest half width for this kind of parameter (the table in parameter_item.cpp).
    double sliderFloor() const;
    int blockIndex() const { return block_index_; }
    QString categoryIcon() const { return category_icon_; }
    QString elementSymbol() const { return element_symbol_; }
    int phaseIndex() const { return phase_index_; }
    QString fileValue() const { return file_value_; }
    QString fileSu() const { return file_su_; }
    // Whether fileValue and fileSu read as the file's own text does in a table: false for a value the save writes
    // with more digits than its s.u. rounding shows.
    bool showsFileText() const { return shows_file_text_; }
    QString fileEditValue() const { return file_edit_value_; }
    QString fileSavedValue() const { return file_saved_value_; }
    QString startText() const { return start_text_; }
    QString changeText() const { return change_text_; }
    int changeDirection() const { return change_direction_; }
    bool suFlagged() const { return !su_reason_.isEmpty(); }
    QString suReason() const { return su_reason_; }
    double sliderStep() const;
    QString toolTip() const;
    // A number of this item, a slider limit, in its display format without trailing zeros; empty for a parameter the
    // dictionary does not know.
    Q_INVOKABLE QString displayText(double value) const;
    // Set by the registry at each rebuild: a block's place and a site's element can change while the
    // parameter stays shown.
    void setBlockIndex(int index);
    void setElementSymbol(const QString& symbol);
    void setPhaseIndex(int index);
    void setLabel(const QString& short_name, const QString& units);
    // The token the label and format follow (an ADP's site type, an active doublet), set at each publish.
    void setVariant(const QString& variant);
    const QString& variant() const { return variant_; }
    // The project's `_su_format.rule`, set at each rebuild and publish; the file text follows it.
    // The project's s.u. rule, and whether its save writes this value exactly (edi::save_spelling).
    void setSpelling(const std::string& rule, bool exact);

    const edi::Parameter* parameter() const { return parameter_; }
    // Emit a signal for each field whose core value differs from the last published one; returns
    // the changed fields (ParameterItem::Field bits).
    int publish();
    // Whether a number or a text of it that a table shows changed since the last call.
    bool takeTextChanged() { return std::exchange(text_changed_, false); }
    // The value and its uncertainty alone, with their text: a step of a slider drag (edi ADR-0070).
    void publishValue();

   signals:
    void fullNameChanged();
    void valueChanged();
    void outsideRangeChanged();
    void uncertaintyChanged();
    void hasUncertaintyChanged();
    void freeChanged();
    void sharedChanged();
    void shareCountChanged();
    void shareReasonChanged();
    void sharedFollowerChanged();
    void refinableChanged();
    void fittableChanged();
    void methodIdleChanged();
    void fitReasonChanged();
    void fitGroupChanged();
    void computedChanged();
    void estimatedChanged();
    void placeholderChanged();
    void domainWarningChanged();
    void lastErrorChanged();
    void blockIndexChanged();
    void elementSymbolChanged();
    void phaseIndexChanged();
    void shortNameChanged();
    void tableNameChanged();
    void rowLabelChanged();
    void modeLabelChanged();
    void displayUnitsChanged();
    void fileValueChanged();
    void fileEditValueChanged();
    void fileSavedValueChanged();
    void fileSuChanged();
    void startTextChanged();
    void changeTextChanged();
    void changeDirectionChanged();
    void suFlaggedChanged();
    void suReasonChanged();
    void suUndefinedChanged();
    void sliderStepChanged();
    void toolTipChanged();

   private:
    // Writes a value, with the text it was typed as or without any.
    void assign(double value, const std::string& text);
    void setLastError(const QString& error);
    int readNumbers();
    void announceNumbers(int changed, bool was_outside, bool had_uncertainty);
    void refreshFileText();
    void refreshStart();

    ProjectEditor& editor_;
    bool text_changed_ = false;
    std::string given_;  // the parameter's given text when the item's own texts were last read
    std::unique_ptr<edi::Parameter> own_;  // a descriptor row's value; parameter_ points at it
    edi::Parameter* parameter_;
    double value_;
    crysta::Uncertainty uncertainty_;
    bool free_;
    bool shared_ = false;
    bool shared_follower_ = false;
    QString share_reason_;
    int share_count_ = 0;
    bool refinable_;
    bool hidden_ = false;
    bool fittable_ = true;
    bool method_idle_ = false;
    QString fit_reason_;
    int fit_group_ = NoGroup;
    bool computed_ = false;
    bool estimated_ = false;
    bool placeholder_ = false;
    QString domain_warning_;
    QString last_error_;
    QString path_, full_name_, uid_, block_kind_, block_name_, category_, row_label_, mode_label_, name_, coefficient_label_, display_name_, display_units_,
        short_name_, table_name_, base_name_, full_text_, category_icon_, element_symbol_, variant_, file_value_, file_su_, file_edit_value_, file_saved_value_,
        start_text_, change_text_, su_reason_;
    std::string su_rule_;
    // Sets the sidebar title, the Analysis name and the tooltip's full name from the parameter's row, with `base`
    // (its variant's or basis's name) in place of a `%1`; `base` alone where there is no row.
    void applyNames(const QString& base);
    bool exact_ = false;
    bool shows_file_text_ = true;
    double minimum_, maximum_;
    int block_index_ = -1;
    int phase_index_ = -1;
    int change_direction_ = 0;
};

// A parameter's short name, as the Analysis table shows it (U, Size G): empty for one the dictionary does not know.
QString parameter_short_name(const edi::Parameter& parameter);

}  // namespace edi_app

#endif  // EDI_APP_PARAMETER_ITEM_HPP
