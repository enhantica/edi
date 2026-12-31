// SPDX-License-Identifier: BSD-3-Clause
#include "edi/history.hpp"

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <iterator>
#include <map>
#include <set>
#include <stdexcept>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <unordered_map>
#include <utility>

#include "edi/categories.hpp"
#include "edi/data_source.hpp"
#include "edi/io.hpp"
#include "edi/scan.hpp"
#include "fit_policy.hpp"

namespace edi {
namespace {

// --- What each part holds ------------------------------------------------------------------------------------------
// One function per part names its members once. A copy, a comparison, a size and a restore all read that list.

template <Section S>
using Part = std::integral_constant<Section, S>;

auto members(Project& p, Part<Section::Metadata> /*part*/) {
    // The folder and the saved times belong to the place the project is in, which Undo never moves.
    return std::tie(p.metadata.name, p.metadata.title, p.metadata.description, p.metadata.authors);
}
auto members(Project& p, Part<Section::Settings> /*part*/) {
    return std::tie(p.fitting_mode, p.su_rule, p.refine_ls_threshold_sigma, p.minimizer_type,
                    p.minimizer_max_iterations,
                    p.minimizer_chi_square_tolerance, p.minimizer_stop_rules, p.minimizer_shift_tolerance,
                    p.minimizer_moments_near_zero, p.descent);
}
auto members(Project& p, Part<Section::StructureView> /*part*/) { return std::tie(p.structure_view); }
auto members(Project& p, Part<Section::Report> /*part*/) {
    return std::tie(p.report_html, p.report_pdf, p.report_cif, p.report_html_offline, p.report_excluded);
}
auto members(Project& p, Part<Section::ReportFiles> /*part*/) { return std::tie(p.report_files); }
auto members(Project& p, Part<Section::Charts> /*part*/) {
    return std::tie(p.correlation_threshold, p.pattern_x_axis, p.evolution_error_bars, p.evolution_range);
}
auto members(Project& p, Part<Section::Scan> /*part*/) {
    SequentialFitConfig& scan = p.sequential_fit;
    return std::tie(scan.data_dir, scan.file_pattern, scan.reverse, scan.parallel_fits, scan.save_patterns,
                    scan.template_file, scan.extract, scan.experiments, p.linked_scan_folder, p.linked_scan_demand,
                    p.linked_series_file, p.linked_series_serving, p.linked_series_hold, p.linked_scan_folder_hold,
                    p.linked_series_file_hold);
}
auto members(Project& p, Part<Section::Relations> /*part*/) {
    return std::tie(p.aliases, p.constraints, p.sequential_fit.shared, p.sequential_fit.starts);
}
auto members(Project& p, Part<Section::Sets> /*part*/) {
    return std::tie(p.experiment_sets, p.experiment_set_members, p.experiment_datasets);
}
// The record without its correlations, which FitState packs.
auto members(Project& p, Part<Section::FitRecord> /*part*/) {
    FitResultRecord& r = p.fit_result;
    return std::tie(r.result_kind, r.success, r.message, r.iterations, r.fitting_time, r.reduced_chi_square,
                    r.objective_name, r.objective_value, r.n_data_points, r.n_parameters, r.n_free_parameters,
                    r.degrees_of_freedom, r.covariance_available, r.exit_reason, r.start_adjustments, r.members,
                    r.members_recorded, r.rank_undetermined, r.rank_without_data, r.rank_deficiency, r.shown_fitted_names,
                    r.lost_part, r.inputs, r.prof_wr_factor, r.prof_r_factor, r.prof_wr_expected,
                    r.prof_cr_factor, r.prof_cwr_factor, r.profile_function, r.background_function, r.descent,
                    r.stopping_rule, r.stopping_value, r.last_shift_su, r.scan_results, r.scope);
}

auto members(Structure& s, Part<Section::StructureName> /*part*/) { return std::tie(s.name); }
auto members(Structure& s, Part<Section::StructureSettings> /*part*/) {
    return std::tie(s.space_group, s.geom, s.scattering_lengths_fm, s.view, s.calc_method, s.preserve_crystal_identity,
                    s.mode_families, s.fixed_target_uncertainty_companions);
}
auto members(Structure& s, Part<Section::Cell> /*part*/) { return std::tie(s.cell); }
auto members(Structure& s, Part<Section::Sites> /*part*/) {
    return std::tie(s.atom_sites, s.atom_site_aniso, s.atom_site_moment);
}
auto members(Structure& s, Part<Section::Magnetic> /*part*/) {
    return std::tie(s.magnetic, s.magnetic_form_factors, s.mode_amplitudes);
}

auto members(ExperimentBase& e, Part<Section::ExperimentName> /*part*/) { return std::tie(e.name); }
auto members(ExperimentBase& e, Part<Section::ExperimentSettings> /*part*/) {
    return std::tie(e.experiment_type, e.xray_form_factor, e.xray_dispersion, e.neutron_scattering_length,
                    e.dataset_weight, e.sin_theta_over_lambda_max);
}
auto members(ExperimentBase& e, Part<Section::Peak> /*part*/) { return std::tie(e.peak, e.peak_table); }
auto members(ExperimentBase& e, Part<Section::Instrument> /*part*/) {
    return std::tie(e.instrument, e.instrument_file_name, e.instrument_file_format, e.instrument_file_bank,
                    e.instrument_file_note, e.instrument_file_items, e.description_chosen);
}
auto members(ExperimentBase& e, Part<Section::Links> /*part*/) {
    return std::tie(e.linked_structures, e.preferred_orientation, e.sample_broadening, e.microstructure_shape,
                    e.size_coefficients, e.strain_coefficients);
}
auto members(ExperimentBase& e, Part<Section::Absorption> /*part*/) { return std::tie(e.absorption); }
auto members(ExperimentBase& e, Part<Section::SurfaceRoughness> /*part*/) { return std::tie(e.surface_roughness); }
auto members(ExperimentBase& e, Part<Section::Extinction> /*part*/) { return std::tie(e.extinction); }
auto members(ExperimentBase& e, Part<Section::Background> /*part*/) {
    return std::tie(e.background, e.background_type, e.background_terms, e.background_origin, e.background_x_min,
                    e.background_x_max, e.background_estimate_mode, e.background_estimate_method,
                    e.background_estimate_width, e.background_estimate_smoothness, e.background_estimate_n_points,
                    e.background_estimate_tolerance, e.background_estimate_in_peaks, e.background_estimate_use_model,
                    e.background_estimate_max_terms, e.background_estimate_inputs, e.background_estimate_points);
}
auto members(ExperimentBase& e, Part<Section::Exclusions> /*part*/) {
    return std::tie(e.excluded_regions, e.excluded_reflections);
}
auto members(ExperimentBase& e, Part<Section::Reflections> /*part*/) {
    return std::tie(e.reflns_threshold_sigma, e.reflns_threshold_basis, e.reflns_merge, e.reflns_absences,
                    e.special_reflections);
}
auto members(ExperimentBase& e, Part<Section::DataSource> /*part*/) {
    return std::tie(e.data_file, e.data_path, e.collection_id, e.data_digest, e.data_url, e.data_bytes,
                    e.data_blocks_digest, e.data_blocks, e.data_member, e.data_file_count, e.pending_axis);
}
auto members(ExperimentBase& e, Part<Section::Data> /*part*/) {
    return std::tie(e.data, e.reflections, e.carried_reflections, e.carried_calculation, e.calculation_only);
}
auto members(ExperimentBase& e, Part<Section::FitShare> /*part*/) {
    return std::tie(e.fit_n_data_points, e.fit_prof_r_factor, e.fit_prof_wr_factor, e.fit_prof_wr_expected,
                    e.fit_prof_cr_factor, e.fit_prof_cwr_factor, e.fit_chi_square, e.fit_points, e.fit_weight,
                    e.opened_points, e.opened_weight, e.fit_exit_reason, e.extracted_intensities,
                    e.extracted_intensities_before_fit, e.admission);
}

// Calls `f` with the part itself, so the lists above are chosen once.
template <typename F>
auto with_part(Section section, F&& f) {
    switch (section) {
#define EDI_PART(name) \
    case Section::name: \
        return f(Part<Section::name>{});
        EDI_PART(Metadata)
        EDI_PART(Settings)
        EDI_PART(StructureView)
        EDI_PART(Report)
        EDI_PART(ReportFiles)
        EDI_PART(Charts)
        EDI_PART(Scan)
        EDI_PART(Relations)
        EDI_PART(Sets)
        EDI_PART(FitRecord)
        EDI_PART(StructureName)
        EDI_PART(StructureSettings)
        EDI_PART(Cell)
        EDI_PART(Sites)
        EDI_PART(Magnetic)
        EDI_PART(ExperimentName)
        EDI_PART(ExperimentSettings)
        EDI_PART(Peak)
        EDI_PART(Instrument)
        EDI_PART(Links)
        EDI_PART(Absorption)
        EDI_PART(SurfaceRoughness)
        EDI_PART(Extinction)
        EDI_PART(Background)
        EDI_PART(Exclusions)
        EDI_PART(Reflections)
        EDI_PART(DataSource)
        EDI_PART(Data)
        EDI_PART(FitShare)
#undef EDI_PART
        case Section::Order:
        case Section::Count:
            break;
    }
    throw std::logic_error("edi history: the section has no members");
}

// --- The fields of the blocks and rows inside a part ---------------------------------------------------------------

template <typename T>
struct Fields {};
// Every type has a schema, one without fields unless it is a row: a number or a text taken for a row would equal any
// other.
template <typename T>
    requires(std::tuple_size_v<std::remove_cvref_t<decltype(crysta::RowSchema<T>::fields)>> > 0)
struct Fields<T> {
    static constexpr auto list = crysta::RowSchema<T>::fields;
};
template <>
struct Fields<Cell> {
    static constexpr auto list = CellCategory::columns;
};
template <>
struct Fields<SpaceGroup> {
    static constexpr auto list = SpaceGroupCategory::columns;
};
template <>
struct Fields<Geom> {
    static constexpr auto list = std::tuple_cat(GeomCategory::columns, GeomBondRuleCategory::columns);
};
template <>
struct Fields<ExperimentType> {
    static constexpr auto list = ExperimentTypeCategory::columns;
};
template <>
struct Fields<PeakBase> {
    static constexpr auto list = std::tuple_cat(PeakProfileCategory::columns, InstrumentProfileCategory::columns,
                                                PeakCorrectionCategory::columns);
};
template <>
struct Fields<InstrumentBase> {
    static constexpr auto list = std::tuple_cat(InstrumentCategory::columns, InstrumentCorrectionCategory::columns);
};
template <>
struct Fields<AbsorptionBase> {
    static constexpr auto list = AbsorptionCategory::columns;
};
template <>
struct Fields<SurfaceRoughnessBase> {
    static constexpr auto list = SurfaceRoughnessCategory::columns;
};
template <>
struct Fields<ExtinctionBase> {
    static constexpr auto list = ExtinctionCategory::columns;
};
template <>
struct Fields<LinkedStructure> {
    static constexpr auto list =
        std::tuple_cat(crysta::RowSchema<LinkedStructure>::fields, FitResultPhaseCategory::columns);
};
template <>
struct Fields<AtomSiteMoment> {
    static constexpr auto list =
        std::tuple_cat(crysta::RowSchema<AtomSiteMoment>::fields, std::tuple{&AtomSiteMoment::spherical_form});
};
template <>
struct Fields<ExperimentDataset> {
    static constexpr auto list = std::tuple{&ExperimentDataset::dataset_id, &ExperimentDataset::experiment_id,
                                            &ExperimentDataset::shared_dataset};
};
template <>
struct Fields<ParametricFitStart> {
    static constexpr auto list =
        std::tuple_cat(crysta::RowSchema<ParametricFitStart>::fields, std::tuple{&ParametricFitStart::serial});
};
// The measured columns only: the calculated ones are made again.
template <>
struct Fields<PdDataBase> {
    static constexpr auto list = std::tuple{&PdDataBase::two_theta, &PdDataBase::time_of_flight,
                                            &PdDataBase::intensity_meas, &PdDataBase::intensity_meas_su};
};
template <>
struct Fields<ReflnDataBase> {
    static constexpr auto list =
        std::tuple{&ReflnDataBase::index_h,           &ReflnDataBase::index_k,   &ReflnDataBase::index_l,
                   &ReflnDataBase::intensity_meas,    &ReflnDataBase::intensity_meas_su,
                   &ReflnDataBase::wavelength};
};
template <>
struct Fields<CarriedLoop> {
    static constexpr auto list = CarriedReflnCategory::columns;
};
template <typename T>
concept HasFields = requires { Fields<T>::list; };

// Also one that records its writes.
template <typename T>
concept IsOptional = requires(const T& value) { value.has_value(); *value; };
template <typename T>
struct IsItemVec : std::false_type {};
template <typename T>
struct IsItemVec<ItemVec<T>> : std::true_type {};
template <typename T>
struct IsVector : std::false_type {};
template <typename T>
struct IsVector<std::vector<T>> : std::true_type {};
template <typename T>
struct IsMap : std::false_type {};
template <typename K, typename V>
struct IsMap<std::map<K, V>> : std::true_type {};
template <typename T>
struct IsShared : std::false_type {};
template <typename T>
struct IsShared<std::shared_ptr<T>> : std::true_type {};

// Calls `f(member)` for every field of `row`.
template <typename Row, typename F>
void each_field(Row& row, F&& f) {
    std::apply([&](auto... member) { (f(row.*member), ...); }, Fields<std::remove_const_t<Row>>::list);
}

// The parameters of a value, in the order its fields name them: the same for two values of one shape.
template <typename T>
void collect(T& value, std::vector<Parameter*>& out) {
    if constexpr (std::is_same_v<T, Parameter>) {
        out.push_back(&value);
    } else if constexpr (std::is_same_v<T, OptionalParameter>) {
        if (value) out.push_back(&*value);
    } else if constexpr (IsItemVec<T>::value) {
        for (const auto& row : value) collect(*row, out);
    } else if constexpr (HasFields<T>) {
        each_field(value, [&out](auto& field) { collect(field, out); });
    }
}

// Whether two values are the same apart from their parameters' values.
template <typename T>
bool same_shape(const T& a, const T& b) {
    if constexpr (std::is_same_v<T, Parameter>) {
        return true;
    } else if constexpr (std::is_same_v<T, OptionalParameter>) {
        return a.has_value() == b.has_value();
    } else if constexpr (IsItemVec<T>::value) {
        if (a.size() != b.size()) return false;
        for (std::size_t i = 0; i < a.size(); ++i) {
            if (!same_shape(*a[i], *b[i])) return false;
        }
        return true;
    } else if constexpr (HasFields<T>) {
        static_assert(!std::is_arithmetic_v<T> && !std::is_same_v<T, std::string>);
        return std::apply([&](auto... member) { return (same_shape(a.*member, b.*member) && ...); }, Fields<T>::list);
    } else if constexpr (IsOptional<T>) {
        return a.has_value() == b.has_value() && (!a || same_shape(*a, *b));
    } else if constexpr (IsVector<T>::value) {
        return std::equal(a.begin(), a.end(), b.begin(), b.end(),
                          [](const auto& x, const auto& y) { return same_shape(x, y); });
    } else if constexpr (std::is_floating_point_v<T>) {
        return a == b || (a != a && b != b);  // a number that is none equals itself
    } else if constexpr (requires { a.value(); } && !std::is_arithmetic_v<T>) {
        return same_shape(a.value(), b.value());  // a text or an id that records its writes
    } else if constexpr (requires { a.get(); } && !IsShared<T>::value) {
        return same_shape(a.get(), b.get());
    } else {
        return a == b;
    }
}

// What a value takes in memory beyond its own size.
template <typename T>
std::size_t held_bytes(const T& value) noexcept {
    if constexpr (std::is_same_v<T, std::string>) {
        return value.capacity() > std::string().capacity() ? value.capacity() + 1 : 0;
    } else if constexpr (std::is_same_v<T, OptionalParameter>) {
        return value ? sizeof(Parameter) : 0;
    } else if constexpr (IsItemVec<T>::value) {
        std::size_t out = 0;
        for (const auto& row : value) out += sizeof(*row) + sizeof(row) + held_bytes(*row);
        return out;
    } else if constexpr (HasFields<T>) {
        std::size_t out = 0;
        each_field(value, [&out](const auto& field) { out += held_bytes(field); });
        return out;
    } else if constexpr (IsOptional<T>) {
        return value ? held_bytes(*value) : 0;
    } else if constexpr (IsVector<T>::value) {
        using Item = typename T::value_type;
        std::size_t out = value.capacity() * sizeof(Item);
        if constexpr (!std::is_arithmetic_v<Item>) {
            for (const auto& item : value) out += held_bytes(item);
        }
        return out;
    } else if constexpr (IsMap<T>::value) {
        std::size_t out = 0;
        for (const auto& [key, item] : value) out += sizeof(key) + sizeof(item) + held_bytes(key) + held_bytes(item);
        return out;
    } else if constexpr (std::is_same_v<T, MagneticDescription>) {
        std::size_t out = 0;
        for (const auto& each : value.kept_iso) out += sizeof(each);
        for (const auto& each : value.mode_family_matrix) out += sizeof(each);
        for (const auto& each : value.operations)
            out += sizeof(each) + held_bytes(each.first) + held_bytes(each.second);
        for (const auto& each : value.centerings)
            out += sizeof(each) + held_bytes(each.first) + held_bytes(each.second);
        return out;
    } else if constexpr (requires { value.value(); } && std::is_class_v<T>) {
        return held_bytes(value.value());
    } else if constexpr (requires { value.get(); } && !IsShared<T>::value) {
        return held_bytes(value.get());
    } else {
        return 0;  // numbers, and what the project shares with the step
    }
}

// --- The states ----------------------------------------------------------------------------------------------------

struct Order final : SectionState {
    std::vector<std::uint64_t> structures;
    std::vector<std::uint64_t> experiments;
    std::size_t bytes() const noexcept override { return held_bytes(structures) + held_bytes(experiments); }
};

// Where only values changed in a part: each changed parameter by its place in the part.
struct Values final : SectionState {
    struct Value {
        std::size_t index = 0;
        double value = 0.0;
        crysta::Uncertainty uncertainty = crysta::Uncertainty::none();
        std::optional<double> start_value;
        crysta::Uncertainty start_uncertainty = crysta::Uncertainty::none();
        bool free = false;
        bool placeholder = false;
        std::string given;
    };
    std::size_t parameters = 0;  // in the part, so a part of another shape is refused
    std::vector<Value> values;
    std::size_t bytes() const noexcept override { return sizeof(*this) + held_bytes_of_values(); }

   private:
    std::size_t held_bytes_of_values() const noexcept {
        std::size_t bytes = values.capacity() * sizeof(Value);
        for (const Value& value : values) bytes += value.given.capacity();
        return bytes;
    }
};

Values::Value value_of(const Parameter& parameter, std::size_t index) {
    return {index,
            parameter.value.get(),
            parameter.uncertainty.get(),
            parameter.start_value.get(),
            parameter.start_uncertainty.get(),
            parameter.free.get(),
            parameter.placeholder,
            parameter.given};
}
bool same_value(const Values::Value& a, const Values::Value& b) {
    return same_shape(a.value, b.value) && a.uncertainty == b.uncertainty &&
           same_shape(a.start_value, b.start_value) && a.start_uncertainty == b.start_uncertainty &&
           a.free == b.free && a.placeholder == b.placeholder && a.given == b.given;
}
void write_value(Parameter& parameter, const Values::Value& state) {
    parameter.value = state.value;
    parameter.uncertainty = state.uncertainty;
    parameter.start_value = state.start_value;
    parameter.start_uncertainty = state.start_uncertainty;
    parameter.free = state.free;
    parameter.placeholder = state.placeholder;
    parameter.given = state.given;
}

// A part ready to be written: nothing it does can fail.
struct Prepared {
    Prepared() = default;
    Prepared(const Prepared&) = delete;
    Prepared& operator=(const Prepared&) = delete;
    virtual ~Prepared() = default;
    virtual void write() noexcept = 0;
};

// A whole part of one owner.
template <typename Owner>
struct PartState : SectionState {
    virtual bool same(const PartState& other) const = 0;
    virtual std::vector<Parameter*> parameters() const = 0;
    virtual std::shared_ptr<PartState> copy() const = 0;
    virtual std::unique_ptr<Prepared> prepare(Owner& into, const std::string& from, const std::string& to) const = 0;
    // Straight into an object nothing shows yet.
    virtual void fill(Owner& into, const std::string& from, const std::string& to) const = 0;
};

template <typename Tuple>
struct Copies;
template <typename... T>
struct Copies<std::tuple<T&...>> {
    using type = std::tuple<T...>;
};

// The folder a link is relative to moved from `from` to `to`.
std::string moved_link(const std::string& path, const std::string& from, const std::string& to) {
    if (path.empty() || from.empty() || to.empty() || from == to) return path;
    Project place;
    place.path = from;
    place.sequential_fit.data_dir = path;
    adopt_save_location(place, to);
    return place.sequential_fit.data_dir;
}

// The correlations of a fit, each name once and a pair as its numbers: a fit of 250 parameters has 30 000 pairs, which
// take 26 MB as rows.
struct PackedCorrelations {
    struct Row {
        std::uint32_t id, kind, first, second, file;
        double correlation;
    };
    std::vector<std::string> texts;
    std::vector<Row> rows;

    explicit PackedCorrelations(const ItemVec<FitParameterCorrelation>& all) {
        std::unordered_map<std::string, std::uint32_t> seen;
        const auto at = [&](const std::string& text) {
            const auto [found, added] = seen.try_emplace(text, static_cast<std::uint32_t>(texts.size()));
            if (added) texts.push_back(text);
            return found->second;
        };
        rows.reserve(all.size());
        for (const auto& row : all) {
            rows.push_back({at(row->id.value()), at(row->source_kind.value()), at(row->parameter_unique_name_i.value()),
                            at(row->parameter_unique_name_j.value()), at(row->file_path.value()),
                            row->correlation.get()});
        }
    }
    std::vector<ItemVec<FitParameterCorrelation>::Ptr> unpacked() const {
        std::vector<ItemVec<FitParameterCorrelation>::Ptr> out;
        out.reserve(rows.size());
        for (const Row& each : rows) {
            auto row = std::make_shared<FitParameterCorrelation>();
            row->id = texts[each.id];
            row->source_kind = texts[each.kind];
            row->parameter_unique_name_i = texts[each.first];
            row->parameter_unique_name_j = texts[each.second];
            row->file_path = texts[each.file];
            row->correlation = each.correlation;
            out.push_back(std::move(row));
        }
        return out;
    }
    std::size_t bytes() const noexcept { return held_bytes(texts) + rows.capacity() * sizeof(Row); }
    bool same(const PackedCorrelations& other) const {
        return texts == other.texts &&
               std::equal(rows.begin(), rows.end(), other.rows.begin(), other.rows.end(),
                          [](const Row& a, const Row& b) {
                   return a.id == b.id && a.kind == b.kind && a.first == b.first && a.second == b.second &&
                          a.file == b.file && same_shape(a.correlation, b.correlation);
               });
    }
};

// The rows packed last, so that captures of an unchanged table share one object. A table's stamp is never reused.
std::shared_ptr<const PackedCorrelations> packed(const ItemVec<FitParameterCorrelation>& rows) {
    thread_local std::uint64_t stamp = 0;
    thread_local std::shared_ptr<const PackedCorrelations> last;
    if (rows.empty()) return nullptr;
    if (!last || stamp != rows.category_stamp()) {
        last = std::make_shared<const PackedCorrelations>(rows);
        stamp = rows.category_stamp();
    }
    return last;
}

template <Section S, typename Owner>
struct Whole final : PartState<Owner> {
    using Members = decltype(members(std::declval<Owner&>(), Part<S>{}));
    using Held = typename Copies<Members>::type;
    Held held;
    std::shared_ptr<const PackedCorrelations> correlations;  // the fit record's only

    Whole(const Held& from, std::shared_ptr<const PackedCorrelations> rows)
        : held(from), correlations(std::move(rows)) {}
    explicit Whole(Owner& owner) : held(members(owner, Part<S>{})) {
        if constexpr (S == Section::FitRecord) correlations = packed(owner.fit_result.correlations);
        if constexpr (S == Section::Data) strip();
    }

    std::size_t bytes() const noexcept override {
        std::size_t out = sizeof(*this);
        std::apply([&out](const auto&... member) { ((out += held_bytes(member)), ...); }, held);
        return out + (correlations ? correlations->bytes() : 0);
    }
    bool same(const PartState<Owner>& other) const override {
        const auto& with = static_cast<const Whole&>(other);
        if (correlations != with.correlations &&
            (!correlations || !with.correlations || !correlations->same(*with.correlations)))
            return false;
        return [&]<std::size_t... I>(std::index_sequence<I...>) {
            return (same_shape(std::get<I>(held), std::get<I>(with.held)) && ...);
        }(std::make_index_sequence<std::tuple_size_v<Held>>());
    }
    std::shared_ptr<PartState<Owner>> copy() const override { return std::make_shared<Whole>(held, correlations); }
    std::vector<Parameter*> parameters() const override {
        std::vector<Parameter*> out;
        // Only to list them: a state is never written.
        std::apply([&out](auto&... member) { (collect(member, out), ...); }, const_cast<Held&>(held));
        return out;
    }

    struct Ready final : Prepared {
        Owner* into;
        Held held;
        std::optional<ItemVec<FitParameterCorrelation>> correlations;
        Ready(Owner& owner, const Held& from) : into(&owner), held(from) {}
        void write() noexcept override {
            // A name can be refused, so restore_slots writes it apart.
            if constexpr (S != Section::StructureName && S != Section::ExperimentName) {
                auto live = members(*into, Part<S>{});
                [&]<std::size_t... I>(std::index_sequence<I...>) {
                    static_assert((std::is_nothrow_move_assignable_v<std::tuple_element_t<I, Held>> && ...));
                    ((std::get<I>(live) = std::move(std::get<I>(held))), ...);
                }(std::make_index_sequence<std::tuple_size_v<Held>>());
            }
            if constexpr (S == Section::FitRecord) {
                if (correlations) into->fit_result.correlations = std::move(*correlations);
            }
            if constexpr (S == Section::Data) {
                into->refln.clear();
                into->computed_source.reset();
            }
        }
    };
    std::unique_ptr<Prepared> prepare(Owner& into, const std::string& from, const std::string& to) const override {
        auto ready = std::make_unique<Ready>(into, held);
        move_links(ready->held, from, to);
        if constexpr (S == Section::FitRecord) {
            ready->correlations.emplace();
            if (correlations) ready->correlations->assign(correlations->unpacked());
        }
        return ready;
    }
    void fill(Owner& into, const std::string& from, const std::string& to) const override {
        if constexpr (S == Section::StructureName || S == Section::ExperimentName) {
            std::get<0>(members(into, Part<S>{})) = std::get<0>(held);
        } else {
            prepare(into, from, to)->write();
        }
    }

   private:
    void strip() {
        if constexpr (S == Section::Data) {
            if (auto& data = std::get<0>(held)) data->clear_computed();
            if (auto& reflections = std::get<1>(held)) reflections->clear_computed();
        }
    }
    static void move_links(Held& into, const std::string& from, const std::string& to) {
        if constexpr (S == Section::Scan) std::get<0>(into) = moved_link(std::get<0>(into), from, to);
        if constexpr (S == Section::DataSource) std::get<1>(into) = moved_link(std::get<1>(into), from, to);
    }
};

template <typename Owner>
constexpr Sections sections_of() {
    if constexpr (std::is_same_v<Owner, Project>) return kProjectSections;
    else if constexpr (std::is_same_v<Owner, Structure>) return kStructureSections;
    else return kAnyExperimentSection;
}

template <typename Owner>
std::shared_ptr<const SectionState> whole(Owner& owner, Section section) {
    return with_part(section, [&owner]<Section S>(Part<S> /*part*/) -> std::shared_ptr<const SectionState> {
        if constexpr (sections_of<Owner>().has(S)) return std::make_shared<const Whole<S, Owner>>(owner);
        else throw std::logic_error("edi history: the section is another owner's");
    });
}

using Measured = Whole<Section::Data, ExperimentBase>;
using State = std::shared_ptr<const SectionState>;

// A load's data as a step keeps it: where it can be read again, never the columns (edi ADR-0149). It is put back only
// once with_data() has given it what was read. Whether its file held a calculation is the experiment's state, which a
// calculation clears, so it is kept here and not read again. Without a source the columns are the ones the experiment
// holds: an edit that left them as they were kept only that state.
struct SourcedData final : PartState<ExperimentBase> {
    std::shared_ptr<const DataSource> source;
    bool carried_calculation = false;

    SourcedData(std::shared_ptr<const DataSource> from, bool carried)
        : source(std::move(from)), carried_calculation(carried) {}
    std::size_t bytes() const noexcept override { return sizeof(*this) + (source ? source->bytes() : 0); }
    bool same(const PartState<ExperimentBase>& other) const override {
        const auto* with = dynamic_cast<const SourcedData*>(&other);
        return with != nullptr && with->source == source && with->carried_calculation == carried_calculation;
    }
    std::shared_ptr<PartState<ExperimentBase>> copy() const override {
        return std::make_shared<SourcedData>(source, carried_calculation);
    }
    std::vector<Parameter*> parameters() const override { return {}; }
    std::unique_ptr<Prepared> prepare(ExperimentBase& into, const std::string& /*from*/,
                                      const std::string& /*to*/) const override {
        if (source) throw std::invalid_argument("the data have to be read again first");
        struct Flag final : Prepared {
            ExperimentBase& into;
            bool carried;
            Flag(ExperimentBase& experiment, bool with) : into(experiment), carried(with) {}
            void write() noexcept override { into.carried_calculation = carried; }
        };
        return std::make_unique<Flag>(into, carried_calculation);
    }
    void fill(ExperimentBase& into, const std::string& from, const std::string& to) const override {
        prepare(into, from, to)->write();
    }
};

const SourcedData* sourced(const State& state) { return dynamic_cast<const SourcedData*>(state.get()); }

// Whether a side of the data part holds measured data: a pattern or reflections, not a simulation's grid.
bool measured(const State& state) {
    if (sourced(state) != nullptr) return true;
    if (!state) return false;
    const auto& part = static_cast<const Measured&>(*state);
    return (std::get<0>(part.held) || std::get<1>(part.held)) && !std::get<4>(part.held);
}

MeasuredColumns columns_of(const Measured& part) {
    MeasuredColumns out{std::get<0>(part.held), std::get<1>(part.held), std::get<2>(part.held), std::get<3>(part.held)};
    return out;
}

template <typename Owner>
std::vector<Parameter*> live_parameters(Owner& owner, Section section) {
    return with_part(section, [&owner]<Section S>(Part<S> /*part*/) -> std::vector<Parameter*> {
        std::vector<Parameter*> out;
        if constexpr (sections_of<Owner>().has(S))
            std::apply([&out](auto&... member) { (collect(member, out), ...); }, members(owner, Part<S>{}));
        return out;
    });
}

// Two objects of one project never share an identity: a copy added beside its source gets its own.
template <typename Items>
void separate(const Items& items, std::set<std::uint64_t>& seen) {
    for (const auto& item : items) {
        while (!seen.insert(item->entity.value()).second) item->entity.renew();
    }
}

}  // namespace

const std::string& link_folder(const Project& project) noexcept {
    return project.scan_data_root.empty() ? project.path : project.scan_data_root;
}

// --- Capture, compare, restore ---------------------------------------------------------------------------------------

void Capture::widen(const Capture& wider) {
    if (parts_.empty() && entities_.empty()) {
        *this = wider;
        return;
    }
    std::set<std::pair<std::uint64_t, Section>> held;
    for (const Part& part : parts_) held.emplace(part.entity, part.section);
    for (const Part& part : wider.parts_) {
        const bool there = part.entity == 0 || std::binary_search(entities_.begin(), entities_.end(), part.entity);
        if (there && held.emplace(part.entity, part.section).second) parts_.push_back(part);
    }
}

Capture capture(Project& project, const Footprint& footprint) {
    Capture out;
    if (footprint.empty()) return out;
    std::set<std::uint64_t> seen{0};
    separate(project.structures, seen);
    separate(project.experiments, seen);
    out.entities_.assign(std::next(seen.begin()), seen.end());  // without the project's 0
    const auto take = [&out](auto& owner, std::uint64_t entity, Sections sections) {
        for (unsigned at = 0; at < static_cast<unsigned>(Section::Count); ++at) {
            const auto section = static_cast<Section>(at);
            if (section == Section::Order || !sections.has(section)) continue;
            out.parts_.push_back({entity, section, whole(owner, section)});
        }
    };
    if (footprint.of_project().has(Section::Order)) {
        auto order = std::make_shared<Order>();
        for (const auto& structure : project.structures) order->structures.push_back(structure->entity.value());
        for (const auto& experiment : project.experiments) order->experiments.push_back(experiment->entity.value());
        out.parts_.push_back({0, Section::Order, std::move(order)});
    }
    take(project, 0, footprint.of_project());
    for (const auto& structure : project.structures)
        take(*structure, structure->entity.value(), footprint.of(*structure));
    for (const auto& experiment : project.experiments) {
        ExperimentBase& base = *experiment;
        take(base, experiment->entity.value(), footprint.of(base));
    }
    return out;
}

namespace {

template <typename Owner>
bool compare(const SectionState& before, const SectionState& after, Slot& slot) {
    const auto& a = static_cast<const PartState<Owner>&>(before);
    const auto& b = static_cast<const PartState<Owner>&>(after);
    if (!a.same(b)) return true;
    const std::vector<Parameter*> was = a.parameters();
    const std::vector<Parameter*> is = b.parameters();
    auto earlier = std::make_shared<Values>();
    auto later = std::make_shared<Values>();
    earlier->parameters = later->parameters = was.size();
    for (std::size_t i = 0; i < was.size(); ++i) {
        const Values::Value x = value_of(*was[i], i);
        const Values::Value y = value_of(*is[i], i);
        if (same_value(x, y)) continue;
        earlier->values.push_back(x);
        later->values.push_back(y);
    }
    if (earlier->values.empty()) return false;
    earlier->values.shrink_to_fit();
    later->values.shrink_to_fit();
    slot.before = std::move(earlier);
    slot.after = std::move(later);
    return true;
}

bool differs(Slot& slot) {
    if (!slot.before || !slot.after) return true;
    if (sourced(slot.before) != nullptr || sourced(slot.after) != nullptr)
        return sourced(slot.before) == nullptr || sourced(slot.after) == nullptr ||
               sourced(slot.before)->source != sourced(slot.after)->source;
    if (dynamic_cast<const Values*>(slot.before.get()) != nullptr) return true;  // compared when they were made
    if (slot.section == Section::Order) {
        const auto& a = static_cast<const Order&>(*slot.before);
        const auto& b = static_cast<const Order&>(*slot.after);
        return a.structures != b.structures || a.experiments != b.experiments;
    }
    if (kProjectSections.has(slot.section)) return compare<Project>(*slot.before, *slot.after, slot);
    if (kStructureSections.has(slot.section)) return compare<Structure>(*slot.before, *slot.after, slot);
    return compare<ExperimentBase>(*slot.before, *slot.after, slot);
}

}  // namespace

std::vector<Slot> changed_slots(const Capture& before, const Capture& after) {
    std::vector<Slot> all;
    std::map<std::pair<std::uint64_t, Section>, std::size_t> at;
    for (const Capture::Part& part : before.parts()) {
        at.emplace(std::pair(part.entity, part.section), all.size());
        all.push_back({part.entity, part.section, part.state, nullptr});
    }
    for (const Capture::Part& part : after.parts()) {
        const auto [found, added] = at.emplace(std::pair(part.entity, part.section), all.size());
        if (added) all.push_back({part.entity, part.section, nullptr, part.state});
        else all[found->second].after = part.state;
    }
    std::erase_if(all, [](Slot& slot) { return !differs(slot); });
    return all;
}

bool takes_data_out(const std::vector<Slot>& changes) {
    return std::any_of(changes.begin(), changes.end(), [](const Slot& slot) {
        // A simulation's points are its calculation's, not measured ones.
        if (slot.section != Section::Data || !measured(slot.before)) return false;
        if (!measured(slot.after)) return true;
        if (sourced(slot.before) != nullptr || sourced(slot.after) != nullptr)
            return sourced(slot.before) == nullptr || sourced(slot.after) == nullptr ||
                   sourced(slot.before)->source != sourced(slot.after)->source;
        const auto& was = static_cast<const Measured&>(*slot.before);
        const auto& is = static_cast<const Measured&>(*slot.after);
        return !same_shape(std::get<0>(was.held), std::get<0>(is.held)) ||
               !same_shape(std::get<1>(was.held), std::get<1>(is.held));
    });
}

bool adds_data(const std::vector<Slot>& changes) {
    return std::any_of(changes.begin(), changes.end(), [](const Slot& slot) {
        if (slot.section != Section::Data || !measured(slot.after) || sourced(slot.after) != nullptr) return false;
        if (!measured(slot.before)) return true;
        if (sourced(slot.before) != nullptr) return true;  // its columns are not held to compare
        return columns_digest(columns_of(static_cast<const Measured&>(*slot.before))) !=
               columns_digest(columns_of(static_cast<const Measured&>(*slot.after)));
    });
}

bool seal_data(std::vector<Slot>& changes,
               const std::function<std::shared_ptr<const DataSource>(const MeasuredColumns& columns)>& source) {
    struct Seal {
        State* side = nullptr;
        std::shared_ptr<const DataSource> source;
    };
    std::vector<Seal> seals;
    const auto held = [](const State& state) { return measured(state) && sourced(state) == nullptr; };
    const auto columns = [](const State& state) { return columns_of(static_cast<const Measured&>(*state)); };
    for (Slot& slot : changes) {
        if (slot.section != Section::Data) continue;
        // The same columns on both sides: neither side needs them.
        if (held(slot.before) && held(slot.after) &&
            columns_digest(columns(slot.before)) == columns_digest(columns(slot.after))) {
            seals.push_back({&slot.before, nullptr});
            seals.push_back({&slot.after, nullptr});
            continue;
        }
        for (State* side : {&slot.before, &slot.after}) {
            if (!held(*side)) continue;
            auto found = source(columns(*side));
            if (!found) return false;
            seals.push_back({side, std::move(found)});
        }
    }
    for (Seal& seal : seals) {
        const bool carried = std::get<3>(static_cast<const Measured&>(**seal.side).held);
        *seal.side = std::make_shared<const SourcedData>(std::move(seal.source), carried);
    }
    return true;
}

std::vector<DataToRead> data_to_read(const std::vector<Slot>& changes, Side side) {
    std::vector<DataToRead> out;
    for (const Slot& slot : changes) {
        const SourcedData* held = sourced(side == Side::Before ? slot.before : slot.after);
        if (held != nullptr && held->source) out.push_back({slot.entity, held->source});
    }
    return out;
}

std::vector<Slot> with_data(std::vector<Slot> changes, Side side, const std::vector<DataRead>& read) {
    for (Slot& slot : changes) {
        State& state = side == Side::Before ? slot.before : slot.after;
        const SourcedData* held = sourced(state);
        if (held == nullptr || !held->source) continue;
        const auto found = std::find_if(read.begin(), read.end(),
                                        [&slot](const DataRead& each) { return each.entity == slot.entity; });
        if (found == read.end()) throw std::invalid_argument("the data have to be read again first");
        const MeasuredColumns& columns = found->columns;
        state = std::make_shared<const Measured>(
            Measured::Held{columns.data, columns.reflections, columns.carried_reflections, held->carried_calculation,
                           false},
            nullptr);
    }
    return changes;
}

namespace {

const Values* only_values(const State& state) { return dynamic_cast<const Values*>(state.get()); }

// The whole part `state` with `values` written over its own.
template <typename Owner>
State with_values(const SectionState& state, const Values& values) {
    std::shared_ptr<PartState<Owner>> out = static_cast<const PartState<Owner>&>(state).copy();
    const std::vector<Parameter*> held = out->parameters();
    if (held.size() != values.parameters) throw std::logic_error("edi history: two changes of a part do not follow");
    for (const Values::Value& value : values.values) write_value(*held[value.index], value);
    return out;
}
State with_values(Section section, const SectionState& state, const Values& values) {
    if (kProjectSections.has(section)) return with_values<Project>(state, values);
    if (kStructureSections.has(section)) return with_values<Structure>(state, values);
    return with_values<ExperimentBase>(state, values);
}

// `over` written over `under`, both values only.
State merged(const Values& under, const Values& over) {
    std::map<std::size_t, Values::Value> all;
    for (const Values::Value& value : under.values) all.insert_or_assign(value.index, value);
    for (const Values::Value& value : over.values) all.insert_or_assign(value.index, value);
    auto out = std::make_shared<Values>();
    out->parameters = under.parameters;
    out->values.reserve(all.size());
    for (const auto& [index, value] : all) out->values.push_back(value);
    return out;
}

void join(Slot& first, const Slot& next) {
    const Values* const was = only_values(first.before);
    const Values* const then = only_values(next.after);
    if (was != nullptr && then != nullptr) {
        const auto before = std::static_pointer_cast<const Values>(merged(*only_values(next.before), *was));
        const auto after = std::static_pointer_cast<const Values>(merged(*only_values(first.after), *then));
        auto earlier = std::make_shared<Values>();
        auto later = std::make_shared<Values>();
        earlier->parameters = later->parameters = before->parameters;
        for (std::size_t i = 0; i < before->values.size(); ++i) {
            if (same_value(before->values[i], after->values[i])) continue;
            earlier->values.push_back(before->values[i]);
            later->values.push_back(after->values[i]);
        }
        first.before = earlier->values.empty() ? nullptr : State(std::move(earlier));
        first.after = later->values.empty() ? nullptr : State(std::move(later));
        return;
    }
    if (was != nullptr && next.before) first.before = with_values(first.section, *next.before, *was);
    first.after = then != nullptr ? with_values(first.section, *first.after, *then) : next.after;
}

}  // namespace

std::vector<Slot> joined_slots(std::vector<Slot> first, const std::vector<Slot>& then) {
    for (const Slot& next : then) {
        const auto held = std::find_if(first.begin(), first.end(), [&next](const Slot& slot) {
            return slot.entity == next.entity && slot.section == next.section;
        });
        if (held == first.end()) first.push_back(next);
        else join(*held, next);
    }
    std::erase_if(first, [](Slot& slot) { return (!slot.before && !slot.after) || !differs(slot); });
    return first;
}

namespace {

// A scan linked online names a folder that is not in the project (check_linked_scan_declaration), and a save can have
// put copies in the one the step names.
void free_linked_folder(Project& project) {
    if (project.path.empty() || linked_scan_experiment(project) == nullptr) return;
    const std::string named = project.sequential_fit.data_dir;
    std::error_code unread;
    const std::filesystem::path root(project.path);
    for (int n = 2; std::filesystem::exists(root / project.sequential_fit.data_dir, unread); ++n)
        project.sequential_fit.data_dir = named + "_" + std::to_string(n);
}

// The objects `order` names, in its order: the ones the project holds, and new ones made from the changes.
template <typename T, typename Owner>
std::vector<std::shared_ptr<T>> arranged(const ItemVec<T>& live, const std::vector<std::uint64_t>& order,
                                         const std::vector<Slot>& changes, Side side, const std::string& from,
                                         const std::string& to) {
    std::vector<std::shared_ptr<T>> out;
    out.reserve(order.size());
    for (const std::uint64_t entity : order) {
        const auto held = std::find_if(live.begin(), live.end(),
                                       [entity](const auto& item) { return item->entity.value() == entity; });
        if (held != live.end()) {
            out.push_back(*held);
            continue;
        }
        auto made = std::make_shared<T>();
        made->entity.take(entity);
        bool any = false;
        for (const Slot& slot : changes) {
            if (slot.entity != entity) continue;
            const auto& state = side == Side::Before ? slot.before : slot.after;
            if (!state || (side == Side::Before ? slot.after : slot.before))
                throw std::invalid_argument(
                    "a structure or an experiment the step changed is no longer in the project");
            static_cast<const PartState<Owner>&>(*state).fill(*made, from, to);
            any = true;
        }
        if (!any) throw std::invalid_argument("a structure or an experiment of the step is no longer in the project");
        out.push_back(std::move(made));
    }
    return out;
}

template <typename T>
std::vector<std::shared_ptr<T>> listed(const ItemVec<T>& items) {
    return {items.begin(), items.end()};
}

template <typename Owner>
void prepare_slot(const SectionState& state, Section section, Owner& owner, const std::string& from,
                  const std::string& to, std::vector<std::unique_ptr<Prepared>>& parts,
                  std::vector<std::pair<Parameter*, const Values::Value*>>& values) {
    if (const auto* changed = dynamic_cast<const Values*>(&state)) {
        const std::vector<Parameter*> live = live_parameters(owner, section);
        if (live.size() != changed->parameters)
            throw std::invalid_argument("the parameters the step changed are no longer the project's");
        for (const Values::Value& value : changed->values) {
            live[value.index]->given.reserve(value.given.size());  // so that writing it back cannot fail
            values.emplace_back(live[value.index], &value);
        }
        return;
    }
    parts.push_back(static_cast<const PartState<Owner>&>(state).prepare(owner, from, to));
}

// The saved reports go back row by row: a row the step changed returns unless a later save wrote that report again, and
// every other row stays.
struct ReportRows final : Prepared {
    Project* into;
    ItemVec<ReportFile> rows;

    ReportRows(Project& project, const SectionState& from, const SectionState& to) : into(&project) {
        using Rows = std::map<std::string, ReportFile>;
        const auto listed_in = [](const SectionState& state) -> const ItemVec<ReportFile>& {
            return std::get<0>(static_cast<const Whole<Section::ReportFiles, Project>&>(state).held);
        };
        const auto by_name = [](const ItemVec<ReportFile>& items) {
            Rows out;
            for (const auto& row : items) out.emplace(row->name.value(), *row);
            return out;
        };
        const auto find = [](const Rows& in, const std::string& name) -> const ReportFile* {
            const auto found = in.find(name);
            return found == in.end() ? nullptr : &found->second;
        };
        const auto same = [](const ReportFile* a, const ReportFile* b) {
            if (a == nullptr || b == nullptr) return a == b;
            return a->format == b->format && a->saved == b->saved &&
                   a->project_last_modified == b->project_last_modified && a->digest == b->digest;
        };
        const Rows was = by_name(listed_in(from));
        const Rows wanted = by_name(listed_in(to));
        const Rows now = by_name(project.report_files);
        const auto returns = [&](const std::string& name) {
            const ReportFile* left = find(was, name);
            return !same(left, find(wanted, name)) && same(left, find(now, name));
        };
        std::vector<ItemVec<ReportFile>::Ptr> out;
        for (const auto& row : project.report_files) {
            const std::string& name = row->name.value();
            const ReportFile* const back = returns(name) ? find(wanted, name) : find(now, name);
            if (back != nullptr) out.push_back(std::make_shared<ReportFile>(*back));
        }
        // A row that comes back goes after the one it followed.
        std::string previous;
        for (const auto& row : listed_in(to)) {
            const std::string name = row->name.value();
            if (find(now, name) == nullptr && returns(name)) {
                auto at = out.begin();
                if (!previous.empty()) {
                    at = std::find_if(out.begin(), out.end(),
                                      [&previous](const auto& held) { return held->name.value() == previous; });
                    if (at != out.end()) ++at;
                }
                out.insert(at, std::make_shared<ReportFile>(*row));
            }
            previous = name;
        }
        rows.assign(std::move(out));
    }
    void write() noexcept override { into->report_files = std::move(rows); }
};

// An alias the step brings back names its parameter by path: one renamed or removed since is no longer there to name.
// A step that also puts rows or names back brings the parameter with them.
void check_aliases(Project& project, const std::vector<Slot>& changes, Side side) {
    const Whole<Section::Relations, Project>* relations = nullptr;
    for (const Slot& slot : changes) {
        const auto& state = side == Side::Before ? slot.before : slot.after;
        if (slot.section == Section::Relations) {
            relations = dynamic_cast<const Whole<Section::Relations, Project>*>(state.get());
        } else if (slot.section == Section::Order ||
                   (slot.entity != 0 && dynamic_cast<const Values*>(state.get()) == nullptr)) {
            return;
        }
    }
    if (relations == nullptr) return;
    std::set<std::string> held;
    for (const auto& alias : project.aliases) held.insert(alias->parameter_unique_name.value());
    std::set<std::string> named;
    for (const auto& alias : std::get<0>(relations->held)) {
        const std::string& name = alias->parameter_unique_name.value();
        if (held.contains(name)) continue;
        if (named.empty())
            for (const NamedSlot& slot : named_slots(project)) named.insert(slot.unique_name);
        if (!named.contains(name))
            throw std::invalid_argument("undo: the parameter '" + name + "' is no longer in the project");
    }
}

}  // namespace

void restore_slots(Project& project, const std::vector<Slot>& changes, Side side, const std::string& folder) {
    const std::string to = link_folder(project);
    const auto wanted = [side](const Slot& slot) -> const std::shared_ptr<const SectionState>& {
        return side == Side::Before ? slot.before : slot.after;
    };
    const auto present = [side](const Slot& slot) -> const std::shared_ptr<const SectionState>& {
        return side == Side::Before ? slot.after : slot.before;
    };

    check_aliases(project, changes, side);

    // 1. Which objects there will be. Each is there now exactly when the step's other side had it.
    const std::vector<std::shared_ptr<Structure>> structures_before = listed(project.structures);
    const std::vector<std::shared_ptr<BraggPdExperiment>> experiments_before = listed(project.experiments);
    std::vector<std::shared_ptr<Structure>> structures = structures_before;
    std::vector<std::shared_ptr<BraggPdExperiment>> experiments = experiments_before;
    bool rearranged = false;
    for (const Slot& slot : changes) {
        if (slot.section != Section::Order) continue;
        const auto& now = static_cast<const Order&>(*present(slot));
        const auto& then = static_cast<const Order&>(*wanted(slot));
        const auto held = [](const auto& items, const std::vector<std::uint64_t>& order) {
            return std::equal(items.begin(), items.end(), order.begin(), order.end(),
                              [](const auto& item, std::uint64_t entity) { return item->entity.value() == entity; });
        };
        if (!held(project.structures, now.structures) || !held(project.experiments, now.experiments))
            throw std::invalid_argument("the structures or experiments of the step are no longer the project's");
        structures = arranged<Structure, Structure>(project.structures, then.structures, changes, side, folder, to);
        experiments = arranged<BraggPdExperiment, ExperimentBase>(project.experiments, then.experiments, changes, side,
                                                                  folder, to);
        rearranged = true;
    }

    // 2. Everything that is written into the objects that stay, made first.
    std::vector<std::unique_ptr<Prepared>> parts;
    std::vector<std::pair<Parameter*, const Values::Value*>> values;
    std::vector<std::pair<ItemKey*, std::string>> names;
    parts.reserve(changes.size());
    for (const Slot& slot : changes) {
        if (slot.section == Section::Order || !wanted(slot) || !present(slot)) continue;
        if (slot.section == Section::ReportFiles) {
            parts.push_back(std::make_unique<ReportRows>(project, *present(slot), *wanted(slot)));
            continue;
        }
        if (slot.entity == 0) {
            prepare_slot<Project>(*wanted(slot), slot.section, project, folder, to, parts, values);
            continue;
        }
        const auto in = [&slot](const auto& items) {
            return std::find_if(items.begin(), items.end(),
                                [&slot](const auto& item) { return item->entity.value() == slot.entity; });
        };
        if (kStructureSections.has(slot.section)) {
            const auto found = in(structures_before);
            if (found == structures_before.end())
                throw std::invalid_argument("a structure of the step is no longer in the project");
            if (slot.section == Section::StructureName) {
                const auto& name = static_cast<const Whole<Section::StructureName, Structure>&>(*wanted(slot));
                names.emplace_back(&(*found)->name, std::get<0>(name.held).value());
            } else {
                prepare_slot<Structure>(*wanted(slot), slot.section, **found, folder, to, parts, values);
            }
        } else {
            const auto found = in(experiments_before);
            if (found == experiments_before.end())
                throw std::invalid_argument("an experiment of the step is no longer in the project");
            if (slot.section == Section::ExperimentName) {
                const auto& name = static_cast<const Whole<Section::ExperimentName, ExperimentBase>&>(*wanted(slot));
                names.emplace_back(&(*found)->name, std::get<0>(name.held).value());
            } else {
                prepare_slot<ExperimentBase>(*wanted(slot), slot.section, **found, folder, to, parts, values);
            }
        }
    }

    // 3. The collections and names, which can refuse: what they did goes back. The objects that go leave first, so a
    // name they had is free.
    std::vector<std::pair<ItemKey*, std::string>> renamed;
    renamed.reserve(names.size());
    try {
        if (rearranged) {
            const auto staying = [](const auto& now, const auto& then) {
                auto out = now;
                std::erase_if(out, [&then](const auto& item) {
                    return std::find(then.begin(), then.end(), item) == then.end();
                });
                return out;
            };
            project.experiments.assign(staying(experiments_before, experiments));
            project.structures.assign(staying(structures_before, structures));
        }
        for (const auto& [key, name] : names) {
            std::string was = key->value();
            *key = name;
            renamed.emplace_back(key, std::move(was));
        }
        if (rearranged) {
            project.structures.assign(structures);
            project.experiments.assign(experiments);
        }
    } catch (...) {
        if (rearranged) {
            project.experiments.assign({});
            project.structures.assign({});
        }
        for (auto at = renamed.rbegin(); at != renamed.rend(); ++at) *at->first = at->second;
        if (rearranged) {
            project.structures.assign(structures_before);
            project.experiments.assign(experiments_before);
        }
        throw;
    }

    // 4. Nothing from here on can fail. A rename above carried the links and relations along; where the step holds
    // them they are written as they were.
    for (const auto& part : parts) part->write();
    for (const auto& [parameter, value] : values) write_value(*parameter, *value);
    if (std::any_of(changes.begin(), changes.end(), [](const Slot& slot) {
            return slot.section == Section::Scan || slot.section == Section::DataSource;
        }))
        free_linked_folder(project);
}

// --- The history ---

const History::Step* History::find(Id id) const noexcept {
    for (const auto* stack : {&undo_, &redo_}) {
        const auto found = std::find_if(stack->begin(), stack->end(), [id](const Step& step) { return step.id == id; });
        if (found != stack->end()) return &*found;
    }
    return nullptr;
}
History::Step* History::find(Id id) noexcept { return const_cast<Step*>(std::as_const(*this).find(id)); }

void History::mark_changed() noexcept {
    revision_ = next_revision_++;
    redo_.clear();
    unsettled_.clear();
}

History::Id History::commit(Step step) {
    if (step.empty()) return 0;
    step.id = next_id_++;
    step.from = revision_;
    step.to = next_revision_++;
    const Id id = step.id;
    const Revision to = step.to;
    unsettled_.push_back({id, trial_ && trial_->trimmed, std::move(redo_), {}});
    redo_.clear();
    undo_.push_back(std::move(step));
    revision_ = to;
    trim();
    return id;
}

bool History::amend(Id id, std::vector<Slot> changes) {
    if (undo_.empty() || undo_.back().id != id || undo_.back().to != revision_) return false;
    undo_.back().changes = std::move(changes);
    if (undo_.back().empty()) return take_back(id);
    trim();
    return true;
}

bool History::extend(Id id, std::vector<Slot> changes) {
    if (undo_.empty() || undo_.back().id != id || undo_.back().to != revision_) return false;
    undo_.back().to = revision_ = next_revision_++;
    return amend(id, std::move(changes));
}

namespace {

// A row the edit changed, added or removed is in `rows` as the edit left it.
template <typename T>
void follow(ItemVec<T>& rows, const ItemVec<T>& was, const ItemVec<T>& is) {
    if constexpr (requires(const T& row) { KeyTraits<T>::key(row); }) {
        const auto place = [](const ItemVec<T>& in, const std::string& key) {
            std::size_t at = 0;
            while (at < in.size() && KeyTraits<T>::key(*in[at]).value() != key) ++at;
            return at;
        };
        for (const auto& row : was) {
            const std::string key = KeyTraits<T>::key(*row).value();
            const std::size_t held = place(rows, key);
            const std::size_t left = place(is, key);
            if (held == rows.size()) continue;
            if (left == is.size()) rows.erase_at(held);
            else if (!same_shape(*row, *is[left])) rows.replace_at(held, std::make_shared<T>(*is[left]));
        }
        for (const auto& row : is) {
            const std::string key = KeyTraits<T>::key(*row).value();
            if (place(was, key) != was.size()) continue;
            const std::size_t held = place(rows, key);
            if (held == rows.size()) rows.push_back(std::make_shared<T>(*row));
            else rows.replace_at(held, std::make_shared<T>(*row));
        }
    } else if (!same_shape(was, is)) {
        rows = is;
    }
}

template <Section S>
State followed(const State& state, const Slot& edit) {
    using Of = Whole<S, Project>;
    auto out = std::static_pointer_cast<Of>(static_cast<const Of&>(*state).copy());
    const auto& was = static_cast<const Of&>(*edit.before);
    const auto& is = static_cast<const Of&>(*edit.after);
    [&]<std::size_t... I>(std::index_sequence<I...>) {
        (follow(std::get<I>(out->held), std::get<I>(was.held), std::get<I>(is.held)), ...);
    }(std::make_index_sequence<std::tuple_size_v<typename Of::Held>>());
    return out;
}

State without(const State& state, const std::set<std::uint64_t>& gone) {
    auto out = std::make_shared<Order>();
    const auto& from = static_cast<const Order&>(*state);
    const auto stays = [&gone](std::uint64_t entity) { return !gone.contains(entity); };
    std::copy_if(from.structures.begin(), from.structures.end(), std::back_inserter(out->structures), stays);
    std::copy_if(from.experiments.begin(), from.experiments.end(), std::back_inserter(out->experiments), stays);
    return out;
}

// The parameters a fit varied, by the list its record holds (ADR-0154), each by its place in the project's parts as they
// are now. A step's part with other parameters has no place here, and there only a start with an uncertainty is a fit's.
class Fitted {
   public:
    explicit Fitted(const Project& project) {
        Project& live = const_cast<Project&>(project);  // only read
        std::map<const Parameter*, std::pair<Part, std::size_t>> places;
        const auto take = [&]<typename Owner>(Owner& owner, std::uint64_t entity) {
            for (unsigned at = 0; at < static_cast<unsigned>(Section::Count); ++at) {
                const auto section = static_cast<Section>(at);
                if (section == Section::Order || !sections_of<Owner>().has(section)) continue;
                const std::vector<Parameter*> parameters = live_parameters(owner, section);
                if (parameters.empty()) continue;
                sizes_[{entity, section}] = parameters.size();
                for (std::size_t i = 0; i < parameters.size(); ++i)
                    places.emplace(parameters[i], std::pair(Part{entity, section}, i));
            }
        };
        take(live, 0);
        for (const auto& structure : live.structures) take(*structure, structure->entity.value());
        for (const auto& experiment : live.experiments)
            take(static_cast<ExperimentBase&>(*experiment), experiment->entity.value());
        for (const NamedSlot& slot : named_slots(live))
            if (const auto place = places.find(slot.parameter); place != places.end())
                named_.emplace(slot.unique_name, place->second);
    }
    // Reads the list of a step's or an edit's state of the record.
    void read(const State& record) {
        fitted_.clear();
        const auto* const whole = dynamic_cast<const Whole<Section::FitRecord, Project>*>(record.get());
        if (whole == nullptr) return;
        for (const auto& row : std::get<decltype(FitResultRecord::members)>(whole->held))
            if (const auto place = named_.find(row->unique_name.value()); place != named_.end())
                fitted_.insert(place->second);
    }
    bool has(std::uint64_t entity, Section section, std::size_t parameters, std::size_t index) const {
        if (section == Section::FitShare) return true;  // an intensity's start is always a fit's
        const auto size = sizes_.find({entity, section});
        return size != sizes_.end() && size->second == parameters && fitted_.contains({{entity, section}, index});
    }

   private:
    using Part = std::pair<std::uint64_t, Section>;
    std::map<Part, std::size_t> sizes_;  // each part's parameters
    std::map<std::string, std::pair<Part, std::size_t>> named_;
    std::set<std::pair<Part, std::size_t>> fitted_;
};

// What a fit leaves on a parameter, taken off as clear_fit_result takes it off the project.
void unmark(Parameter& parameter, bool fitted) {
    detail::clear_undefined_uncertainty(parameter);
    detail::clear_fit_start(parameter, fitted);
}
Values::Value unmarked(const Values::Value& value, bool fitted) {
    Parameter parameter;
    write_value(parameter, value);
    unmark(parameter, fitted);
    return value_of(parameter, value.index);
}
State unmarked(std::uint64_t entity, Section section, const State& state, const Fitted& fitted) {
    if (!state || section == Section::Order || sourced(state) != nullptr) return state;
    if (const Values* const held = only_values(state)) {
        auto out = std::make_shared<Values>();
        out->parameters = held->parameters;
        out->values.reserve(held->values.size());
        for (const Values::Value& value : held->values)
            out->values.push_back(unmarked(value, fitted.has(entity, section, held->parameters, value.index)));
        return out;
    }
    const auto whole = [&]<typename Owner>(std::type_identity<Owner> /*owner*/) -> State {
        std::shared_ptr<PartState<Owner>> out = static_cast<const PartState<Owner>&>(*state).copy();
        const std::vector<Parameter*> parameters = out->parameters();
        for (std::size_t i = 0; i < parameters.size(); ++i)
            unmark(*parameters[i], fitted.has(entity, section, parameters.size(), i));
        return out;
    };
    if (kProjectSections.has(section)) return whole(std::type_identity<Project>{});
    if (kStructureSections.has(section)) return whole(std::type_identity<Structure>{});
    return whole(std::type_identity<ExperimentBase>{});
}

// Whether the edit only took a removed fit's marks off the part: no parameter of it was edited. `fitted` is that fit's.
bool only_unmarks(const Slot& slot, const Fitted& fitted) {
    const Values* const was = only_values(slot.before);
    const Values* const is = only_values(slot.after);
    return was != nullptr && is != nullptr &&
           std::equal(was->values.begin(), was->values.end(), is->values.begin(), is->values.end(),
                      [&](const Values::Value& a, const Values::Value& b) {
                          const bool varied = fitted.has(slot.entity, slot.section, was->parameters, a.index);
                          return a.index == b.index && same_value(unmarked(a, varied), b);
                      });
}

// Takes the marks off both sides of a step whose fit is gone, as its record goes: `before` and `after` are the fits
// recorded there. Whether the step still changes the part.
bool unmark(Slot& slot, const Fitted& before, const Fitted& after) {
    slot.before = unmarked(slot.entity, slot.section, slot.before, before);
    slot.after = unmarked(slot.entity, slot.section, slot.after, after);
    const Values* const was = only_values(slot.before);
    const Values* const is = only_values(slot.after);
    if (was == nullptr || is == nullptr) return differs(slot);
    auto earlier = std::make_shared<Values>();
    auto later = std::make_shared<Values>();
    earlier->parameters = later->parameters = was->parameters;
    for (std::size_t i = 0; i < was->values.size(); ++i) {
        if (same_value(was->values[i], is->values[i])) continue;
        earlier->values.push_back(was->values[i]);
        later->values.push_back(is->values[i]);
    }
    if (earlier->values.empty()) return false;
    slot.before = std::move(earlier);
    slot.after = std::move(later);
    return true;
}

// The part of an experiment as the project holds it.
State part_now(const Project& project, std::uint64_t entity, Section section) {
    Project& live = const_cast<Project&>(project);  // only read
    for (const auto& experiment : live.experiments)
        if (experiment->entity.value() == entity) return whole(static_cast<ExperimentBase&>(*experiment), section);
    return nullptr;
}

// Whether two states of an experiment's part hold the same parameters: every field that is not a parameter is the same,
// apart from the instrument's description and the phases' results of a fit, which say nothing of what a parameter is.
bool same_parameters(Section section, const SectionState& a, const SectionState& b) {
    const auto plain = [section](const SectionState& state) {
        auto out = static_cast<const PartState<ExperimentBase>&>(state).copy();
        if (section == Section::Instrument) {
            auto& held = static_cast<Whole<Section::Instrument, ExperimentBase>&>(*out).held;
            std::get<0>(held).name.clear();
            std::get<0>(held).facility.clear();
            std::get<6>(held) = false;  // description_chosen
        } else if (section == Section::Links) {
            for (const auto& link : std::get<0>(static_cast<Whole<Section::Links, ExperimentBase>&>(*out).held))
                std::apply([&link](auto... result) { ((*link.*result = {}), ...); }, FitResultPhaseCategory::columns);
        }
        return out;
    };
    return plain(a)->same(*plain(b));
}

// The parameters an edit left as they were in a part it changed otherwise.
struct LeftInPart {
    State now;               // the part after the edit
    std::vector<bool> kept;  // by a parameter's place in it
    bool unmarked = false;   // the edit took a fit's marks off some of them
    bool ended = false;      // a step changed more than values, so the older ones are of other parameters
};
using Left = std::map<std::pair<std::uint64_t, Section>, LeftInPart>;

Left left_by(const std::vector<Slot>& edit, const Project& project, const Fitted& fitted) {
    Left out;
    const auto parameters = [](const State& state) {
        return static_cast<const PartState<ExperimentBase>&>(*state).parameters();
    };
    for (const Slot& slot : edit) {
        if (!slot.before || !slot.after || !kAnyExperimentSection.has(slot.section) ||
            slot.section == Section::Background || slot.section == Section::Data || only_unmarks(slot, fitted))
            continue;
        LeftInPart left;
        left.now = part_now(project, slot.entity, slot.section);
        if (!left.now) continue;
        const std::vector<Parameter*> is = parameters(left.now);
        const auto keep = [&](std::size_t at, const Values::Value& before, const Values::Value& after) {
            const bool same = same_value(before, after);
            left.kept[at] =
                same || same_value(unmarked(before, fitted.has(slot.entity, slot.section, is.size(), at)), after);
            left.unmarked = left.unmarked || (left.kept[at] && !same);
        };
        left.kept.assign(is.size(), true);
        if (const Values* const was = only_values(slot.before)) {
            if (was->parameters != is.size()) continue;
            for (const Values::Value& value : was->values) keep(value.index, value, value_of(*is[value.index], value.index));
        } else {
            if (!same_parameters(slot.section, *slot.before, *left.now)) continue;
            const std::vector<Parameter*> before = parameters(slot.before);
            for (std::size_t i = 0; i < is.size(); ++i) keep(i, value_of(*before[i], i), value_of(*is[i], i));
        }
        out.emplace(std::pair(slot.entity, slot.section), std::move(left));
    }
    return out;
}

// Keeps of a step's change of a part only the values of the parameters the edit left. Whether any is there.
bool keep_left(Slot& slot, LeftInPart& left) {
    if (left.ended) return false;
    left.ended = true;  // unless only values changed
    if (!slot.before || !slot.after) return false;
    if (only_values(slot.before) == nullptr && only_values(slot.after) == nullptr) {
        if (!same_parameters(slot.section, *slot.before, *slot.after) ||
            !same_parameters(slot.section, *slot.after, *left.now))
            return false;
        const auto all = [](const SectionState& state) {
            const std::vector<Parameter*> parameters = static_cast<const PartState<ExperimentBase>&>(state).parameters();
            auto out = std::make_shared<Values>();
            out->parameters = parameters.size();
            out->values.reserve(parameters.size());
            for (std::size_t i = 0; i < parameters.size(); ++i) out->values.push_back(value_of(*parameters[i], i));
            return out;
        };
        slot.before = all(*slot.before);
        slot.after = all(*slot.after);
    }
    const Values* const was = only_values(slot.before);
    const Values* const is = only_values(slot.after);
    if (was == nullptr || is == nullptr || was->parameters != left.kept.size()) return false;
    left.ended = false;
    auto earlier = std::make_shared<Values>();
    auto later = std::make_shared<Values>();
    earlier->parameters = later->parameters = was->parameters;
    for (std::size_t i = 0; i < was->values.size(); ++i) {
        if (!left.kept[was->values[i].index] || same_value(was->values[i], is->values[i])) continue;
        earlier->values.push_back(was->values[i]);
        later->values.push_back(is->values[i]);
    }
    if (earlier->values.empty()) return false;
    slot.before = std::move(earlier);
    slot.after = std::move(later);
    return true;
}

// Takes out of a step what the edit changed. Whether anything went. The steps are given newest first. What a step still
// holds of a part the edit changed:
// - a structure or an experiment the edit brought or took: nothing;
// - the record of the fit and the experiments' share of it: nothing, once the data or the record changed;
// - the order of the structures and experiments: all but the ones brought or taken;
// - relations and experiment sets: the rows the edit did not touch;
// - an experiment's part: the values of the parameters the edit left alone, from the newest step back to the first one
//   that changed more than values there (another size model, another profile), whose parameters are not these;
// - the background, whose points are the data's, a structure's part, which its symmetry ties, and a project's: nothing.
// A part the edit did not change stays whole. Where the edit removed the fit, its marks go from every step. `removed` is
// that fit's list, and `fitted` the one after the step, which becomes the one before it.
bool strip(std::vector<Slot>& changes, const std::vector<Slot>& edit, Left& left, const Fitted& removed, Fitted& fitted) {
    std::set<std::uint64_t> gone;  // brought or taken by the edit
    bool data = false;
    bool unmarks = false;  // it removed the last fit, whose marks then go from the step too
    for (const Slot& slot : edit) {
        if (slot.entity != 0 && (!slot.before || !slot.after)) gone.insert(slot.entity);
        unmarks = unmarks || only_unmarks(slot, removed);
        data = data || slot.section == Section::Data || slot.section == Section::FitRecord;
    }
    for (const auto& [part, parameters] : left) unmarks = unmarks || parameters.unmarked;
    const std::size_t held = changes.size();
    bool taken = false;
    Fitted before = fitted;
    if (const auto record = std::ranges::find(changes, Section::FitRecord, &Slot::section); record != changes.end()) {
        fitted.read(record->after);
        before.read(record->before);
    }
    const auto step_unmarked = [&](Slot& slot) { return unmark(slot, before, fitted); };
    std::erase_if(changes, [&](Slot& slot) {
        if (gone.contains(slot.entity)) return true;
        if (data && (slot.section == Section::FitRecord || slot.section == Section::FitShare)) return true;
        if (slot.section == Section::Order) {
            slot.before = without(slot.before, gone);
            slot.after = without(slot.after, gone);
            return !differs(slot);
        }
        const auto changed = std::find_if(edit.begin(), edit.end(), [&slot, &removed](const Slot& each) {
            return each.entity == slot.entity && each.section == slot.section && !only_unmarks(each, removed);
        });
        if (changed == edit.end()) return unmarks && !step_unmarked(slot);
        if (slot.section != Section::Relations && slot.section != Section::Sets) {
            taken = true;
            const auto part = left.find({slot.entity, slot.section});
            return part == left.end() || !keep_left(slot, part->second) || (unmarks && !step_unmarked(slot));
        }
        const auto rows = [&](const State& state) {
            return slot.section == Section::Relations ? followed<Section::Relations>(state, *changed)
                                                      : followed<Section::Sets>(state, *changed);
        };
        slot.before = rows(slot.before);
        slot.after = rows(slot.after);
        return !differs(slot);
    });
    fitted = std::move(before);
    return taken || changes.size() != held;
}

// Whether every parameter a relation sets has the value the relation gives.
bool relations_followed(const Project& project) {
    Project completed(project);
    if (!apply_relations(completed)) return true;  // none to follow, and a problem is counted apart
    const std::vector<NamedSlot> is = named_slots(const_cast<Project&>(project));  // only read
    const std::vector<NamedSlot> given = named_slots(completed);
    return std::equal(is.begin(), is.end(), given.begin(), given.end(), [](const NamedSlot& a, const NamedSlot& b) {
        const double x = a.parameter->value.get();
        const double y = b.parameter->value.get();
        return a.unique_name == b.unique_name && (same_shape(x, y) || std::abs(x - y) <= 1e-7 * std::abs(y));
    });
}

}  // namespace

namespace {

// The steps without what the edit changed, back to the first one that no longer leads from one valid state to the next.
std::vector<History::Step> left_steps(std::vector<History::Step> steps, const Project& project,
                                      const std::vector<Slot>& changes, Left left, const Fitted& removed) {
    using Step = History::Step;
    Fitted fitted = removed;
    for (auto step = steps.rbegin(); step != steps.rend(); ++step)
        step->partly = strip(step->changes, changes, left, removed, fitted) || step->partly;
    std::erase_if(steps, [](const Step& step) { return step.changes.empty(); });
    if (steps.empty()) return steps;

    Project probe(project);
    for (const auto& experiment : probe.experiments) {
        experiment->data.reset();
        experiment->reflections.reset();
        experiment->carried_reflections.reset();
        experiment->carried_calculation = false;
    }
    // The probe holds no data, so a load's step is walked without it too.
    std::vector<std::vector<Slot>> walked;
    walked.reserve(steps.size());
    for (Step& step : steps) {
        std::vector<DataRead> none;
        for (const Side side : {Side::Before, Side::After})
            for (const DataToRead& each : data_to_read(step.changes, side)) none.push_back({each.entity, {}});
        if (!none.empty()) walked.push_back(with_data(with_data(step.changes, Side::Before, none), Side::After, none));
        else walked.push_back(step.changes);
    }
    const std::vector<std::string> known = relation_problems(probe);
    const bool followed = relations_followed(probe);
    Capture at = capture(probe, Footprint::document());
    std::size_t first = steps.size();
    while (first > 0) {
        const Step& step = steps[first - 1];
        const std::vector<Slot>& moved = walked[first - 1];
        try {
            restore_slots(probe, moved, Side::Before, step.folder);
            if (!added_problems(known, relation_problems(probe)).empty()) break;
            if (followed && !relations_followed(probe)) break;
            Capture earlier = capture(probe, Footprint::document());
            restore_slots(probe, moved, Side::After, step.folder);
            if (!changed_slots(at, capture(probe, Footprint::document())).empty()) break;
            restore_slots(probe, moved, Side::Before, step.folder);
            at = std::move(earlier);
        } catch (const std::exception&) {
            break;
        }
        --first;
    }
    steps.erase(steps.begin(), steps.begin() + static_cast<std::ptrdiff_t>(first));
    return steps;
}

}  // namespace

std::vector<History::Step> History::after_one_way(std::vector<Step> steps, const Project& project,
                                                  const std::vector<Slot>& changes) {
    Fitted removed(project);
    if (const auto record = std::ranges::find(changes, Section::FitRecord, &Slot::section); record != changes.end())
        removed.read(record->before);
    Left left = left_by(changes, project, removed);
    if (left.empty()) return left_steps(std::move(steps), project, changes, {}, removed);
    std::vector<Step> kept = left_steps(steps, project, changes, std::move(left), removed);
    if (kept.size() == steps.size()) return kept;
    // A kept value can break a relation with one the edit changed. The changed parts then go whole, all of them, where
    // more steps stay that way.
    std::vector<Step> without_parts = left_steps(std::move(steps), project, changes, {}, removed);
    return without_parts.size() > kept.size() ? without_parts : kept;
}

void History::commit_one_way(std::vector<Step> left) noexcept {
    undo_ = std::move(left);
    redo_.clear();
    unsettled_.clear();
    revision_ = next_revision_++;
    for (Step& step : undo_) {
        step.from = revision_;
        step.to = revision_ = next_revision_++;
    }
    if (!shown_) return;
    // The older steps are changed for good, whichever way the shown fit ends.
    auto older = std::make_shared<History>(*shown_);
    std::vector<Step> kept;
    for (const Step& step : undo_)
        if (step.id < older->next_id_) kept.push_back(step);
    older->follow(*this);
    older->commit_one_way(std::move(kept));
    next_revision_ = older->next_revision_;
    shown_ = std::move(older);
}

bool History::take_back(Id id) {
    if (undo_.empty() || undo_.back().id != id || undo_.back().to != revision_) return false;
    revision_ = undo_.back().from;
    undo_.pop_back();
    if (!unsettled_.empty() && unsettled_.back().id == id) {
        Unsettled held = std::move(unsettled_.back());
        unsettled_.pop_back();
        undo_.insert(undo_.begin() + static_cast<std::ptrdiff_t>(trial_ ? trial_->older : 0),
                     std::make_move_iterator(held.gone.begin()), std::make_move_iterator(held.gone.end()));
        redo_ = std::move(held.redo);
        if (trial_) trial_->trimmed = held.trimmed;
    }
    return true;
}

void History::settle(Id id) noexcept {
    // The steps before it are settled with it: it was made on what they left.
    std::erase_if(unsettled_, [id](const Unsettled& each) { return each.id <= id; });
}

void History::undone(Id id) {
    if (undo_.empty() || undo_.back().id != id) throw std::logic_error("edi history: only the newest step is undone");
    redo_.reserve(redo_.size() + 1);
    revision_ = undo_.back().from;
    redo_.push_back(std::move(undo_.back()));
    undo_.pop_back();
    std::erase_if(unsettled_, [id](const Unsettled& each) { return each.id >= id; });
}

void History::redone(Id id) {
    if (redo_.empty() || redo_.back().id != id) throw std::logic_error("edi history: only the next step is redone");
    undo_.reserve(undo_.size() + 1);
    revision_ = redo_.back().to;
    undo_.push_back(std::move(redo_.back()));
    redo_.pop_back();
}

void History::drop(Id id) {
    for (auto* stack : {&undo_, &redo_}) std::erase_if(*stack, [id](const Step& step) { return step.id == id; });
    settle(id);
    if (shown_ && shown_->find(id) != nullptr) {
        auto older = std::make_shared<History>(*shown_);
        older->drop(id);
        shown_ = std::move(older);
    }
}

void History::drop_after(Id id) {
    std::erase_if(undo_, [id](const Step& step) { return step.id > id; });
    unsettled_.clear();
    // The project is back where the step led.
    if (!undo_.empty() && undo_.back().id == id) revision_ = undo_.back().to;
    if (!shown_) return;
    auto older = std::make_shared<History>(*shown_);
    older->drop_after(id);
    shown_ = std::move(older);
}

namespace {

// A link's full place; a name that is no path stays as it is.
std::string full_place(const std::string& folder, const std::string& path) {
    if (path.empty() || folder.empty()) return path;
    return (std::filesystem::path(folder) / path).lexically_normal().generic_string();
}

// Whether two links, each seen from its folder, name the same data. Neither does when there is none.
template <typename A, typename B>
bool same_link(Part<Section::DataSource> /*part*/, const A& a, const std::string& in, const B& b, const std::string& from) {
    const auto& [file_a, path_a, collection_a, digest_a, url_a, bytes_a, blocks_a, count_a, member_a, files_a, axis_a] = a;
    const auto& [file_b, path_b, collection_b, digest_b, url_b, bytes_b, blocks_b, count_b, member_b, files_b, axis_b] = b;
    if (path_a.empty() && collection_a.empty() && url_a.empty()) return false;
    return full_place(in, path_a) == full_place(from, path_b) && collection_a == collection_b && url_a == url_b &&
           member_a == member_b;
}
template <typename A, typename B>
bool same_link(Part<Section::Scan> /*part*/, const A& a, const std::string& in, const B& b, const std::string& from) {
    const std::string& folder = std::get<0>(a);
    const std::string& cached = std::get<8>(a);
    const std::string& series = std::get<10>(a);
    if (folder.empty() && cached.empty() && series.empty()) return false;
    return full_place(in, folder) == full_place(from, std::get<0>(b)) && cached == std::get<8>(b) && series == std::get<10>(b);
}

// Takes the link alone: the data's name, the scan's other settings stay.
template <typename A, typename B>
void take_link(Part<Section::DataSource> /*part*/, A&& into, const B& is) {
    [&]<std::size_t... I>(std::index_sequence<I...>) {
        ((std::get<I + 1>(into) = std::get<I + 1>(is)), ...);
    }(std::make_index_sequence<9>());
}
template <typename A, typename B>
void take_link(Part<Section::Scan> /*part*/, A&& into, const B& is) {
    std::get<0>(into) = std::get<0>(is);
    [&]<std::size_t... I>(std::index_sequence<I...>) {
        ((std::get<I + 8>(into) = std::get<I + 8>(is)), ...);
    }(std::make_index_sequence<7>());
}

// The link the save left in place of the one `held` is, or null. Data written into an experiment is that one's alone;
// a copied file is the same for every experiment.
template <Section S, typename Owner, typename Held>
const typename Whole<S, Owner>::Held* moved_to(const Held& held, std::uint64_t entity, const std::string& folder,
                                               const LinkMoves& moves) {
    const typename Whole<S, Owner>::Held* found = nullptr;
    for (const Slot& link : moves.links) {
        if (link.section != S) continue;
        const auto& was = static_cast<const Whole<S, Owner>&>(*link.before).held;
        const auto& is = static_cast<const Whole<S, Owner>&>(*link.after).held;
        if (!same_link(Part<S>{}, held, folder, was, moves.from)) continue;
        if (link.entity == entity) return &is;
        if (found == nullptr && !std::get<1>(is).empty()) found = &is;
    }
    return found;
}

template <Section S, typename Owner>
std::shared_ptr<const SectionState> rebased(const SectionState& state, std::uint64_t entity, const std::string& folder,
                                            const LinkMoves& moves) {
    auto held = static_cast<const Whole<S, Owner>&>(state).held;
    if (const auto* is = moved_to<S, Owner>(held, entity, folder, moves)) {
        take_link(Part<S>{}, held, *is);
    } else {
        std::string& path = std::get<S == Section::Scan ? 0 : 1>(held);
        path = moved_link(path, folder, moves.to);
    }
    return std::make_shared<const Whole<S, Owner>>(held, nullptr);
}

}  // namespace

LinkMoves moved_links(Project& before, Project& after) {
    LinkMoves out{link_folder(before), link_folder(after), {}};
    out.links.push_back({0, Section::Scan, whole(before, Section::Scan), whole(after, Section::Scan)});
    for (const auto& experiment : before.experiments) {
        const std::uint64_t entity = experiment->entity.value();
        const auto now = std::find_if(after.experiments.begin(), after.experiments.end(),
                                      [entity](const auto& item) { return item->entity.value() == entity; });
        if (now == after.experiments.end()) continue;
        ExperimentBase& was = *experiment;
        ExperimentBase& is = **now;
        out.links.push_back({entity, Section::DataSource, whole(was, Section::DataSource), whole(is, Section::DataSource)});
    }
    return out;
}

void rebase_links(Project& held, const LinkMoves& moves) {
    const std::string folder = link_folder(held);
    const auto scan = moved_to<Section::Scan, Project>(members(held, Part<Section::Scan>{}), 0, folder, moves);
    std::vector<std::pair<ExperimentBase*, const Whole<Section::DataSource, ExperimentBase>::Held*>> data;
    for (const auto& experiment : held.experiments) {
        ExperimentBase& owner = *experiment;
        if (const auto* is = moved_to<Section::DataSource, ExperimentBase>(
                members(owner, Part<Section::DataSource>{}), experiment->entity.value(), folder, moves))
            data.emplace_back(&owner, is);
    }
    adopt_save_location(held, moves.to);
    if (scan != nullptr) take_link(Part<Section::Scan>{}, members(held, Part<Section::Scan>{}), *scan);
    for (const auto& [owner, is] : data) take_link(Part<Section::DataSource>{}, members(*owner, Part<Section::DataSource>{}), *is);
}

void History::rebase(const LinkMoves& moves) {
    const auto move = [&moves](Step& step) {
        for (Slot& slot : step.changes) {
            for (auto* side : {&slot.before, &slot.after}) {
                if (!*side || dynamic_cast<const Values*>(side->get()) != nullptr) continue;
                if (slot.section == Section::Scan)
                    *side = rebased<Section::Scan, Project>(**side, 0, step.folder, moves);
                else if (slot.section == Section::DataSource)
                    *side = rebased<Section::DataSource, ExperimentBase>(**side, slot.entity, step.folder, moves);
            }
        }
        step.folder = moves.to;
        return true;
    };
    revise(move);
    for (auto* set_aside : {trial_ ? &trial_->redo : nullptr}) {
        if (set_aside == nullptr) continue;
        for (Step& step : *set_aside) move(step);
    }
}

void History::revise(const std::function<bool(Step&)>& keep) {
    std::vector<std::vector<Step>*> stacks{&undo_, &redo_};
    for (Unsettled& each : unsettled_) stacks.insert(stacks.end(), {&each.gone, &each.redo});
    for (auto* stack : stacks) std::erase_if(*stack, [&keep](Step& step) { return !keep(step); });
    if (!shown_) return;
    auto older = std::make_shared<History>(*shown_);
    older->revise(keep);
    shown_ = std::move(older);
}

void History::open_trial() {
    if (trial_) return;
    trial_.emplace();
    trial_->opened_at = revision_;
    trial_->older = undo_.size();
    trial_->redo = std::move(redo_);
    redo_.clear();
    unsettled_.clear();
}

void History::accept_trial() {
    if (!trial_) return;
    if (trial_->trimmed) undo_.erase(undo_.begin(), undo_.begin() + static_cast<std::ptrdiff_t>(trial_->older));
    // A trial that changed nothing leaves the redo steps it set aside.
    if (revision_ == trial_->opened_at) redo_ = std::move(trial_->redo);
    trial_.reset();
    trim();
}

void History::reject_trial() noexcept {
    if (!trial_) return;
    undo_.erase(undo_.begin() + static_cast<std::ptrdiff_t>(trial_->older), undo_.end());
    redo_ = std::move(trial_->redo);
    revision_ = trial_->opened_at;
    trial_.reset();
    unsettled_.clear();
    if (!shown_ || !shown_->trial_) return;
    // A shown fit inside the trial began on steps that are gone now.
    auto older = std::make_shared<History>(*shown_);
    older->reject_trial();
    shown_ = std::move(older);
}

History::Id History::open_shown() {
    if (!shown_) shown_ = std::make_shared<const History>(*this);
    return shown_->next_id_;
}

History History::set_aside() const {
    History back = *shown_;
    back.follow(*this);
    back.set_limits(limits_);
    if (settled()) back.unsettled_.clear();
    // The fit's own first edit can have opened the trial, and a user's edit can have taken it over.
    if (trial_ && !back.trial_) back.open_trial();
    else if (!trial_ && back.trial_) back.accept_trial();
    return back;
}

void History::keep_shown() {
    if (shown_) *this = set_aside();
}

void History::end_shown(const std::function<bool(const Step&)>& own) {
    if (!shown_) return;
    History back = set_aside();
    std::vector<Step> made;
    for (Step& step : undo_)
        if (step.id >= shown_->next_id_ && !step.empty() && !own(step)) made.push_back(std::move(step));
    if (!made.empty()) back.redo_.clear();  // as any new edit does
    for (Step& step : made) {
        step.from = back.revision_;
        step.to = back.revision_ = back.next_revision_++;
        back.undo_.push_back(std::move(step));
    }
    back.trim();
    *this = std::move(back);
}

void History::clear() noexcept {
    undo_.clear();
    redo_.clear();
    trial_.reset();
    unsettled_.clear();
    if (!shown_) return;
    auto older = std::make_shared<History>(*shown_);
    older->clear();
    shown_ = std::move(older);
}

void History::set_limits(Limits limits) {
    limits_ = limits;
    trim();
}

namespace {
std::size_t stack_bytes(const std::vector<const History::Step*>& steps) {
    std::set<const void*> counted;
    std::size_t out = 0;
    const auto add = [&](const auto& held) {
        if (held && counted.insert(held.get()).second) out += held->bytes();
    };
    for (const History::Step* step : steps) {
        out += sizeof(*step) + held_bytes(step->label) + held_bytes(step->folder) +
               step->changes.capacity() * sizeof(Slot);
        for (const Slot& slot : step->changes) {
            add(slot.before);
            add(slot.after);
        }
        add(step->extra);
    }
    return out;
}
}  // namespace

std::size_t History::bytes() const {
    std::vector<const Step*> all;
    all.reserve(undo_.size() + redo_.size());
    for (const Step& step : undo_) all.push_back(&step);
    for (const Step& step : redo_) all.push_back(&step);
    if (trial_) {
        for (const Step& step : trial_->redo) all.push_back(&step);
    }
    if (shown_)
        for (const auto* stack : {&shown_->undo_, &shown_->redo_})
            for (const Step& step : *stack) all.push_back(&step);
    for (const Unsettled& each : unsettled_)
        for (const auto* stack : {&each.gone, &each.redo})
            for (const Step& step : *stack) all.push_back(&step);
    return stack_bytes(all);
}

std::size_t History::bytes(const Step& step) { return stack_bytes({&step}); }

bool History::pending_full() const {
    if (unsettled_.empty()) return false;
    if (unsettled_.size() >= limits_.steps) return true;
    std::vector<const Step*> all;
    for (const auto* stack : {&undo_, &redo_})
        for (const Step& step : *stack) all.push_back(&step);
    for (const Unsettled& each : unsettled_)
        for (const auto* stack : {&each.gone, &each.redo})
            for (const Step& step : *stack) all.push_back(&step);
    return stack_bytes(all) > limits_.bytes;
}

// The oldest undo steps go first, then the redo steps furthest from the present; the step just made or moved stays.
// While a trial is open only its own steps count, against an allowance of the same size.
// A shown fit's steps go when it ends, so none makes room for them.
void History::trim() {
    if (shown_) return;
    const auto over = [this] {
        const auto first = undo_.begin() + static_cast<std::ptrdiff_t>(trial_ ? trial_->older : 0);
        std::vector<const Step*> counted;
        for (auto at = first; at != undo_.end(); ++at) counted.push_back(&*at);
        for (const Step& step : redo_) counted.push_back(&step);
        return counted.size() > 1 && (counted.size() > limits_.steps || stack_bytes(counted) > limits_.bytes);
    };
    while (over()) {
        const std::size_t older = trial_ ? trial_->older : 0;
        if (undo_.size() > older + 1 || (undo_.size() == older + 1 && redo_.empty())) {
            const auto oldest = undo_.begin() + static_cast<std::ptrdiff_t>(older);
            if (!unsettled_.empty() && unsettled_.back().id == undo_.back().id)
                unsettled_.back().gone.push_back(std::move(*oldest));
            undo_.erase(oldest);
            if (trial_) trial_->trimmed = true;
        } else {
            redo_.erase(redo_.begin());
        }
    }
    // The steps held for refused edits: those of the oldest edit first, its undo steps before its redo steps.
    const auto held_over = [this] {
        std::vector<const Step*> held;
        for (const Unsettled& each : unsettled_)
            for (const auto* stack : {&each.gone, &each.redo})
                for (const Step& step : *stack) held.push_back(&step);
        return held.size() > 1 && (held.size() > limits_.steps || stack_bytes(held) > limits_.bytes);
    };
    while (held_over()) {
        const auto oldest = std::find_if(unsettled_.begin(), unsettled_.end(), [](const Unsettled& each) {
            return !each.gone.empty() || !each.redo.empty();
        });
        if (oldest->gone.empty()) {
            oldest->redo.erase(oldest->redo.begin());
            continue;
        }
        oldest->gone.erase(oldest->gone.begin());
        // A trial that gets its steps back without this one is still a shortened one.
        for (Unsettled& each : unsettled_) each.trimmed = true;
    }
}

}  // namespace edi
