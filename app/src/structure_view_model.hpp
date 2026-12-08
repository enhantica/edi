// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_APP_STRUCTURE_VIEW_MODEL_HPP
#define EDI_APP_STRUCTURE_VIEW_MODEL_HPP

#include <QHash>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

#include <cstdint>
#include <map>
#include <optional>
#include <random>

#include "block_text.hpp"
#include "category_list_model.hpp"
#include "edi/model.hpp"
#include "edi/structure_scene.hpp"
#include "option_list_model.hpp"
#include "parameter_item.hpp"
#include "project_editor.hpp"
#include "row_table_model.hpp"

namespace edi_app {

// A magnetic structure's group names as the Structure page shows them (edi ADR-0078).
struct MagneticGroupView {
    Q_GADGET
    QML_VALUE_TYPE(magneticGroupView)
    Q_PROPERTY(QString number_bns MEMBER number_bns CONSTANT)
    Q_PROPERTY(QString name_bns MEMBER name_bns CONSTANT)
    Q_PROPERTY(QString name_uni MEMBER name_uni CONSTANT)
    Q_PROPERTY(QString number_og MEMBER number_og CONSTANT)
    Q_PROPERTY(QString name_og MEMBER name_og CONSTANT)
    Q_PROPERTY(QString point_group_name_uni MEMBER point_group_name_uni CONSTANT)
    Q_PROPERTY(QString point_group_number_litvin MEMBER point_group_number_litvin CONSTANT)
    // The transform to the BNS standard, the Setting field (`a,b,c;0,0,0` for the standard itself).
    Q_PROPERTY(QString setting MEMBER setting CONSTANT)
    // The transform to the OG standard, derived and read only (the transforms loop's OG row).
    Q_PROPERTY(QString og_setting MEMBER og_setting CONSTANT)
    // What crysta's table gives for the symbols the file leaves out, shown greyed as derived and never written over
    // what a file states (edi::table_magnetic_symbols; the owner, 2026-11-30).
    Q_PROPERTY(QString table_name_uni MEMBER table_name_uni CONSTANT)
    Q_PROPERTY(QString table_number_og MEMBER table_number_og CONSTANT)
    Q_PROPERTY(QString table_name_og MEMBER table_name_og CONSTANT)
    Q_PROPERTY(QString table_og_setting MEMBER table_og_setting CONSTANT)
    Q_PROPERTY(QString table_point_group_name_uni MEMBER table_point_group_name_uni CONSTANT)

   public:
    QString number_bns, name_bns, name_uni, number_og, name_og, point_group_name_uni, point_group_number_litvin, setting,
        og_setting;
    QString table_name_uni, table_number_og, table_name_og, table_og_setting, table_point_group_name_uni;
};

// The parent space group of a magnetic structure, and whether it differs from the structure's own group.
struct ParentGroupView {
    Q_GADGET
    QML_VALUE_TYPE(parentGroupView)
    Q_PROPERTY(QString name_h_m_alt MEMBER name_h_m_alt CONSTANT)
    Q_PROPERTY(QString it_number MEMBER it_number CONSTANT)
    Q_PROPERTY(QString transform_pp_abc MEMBER transform_pp_abc CONSTANT)
    Q_PROPERTY(bool differs MEMBER differs CONSTANT)
    // Whether the parent group (the file's, else the structure's own) is its number's standard setting: To standard,
    // when the file does not give it, then shows the identity greyed, otherwise "not given".
    Q_PROPERTY(bool standard MEMBER standard CONSTANT)

   public:
    QString name_h_m_alt, it_number, transform_pp_abc;
    bool differs = false;
    bool standard = false;
};

class ParameterRegistry;
class ProjectEditor;

// A structure's space group: the setting is editable, the crystal system follows it through
// crysta.
class SpaceGroupViewModel : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Belongs to a structure")
    Q_PROPERTY(QString nameHM READ nameHM WRITE setNameHM NOTIFY nameHMChanged)
    Q_PROPERTY(QString coordSystemCode READ coordSystemCode WRITE setCoordSystemCode NOTIFY coordSystemCodeChanged)
    Q_PROPERTY(int itNumber READ itNumber WRITE setItNumber NOTIFY itNumberChanged)
    Q_PROPERTY(bool hasItNumber READ hasItNumber NOTIFY hasItNumberChanged)
    Q_PROPERTY(QString crystalSystem READ crystalSystem NOTIFY crystalSystemChanged)
    // What the name and code pickers list (the owner, 2026-10-06): every name crysta's table resolves, by IT
    // number, and the codes of the shown space group's settings.
    Q_PROPERTY(QStringList names READ names CONSTANT)
    Q_PROPERTY(QStringList codes READ codes NOTIFY codesChanged)

   public:
    SpaceGroupViewModel(edi::Structure& structure, ProjectEditor& editor, QObject* parent);
    QString nameHM() const { return name_hm_; }
    void setNameHM(const QString& name);
    QString coordSystemCode() const { return code_; }
    void setCoordSystemCode(const QString& code);
    int itNumber() const { return it_number_; }
    // A new name or number chooses that space group's default setting, and a new code that setting's name, so
    // name, code and number always agree; a name or code crysta's table does not have is stored as typed, for the
    // calculation to say why it refuses it. A number of 0 or less clears the stored number; one above 230 is ignored.
    void setItNumber(int number);
    bool hasItNumber() const { return it_number_ > 0; }
    QString crystalSystem() const { return crystal_system_; }
    QStringList names() const;
    QStringList codes() const { return codes_; }
    void sync();

   signals:
    void codesChanged();
    void nameHMChanged();
    void coordSystemCodeChanged();
    void itNumberChanged();
    void hasItNumberChanged();
    void crystalSystemChanged();

   private:
    edi::Structure& structure_;
    ProjectEditor& editor_;
    QString name_hm_, code_, crystal_system_;
    QStringList codes_;
    int it_number_ = 0;
};

// The six cell parameters.
class CellViewModel : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Belongs to a structure")
    Q_PROPERTY(edi_app::ParameterItem* lengthA READ lengthA NOTIFY lengthAChanged)
    Q_PROPERTY(edi_app::ParameterItem* lengthB READ lengthB NOTIFY lengthBChanged)
    Q_PROPERTY(edi_app::ParameterItem* lengthC READ lengthC NOTIFY lengthCChanged)
    Q_PROPERTY(edi_app::ParameterItem* angleAlpha READ angleAlpha NOTIFY angleAlphaChanged)
    Q_PROPERTY(edi_app::ParameterItem* angleBeta READ angleBeta NOTIFY angleBetaChanged)
    Q_PROPERTY(edi_app::ParameterItem* angleGamma READ angleGamma NOTIFY angleGammaChanged)

   public:
    CellViewModel(edi::Structure& structure, ParameterRegistry& registry, QObject* parent);
    ParameterItem* lengthA() const { return items_[0]; }
    ParameterItem* lengthB() const { return items_[1]; }
    ParameterItem* lengthC() const { return items_[2]; }
    ParameterItem* angleAlpha() const { return items_[3]; }
    ParameterItem* angleBeta() const { return items_[4]; }
    ParameterItem* angleGamma() const { return items_[5]; }
    void sync();

   signals:
    void lengthAChanged();
    void lengthBChanged();
    void lengthCChanged();
    void angleAlphaChanged();
    void angleBetaChanged();
    void angleGammaChanged();

   private:
    edi::Structure& structure_;
    ParameterRegistry& registry_;
    ParameterItem* items_[6] = {};
};

// The atom sites: label, type, Wyckoff letter and ADP type editable as text; coordinates, occupancy
// and Biso as ParameterItems; append, duplicate and remove as the library's AtomSites collection
// does.
class AtomSiteListModel : public RowTableModel {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Belongs to a structure")
    // The space group's Wyckoff positions (edi::wyckoff_positions): the letters; each position's name, its
    // multiplicity and letter ("4a"), which the closed WP box shows; and its list entry, the name and its coordinates
    // with fraction glyphs ("8c: x, ¼, −x+½"; the owner, 2026-10-08 and 2026-10-11). Display only.
    Q_PROPERTY(QStringList wyckoffLetters READ wyckoffLetters NOTIFY wyckoffLettersChanged)
    Q_PROPERTY(QStringList wyckoffNames READ wyckoffNames NOTIFY wyckoffNamesChanged)
    Q_PROPERTY(QStringList wyckoffLabels READ wyckoffLabels NOTIFY wyckoffLabelsChanged)

   public:
    AtomSiteListModel(edi::Structure& structure, ProjectEditor& editor, ParameterRegistry& registry, QObject* parent);
    void sync();
    QStringList wyckoffLetters() const { return wyckoff_letters_; }
    QStringList wyckoffNames() const { return wyckoff_names_; }
    QStringList wyckoffLabels() const { return wyckoff_labels_; }
    Q_INVOKABLE bool setText(int row, const QString& role, const QString& value);
    // A random atom (edi::new_atom_site), from this model's random source.
    Q_INVOKABLE void append();
    Q_INVOKABLE void duplicate(int row);
    // The demo driver's and the tests' seam: every model made after it draws from this seed; the app never sets it.
    static void fixRandomSeed(std::uint64_t seed);
    Q_INVOKABLE void remove(int row);

   signals:
    void wyckoffLettersChanged();
    void wyckoffNamesChanged();
    void wyckoffLabelsChanged();

   protected:
    bool setRole(int row, const QString& role, const QVariant& value) override { return setText(row, role, value.toString()); }

   private:
    edi::Structure& structure_;
    ProjectEditor& editor_;
    ParameterRegistry& registry_;
    QStringList wyckoff_letters_;
    QStringList wyckoff_names_;
    QStringList wyckoff_labels_;
    static std::optional<std::uint64_t>& fixedSeed();
    std::optional<std::mt19937_64> random_;
};

// The Atomic displacement group (the owner, 2026-10-06): one row per atom site, in the sites' order — its label,
// ADP type, isotropic value and the six anisotropic components. For an isotropic type `adpIso` is the site's value
// in that type and the six are empty; for an anisotropic type the six are the tensor's components (ADR-0027)
// and `adpIso` is the equivalent value crysta derives from them, read only.
class AtomSiteAdpListModel : public RowTableModel {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Belongs to a structure")
    // The types the group offers, in diffraction-lib's AdpTypeEnum order as the owner listed them.
    Q_PROPERTY(QStringList types READ types CONSTANT)
    // Whether any site is anisotropic: the six component columns show only then (the owner, 2026-11-21).
    Q_PROPERTY(bool anisotropic READ anisotropic NOTIFY anisotropicChanged)

   public:
    AtomSiteAdpListModel(edi::Structure& structure, ProjectEditor& editor, ParameterRegistry& registry, QObject* parent);
    QStringList types() const;
    bool anisotropic() const { return anisotropic_; }
    void sync();
    // A new type converts the site's values (edi::change_adp_type).
    Q_INVOKABLE void setType(int row, const QString& type);

   signals:
    void anisotropicChanged();

   private:
    edi::Structure& structure_;
    ProjectEditor& editor_;
    ParameterRegistry& registry_;
    bool anisotropic_ = false;
};

// The Magnetic moments group (edi ADR-0078; the owner, 2026-11-03): one row per atom site, in the sites' order, as the
// Atomic displacement group — its id, the magnetic ion its moment takes ("none" when the site carries no moment), the three
// components along the cell axes and the symmetry form crysta derives, read only. The ion belongs to the site's atom
// type, so two sites of one type share it.
class AtomSiteMomentListModel : public RowTableModel {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Belongs to a structure")
    // Counts the structure's syncs: what components() reads (the cell as well as the moments) may have changed.
    Q_PROPERTY(int revision READ revision NOTIFY revisionChanged)
    // Why the last component edit was not made, until one is.
    Q_PROPERTY(QString refusal READ refusal NOTIFY refusalChanged)

   public:
    AtomSiteMomentListModel(edi::Structure& structure, ProjectEditor& editor, ParameterRegistry& registry,
                            QObject* parent);
    void sync();
    // The ions a row can choose: "none", then the form-factor table's ions for the site's element.
    // The magnetic ions of the site's element; `type` is the element the caller shows, so a change of it re-reads.
    Q_INVOKABLE QStringList ions(int row, const QString& type = {}) const;
    // "none" removes the site's moment; an ion marks the site magnetic and sets its type's ion.
    Q_INVOKABLE void setIon(int row, const QString& ion);
    // The moment in `form` (ADR-0078): three components, their s.u., the modulus and its s.u.,
    // then the fitted-covariance flag, undetermined-component mask and uncertainty-input flag.
    // An unavailable s.u. is NaN. A site without a moment returns an empty list.
    Q_INVOKABLE QList<double> components(int row, const QString& form) const;
    // Sets component `k` of the row's moment in `form`, the other two kept: the core converts it to crystal axes and
    // refuses a moment the site symmetry does not admit (edi::moment_edit); otherwise the free components are written
    // in one edit. Returns why it was refused, or an empty text, which `refusal` also holds.
    Q_INVOKABLE QString setComponent(int row, const QString& form, int k, double value);
    int revision() const { return revision_; }
    // The page shows a refusal once, in the app's error popup, then clears it here.
    Q_INVOKABLE void clearRefusal() {
        if (!refusal_.isEmpty()) {
            refusal_.clear();
            emit refusalChanged();
        }
    }
    QString refusal() const { return refusal_; }

   signals:
    void revisionChanged();
    void refusalChanged();

   private:
    edi::Structure& structure_;
    QString refusal_;
    ProjectEditor& editor_;
    ParameterRegistry& registry_;
    int revision_ = 0;
};

// The Magnetic form factors group (the owner, 2026-11-03): one row per magnetic atom type, keyed by the first site
// of the type that carries a moment. The type and its ion, read only (the ion is chosen in the moments table); the
// approximation; and the coefficients C2, C4, C6 it uses, editable and fittable. A type takes the defaults (its own
// ion, <j0>) until an edit gives it a form-factor row.
class MagneticFormFactorListModel : public RowTableModel {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Belongs to a structure")
    Q_PROPERTY(QStringList approximations READ approximations CONSTANT)

   public:
    MagneticFormFactorListModel(edi::Structure& structure, ProjectEditor& editor, ParameterRegistry& registry,
                                QObject* parent);
    void sync();
    // The approximation tokens, in the dictionary's order.
    QStringList approximations() const;
    // Whether the row's ion's table carries the term of coefficient `n` (0: <j2>, 1: <j4>, 2: <j6>).
    Q_INVOKABLE bool hasTerm(int row, int n) const;
    // Sets the row's approximation; the type gets a form-factor row when it has none.
    Q_INVOKABLE void setApproximation(int row, const QString& approximation);

   private:
    edi::Structure& structure_;
    ProjectEditor& editor_;
    ParameterRegistry& registry_;
};

// The Propagation vectors group (edi ADR-0078; the owner, 2026-11-03): the structure's commensurate k vectors, each
// added, edited and removed through crysta's rule, so a vector the cell and the signed group cannot carry, or a
// second spelling of one already there, is refused with its reason and the rows stay as they were. The last row
// cannot be removed.
class PropagationVectorListModel : public RowTableModel {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Belongs to a structure")
    // Why the last change was refused; empty after one that was made.
    Q_PROPERTY(QString refusal READ refusal NOTIFY refusalChanged)

   public:
    PropagationVectorListModel(edi::Structure& structure, ProjectEditor& editor, QObject* parent);
    void sync();
    Q_INVOKABLE bool setId(int row, const QString& id);
    Q_INVOKABLE bool setVector(int row, const QString& vector);
    Q_INVOKABLE void append();
    Q_INVOKABLE void remove(int row);
    // The refused vector is gone from the table at once, so the page clears its reason after a while.
    Q_INVOKABLE void clearRefusal() {
        if (!refusal_.isEmpty()) {
            refusal_.clear();
            emit refusalChanged();
        }
    }
    QString refusal() const { return refusal_; }

   signals:
    void refusalChanged();

   protected:
    bool setRole(int row, const QString& role, const QVariant& value) override {
        return role == QLatin1String("id")       ? setId(row, value.toString())
               : role == QLatin1String("vector") ? setVector(row, value.toString())
                                                 : false;
    }

   private:
    bool replace(std::vector<std::pair<std::string, std::string>> rows);
    edi::Structure& structure_;
    ProjectEditor& editor_;
    QString refusal_;
};

// The structure's custom neutron scattering lengths.
// The structure's magnetic symmetry modes (edi ADR-0078, 2026-11-30): one row per mode of its group, the amplitude
// derived from the current moments by crysta on every publish. Read-only; crysta's reason when it computes none.
// The symmetry modes grouped by irrep (the owner, 2026-11-30): an irrep row (kind "irrep") with the direction and
// the total amplitude of its modes, then its modes (kind "mode") with the short name, type, site and amplitude. An
// amplitude edit writes the moments the new amplitudes give through the basis; the moments own the value.
class SymmetryModeListModel : public RowTableModel {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Belongs to a structure")
    Q_PROPERTY(QString refusal READ refusal NOTIFY refusalChanged)
    Q_PROPERTY(int modeCount READ modeCount NOTIFY modeCountChanged)
    Q_PROPERTY(QStringList species READ species NOTIFY speciesChanged)

   public:
    SymmetryModeListModel(edi::Structure& structure, ProjectEditor& editor, QObject* parent);
    void sync();
    QString refusal() const { return refusal_; }
    int modeCount() const { return static_cast<int>(modes_.size()); }
    // The elements the modes' parent sites hold, the columns of the type x species grid; empty unless the structure
    // is Mode-based for its moments, when the amplitudes are fit parameters.
    QStringList species() const { return species_; }
    // Set one mode's amplitude (a "mode" row): the moments of every site follow through the basis, in one edit.
    // Returns why it was refused, or an empty text.
    Q_INVOKABLE QString setAmplitude(int row, double value);
    // Free or fix one mode's amplitude, by the mode's index (the row's modeIndex), as the distortion modes are.
    Q_INVOKABLE QString setFree(int mode, bool free);
    // 0: none of the species' modes is free, 1: some are, 2: all are.
    Q_INVOKABLE int speciesFree(const QString& species) const;
    Q_INVOKABLE QString setSpeciesFree(const QString& species, bool free);

   signals:
    void refusalChanged();
    void modeCountChanged();
    void speciesChanged();

   private:
    edi::Structure& structure_;
    ProjectEditor& editor_;
    std::vector<edi::SymmetryModeRow> modes_;
    std::vector<QString> mode_species_;
    QStringList species_;
    QString refusal_;
};

// One mode type of a Mode-based structure (edi ADR-0078): a row per mode with its ISODISTORT label, the sites it
// moves and its amplitude, which is edited and freed here as in the Parameters table. `species` are the atom types
// the modes move, the columns of the type x species grid: freeing a species frees every mode that moves it.
class DistortionModeListModel : public RowTableModel {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Belongs to a structure")
    Q_PROPERTY(QString modeType READ modeType CONSTANT)
    Q_PROPERTY(QStringList species READ species NOTIFY speciesChanged)
    Q_PROPERTY(QString refusal READ refusal NOTIFY refusalChanged)

   public:
    DistortionModeListModel(edi::Structure& structure, ProjectEditor& editor, QString type, QObject* parent);
    void sync();
    QString modeType() const { return type_; }
    QStringList species() const { return species_; }
    QString refusal() const { return refusal_; }
    // By the mode's index (the row's modeIndex), as the irrep rows put the modes out of their order.
    Q_INVOKABLE QString setAmplitude(int mode, double value);
    Q_INVOKABLE QString setFree(int mode, bool free);
    // 0: none of the species' modes is free, 1: some are, 2: all are.
    Q_INVOKABLE int speciesFree(const QString& species) const;
    Q_INVOKABLE QString setSpeciesFree(const QString& species, bool free);

   signals:
    void speciesChanged();
    void refusalChanged();

   private:
    QString report(QString refusal);
    edi::Structure& structure_;
    ProjectEditor& editor_;
    QString type_;
    std::vector<edi::DistortionModeRow> modes_;
    std::vector<QStringList> mode_species_;
    QStringList species_;
    QString refusal_;
};

class RotationalModeListModel : public RowTableModel {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Belongs to a structure")

   public:
    RotationalModeListModel(const edi::Structure& structure, QObject* parent);
    void sync();

   private:
    const edi::Structure& structure_;
};

class ScatteringLengthListModel : public RowTableModel {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Belongs to a structure")

   public:
    ScatteringLengthListModel(edi::Structure& structure, ProjectEditor& editor, QObject* parent);
    void sync();
    Q_INVOKABLE bool setTypeSymbol(int row, const QString& symbol);
    Q_INVOKABLE bool setLengthFm(int row, double length);
    Q_INVOKABLE void append();
    Q_INVOKABLE void remove(int row);

   protected:
    bool setRole(int row, const QString& role, const QVariant& value) override {
        return role == QLatin1String("typeSymbol") ? setTypeSymbol(row, value.toString())
               : role == QLatin1String("lengthFm") ? setLengthFm(row, value.toDouble())
                                                   : false;
    }

   private:
    QString symbolAt(int row) const;
    edi::Structure& structure_;
    ProjectEditor& editor_;
};

// One structure of the project.
class StructureViewModel : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Belongs to a project")
    Q_PROPERTY(QString name READ name WRITE setName NOTIFY nameChanged)
    Q_PROPERTY(edi_app::SpaceGroupViewModel* spaceGroup READ spaceGroup CONSTANT)
    Q_PROPERTY(edi_app::CellViewModel* cell READ cell CONSTANT)
    Q_PROPERTY(edi_app::AtomSiteListModel* atomSites READ atomSites CONSTANT)
    Q_PROPERTY(edi_app::AtomSiteAdpListModel* atomSiteAdps READ atomSiteAdps CONSTANT)
    Q_PROPERTY(edi_app::AtomSiteMomentListModel* atomSiteMoments READ atomSiteMoments CONSTANT)
    Q_PROPERTY(edi_app::MagneticFormFactorListModel* magneticFormFactors READ magneticFormFactors CONSTANT)
    Q_PROPERTY(edi_app::PropagationVectorListModel* propagationVectors READ propagationVectors CONSTANT)
    Q_PROPERTY(edi_app::SymmetryModeListModel* symmetryModes READ symmetryModes CONSTANT)
    Q_PROPERTY(edi_app::DistortionModeListModel* displaciveModes READ displaciveModes CONSTANT)
    Q_PROPERTY(edi_app::DistortionModeListModel* occupancyModes READ occupancyModes CONSTANT)
    Q_PROPERTY(edi_app::DistortionModeListModel* strainModes READ strainModes CONSTANT)
    Q_PROPERTY(edi_app::ScatteringLengthListModel* scatteringLengths READ scatteringLengths CONSTANT)
    Q_PROPERTY(edi_app::CategoryListModel* categories READ categories CONSTANT)
    Q_PROPERTY(edi_app::BlockText* text READ text CONSTANT)
    // The magnetic space group as the file names it (`_space_group_magn`, by item name); and the parent group
    // (`_parent_space_group`: name, number, transform), with `differs` when it is not the space group itself (edi
    // ADR-0078).
    Q_PROPERTY(edi_app::MagneticGroupView magneticGroup READ magneticGroup NOTIFY magneticGroupChanged)
    // The 1651 magnetic space groups of crysta's table, as "BNS number  BNS symbol", for the group's selector; and
    // why the last choice was refused, empty when it was taken.
    Q_PROPERTY(QStringList magneticGroupNames READ magneticGroupNames CONSTANT)
    // The table's BNS numbers and BNS names, index for index with magneticGroupNames: the two linked fields.
    Q_PROPERTY(QStringList magneticGroupNumbersBns READ magneticGroupNumbersBns CONSTANT)
    Q_PROPERTY(QStringList magneticGroupNamesBns READ magneticGroupNamesBns CONSTANT)
    Q_PROPERTY(QString magneticGroupRefusal READ magneticGroupRefusal NOTIFY magneticGroupRefusalChanged)
    Q_PROPERTY(edi_app::ParentGroupView parentGroup READ parentGroup NOTIFY parentGroupChanged)
    // Whether any site carries a moment.
    Q_PROPERTY(bool magnetic READ magnetic NOTIFY magneticChanged)
    // Mode-based (a symmetry-mode family whose amplitudes are fitted) or atom-based: the Structures table's Type.
    Q_PROPERTY(bool modeBased READ modeBased NOTIFY modeBasedChanged)
    // The symmetry-mode families chosen in the Symmetry modes popup (displ, occ, strain, mag; empty: none), saved as
    // `_edi_structure.mode_families`. Only the choice: the modes themselves come later (the owner, 2026-12-08).
    Q_PROPERTY(QStringList modeFamilies READ modeFamilies NOTIFY modeFamiliesChanged)
    // The propagation vector a Magnetic structure without one has from its magnetic group: k = 0,0,0 for a group in
    // its parent's cell (types I-III, table-resolved); empty when the file gives vectors or none can be derived.
    Q_PROPERTY(QString derivedPropagationVector READ derivedPropagationVector NOTIFY derivedPropagationVectorChanged)
    // Why the group gives no k, when a magnetic structure has no vectors and none is derived.
    Q_PROPERTY(QString propagationNotDerived READ propagationNotDerived NOTIFY propagationNotDerivedChanged)
    Q_PROPERTY(QStringList magneticSettings READ magneticSettings NOTIFY magneticSettingsChanged)
    // Whether the structure's setting is one of the list; a file's other setting (another origin, type IV) is shown as
    // written.
    Q_PROPERTY(bool magneticSettingTabulated READ magneticSettingTabulated NOTIFY magneticSettingTabulatedChanged)
    // The types a site may take for the probes of the experiments linking the structure (edi::atom_types).
    Q_PROPERTY(QStringList atomTypes READ atomTypes NOTIFY atomTypesChanged)
    // The bond cutoffs (`_geom`): a bond is drawn between two sites at least the minimum distance apart and at most
    // their covalent radii plus the increment; each is crysta's default until set. And the bonds crysta computed with
    // them (`_geom_bond`), each {"site1", "site2", "symmetry1", "symmetry2", "distance"}
    // (the symmetry codes in CIF form, 1_555), empty until the geometry is current.
    Q_PROPERTY(double minBondDistance READ minBondDistance WRITE setMinBondDistance NOTIFY minBondDistanceChanged)
    Q_PROPERTY(double bondDistanceIncrement READ bondDistanceIncrement WRITE setBondDistanceIncrement NOTIFY bondDistanceIncrementChanged)
    Q_PROPERTY(QVariantList bonds READ bonds NOTIFY bondsChanged)
    // Imported rotational modes, read-only (decision record 2026-12-04: crysta has no rigid-unit model to fit them):
    // Each row carries the number, ISODISTORT label and amplitude text from the file.
    Q_PROPERTY(edi_app::RotationalModeListModel* rotationalModes READ rotationalModes CONSTANT)
    // How the structure's intensities are calculated (edi ADR-0114): crysta's token, `rietveld`, `le_bail` or
    // `pawley`; the methods crysta offers it, Rietveld first, and its own method after them when crysta no longer
    // offers it; crysta's reason when it offers Rietveld alone (a link to a single crystal or a total-scattering
    // experiment), else empty; why the last switch was refused, else empty; and
    // whether the method takes the intensities from the pattern (Le Bail or Pawley).
    Q_PROPERTY(QString calcMethod READ calcMethod NOTIFY calcMethodChanged)
    Q_PROPERTY(edi_app::OptionListModel* calcMethodOptions READ calcMethodOptions CONSTANT)
    // The type dialogs' selectors: Model (atom, mode) and Structure (crystal, magnetic), with the current tokens.
    Q_PROPERTY(edi_app::OptionListModel* kindOptions READ kindOptions CONSTANT)
    Q_PROPERTY(QString calcMethodReason READ calcMethodReason NOTIFY calcMethodReasonChanged)
    Q_PROPERTY(QString calcMethodRefusal READ calcMethodRefusal NOTIFY calcMethodRefusalChanged)
    Q_PROPERTY(bool extractsIntensities READ extractsIntensities NOTIFY extractsIntensitiesChanged)

   public:
    StructureViewModel(const SavedFile& saved, edi::Structure& structure, ProjectEditor& editor,
                       ParameterRegistry& registry, QObject* parent);
    QString name() const { return name_; }
    void setName(const QString& name);
    SpaceGroupViewModel* spaceGroup() const { return space_group_; }
    CellViewModel* cell() const { return cell_; }
    AtomSiteListModel* atomSites() const { return atom_sites_; }
    AtomSiteAdpListModel* atomSiteAdps() const { return atom_site_adps_; }
    AtomSiteMomentListModel* atomSiteMoments() const { return atom_site_moments_; }
    MagneticFormFactorListModel* magneticFormFactors() const { return magnetic_form_factors_; }
    PropagationVectorListModel* propagationVectors() const { return propagation_vectors_; }
    SymmetryModeListModel* symmetryModes() const { return symmetry_modes_; }
    DistortionModeListModel* displaciveModes() const { return displacive_modes_; }
    DistortionModeListModel* occupancyModes() const { return occupancy_modes_; }
    DistortionModeListModel* strainModes() const { return strain_modes_; }
    // Describe the structure by its `type` modes (`displacive`, `occupancy`, `strain`), decomposed from `parent`
    // when one is given, or back to atom-based. Returns why it was refused, or an empty text.
    Q_INVOKABLE QString setModeBased(const QString& type, bool modeBased, edi_app::StructureViewModel* parent = nullptr);
    // Whether the structure holds modes of `type`.
    Q_INVOKABLE bool hasModes(const QString& type) const;
    QStringList modeFamilies() const;
    // Replace the families, one Undo step: "" or why they are refused (an unknown family, mag on a crystal).
    Q_INVOKABLE QString setModeFamilies(const QStringList& families);
    // The structure a Mode-based type was decomposed from in this session, or empty for the parent record.
    Q_INVOKABLE QString modeParent(const QString& type) const { return mode_parents_.value(type); }
    ScatteringLengthListModel* scatteringLengths() const { return scattering_lengths_; }
    CategoryListModel* categories() const { return categories_; }
    BlockText* text() const { return text_; }
    MagneticGroupView magneticGroup() const;
    ParentGroupView parentGroup() const;
    static QStringList magneticGroupNames();
    static QStringList magneticGroupNumbersBns();
    static QStringList magneticGroupNamesBns();
    // Crystal or Magnetic (edi ADR-0078): Magnetic takes the grey group of the space group, Crystal the family space
    // group with the moments dropped (the page asks first). A refusal is kept in magneticGroupRefusal.
    Q_INVOKABLE bool setMagnetic(bool magnetic);
    // The Setting list (the owner, 2026-11-19): the tabulated settings of the group's own space group as transforms
    // from the BNS standard, a,b,c;0,0,0 first; choosing one sets the BNS table group's operations in it.
    QStringList magneticSettings() const;
    bool magneticSettingTabulated() const;
    Q_INVOKABLE bool chooseMagneticSetting(int index);
    QString magneticGroupRefusal() const { return magnetic_group_refusal_; }
    // Takes table group `index` of magneticGroupNames: its operators replace the structure's when crysta's rule
    // admits them with the cell and the propagation vectors, else nothing changes and the refusal is kept.
    Q_INVOKABLE bool setMagneticGroup(int index);
    bool magnetic() const;
    bool modeBased() const;
    QString derivedPropagationVector() const;
    QString propagationNotDerived() const;
    QStringList atomTypes() const { return atom_types_; }
    // The text typed in a site's Type list, trimmed, when `offered` (the list) does not hold it and the structure
    // computes with it (edi::atom_type_computes): an isotope such as 13C with X-rays, which Enter then takes, as
    // the Text tab takes it (the owner, 2026-11-25). Empty for any other text.
    Q_INVOKABLE QString typedAtomType(const QString& text, const QStringList& offered) const;
    double minBondDistance() const;
    void setMinBondDistance(double distance);
    double bondDistanceIncrement() const;
    void setBondDistanceIncrement(double increment);
    QVariantList bonds() const;
    RotationalModeListModel* rotationalModes() const { return rotational_modes_; }
    QString calcMethod() const { return calc_method_; }
    OptionListModel* calcMethodOptions() const { return calc_method_options_; }
    OptionListModel* kindOptions() const { return kind_options_; }
    QString calcMethodReason() const { return calc_method_reason_; }
    QString calcMethodRefusal() const { return calc_method_refusal_; }
    bool extractsIntensities() const { return calc_method_ != QLatin1String("rietveld"); }
    // Switches the method through the core (edi::Edit::calc_method): back on Rietveld the structure's links take
    // crysta's scale starts in the same undo step, and a link without one is said in Messages. A refusal is kept in
    // calcMethodRefusal.
    Q_INVOKABLE bool setCalcMethod(const QString& token);
    const edi::Structure* structure() const { return &structure_; }
    void sync();
    // ADR-0022: the structure's immutable scene source, captured on this (the owner) thread when the
    // view-model is created and in the publication hook, and nowhere else. Between an admitted edit that
    // stales the geometry and its publication, the source is marked not current.
    const edi::SceneSource& sceneSource() const { return scene_source_; }
    void captureScene();
    void markSceneStale();

   signals:
    void nameChanged();
    void modeBasedChanged();
    void modeFamiliesChanged();
    void magneticChanged();
    void derivedPropagationVectorChanged();
    void propagationNotDerivedChanged();
    void magneticSettingsChanged();
    void magneticSettingTabulatedChanged();
    void atomTypesChanged();
    void minBondDistanceChanged();
    void bondDistanceIncrementChanged();
    void bondsChanged();
    void magneticGroupChanged();
    void magneticGroupRefusalChanged();
    void parentGroupChanged();
    void sceneSourceChanged();
    void sceneWentStale();
    void calcMethodChanged();
    void extractsIntensitiesChanged();
    void calcMethodReasonChanged();
    void calcMethodRefusalChanged();

   private:
    void syncAtomTypes();
    void syncCalcMethod();

    edi::Structure& structure_;
    edi::SceneSource scene_source_;
    QStringList atom_types_;
    ProjectEditor& editor_;
    QString name_;
    SpaceGroupViewModel* space_group_;
    CellViewModel* cell_;
    AtomSiteListModel* atom_sites_;
    AtomSiteAdpListModel* atom_site_adps_;
    AtomSiteMomentListModel* atom_site_moments_;
    MagneticFormFactorListModel* magnetic_form_factors_;
    PropagationVectorListModel* propagation_vectors_;
    SymmetryModeListModel* symmetry_modes_;
    DistortionModeListModel* displacive_modes_;
    DistortionModeListModel* occupancy_modes_;
    DistortionModeListModel* strain_modes_;
    RotationalModeListModel* rotational_modes_;
    QHash<QString, QString> mode_parents_;
    ScatteringLengthListModel* scattering_lengths_;
    CategoryListModel* categories_;
    BlockText* text_;
    QString magnetic_group_refusal_;
    OptionListModel* calc_method_options_;
    OptionListModel* kind_options_ = nullptr;
    QString calc_method_ = QStringLiteral("rietveld");
    QString calc_method_reason_;
    QString calc_method_refusal_;
    QStringList calc_method_tokens_;
};

}  // namespace edi_app

#endif  // EDI_APP_STRUCTURE_VIEW_MODEL_HPP
