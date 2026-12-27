// SPDX-License-Identifier: BSD-3-Clause
#include "experiment_view_model.hpp"
#include "background.hpp"
#include "project_view_model.hpp"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMetaMethod>
#include <QPointer>
#include <QScopeGuard>
#include <string_view>

#include <QStringList>

#include <algorithm>
#include <cstdint>
#include <stdexcept>
#include <cmath>
#include <limits>
#include <numbers>
#include <array>
#include <exception>
#include <filesystem>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

#include "edi/background_estimate.hpp"
#include "edi/categories.hpp"
#include "edi/display.hpp"
#include "edi/instrument_file.hpp"
#include "edi/io.hpp"
#include "edi/selectors.hpp"
#include "parameter_item.hpp"
#include "parameter_registry.hpp"
#include "pattern_chart_controller.hpp"
#include "project_editor.hpp"
#include "web_files.hpp"

namespace edi_app {

namespace {

// The values a selector of `uid` takes, in the dictionary's order.
std::vector<std::string> option_tokens(const std::string& uid) {
    std::vector<std::string> tokens;
    for (const edi::DisplayOption& option : edi::options(uid)) {
        tokens.push_back(option.token);
    }
    return tokens;
}

QStringList to_qt(const std::vector<std::string>& tokens) {
    QStringList out;
    for (const std::string& token : tokens) out.append(QString::fromStdString(token));
    return out;
}

// A peak field's family, its sidebar row (edi ADR-0017 §5): 0 the pulse shape (α₀ α₁ β₀ and β₁ or κ), 1 the
// widths, Gaussian then Lorentzian (CW U V W X Y Z, TOF σ₀² σ₁² σ₂² γ₀ γ₁ γ₂, each on one row), 3 the pseudo-Voigt
// mixing and any other; 2 is left empty.
int peak_family(const std::string& name) {
    const auto starts = [&name](const char* prefix) { return name.rfind(prefix, 0) == 0; };
    if (starts("rise_") || starts("decay_") || starts("storage_")) {
        return 0;
    }
    if (starts("broad_gauss_") || starts("broad_lorentz_")) {
        return 1;
    }
    return 3;
}

// The instrument fields in the sidebar's order (display only; the file and the parameter paths keep the
// core's): the wavelengths first, then the corrections, so an X-ray CW group reads Wavelength, Wavelength 2,
// Intensity ratio 2/1 on one row and 2θ offset, Polarization coefficient, Monochromator 2θ on the next.
std::vector<edi::CategoryField> instrument_display_order(std::vector<edi::CategoryField> fields) {
    static constexpr const char* order[] = {"setup_wavelength",
                                            "setup_wavelength_2",
                                            "setup_wavelength_2_to_1_ratio",
                                            "calib_twotheta_offset",
                                            "setup_polarization_coefficient",
                                            "setup_monochromator_twotheta"};
    const auto rank = [](const std::string& name) {
        const auto* found = std::find(std::begin(order), std::end(order), name);
        return static_cast<int>(found - std::begin(order));
    };
    std::stable_sort(fields.begin(), fields.end(), [&rank](const edi::CategoryField& a, const edi::CategoryField& b) {
        return rank(a.name) < rank(b.name);
    });
    return fields;
}

// The facilities and instruments the selectors offer (the owner, 2026-10-27): every instrument of edi's and
// diffraction-lib's examples, and common laboratory diffractometers, each with the sample form it measures.
struct KnownInstrument {
    const char* facility;
    const char* name;
    bool single_crystal;
};
constexpr std::array<KnownInstrument, 28> kKnownInstruments{{
    {"PSI", "HRPT", false},
    {"ILL", "D1A", false},
    {"ILL", "D20", false},
    {"ISIS", "PEARL", false},
    {"ISIS", "POLARIS", false},
    {"ISIS", "WISH", false},
    {"ANSTO", "ECHIDNA", false},
    {"MLZ", "SPODI", false},
    {"MLZ", "HEiDi", true},
    {"J-PARC", "SENJU", true},
    {"LLB", "5C2", true},
    {"ESS", "BEER", false},
    {"ESS", "DREAM", false},
    {"Argonne", "SEPD", false},
    {"SNS", "NOMAD", false},
    {"ESRF", "BM01", false},
    {"PETRA III", "P02.1", false},
    {"Laboratory", "Bruker D8 Advance", false},
    {"Laboratory", "Bruker D2 Phaser", false},
    {"Laboratory", "Malvern Panalytical Empyrean", false},
    {"Laboratory", "Malvern Panalytical X'Pert3 Powder", false},
    {"Laboratory", "Malvern Panalytical Aeris", false},
    {"Laboratory", "Rigaku SmartLab", false},
    {"Laboratory", "Rigaku MiniFlex", false},
    {"Laboratory", "STOE STADI P", false},
    {"Laboratory", "Bruker D8 Venture", true},
    {"Laboratory", "Rigaku XtaLAB Synergy", true},
    {"Laboratory", "STOE IPDS", true},
}};

// A selector's options: "Not specified" (the empty token) first, then `names`, and `held` too when the file states a
// name the list does not have, so the selector shows it.
void set_description_options(OptionListModel* options, std::vector<std::string> names, const std::string& held) {
    if (!held.empty() && std::find(names.begin(), names.end(), held) == names.end()) {
        names.push_back(held);
    }
    std::vector<std::string> tokens{""};
    std::vector<std::string> labels{QObject::tr("Not specified").toStdString()};
    for (const std::string& name : names) {
        tokens.push_back(name);
        labels.push_back(name);
    }
    options->setOptions(tokens, "", labels);
}
QString shown_model(const std::string& model, const edi::Parameter& gauss, const edi::Parameter& lorentz) {
    return QString::fromStdString(edi::reads_as_isotropic(model, gauss, lorentz) ? "isotropic" : model);
}

// The size model shown: None for a phase with no size, else its model (Isotropic when only the terms are set).
QString shown_size_model(const edi::SampleBroadening* row) {
    return row ? shown_model(row->size_model.value(), row->broad_gauss_size, row->broad_lorentz_size)
               : QStringLiteral("none");
}

// A Uniaxial's axis as the Shape axis cell writes it: [001], or [1 -1 0] when an index is not one digit.
QString axis_text(const edi::SampleBroadening& row) {
    const std::array<int, 3> axis{row.axis_h.get(), row.axis_k.get(), row.axis_l.get()};
    const bool digits = std::all_of(axis.begin(), axis.end(), [](int index) { return index >= 0 && index <= 9; });
    return digits ? QStringLiteral("[%1%2%3]").arg(axis[0]).arg(axis[1]).arg(axis[2])
                  : QStringLiteral("[%1 %2 %3]").arg(axis[0]).arg(axis[1]).arg(axis[2]);
}

// A size or strain coefficient's title and units, by its model, the law an import set and its basis label: GSAS-II's
// uniaxial sizes in µm and an ellipsoid's inverse-squared tensor in µm⁻²; the harmonic and platelet or needle sums an
// integral breadth in 10⁻³ Å⁻¹ (FullProf's), FullProf's quadratic form times d²; Stephens's sum in 10⁻¹² Å⁻⁴
// (GSAS-II's microstrain).
std::pair<QString, QString> coefficient_label(const std::string& model, const std::string& basis,
                                              const std::string& label) {
    // Symbols, as the instrument's and the other coefficients' (owner records, 2026-12-06).
    static const QHash<QString, QString> sizes{{QStringLiteral("D"), QStringLiteral("D")},
                                              {QStringLiteral("D_perp"), QStringLiteral("D⊥")},
                                              {QStringLiteral("D_par"), QStringLiteral("D‖")}};
    const QString name = QString::fromStdString(label);
    if (model == "ellipsoid" && basis == "quadratic_hkl") return {name, QStringLiteral("10⁻³ Å⁻³")};
    if (model == "uniaxial" && basis != "spheroid") return {name, QStringLiteral("10⁻³ Å⁻¹")};
    if (model == "ellipsoid" || model == "uniaxial") {
        if (sizes.contains(name)) return {sizes.value(name), QStringLiteral("µm")};
        if (name.size() == 3 && name.startsWith(QLatin1Char('S'))) {
            const QString subscripts = QStringLiteral("₀₁₂₃");
            return {QStringLiteral("S") + subscripts.at(name.at(1).digitValue()) + subscripts.at(name.at(2).digitValue()),
                    QStringLiteral("µm⁻²")};
        }
    }
    if (model == "harmonic") return {name, QStringLiteral("10⁻³ Å⁻¹")};
    if (model == "stephens") {
        // Stephens's S_hkl with its indices as subscripts (S₄₀₀), as the ellipsoid's S₁₁.
        QString shown = name;
        static const QString digits = QStringLiteral("₀₁₂₃₄₅₆₇₈₉");
        if (shown.size() > 1 && shown.startsWith(QLatin1Char('S')) &&
            std::all_of(shown.cbegin() + 1, shown.cend(), [](QChar c) { return c.isDigit(); })) {
            for (qsizetype i = 1; i < shown.size(); ++i) shown[i] = digits.at(shown.at(i).digitValue());
        }
        return {shown, QStringLiteral("10⁻¹² Å⁻⁴")};
    }
    return {name, QString()};
}

// A phase's row in a per-phase loop, by the structure name as written.
template <class Rows>
auto row_named(const Rows& rows, const std::string& phase) -> decltype(rows.begin()->get()) {
    for (const auto& row : rows) {
        if (row->structure_id.value() == phase) return row.get();
    }
    return nullptr;
}

// A phase's size or strain coefficients as fields, each named by its basis label. Size and strain coefficients are
// two types with the same members.
template <class Rows>
void add_coefficient_fields(std::vector<edi::CategoryField>& fields, const Rows& rows, const std::string& phase) {
    for (const auto& row : rows) {
        if (row->structure_id.value() == phase) fields.push_back({row->label.value(), &row->value, true});
    }
}

// A crystallite's platelet or needle: flat when its shortest length is under half the next, long when the longest is
// over twice the next. `count` is how many lengths its shape has.
QString length_hint(const edi::MicrostructureShape& shape, int count) {
    std::array<double, 3> lengths{shape.length_1.value.get(), shape.length_2.value.get(), shape.length_3.value.get()};
    if (count == 1) lengths = {lengths[0], lengths[0], lengths[0]};
    if (count == 2) lengths[1] = lengths[0];
    std::sort(lengths.begin(), lengths.end());
    if (lengths[0] > 0. && lengths[0] < 0.5 * lengths[1]) return QStringLiteral("platelet");
    if (lengths[1] > 0. && lengths[2] > 2. * lengths[1]) return QStringLiteral("needle");
    return {};
}

}  // namespace

ExperimentViewModel::ExperimentViewModel(const SavedFile& saved, edi::Project& project, std::shared_ptr<edi::ExperimentBase> held,
                                         ProjectEditor& editor, ParameterRegistry& registry, QObject* parent)
    : QObject(parent),
      project_(project),
      held_(std::move(held)),
      experiment_(*held_),
      made_for_(experiment_.experiment_type),
      editor_(editor),
      peak_table_rows_(new PeakTableListModel(experiment_, this)),
      registry_(registry),
      sample_form_options_(new OptionListModel(this)),
      beam_mode_options_(new OptionListModel(this)),
      radiation_probe_options_(new OptionListModel(this)),
      scattering_type_options_(new OptionListModel(this)),
      dimensionality_options_(new OptionListModel(this)),
      polarisation_options_(new OptionListModel(this)),
      peak_type_options_(new OptionListModel(this)),
      width_model_options_(new OptionListModel(this)),
      broadening_phase_options_(new OptionListModel(this)),
      size_model_options_(new OptionListModel(this)),
      strain_model_options_(new OptionListModel(this)),
      crystallite_shape_options_(new OptionListModel(this)),
      shape_axis_options_(new OptionListModel(this)),
      axial_form_options_(new OptionListModel(this)),
      absorption_type_options_(new OptionListModel(this)),
      surface_roughness_type_options_(new OptionListModel(this)),
      facility_options_(new OptionListModel(this)),
      instrument_options_(new OptionListModel(this)),
      extinction_type_options_(new OptionListModel(this)),
      mosaic_distribution_options_(new OptionListModel(this)),
      reflns_threshold_basis_options_(new OptionListModel(this)),
      reflns_merge_options_(new OptionListModel(this)),
      reflns_absences_options_(new OptionListModel(this)),
      excluded_region_axis_options_(new OptionListModel(this)),
      background_type_options_(new OptionListModel(this)),
      background_estimate_methods_(new OptionListModel(this)),
      background_estimate_modes_(new OptionListModel(this)),
      background_estimate_models_(new OptionListModel(this)),
      categories_(new CategoryListModel(this)),
      instrument_(new ParameterListModel([this] { return instrument_display_order(category("instrument").fields); },
                                          registry, this)),
      peak_(new ParameterListModel([this] { return category("instrument_profile").fields; }, registry, this)),
      peak_asymmetry_(new ParameterListModel([this] { return category("instrument_profile").asymmetry; }, registry, this)),
      absorption_(new ParameterListModel([this] { return category("absorption").fields; }, registry, this)),
      surface_roughness_(new ParameterListModel([this] { return edi::surface_roughness_category(experiment_).fields; }, registry, this)),
      extinction_(new ParameterListModel([this] { return category("extinction").fields; }, registry, this)),
      background_(new BackgroundListModel(experiment_, editor, registry, this)),
      background_terms_(new BackgroundTermListModel(experiment_, editor, registry, this)),
      excluded_regions_(new ExcludedRegionListModel(experiment_, editor, this)),
      reflections_(new ReflectionListModel(experiment_, this)),
      single_crystal_reflections_(new SingleCrystalReflectionModel(experiment_, project, this)),
      preferred_orientation_(new PrefOrientListModel(project, experiment_, editor, registry, this)),
      linked_structures_(new LinkedStructureListModel(project, experiment_, editor, registry, this)),
      magnetic_reflections_(new MagneticReflectionListModel(project, experiment_, editor, this)),
      scattering_source_(new ScatteringSourceViewModel(experiment_, editor, this)),
      measured_range_(new RangeViewModel(experiment_, this)),
      pattern_(new PatternModel(experiment_, this)),
      // The file the block is saved in, its experiment's when it shares one (ADR-0134); the categories found are its
      // own block's.
      text_(new BlockText([saved, &project, &experiment = experiment_] { return saved(edi::experiment_file(project, experiment.name)); }, this,
                          [&project, &experiment = experiment_] { return edi::experiment_file(project, experiment.name); },
                          [&project, &experiment = experiment_](const std::string& block) {
                              // A sibling bank keeps its own fixed categories: a measured bank's type stays fixed
                              // whichever bank is selected.
                              const std::string key = edi::KeyTraits<edi::BraggPdExperiment>::canonical(block);
                              for (const auto& bank : project.experiments)
                                  if (!block.empty() && edi::KeyTraits<edi::BraggPdExperiment>::canonical(bank->name.value()) == key)
                                      return edi::fixed_categories(*bank);
                              return edi::fixed_categories(experiment);
                          },
                          [saved, &project, &experiment = experiment_] { return edi::block_section(saved.discovered(edi::experiment_file(project, experiment.name)), experiment.name); })) {
    // A dataset saved with others in one file finds and edits its generated categories in its own block.
    text_->setBlock([&experiment = experiment_] { return std::string(experiment.name.value()); });
    capturePattern();  // the measured data shows before the first calculation is published
    // The options follow the experiment's type, which is read-only, so they are set once.
    const edi::BeamModeEnum mode = experiment_.effective_beam_mode();
    for (const auto& [options, uid] : {std::pair{sample_form_options_, "experiment_type.sample_form"},
                                       std::pair{beam_mode_options_, "experiment_type.beam_mode"},
                                       std::pair{radiation_probe_options_, "experiment_type.radiation_probe"},
                                       std::pair{scattering_type_options_, "experiment_type.scattering_type"},
                                       std::pair{dimensionality_options_, "experiment_type.dimensionality"},
                                       std::pair{polarisation_options_, "experiment_type.polarisation"}}) {
        options->setItemOptions(uid, option_tokens(uid));
    }
    // An option of one type axis is offered only where some type crysta computes combines it with the other three
    // axes' current choices; the rest show greyed (the owner, 2026-11-16).
    {
        const std::vector<edi::ExperimentTypeTokens> supported = edi::supported_experiment_types();
        const edi::ExperimentTypeTokens current{sampleFormToken().toStdString(), beamModeToken().toStdString(),
                                                radiationProbeToken().toStdString(),
                                                scatteringTypeToken().toStdString()};
        using Axis = std::string edi::ExperimentTypeTokens::*;
        const std::pair<OptionListModel*, Axis> axes[] = {
            {sample_form_options_, &edi::ExperimentTypeTokens::sample_form},
            {beam_mode_options_, &edi::ExperimentTypeTokens::beam_mode},
            {radiation_probe_options_, &edi::ExperimentTypeTokens::radiation_probe},
            {scattering_type_options_, &edi::ExperimentTypeTokens::scattering_type}};
        for (const auto& [options, axis] : axes) {
            QStringList disabled;
            for (int row = 0; row < options->count(); ++row) {
                edi::ExperimentTypeTokens wanted = current;
                wanted.*axis = options->tokenAt(row).toStdString();
                const bool allowed = std::any_of(supported.begin(), supported.end(), [&wanted](const auto& type) {
                    return type.sample_form == wanted.sample_form && type.beam_mode == wanted.beam_mode &&
                           type.radiation_probe == wanted.radiation_probe &&
                           type.scattering_type == wanted.scattering_type;
                });
                if (!allowed) {
                    disabled.append(options->tokenAt(row));
                }
            }
            options->setDisabledTokens(disabled);
        }
    }
    peak_type_options_->setItemOptions("peak_profile.function", edi::supported_peak_profiles(mode), edi::default_peak_profile(mode));
    width_model_options_->setItemOptions("peak_profile.width_model", option_tokens("peak_profile.width_model"));
    absorption_type_options_->setItemOptions("absorption.type", edi::supported_absorption_families(mode));
    surface_roughness_type_options_->setItemOptions("surface_roughness.type", edi::surface_roughness_tokens(), "none");
    extinction_type_options_->setOptions(edi::extinction_type_tokens(), "none", edi::extinction_type_choice_labels());
    mosaic_distribution_options_->setOptions(edi::mosaic_distribution_tokens(), "gaussian",
                                             edi::mosaic_distribution_labels());
    reflns_merge_options_->setItemOptions("reflns.merge", edi::reflns_merge_tokens(), "none");
    reflns_absences_options_->setItemOptions("reflns.absences", edi::reflns_absences_tokens(), "include");
    excluded_region_axis_options_->setItemOptions("excluded_region.axis", edi::excluded_region_axis_tokens(), "d_spacing");
    reflns_threshold_basis_options_->setOptions(edi::reflns_threshold_basis_tokens(), "intensity",
                                                edi::reflns_threshold_basis_labels());
    background_type_options_->setItemOptions("background.type", edi::supported_background_types());
    sync_description();
    background_estimate_methods_->setItemOptions("background_estimate.method", edi::background_estimator_methods());
    background_estimate_modes_->setItemOptions("background_estimate.mode", option_tokens("background_estimate.mode"));
    background_estimate_models_->setItemOptions("background_estimate.use_model",
                                                option_tokens("background_estimate.use_model"));
    for (int family = 0; family < 4; ++family) {
        peak_families_[family] = new ParameterListModel(
            [this, family] {
                // TCH's X and Y are instrument terms, shown with U V W; a phase's own Lorentzian size
                // and strain are its Isotropic models in Peak profile · Microstructure.
                std::vector<edi::CategoryField> fields = category(family == 3 ? "peak_profile" : "instrument_profile").fields;
                fields.erase(std::remove_if(fields.begin(), fields.end(),
                                            [family](const edi::CategoryField& field) {
                                                return peak_family(field.name) != family;
                                            }),
                             fields.end());
                return fields;
            },
            registry, this);
    }
    namespace names = edi::microstructure;
    size_model_options_->setItemOptions(names::label("size_model"), option_tokens(names::label("size_model")), "none");
    strain_model_options_->setItemOptions(names::label("strain_model"), option_tokens(names::label("strain_model")),
                                          "none");
    crystallite_shape_options_->setItemOptions(names::label("shape"), option_tokens(names::label("shape")),
                                               "ellipsoid");
    shape_axis_options_->setItemOptions(names::label("shape_axis"), option_tokens(names::label("shape_axis")), "c");
    axial_form_options_->setItemOptions(names::label("size_axial_form"), option_tokens(names::label("size_axial_form")),
                                        "platelet");
    // The shown phase's fields as the categories list them (ADR-0129: those its models read), a shape's lengths
    // and angles only those its Laue class has, and its size and strain coefficients each named by its basis label.
    const auto row_fields = [this](const std::string& id, const void* row, std::size_t size, const auto& kept) {
        std::vector<edi::CategoryField> fields;
        if (row == nullptr) return fields;
        const auto* begin = static_cast<const char*>(row);
        const edi::Category described = category(id.c_str());
        for (const edi::CategoryField& field : described.fields) {
            const auto* at = reinterpret_cast<const char*>(field.parameter);
            if (at >= begin && at < begin + size && (kept(field.name) || field.parameter->free.get())) {
                fields.push_back(field);
            }
        }
        return fields;
    };
    shape_fields_ = new ParameterListModel(
        [this, row_fields] {
            const edi::MicrostructureShape* row = shape_row();
            std::array<int, 2> counts{3, 3};
            for (const auto& candidate : project_.structures) {
                if (row == nullptr || QString::fromStdString(candidate->name) != broadening_phase_) continue;
                try {
                    counts = edi::crystallite_shape_fields(*candidate, row->shape.value());
                } catch (const std::invalid_argument&) {  // NOLINT(bugprone-empty-catch) — the calculation names it
                }
            }
            const auto kept = [&counts](const std::string& name) {
                return edi::crystallite_shape_field_independent(counts, name);
            };
            return row_fields(std::string(names::kShapeCategory), row, sizeof(edi::MicrostructureShape), kept);
        },
        registry, this);
    broadening_fields_ = new ParameterListModel(
        [this, row_fields] {
            return row_fields(std::string(names::kCategory), broadening_row(), sizeof(edi::SampleBroadening),
                              [](const std::string&) { return true; });
        },
        registry, this);
    const auto coefficients = [this](auto member) {
        return [this, member] {
            std::vector<edi::CategoryField> fields;
            add_coefficient_fields(fields, experiment_.*member, broadening_phase_.toStdString());
            return fields;
        };
    };
    size_coefficients_ = new ParameterListModel(coefficients(&edi::ExperimentBase::size_coefficients), registry, this);
    strain_coefficients_ =
        new ParameterListModel(coefficients(&edi::ExperimentBase::strain_coefficients), registry, this);
    // The Microstructure section (owner, 2026-12-06): a table with one row per linked phase and its selectors (the
    // size and strain models, and while a phase needs them its shape, the shape's axis and the model's form), then
    // per phase a Size line and a Strain line with the fields its models read.
    microstructure_table_ = new MicrostructureTableModel(
        [this] {
            std::vector<MicrostructureTableModel::Line> lines;
            for (const auto& link : experiment_.linked_structures) {
                const std::string phase = link->structure_id.value();
                const edi::SampleBroadening* row = phase_broadening(phase);
                MicrostructureTableModel::Line line{
                    link.get(), QString::fromStdString(phase), -1, {}, {}, link->enabled.get()};
                // The structure's colour, as Linked structures has it: its place among the project's structures.
                line.color = static_cast<int>(structure_keys(project_).indexOf(
                    QString::fromStdString(edi::datablock_key(link->structure_id, "structure"))));
                line.choices["size_model"] = shown_size_model(row);
                line.choices["strain_model"] =
                    row ? shown_model(row->strain_model.value(), row->broad_gauss_strain, row->broad_lorentz_strain)
                        : QStringLiteral("none");
                const edi::Structure* structure = structure_named(phase);
                const edi::MicrostructureShape* shape = phase_shape(phase);
                // The Form column, always shown (owner, 2026-12-06): a Crystallite shape's shape, a native Uniaxial's
                // platelet or needle, or the law an import set, read-only, when it is not the native one (how the model
                // reproduces its source, never a choice); "—" for a size model with no form. `form_item` names the
                // item the cell sets.
                const auto form = [&line](const char* item, const std::string& token, const QStringList& options,
                                          bool readonly) {
                    line.choices["form"] = QString::fromStdString(token);
                    line.choices["form_item"] = QString::fromLatin1(item);
                    line.choices["form_options"] = options;
                    line.choices["form_readonly"] = readonly;
                };
                line.choices["form"] = QString();
                line.choices["shape_axis"] = QString();  // shown as "—" where the model has no axis
                const std::string size_model = row != nullptr ? row->size_model.value() : std::string("none");
                if (size_model == "shape" && shape != nullptr && structure != nullptr) {
                    // Only the shapes the phase's Laue class has, each asked of crysta.
                    QStringList shapes;
                    int lengths = 3;
                    for (const std::string& token : option_tokens(edi::microstructure::label("shape"))) {
                        try {
                            const int fields = edi::crystallite_shape_fields(*structure, token)[0];
                            if (token == shape->shape.value()) lengths = fields;
                            shapes.append(QString::fromStdString(token));
                        } catch (const std::invalid_argument&) {  // NOLINT(bugprone-empty-catch) — not this class's shape
                        }
                    }
                    form("shape", shape->shape.value(), shapes, false);
                    line.choices["form_hint"] = length_hint(*shape, lengths);
                    if (shape->shape.value() == "cylinder" &&
                        edi::crystal_system_name(structure->space_group) == "orthorhombic") {
                        line.choices["shape_axis"] =
                            QString::fromStdString(shape->shape_axis.value().empty() ? "c" : shape->shape_axis.value());
                    }
                } else if (size_model == "uniaxial") {
                    form("size_axial_form", row->axial_form.value(), to_qt(option_tokens("microstructure.size_axial_form")), false);
                    // Its axis as [hkl] (owner, 2026-12-06): the current one or a common direction.
                    const QString axis = axis_text(*row);
                    QStringList axes{axis};
                    for (const char* common : {"[100]", "[010]", "[001]", "[110]", "[101]", "[011]", "[111]"}) {
                        if (!axes.contains(QLatin1String(common))) axes.append(QString::fromLatin1(common));
                    }
                    line.choices["shape_axis"] = axis;
                    line.choices["shape_axis_options"] = axes;
                    line.choices["shape_axis_typed"] = true;
                } else if (size_model == "ellipsoid" && row->ellipsoid_basis.value() != "reciprocal") {
                    form("size_ellipsoid_form", row->ellipsoid_basis.value(),
                         {QString::fromStdString(row->ellipsoid_basis.value())}, true);
                }
                lines.push_back(std::move(line));
            }
            return lines;
        },
        registry, this);
    sync();
}

edi::SampleBroadening* ExperimentViewModel::broadening_row() const {
    return row_named(experiment_.sample_broadening, broadening_phase_.toStdString());
}

edi::MicrostructureShape* ExperimentViewModel::shape_row() const {
    return row_named(experiment_.microstructure_shape, broadening_phase_.toStdString());
}

void ExperimentViewModel::setBroadeningPhase(const QString& structure) {
    if (structure == broadening_phase_) return;
    broadening_phase_ = structure;
    syncBroadening();
    emit broadeningPhaseChanged();
    emit sizeModelChanged();
    emit strainModelChanged();
    emit crystalliteShapeChanged();
    emit shapeAxisChanged();
    emit showsShapeAxisChanged();
    emit shapeHintChanged();
}

void ExperimentViewModel::selectBroadening(const char* item, const QString& token) {
    edi::Structure* structure = nullptr;
    for (const auto& candidate : project_.structures) {
        if (QString::fromStdString(candidate->name) == broadening_phase_) structure = candidate.get();
    }
    if (structure == nullptr) return;
    const std::string chosen = token.toStdString();
    const std::string name(item);
    edi::ExperimentBase& experiment = experiment_;
    const QPointer<ExperimentViewModel> self(this);
    const edi::Edit edit = name == "size_model"     ? edi::Edit::size_model(experiment, *structure, chosen)
                           : name == "strain_model" ? edi::Edit::strain_model(experiment, *structure, chosen)
                           : name == "shape"        ? edi::Edit::crystallite_shape(experiment, *structure, chosen)
                                                    : edi::Edit::sample_broadening(experiment, *structure, name, chosen);
    const QString refusal = editor_.apply(edit, true);
    if (self) setLastError(refusal);
}  // NOLINT(clang-analyzer-cplusplus.NewDeleteLeaks): the edit's std::function owns its lambda

// The phase list follows the links (the first linked structure until another is chosen), then the shown
// phase's models and fields.
void ExperimentViewModel::syncBroadening() {
    if (broadening_fields_ == nullptr) return;
    std::vector<std::string> phases;
    for (const auto& link : experiment_.linked_structures) phases.push_back(link->structure_id.value());
    broadening_phase_options_->setOptions(phases, phases.empty() ? std::string() : phases.front());
    if (std::find(phases.begin(), phases.end(), broadening_phase_.toStdString()) == phases.end()) {
        broadening_phase_ = phases.empty() ? QString() : QString::fromStdString(phases.front());
    }
    const edi::SampleBroadening* row = broadening_row();
    const auto shown = shown_model;
    size_model_ = shown_size_model(row);
    strain_model_ = row ? shown(row->strain_model.value(), row->broad_gauss_strain, row->broad_lorentz_strain)
                        : QStringLiteral("none");
    const edi::MicrostructureShape* shape_row = this->shape_row();
    crystallite_shape_ = shape_row ? QString::fromStdString(shape_row->shape.value()) : QStringLiteral("ellipsoid");
    const edi::Structure* structure = nullptr;
    for (const auto& candidate : project_.structures) {
        if (QString::fromStdString(candidate->name) == broadening_phase_) structure = candidate.get();
    }
    // Only the shapes the phase's Laue class has (a cubic phase has no cylinder), each asked of crysta.
    std::vector<std::string> shapes;
    std::array<int, 2> counts{3, 3};
    for (const std::string& shape : option_tokens(edi::microstructure::label("shape"))) {
        try {
            const std::array<int, 2> fields =
                structure != nullptr ? edi::crystallite_shape_fields(*structure, shape) : counts;
            shapes.push_back(shape);
            if (QString::fromStdString(shape) == crystallite_shape_) counts = fields;
        } catch (const std::invalid_argument&) {  // NOLINT(bugprone-empty-catch) — not this class's shape
        }
    }
    crystallite_shape_options_->setItemOptions(edi::microstructure::label("shape"), shapes, "ellipsoid");
    const bool shaped = size_model_ == QLatin1String("shape");
    shows_shape_axis_ = shaped && crystallite_shape_ == QLatin1String("cylinder") && structure != nullptr &&
                        edi::crystal_system_name(structure->space_group) == "orthorhombic";
    shape_axis_ = shape_row && !shape_row->shape_axis.value().empty()
                      ? QString::fromStdString(shape_row->shape_axis.value())
                      : QStringLiteral("c");
    shape_hint_ = shaped && shape_row != nullptr ? length_hint(*shape_row, counts[0]) : QString();
    shape_fields_->sync();
    broadening_fields_->sync();
    size_coefficients_->sync();
    strain_coefficients_->sync();
    if (microstructure_table_ != nullptr) {
        microstructure_table_->sync();
        syncMicrostructureLines();
    }
}

const edi::SampleBroadening* ExperimentViewModel::phase_broadening(const std::string& phase) const {
    return row_named(experiment_.sample_broadening, phase);
}

const edi::MicrostructureShape* ExperimentViewModel::phase_shape(const std::string& phase) const {
    return row_named(experiment_.microstructure_shape, phase);
}

const edi::Structure* ExperimentViewModel::structure_named(const std::string& phase) const {
    for (const auto& candidate : project_.structures) {
        if (candidate->name == phase) return candidate.get();
    }
    return nullptr;
}

// A phase's Size or Strain line: the isotropic terms of an Isotropic model, a shape's lengths and the angles its class
// has, or a coefficient model's terms by basis label and its Lorentzian fraction, with the isotropic size a Platelet or
// Needle reads beside its own term. Fields of the line's kind a free flag keeps are shown too, never the other kind's.
std::vector<edi::CategoryField> ExperimentViewModel::line_fields(const std::string& phase, const std::string& kind) const {
    std::vector<edi::CategoryField> fields;
    const edi::SampleBroadening* row = phase_broadening(phase);
    if (row == nullptr) return fields;
    const bool size = kind == "size";
    const QString model = size ? shown_size_model(row)
                               : shown_model(row->strain_model.value(), row->broad_gauss_strain, row->broad_lorentz_strain);
    // A microstructure row's fields belong to one kind each; a shape row's are all size.
    const auto of_kind = [size](const std::string& name) {
        return size ? name == "size_gauss" || name == "size_lorentz" || name == "size_mixing"
                    : name == "strain_gauss" || name == "strain_lorentz" || name == "strain_mixing";
    };
    const auto own = [&](const std::string& id, const void* start, std::size_t bytes, const auto& kept) {
        const auto* from = static_cast<const char*>(start);
        const bool whole_row = start != static_cast<const void*>(row);
        const edi::Category described = category(id.c_str());
        for (const edi::CategoryField& field : described.fields) {
            const auto* at = reinterpret_cast<const char*>(field.parameter);
            if (at >= from && at < from + bytes && (whole_row || of_kind(field.name)) &&
                (kept(field.name) || field.parameter->free.get())) {
                fields.push_back(field);
            }
        }
    };
    const std::string broadening(edi::microstructure::kCategory);
    if (model == QLatin1String("isotropic")) {
        own(broadening, row, sizeof(edi::SampleBroadening), [size](const std::string& name) {
            return size ? name == "size_gauss" || name == "size_lorentz"
                        : name == "strain_gauss" || name == "strain_lorentz";
        });
        return fields;
    }
    if (size && model == QLatin1String("shape")) {
        const edi::MicrostructureShape* shape = phase_shape(phase);
        const edi::Structure* structure = structure_named(phase);
        if (shape == nullptr) return fields;
        std::array<int, 2> counts{3, 3};
        try {
            if (structure != nullptr) counts = edi::crystallite_shape_fields(*structure, shape->shape.value());
        } catch (const std::invalid_argument&) {  // NOLINT(bugprone-empty-catch) — the calculation names it
        }
        own(std::string(edi::microstructure::kShapeCategory), shape, sizeof(edi::MicrostructureShape),
            [&counts](const std::string& name) { return edi::crystallite_shape_field_independent(counts, name); });
        return fields;
    }
    if (size) {
        add_coefficient_fields(fields, experiment_.size_coefficients, phase);
    } else {
        add_coefficient_fields(fields, experiment_.strain_coefficients, phase);
    }
    // A Platelet or Needle adds its term to the isotropic size, which keeps its say in the curve.
    const bool isotropic_too = size && edi::reads_isotropic_size(*row);
    own(broadening, row, sizeof(edi::SampleBroadening), [size, isotropic_too](const std::string& name) {
        return name == (size ? "size_mixing" : "strain_mixing") ||
               (isotropic_too && (name == "size_gauss" || name == "size_lorentz"));
    });
    return fields;
}

// The lines in table order; a phase's line model is kept while the line shows, so its fields keep their items.
void ExperimentViewModel::syncMicrostructureLines() {
    QList<MicrostructureLine> lines;
    std::map<std::pair<std::string, std::string>, ParameterListModel*> kept;
    for (const auto& link : experiment_.linked_structures) {
        const std::string phase = link->structure_id.value();
        const edi::SampleBroadening* row = phase_broadening(phase);
        if (row == nullptr) continue;
        for (const std::string kind : {"size", "strain"}) {
            const bool size = kind == "size";
            const QString model = size ? shown_size_model(row)
                                       : shown_model(row->strain_model.value(), row->broad_gauss_strain,
                                                     row->broad_lorentz_strain);
            if (model == QLatin1String("none")) continue;
            // A coefficient's title and units, which the dictionary gives no coefficient of its own.
            const std::string basis = !size                             ? std::string()
                                      : row->size_model.value() == "ellipsoid" ? row->ellipsoid_basis.value()
                                                                               : row->axial_form.value();
            const auto label = [this, &phase, &model, &basis](const auto& coefficients) {
                for (const auto& coefficient : coefficients) {
                    if (coefficient->structure_id.value() != phase) continue;
                    if (ParameterItem* item = registry_.find(&coefficient->value)) {
                        const auto [title, units] = coefficient_label(model.toStdString(), basis, coefficient->label.value());
                        item->setLabel(title, units);
                    }
                }
            };
            if (size) {
                label(experiment_.size_coefficients);
            } else {
                label(experiment_.strain_coefficients);
            }
            const auto key = std::pair{phase, kind};
            ParameterListModel* fields = nullptr;
            if (const auto held = line_fields_.find(key); held != line_fields_.end()) {
                fields = held->second;
                line_fields_.erase(held);
            } else {
                fields = new ParameterListModel([this, phase, kind] { return line_fields(phase, kind); }, registry_, this);
            }
            fields->sync();
            kept[key] = fields;
            lines.append(MicrostructureLine{QString::fromStdString(phase), QString::fromStdString(kind), fields});
        }
    }
    for (const auto& [key, unused] : line_fields_) {
        unused->deleteLater();
    }
    line_fields_ = std::move(kept);
    if (lines != microstructure_lines_) {
        microstructure_lines_ = std::move(lines);
        emit microstructureLinesChanged();
    }
}

QString ExperimentViewModel::selectMicrostructure(const QString& phase, const QString& item, const QString& token) {
    setBroadeningPhase(phase);
    const QByteArray name = item.toUtf8();
    selectBroadening(name.constData(), token);
    return lastError();
}

edi::Category ExperimentViewModel::category(const char* id) const {
    if (std::string(id) == "instrument") {
        // A time-of-flight single crystal has no instrument category (its wavelength band is shown instead).
        if (experiment_.reflections.has_value() &&
            experiment_.effective_beam_mode() == edi::BeamModeEnum::TIME_OF_FLIGHT) {
            return edi::Category{"instrument"};
        }
        return edi::instrument_category(experiment_);
    }
    if (std::string(id) == "extinction") {
        edi::Category extinction{"extinction"};
        edi::detail::add_optional(extinction.fields, "crystal_radius", experiment_.extinction.crystal_radius);
        edi::detail::add_optional(extinction.fields, "domain_radius", experiment_.extinction.domain_radius);
        edi::detail::add_optional(extinction.fields, "mosaic_spread", experiment_.extinction.mosaic_spread);
        edi::detail::add_optional(extinction.fields, "coefficient", experiment_.extinction.coefficient);
        edi::detail::add_optional(extinction.fields, "coefficient_11", experiment_.extinction.coefficient_11);
        edi::detail::add_optional(extinction.fields, "coefficient_22", experiment_.extinction.coefficient_22);
        edi::detail::add_optional(extinction.fields, "coefficient_33", experiment_.extinction.coefficient_33);
        edi::detail::add_optional(extinction.fields, "coefficient_12", experiment_.extinction.coefficient_12);
        edi::detail::add_optional(extinction.fields, "coefficient_13", experiment_.extinction.coefficient_13);
        edi::detail::add_optional(extinction.fields, "coefficient_23", experiment_.extinction.coefficient_23);
        return extinction;
    }
    if (std::string_view(id) == "peak_profile" || std::string_view(id) == "instrument_profile" ||
        std::string_view(id) == edi::microstructure::kCategory ||
        std::string_view(id) == edi::microstructure::kShapeCategory) {
        for (const edi::Category& each : edi::experiment_categories(experiment_)) {
            if (each.id == id) return each;
        }
        return edi::Category{id};
    }
    return edi::absorption_category(experiment_);
}

ExperimentViewModel::SampleForm ExperimentViewModel::sampleForm() const {
    return experiment_.experiment_type.effective_sample_form() == edi::SampleFormEnum::POWDER ? Powder : SingleCrystal;
}
ExperimentViewModel::BeamMode ExperimentViewModel::beamMode() const {
    return experiment_.effective_beam_mode() == edi::BeamModeEnum::CONSTANT_WAVELENGTH ? ConstantWavelength
                                                                                        : TimeOfFlight;
}
ExperimentViewModel::RadiationProbe ExperimentViewModel::radiationProbe() const {
    return experiment_.experiment_type.effective_radiation_probe() == edi::RadiationProbeEnum::XRAY ? Xray : Neutron;
}
ExperimentViewModel::ScatteringType ExperimentViewModel::scatteringType() const {
    return experiment_.experiment_type.effective_scattering_type() == edi::ScatteringTypeEnum::TOTAL ? Total : Bragg;
}
QString ExperimentViewModel::sampleFormToken() const {
    return QString::fromUtf8(edi::token(experiment_.experiment_type.effective_sample_form()));
}
QString ExperimentViewModel::beamModeToken() const {
    return QString::fromUtf8(edi::token(experiment_.effective_beam_mode()));
}
QString ExperimentViewModel::radiationProbeToken() const {
    return QString::fromUtf8(edi::token(experiment_.experiment_type.effective_radiation_probe()));
}
QString ExperimentViewModel::scatteringTypeToken() const {
    return QString::fromUtf8(edi::token(experiment_.experiment_type.effective_scattering_type()));
}
QString ExperimentViewModel::dimensionalityToken() const {
    return QString::fromStdString(experiment_.experiment_type.effective_dimensionality());
}
QString ExperimentViewModel::polarisationToken() const {
    return QString::fromStdString(experiment_.experiment_type.effective_polarisation());
}
// The instrument's and facility's names; an unknown one, declared `?` or left out, is empty.
QString ExperimentViewModel::instrumentName() const {
    const std::string& name = experiment_.instrument.name;
    return name == "?" ? QString() : QString::fromStdString(name);
}
QString ExperimentViewModel::facility() const {
    const std::string& facility = experiment_.instrument.facility;
    return facility == "?" ? QString() : QString::fromStdString(facility);
}

// The selectors' state from the experiment: its names, the instruments of its facility for its sample form, and
// whether they can be chosen, which they can once a data file was loaded into it in this session. The saved data file
// name is not that: it comes back when the project is reopened, and then the file's description stands.
void ExperimentViewModel::sync_description() {
    const QPointer<ExperimentViewModel> receiver(this);
    quint64 publication = 0;
    const auto propertyNotifications = qScopeGuard([receiver, &publication] {
        if (!receiver || publication == 0 || receiver->notification_publication_ != publication) return;
        if (receiver->description_notifications_.facility_token != receiver->facility_token_) {
            receiver->description_notifications_.facility_token = receiver->facility_token_;
            emit receiver->facilityTokenChanged();
        }
        if (!receiver || publication == 0 || receiver->notification_publication_ != publication) return;
        if (receiver->description_notifications_.instrument_token != receiver->instrument_token_) {
            receiver->description_notifications_.instrument_token = receiver->instrument_token_;
            emit receiver->instrumentTokenChanged();
        }
        if (!receiver || publication == 0 || receiver->notification_publication_ != publication) return;
        if (receiver->description_notifications_.editable != receiver->description_editable_) {
            receiver->description_notifications_.editable = receiver->description_editable_;
            emit receiver->descriptionEditableChanged();
        }
    });
    const std::string held_facility = facility().toStdString();
    const std::string held_instrument = instrumentName().toStdString();
    const bool single_crystal = experiment_.experiment_type.effective_sample_form() != edi::SampleFormEnum::POWDER;
    std::vector<std::string> facilities;
    std::vector<std::string> instruments;
    for (const KnownInstrument& known : kKnownInstruments) {
        if (std::find(facilities.begin(), facilities.end(), known.facility) == facilities.end()) {
            facilities.emplace_back(known.facility);
        }
        if (held_facility == known.facility && known.single_crystal == single_crystal) {
            instruments.emplace_back(known.name);
        }
    }
    const QString facility_token = QString::fromStdString(held_facility);
    const QString instrument_token = QString::fromStdString(held_instrument);
    const bool editable = experiment_.description_chosen;
    const bool facility_changed = facility_token != facility_token_;
    const bool instrument_changed = instrument_token != instrument_token_;
    const bool editable_changed = editable != description_editable_;
    if (!facility_changed && !instrument_changed && !editable_changed && facility_options_->count() != 0) {
        return;
    }
    set_description_options(facility_options_, facilities, held_facility);
    set_description_options(instrument_options_, instruments, held_instrument);
    publication = ++notification_publication_;
    if (publication == 0) publication = ++notification_publication_;
    facility_token_ = facility_token;
    instrument_token_ = instrument_token;
    description_editable_ = editable;
    // The scope guard above announces each changed token once (edi ADR-0017, dedicated notifications); the
    // instrument choices follow the facility through their own options model, set above.
}

// A facility chosen: its instrument stays when the new facility has it, else it becomes "Not specified".
void ExperimentViewModel::setFacility(const QString& facility) {
    if (facility == facility_token_) {
        return;
    }
    std::string instrument = instrument_token_.toStdString();
    const bool kept = std::any_of(kKnownInstruments.begin(), kKnownInstruments.end(), [&](const KnownInstrument& known) {
        return facility.toStdString() == known.facility && instrument == known.name;
    });
    if (!kept) {
        instrument.clear();
    }
    setLastError(editor_.apply(edi::Edit::instrument_description(experiment_,
                                                                 facility.isEmpty() ? "?" : facility.toStdString(),
                                                                 instrument.empty() ? "?" : instrument),
                               false));
}

void ExperimentViewModel::setInstrument(const QString& instrument) {
    if (instrument == instrument_token_) {
        return;
    }
    setLastError(editor_.apply(
        edi::Edit::instrument_description(experiment_, facility_token_.isEmpty() ? "?" : facility_token_.toStdString(),
                                          instrument.isEmpty() ? "?" : instrument.toStdString()),
        false));
}
// The declared model, now that edi computes more than one.
ExperimentViewModel::EstimateSettings ExperimentViewModel::declared_estimate_settings() const {
    EstimateSettings out;
    out.mode = QString::fromStdString(edi::background_estimate_mode(experiment_));
    out.method = QString::fromStdString(experiment_.background_estimate_method.value_or("auto"));
    out.width = experiment_.background_estimate_width.value_or(qQNaN());
    out.smoothness = experiment_.background_estimate_smoothness.value_or(qQNaN());
    out.points = experiment_.background_estimate_n_points.value_or(0);
    out.tolerance = experiment_.background_estimate_tolerance.value_or(qQNaN());
    out.use_model = QString::fromStdString(experiment_.background_estimate_use_model.value_or("auto"));
    out.max_terms = experiment_.background_estimate_max_terms.value_or(0);
    return out;
}

// What an estimate derives from `experiment`: its method, width, smoothness and model choice, and with `counts` how many
// points or terms it places (the estimate itself). Pure: it runs off the GUI thread on a copy.
ExperimentViewModel::EstimateDerived ExperimentViewModel::derive_estimate(const edi::ExperimentBase& experiment,
                                                                         bool counts) {
    EstimateDerived out;
    try {
        const edi::BackgroundEstimateOptions options = edi::background_estimate_options(experiment);
        const edi::BackgroundEstimate defaults = edi::background_estimate_defaults(experiment, options);
        out.method = QString::fromStdString(defaults.method);
        out.width = defaults.width;
        out.smoothness = defaults.smoothness.value_or(qQNaN());
        out.model_choice = QString::fromStdString(defaults.model_choice);
        out.model_reason = QString::fromStdString(defaults.model_reason);
        // A blank most points or most terms has no value to derive, so the field shows how many Estimate places.
        if (!counts) {
        } else if (experiment.background_type == "line-segment") {
            if (!options.n_points) {
                out.points = static_cast<int>(edi::estimate_background(experiment, options).points.size());
            }
        } else if (!options.max_terms) {
            out.terms = static_cast<int>(edi::estimate_background(experiment, options).terms.size());
        }
        QStringList warnings;
        for (const std::string& warning : defaults.warnings) {
            warnings.append(QString::fromStdString(warning));
        }
        out.note = warnings.join(QLatin1Char('\n'));
    } catch (const std::exception& error) {
        out.note = QString::fromUtf8(error.what());
    }
    return out;
}

void ExperimentViewModel::requestEstimate(bool counts) const {
    // Newest wins: a request superseded while it runs is dropped on arrival (ADR-0102 rule 3). The copy holds what an
    // estimate reads: the measured pattern, the background and its settings.
    const quint64 request = ++estimate_request_;
    const auto snapshot = std::make_shared<const edi::ExperimentBase>(experiment_);
    const QPointer<ExperimentViewModel> self(const_cast<ExperimentViewModel*>(this));
    run_in_background([self, request, snapshot, counts] {
        EstimateDerived derived = derive_estimate(*snapshot, counts);
        QMetaObject::invokeMethod(
            QCoreApplication::instance(),
            [self, request, counts, derived = std::move(derived)] {
                if (self && request == self->estimate_request_) self->publishEstimate(derived, counts);
            },
            Qt::QueuedConnection);
    });
}

void ExperimentViewModel::publishEstimate(const EstimateDerived& derived, bool counts) {
    const EstimateSettings before = estimate_;
    estimate_.derived_method = derived.method;
    estimate_.derived_width = derived.width;
    estimate_.derived_smoothness = derived.smoothness;
    estimate_.model_choice = derived.model_choice;
    estimate_.model_reason = derived.model_reason;
    if (counts) {
        estimate_.derived_points = derived.points;
        estimate_.derived_terms = derived.terms;
        estimate_.note = derived.note;
    }
    const auto notify = [this](bool changed, void (ExperimentViewModel::*signal)()) {
        if (changed) emit(this->*signal)();
    };
    const auto moved = [](double a, double b) { return !(qIsNaN(a) && qIsNaN(b)) && a != b; };
    notify(estimate_.model_choice != before.model_choice, &ExperimentViewModel::estimateModelChoiceChanged);
    notify(estimate_.model_reason != before.model_reason, &ExperimentViewModel::estimateModelReasonChanged);
    notify(estimate_.derived_method != before.derived_method, &ExperimentViewModel::estimateMethodChanged);
    notify(moved(estimate_.derived_width, before.derived_width), &ExperimentViewModel::estimateWidthChanged);
    notify(moved(estimate_.derived_smoothness, before.derived_smoothness), &ExperimentViewModel::estimateSmoothnessChanged);
    notify(estimate_.derived_points != before.derived_points, &ExperimentViewModel::estimatePointsChanged);
    notify(estimate_.derived_terms != before.derived_terms, &ExperimentViewModel::estimateTermsChanged);
    notify(estimate_.note != before.note, &ExperimentViewModel::estimateNoteChanged);
}

void ExperimentViewModel::setBackgroundEstimateMode(const QString& mode) {
    edi::ExperimentBase& experiment = experiment_;
    setLastError(editor_.apply(edi::Edit::background_estimate_mode(experiment, mode.toStdString()), false));
}

void ExperimentViewModel::setBackgroundEstimateMethod(const QString& method) {
    edi::ExperimentBase& experiment = experiment_;
    setLastError(editor_.apply(edi::Edit::background_estimate_method(experiment, method.toStdString()), false));
}

// A NaN width or smoothness, or fewer than one point, is blank: derived from the data.
void ExperimentViewModel::setBackgroundEstimateWidth(double width) {
    edi::ExperimentBase& experiment = experiment_;
    setLastError(editor_.apply(
        edi::Edit::background_estimate_width(experiment, qIsNaN(width) ? std::nullopt : std::optional(width)), false));
}

void ExperimentViewModel::setBackgroundEstimateSmoothness(double smoothness) {
    edi::ExperimentBase& experiment = experiment_;
    setLastError(editor_.apply(edi::Edit::background_estimate_smoothness(
                                   experiment, qIsNaN(smoothness) ? std::nullopt : std::optional(smoothness)),
                               false));
}

void ExperimentViewModel::setBackgroundEstimatePoints(int points) {
    edi::ExperimentBase& experiment = experiment_;
    setLastError(editor_.apply(
        edi::Edit::background_estimate_n_points(experiment, points < 1 ? std::nullopt : std::optional(points)), false));
}

void ExperimentViewModel::setBackgroundEstimateMaxTerms(int maxTerms) {
    edi::ExperimentBase& experiment = experiment_;
    setLastError(editor_.apply(
        edi::Edit::background_estimate_max_terms(experiment, maxTerms < 1 ? std::nullopt : std::optional(maxTerms)),
        false));
}

void ExperimentViewModel::setBackgroundEstimateTolerance(double tolerance) {
    edi::ExperimentBase& experiment = experiment_;
    setLastError(editor_.apply(edi::Edit::background_estimate_tolerance(
                                   experiment, qIsNaN(tolerance) ? std::nullopt : std::optional(tolerance)),
                               false));
}

void ExperimentViewModel::setBackgroundEstimateUseModel(const QString& useModel) {
    edi::ExperimentBase& experiment = experiment_;
    setLastError(editor_.apply(edi::Edit::background_estimate_use_model(experiment, useModel.toStdString()), false));
}

void ExperimentViewModel::setBackgroundType(const QString& token) {
    if (token == background_type_) {
        return;
    }
    edi::ExperimentBase& experiment = experiment_;
    setLastError(editor_.apply(edi::Edit::background_type(experiment, token.toStdString()), true));
}

void ExperimentViewModel::setBackgroundOrigin(double origin) {
    edi::ExperimentBase& experiment = experiment_;
    setLastError(editor_.apply(edi::Edit::background_origin(experiment, origin), false));
}

void ExperimentViewModel::setBackgroundXMin(double value) {
    edi::ExperimentBase& experiment = experiment_;
    setLastError(editor_.apply(edi::Edit::background_domain(experiment, false, value), false));
}

void ExperimentViewModel::setBackgroundXMax(double value) {
    edi::ExperimentBase& experiment = experiment_;
    setLastError(editor_.apply(edi::Edit::background_domain(experiment, true, value), false));
}

void ExperimentViewModel::setName(const QString& name) {
    edi::Project& project = project_;
    edi::ExperimentBase& experiment = experiment_;
    // A name another experiment of the project carries is refused (the adder's rule).
    setLastError(editor_.rename_experiment(project, experiment, name.toStdString()));
}

void ExperimentViewModel::setFitOutcome(const QString& outcome) {
    if (outcome != fit_outcome_) {
        fit_outcome_ = outcome;
        emit fitOutcomeChanged();
    }
}

void ExperimentViewModel::setRange(double start, double end, double step) {
    edi::ExperimentBase& experiment = experiment_;
    setLastError(editor_.apply(edi::Edit::data_range(experiment, start, end, step), false));
}

void ExperimentViewModel::setPeakType(const QString& token) {
    // Choosing the current profile again changes nothing, except that a TCH profile read without Z gains it.
    if (token.toStdString() == edi::effective_peak_type_view(experiment_) &&
        !edi::tch_z_missing(experiment_.peak, token.toStdString())) {
        return;
    }
    const QPointer<ExperimentViewModel> self(this);
    edi::ExperimentBase& experiment = experiment_;
    const auto refusal=editor_.apply_creation_control(edi::Edit::peak_profile(experiment, token.toStdString()), true,
        {ProjectEditor::CreationAction::Kind::PeakProfile, &experiment, {}, token});
    if (self) setLastError(refusal);
}

void ExperimentViewModel::setWidthModel(const QString& token) {
    if (token == width_model_) return;
    const QPointer<ExperimentViewModel> self(this);
    const QString refusal = editor_.apply(edi::Edit::width_model(experiment_, token.toStdString()), true);
    if (self) setLastError(refusal);
}

void ExperimentViewModel::setAbsorptionType(const QString& token) {
    if (token.toStdString() == (experiment_.absorption.type?std::string_view(*experiment_.absorption.type):std::string_view("none"))) {
        return;
    }
    edi::ExperimentBase& experiment = experiment_;
    const QPointer<ExperimentViewModel> self(this);
    const auto refusal=editor_.apply_creation_control(edi::Edit::absorption(experiment, token.toStdString()),true,
        {ProjectEditor::CreationAction::Kind::AbsorptionType,&experiment,{},token});
    if(self)setLastError(refusal);
}

void ExperimentViewModel::setSurfaceRoughnessType(const QString& token) {
    if (token == surface_roughness_type_) return;
    const QPointer<ExperimentViewModel> self(this);
    const QString refusal = editor_.apply(edi::Edit::surface_roughness(experiment_, token.toStdString()), true);
    if (self) setLastError(refusal);
}

void ExperimentViewModel::setExtinctionType(const QString& token) {
    if (token == extinction_type_) {
        return;
    }
    edi::ExperimentBase& experiment = experiment_;
    const QPointer<ExperimentViewModel> self(this);
    const auto refusal=editor_.apply_creation_control(edi::Edit::extinction(experiment,token.toStdString()),true,
        {ProjectEditor::CreationAction::Kind::ExtinctionType,&experiment,{},token});
    if(self)setLastError(refusal);
}

void ExperimentViewModel::setMosaicDistribution(const QString& token) {
    if (token == mosaic_distribution_) {
        return;
    }
    edi::ExperimentBase& experiment = experiment_;
    const QPointer<ExperimentViewModel> self(this);
    const auto refusal=editor_.apply_creation_control(edi::Edit::mosaic_distribution(experiment,token.toStdString()),false,
        {ProjectEditor::CreationAction::Kind::MosaicDistribution,&experiment,{},token});
    if(self)setLastError(refusal);
}

void ExperimentViewModel::setReflnsThresholdSigma(double sigma) {
    const std::optional<double> value = qIsNaN(sigma) ? std::nullopt : std::optional<double>(sigma);
    if (value == experiment_.reflns_threshold_sigma) {
        return;
    }
    edi::ExperimentBase& experiment = experiment_;
    setLastError(editor_.apply_unread(edi::Edit::reflns_threshold_sigma(experiment, value)));
}

void ExperimentViewModel::setReflnsThresholdBasis(const QString& token) {
    const std::optional<std::string> value =
        token.isEmpty() ? std::nullopt : std::optional<std::string>(token.toStdString());
    if (value == experiment_.reflns_threshold_basis) {
        return;
    }
    edi::ExperimentBase& experiment = experiment_;
    setLastError(editor_.apply_unread(edi::Edit::reflns_threshold_basis(experiment, value)));
}

void ExperimentViewModel::setReflnsMerge(const QString& token) {
    const std::optional<std::string> value =
        token.isEmpty() ? std::nullopt : std::optional<std::string>(token.toStdString());
    if (value == experiment_.reflns_merge) {
        return;
    }
    edi::ExperimentBase& experiment = experiment_;
    setLastError(editor_.apply_unread(edi::Edit::reflns_merge(experiment, value)));
}

// Larson's anisotropic extinction gives equivalent reflections different values, so it and a merge rule each other out
// (edi ADR-0095).
void ExperimentViewModel::syncMergeAndExtinction() {
    const QString anisotropic = QStringLiteral("larson-anisotropic");
    const QString none = QStringLiteral("none");
    const bool merged = !reflns_merge_.isEmpty() && reflns_merge_ != none;
    QStringList merges;
    if (extinction_type_ == anisotropic) {
        for (int row = 0; row < reflns_merge_options_->count(); ++row) {
            if (reflns_merge_options_->tokenAt(row) != none) {
                merges.append(reflns_merge_options_->tokenAt(row));
            }
        }
    }
    const QPointer<ExperimentViewModel> self(this);
    extinction_type_options_->setDisabledTokens(merged ? QStringList{anisotropic} : QStringList{});
    if (self) {
        reflns_merge_options_->setDisabledTokens(merges);
    }
}

void ExperimentViewModel::setReflnsAbsences(const QString& token) {
    const std::optional<std::string> value =
        token.isEmpty() ? std::nullopt : std::optional<std::string>(token.toStdString());
    if (value == experiment_.reflns_absences) {
        return;
    }
    edi::ExperimentBase& experiment = experiment_;
    setLastError(editor_.apply_unread(edi::Edit::reflns_absences(experiment, value)));
}

QString ExperimentViewModel::toggleExcludedReflection(int h, int k, int l) {
    edi::ExperimentBase& experiment = experiment_;
    const QString refusal = editor_.apply_unread(edi::Edit::toggle_excluded_reflection(project_, experiment, h, k, l));
    setLastError(refusal);
    return refusal;
}

bool ExperimentViewModel::reflectionExcluded(int h, int k, int l) const {
    return std::ranges::any_of(experiment_.excluded_reflections, [&](const auto& held) {
        return held->index_h.get() == h && held->index_k.get() == k && held->index_l.get() == l;
    });
}

// The admission is crysta's, computed again on each change: it reads the exclusions, the merge mode, the
// absences, the structure's space group and the fit's cutoff, any of which an edit may have changed.
void ExperimentViewModel::syncAdmission() {
    ReflectionAdmissionSummary admission;
    QStringList statuses;
    std::size_t index = project_.experiments.size();
    for (std::size_t i = 0; i < project_.experiments.size(); ++i) {
        if (project_.experiments[i].get() == &experiment_) {
            index = i;
        }
    }
    std::optional<edi::ReflectionAdmission> reduced;
    try {
        reduced = edi::reflection_admission(project_, index);
    } catch (const std::exception&) {
        reduced.reset();  // a project crysta cannot take yet (no structure, no cell) shows no admission
    }
    if (reduced) {
        const auto count = [](std::size_t value) { return static_cast<int>(value); };
        admission.available = true;
        admission.measured = count(reduced->measured);
        admission.unique = count(reduced->unique);
        admission.used = count(reduced->used);
        admission.excluded = count(reduced->excluded);
        admission.absent = count(reduced->absent);
        admission.rInt = reduced->r_int.value_or(qQNaN());
        admission.rSigma = reduced->r_sigma.value_or(qQNaN());
        admission.absentMeanIOverSigma = reduced->absent_mean_i_over_sigma;
        statuses.reserve(static_cast<qsizetype>(reduced->status.size()));
        for (const char code : reduced->status) {
            statuses.append(QString(QChar::fromLatin1(code)));
        }
    }
    if (admission != reflection_admission_) {
        reflection_admission_ = admission;
        emit reflectionAdmissionChanged();
    }
    if (statuses != reflection_statuses_) {
        reflection_statuses_ = statuses;
        emit reflectionStatusesChanged();
    }
}

void ExperimentViewModel::setCutoffFwhm(double cutoff) {
    edi::ExperimentBase& experiment = experiment_;
    const QPointer<ExperimentViewModel> self(this);
    const auto refusal=editor_.apply_creation_control(edi::Edit::assign(experiment.peak.cutoff_fwhm, cutoff).in_place(),false,
        {ProjectEditor::CreationAction::Kind::CutoffFwhm,&experiment,{},{},cutoff});
    if(self)setLastError(refusal);
}

void ExperimentViewModel::setLinkedStructureId(const QString& id) {
    edi::ExperimentBase& experiment = experiment_;
    if (experiment.linked_structures.size() != 1) {
        // A bank of several phases changes a link in its Linked structures table.
        setLastError(tr("This experiment links %1 structures: change a link in its Linked structures table")
                         .arg(experiment.linked_structures.size()));
        return;
    }
    const QPointer<ExperimentViewModel> self(this);
    auto& link=experiment.linked_structure();
    if(!link.enabled.get()){setLastError(tr("The linked structure is disabled"));return;}
    const auto refusal=editor_.apply_creation_control(edi::Edit::retarget_phase(project_,experiment,link,id.toStdString()),true,
        {ProjectEditor::CreationAction::Kind::PhaseRetarget,&link,{},id});
    if(self)setLastError(refusal);
}

void ExperimentViewModel::setDatasetWeight(double weight) {
    edi::ExperimentBase& experiment = experiment_;
    const QPointer<ExperimentViewModel> self(this);
    const auto refusal=editor_.apply_creation_control(edi::Edit::assign(experiment.dataset_weight, weight).in_place(),false,
        {ProjectEditor::CreationAction::Kind::DatasetWeight,&experiment,{},{},weight});
    if(self)setLastError(refusal);
}

void ExperimentViewModel::setLastError(const QString& reason) {
    const QString error = ProjectViewModel::notYetShown(reason);
    if (error != last_error_) {
        last_error_ = error;
        emit lastErrorChanged();
    }
}

void ExperimentViewModel::settle_estimate_counts() const {
    // Read for the first time since they were owed: worked out off the GUI thread, announced when ready.
    if (!std::exchange(estimate_counts_owed_, false)) return;
    requestEstimate(true);
}

void ExperimentViewModel::syncEstimate() {
    const auto listened = [this](void (ExperimentViewModel::*signal)()) {
        return isSignalConnected(QMetaMethod::fromSignal(signal));
    };
    const bool counts = listened(&ExperimentViewModel::estimatePointsChanged) ||
                        listened(&ExperimentViewModel::estimateTermsChanged) ||
                        listened(&ExperimentViewModel::estimateNoteChanged);
    // Every value is stored before any signal, so a handler reads the new settings throughout. The derived values keep
    // what was last worked out until the background estimate answers; unread counts are worked out when read, so no
    // change of theirs is announced to no one.
    EstimateSettings next = declared_estimate_settings();
    next.derived_method = estimate_.derived_method;
    next.derived_width = estimate_.derived_width;
    next.derived_smoothness = estimate_.derived_smoothness;
    next.model_choice = estimate_.model_choice;
    next.model_reason = estimate_.model_reason;
    next.derived_points = estimate_.derived_points;
    next.derived_terms = estimate_.derived_terms;
    next.note = estimate_.note;
    const EstimateSettings before = std::exchange(estimate_, next);
    estimate_counts_owed_ = !counts;
    const auto notify = [this](bool changed, void (ExperimentViewModel::*signal)()) {
        if (changed) {
            emit(this->*signal)();
        }
    };
    const auto moved = [](double a, double b) { return !(qIsNaN(a) && qIsNaN(b)) && a != b; };
    notify(estimate_.mode != before.mode, &ExperimentViewModel::backgroundEstimateModeChanged);
    notify(estimate_.method != before.method, &ExperimentViewModel::backgroundEstimateMethodChanged);
    notify(moved(estimate_.width, before.width), &ExperimentViewModel::backgroundEstimateWidthChanged);
    notify(moved(estimate_.smoothness, before.smoothness), &ExperimentViewModel::backgroundEstimateSmoothnessChanged);
    notify(estimate_.points != before.points, &ExperimentViewModel::backgroundEstimatePointsChanged);
    notify(moved(estimate_.tolerance, before.tolerance), &ExperimentViewModel::backgroundEstimateToleranceChanged);
    notify(estimate_.model_choice != before.model_choice, &ExperimentViewModel::estimateModelChoiceChanged);
    notify(estimate_.model_reason != before.model_reason, &ExperimentViewModel::estimateModelReasonChanged);
    notify(estimate_.use_model != before.use_model, &ExperimentViewModel::backgroundEstimateUseModelChanged);
    notify(estimate_.derived_method != before.derived_method, &ExperimentViewModel::estimateMethodChanged);
    notify(moved(estimate_.derived_width, before.derived_width), &ExperimentViewModel::estimateWidthChanged);
    notify(moved(estimate_.derived_smoothness, before.derived_smoothness), &ExperimentViewModel::estimateSmoothnessChanged);
    notify(estimate_.derived_points != before.derived_points, &ExperimentViewModel::estimatePointsChanged);
    notify(estimate_.max_terms != before.max_terms, &ExperimentViewModel::backgroundEstimateMaxTermsChanged);
    notify(estimate_.derived_terms != before.derived_terms, &ExperimentViewModel::estimateTermsChanged);
    notify(estimate_.note != before.note, &ExperimentViewModel::estimateNoteChanged);
    requestEstimate(counts);
}

bool ExperimentViewModel::madeForType() const {
    const edi::ExperimentType& now = experiment_.experiment_type;
    return now.effective_sample_form() == made_for_.effective_sample_form() &&
           now.effective_beam_mode() == made_for_.effective_beam_mode() &&
           now.effective_radiation_probe() == made_for_.effective_radiation_probe() &&
           now.effective_scattering_type() == made_for_.effective_scattering_type();
}

void ExperimentViewModel::sync() {
    const auto update = [this](auto& member, const auto& value, void (ExperimentViewModel::*signal)()) {
        if (member != value) {
            member = value;
            emit(this->*signal)();
        }
    };
    sync_description();
    update(name_, QString::fromStdString(experiment_.name), &ExperimentViewModel::nameChanged);
    update(calculation_only_, static_cast<bool>(experiment_.calculation_only), &ExperimentViewModel::calculationOnlyChanged);
    const std::string default_profile = edi::default_peak_profile(experiment_.effective_beam_mode());
    update(peak_type_, QString::fromStdString(experiment_.peak.type.value_or(default_profile)),
           &ExperimentViewModel::peakTypeChanged);
    update(absorption_type_, QString::fromStdString(experiment_.absorption.type.value_or("none")),
           &ExperimentViewModel::absorptionTypeChanged);
    update(surface_roughness_type_, QString::fromStdString(experiment_.surface_roughness.type.value_or("none")),
           &ExperimentViewModel::surfaceRoughnessTypeChanged);
    update(instrument_file_, QString::fromStdString(experiment_.instrument_file_name), &ExperimentViewModel::instrumentFileChanged);
    update(width_model_, QString::fromStdString(edi::width_model(experiment_)), &ExperimentViewModel::widthModelChanged);
    update(resolution_table_, experiment_.peak.resolution_kind == "table", &ExperimentViewModel::resolutionTableChanged);
    update(can_load_instrument_, edi::can_load_instrument_file(experiment_), &ExperimentViewModel::canLoadInstrumentChanged);
    // One predicate for the cell and the load it offers: an experiment holding an instrument resolution takes a file.
    update(holds_instrument_, edi::can_load_instrument_file(experiment_), &ExperimentViewModel::holdsInstrumentChanged);
    update(extinction_type_, QString::fromStdString(experiment_.extinction.type.value_or("none")),
           &ExperimentViewModel::extinctionTypeChanged);
    update(mosaic_distribution_, QString::fromStdString(experiment_.extinction.mosaic_distribution.value_or("")),
           &ExperimentViewModel::mosaicDistributionChanged);
    // The observed threshold: n, the basis and the expression they make, each with its own signal.
    const double threshold_sigma = experiment_.reflns_threshold_sigma.value_or(qQNaN());
    if ((qIsNaN(threshold_sigma) != qIsNaN(reflns_threshold_sigma_)) ||
        (!qIsNaN(threshold_sigma) && threshold_sigma != reflns_threshold_sigma_)) {
        reflns_threshold_sigma_ = threshold_sigma;
        emit reflnsThresholdSigmaChanged();
    }
    update(reflns_threshold_basis_, QString::fromStdString(experiment_.reflns_threshold_basis.value_or("")),
           &ExperimentViewModel::reflnsThresholdBasisChanged);
    update(reflns_threshold_expression_, QString::fromStdString(edi::reflns_threshold_expression(experiment_)),
           &ExperimentViewModel::reflnsThresholdExpressionChanged);
    update(reflns_merge_, QString::fromStdString(experiment_.reflns_merge.value_or("")),
           &ExperimentViewModel::reflnsMergeChanged);
    syncMergeAndExtinction();
    update(reflns_absences_, QString::fromStdString(experiment_.reflns_absences.value_or("")),
           &ExperimentViewModel::reflnsAbsencesChanged);
    if (experiment_.reflections) {
        syncAdmission();
    }
    update(background_type_, QString::fromStdString(experiment_.background_type),
           &ExperimentViewModel::backgroundTypeChanged);
    // NaN never equals itself: a constant the type lacks is compared as absent.
    const auto update_constant = [this](double& member, const std::optional<double>& value,
                                        void (ExperimentViewModel::*signal)()) {
        if (value.has_value() ? qIsNaN(member) || member != *value : !qIsNaN(member)) {
            member = value.value_or(qQNaN());
            emit(this->*signal)();
        }
    };
    update_constant(background_origin_, experiment_.background_origin, &ExperimentViewModel::backgroundOriginChanged);
    update_constant(background_x_min_, experiment_.background_x_min, &ExperimentViewModel::backgroundXMinChanged);
    update_constant(background_x_max_, experiment_.background_x_max, &ExperimentViewModel::backgroundXMaxChanged);
    update(cutoff_fwhm_, experiment_.peak.cutoff_fwhm, &ExperimentViewModel::cutoffFwhmChanged);
    syncEstimate();
    // The one link's id and scale; empty for a bank of several phases, whose rows the Linked structures
    // table shows.
    const bool one_link = experiment_.linked_structures.size() == 1;
    update(linked_structure_id_,
           one_link ? QString::fromStdString(experiment_.linked_structure().structure_id.value()) : QString(),
           &ExperimentViewModel::linkedStructureIdChanged);
    update(dataset_weight_, experiment_.dataset_weight, &ExperimentViewModel::datasetWeightChanged);
    update(scale_, one_link ? registry_.find(&experiment_.linked_structure().scale) : nullptr,
           &ExperimentViewModel::scaleChanged);
    measured_range_->sync();
    if (!values_only_ || listed_points_ != measured_range_->points()) syncCategories();
    instrument_->sync();
    peak_->sync();
    peak_table_rows_->sync();
    peak_asymmetry_->sync();
    for (ParameterListModel* family : peak_families_) {
        family->sync();
    }
    {
        const QString phase = broadening_phase_, size = size_model_, strain = strain_model_, shape = crystallite_shape_,
                      axis = shape_axis_, hint = shape_hint_;
        const bool axis_shown = shows_shape_axis_;
        syncBroadening();
        if (phase != broadening_phase_) emit broadeningPhaseChanged();
        if (size != size_model_) emit sizeModelChanged();
        if (strain != strain_model_) emit strainModelChanged();
        if (shape != crystallite_shape_) emit crystalliteShapeChanged();
        if (axis != shape_axis_) emit shapeAxisChanged();
        if (axis_shown != shows_shape_axis_) emit showsShapeAxisChanged();
        if (hint != shape_hint_) emit shapeHintChanged();
    }
    absorption_->sync();
    surface_roughness_->sync();
    extinction_->sync();
    single_crystal_reflections_->sync();
    background_->sync();
    background_terms_->sync();
    excluded_regions_->sync();
    reflections_->sync();
    preferred_orientation_->sync();
    linked_structures_->sync();
    magnetic_reflections_->sync();
    scattering_source_->sync();
}

void ExperimentViewModel::syncValues() {
    values_only_ = true;
    const auto restore = qScopeGuard([this] { values_only_ = false; });
    sync();
}

std::size_t ExperimentViewModel::place() const {
    std::size_t place = 0;
    for (std::size_t i = 0; i < project_.experiments.size(); ++i) {
        if (project_.experiments[i].get() == &experiment_) {
            place = i;
        }
    }
    return place;
}

void ExperimentViewModel::syncCategories() {
    // `data` is a loop in `.edi` — its points — though the core's category list counts no rows for it; the
    // sidebar titles it as a loop, with the number of measured points (edi ADR-0017 §3).
    std::vector<edi::Category> categories = edi::experiment_categories(experiment_);
    listed_points_ = measured_range_->points();
    for (edi::Category& category : categories) {
        if (category.id == "data") {
            category.is_loop = true;
            category.rows = static_cast<std::size_t>(measured_range_->points());
        }
    }
    // The Extra group Magnetic reflections, while a structure with moments is linked to a powder pattern (the owner,
    // 2026-12-10); a single crystal lists its measured reflections.
    if (std::any_of(experiment_.linked_structures.begin(), experiment_.linked_structures.end(),
                    [](const auto& link) { return edi::takes_magnetic_d_limit(*link); })) {
        categories.push_back({"magnetic_reflections"});
    }
    categories_->setCategories(categories, [this] { return text_->discoveryText().toStdString(); },
                               [this] { return edi::calculated_categories(experiment_); });
}

void ExperimentViewModel::capturePattern(bool categories) {
#if EDI_UI_INSTRUMENTATION
    clearTracePatternWork();
#endif
    // What the calculation publishes with the pattern: a single crystal's calculated F², a powder's reflections, and
    // the categories its file holds with them, with their counts.
    // A held slider's step (`categories` false) updates the chart's points, not its table (edi ADR-0070).
    if (categories) single_crystal_reflections_->sync();
    else single_crystal_reflections_->syncChart();
    if (categories) {
        reflections_->sync();
        magnetic_reflections_->sync();  // its Min d reads the measured range the calculation gave
        syncCategories();
    }
    pattern_source_ = edi::capture_pattern(project_, place());
    pattern_source_.experiment_place = colourPlace();
    if (!d_charts_.isEmpty()) {
        d_source_ = edi::capture_pattern(project_, place(), edi::PatternAxis::DSpacing);
        d_source_->experiment_place = colourPlace();
        ++d_revision_;
    }
    ++pattern_generation_;
    emit patternSourceChanged();
}

void ExperimentViewModel::showPattern(edi::PatternSource source, std::optional<edi::PatternSource> d_source,
                                      [[maybe_unused]] const QJsonObject& work) {
    if (source.refln_calc) {  // a single crystal's F²calc at a fit's iteration
        single_crystal_reflections_->showFrame(source.refln_calc);
    }
    pattern_source_ = std::move(source);
    pattern_source_.experiment_place = colourPlace();
    const bool has_d_source = d_source.has_value();
    if (has_d_source) {
        d_source_ = std::move(d_source);
        d_source_->experiment_place = colourPlace();
        ++d_revision_;
    }
#if EDI_UI_INSTRUMENTATION
    trace_pattern_work_ = work;
    trace_d_pattern_work_ = has_d_source ? work : QJsonObject{};
#endif
    ++pattern_generation_;
    emit patternSourceChanged();
}

void ExperimentViewModel::setDatasetColourPlace(std::size_t place) {
    if (!colour_place_ || *colour_place_ == place) return;
    colour_place_ = place;
    pattern_source_.experiment_place = place;
    if (d_source_) d_source_->experiment_place = place;
    emit patternSourceChanged();
}

void ExperimentViewModel::setStructureMarks(std::vector<edi::StructureMark> marks) {
    if (marks == structure_marks_) return;
    structure_marks_ = std::move(marks);
    emit colourPositionsChanged();
}

void ExperimentViewModel::setColourPlace(std::optional<std::size_t> place, std::size_t count,
                                         std::vector<std::size_t> positions) {
    if (place == colour_place_ && (!place || count == colour_count_) && positions == colour_positions_) {
        return;
    }
    colour_place_ = place;
    colour_count_ = place ? count : 0;
    if (positions != colour_positions_) {
        colour_positions_ = std::move(positions);
        emit colourPositionsChanged();
    }
    // The same pattern in its new colour: the chart draws it again, and nothing waiting on a new pattern counts it.
    pattern_source_.experiment_place = colourPlace();
    if (d_source_) {
        d_source_->experiment_place = colourPlace();
    }
    emit patternSourceChanged();
}

MeasCalcPlotPoints ExperimentViewModel::measCalcPoints(int scale) const {
    MeasCalcPlotPoints points;
    double low = std::numeric_limits<double>::infinity(), high = -low;
    // The value on the scale, NaN where it has none; the s.u. carried to first order.
    const auto scaled = [scale](double v) {
        if (scale == 1) return v >= 0.0 ? std::sqrt(v) : qQNaN();
        if (scale == 2) return v > 0.0 ? std::log10(v) : qQNaN();
        return v;
    };
    const auto scaledSu = [scale](double s, double v) {
        if (scale == 1) return v > 0.0 ? s / (2.0 * std::sqrt(v)) : qQNaN();
        if (scale == 2) return s / (v * std::numbers::ln10);
        return s;
    };
    const edi::PatternSource& source = pattern_source_;
    if (source.current && source.meas && source.calc && source.meas->size() == source.calc->size()) {
        for (std::size_t i = 0; i < source.meas->size(); ++i) {
            const double rawM = (*source.meas)[i], m = scaled(rawM), c = scaled((*source.calc)[i]);
            if (!std::isfinite(m) || !std::isfinite(c)) continue;
            const double s = source.su && i < source.su->size() ? scaledSu((*source.su)[i], rawM) : qQNaN();
            points.calc.append(c);
            points.meas.append(m);
            points.su.append(s);
            low = std::min({low, m, c});
            high = std::max({high, m, c});
        }
    }
    if (!(high > low)) {
        low = 0.0;
        high = 1.0;
    }
    const double pad = 0.03 * (high - low);
    points.low = low - pad;
    points.high = high + pad;
    return points;
}

const edi::PatternSource& ExperimentViewModel::singleCrystalPattern(edi::PatternAxis axis, bool squared) const {
    static const edi::PatternSource kNone;
    if (axis != edi::PatternAxis::Q && axis != edi::PatternAxis::SinThetaOverLambda) {
        return kNone;
    }
    DerivedSource& kept = single_crystal_patterns_[(axis == edi::PatternAxis::Q ? 0U : 2U) + (squared ? 0U : 1U)];
    const std::size_t colour = colourPlace();
    if (!kept.source || kept.revision != pattern_generation_ || kept.place != colour) {
        if (nuclear_share_revision_ != pattern_generation_) {
            nuclear_share_ = edi::single_crystal_nuclear_share(project_, place());
            nuclear_share_revision_ = pattern_generation_;
        }
        kept.source = edi::single_crystal_pattern(project_, place(), axis, squared, nuclear_share_);
        kept.source->experiment_place = colour;
        kept.revision = pattern_generation_;
        kept.place = colour;
    }
    return *kept.source;
}

void ExperimentViewModel::setChartAxis(const QObject* chart, edi::PatternAxis axis) {
    const bool wanted = !d_charts_.isEmpty();
    // Every axis but the experiment's own is drawn from the d capture.
    if (axis != edi::PatternAxis::Native) {
        d_charts_.insert(chart);
    } else {
        d_charts_.remove(chart);
    }
    if (d_charts_.isEmpty()) {
        d_source_.reset();
    } else if (!wanted) {
#if EDI_UI_INSTRUMENTATION
        trace_d_pattern_work_ = {};
#endif
        d_source_ = edi::capture_pattern(project_, place(), edi::PatternAxis::DSpacing);
        d_source_->experiment_place = colourPlace();
        ++d_revision_;
        emit patternSourceChanged();
    }
}

#if EDI_UI_INSTRUMENTATION
QString ExperimentViewModel::traceShownPatternView() const {
    // A calculation belongs to the shown native controller, not an experiment or a page name.
    QString result;
    for (const QObject* chart : shown_charts_) {
        const auto* controller = qobject_cast<const PatternChartController*>(chart);
        if (!controller || controller->traceViewId().isEmpty()) continue;
        if (!result.isEmpty()) return {};  // no single render target
        result = controller->traceViewId();
    }
    return result;
}
#endif

void ExperimentViewModel::setChartShown(const QObject* chart, bool shown) {
    const bool was = patternShown();
    if (shown) {
        shown_charts_.insert(chart);
    } else {
        shown_charts_.remove(chart);
    }
    if (patternShown() != was) {
        emit patternShownChanged();
    }
}

void ExperimentViewModel::markPatternStale() {
    pattern_->markStale();
    if (pattern_source_.current) {
        pattern_source_.current = false;
        emit patternWentStale();  // the series are the same: the chart changes its `current` and nothing else
    }
}

namespace {
QString suffix_globs(const edi::InstrumentFormat& format) {
    QStringList globs;
    for (const std::string& suffix : format.suffixes) globs.append(QStringLiteral("*") + QString::fromStdString(suffix));
    return globs.join(QLatin1Char(' '));
}
}  // namespace

QStringList ExperimentViewModel::instrumentExportFilters() {
    QStringList filters;
    for (const edi::InstrumentFormat& format : edi::instrument_formats()) {
        if (format.write) {
            filters.append(QString::fromStdString(format.program) + QStringLiteral(" (") + suffix_globs(format) + QLatin1Char(')'));
        }
    }
    return filters;
}

bool ExperimentViewModel::loadInstrumentFile(const QString& path, const QString& bank) {
    std::shared_ptr<const edi::InstrumentFile> file;
    try {
        file = std::make_shared<const edi::InstrumentFile>(edi::read_instrument_file(path.toStdString()));
    } catch (const std::exception& error) {
        setLastError(QString::fromStdString(error.what()));
        return false;
    }
    const QPointer<ExperimentViewModel> self(this);
    const QString refusal = editor_.apply_undoable(
        edi::Edit::instrument_file(experiment_, file, bank.toStdString()),
        [name = experiment_.name.value(), file, bank = bank.toStdString()](edi::Project& project) {
            for (const auto& held : project.experiments)
                if (held->name.value() == name) edi::load_initial_instrument(*held, *file, bank);
        });
    if (!self) return refusal.isEmpty();
    setLastError(refusal);
    if (refusal.isEmpty() && !experiment_.instrument_file_note.empty()) {
        emit information(QString::fromStdString(experiment_.instrument_file_note));
    }
    return refusal.isEmpty();
}

bool ExperimentViewModel::exportInstrument(const QString& path) {
    // In a browser the file is written in memory, where it stays for a later load, and handed to the browser to
    // download under its name.
    const bool download = WebFiles::available();
    const QString name = QFileInfo(path).fileName();
    const QString memory = QDir::temp().filePath(QStringLiteral("edi-instrument-export"));
    const QString target = download ? QDir(memory).filePath(name) : path;
    if (download) QDir().mkpath(memory);
    try {
        const std::optional<edi::InstrumentFormat> format = edi::instrument_format_for(target.toStdString());
        if (!format || !format->write) throw edi::IoError(path.toStdString() + " is not an instrument file edi writes");
        edi::write_instrument_file(experiment_, target.toStdString(), format->key);
        if (download) {
            // Exported once the browser's save chooser has the file: a cancelled chooser exports nothing.
            const QPointer<ExperimentViewModel> self(this);
            QFile written(target);
            if (!written.open(QIODevice::ReadOnly) ||
                !WebFiles::download(written.readAll(), name, [self, target](bool handed) {
                    if (handed && self) emit self->instrumentExported(target);
                }))
                throw edi::IoError("cannot hand " + name.toStdString() + " to the browser");
        }
    } catch (const std::exception& error) {
        setLastError(QString::fromStdString(error.what()));
        return false;
    }
    setLastError({});
    if (!download) emit instrumentExported(target);
    return true;
}

void ExperimentViewModel::setCanLoadData(bool can_load_data) {
    if (can_load_data != can_load_data_) {
        can_load_data_ = can_load_data;
        emit canLoadDataChanged();
    }
}

}  // namespace edi_app
