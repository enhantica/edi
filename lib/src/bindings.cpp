// SPDX-License-Identifier: BSD-3-Clause
// edi Python bindings (ADR-0009): a THIN nanobind surface over the C++ product core — no product logic
// here. Exposes the user-facing model value types + Project.calculate() (results land in
// data.intensity_calc). Pythonic sugar lives in the pure-Python layer (edi/__init__.py).

#include <nanobind/nanobind.h>
#include <algorithm>
#include <charconv>
#include <cstdint>
#include <format>
#include <iostream>
#include <nanobind/ndarray.h>
#include <nanobind/stl/array.h>
#include <nanobind/stl/filesystem.h>
#include <nanobind/stl/map.h>
#include <nanobind/stl/optional.h>
#include <nanobind/stl/pair.h>
#include <nanobind/stl/shared_ptr.h>
#include <nanobind/stl/string.h>
#include <nanobind/stl/tuple.h>
#include <nanobind/stl/unique_ptr.h>
#include <nanobind/stl/variant.h>
#include <nanobind/stl/vector.h>
#include <type_traits>

#include <array>
#include <atomic>
#include <cmath>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <system_error>
#include <deque>
#include <limits>
#include <numeric>
#include <optional>
#include <set>
#include <unordered_map>
#include <variant>
#include <vector>

#include "edi/ascii_text.hpp"
#include "edi/instrument_file.hpp"
#include "edi/sharing.hpp"
#include "canonical_encoding.hpp"
#include "fit_policy.hpp"
#include "scan_progress.hpp"
#include "edi/online_fetch.hpp"
#include "edi/linked_data.hpp"
#include "edi/online_index.hpp"
#include "edi/background_estimate.hpp"
#include "edi/data_load.hpp"
#include "edi/categories.hpp"
#include "edi/display.hpp"
#include "edi/edit.hpp"
#include "edi/edits.hpp"
#include "edi/fit_reading.hpp"
#include "edi/fittability.hpp"
#include "edi/fit_notes.hpp"
#include "edi/fit_sequence.hpp"
#include "edi/bruker_data.hpp"
#include "edi/instrument_data.hpp"
#include "edi/io.hpp"
#include "edi/magnetic_cell.hpp"
#include "edi/model.hpp"
#include "edi/parameter_spec.hpp"
#include "edi/parameter_walk.hpp"
#include "edi/pattern_export.hpp"
#include "edi/project_archive.hpp"
#include "edi/project_files.hpp"
#include "edi/project_import.hpp"
#include "edi/report.hpp"
#include "edi/report_html.hpp"
#include "edi/report_model.hpp"
#include "edi/report_save.hpp"
#include "edi/scan.hpp"
#include "edi/selectors.hpp"
#include "edi/symmetry.hpp"
#include "edi/threading.hpp"
#include "edi/validation.hpp"
#include "edi/version.hpp"

#include <iomanip>
#include <locale>
#include <map>
#include <sstream>
#include "collection_views.hpp"
#include "model_views_registry.hpp"

namespace nb = nanobind;
using namespace nb::literals;

// Core reads a narrow path in the process code page: UTF-8 on Linux and macOS, on Windows the system's
// unless its UTF-8 setting is on (ADR-0113). Every path argument passes through core_path, so a str and a
// Path reach core alike, and a name the code page cannot hold is refused before core sees it.
#if defined(_WIN32)
static std::filesystem::path path_from_utf8(const std::string& text) {
#if defined(__cpp_char8_t)
    return std::filesystem::path(
        std::u8string_view(reinterpret_cast<const char8_t*>(text.data()), text.size()));
#else
    return std::filesystem::u8path(text);
#endif
}
#endif

static std::string utf8_text(const std::filesystem::path& path) {
#if defined(__cpp_char8_t)
    const std::u8string text = path.u8string();
    return std::string(reinterpret_cast<const char*>(text.data()), text.size());
#else
    return path.u8string();
#endif
}

static std::string core_path(const std::filesystem::path& path) {
#if defined(_WIN32)
    try {
        return path.string();
    } catch (const std::system_error&) {
        throw nb::value_error(("this path has letters that the Windows code page here cannot hold; turn on "
                               "'Use Unicode UTF-8 for worldwide language support' in the system's language "
                               "settings: " + utf8_text(path)).c_str());
    }
#else
    return path.string();
#endif
}

// A path given as a str (UTF-8).
static std::string core_path_text(const std::string& text) {
#if defined(_WIN32)
    return core_path(path_from_utf8(text));
#else
    return text;
#endif
}

// A path core hands back, as the UTF-8 a Python str holds.
static std::string python_path_text(const std::string& core) {
#if defined(_WIN32)
    return utf8_text(std::filesystem::path(core));
#else
    return core;
#endif
}

// Core's message text as a Python str. On Windows a message can name a path in the process code page,
// which python.exe keeps as the system's, so text that is not UTF-8 is read in that code page.
static nb::str python_text(const std::string& core) {
#if defined(_WIN32)
    const auto size = static_cast<Py_ssize_t>(core.size());
    PyObject* text = PyUnicode_DecodeUTF8(core.data(), size, nullptr);
    if (text == nullptr) {
        PyErr_Clear();
        text = PyUnicode_DecodeMBCS(core.data(), size, "replace");
    }
    if (text == nullptr) {
        throw nb::python_error();
    }
    return nb::steal<nb::str>(text);
#else
    return nb::str(core.c_str(), core.size());
#endif
}

// Core's message as a Python UserWarning (python_text).
static void warn_text(const std::string& message) {
    if (PyErr_WarnEx(PyExc_UserWarning, python_text(message).c_str(), 1) < 0) {
        throw nb::python_error();
    }
}

// The fit stands, and the results table in its folder is not its own.
static void warn_of_old_results(const edi::FitResultBase& outcome) {
    if (!outcome.results_problem.empty()) warn_text(edi::results_problem_text(outcome.results_problem));
}

// Of a site added while displacive or occupancy modes are on: they keep the sites they were made for.
static void warn_left_out_of_modes(const edi::Structure& structure, const std::string& site) {
    std::string modes;
    for (const auto& [token, name] : {std::pair{"displ", "displacive"}, std::pair{"occ", "occupancy"}})
        if (std::ranges::find(structure.mode_families, token) != structure.mode_families.end())
            modes += (modes.empty() ? "" : " and ") + std::string(name);
    if (!modes.empty())
        warn_text(site + " is outside the current " + modes + " modes. Rebuilding those modes resets their fitted "
                         "amplitudes and removes constraints that use them.");
}

// Metadata access on a bound Parameter. Fail-closed — a Parameter no model constructor attached
// a spec to has no metadata to report, and answering with a placeholder would hide exactly the
// defect the substrate gate exists to catch.
static const edi::ParameterSpec& require_spec(const edi::Parameter& parameter) {
    if (parameter.spec == nullptr) {
        throw std::runtime_error(
            "this Parameter carries no metadata spec: it was constructed bare rather than read "
            "from a model field (edi attaches specs to every model-owned parameter)");
    }
    return *parameter.spec;
}

// A computed column as a read-only NumPy array over crysta's own buffer. Zero-copy: the capsule
// co-owns the buffer, so the array outlives the model that held it, and a later calculation
// publishes a new buffer rather than changing this one.
template <typename T>
static nb::object readonly_array(const edi::ComputedColumn<T>& column) {
    using Buffer = typename edi::ComputedColumn<T>::Buffer;
    auto* owner = new Buffer(column.buffer() ? column.buffer()
                                             : std::make_shared<const std::vector<T>>());
    nb::capsule keeper(owner, [](void* held) noexcept { delete static_cast<Buffer*>(held); });
    const std::vector<T>& values = **owner;
    return nb::cast(
        nb::ndarray<nb::numpy, const T, nb::ndim<1>>(values.data(), {values.size()}, keeper));
}

// A measured column, copied once into an immutable buffer, as a read-only NumPy array.
template <typename T>
static nb::object copied_array(const std::vector<T>& values) {
    return readonly_array(edi::ComputedColumn<T>(std::make_shared<const std::vector<T>>(values)));
}

// A row-major computed column of `columns` values per row as a read-only (rows, columns) NumPy array over
// crysta's buffer, zero-copy as readonly_array; (0, 0) when it is empty.
static nb::object readonly_matrix(const edi::ComputedColumn<double>& column, std::size_t columns) {
    using Buffer = edi::ComputedColumn<double>::Buffer;
    auto* owner = new Buffer(column.buffer() ? column.buffer() : std::make_shared<const std::vector<double>>());
    nb::capsule keeper(owner, [](void* held) noexcept { delete static_cast<Buffer*>(held); });
    const std::vector<double>& values = **owner;
    const std::size_t width = values.empty() ? 0 : columns;
    const std::size_t rows = width == 0 ? 0 : values.size() / width;
    return nb::cast(nb::ndarray<nb::numpy, const double, nb::ndim<2>>(values.data(), {rows, width}, keeper));
}

// A computed text column — `calc_status`, `structure_id` — as `tuple[str, ...]` (ADR-0073 §2).
static nb::tuple text_tuple(const edi::ComputedColumn<std::string>& column) {
    nb::list out;
    for (const std::string& value : column) {
        out.append(value);
    }
    return nb::tuple(out);
}

// A structure's computed categories, read by column. A category object holds the geometry it was
// read from — the structure's stored unit as `current_geometry` returned it (so reading the
// property calculates through crysta when the unit is not current, and raises what crysta
// raises), or one result computed for a view window. Either way it never changes under its
// holder: a structure edit and a recalculation reach the next read of the property, not an
// object already held.
struct GeometryHandle {
    edi::Structure* structure = nullptr;
    std::shared_ptr<const edi::StructureGeometry> value;

    const edi::StructureGeometry& get() const { return *value; }
};
// The structure's stored unit, calculated when it is not current, as a held value. The copy shares
// crysta's immutable column buffers.
static std::shared_ptr<const edi::StructureGeometry> stored_geometry(edi::Structure& structure) {
    return std::make_shared<const edi::StructureGeometry>(structure.current_geometry());
}
struct SymopView : GeometryHandle {};
struct ExpandedAtomSitesView : GeometryHandle {};
struct ExpandedAtomSiteMomentsView : GeometryHandle {};
struct GeomBondView : GeometryHandle {};
struct CartnTransformView : GeometryHandle {};
// One result of `Structure.geometry(view_range)`, kept with the structure it was computed from.
struct StructureGeometryView {
    edi::Structure* structure = nullptr;
    std::shared_ptr<const edi::WindowGeometry> value;

    // The result's categories, sharing its lifetime.
    std::shared_ptr<const edi::StructureGeometry> fixed() const {
        return {value, &value->geometry};
    }
};

// A positional id column: the 1-based row ordinals, as integers. The bond loop's two
// `expanded_atom_site_id` columns hold the same integers, so `id - 1` indexes the atom columns.
static nb::object ordinal_array(std::size_t size) {
    using Buffer = std::vector<std::int32_t>;
    auto* owner = new Buffer(size);
    std::iota(owner->begin(), owner->end(), std::int32_t{1});
    nb::capsule keeper(owner, [](void* held) noexcept { delete static_cast<Buffer*>(held); });
    return nb::cast(nb::ndarray<nb::numpy, const std::int32_t, nb::ndim<1>>(
        owner->data(), {owner->size()}, keeper));
}

// A `geom` value from Python: finite and >= 0, or None to unset it (crysta's default then
// applies).
static std::optional<double> geom_value(const std::optional<double>& value, const char* name) {
    if (value && (!std::isfinite(*value) || *value < 0.0)) {
        throw std::invalid_argument(std::string("geom.") + name + " must be finite and >= 0");
    }
    return value;
}

// A view window from Python: three (min, max) pairs, or None for the unit cell.
static edi::ViewWindow view_window(
    const std::optional<std::vector<std::vector<double>>>& range) {
    edi::ViewWindow window;
    if (!range) {
        return window;
    }
    if (range->size() != 3) {
        throw std::invalid_argument("view_range is three (min, max) pairs, one per axis");
    }
    for (std::size_t axis = 0; axis < 3; ++axis) {
        if ((*range)[axis].size() != 2) {
            throw std::invalid_argument("view_range is three (min, max) pairs, one per axis");
        }
        window.min[axis] = (*range)[axis][0];
        window.max[axis] = (*range)[axis][1];
    }
    return window;
}

// The project that holds a model object or a view's experiment; null for an object of its own.
template <typename T>
static edi::Project* project_around(T& object) {
    if constexpr (std::is_base_of_v<edi::ExperimentBase, T>) {
        return object.background.host();
    } else if constexpr (std::is_same_v<T, edi::Structure>) {
        return object.atom_sites.host();
    } else if constexpr (std::is_same_v<T, edi::SpaceGroup>) {
        return object.holder.structure != nullptr ? object.holder.structure->atom_sites.host() : nullptr;
    } else if constexpr (requires { object.experiment->background; }) {
        return object.experiment != nullptr ? object.experiment->background.host() : nullptr;
    } else if constexpr (requires { object.row.record(); }) {
        const edi::detail::Membership* const record = object.row.record();
        return record != nullptr && record->owner != nullptr ? record->owner->host() : nullptr;
    } else {
        return nullptr;
    }
}
static void change_with_names(edi::Project* project, const std::function<void()>& change);

// A write to an input attribute of a model object is a write whatever value it leaves. It renews the
// identity the computed categories it feeds were calculated
// against (`renew`, a detail::Epoch), so exactly those categories go stale — another bank's are
// untouched — and a write to a non-input attribute renews nothing.
template <typename T, typename Renew>
static auto renewing_setattr(std::vector<std::string> non_inputs, Renew renew) {
    return [non_inputs = std::move(non_inputs), renew](nb::handle self, const nb::str& name,
                                                       nb::handle value) {
        const auto set = [&] {
            if (PyObject_GenericSetAttr(self.ptr(), name.ptr(), value.ptr()) != 0) throw nb::python_error();
        };
        // A type, a model or a list set here can take parameters out of the model, and their names with them (edi
        // ADR-0024); a number cannot.
        const bool number = PyFloat_Check(value.ptr()) != 0 || PyLong_CheckExact(value.ptr()) != 0;
        edi::Project* const project = number ? nullptr : project_around(nb::cast<T&>(self));
        change_with_names(project, set);
        if (std::find(non_inputs.begin(), non_inputs.end(), name.c_str()) == non_inputs.end()) {
            renew(nb::cast<T&>(self));
        }
    };
}
// The object's own identity renews.
static constexpr auto renew_epoch = [](auto& object) { object.epoch = edi::detail::Epoch(); };
// A view's category's identity renews.
static constexpr auto renew_storage = [](auto& view) { view.storage().epoch = edi::detail::Epoch(); };

// The Python attribute boundary is one of the three declared validation stages — a value
// outside its spec's admissible range refuses (ValueError) instead of landing.
static void check_range(const edi::ParameterSpec* spec, double value, const char* where) {
    edi::check_finite_mode_amplitude(spec, value);
    if (spec != nullptr && (value < spec->range.min || value > spec->range.max)) {
        throw std::invalid_argument(std::string(where) + " value " + std::format("{:f}", value) +
                                    " is outside the declared admissible range [" +
                                    std::format("{:f}", spec->range.min) + ", " +
                                    std::format("{:f}", spec->range.max) + "]");
    }
}

// A Parameter slot takes a whole Parameter OR a bare number. The numeric spelling is
// upstream's setter semantics at 0ffba46f (`self._length_a.value = value`): it updates the
// VALUE of the parameter already in live storage, leaving uncertainty, free and spec
// untouched. The whole-Parameter spelling keeps the copy-with-spec-preservation semantics. ONE
// dispatch serves every Parameter-slot helper (required/optional × plain/view), so no route
// can accept a number on one slot and refuse it on another.
using ParameterOrNumber = std::variant<edi::Parameter, double>;

// ADR-0012: a removed row keeps its last values and refuses writes through its handles, as
// crysta's detached handles do. A row no collection ever held — a freshly built item, a bare
// Parameter — is not detached and stays writable.
static void refuse_detached(bool detached, const char* name) {
    if (detached) {
        throw std::logic_error(std::string("parameter '") + name +
                               "': its row was removed, so it is detached and refuses writes "
                               "(edi ADR-0012 §1)");
    }
}
static void refuse_detached(const edi::Parameter& parameter) {
    refuse_detached(parameter.is_detached(),
                    parameter.spec != nullptr ? parameter.spec->name : "value");
}

// A write to a site's or a tensor's parameter completes that structure's tensors (ADR 0027): followers and the
// equivalent adp_iso are current at the next read, without a calculation.
static void complete_tensors_of(const edi::detail::RowLink* link) {
    if (link == nullptr || !link->attached()) {
        return;
    }
    const edi::detail::KeyedBase* owner = link->record()->owner;
    edi::Structure* structure = owner->holder();
    if (structure != nullptr && !structure->atom_site_aniso.empty()) {
        edi::complete_atom_site_aniso(*structure);
    }
}

// A symmetry-mode amplitude moves what it describes at once (the moments, coordinates, occupancies or cell), as an
// edit in the app does. An amplitude crysta refuses is put back and raised.
static void follow_amplitude_of(edi::Parameter& written, double before) {
    const std::string_view category = written.spec != nullptr ? written.spec->category : "";
    if (!category.starts_with("iso_") || !category.ends_with("mode")) return;
    const edi::detail::RowLink* link = written.category.get();
    if (link == nullptr || !link->attached()) return;
    edi::Structure* structure = link->record()->owner->holder();
    if (structure == nullptr) return;
    try {
        (void)edi::follow_mode_amplitudes(*structure);
    } catch (const std::exception&) {
        written.value = before;
        try {
            (void)edi::follow_mode_amplitudes(*structure);
        } catch (const std::exception&) {  // NOLINT(bugprone-empty-catch) the value it had was the structure's
        }
        throw;
    }
}

// A cell value of a magnetic structure is taken only when crysta's acceptance rule admits the
// structure with it (the operators decide the metric, edi ADR-0078), whether or not a project holds
// the structure; the caller restores what it replaced when this throws. An accepted value then
// re-applies the project's relations, so the ties that read the metric follow it at once.
static void check_cell_metric_of(const edi::Parameter& written) {
    const edi::Cell* cell = written.category.cell();
    edi::Structure* structure = cell != nullptr ? cell->holder.structure : nullptr;
    // A handle that did not record its cell (none should: every path points it) is still found
    // through its project, so no accessor decides whether the check runs.
    if (structure == nullptr && written.category.get() != nullptr && written.category.get()->attached()) {
        if (edi::Project* project = written.category.get()->record()->owner->host()) {
            for (const auto& held : project->structures) {
                const std::vector<edi::Parameter*> parameters = held->cell.parameters();
                if (std::find(parameters.begin(), parameters.end(), &written) != parameters.end()) {
                    structure = held.get();
                    break;
                }
            }
        }
    }
    if (structure == nullptr || structure->magnetic->operations.empty()) {
        return;
    }
    edi::check_magnetic_acceptance(*structure);
    edi::complete_atom_site_moments(*structure);
    if (structure->cell.row.attached()) {
        if (edi::Project* project = structure->cell.row.record()->owner->host()) {
            static_cast<void>(edi::apply_relations(*project));
        }
    }
}

// A setting change of `group`: for a magnetic structure tried on a copy of the structure through
// crysta's acceptance rule and applied only when it is admitted, then completed (its moments and
// letters as crysta completes them); in every case an explicit setting is a declared one, so a
// structure read without `_space_group` writes the one now chosen (edi ADR-0078).
template <typename Change>
static void change_setting(edi::SpaceGroup& group, Change change) {
    edi::Structure* structure = group.holder.structure;
    const edi::Project* project = structure != nullptr ? structure->atom_sites.host() : nullptr;
    if (structure != nullptr && (!structure->magnetic->operations.empty() ||
                                 (project != nullptr && edi::detail::has_magnetic_moments(*project)))) {
        edi::Structure trial = *structure;
        change(trial.space_group);
        trial.magnetic.modify([](edi::MagneticDescription& magnetic) { magnetic.space_group_declared = true; });
        if (!trial.magnetic->operations.empty()) {
            edi::check_magnetic_acceptance(trial);
            edi::complete_atom_site_moments(trial);
        }
        edi::detail::check_structure_mode_edit(*structure, trial);
    }
    change(group);
    if (structure != nullptr) {
        if (!structure->magnetic->space_group_declared) {
            structure->magnetic.modify([](edi::MagneticDescription& magnetic) { magnetic.space_group_declared = true; });
        }
        edi::complete_atom_site_moments(*structure);
        edi::rekey_extracted_intensities(*structure);  // the rows follow the new group's orbits
    }
}

// ADR-0040: in auto mode the estimate owns the background's rows, so a write to a point or term an experiment of a
// project holds refuses (set the mode to manual first). Any other row, and one no project's experiment holds, stays
// writable.
static void refuse_estimated(const edi::detail::RowLink* link) {
    if (link == nullptr || !link->attached()) {
        return;
    }
    const edi::detail::KeyedBase* owner = link->record()->owner;
    const edi::Project* project = owner->host();
    if (project == nullptr) {
        return;
    }
    for (const auto& experiment : project->experiments) {
        if (owner == &experiment->background || owner == &experiment->background_terms) {
            edi::require_background_edit(*experiment);
            return;
        }
    }
}

// The calibration items' one check (edi::calibration_refusals, edi ADR-0126) for a write of `value` (nullopt clears)
// into `field` of `experiment`; a field that is no calibration item passes.
static void check_calibration_write(const edi::ExperimentBase* experiment, const void* field,
                                    std::optional<double> value) {
    if (experiment == nullptr) return;
    const std::string item = edi::calibration_item(*experiment, field);
    if (item.empty()) return;
    if (const auto refusals = edi::calibration_refusals(*experiment, {{item, value}}); !refusals.empty())
        throw std::invalid_argument(refusals.front().second);
}
static std::optional<double> incoming_value(const std::optional<ParameterOrNumber>& incoming) {
    if (!incoming) return std::nullopt;
    if (const edi::Parameter* parameter = std::get_if<edi::Parameter>(&*incoming)) return parameter->value.get();
    return std::get<double>(*incoming);
}

static void check_instrument_slot_clear(const edi::ExperimentBase& experiment, const edi::Parameter& field) {
    if (field.spec && !field.spec->edi_names.empty() &&
        !edi::is_zero_offset_tag(field.spec->edi_names.front()) && edi::is_instrument_item(*field.spec) &&
        edi::has_instrument_calibration(experiment)) {
        throw std::invalid_argument("experiment '" + experiment.name + "': choose a new experiment to clear " +
                                    field.spec->name + " from the calibrated instrument");
    }
}

// ADR-0116: a shared group has one value and one free flag, so what is assigned to the field of
// one member reaches the others. These are the others of `field`, a parameter of the category
// `row`: none when it is not shared, no project holds it, or it belongs to a structure (a joint fit
// has one copy of those). A value one of their experiments refuses throws here, before anything is
// written.
static std::vector<edi::Parameter*> shared_copies(edi::Parameter& field,
                                                  const edi::detail::RowLink& row, double value) {
    field.category.point_at(row);
    const edi::detail::KeyedBase* owner = row.attached() ? row.record()->owner : nullptr;
    edi::Project* project = owner != nullptr && owner->holder() == nullptr ? owner->host() : nullptr;
    if (project == nullptr || project->sequential_fit.shared.empty()) return {};
    std::vector<edi::Parameter*> copies = edi::shared_group(*project, field);
    std::erase(copies, &field);
    edi::ValueWrites writes;
    for (const edi::Parameter* copy : copies) writes.emplace_back(copy, value);
    if (const std::string refusal = edi::value_write_refusal(project, writes); !refusal.empty())
        throw std::invalid_argument(refusal);
    return copies;
}
// A number that ended an uncertainty ends it at once for what symmetry or a constraint sets from it (edi ADR-0152).
static void follow_typed_value(const edi::detail::RowLink& row) {
    const edi::detail::Membership* record = row.record();
    edi::Project* project = record != nullptr && record->owner != nullptr ? record->owner->host() : nullptr;
    if (project != nullptr) static_cast<void>(edi::apply_relations(*project));
}
static void follow_shared_field(const std::vector<edi::Parameter*>& copies,
                                const edi::Parameter& field) {
    for (edi::Parameter* copy : copies) {
        copy->value = field.value.get();
        copy->given = field.given;
        copy->uncertainty = field.uncertainty.get();
        copy->placeholder = field.placeholder;
        copy->free = field.free.get();
    }
}

static void assign_parameter_slot(edi::Parameter& field, const edi::detail::RowLink& row,
                                  const ParameterOrNumber& incoming, const char* name) {
    if (const edi::Parameter* parameter = std::get_if<edi::Parameter>(&incoming)) {
        const edi::ParameterSpec* keep = field.spec;
        check_range(keep, parameter->value, name);
        const std::vector<edi::Parameter*> copies = shared_copies(field, row, parameter->value);
        field = *parameter;
        field.spec = keep;
        follow_shared_field(copies, field);
        return;
    }
    const double value = std::get<double>(incoming);
    check_range(field.spec, value, name);
    const std::vector<edi::Parameter*> copies = shared_copies(field, row, value);
    const bool had = !field.uncertainty.get().is_none();
    edi::put_value(field, value);
    field.placeholder = false;  // supplied: somebody set it, whatever the value
    // A number leaves the group's free flag; an optional field set again takes it back.
    if (!copies.empty()) field.free = copies.front()->free.get();
    follow_shared_field(copies, field);
    if (had && field.uncertainty.get().is_none()) follow_typed_value(row);
}

// The optional twin: None disengages (unchanged); a number on an ENGAGED field updates its value
// in place, on an absent field engages it with the slot's spec (the same engagement act as the
// whole-Parameter path — a programmatically engaged parameter is never spec-less).
static void assign_optional_parameter_slot(edi::OptionalParameter& field,
                                           const edi::detail::RowLink& row,
                                           std::optional<ParameterOrNumber> incoming,
                                           const edi::ParameterSpec& spec, const char* name) {
    if (!incoming) {
        field = std::nullopt;
        return;
    }
    const bool absent = !field;
    if (const std::optional<double> number = incoming_value(incoming); absent && number) {
        field = edi::Parameter(*number);
        field->given = edi::shortest_text(field->value.get());
    }
    field->spec = &spec;
    try {
        assign_parameter_slot(*field, row, *incoming, name);
    } catch (...) {
        if (absent) field = std::nullopt;  // a refused value engages nothing
        throw;
    }
}

// A spherical moment owns the three inputs. Its crystal-axis parameters are derived.
static bool write_spherical_moment_parameter(edi::Parameter& parameter, double value) {
    if (parameter.spec == nullptr ||
        std::string_view(parameter.spec->category) != "atom_site_moment")
        return false;
    const edi::detail::RowLink* link = parameter.category.get();
    if (link == nullptr || !link->attached()) return false;
    const edi::detail::KeyedBase* owner = link->record()->owner;
    edi::Structure* structure = owner->holder();
    if (structure == nullptr) return false;
    for (const auto& row : structure->atom_site_moment) {
        if (&row->row != link || !row->spherical_form.get()) continue;
        if (!std::string_view(parameter.spec->name).starts_with("spherical_")) {
            throw std::invalid_argument("Edit the spherical modulus or angles for this moment");
        }
        if (edi::Project* project = owner->host()) {
            edi::set_group_value(*project, parameter, value);
        } else {
            const double before = parameter.value.get();
            const crysta::Uncertainty before_uncertainty = parameter.uncertainty.get();
            const std::string before_text = parameter.given;
            edi::put_value(parameter, value);
            try {
                edi::check_spherical_moments(*structure);
            } catch (...) {
                parameter.value = before;
                parameter.uncertainty = before_uncertainty;
                parameter.given = before_text;
                throw;
            }
            parameter.placeholder = false;
            (void)edi::follow_spherical_moments(*structure);
        }
        return true;
    }
    return false;
}

// Bind a Parameter-typed model field. The getter returns a REFERENCE into the owning object
// (nested writes reach C++ storage — the S13 write-through convention); the setter dispatches
// per above, range-checked per I6.
template <typename Class>
static void def_parameter_field(nb::class_<Class>& cls, const char* name,
                                edi::Parameter Class::* member) {
    cls.def_prop_rw(
        name,
        [member](Class& self) -> edi::Parameter& {
            (self.*member).category.point_at(self.row);  // X12: the handle's row
            if constexpr (std::is_same_v<Class, edi::AtomSite>) {
                (self.*member).category.held_by(self);  // its variant follows the site's type
            }
            if constexpr (std::is_same_v<Class, edi::Cell>) {
                (self.*member).category.held_by(self);  // an edit reaches its structure
            }
            return self.*member;
        },
        [member, name](Class& self, const ParameterOrNumber& incoming) {
            refuse_detached(self.row.detached(), name);
            refuse_estimated(&self.row);
            // A refused cell edit leaves the whole parameter as it was: value, s.u., free flag and
            // bounds alike (edi ADR-0078).
            if constexpr (std::is_same_v<Class, edi::AtomSiteMoment>) {
                edi::Parameter candidate = self.*member;
                assign_parameter_slot(candidate, self.row, incoming, name);
                (self.*member).category.point_at(self.row);
                if (write_spherical_moment_parameter(self.*member, candidate.value.get())) {
                    self.*member = std::move(candidate);
                    return;
                }
            }
            const edi::Parameter before = self.*member;
            assign_parameter_slot(self.*member, self.row, incoming, name);
            if constexpr (std::is_same_v<Class, edi::Cell>) {
                (self.*member).category.held_by(self);
                try {
                    check_cell_metric_of(self.*member);
                } catch (...) {
                    self.*member = before;
                    throw;
                }
            }
            complete_tensors_of(&self.row);
        },
        nb::rv_policy::reference_internal);
}

// Bind a presence-tracked optional Parameter field. The getter keeps the established copy
// semantics (None when absent); the setter attaches the field's spec on engagement, so a
// programmatically engaged CW/absorption parameter is never spec-less.
template <typename Class>
static void def_optional_parameter_field(nb::class_<Class>& cls, const char* name,
                                         edi::OptionalParameter Class::* member,
                                         const edi::ParameterSpec& spec) {
    cls.def_prop_rw(
        name,
        // A REFERENCE into the engaged Parameter (None when absent), so nested writes reach the
        // C++ storage — the same S13 write-through convention as the required fields.
        [member](Class& self) -> edi::Parameter* {
            edi::OptionalParameter& field = self.*member;
            if (!field) {
                return nullptr;
            }
            field->category.point_at(self.row);  // X12: the handle's row
            return &*field;
        },
        [member, &spec, name](Class& self, std::optional<ParameterOrNumber> incoming) {
            refuse_detached(self.row.detached(), name);
            assign_optional_parameter_slot(self.*member, self.row, std::move(incoming), spec, name);
        },
        nb::rv_policy::reference_internal);
}

// A view's parameter is held by the view's experiment, whose variants it shows by (an active doublet).
template <typename View>
static void held_by_experiment(const View& view, edi::Parameter& parameter) {
    if constexpr (requires { view.experiment; }) {
        if (view.experiment != nullptr) {
            parameter.category.held_by(*view.experiment);
        }
    }
}

// The view-projection twins of the two field helpers above: a concrete family class is a typed lens over
// the experiment's category storage, so its members project through `View::storage()` with the SAME
// spec-preserving write-through and range-check semantics.
template <typename View, typename Storage, typename... Extra>
static void def_view_parameter_field(nb::class_<View, Extra...>& cls, const char* name,
                                     edi::Parameter Storage::* member) {
    cls.def_prop_rw(
        name,
        [member](View& self) -> edi::Parameter& {
            (self.storage().*member).category.point_at(self.storage().row);  // X12
            held_by_experiment(self, self.storage().*member);
            return self.storage().*member;
        },
        [member, name](View& self, const ParameterOrNumber& incoming) {
            refuse_detached(self.storage().row.detached(), name);
            if constexpr (std::is_base_of_v<edi::views::InstrumentNode, View>)
                check_calibration_write(self.experiment, &(self.storage().*member), incoming_value(incoming));
            assign_parameter_slot(self.storage().*member, self.storage().row, incoming, name);
        },
        nb::rv_policy::reference_internal);
}

template <typename View, typename Storage, typename... Extra>
static void def_view_optional_parameter_field(nb::class_<View, Extra...>& cls, const char* name,
                                              edi::OptionalParameter Storage::* member,
                                              const edi::ParameterSpec& spec) {
    cls.def_prop_rw(
        name,
        [member](View& self) -> edi::Parameter* {
            edi::OptionalParameter& field = self.storage().*member;
            if (!field) {
                return nullptr;
            }
            field->category.point_at(self.storage().row);  // X12: the handle's row
            held_by_experiment(self, *field);
            return &*field;
        },
        [member, &spec, name](View& self, std::optional<ParameterOrNumber> incoming) {
            refuse_detached(self.storage().row.detached(), name);
            if constexpr (std::is_base_of_v<edi::views::InstrumentNode, View> || std::is_base_of_v<edi::views::PeakNode, View>) {
                const auto& field = self.storage().*member;
                if (!incoming && field) check_instrument_slot_clear(*self.experiment, *field);
            }
            if constexpr (std::is_base_of_v<edi::views::InstrumentNode, View>)
                check_calibration_write(self.experiment, &(self.storage().*member), incoming_value(incoming));
            assign_optional_parameter_slot(self.storage().*member, self.storage().row, std::move(incoming), spec,
                                           name);
        },
        nb::rv_policy::reference_internal);
}

// The Python progress-callback boundary.
//
// The hazard this is shaped around: a `nb::callable` is a Python-owned reference. COPYING one is a
// Py_INCREF and DESTROYING one is a Py_DECREF, and both are undefined unless the GIL is held. A
// refinement runs for many seconds, so the GIL must be released across it — which means the owning
// object cannot simply be captured into the callback and carried into the GIL-free region, and
// re-acquiring the GIL inside the per-iteration call does NOT retroactively protect the copies and
// destructions that happen around it. That was a real defect here, not a theoretical one.
//
// THE BOUNDARY, stated once:
//
//   1. Python ownership lives in EXACTLY ONE `std::shared_ptr<nb::callable>`, created while the GIL
//      is HELD (see `fit_with_callback`, which does not use nb::call_guard for this reason).
//   2. Every C++ copy of the callback copies only that shared_ptr — an atomic refcount, never a
//      Python one. So the engine and the adapter may copy the std::function as freely as they like
//      inside the GIL-free region; none of those copies touches CPython.
//   3. The binding holds its own shared_ptr for the whole call, so the count cannot reach zero
//      inside the fit. The `nb::callable` is destroyed when that anchor dies — at the end of the
//      binding body, with the GIL restored.
//   4. The GIL is released ONLY around the pure-C++ refinement, and re-acquired by the trampoline
//      solely to make the Python call itself.
//
// With no subscriber this yields an EMPTY std::function, so the engine's `if (on_iteration)` guard
// means there is no trampoline and no host crossing at all — that is what "zero overhead when
// absent" means, and it is assertable by call count rather than by wall clock. The internal history
// collector runs either way (see FitResultBase::iterations_history).
//
// ONE fit's cancel state, shared by every trampoline of the call and by its cancel predicate. A
// KeyboardInterrupt raised inside ANY edi callback — on_iteration, on_start, on_scan_start,
// on_file_complete or should_cancel itself, including the one Python's default SIGINT handler
// raises while such a callback runs — is not an error unwinding through C++: it is recorded here
// and becomes a cancel at the fit's next poll, so the fit returns CANCELLED with its committed
// state intact (a scan's results.csv prefix is the resume point). Any other Python exception
// propagates exactly as before. Sticky: once requested, every later poll answers true.
struct CancelState {
    std::atomic<bool> requested{false};
};

// Make one host call under the GIL, turning a KeyboardInterrupt into a cancel request.
template <typename Call>
static void call_host(CancelState& cancel, Call&& call) {
    nb::gil_scoped_acquire acquire;
    try {
        call();
    } catch (nb::python_error& error) {
        if (!error.matches(PyExc_KeyboardInterrupt)) {
            throw;
        }
        cancel.requested = true;  // `error` releases the exception here, GIL still held
    }
}

// The lines below a fit's result tables (edi ADR-0045), as dictionaries.
static nb::list fit_note_rows(const edi::FitNotes& notes) {
    nb::list rows;
    for (const auto& note : notes.notes) {
        nb::dict row;
        row["title"] = note.title;
        row["text"] = note.text;
        row["serious"] = note.serious;
        row["paths"] = note.paths;
        rows.append(row);
    }
    return rows;
}

static edi::IterationCallback iteration_trampoline(std::shared_ptr<nb::callable> anchor,
                                                   std::shared_ptr<CancelState> cancel) {
    if (!anchor) {
        return {};
    }
    // Captures the shared_ptr, NOT the nb::callable: copying this lambda is refcount-only.
    return [anchor = std::move(anchor),
            cancel = std::move(cancel)](const edi::IterationRecord& record) {
        call_host(*cancel, [&] { (*anchor)(record); });
    };
}

// The predicate the engine polls between iterations. Always present, so a pending SIGINT
// reaches a fit that has no Python callback at all: PyErr_CheckSignals runs the interpreter's
// handler here (the default one raises KeyboardInterrupt, which becomes the cancel); a CLI that
// installed its own handler sees it run here too. Then the caller's
// `should_cancel`, by Python truthiness. One GIL acquisition per iteration, never per point.
static edi::CancelCallback cancel_trampoline(std::shared_ptr<nb::callable> predicate,
                                             std::shared_ptr<CancelState> cancel) {
    return [predicate = std::move(predicate), cancel = std::move(cancel)]() -> bool {
        if (cancel->requested) {
            return true;
        }
        call_host(*cancel, [&] {
            if (PyErr_CheckSignals() != 0) {
                throw nb::python_error();
            }
            if (predicate) {
                const nb::object answer = (*predicate)();
                const int truthy = PyObject_IsTrue(answer.ptr());
                if (truthy < 0) {
                    throw nb::python_error();
                }
                if (truthy != 0) {
                    cancel->requested = true;
                }
            }
        });
        return cancel->requested;
    };
}

// Create the single Python-owning anchor. MUST be called with the GIL held.
static std::shared_ptr<nb::callable> make_callback_anchor(
    const std::optional<nb::callable>& on_iteration) {
    if (!on_iteration.has_value() || on_iteration->is_none()) {
        return nullptr;
    }
    return std::make_shared<nb::callable>(*on_iteration);  // the one Py_INCREF, under the GIL
}

// Run one refinement with the boundary above. `run` receives the engine-facing callback and performs
// the fit; it is invoked with the GIL RELEASED. Deliberately not a nb::call_guard binding: the guard
// would already have released the GIL before this function's body could build the anchor.
template <typename Run>
static edi::LeastSquaresFitResult fit_with_callback(const std::optional<nb::callable>& on_iteration,
                                            Run&& run) {
    // GIL held here.
    std::shared_ptr<nb::callable> anchor = make_callback_anchor(on_iteration);
    edi::IterationCallback callback =
        iteration_trampoline(anchor, std::make_shared<CancelState>());
    edi::FitResultBase outcome;
    {
        nb::gil_scoped_release release;
        outcome = run(callback);
    }
    // GIL restored. `callback` and `anchor` die below, so the single Py_DECREF happens here. The
    // least-squares leaf, as the callback-pair helper returns.
    return edi::LeastSquaresFitResult(std::move(outcome));
}

// The one-shot preamble trampoline — the exact analog of iteration_trampoline. Captures the
// shared_ptr (NOT the nb::callable), so copying this lambda is refcount-only; the GIL is re-acquired
// only to make the single Python call. Empty when the anchor is absent (no host crossing).
static edi::PreambleCallback preamble_trampoline(std::shared_ptr<nb::callable> anchor,
                                                 std::shared_ptr<CancelState> cancel) {
    if (!anchor) {
        return {};
    }
    return [anchor = std::move(anchor),
            cancel = std::move(cancel)](const edi::FitPreamble& preamble) {
        call_host(*cancel, [&] { (*anchor)(preamble); });
    };
}

// The two-anchor generalisation of fit_with_callback for the streaming surface. BOTH Python anchors
// are created while the GIL is held and destroyed at the end of this body with the GIL
// restored (points 1 + 3 of the boundary above); both trampolines are refcount-only copyable, so the
// fit runs GIL-released while either callback may re-enter Python. `run` receives (iteration, start)
// callbacks; an absent callback yields an EMPTY std::function, so an unsubscribed hook crosses no host
// boundary at all. Plus the cancel predicate (cancel_trampoline) every fit now carries.
template <typename Run>
static edi::LeastSquaresFitResult fit_with_callbacks(const std::optional<nb::callable>& on_iteration,
                                             const std::optional<nb::callable>& on_start,
                                             const std::optional<nb::callable>& should_cancel,
                                             Run&& run) {
    // GIL held here — the only place a Python ref is created or destroyed.
    std::shared_ptr<nb::callable> it_anchor = make_callback_anchor(on_iteration);
    std::shared_ptr<nb::callable> st_anchor = make_callback_anchor(on_start);
    std::shared_ptr<nb::callable> cn_anchor = make_callback_anchor(should_cancel);
    auto cancel = std::make_shared<CancelState>();
    edi::IterationCallback it = iteration_trampoline(it_anchor, cancel);
    edi::PreambleCallback st = preamble_trampoline(st_anchor, cancel);
    edi::CancelCallback cn = cancel_trampoline(cn_anchor, cancel);
    edi::FitResultBase outcome;
    {
        nb::gil_scoped_release release;
        outcome = run(it, st, cn);
    }
    warn_of_old_results(outcome);
    // GIL restored. `it`/`st` and both anchors die below → the paired Py_DECREFs happen here. The
    // least-squares leaf: edi's one minimizer path, typed as such.
    return edi::LeastSquaresFitResult(std::move(outcome));
}

// The scan-event trampolines — exact analogs of preamble_trampoline for the whole-scan preamble
// and the per-file completion event. Refcount-only copyable; the GIL is re-acquired only to
// make the Python call; empty when the anchor is absent (no host crossing).
static edi::ScanStartCallback scan_start_trampoline(std::shared_ptr<nb::callable> anchor,
                                                    std::shared_ptr<CancelState> cancel) {
    if (!anchor) {
        return {};
    }
    return [anchor = std::move(anchor),
            cancel = std::move(cancel)](const edi::ScanPreamble& preamble) {
        call_host(*cancel, [&] { (*anchor)(preamble); });
    };
}

static edi::FileCompleteCallback file_complete_trampoline(std::shared_ptr<nb::callable> anchor,
                                                          std::shared_ptr<CancelState> cancel) {
    if (!anchor) {
        return {};
    }
    return [anchor = std::move(anchor),
            cancel = std::move(cancel)](const edi::ScanFileRecord& record) {
        call_host(*cancel, [&] { (*anchor)(record); });
    };
}

// The four-anchor generalisation of fit_with_callbacks for the scan entries. All four Python
// anchors are created with the GIL held and destroyed at the end of this body with the GIL
// restored; every trampoline is refcount-only copyable, so the scan runs GIL-released while any
// callback may re-enter Python. An absent callback yields an EMPTY std::function — an
// unsubscribed event crosses no host boundary (and, for on_file_complete, skips the CSV probe
// in the adapter entirely).
template <typename Run>
static edi::LeastSquaresFitResult fit_with_scan_callbacks(
    const std::optional<nb::callable>& on_iteration, const std::optional<nb::callable>& on_start,
    const std::optional<nb::callable>& on_scan_start,
    const std::optional<nb::callable>& on_file_complete,
    const std::optional<nb::callable>& should_cancel, Run&& run) {
    // GIL held here — the only place a Python ref is created or destroyed.
    std::shared_ptr<nb::callable> it_anchor = make_callback_anchor(on_iteration);
    std::shared_ptr<nb::callable> st_anchor = make_callback_anchor(on_start);
    std::shared_ptr<nb::callable> sc_anchor = make_callback_anchor(on_scan_start);
    std::shared_ptr<nb::callable> fc_anchor = make_callback_anchor(on_file_complete);
    std::shared_ptr<nb::callable> cn_anchor = make_callback_anchor(should_cancel);
    auto cancel = std::make_shared<CancelState>();
    edi::IterationCallback it = iteration_trampoline(it_anchor, cancel);
    edi::PreambleCallback st = preamble_trampoline(st_anchor, cancel);
    edi::ScanStartCallback sc = scan_start_trampoline(sc_anchor, cancel);
    edi::FileCompleteCallback fc = file_complete_trampoline(fc_anchor, cancel);
    edi::CancelCallback cn = cancel_trampoline(cn_anchor, cancel);
    edi::FitResultBase outcome;
    {
        nb::gil_scoped_release release;
        outcome = run(it, st, sc, fc, cn);
    }
    warn_of_old_results(outcome);
    // GIL restored. The trampolines and all four anchors die below → the paired Py_DECREFs
    // happen here. The least-squares leaf.
    return edi::LeastSquaresFitResult(std::move(outcome));
}

// A parameter as every surface shows it: its dictionary label, value and units for its variant (an ADP by its site's
// type), by the rule of the project that holds it, with its dependence as the relations are now. Defined below.
struct ShownParameter {
    std::string label;
    std::string value;
    std::string units;
};
using Variants = std::unordered_map<const edi::Parameter*, std::string>;
static ShownParameter shown_parameter(edi::Parameter& parameter, const Variants* variants = nullptr);

// `parameters` / `free_parameters` on every node — diffraction-lib's spelling (R18). References
// into the owning node (reference_internal), so
// `for p in cell.parameters: p.free = True` writes through, and the node outlives every element. A walk over several
// rows also keeps each element's own row (parameter_handles).
// R18 on a category block that carries no free subset of its own (D46 bounds `free_parameters`
// to the six engine nodes): `parameters` only.
template <typename Class>
static void def_parameters(nb::class_<Class>& cls) {
    cls.def_prop_ro(
        "parameters",
        [](Class& self) {
            // X12: each handle's row — through the lens for a view, else the block itself.
            if constexpr (requires { self.storage(); }) {
                edi::detail::point_parameters(self.storage());
            } else {
                edi::detail::point_parameters(self);
            }
            for (edi::Parameter* parameter : self.parameters()) {
                held_by_experiment(self, *parameter);
            }
            return self.parameters();
        },
        nb::rv_policy::reference_internal, "The block's parameters in field order (references).");
    // diffraction-lib's CategoryItem.__str__, `<name (p=v, ...)>`: the category's title and each parameter's label
    // and value as every surface shows them.
    cls.def("__str__", [](Class& self) {
        if constexpr (requires { self.storage(); }) {
            edi::detail::point_parameters(self.storage());
        } else {
            edi::detail::point_parameters(self);
        }
        std::string category;
        std::string fields;
        // A block of an experiment's view reads its variants from that experiment, held by a project or not.
        std::optional<Variants> variants;
        if constexpr (requires { self.experiment; }) {
            if (self.experiment != nullptr) {
                variants = edi::parameter_variants(*self.experiment);
            }
        }
        for (edi::Parameter* parameter : self.parameters()) {
            if (parameter->spec != nullptr && category.empty()) {
                const std::string uid = edi::uid_of(*parameter->spec);
                category = edi::category_label(uid.substr(0, uid.find('.')));
            }
            const ShownParameter shown = shown_parameter(*parameter, variants ? &*variants : nullptr);
            fields += (fields.empty() ? "" : ", ") + shown.label + "=" + shown.value;
        }
        return "<" + category + " (" + fields + ")>";
    });
}

// What keeps a parameter's storage: its row (a site, a background point, an extracted intensity), or else its
// structure or experiment. A row can leave its collection while the project lives, by an edit or because a
// calculation or fit writes new rows, so the project alone does not keep it.
using ParameterOwners = std::unordered_map<const edi::Parameter*, std::shared_ptr<const void>>;

template <typename Row>
static void add_row_owners(ParameterOwners& owners, const edi::ItemVec<Row>& rows) {
    for (const std::shared_ptr<Row>& row : rows) {
        for (const edi::Parameter* parameter : row->parameters()) owners.emplace(parameter, row);
        if constexpr (std::is_same_v<Row, edi::AtomSiteMoment>) {
            for (const edi::Parameter* parameter : row->spherical_parameters()) owners.emplace(parameter, row);
        }
    }
}

static void add_owners(ParameterOwners& owners, const edi::Structure& structure) {
    add_row_owners(owners, structure.atom_sites);
    add_row_owners(owners, structure.atom_site_aniso);
    add_row_owners(owners, structure.atom_site_moment);
    add_row_owners(owners, structure.magnetic_form_factors);
    add_row_owners(owners, structure.mode_amplitudes);
}

static void add_owners(ParameterOwners& owners, const edi::ExperimentBase& experiment) {
    add_row_owners(owners, experiment.linked_structures);
    add_row_owners(owners, experiment.preferred_orientation);
    add_row_owners(owners, experiment.microstructure_shape);
    add_row_owners(owners, experiment.sample_broadening);
    add_row_owners(owners, experiment.size_coefficients);
    add_row_owners(owners, experiment.strain_coefficients);
    add_row_owners(owners, experiment.background);
    add_row_owners(owners, experiment.background_terms);
    add_row_owners(owners, experiment.extracted_intensities);
    add_row_owners(owners, experiment.special_reflections);
}

static void add_owners(ParameterOwners& owners, const edi::Project& project) {
    const auto add_blocks = [&owners](const auto& blocks) {
        for (const auto& block : blocks) {
            add_owners(owners, *block);
            for (const edi::Parameter* parameter : block->parameters()) owners.emplace(parameter, block);
        }
    };
    add_blocks(project.structures);
    add_blocks(project.experiments);
}

using ParameterList = nb::typed<nb::list, edi::Parameter>;

// The parameters of `node` as Python objects, each keeping `parent` and its own row alive: after the row is removed
// the object still reads its last values and refuses writes (edi ADR-0012).
template <typename Node>
static ParameterList parameter_handles(const Node& node, nb::handle parent, const std::vector<edi::Parameter*>& parameters) {
    ParameterOwners owners;
    if constexpr (requires { add_owners(owners, node); }) add_owners(owners, node);
    nb::list out;
    for (edi::Parameter* parameter : parameters) {
        // An object that exists already keeps its row: the cast returns it and drops `kept`. No nb::find here: for the
        // first member of a bound object it makes an owning object at the same address, which destroys the member.
        nb::object kept = nb::borrow(parent);
        if (const auto owner = owners.find(parameter); owner != owners.end()) {
            const nb::capsule row(new std::shared_ptr<const void>(owner->second), [](void* held) noexcept {
                delete static_cast<std::shared_ptr<const void>*>(held);
            });
            kept = nb::make_tuple(parent, row);
        }
        out.append(nb::cast(parameter, nb::rv_policy::reference_internal, kept));
    }
    return nb::borrow<ParameterList>(out);
}

template <typename Class>
static void def_parameter_walks(nb::class_<Class>& cls) {
    cls.def_prop_ro(
        "parameters",
        [](nb::pointer_and_handle<Class> held) {
            Class& self = *held.p;
            edi::detail::point_parameters(self);  // X12: each handle's row
            auto parameters = self.parameters();
            if constexpr (std::is_same_v<Class, edi::AtomSiteMoment>) {
                if (self.spherical_form.get()) {
                    for (edi::Parameter* input : self.spherical_parameters()) {
                        input->category.point_at(self.row);
                        parameters.push_back(input);
                    }
                }
            }
            return parameter_handles(self, held.h, parameters);
        },
        "The node's parameters, own fields then children, in field order (references).");
}

// `free_parameters` lives where diffraction-lib carries it - on the project (owner ruling
// keep-on-strong-justification: the per-node subset had no consumer and no counterpart).
template <typename Class>
static void def_free_parameters(nb::class_<Class>& cls) {
    cls.def_prop_ro(
        "free_parameters",
        [](nb::pointer_and_handle<Class> held) {
            Class& self = *held.p;
            edi::detail::point_parameters(self);  // X12: each handle's row
            std::vector<edi::Parameter*> free = self.free_parameters();
            if constexpr (std::is_same_v<Class, edi::Project>) {
                // A Joint shared group is one fitted coordinate, free if any copy is (ADR-0116): listed once, by the
                // copy the fit's ties vary.
                if (!self.sequential_fit.declared() && self.fitting_mode == "joint" && !self.sequential_fit.shared.empty()) {
                    std::vector<edi::Parameter*> out;
                    for (edi::Parameter* parameter : free) {
                        edi::Parameter* counted = parameter;
                        if (edi::parametric_shared(self, *parameter)) {
                            if (const edi::Parameter* leader = edi::shared_leader(self, *parameter)) {
                                counted = const_cast<edi::Parameter*>(leader);  // the project's own parameter
                            }
                        }
                        if (std::find(out.begin(), out.end(), counted) == out.end()) out.push_back(counted);
                    }
                    return parameter_handles(self, held.h, out);
                }
            }
            return parameter_handles(self, held.h, free);
        },
        "The subset of `parameters` whose `free` is set and that a fit varies: a disabled link's, a structure no "
        "enabled link names and, under Le Bail or Pawley, what crysta leaves out (atoms, the link scale) are not "
        "listed; a Joint shared group counts once, by the copy the fit varies.");
}

// Pending scan edits live in the running model only: a save says how many it will not keep.
// A warning raised as an error stops the save before it writes.
static void warn_unfitted_edits(const edi::Project& project) {
    const std::size_t pending = project.sequential_fit.starts.size();
    if (pending == 0) return;
    const std::string message = std::to_string(pending) + (pending == 1 ? " edit" : " edits") +
                                " not yet fitted will not be kept";
    if (PyErr_WarnEx(PyExc_UserWarning, message.c_str(), 1) != 0) throw nb::python_error();
}

// The Python edi.IoError type (subclass of ValueError), kept alive for the exception translator so a
// fail-closed C++ IoError surfaces as a structured Python error carrying a `.diagnostics` mapping.
static nb::object* g_io_error_type = nullptr;

// The validation taxonomy. `ValidationError` is-a `IoError` (so is-a `ValueError`); the three tier
// subclasses are selected by the C++ error's tier. Kept alive as module attributes; the translator
// is registered AFTER IoError's so it runs first.
struct ValidationErrorTypes {
    nb::object base;
    nb::object syntax;
    nb::object schema;
    nb::object domain;
};
static ValidationErrorTypes* g_validation_types = nullptr;

// The Python-side family registries: one dict per factory, seeded with the implemented concretes (None
// marks a reserved row); the category getters construct through these, so a Python-registered class is
// served like a built-in one.
static nb::object* g_peak_registry = nullptr;
static nb::object* g_instrument_registry = nullptr;
static nb::object* g_absorption_registry = nullptr;
static nb::object* g_surface_roughness_registry = nullptr;

static std::string derive_registration_token(const nb::object& cls, char separator = '-') {
    for (const char* attr : {"tag", "token", "type_token"}) {
        if (nb::hasattr(cls, attr)) {
            nb::object value = nb::getattr(cls, attr);
            if (nb::isinstance<nb::str>(value)) {
                return nb::cast<std::string>(value);
            }
        }
    }
    // Derive a token from the class name when it supplies none.
    const std::string name = nb::cast<std::string>(nb::getattr(cls, "__name__"));
    std::string token;
    for (std::size_t i = 0; i < name.size(); ++i) {
        const char c = name[i];
        if (c >= 'A' && c <= 'Z') {
            if (i != 0) {
                token.push_back(separator);
            }
            token.push_back(static_cast<char>(c - 'A' + 'a'));
        } else {
            token.push_back(c);
        }
    }
    return token;
}

static nb::object registry_lookup(const nb::object& registry, const std::string& token) {
    // Typed dict access, not a stringly attribute dispatch on the removed leaf spelling (r113:
    // the source scanner fails closed on an owner-unresolved literal lookup — and the registry
    // IS a dict, so say so with the typed API).
    const nb::dict rows = nb::cast<nb::dict>(registry);
    if (!rows.contains(token.c_str())) {
        throw std::invalid_argument("'" + token +
                                    "' has no registered concrete class (reserved or unknown)");
    }
    nb::object cls = nb::cast<nb::object>(rows[token.c_str()]);
    if (cls.is_none()) {
        throw std::invalid_argument("'" + token +
                                    "' has no registered concrete class (reserved or unknown)");
    }
    return cls;
}

static nb::object* g_bragg_experiment_cls = nullptr;


// The data collection's index (ADR-0068), read by the core's one parser: entries as dicts for the Python surface.
static nb::dict collection_entry(const edi::online::Entry& e) {
    nb::dict out;
    out["id"] = e.id;
    out["kind"] = e.kind;
    out["name"] = e.name;
    out["description"] = e.description;
    out["formula"] = e.formula;
    nb::list elements;
    for (const std::string& symbol : e.elements) elements.append(symbol);
    out["elements"] = elements;
    out["space_group"] = e.space_group;
    nb::list cell;
    for (double v : e.cell) cell.append(v);
    out["cell"] = cell;
    out["radiation"] = e.radiation;
    out["technique"] = e.technique;
    out["instrument"] = e.instrument;
    out["facility"] = e.facility;
    out["source"] = e.source;
    for (const auto& [key, value] : {std::pair{"authors", &e.authors}, std::pair{"journal", &e.journal}, std::pair{"volume", &e.volume},
                                     std::pair{"first_page", &e.first_page}, std::pair{"year", &e.year}, std::pair{"doi", &e.doi}})
        out[key] = *value;
    out["reference"] = edi::online::short_reference(e);
    nb::list structures;  // an experiment's linked structures, by their entry ids
    for (const std::string& id : e.structures) structures.append(id);
    out["structures"] = structures;
    nb::list files;
    for (const edi::online::File& f : e.files) {
        nb::dict file;
        file["path"] = f.path;
        file["format"] = f.format;
        file["sha256"] = f.sha256;
        if (f.bytes >= 0) file["bytes"] = f.bytes;
        else file["bytes"] = nb::none();
        files.append(file);
    }
    out["files"] = files;
    return out;
}

static edi::online::Query collection_query(const std::map<std::string, std::string>& fields) {
    edi::online::Query q;
    const auto take = [&fields](const char* key) { const auto it = fields.find(key); return it == fields.end() ? std::string() : it->second; };
    q.id = take("id");
    q.name = take("name");
    q.formula = take("formula");
    q.elements = take("elements");
    q.space_group = take("space_group");
    q.radiation = take("radiation");
    q.technique = take("technique");
    q.instrument = take("instrument");
    return q;
}

static nb::list active_tags(const nb::object& registry) {
    std::vector<std::string> tags;
    for (auto item : nb::cast<nb::dict>(registry)) {
        if (!nb::borrow(item.second).is_none()) {
            tags.push_back(nb::cast<std::string>(nb::str(item.first)));
        }
    }
    std::sort(tags.begin(), tags.end());
    nb::list out;
    for (const std::string& tag : tags) {
        out.append(nb::str(tag.c_str()));
    }
    return out;
}

static nb::object factory_create(const nb::object& registry, const std::string& tag,
                                 nb::object experiment) {
    nb::object cls = registry_lookup(registry, tag);
    if (experiment.is_none()) {
        experiment = (*g_bragg_experiment_cls)();
    }
    return cls(experiment);
}

static nb::object peak_factory_create(const std::string& tag, nb::object experiment) {
    if (!experiment.is_none()) {
        return factory_create(*g_peak_registry, tag, std::move(experiment));
    }
    const nb::object cls = registry_lookup(*g_peak_registry, tag);
    const auto mode = edi::peak_type_beam_mode(tag);
    if (!mode) {
        throw std::invalid_argument("peak type '" + tag + "' has no registered beam mode");
    }
    experiment = (*g_bragg_experiment_cls)();
    auto& model = nb::cast<edi::ExperimentBase&>(experiment);
    model.experiment_type.beam_mode = mode;
    edi::select_peak_profile(model, tag);
    if (*mode == edi::BeamModeEnum::CONSTANT_WAVELENGTH) {
        model.peak.broad_gauss_u = edi::Parameter(0.0);
        model.peak.broad_gauss_v = edi::Parameter(0.0);
        model.peak.broad_gauss_w = edi::Parameter(0.0);
        edi::canonicalize_peak_specs(model.peak);
    }
    return cls(experiment);
}

static nb::dict copy_registry(const nb::object& registry) {
    nb::dict out;
    for (auto item : nb::cast<nb::dict>(registry)) {
        out[item.first] = item.second;
    }
    return out;
}

// The STAR timestamp ('%d %b %Y %H:%M:%S', UTC) as a UTC-aware python datetime — the
// counterpart value semantics (the storage string must not leak). The persisted snapshot
// must BE the state a caller observes after a successful save — `last_modified` advances
// BEFORE the write, so the record carries the advanced value, and a FAILED publication
// rolls it back, so failure mutates nothing. One helper for all three save routes; the
// closed class was "serialize, then mutate what the snapshot claimed to have serialized",
// which left disk one successful save behind forever.
static void save_project_advancing_last_modified(edi::Project& self, const std::string& directory, bool overwrite,
                                                 const std::string& advice) {
    // The whole save sequence runs on a copy (edi ADR-0052): the project takes the copy's settled state only once
    // the files hold their final bytes, so a refusal anywhere in it leaves the project as it was.
    edi::Project candidate = self;
    candidate.metadata.update_last_modified();
    {
        // The save waits for the project's lock: another Python thread may hold it while it needs the interpreter.
        const nb::gil_scoped_release unlocked;
        edi::save_copy_in_place(self, candidate, directory, overwrite, advice);
    }
    self.metadata.last_modified = candidate.metadata.last_modified;
    edi::adopt_settled_project(self, candidate);
}

// Python's save_as and export write only to a name nothing holds, as the app's Save project as does (ADR-0137): an
// existing entry, an empty folder or the project's own earlier place included, or a stopped save beside the name.
static void refuse_taken_name(const std::filesystem::path& target) {
    std::error_code error;
    if (std::filesystem::exists(std::filesystem::symlink_status(target, error)))
        throw edi::IoError("'" + utf8_text(target) +
                           "' already exists: use save() for the open project, or choose a new name. To use this name "
                           "again after an earlier run, first rename what is there, or delete it if you need "
                           "nothing in it");
    if (edi::stopped_save_beside(core_path(target)))
        throw edi::IoError("a save was stopped at '" + utf8_text(target) +
                           "'; open that project to get it back, or choose a new name");
}

static std::filesystem::path new_name_target(const std::filesystem::path& given) {
    std::filesystem::path target = std::filesystem::absolute(given).lexically_normal();
    if (target.filename().empty()) target = target.parent_path();
    return target;
}

// Runs `publish` under the lock of the name it fills, after looking again that nothing holds it.
static void publish_to_new_name(const std::filesystem::path& target, const std::function<void()>& publish) {
    const std::shared_ptr<void> held = edi::lock_project(core_path(target));
    refuse_taken_name(target);
    try {
        publish();
    } catch (const edi::detail::NameTakenError&) {
        refuse_taken_name(target);
        throw;
    }
}

// save_as to a folder: the save is written in a private folder beside the name, so its links read the same from
// there, and renamed to the name, which must be free.
static void save_to_new_folder(edi::Project& self, const std::filesystem::path& directory) {
    namespace fs = std::filesystem;
    const fs::path target = new_name_target(directory);
    refuse_taken_name(target);
    edi::Project candidate = self;
    candidate.metadata.update_last_modified();
    std::string stage;
    {
        const nb::gil_scoped_release unlocked;
        try {
            stage = edi::detail::fresh_archive_directory_at("save", core_path(target.parent_path()));
            edi::save_project(candidate, stage);
            edi::adopt_saved_project(candidate, stage);
            // An opened archive's folder is edi's own temporary one, so its permissions say nothing.
            edi::detail::set_new_folder_access(stage, self.archive.empty() ? self.path : std::string());
            publish_to_new_name(target, [&] { edi::detail::rename_directory_no_replace(stage, core_path(target)); });
        } catch (...) {
            if (!stage.empty()) edi::remove_archive_directory(stage);
            throw;
        }
        edi::remove_archive_directory(stage);  // forgets the stage, which is the project's folder now
    }
    const std::string where = core_path(target);
    self.metadata.last_modified = candidate.metadata.last_modified;
    edi::adopt_save_location(self, where);
    edi::adopt_settled_project(self, candidate);
    self.archive.clear();
    edi::remember_project_files(self, where);
}

static void warn_python(const std::string& message);

// Before anything is written at a new name: a save there goes through with the files that are left.
static void warn_missing_files(const edi::Project& self) {
    if (const std::string missing = edi::missing_files_text(self, self); !missing.empty())
        warn_python("The new project is incomplete: " + missing + " can no longer be found.");
}

// The folder or archive the project was opened from or last saved to, whose permissions a new archive of it takes.
static const std::string& own_place(const edi::Project& self) { return self.archive.empty() ? self.path : self.archive; }

// The folder the project of an archive works in, for a save to fill. It lies in a private folder, so nobody else
// reaches it whatever permissions the save gives it (ADR-0137).
static std::string archive_stage() {
    return (std::filesystem::path(edi::fresh_archive_directory("save")) / "project").string();
}

// A save to one file (.zip or .h5). A private copy of the project is written to `stage` with last_modified advanced,
// read back, recalculated and written again as the save sequence does (edi ADR-0052), so `stage` holds the final
// bytes; only those are published. Any refusal before that removes the stage and leaves the project and the archive
// as they were. The project then takes the copy's settled state, with no file read or written, and works from
// `stage`. Python holds references into the project, so it is never replaced by the copy. `fresh` publishes only to a
// name nothing holds, never replacing what another writer put there meanwhile.
static void save_archive_then_adopt(edi::Project& self, const std::string& stage, const std::string& archive,
                                    bool fresh = false) {
    std::string modified;
    std::optional<edi::Project> settled;
    try {
        settled.emplace(self);
        edi::Project& candidate = *settled;
        candidate.metadata.update_last_modified();
        // The save waits for the project's lock: another Python thread may hold it while it needs the interpreter.
        const nb::gil_scoped_release unlocked;
        edi::require_same_place(candidate);
        // The project keeps the checksum of each outside file the archive links, so later saves keep that file.
        edi::record_linked_file_digests(candidate);
        edi::save_project(candidate, stage);
        edi::adopt_saved_project(candidate, stage);
        modified = candidate.metadata.last_modified;
        if (fresh) {
            publish_to_new_name(new_name_target(archive), [&] {
                edi::detail::write_project_archive_fresh(stage, archive, candidate, own_place(self));
            });
        } else {
            edi::write_project_archive(stage, archive, candidate);
        }
    } catch (...) {
        edi::remove_archive_directory(stage);
        throw;
    }
    // The archive now holds the candidate's final bytes: the project takes the candidate's settled state without a
    // further read or write, so nothing after publication can fail half done.
    self.metadata.last_modified = modified;
    edi::adopt_save_location(self, edi::keep_working_folder(*settled, stage));
    edi::adopt_settled_project(self, *settled);
    self.archive = archive;
    edi::remember_project_files(self, archive);
}

// Rewrite the archive a project was opened from or saved to: staged on a copy of the folder it works in, which keeps
// the files the save does not write (copied data, reports).
static void resave_archive(edi::Project& self, bool overwrite, const std::string& advice,
                           const std::string& beside_advice) {
    std::shared_ptr<void> archive_lock;  // from the look at the archive to its rewrite, against another save of it
    const std::string stage = archive_stage();
    try {
        // The copy is one state of the folder: taken under its lock, after a stopped write or results publication
        // is settled (ADR-0137).
        const nb::gil_scoped_release unlocked;
        archive_lock = edi::lock_project(self.archive);
        const std::shared_ptr<void> held = edi::lock_project(self.path);
        if (!overwrite) {
            edi::require_unchanged_files(self, self.archive, advice);
            if (const std::string others = edi::files_beside_project(self.path); !others.empty()) {
                throw edi::IoError("the project was not saved: " + self.archive +
                                   " also holds files beside the project, which the save would remove: " + others +
                                   ". " + beside_advice);
            }
        }
        edi::require_project_files(self, self);
        edi::recover_project_writes(self.path);
        edi::recover_scan_publication(self.path);
        std::filesystem::copy(std::filesystem::path(self.path), std::filesystem::path(stage),
                              std::filesystem::copy_options::recursive | std::filesystem::copy_options::overwrite_existing);
    } catch (...) {
        edi::remove_archive_directory(stage);
        throw;
    }
    const std::string old = self.path;
    save_archive_then_adopt(self, stage, self.archive);
    // The stage holds everything the old folder did; only a folder an archive was unpacked into is ever removed.
    edi::remove_archive_directory(old);
}

static nb::object star_datetime(const std::string& stored) {
    std::tm tm{};
    std::istringstream stream(stored);
    stream.imbue(std::locale::classic());
    stream >> std::get_time(&tm, "%d %b %Y %H:%M:%S");
    if (stream.fail()) {
        throw std::invalid_argument("unparseable STAR timestamp '" + stored + "'");
    }
    const nb::object datetime = nb::module_::import_("datetime");
    return datetime.attr("datetime")(tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour,
                                     tm.tm_min, tm.tm_sec, 0,
                                     datetime.attr("timezone").attr("utc"));
}

static std::string peak_token_of(const edi::ExperimentBase& experiment) {
    return edi::effective_peak_type(experiment);
}

// One validation rule for the project name, whichever spelling sets it: a name lands in
// filesystem paths at save, so a path separator refuses at the boundary.
static std::string validated_project_name(const std::string& value) {
    if (value.find('/') != std::string::npos || value.find('\\') != std::string::npos) {
        throw std::invalid_argument("project name '" + value +
                                    "' must not contain a path separator ('/' or '\\')");
    }
    return value;
}


// --- the declared relations (edi ADR-0024) --------------------------------------------------------

// crysta's coded warnings, as Python warnings led by the code.
static void warn_python(const std::string& message) {
    if (!edi::log_shows("warning")) {
        return;
    }
    warn_text(message);
}

// After a save, never before its last step: Python can be set to raise a warning as an error.
static void warn_unsaved(const edi::UnsavedCorrelations& left_out) {
    if (!left_out.note().empty()) warn_python(left_out.note());
}

// What the reader did with the uncertainties of the file at `path`, as core reads it; nothing for an empty note.
static void warn_uncertainties(const std::string& path, const std::string& note) {
    if (!note.empty()) warn_python(utf8_text(std::filesystem::path(path).filename()) + ": " + note);
}

// The lines of a reflection file that are not reflections and were read past: how many, and the first few by number.
static void warn_skipped_lines(const std::string& path, const std::vector<std::size_t>& lines) {
    if (lines.empty()) return;
    constexpr std::size_t kNamed = 5;
    std::string message = utf8_text(std::filesystem::path(path).filename()) + ": " + std::to_string(lines.size()) +
                          (lines.size() == 1 ? " line skipped that is not a reflection (line "
                                             : " lines skipped that are not reflections (lines ");
    for (std::size_t i = 0; i < std::min(lines.size(), kNamed); ++i) message += (i == 0 ? "" : ", ") + std::to_string(lines[i]);
    warn_python(message + (lines.size() > kNamed ? ", ...)" : ")"));
}

// A data file read into an experiment just made for it.
static edi::PlainDataLoad load_made_for_file(const edi::BraggPdExperiment& experiment, const std::string& path) {
    const std::string file = core_path_text(path);
    edi::DatasetBanks banks;
    banks.made_for_file = true;
    edi::PlainDataLoad load = edi::experiment_with_plain_data(experiment, file, file, false, banks);
    if (load.bin_counts) warn_python(edi::kGsasBinCountsNote);
    warn_uncertainties(file, load.uncertainties);
    return load;
}

// The project a relation row belongs to, once that project handed its collection out; else null.
static edi::Project* host_of(const edi::ItemKey& key) {
    const edi::detail::KeyedBase* owner = key.owner();
    return owner != nullptr ? owner->host() : nullptr;
}

// Before a calculation or fit: crysta re-marks every parameter and clears a dependent's stale free flag
// with its warning, as crysta's own entry points do. A set that cannot hold is refused by the call itself.
// The project's linked data, checked and fetched through the Python transports (edi._collection), before
// anything reads it (edi ADR-0130): a fit or a calculation never reads a linked file the cache holds unchecked.
static void prepare_linked(edi::Project& self) {
    nb::module_::import_("edi._collection").attr("_fill_linked")(nb::cast(self, nb::rv_policy::reference));
}

// While a new alias or constraint is tried: one that would mix two kinds of displacement is refused, not told.
static bool relation_on_trial = false;  // under the GIL

// A constraint that came to tie displacement values of two kinds by an edit stays, and is told once (ADR-0024).
static void warn_mixed_displacements(edi::Project& project, const std::vector<edi::Diagnostic>& problems) {
    if (relation_on_trial) return;
    std::vector<std::string> mixed;
    std::vector<edi::Diagnostic> fresh;
    for (const edi::Diagnostic& problem : problems) {
        if (problem.code != edi::kMixedDisplacementCode) continue;
        mixed.push_back(problem.code + ": " + problem.message);  // as relation_problems gives it
        if (std::ranges::find(project.told_mixed_displacements, mixed.back()) == project.told_mixed_displacements.end())
            fresh.push_back(problem);
    }
    project.told_mixed_displacements = std::move(mixed);
    if (!fresh.empty()) warn_python(edi::mixed_displacement_text(fresh, false));
}

static void warn_dependents(edi::Project& project) {
    try {
        edi::refresh_relations(project, warn_python);
        project.told_mixed_displacements.clear();
    } catch (const edi::ValidationError& refusal) {  // refused at use
        warn_mixed_displacements(project, refusal.diagnostics());
    }
}

// The same for a new alias or constraint, refused only for what it adds: a problem the project held before it is
// another one's to repair (ADR-0024).
static void check_added_relation(edi::Project& project, const std::vector<std::string>& before) {
    try {
        edi::refresh_relations(project, warn_python);
    } catch (const edi::ValidationError& refusal) {
        if (before.empty()) throw;
        std::vector<edi::Diagnostic> added;
        for (const edi::Diagnostic& problem : refusal.diagnostics()) {
            std::string shown = problem.code;  // as relation_problems gives it
            shown += ": ";
            shown += problem.message;
            if (std::ranges::find(before, shown) == before.end()) added.push_back(problem);
        }
        if (!added.empty()) throw edi::DomainValidationError(std::move(added));
    }
}

// Puts a new alias or constraint into its collection; the caller then checks it and takes a refused one out.
static void put_on_trial(const std::function<void()>& put) {
    relation_on_trial = true;
    const std::unique_ptr<bool, void (*)(bool*)> ends(&relation_on_trial, [](bool* flag) { *flag = false; });
    put();
}

// After an edit of the relations: it is an edit of the project, so the computed categories go stale
// and the next read or calculation applies the new relations; crysta re-marks every parameter and
// clears a newly dependent free flag with its warning. No parameter value is written here. A set that
// cannot hold yet stays as declared; the next calculation, fit or save refuses it with crysta's code.
static void relations_changed(edi::Project& project) {
    project.note_edit();
    warn_dependents(project);
}

// Runs a change that can take parameters out of the model, and says which aliases and constraints went with them (edi
// ADR-0024). A change inside another one is the outer one's to tell.
static void change_with_names(edi::Project* project, const std::function<void()>& change) {
    static bool inside = false;  // under the GIL
    if (project == nullptr || inside) {
        change();
        return;
    }
    edi::RemovedNames gone;
    {
        inside = true;
        const std::unique_ptr<bool, void (*)(bool*)> leave(&inside, [](bool* flag) { *flag = false; });
        gone = edi::remove_with_names(*project, change);
    }
    if (gone.empty()) return;
    try {
        relations_changed(*project);
    } catch (const nb::python_error&) {
        throw;  // a warning the caller made an error
    } catch (const std::exception&) {  // NOLINT(bugprone-empty-catch): the change is made, the next calculation refuses
    }
    warn_text("removed with it: " + gone.text());
}

// The project a parameter handle belongs to, through the row it is attached to (X12); null for one no
// project holds. The row's collection names the project that adopted it, which may have been destroyed
// (the link then reads none) or may no longer hold the row (removed, replaced or moved to another
// project), so the project must still hold this very parameter: in a fit slot or among the values its
// pages list, a setup value such as a bank angle included (edi ADR-0053).
static edi::Project* project_of(const edi::Parameter& parameter) {
    const edi::detail::RowLink* link = parameter.category.get();
    const edi::detail::Membership* record = link != nullptr ? link->record() : nullptr;
    edi::Project* project =
        record != nullptr && record->owner != nullptr ? record->owner->host() : nullptr;
    if (project == nullptr) {
        return nullptr;
    }
    for (const edi::NamedSlot& slot : edi::named_slots(*project)) {
        if (slot.parameter == &parameter) {
            return project;
        }
    }
    for (const edi::ParameterEntry& entry : edi::parameter_entries(*project)) {
        if (entry.parameter == &parameter) {
            return project;
        }
    }
    return nullptr;
}

// The project a structure or an experiment belongs to, as project_of finds it for its parameters.
template <class Block>
static const edi::Project* project_holding(const Block& block) {
    for (const edi::Parameter* parameter : const_cast<Block&>(block).parameters())  // only read
        if (const edi::Project* project = project_of(*parameter); project != nullptr) return project;
    return nullptr;
}

// Whether the parameter is one the project's last fit varied, by the list the result holds.
static bool named_in_fit(const edi::Parameter& parameter) {
    edi::Project* project = project_of(parameter);
    if (project == nullptr) return false;
    const std::set<std::string> varied = edi::varied_by_fit(*project);
    return std::ranges::any_of(edi::named_slots(*project), [&](const edi::NamedSlot& slot) {
        return slot.parameter == &parameter && varied.contains(slot.unique_name);
    });
}

// Everything the relations of a project are made from, and the marks and free flags they left: equal texts mean
// another refresh would change nothing and warn of nothing.
static std::string relation_state(edi::Project& project) {
    std::string out = edi::detail::canonical_encoding(project);
    const auto add = [&out](const std::string& text) { out += std::to_string(text.size()) + ':' + text; };
    add(edi::detail::relation_inputs(project.aliases, project.constraints));
    for (const auto& row : project.sequential_fit.shared) add(row->parameter_unique_name.value());
    out += 's';
    for (const auto& row : project.experiment_sets) {
        add(row->id.value());
        add(row->template_experiment_id.value());
    }
    out += 'm';
    for (const auto& row : project.experiment_set_members) {
        add(row->experiment_id.value());
        add(row->set_id.value());
    }
    out += 'd';
    for (const auto& row : project.experiment_datasets) {
        add(row->dataset_id.value());
        add(row->experiment_id.value());
        add(row->shared_dataset);
    }
    for (const edi::NamedSlot& slot : edi::named_slots(project)) {
        add(slot.unique_name);
        out += std::to_string(reinterpret_cast<std::uintptr_t>(slot.parameter));
        out += slot.parameter->free.get() ? 'f' : '-';
        out += slot.parameter->computed ? 'c' : '-';
        out += std::to_string(static_cast<int>(slot.parameter->dependence));
    }
    return out;
}

// warn_dependents for a read: a loop over a project's parameters refreshes its relations once, not at every parameter.
static void dependents_for_read(edi::Project& project) {
    static std::string last;  // under the GIL
    if (relation_state(project) == last) return;
    last.clear();  // a warning made an error ends the refresh here
    warn_dependents(project);
    last = relation_state(project);
}

// A parameter's dependence as it is now. An edit that reaches no project (a space-group change) can
// leave the marks behind, so the project's relations are refreshed first. A parameter no live project
// holds (removed, moved, or its project destroyed) is set by no relation: the mark a former project
// left is cleared, so its readers and its free flag agree.
static edi::Dependence dependence_now(edi::Parameter& parameter) {
    edi::Project* project = project_of(parameter);
    if (project == nullptr) {
        parameter.dependence = edi::Dependence::Independent;
        return edi::Dependence::Independent;
    }
    dependents_for_read(*project);
    return parameter.dependence;
}

// A parameter's fit mark as the project holding it is now (ADR-0053); one no project holds is judged by its
// dictionary entry alone, a descriptor or not.
static void fittability_now(edi::Parameter& parameter) {
    if (edi::Project* project = project_of(parameter); project != nullptr) {
        edi::refresh_fittability(*project);
        return;
    }
    const bool descriptor =
        parameter.spec != nullptr && edi::is_descriptor(std::string(parameter.spec->category) + "." + parameter.spec->name);
    parameter.fit_blocker = descriptor ? edi::FitBlocker::Descriptor : edi::FitBlocker::None;
    parameter.fit_reason = descriptor ? edi::fit_reason(edi::FitBlocker::Descriptor) : std::string();
}

// A parameter's name in a refusal: its unique name in the project holding it, or its path there for a value no
// fit slot names, else its own name.
static std::string parameter_name(edi::Parameter& parameter) {
    if (edi::Project* project = project_of(parameter); project != nullptr) {
        for (const edi::NamedSlot& slot : edi::named_slots(*project)) {
            if (slot.parameter == &parameter) {
                return slot.unique_name;
            }
        }
        for (const edi::ParameterEntry& entry : edi::parameter_entries(*project)) {
            if (entry.parameter == &parameter) {
                return entry.path;
            }
        }
    }
    return parameter.spec != nullptr ? parameter.spec->name : std::string("parameter");
}

// The structure holding the row of a parameter (a site's, a tensor's), in a project or not; null otherwise.
static const edi::Structure* structure_of(const edi::Parameter& parameter) {
    const edi::detail::RowLink* link = parameter.category.get();
    const edi::detail::Membership* record = link != nullptr ? link->record() : nullptr;
    return record != nullptr && record->owner != nullptr ? record->owner->holder() : nullptr;
}

// `variants`, when given, are those of the block the parameter is shown in; else they are found through the project
// holding the parameter, or the structure holding its row.
static ShownParameter shown_parameter(edi::Parameter& parameter, const Variants* variants) {
    if (parameter.spec == nullptr || !edi::has_item(edi::uid_of(*parameter.spec))) {
        return {"Parameter", nb::cast<std::string>(nb::repr(nb::float_(parameter.value.get()))), {}};
    }
    (void)dependence_now(parameter);
    std::string rule = edi::kDefaultSuRule;
    std::string variant;
    const auto pick = [&parameter, &variant](const Variants& found_in) {
        if (const auto found = found_in.find(&parameter); found != found_in.end()) {
            variant = found->second;
        }
    };
    const edi::Project* project = project_of(parameter);
    if (project != nullptr) {
        rule = project->su_rule;
    }
    // The variant follows the parameter's owner as its handle reached it, held by a project or not: a site's
    // isotropic ADP its type, an experiment's wavelength its doublet; else the project or structure holding it.
    const edi::AtomSite* site = parameter.category.site();
    if (variants != nullptr) {
        pick(*variants);
    } else if (site != nullptr && &site->adp_iso == &parameter) {
        variant = site->adp_type.value();
    } else if (const edi::ExperimentBase* experiment = parameter.category.experiment()) {
        pick(edi::parameter_variants(*experiment));
    } else if (project != nullptr) {
        pick(edi::parameter_variants(*project));
    } else if (const edi::Structure* structure = structure_of(parameter)) {
        pick(edi::parameter_variants(*structure));
    }
    const std::string uid = edi::uid_of(*parameter.spec);
    // The digits of the field and of the file: every one where rounding by the s.u. would not load or calculate.
    const crysta::Uncertainty& su = parameter.uncertainty.get();
    const bool exact = project != nullptr && su.is_known() && *su != 0.0 &&
                       edi::written_exactly(edi::shown_spelling(*project), *project, parameter);
    return {edi::label(uid, variant), edi::display_text(parameter, rule, variant, exact), edi::units_label(uid, variant)};
}

// The Python object that owns a parameter's storage: its keyed row (a site, a background point or term,
// a texture row, a linked structure) or, for a block field, its structure or experiment. None when the project holds none.
// The structure whose sites hold `site`, in a project or not; null for a site no structure holds.
static edi::Structure* holding_structure(edi::AtomSite& site) {
    const edi::detail::Membership* record = site.row.record();
    return record != nullptr && record->owner != nullptr ? record->owner->holder() : nullptr;
}

static nb::object owner_of(edi::Project& project, const edi::Parameter* parameter) {
    const auto holds = [parameter](auto& node) {
        for (const edi::Parameter* held : node.parameters()) {
            if (held == parameter) {
                return true;
            }
        }
        return false;
    };
    for (const std::shared_ptr<edi::Structure>& structure : project.structures) {
        for (const std::shared_ptr<edi::AtomSite>& site : structure->atom_sites) {
            if (holds(*site)) {
                return nb::cast(site);
            }
        }
        for (const std::shared_ptr<edi::AtomSiteAniso>& tensor : structure->atom_site_aniso) {
            if (holds(*tensor)) {
                return nb::cast(tensor);
            }
        }
        if (holds(structure->cell)) {
            return nb::cast(structure);
        }
    }
    for (const std::shared_ptr<edi::BraggPdExperiment>& experiment : project.experiments) {
        for (const std::shared_ptr<edi::PrefOrient>& row : experiment->preferred_orientation) {
            if (holds(*row)) {
                return nb::cast(row);
            }
        }
        for (const std::shared_ptr<edi::SampleBroadening>& row : experiment->sample_broadening) {
            if (holds(*row)) {
                return nb::cast(row);
            }
        }
        for (const std::shared_ptr<edi::MicrostructureShape>& row : experiment->microstructure_shape) {
            if (holds(*row)) {
                return nb::cast(row);
            }
        }
        for (const std::shared_ptr<edi::SizeCoefficient>& row : experiment->size_coefficients) {
            if (holds(*row)) {
                return nb::cast(row);
            }
        }
        for (const std::shared_ptr<edi::StrainCoefficient>& row : experiment->strain_coefficients) {
            if (holds(*row)) {
                return nb::cast(row);
            }
        }
        for (const std::shared_ptr<edi::LinkedStructure>& link : experiment->linked_structures) {
            if (holds(*link)) {
                return nb::cast(link);
            }
        }
        for (const std::shared_ptr<edi::LineSegment>& point : experiment->background) {
            if (holds(*point)) {
                return nb::cast(point);
            }
        }
        for (const std::shared_ptr<edi::PolynomialTerm>& term : experiment->background_terms) {
            if (holds(*term)) {
                return nb::cast(term);
            }
        }
        if (holds(experiment->peak) || holds(experiment->instrument) || holds(experiment->absorption) ||
            holds(experiment->surface_roughness)) {
            return nb::cast(experiment);
        }
    }
    return nb::none();
}

static void relations_changed(const edi::ItemKey& key) {
    if (edi::Project* project = host_of(key)) {
        relations_changed(*project);
    }
}

// A Python `use_model`: auto, subtract or ignore, or a boolean as diffraction-lib passes it (True subtracts the
// calculated peaks, False ignores them).
static std::string estimate_model_choice(const nb::object& use_model) {
    if (PyBool_Check(use_model.ptr())) {
        return nb::cast<bool>(use_model) ? "subtract" : "ignore";
    }
    if (!nb::isinstance<nb::str>(use_model)) {
        throw std::invalid_argument("use_model must be auto, subtract or ignore, got " +
                                    nb::cast<std::string>(nb::repr(use_model)) + ".");
    }
    return nb::cast<std::string>(use_model);
}

// A Python `n_points` as diffraction-lib admits it: None or an integer of at least 2 (a ValueError otherwise, as
// its check raises).
static std::optional<int> estimate_point_cap(const nb::object& n_points) {
    if (n_points.is_none()) {
        return std::nullopt;
    }
    if (!PyLong_Check(n_points.ptr())) {
        throw std::invalid_argument("n_points must be an integer >= 2, got " +
                                    nb::cast<std::string>(nb::repr(n_points)) + ".");
    }
    const long long value = nb::cast<long long>(n_points);
    if (value < 2 || value > std::numeric_limits<int>::max()) {
        throw std::invalid_argument("n_points must be an integer >= 2, got " + std::to_string(value) + ".");
    }
    return static_cast<int>(value);
}

// The background type set from Python follows the app's rule: the old type's points or terms go, and the new type
// starts with the constants it needs. A script that set them before the type would fit another background than it
// wrote, so what goes is named in a warning. A constant the old type gave itself goes without one.
static void set_background_type(edi::ExperimentBase& experiment, const std::string& token) {
    const std::vector<std::string> supported = edi::supported_background_types();
    if (std::find(supported.begin(), supported.end(), token) == supported.end()) {
        throw std::invalid_argument("unknown _background.type '" + token + "'");
    }
    const std::string old = experiment.background_type;
    std::vector<std::string> gone;
    if (token != old) {
        const auto counted = [&gone](std::size_t count, const std::string& one) {
            if (count != 0) gone.push_back(std::to_string(count) + " " + one + (count == 1 ? "" : "s"));
        };
        counted(experiment.background.size(), "point");
        counted(experiment.background_terms.size(), "term");
        if (old != "polynomial" && experiment.background_origin) gone.emplace_back("background_origin");
        if (old != "chebyshev" && experiment.background_x_min) gone.emplace_back("background_x_min");
        if (old != "chebyshev" && experiment.background_x_max) gone.emplace_back("background_x_max");
    }
    change_with_names(experiment.background.host(), [&] { edi::select_background_type(experiment, token); });
    if (gone.empty()) return;
    std::string names;
    for (std::size_t index = 0; index < gone.size(); ++index) {
        names += (index == 0 ? "" : index + 1 == gone.size() ? " and " : ", ") + gone[index];
    }
    warn_text("the background type changed from " + old + " to " + token + ", which removed " + names +
              " set before; set the type first, then its points, terms and constants");
}

namespace edi::views {
void after_change(const AliasesView& view) { relations_changed(*view.owner); }
// A link added or removed: the rows of a structure no longer linked go with their shared names (edi::settle_phase_rows).
void after_change(const LinkedStructuresView& view) {
    const auto& links = static_cast<const edi::detail::KeyedBase&>(view.owner->linked_structures);
    if (edi::Project* project = links.host()) edi::settle_phase_rows(*project, *view.owner);
}
void after_change(const ConstraintsView& view) { relations_changed(*view.owner); }
// A site added, removed or replaced: the tensor rows follow the sites' types.
void after_change(const AtomSitesView& view) { sync_atom_site_aniso(*view.owner); }

void after_change(const AtomSiteAnisoView& view) { sync_atom_site_aniso(*view.owner); }
// A moment added or replaced takes its symmetry form and tied components as a loaded one does.
void after_change(const AtomSiteMomentView& view) { complete_atom_site_moments(*view.owner); }
void after_change(const ExperimentsView& view) {
    settle_experiment_datasets(*view.owner);
    require_distinct_experiment_files(*view.owner);
}
}  // namespace edi::views

// The text either side of a constraint's first '=' (diffraction-lib Constraint._split_expression).
static std::pair<std::string, std::string> split_constraint(const std::string& text) {
    const auto trim = [](std::string value) {
        value.erase(0, value.find_first_not_of(" \t"));
        value.erase(value.find_last_not_of(" \t") + 1);
        return value;
    };
    const std::size_t equals = text.find('=');
    if (equals == std::string::npos) {
        return {trim(text), std::string()};
    }
    return {trim(text.substr(0, equals)), trim(text.substr(equals + 1))};
}

// ---: the R15 collection protocol ---------------------------------------
//
// One registrar per keyed view + its lazy query iterator. Verb semantics are the accepted plan's
// per-verb conformance table, read from upstream `R15` @0ffba46f: string lookup resolves the LAST
// duplicate, `add`-replacement and `remove` the FIRST; `[]` takes str (KeyError) or int
// (IndexError, negatives from the end), anything else TypeError in upstream's spelling; iteration
// yields ITEMS in insertion order; `keys`/`values`/`items` are lazy iterators over live storage
// (no list mutator exists to spell); `names` is the anchor's LIST — a fresh projected snapshot of
// immutable keys per read, so mutating it never reaches storage; mutation verbs return None.
// Lifetime: every borrowed object keeps its immediate lender's wrapper alive via keep_alive<0,1>;
// items ride shared_ptr.

// Moment membership can change whether crysta admits the complete structure. Prove the edit
// on copied rows first, then use the original mutation to keep its live collection and handles.
template <typename View, typename Change>
static void change_collection_membership(View& view, const Change& change) {
    if constexpr (std::is_same_v<View, edi::views::AtomSiteMomentView>) {
        if (!view.owner->magnetic->operations.empty()) {
            edi::Structure trial = *view.owner;
            View candidate{&trial, view.member, view.key};
            change(candidate, std::true_type{});
            after_change(candidate);
        }
    }
    // A dataset change is proven on a copy of the project's rows first: a refused name changes nothing.
    if constexpr (std::is_same_v<View, edi::views::ExperimentsView>) {
        edi::Project trial = *view.owner;
        View candidate{&trial, view.member, view.key};
        change(candidate, std::true_type{});
        after_change(candidate);
    }
    if constexpr (std::is_same_v<View, edi::views::LinkedStructuresView>) {
        // In a project a link comes and goes as the app's does (edi::append_phase, edi::retarget_phase,
        // edi::remove_phase), so its phase's size and strain, the shared groups and the aliases follow it, or the change
        // is refused with nothing changed. The verb runs first to learn the new list; the old one is put back and the
        // difference replayed, first on a copy of the project, so a step refused late leaves no earlier step behind.
        auto& links = view.owner->linked_structures;
        edi::Project* project = static_cast<const edi::detail::KeyedBase&>(links).host();
        if (project != nullptr) {
            using Ptr = edi::ItemVec<edi::LinkedStructure>::Ptr;
            const std::vector<Ptr> before(links.begin(), links.end());
            change(view, std::false_type{});
            const std::vector<Ptr> after(links.begin(), links.end());
            links.assign(before);
            const auto key = [](const Ptr& link) { return edi::datablock_key(link->structure_id.value(), "structure"); };
            const auto holds = [&key](const std::vector<Ptr>& list, const Ptr& link) {
                return std::any_of(list.begin(), list.end(), [&](const Ptr& other) { return key(other) == key(link); });
            };
            // A structure replaced in its place (the single-link setter, or a list of the same length) is a retarget,
            // as the app's structure selector makes it: the scale and the texture stay with the link.
            std::vector<std::size_t> retargets;
            if (before.size() == after.size()) {
                for (std::size_t i = 0; i < before.size(); ++i) {
                    if (!holds(after, before[i]) && !holds(before, after[i])) retargets.push_back(i);
                }
            }
            const auto retargeted = [&retargets](std::size_t i) {
                return std::find(retargets.begin(), retargets.end(), i) != retargets.end();
            };
            const auto replay = [&](edi::Project& target, edi::ExperimentBase& experiment) {
                for (const std::size_t i : retargets) {
                    edi::retarget_phase(target, experiment, *experiment.linked_structures[i],
                                        after[i]->structure_id.value());
                }
                for (std::size_t i = before.size(); i-- > 0;) {
                    if (!retargeted(i) && !holds(after, before[i])) edi::remove_phase(target, experiment, i, false);
                }
                for (std::size_t i = 0; i < after.size(); ++i) {
                    if (!retargeted(i) && !holds(before, after[i])) edi::append_phase(target, experiment, *after[i]);
                }
            };
            std::size_t index = 0;
            while (index < project->experiments.size() && project->experiments[index].get() != view.owner) ++index;
            if (index < project->experiments.size()) {
                edi::Project trial = *project;
                replay(trial, *trial.experiments[index]);
            }
            // A held link the verb dropped keeps its own structure: a retarget renames a copy in its place.
            for (const std::size_t i : retargets) {
                std::vector<Ptr> copied(links.begin(), links.end());
                copied[i] = std::make_shared<edi::LinkedStructure>(*before[i]);
                links.assign(std::move(copied));
            }
            change_with_names(project, [&] {
                try {
                    replay(*project, *view.owner);
                } catch (...) {
                    links.assign(before);
                    throw;
                }
                // The caller's own link objects, in the verb's order: their phases' rows are keyed by structure.
                links.assign(after);
                after_change(view);
            });
            return;
        }
    }
    const auto change_all = [&] {
        change(view, std::false_type{});
        after_change(view);
    };
    // What leaves takes the aliases of its parameters with it, and the constraints that use them (edi ADR-0024).
    edi::Project* const project = static_cast<const edi::detail::KeyedBase&>(view.vec()).host();
    if (project == nullptr) return change_all();
    change_with_names(project, change_all);
}

// An experiment added from Python: proven on a copy of the project first, then its membership rows settled and the
// experiment files kept distinct (ADR-0134), as every other change of the collection.
static void add_experiment_checked(edi::views::ExperimentsView& view, const std::string& key,
                                   std::shared_ptr<edi::BraggPdExperiment> item) {
    change_collection_membership(view, [&](edi::views::ExperimentsView& target, auto trial) {
        if constexpr (decltype(trial)::value) {
            target.set_item(key, std::make_shared<edi::BraggPdExperiment>(*item));
        } else {
            target.set_item(key, std::move(item));
        }
    });
}

// A loaded structure replaces the one of its name (R15). Two files can name their blocks alike,
// and a fitted structure's own file does, so what goes is told, before it goes: a warning raised
// as an error leaves the project as it was.
static void add_loaded_structure_told(edi::views::StructuresView& view,
                                      std::shared_ptr<edi::Structure> item) {
    const std::string key = view.key_of(*item);
    const std::ptrdiff_t at = view.place_of(key);
    const auto goes_unchanged = [&](const edi::Structure& held) {
        return edi::same_structure_state(held, *item) ||
               edi::same_structure_state(held, edi::Structure{});  // a new project's own
    };
    if (at >= 0 && !goes_unchanged(*view.vec()[static_cast<std::size_t>(at)]))
        warn_text("the project holds another structure named '" +
                  edi::KeyTraits<edi::Structure>::canonical(key) +
                  "', and the loaded one replaces it with its values, uncertainties, Free marks "
                  "and settings. To keep both, give one of them another name first");
    view.set_item(key, std::move(item));
}

// Experiments read from a file or a text, and their membership rows, added as one change: a name the project holds is
// refused, so no experiment is lost to an import, and the change is proven on a copy of the project first.
static void add_loaded_checked(edi::views::ExperimentsView& view, const std::vector<edi::BraggPdExperiment>& loaded,
                               const std::vector<edi::ExperimentDataset>& members) {
    change_collection_membership(view, [&](edi::views::ExperimentsView& target, auto) {
        for (const edi::BraggPdExperiment& experiment : loaded) edi::add_loaded_experiment(*target.owner, experiment);
        for (const edi::ExperimentDataset& member : members) target.owner->experiment_datasets.push_back(member);
    });
}

template <typename View, typename Iter, typename ItemT>
static void def_keyed_collection(nb::class_<View>& view_cls, nb::class_<Iter>& iter_cls) {
    iter_cls
        .def(
            "__iter__", [](Iter& self) -> Iter& { return self; }, nb::rv_policy::none)
        .def("__next__", [](Iter& self) -> nb::object {
            const edi::ItemVec<ItemT>& items = self.view.vec();
            if (self.index >= items.size()) {
                throw nb::stop_iteration();
            }
            const std::size_t i = self.index++;
            switch (self.mode) {
                case edi::views::IterMode::Keys: return nb::cast(self.view.key_of(*items[i]));
                case edi::views::IterMode::Values: return nb::cast(items[i]);
                case edi::views::IterMode::Items:
                    return nb::make_tuple(self.view.key_of(*items[i]), items[i]);
            }
            throw nb::stop_iteration();
        });
    view_cls
        .def("__len__", [](const View& self) { return self.vec().size(); })
        .def(
            "__iter__",
            [](const View& self) { return Iter{self, edi::views::IterMode::Values}; },
            nb::keep_alive<0, 1>())
        .def("__contains__",
             [](const View& self, const nb::object& key) {
                 if (nb::isinstance<nb::str>(key)) {
                     return self.find_last(nb::cast<std::string>(key)) >= 0;
                 }
                 // Anchor semantics (plan seam row 13): ordinary dict membership — a hashable
                 // non-str probe is absent (False), an unhashable one raises TypeError.
                 if (PyObject_Hash(key.ptr()) == -1) {
                     throw nb::python_error();
                 }
                 return false;
             })
        .def("__getitem__",
             [](const View& self, const nb::object& key) -> nb::object {
                 if (nb::isinstance<nb::int_>(key)) {
                     std::ptrdiff_t i = nb::cast<std::ptrdiff_t>(key);
                     const std::ptrdiff_t n = static_cast<std::ptrdiff_t>(self.vec().size());
                     if (i < 0) i += n;
                     if (i < 0 || i >= n) {
                         throw nb::index_error("collection index out of range");
                     }
                     return nb::cast(self.vec()[static_cast<std::size_t>(i)]);
                 }
                 if (nb::isinstance<nb::str>(key)) {
                     const std::string name = nb::cast<std::string>(key);
                     const std::ptrdiff_t at = self.find_last(name);
                     if (at < 0) {
                         throw nb::key_error(name.c_str());
                     }
                     return nb::cast(self.vec()[static_cast<std::size_t>(at)]);
                 }
                 const std::string msg =
                     "Collection indices must be str or int, not " +
                     nb::cast<std::string>(key.type().attr("__name__"));
                 throw nb::type_error(msg.c_str());
             })
        .def("__delitem__",
             [](View& self, const std::string& name) {
                 const std::ptrdiff_t at = self.find_first(name);
                 if (at < 0) {
                     throw nb::key_error(name.c_str());
                 }
                 change_collection_membership(self, [at](View& target, auto) {
                     target.vec().erase_at(static_cast<std::size_t>(at));
                 });
             })
        .def(
            "add",
            [](View& self, std::shared_ptr<ItemT> item) {
                const std::string name = self.key_of(*item);
                const bool added = self.find_first(name) < 0;
                change_collection_membership(self, [&](View& target, auto trial) {
                    if constexpr (decltype(trial)::value) {
                        target.set_item(name, std::make_shared<ItemT>(*item));
                    } else {
                        target.set_item(name, std::move(item));
                    }
                });
                if constexpr (std::is_same_v<ItemT, edi::AtomSite>)
                    if (added) warn_left_out_of_modes(*self.owner, name);
            },
            "item"_a,
            "Insert or replace a pre-built item under its identity key (R15: replace acts on the "
            "first match, in place; the passed object itself is stored).")
        .def(
            "remove",
            [](View& self, const std::string& name) {
                const std::ptrdiff_t at = self.find_first(name);
                if (at < 0) {
                    throw nb::key_error(name.c_str());
                }
                if constexpr (std::is_same_v<View, edi::views::StructuresView>) {
                    // A structure an experiment links stays: removing it would leave the link naming
                    // nothing. Remove the link first.
                    for (const auto& experiment : self.owner->experiments) {
                        for (const auto& link : experiment->linked_structures) {
                            if (link->structure_id.value() == name) {
                                throw std::invalid_argument("structure '" + name + "' is linked by experiment '" +
                                                            experiment->name + "'; remove that link first");
                            }
                        }
                    }
                }
                change_collection_membership(self, [at](View& target, auto) {
                    target.vec().erase_at(static_cast<std::size_t>(at));
                });
            },
            "name"_a,
            "Remove an item by its key (R15: KeyError when absent; a held item survives, "
            "detached).")
        .def(
            "clear",
            [](View& self) {
                change_collection_membership(self, [](View& target, auto) {
                    target.vec().clear();
                });
            },
            "Remove every item (R15; held items survive, detached).")
        // ADR-0016: the "these are the items" bulk path (StructureFactory.from_dict): the whole list
        // is admitted at once, so an internal duplicate id is refused by name rather than silently
        // collapsed by add()'s upsert. Private — no public surface change.
        .def(
            "_assign",
            [](View& self, std::vector<std::shared_ptr<ItemT>> items) {
                for (const std::shared_ptr<ItemT>& item : items) {
                    if (!item) {
                        throw nb::type_error("_assign: an item is None");
                    }
                    validate_insert(self, *item);
                }
                change_collection_membership(self, [&](View& target, auto trial) {
                    if constexpr (decltype(trial)::value) {
                        std::vector<std::shared_ptr<ItemT>> copies;
                        copies.reserve(items.size());
                        for (const auto& item : items) {
                            copies.push_back(std::make_shared<ItemT>(*item));
                        }
                        target.vec().assign(std::move(copies));
                    } else {
                        target.vec().assign(std::move(items));
                    }
                });
            },
            "items"_a)
        .def(
            "keys", [](const View& self) { return Iter{self, edi::views::IterMode::Keys}; },
            nb::keep_alive<0, 1>(), "Lazily yield keys in insertion order (R15).")
        .def(
            "values", [](const View& self) { return Iter{self, edi::views::IterMode::Values}; },
            nb::keep_alive<0, 1>(), "Lazily yield items in insertion order (R15).")
        .def(
            "items", [](const View& self) { return Iter{self, edi::views::IterMode::Items}; },
            nb::keep_alive<0, 1>(), "Lazily yield (key, item) pairs in insertion order (R15).")
        .def_prop_ro(
            "names",
            [](const View& self) {
                // R15 anchor-exact: upstream `names` returns list(self.keys()) — the projected
                // LIST of immutable keys, an explicit snapshot, never the collection whose
                // mutators used to vanish. The anchor outranks the local tuple safety
                // spelling.
                nb::list out;
                for (const auto& item : self.vec()) {
                    out.append(nb::cast(self.key_of(*item)));
                }
                return out;
            },
            "List of item keys in insertion order (upstream CollectionBase.names).");
}

static void def_collection_views(nb::module_& m) {
    using namespace edi::views;

    nb::class_<StructuresView> structures_view(
        m, "Structures",
        "Live keyed collection of the project's structures (R15; key: the datablock name).");
    nb::class_<StructuresIter> structures_iter(m, "_StructuresIterator");
    def_keyed_collection<StructuresView, StructuresIter, edi::Structure>(structures_view,
                                                                         structures_iter);
    structures_view.def(
        "create",
        [](StructuresView& self, const std::string& name) {
            auto built = std::make_shared<edi::Structure>();
            built->name = name;
            self.set_item(name, std::move(built));
        },
        nb::kw_only(), "name"_a,
        "Create a minimal named structure and add it (upstream Structures.create).");
    // The add_from_* loaders — upstream Structures/Experiments at 0ffba46f: delegate to the
    // committed Python-side factory (never duplicated), then insert the built item into LIVE
    // storage under its own parsed key (R15 add semantics); return None. add_from_edi_path
    // delegates to the same from_cif_path parser — edi's factories parse CIF and .edi text
    // through one committed path.
    structures_view.def(
        "add_from_cif_str",
        [](StructuresView& self, const std::string& cif_str) {
            nb::object built =
                nb::module_::import_("edi").attr("StructureFactory").attr("from_cif_str")(cif_str);
            auto item = nb::cast<std::shared_ptr<edi::Structure>>(built);
            add_loaded_structure_told(self, std::move(item));
        },
        "cif_str"_a,
        "Create a structure from CIF content and add it (upstream Structures.add_from_cif_str).");
    structures_view.def(
        "add_from_cif_path",
        [](StructuresView& self, const std::filesystem::path& cif_path) {
            nb::object built =
                nb::module_::import_("edi").attr("StructureFactory").attr("from_cif_path")(cif_path);
            auto item = nb::cast<std::shared_ptr<edi::Structure>>(built);
            add_loaded_structure_told(self, std::move(item));
        },
        "cif_path"_a,
        "Create a structure from a CIF file and add it (upstream Structures.add_from_cif_path).");
    structures_view.def(
        "add_from_edi_path",
        [](StructuresView& self, const std::filesystem::path& edi_path) {
            nb::object built =
                nb::module_::import_("edi").attr("StructureFactory").attr("from_cif_path")(edi_path);
            auto item = nb::cast<std::shared_ptr<edi::Structure>>(built);
            add_loaded_structure_told(self, std::move(item));
        },
        "edi_path"_a,
        "Create a structure from an .edi file and add it (upstream Structures.add_from_edi_path).");
    structures_view.def(
        "show_names",
        [](const StructuresView& self) {
            // Text emission rides the one committed text path — the ProjectMetadata.show_as_text
            // precedent (builtins print; edi has no upstream `console`) — carrying the anchor's
            // exact content: the header paragraph, then the printed names list
            // (Structures.show_names at 0ffba46f; R11: cheap, over the shipped `names` kernel).
            const nb::object print = nb::module_::import_("builtins").attr("print");
            print("Defined structures 🧩");
            nb::list out;
            for (const auto& item : self.vec()) {
                out.append(nb::cast(self.key_of(*item)));
            }
            print(out);
        },
        "List all structure names in the collection (upstream Structures.show_names).");

    nb::class_<ExperimentsView> experiments_view(
        m, "Experiments",
        "Live keyed collection of the project's experiments (R15; key: the datablock name).");
    nb::class_<ExperimentsIter> experiments_iter(m, "_ExperimentsIterator");
    def_keyed_collection<ExperimentsView, ExperimentsIter, edi::BraggPdExperiment>(
        experiments_view, experiments_iter);
    experiments_view.def(
        "create",
        [](ExperimentsView& self, const std::string& name,
           const std::optional<std::string>& sample_form, const std::optional<std::string>& beam_mode,
           const std::optional<std::string>& radiation_probe,
           const std::optional<std::string>& scattering_type) {
            // Upstream Experiments.create delegates to the factory; edi's factory is the
            // committed Python-side ExperimentFactory (D4) — delegated, never duplicated.
            nb::object from_scratch =
                nb::module_::import_("edi").attr("ExperimentFactory").attr("from_scratch");
            nb::object built = from_scratch(
                "name"_a = name, "sample_form"_a = sample_form.value_or(""),
                "beam_mode"_a = beam_mode.value_or(""),
                "radiation_probe"_a = radiation_probe.value_or(""),
                "scattering_type"_a = scattering_type.value_or(""));
            add_experiment_checked(self, name, nb::cast<std::shared_ptr<edi::BraggPdExperiment>>(built));
        },
        nb::kw_only(), "name"_a, "sample_form"_a = nb::none(), "beam_mode"_a = nb::none(),
        "radiation_probe"_a = nb::none(), "scattering_type"_a = nb::none(),
        "Add an experiment without associating a data file (upstream Experiments.create, "
        "delegating to ExperimentFactory.from_scratch).");
    // The experiment add_from_* loaders — same delegation shape as the structure ones
    // above (upstream Experiments at 0ffba46f).
    experiments_view.def(
        "add_from_cif_str",
        [](ExperimentsView& self, const std::string& cif_str) {
            nb::object built =
                nb::module_::import_("edi").attr("ExperimentFactory").attr("from_cif_str")(cif_str);
            auto item = nb::cast<std::shared_ptr<edi::BraggPdExperiment>>(built);
            add_loaded_checked(self, {*item}, {});
        },
        "cif_str"_a,
        "Add an experiment from a CIF string (upstream Experiments.add_from_cif_str).");
    experiments_view.def(
        "add_from_cif_path",
        [](ExperimentsView& self, const std::filesystem::path& cif_path) {
            nb::object built = nb::module_::import_("edi").attr("ExperimentFactory").attr(
                "from_cif_path")(cif_path);
            auto item = nb::cast<std::shared_ptr<edi::BraggPdExperiment>>(built);
            add_loaded_checked(self, {*item}, {});
        },
        "cif_path"_a,
        "Add an experiment from a CIF file path (upstream Experiments.add_from_cif_path).");
    experiments_view.def(
        "add_from_edi_path",
        [](ExperimentsView& self, const std::filesystem::path& edi_path) {
            // A file of several datasets adds them all, as one experiment named by the file (ADR-0134).
            std::vector<edi::ExperimentDataset> members;
            const auto loaded = edi::load_experiment_edi_files(*self.owner, {edi_path.string()}, warn_python, &members);
            add_loaded_checked(self, loaded, members);
        },
        "edi_path"_a,
        "Add an experiment from an .edi file (upstream Experiments.add_from_edi_path).");
    experiments_view.def(
        "add_from_data_path",
        [](ExperimentsView& self, const std::string& name, const std::filesystem::path& data_path,
           const std::optional<std::string>& sample_form, const std::optional<std::string>& beam_mode,
           const std::optional<std::string>& radiation_probe,
           const std::optional<std::string>& scattering_type) {
            nb::object built =
                nb::module_::import_("edi").attr("ExperimentFactory").attr("from_data_path")(
                    "name"_a = name, "data_path"_a = data_path,
                    "sample_form"_a = sample_form.value_or(""),
                    "beam_mode"_a = beam_mode.value_or(""),
                    "radiation_probe"_a = radiation_probe.value_or(""),
                    "scattering_type"_a = scattering_type.value_or(""));
            auto item = nb::cast<std::shared_ptr<edi::BraggPdExperiment>>(built);
            add_experiment_checked(self, name, std::move(item));
        },
        nb::kw_only(), "name"_a, "data_path"_a, "sample_form"_a = nb::none(),
        "beam_mode"_a = nb::none(), "radiation_probe"_a = nb::none(),
        "scattering_type"_a = nb::none(),
        "Add an experiment from a measured-data file path (upstream "
        "Experiments.add_from_data_path, delegating to ExperimentFactory.from_data_path).");
    experiments_view.def(
        "show_names",
        [](const ExperimentsView& self) {
            // Same emission precedent as Structures.show_names above (show_as_text's builtins
            // print), same anchor shape (Experiments.show_names at 0ffba46f).
            const nb::object print = nb::module_::import_("builtins").attr("print");
            print("Defined experiments 🔬");
            nb::list out;
            for (const auto& item : self.vec()) {
                out.append(nb::cast(self.key_of(*item)));
            }
            print(out);
        },
        "List all experiment names in the collection (upstream Experiments.show_names).");

    nb::class_<AtomSitesView> atom_sites_view(
        m, "AtomSites",
        "Live keyed collection of a structure's atom sites (R15; key: the site id).");
    nb::class_<AtomSitesIter> atom_sites_iter(m, "_AtomSitesIterator");
    def_keyed_collection<AtomSitesView, AtomSitesIter, edi::AtomSite>(atom_sites_view,
                                                                      atom_sites_iter);
    atom_sites_view.def(
        "create",
        [](AtomSitesView& self, const nb::kwargs& kwargs) {
            // Upstream CategoryCollection.create: default-construct, then a plain setattr loop
            // routed through the bound setters.
            auto built = std::make_shared<edi::AtomSite>();
            nb::object obj = nb::cast(built);
            for (auto kv : kwargs) {
                nb::setattr(obj, kv.first, kv.second);
            }
            // The key is copied BEFORE the move: argument evaluation order is unspecified, so
            // `set_item(built->id, std::move(built))` may null `built` first.
            const std::string key = built->id;
            const bool added = self.find_first(key) < 0;
            self.set_item(key, std::move(built));
            if (added) warn_left_out_of_modes(*self.owner, key);
        },
        "Create a new atom site from keyword attributes and add it (upstream "
        "CategoryCollection.create).");

    // Upstream's PrefOrients — the experiment's preferred-orientation rows keyed by structure_id
    // (R15). The engine links one structure, so the adapter refuses a second row at calculation;
    // the collection itself follows the shared protocol.
    // The anisotropic sites' tensors (diffraction-lib's AtomSiteAnisoCollection). Rows follow the
    // sites' types: a site gets one when its type becomes anisotropic.
    nb::class_<AtomSiteAnisoView> atom_site_aniso_view(
        m, "AtomSiteAnisoCollection",
        "Live keyed collection of a structure's anisotropic displacement tensors (key: the site id).");
    nb::class_<AtomSiteAnisoIter> atom_site_aniso_iter(m, "_AtomSiteAnisoIterator");
    def_keyed_collection<AtomSiteAnisoView, AtomSiteAnisoIter, edi::AtomSiteAniso>(
        atom_site_aniso_view, atom_site_aniso_iter);
    // The magnetic sites' moments, keyed by the site id (edi ADR-0078).
    nb::class_<AtomSiteMomentView> atom_site_moment_view(
        m, "AtomSiteMomentCollection",
        "Live keyed collection of a structure's magnetic moments (key: the site id).");
    nb::class_<AtomSiteMomentIter> atom_site_moment_iter(m, "_AtomSiteMomentIterator");
    def_keyed_collection<AtomSiteMomentView, AtomSiteMomentIter, edi::AtomSiteMoment>(
        atom_site_moment_view, atom_site_moment_iter);
    // The magnetic atom types' form factors, keyed by the type symbol.
    nb::class_<MagneticFormFactorView> magnetic_form_factor_view(
        m, "MagneticFormFactorCollection",
        "Live keyed collection of a structure's magnetic form factors (key: the type symbol).");
    nb::class_<MagneticFormFactorIter> magnetic_form_factor_iter(m, "_MagneticFormFactorIterator");
    def_keyed_collection<MagneticFormFactorView, MagneticFormFactorIter, edi::MagneticFormFactor>(
        magnetic_form_factor_view, magnetic_form_factor_iter);

    nb::class_<PrefOrientsView> pref_orients_view(
        m, "PrefOrients",
        "Live keyed collection of an experiment's preferred-orientation rows (key: structure_id).");
    nb::class_<PrefOrientsIter> pref_orients_iter(m, "_PrefOrientsIterator");
    def_keyed_collection<PrefOrientsView, PrefOrientsIter, edi::PrefOrient>(pref_orients_view,
                                                                          pref_orients_iter);
    pref_orients_view.def(
        "create",
        [](PrefOrientsView& self, const nb::kwargs& kwargs) {
            // Upstream CategoryCollection.create, as AtomSites.create above.
            auto built = std::make_shared<edi::PrefOrient>();
            nb::object obj = nb::cast(built);
            for (auto kv : kwargs) {
                nb::setattr(obj, kv.first, kv.second);
            }
            const std::string key = built->structure_id;
            self.set_item(key, std::move(built));
        },
        "Create a preferred-orientation row from keyword attributes and add it (upstream "
        "CategoryCollection.create).");

    // ADR-0129: each linked structure's size and strain row (key: structure_id), and its models' coefficients
    // (key: the row's ordinal id; a row is named by its structure and label).
    nb::class_<SampleBroadeningView> sample_broadening_view(
        m, "MicrostructureCollection",
        "Live keyed collection of an experiment's microstructure rows, one per structure (key: structure_id).");
    nb::class_<SampleBroadeningIter> sample_broadening_iter(m, "_MicrostructureIterator");
    def_keyed_collection<SampleBroadeningView, SampleBroadeningIter, edi::SampleBroadening>(sample_broadening_view,
                                                                                          sample_broadening_iter);
    sample_broadening_view.def(
        "create",
        [](SampleBroadeningView& self, const nb::kwargs& kwargs) {
            auto built = std::make_shared<edi::SampleBroadening>();
            nb::object obj = nb::cast(built);
            static const std::set<std::string> kShapeItems{"shape",   "shape_axis", "length_1", "length_2", "length_3",
                                                           "angle_1", "angle_2",    "angle_3",  "size_tau"};
            std::vector<std::pair<nb::handle, nb::handle>> later;  // the shape's items, set once its row exists
            for (auto kv : kwargs) {
                if (kShapeItems.contains(nb::cast<std::string>(kv.first))) {
                    later.emplace_back(kv.first, kv.second);
                } else {
                    nb::setattr(obj, kv.first, kv.second);
                }
            }
            const std::string key = built->structure_id;
            const bool shaped = built->size_model.value() == "shape";
            self.set_item(key, std::move(built));
            // A shape size model reads its crystallite from the structure's shape row, so one is added as the app adds
            // it; its lengths and angles are then set on that row, or through this one.
            if (shaped) {
                auto& shapes = self.owner->microstructure_shape;
                const bool held = std::any_of(shapes.begin(), shapes.end(),
                                              [&key](const auto& row) { return row->structure_id.value() == key; });
                if (!held) {
                    auto shape = std::make_shared<edi::MicrostructureShape>();
                    shape->structure_id = key;
                    shapes.push_back(std::move(shape));
                }
            }
            for (const auto& [name, value] : later) nb::setattr(obj, name, value);
        },
        "Create a structure's microstructure row from keyword attributes and add it.");
    nb::class_<MicrostructureShapeView> shape_view(
        m, "MicrostructureShapeCollection",
        "Live keyed collection of an experiment's crystallite shape rows, one per structure (key: structure_id).");
    nb::class_<MicrostructureShapeIter> shape_iter(m, "_MicrostructureShapeIterator");
    def_keyed_collection<MicrostructureShapeView, MicrostructureShapeIter, edi::MicrostructureShape>(shape_view,
                                                                                                    shape_iter);
    nb::class_<SizeCoefficientsView> size_coefficients_view(
        m, "SizeCoefficientCollection",
        "Live collection of an experiment's size-model coefficients, each named by its structure and label.");
    nb::class_<SizeCoefficientsIter> size_coefficients_iter(m, "_SizeCoefficientIterator");
    def_keyed_collection<SizeCoefficientsView, SizeCoefficientsIter, edi::SizeCoefficient>(size_coefficients_view,
                                                                                         size_coefficients_iter);
    nb::class_<StrainCoefficientsView> strain_coefficients_view(
        m, "StrainCoefficientCollection",
        "Live collection of an experiment's strain-model coefficients, each named by its structure and label.");
    nb::class_<StrainCoefficientsIter> strain_coefficients_iter(m, "_StrainCoefficientIterator");
    def_keyed_collection<StrainCoefficientsView, StrainCoefficientsIter, edi::StrainCoefficient>(
        strain_coefficients_view, strain_coefficients_iter);

    // diffraction-lib's analysis aliases and constraints (R15; key: the id). Their rows are text;
    // crysta resolves, parses, checks and applies them (edi ADR-0024).
    nb::class_<edi::ParameterAlias>(m, "Alias",
                                    "A name for one refinable parameter, used in constraints "
                                    "(diffraction-lib Alias).")
        .def_prop_rw(
            "id", [](const edi::ParameterAlias& self) { return self.id.value(); },
            [](edi::ParameterAlias& self, const std::string& id) {
                self.id = id;
                relations_changed(self.id);
            })
        .def_prop_ro("parameter_unique_name",
                     [](const edi::ParameterAlias& self) { return self.parameter_unique_name.value(); })
        // diffraction-lib Alias.parameters lists the descriptors the alias owns. Here `parameters` lists
        // refinable parameters, and an alias has none: its id and target name are text.
        .def_prop_ro(
            "parameters", [](const edi::ParameterAlias& /*self*/) { return std::vector<edi::Parameter*>{}; },
            "The alias's own refinable parameters: none (diffraction-lib Alias.parameters).")
        .def_prop_ro(
            "param",
            [](const edi::ParameterAlias& self) -> nb::object {
                edi::Project* project = host_of(self.id);
                if (project == nullptr) {
                    return nb::none();
                }
                for (const edi::NamedSlot& slot : edi::named_slots(*project)) {
                    if (slot.unique_name == self.parameter_unique_name.value()) {
                        // As an ordinary field getter returns it: attached to its row (X12), and
                        // keeping alive the object that owns its storage.
                        edi::detail::point_parameters(*project);
                        nb::object owner = owner_of(*project, slot.parameter);
                        if (owner.is_none()) {
                            return nb::none();
                        }
                        return nb::cast(slot.parameter, nb::rv_policy::reference_internal, owner);
                    }
                }
                return nb::none();
            },
            "The parameter this alias names, or None when it resolves to none.");
    nb::class_<AliasesView> aliases_view(m, "Aliases",
                                         "Live keyed collection of the project's aliases (R15; "
                                         "key: the id).");
    nb::class_<AliasesIter> aliases_iter(m, "_AliasesIterator");
    def_keyed_collection<AliasesView, AliasesIter, edi::ParameterAlias>(aliases_view, aliases_iter);
    aliases_view.def(
        "create",
        [](AliasesView& self, const std::string& id, const edi::Parameter& param) {
            if (self.find_first(id) >= 0) {
                throw nb::value_error(("an alias '" + id + "' already exists").c_str());
            }
            std::string name;
            for (const edi::NamedSlot& slot : edi::named_slots(*self.owner)) {
                if (slot.parameter == &param) {
                    name = slot.unique_name;
                    break;
                }
            }
            if (name.empty()) {
                throw nb::value_error(
                    ("alias '" + id + "': the parameter is not a refinable parameter of this project")
                        .c_str());
            }
            auto alias = std::make_shared<edi::ParameterAlias>();
            alias->id = id;
            alias->parameter_unique_name = name;
            const std::vector<std::string> before = edi::relation_problems(*self.owner);
            put_on_trial([&] { self.set_item(id, std::move(alias)); });
            try {
                check_added_relation(*self.owner, before);
            } catch (const edi::ValidationError&) {
                self.vec().erase_at(static_cast<std::size_t>(self.find_first(id)));
                relations_changed(*self.owner);
                throw;
            }
        },
        nb::kw_only(), "id"_a, "param"_a,
        "Create an alias naming one of this project's parameters (diffraction-lib Aliases.create). "
        "A taken id, a parameter of another project or a name crysta reserves is refused.");

    nb::class_<edi::ParameterConstraint>(m, "Constraint",
                                         "One declared relation, `<alias> = <expression>` "
                                         "(diffraction-lib Constraint).")
        .def_prop_rw(
            "id", [](const edi::ParameterConstraint& self) { return self.id.value(); },
            [](edi::ParameterConstraint& self, const std::string& id) { self.id = id; })
        .def_prop_rw(
            "expression", [](const edi::ParameterConstraint& self) { return self.expression.value(); },
            [](edi::ParameterConstraint& self, const std::string& expression) {
                self.expression = expression;
                relations_changed(self.id);
            })
        .def_prop_rw(
            "enabled", [](const edi::ParameterConstraint& self) { return self.enabled.get(); },
            [](edi::ParameterConstraint& self, bool enabled) {
                self.enabled = enabled;
                relations_changed(self.id);
            },
            "Whether the constraint applies; a disabled one stays declared (saved as "
            "`_constraint.enabled false`).")
        .def_prop_ro("lhs_alias",
                     [](const edi::ParameterConstraint& self) {
                         return split_constraint(self.expression.value()).first;
                     })
        .def_prop_ro("rhs_expr", [](const edi::ParameterConstraint& self) {
            return split_constraint(self.expression.value()).second;
        });
    nb::class_<ConstraintsView> constraints_view(m, "Constraints",
                                                 "Live keyed collection of the project's constraints "
                                                 "(R15; key: the id).");
    nb::class_<ConstraintsIter> constraints_iter(m, "_ConstraintsIterator");
    def_keyed_collection<ConstraintsView, ConstraintsIter, edi::ParameterConstraint>(constraints_view,
                                                                                     constraints_iter);
    constraints_view
        .def(
            "create",
            [](ConstraintsView& self, const std::string& expression, const std::optional<std::string>& id) {
                const std::string key = id.value_or(split_constraint(expression).first);
                if (key.empty()) {
                    throw nb::value_error(("constraint '" + expression +
                                           "' names no alias left of an '=', so it needs an id")
                                              .c_str());
                }
                if (self.find_first(key) >= 0) {
                    throw nb::value_error(("a constraint '" + key + "' already exists").c_str());
                }
                auto constraint = std::make_shared<edi::ParameterConstraint>();
                constraint->id = key;
                constraint->expression = expression;
                const std::vector<std::string> before = edi::relation_problems(*self.owner);
                put_on_trial([&] { self.set_item(key, std::move(constraint)); });
                try {
                    check_added_relation(*self.owner, before);
                } catch (const edi::ValidationError&) {
                    self.vec().erase_at(static_cast<std::size_t>(self.find_first(key)));
                    relations_changed(*self.owner);
                    throw;
                }
            },
            nb::kw_only(), "expression"_a, "id"_a = nb::none(),
            "Create a constraint from `<alias> = <expression>` (diffraction-lib "
            "Constraints.create); the id defaults to the left-hand alias. crysta checks it "
            "first: a refused constraint is not added.")
        .def_prop_ro(
            "enabled",
            [](const ConstraintsView& self) {
                return std::any_of(self.vec().begin(), self.vec().end(),
                                   [](const auto& constraint) { return constraint->enabled.get(); });
            },
            "Whether any constraint applies (diffraction-lib Constraints.enabled).")
        .def(
            "enable",
            [](ConstraintsView& self) {
                for (const auto& constraint : self.vec()) {
                    constraint->enabled = true;
                }
                relations_changed(*self.owner);
            },
            "Apply every constraint (diffraction-lib Constraints.enable).")
        .def(
            "disable",
            [](ConstraintsView& self) {
                for (const auto& constraint : self.vec()) {
                    constraint->enabled = false;
                }
                relations_changed(*self.owner);
            },
            "Keep every constraint declared but apply none (diffraction-lib Constraints.disable).")
        .def(
            "show",
            [](const ConstraintsView& self) {
                const nb::object print = nb::module_::import_("builtins").attr("print");
                if (self.vec().empty()) {
                    print("No constraints defined.");
                    return;
                }
                print("User defined constraints 🧷");
                for (const auto& constraint : self.vec()) {
                    print(constraint->id.value() + ": " + constraint->expression.value() +
                          (constraint->enabled.get() ? "" : "  (disabled)"));
                }
            },
            "Print the declared constraints (diffraction-lib Constraints.show).");

    nb::class_<BackgroundEstimateView>(
        m, "_BackgroundEstimate",
        "The experiment's automatic background estimate settings (`_background_estimate`): mode, method, width, "
        "smoothness, n_points, tolerance, in_peaks, use_model and max_terms; model_choice and model_reason say what an estimate "
        "does with the calculated peaks and why.")
        .def_prop_rw(
            "mode", [](const BackgroundEstimateView& self) { return edi::background_estimate_mode(*self.experiment); },
            [](const BackgroundEstimateView& self, const std::string& mode) {
                edi::set_background_estimate_mode(*self.experiment, mode);
            },
            "manual, or auto: every calculation and fit re-estimates the points when the measured data or these "
            "settings changed; while auto, editing a point or term is refused (set manual first); freeing or fixing "
            "one is allowed and reads as manual.")
        .def_prop_rw(
            "method",
            [](const BackgroundEstimateView& self) {
                return self.experiment->background_estimate_method.value_or("auto");
            },
            [](const BackgroundEstimateView& self, const std::string& method) {
                edi::set_background_estimate_method(*self.experiment, method);
            },
            "auto (arpls), snip, arpls or fabc.")
        .def_prop_rw(
            "width", [](const BackgroundEstimateView& self) { return self.experiment->background_estimate_width; },
            [](const BackgroundEstimateView& self, std::optional<double> width) {
                edi::set_background_estimate_width(*self.experiment, width);
            },
            nb::arg("width").none(), "Peak width in points; None derives it from the data.")
        .def_prop_rw(
            "smoothness",
            [](const BackgroundEstimateView& self) { return self.experiment->background_estimate_smoothness; },
            [](const BackgroundEstimateView& self, std::optional<double> smoothness) {
                edi::set_background_estimate_smoothness(*self.experiment, smoothness);
            },
            nb::arg("smoothness").none(), "The arpls/fabc smoothing penalty; None derives it from the data.")
        .def_prop_rw(
            "n_points",
            [](const BackgroundEstimateView& self) { return self.experiment->background_estimate_n_points; },
            [](const BackgroundEstimateView& self, const nb::object& n_points) {
                edi::set_background_estimate_n_points(*self.experiment, estimate_point_cap(n_points));
            },
            nb::arg("n_points").none(), "The number of points to place; None lets the tolerance decide.")
        .def_prop_rw(
            "tolerance", [](const BackgroundEstimateView& self) { return self.experiment->background_estimate_tolerance; },
            [](const BackgroundEstimateView& self, std::optional<double> tolerance) {
                edi::set_background_estimate_tolerance(*self.experiment, tolerance);
            },
            nb::arg("tolerance").none(),
            "How far, in units of the noise, the line between points may stray from the estimated curve; None is 2.")
        .def_prop_rw(
            "in_peaks",
            [](const BackgroundEstimateView& self) {
                return self.experiment->background_estimate_in_peaks.value_or("move");
            },
            [](const BackgroundEstimateView& self, const std::string& in_peaks) {
                edi::set_background_estimate_in_peaks(*self.experiment, in_peaks);
            },
            "move (a point on a peak moves to the nearest point off it) or drop (as diffraction-lib).")
        .def_prop_rw(
            "use_model",
            [](const BackgroundEstimateView& self) {
                return self.experiment->background_estimate_use_model.value_or("auto");
            },
            [](const BackgroundEstimateView& self, const nb::object& use_model) {
                edi::set_background_estimate_use_model(*self.experiment, estimate_model_choice(use_model));
            },
            "The calculated peaks: auto (subtracted when the calculated pattern matches the data), subtract or "
            "ignore. True and False read as subtract and ignore.")
        .def_prop_rw(
            "max_terms",
            [](const BackgroundEstimateView& self) { return self.experiment->background_estimate_max_terms; },
            [](const BackgroundEstimateView& self, std::optional<int> max_terms) {
                edi::set_background_estimate_max_terms(*self.experiment, max_terms);
            },
            nb::arg("max_terms").none(),
            "Polynomial and Chebyshev: the most terms an estimate uses, 1 to 30; None is 12.")
        .def_prop_ro(
            "model_choice",
            [](const BackgroundEstimateView& self) {
                return edi::background_estimate_defaults(*self.experiment,
                                                         edi::background_estimate_options(*self.experiment))
                    .model_choice;
            },
            "What an estimate now does with the calculated peaks: subtract or ignore.")
        .def_prop_ro(
            "model_reason",
            [](const BackgroundEstimateView& self) {
                return edi::background_estimate_defaults(*self.experiment,
                                                         edi::background_estimate_options(*self.experiment))
                    .model_reason;
            },
            "Why, in a sentence (for auto: the share of the points that fall below the noise once the calculated "
            "peaks are subtracted).");

    nb::class_<BackgroundView> background_view(
        m, "_BackgroundView",
        "Live positional view over an experiment's background points (internal; R12 adapts the "
        "upstream id to list position).");
    nb::class_<BackgroundIter> background_iter(m, "_BackgroundIterator");
    background_iter
        .def(
            "__iter__", [](BackgroundIter& self) -> BackgroundIter& { return self; },
            nb::rv_policy::none)
        .def("__next__", [](BackgroundIter& self) {
            const edi::ItemVec<edi::LineSegment>& items = self.experiment->background;
            if (self.index >= items.size()) {
                throw nb::stop_iteration();
            }
            return items[self.index++];
        });
    background_view
        .def(
            "create",
            [](BackgroundView& self, double position, double intensity, std::optional<std::string> id) {
                // A point added as a row of the app's background table (diffraction-lib Background.create).
                if (self.experiment->background_type != "line-segment") {
                    throw std::invalid_argument("a " + self.experiment->background_type +
                                                " background holds terms, not line-segment points; "
                                                "set background_type first");
                }
                edi::require_background_edit(*self.experiment);
                auto point = std::make_shared<edi::LineSegment>();
                point->position = position;
                point->intensity.value = intensity;
                if (id) {
                    point->id = *id;
                }
                self.vec().push_back(std::move(point));
            },
            nb::kw_only(), "position"_a, "intensity"_a, "id"_a = nb::none(),
            "Add a background point at `position` with `intensity` (diffraction-lib Background.create).")
        .def("__len__", [](const BackgroundView& self) { return self.vec().size(); })
        .def(
            "__iter__", [](const BackgroundView& self) { return BackgroundIter{self.experiment}; },
            nb::keep_alive<0, 1>())
        .def("__getitem__", [](const BackgroundView& self, std::ptrdiff_t i) {
            const std::ptrdiff_t n = static_cast<std::ptrdiff_t>(self.vec().size());
            if (i < 0) i += n;
            if (i < 0 || i >= n) {
                throw nb::index_error("background index out of range");
            }
            return self.vec()[static_cast<std::size_t>(i)];
        })
        .def_prop_rw(
            "type", [](const BackgroundView& self) { return self.experiment->background_type; },
            [](const BackgroundView& self, const std::string& token) { set_background_type(*self.experiment, token); },
            "The background type: line-segment, chebyshev or polynomial (the experiment's background_type). Another "
            "type removes the points or terms.")
        .def(
            "show_supported",
            [](const BackgroundView& self) {
                const nb::object print = nb::module_::import_("builtins").attr("print");
                print("Supported background types");
                for (const std::string& token : edi::supported_background_types()) {
                    print((token == self.experiment->background_type ? "* " : "  ") + token);
                }
            },
            "Print the background types edi computes, marking the active one (diffraction-lib "
            "SwitchableCategoryBase.show_supported).")
        .def(
            "auto_estimate",
            [](const BackgroundView& self, const std::string& method, std::optional<double> width,
               std::optional<double> smoothness, const nb::object& n_points, std::optional<double> tolerance,
               const std::string& in_peaks, const nb::object& use_model, std::optional<int> max_terms) {
                edi::BackgroundEstimateOptions options;
                options.method = method;
                options.width = width;
                options.smoothness = smoothness;
                options.n_points = estimate_point_cap(n_points);
                options.tolerance = tolerance;
                options.in_peaks = in_peaks;
                options.use_model = estimate_model_choice(use_model);
                options.max_terms = max_terms;
                edi::ExperimentBase& experiment = *self.experiment;
                const edi::BackgroundEstimate estimate = edi::estimate_background(experiment, options);
                for (const std::string& warning : estimate.warnings) {
                    warn_text(warning);
                }
                if (estimate.points.empty() && estimate.terms.empty()) {
                    return;  // nothing measured to estimate from: the background stays
                }
                const bool line_segment = experiment.background_type == "line-segment";
                const bool replacing = line_segment ? !experiment.background.empty() : !experiment.background_terms.empty();
                change_with_names(experiment.background.host(), [&] { edi::apply_background_estimate(experiment, estimate, options); });
                const nb::object log = nb::module_::import_("logging").attr("getLogger")("edi");
                if (replacing) {
                    log.attr("info")(line_segment ? "Replacing existing background points with a new estimate."
                                                  : "Replacing existing background terms with a new estimate.");
                }
                log.attr("info")(estimate.summary);
            },
            nb::kw_only(), nb::arg("method") = "auto", nb::arg("width").none() = nb::none(),
            nb::arg("smoothness").none() = nb::none(), nb::arg("n_points").none() = nb::none(),
            nb::arg("tolerance").none() = nb::none(), nb::arg("in_peaks") = "move", nb::arg("use_model") = nb::str("auto"),
            nb::arg("max_terms").none() = nb::none(),
            "Replace the points, or a polynomial's or Chebyshev's terms, with fixed ones estimated from the measured "
            "pattern (after diffraction-lib "
            "LineSegmentBackground.auto_estimate; ADR-0040). method: auto (arpls), snip, arpls or fabc; width: peak "
            "width in points; smoothness: the arpls/fabc penalty; n_points: the number of points to place; "
            "tolerance: how far, in units of the noise, the line may stray from the estimated curve (2 when None); "
            "in_peaks: move a point that falls on a peak to the nearest point off it, or drop it as diffraction-lib "
            "does (n_points is then a maximum); use_model: auto (subtract the calculated peaks when the calculated "
            "pattern matches the data), subtract or ignore, or True / False for subtract / ignore; max_terms: the most "
            "terms a polynomial or Chebyshev estimate uses (12 when None), adding terms until the series stays within "
            "the tolerance off the peaks. Each value left None is derived from the data. in_peaks='drop' with "
            "use_model='subtract' gives diffraction-lib's estimate.");
}

namespace {

// An uncertainty Python sets: a number or None. Only a fit makes one unknown, so nothing Python sets does.
crysta::Uncertainty given_uncertainty(const std::optional<double>& number) {
    if (!number) return crysta::Uncertainty::none();
    if (!std::isfinite(*number)) throw std::invalid_argument("an uncertainty is a finite number, or None for none");
    return crysta::Uncertainty::known(*number);
}

// An uncertainty whole, as Python reads it: ("known", s.u.), ("unknown", None) or ("none", None).
using NamedState = std::pair<std::string, std::optional<double>>;

NamedState named_state(const crysta::Uncertainty& state) {
    return {state.is_none() ? "none" : state.is_known() ? "known" : "unknown", state.number()};
}

crysta::Uncertainty from_named_state(const NamedState& named) {
    const auto& [name, number] = named;
    if (name == "known" && number && std::isfinite(*number)) return crysta::Uncertainty::known(*number);
    if (name == "none" && !number) return crysta::Uncertainty::none();
    if (name == "unknown") throw std::invalid_argument("only a fit makes an uncertainty unknown; set a number or none");
    throw std::invalid_argument("an uncertainty is set as (\"known\", number) or (\"none\", None)");
}

// A number as a file writes it: its shortest round-trip decimal.
std::string report_number_text(double value) {
    std::array<char, 64> buffer{};
    const auto result = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value);
    return {buffer.data(), result.ptr};
}

// The report shows the calculated pattern and reflections, as the app's project holds them; a calculation the core
// refuses leaves the report's pattern not current.
void calculate_for_report(edi::Project& project) {
    try {
        nb::gil_scoped_release nogil;
        project.calculate();
    } catch (const std::exception&) {  // NOLINT(bugprone-empty-catch) — the report then says the pattern is not current
    }
}

// ADR-0036 §7: one run's overrides of the report's settings, each checked by crysta's rules as a file states it.
// The colour scheme and the correlations' experiment are checked against the project when the options are made.
edi::ReportOverrides report_overrides(std::optional<bool> offline, std::optional<std::string> x_axis,
                                      std::optional<double> correlation_threshold,
                                      std::optional<std::vector<std::string>> excluded,
                                      std::optional<std::string> colour_scheme,
                                      std::optional<std::string> correlation_experiment) {
    edi::ReportOverrides overrides;
    overrides.colour_scheme = std::move(colour_scheme);
    overrides.correlation_experiment = std::move(correlation_experiment);
    overrides.html_offline = offline;
    if (x_axis) {
        edi::check_report_setting("_pattern_chart.x_axis", *x_axis);
    }
    overrides.x_axis = std::move(x_axis);
    if (correlation_threshold) {
        edi::check_report_setting("_correlation_chart.threshold", report_number_text(*correlation_threshold));
    }
    overrides.correlation_threshold = correlation_threshold;
    if (excluded) {
        std::string keys;
        for (const std::string& key : *excluded) {
            keys += (keys.empty() ? "" : " ") + key;
        }
        edi::check_report_setting("_report.excluded", keys);
    }
    overrides.excluded = std::move(excluded);
    return overrides;
}

// The vendored chart libraries under `data_dir`, read only when the report embeds them.
edi::ReportLibraries report_libraries(const edi::Project& project, const edi::ReportOverrides& overrides,
                                      const std::filesystem::path& data_dir) {
    return edi::effective_report_options(project, overrides).embed_libraries ? edi::read_report_libraries(data_dir)
                                                                             : edi::ReportLibraries{};
}

// One propagation vector, read through its structure so it follows every later write; a write
// replaces the whole set through the same check (ADR-0108 I16).
struct PropagationVectorRef {
    nb::object owner;  // the edi.Structure
    std::string id;

    [[nodiscard]] std::string kxkykz() const {
        for (const auto& kept : nb::cast<const edi::Structure&>(owner).magnetic->propagation_vectors) {
            if (kept.first == id) {
                return kept.second;
            }
        }
        throw nb::key_error(("propagation vector '" + id + "' is no longer in the structure").c_str());
    }
    void set(const std::string& value) const {
        auto& structure = nb::cast<edi::Structure&>(owner);
        std::vector<std::pair<std::string, std::string>> rows = structure.magnetic->propagation_vectors;
        bool found = false;
        for (auto& kept : rows) {
            if (kept.first == id) {
                kept.second = value;
                found = true;
            }
        }
        if (!found) {
            throw nb::key_error(("propagation vector '" + id + "' is no longer in the structure").c_str());
        }
        edi::set_propagation_vectors(structure, std::move(rows));
    }
};

// One extracted intensity as Python reads it (edi ADR-0114): a copy, never written back.
struct ExtractedIntensityRow {
    std::string structure_id;
    int index_h = 0;
    int index_k = 0;
    int index_l = 0;
    double f_squared = 0.0;
    std::optional<double> f_squared_su;
};

std::size_t magnetic_parent_index(const edi::Project& project, const std::string& name) {
    for (std::size_t i = 0; i < project.structures.size(); ++i) {
        if (project.structures[i]->name.value() == name) return i;
    }
    throw std::invalid_argument("the project has no structure '" + name + "'");
}

std::size_t magnetic_experiment_index(const edi::Project& project, const std::string& name, std::size_t parent) {
    for (std::size_t i = 0; i < project.experiments.size(); ++i) {
        const auto& experiment = *project.experiments[i];
        if (experiment.name != name) continue;
        if (experiment.experiment_type.effective_sample_form() != edi::SampleFormEnum::POWDER) {
            throw std::invalid_argument("finding k requires a powder experiment");
        }
        const auto& structure = *project.structures[parent];
        if (structure.atom_sites.empty() || !structure.magnetic->operations.empty()) {
            throw std::invalid_argument("finding k requires an atom-based crystal structure without a magnetic model");
        }
        for (const auto& link : experiment.linked_structures) {
            const auto& id = link->structure_id.value();
            if (link->enabled.get() && (id == structure.name.value() || (id.empty() && project.structures.size() == 1))) {
                return i;
            }
        }
        throw std::invalid_argument("experiment '" + name + "' does not enable structure '" + structure.name.value() + "'");
    }
    throw std::invalid_argument("the project has no experiment '" + name + "'");
}

nb::list magnetic_peak_rows(const std::vector<edi::MagneticPeak>& peaks) {
    nb::list rows;
    for (std::size_t i = 0; i < peaks.size(); ++i) {
        const auto& peak = peaks[i];
        nb::dict row;
        row["index"] = i;
        row["x"] = peak.x;
        row["d"] = peak.d;
        row["tolerance"] = peak.tolerance;
        row["half_width"] = peak.half_width;
        row["significance"] = peak.significance;
        row["on_allowed_reflection"] = peak.on_allowed_reflection;
        row["suggested"] = peak.suggested;
        row["observed"] = peak.observed;
        rows.append(row);
    }
    return rows;
}

nb::dict magnetic_node_row(const edi::MagneticCandidateNode& node) {
    nb::dict row;
    row["bns"] = node.bns;
    row["name"] = node.name;
    row["type"] = node.type;
    row["level"] = node.row;
    row["embedding"] = node.embedding;
    row["domains"] = node.domains;
    row["net_moment"] = node.net_moment;
    row["moment_allowed"] = node.moment_allowed;
    row["subgroups"] = node.subgroups;
    row["transform_to_bns"] = node.transform_to_bns;
    return row;
}

void def_magnetic_analysis(nb::module_& m) {
    nb::class_<edi::MagneticCandidateGraph>(m, "MagneticCandidateGraph")
        .def_ro("cell", &edi::MagneticCandidateGraph::cell)
        .def_ro("parent_cells", &edi::MagneticCandidateGraph::parent_cells)
        .def_ro("sites", &edi::MagneticCandidateGraph::sites)
        .def_prop_ro("parent", [](const edi::MagneticCandidateGraph& graph) { return magnetic_node_row(graph.parent); })
        .def_prop_ro("nodes", [](const edi::MagneticCandidateGraph& graph) {
            nb::list rows;
            for (const auto& node : graph.nodes) rows.append(magnetic_node_row(node));
            return rows;
        });
    // The rows of the Bond settings table, for `python -m edi bonds list`: (element_1, element_2, min, max, enabled,
    // declared).
    m.def(
        "_bond_pair_rows",
        [](const edi::Structure& structure) {
            nb::list rows;
            for (const edi::BondPairRow& row : edi::bond_pair_rows(structure)) {
                rows.append(nb::make_tuple(row.pair.first, row.pair.second, row.rule.min_distance,
                                           row.rule.max_distance, row.rule.enabled, row.overridden));
            }
            return rows;
        },
        "structure"_a);
    m.def(
        "_prepare_magnetic_bank",
        [](edi::Project& project, const std::string& experiment, const std::string& parent, bool require_residual) {
            const auto s = magnetic_parent_index(project, parent);
            const auto e = magnetic_experiment_index(project, experiment, s);
            edi::prepare_magnetic_bank(project, e, require_residual);
        },
        "project"_a, "experiment"_a, "parent"_a, "require_residual"_a);
    m.def(
        "magnetic_mark_candidates",
        [](const edi::Project& project, const std::string& experiment, const std::string& parent) {
            const auto s = magnetic_parent_index(project, parent);
            const auto e = magnetic_experiment_index(project, experiment, s);
            return magnetic_peak_rows(edi::magnetic_mark_candidates(project, e, s));
        },
        "project"_a, "experiment"_a, "parent"_a,
        "List measured peak candidates in pattern order. Suggested rows are the app's initial marks. "
        "The x and half_width values use the experiment's axis, and d and tolerance are in angstroms.");
    m.def(
        "magnetic_unexplained_peaks",
        [](const edi::Project& project, const std::string& experiment, const std::string& parent) {
            const auto s = magnetic_parent_index(project, parent);
            const auto e = magnetic_experiment_index(project, experiment, s);
            if (!project.experiments[e]->computed_current()) {
                throw std::invalid_argument("calculate the current pattern before finding unexplained peaks");
            }
            return magnetic_peak_rows(edi::magnetic_unexplained_peaks(project, e, s));
        },
        "project"_a, "experiment"_a, "parent"_a,
        "List peaks unexplained by the current calculated pattern, strongest first.");
    m.def(
        "magnetic_k_search",
        [](const edi::Project& project, const std::string& experiment, const std::string& parent,
           const std::optional<std::vector<std::size_t>>& indices) {
            const auto s = magnetic_parent_index(project, parent);
            const auto e = magnetic_experiment_index(project, experiment, s);
            auto peaks = edi::magnetic_mark_candidates(project, e, s);
            const auto selected = indices ? std::set<std::size_t>(indices->begin(), indices->end()) : std::set<std::size_t>{};
            if (indices && (selected.size() != indices->size() || (!selected.empty() && *selected.rbegin() >= peaks.size()))) {
                throw std::invalid_argument("peak indices must be distinct rows of the current peak list");
            }
            std::vector<edi::MagneticPeak> marks;
            for (std::size_t i = 0; i < peaks.size(); ++i) {
                if (indices ? selected.contains(i) : peaks[i].suggested) marks.push_back(peaks[i]);
            }
            if (marks.empty()) throw std::invalid_argument("mark at least one peak");
            nb::list rows;
            for (const auto& result : edi::magnetic_k_search(project, e, s, marks)) {
                nb::dict row;
                row["k"] = result.k;
                row["label"] = result.label;
                row["stage"] = result.stage;
                row["explained"] = result.explained;
                row["worst_misfit"] = result.worst_misfit;
                row["equally_good"] = result.equally_good;
                row["verdict"] = result.verdict;
                row["parent_cells"] = result.parent_cells;
                row["undetermined"] = result.undetermined;
                row["estimate"] = result.estimate;
                row["roles"] = result.roles;
                rows.append(row);
            }
            return rows;
        },
        "project"_a, "experiment"_a, "parent"_a, "indices"_a = nb::none(),
        "Rank propagation vectors for the suggested marks, or for zero-based indices from the current peak list. "
        "Each result's roles follow pattern order.");
    m.def(
        "magnetic_candidate_graph",
        [](const edi::Project& project, const std::string& parent,
           const std::variant<std::string, std::vector<std::string>>& k,
           const std::optional<std::vector<std::string>>& sites, bool with_zero_moment_groups) {
            const auto& structure = *project.structures[magnetic_parent_index(project, parent)];
            if (structure.atom_sites.empty() || !structure.magnetic->operations.empty()) {
                throw std::invalid_argument("magnetic symmetry analysis needs an atom-based crystal structure");
            }
            const auto selected = sites ? *sites : edi::magnetic_default_sites(structure);
            std::set<std::string> seen;
            for (const auto& id : selected) {
                if (!seen.insert(id).second) throw std::invalid_argument("repeated site '" + id + "'");
                if (std::none_of(structure.atom_sites.begin(), structure.atom_sites.end(),
                                 [&id](const auto& site) { return site->id.value() == id; })) {
                    throw std::invalid_argument("the parent structure has no site '" + id + "'");
                }
            }
            if (const auto* arms = std::get_if<std::vector<std::string>>(&k)) {
                if (arms->empty()) {
                    throw std::invalid_argument("give at least one propagation vector");
                }
                return edi::magnetic_candidate_graph(structure, *arms, selected, with_zero_moment_groups, false);
            }
            return edi::magnetic_candidate_graph(structure, std::vector<std::string>{std::get<std::string>(k)}, selected,
                                                 with_zero_moment_groups, false);
        },
        "project"_a, "parent"_a, "k"_a, "sites"_a = nb::none(), "with_zero_moment_groups"_a = false,
        "Find the magnetic subgroups for k and the selected sites. k is one propagation vector or a list of "
        "them, as the app's k rows take them. Omit sites to use the app's default sites. "
        "Nodes and their subgroup edges use zero-based indices. Level 1 contains the maximal candidates.");
    m.def("magnetic_candidate_moments", &edi::magnetic_candidate_moments, "graph"_a, "node"_a,
          "Read the moment components the graph node allows at each selected site.");
    m.def(
        "add_magnetic_candidates",
        [](edi::Project& project, const std::string& parent, const edi::MagneticCandidateGraph& graph,
           const std::vector<std::size_t>& nodes, bool start_moments, const std::string& parameters) {
            if (parameters != "moments" && parameters != "modes") {
                throw std::invalid_argument("parameters is 'moments' or 'modes', not '" + parameters + "'");
            }
            if (std::set<std::size_t>(nodes.begin(), nodes.end()).size() != nodes.size()) {
                throw std::invalid_argument("select each magnetic candidate only once");
            }
            for (const auto node : nodes) {
                if (node >= graph.nodes.size()) throw std::invalid_argument("no such magnetic group");
                if (!graph.nodes[node].moment_allowed || graph.nodes[node].bns.empty()) {
                    throw std::invalid_argument("the selected group cannot be added as a magnetic candidate");
                }
            }
            const auto index = magnetic_parent_index(project, parent);
            auto prepared = edi::prepare_magnetic_candidates(
                project, index, graph, nodes, start_moments, false, {}, {}, {},
                parameters == "modes" ? edi::MagneticParameters::SymmetryModes : edi::MagneticParameters::Moments);
            std::vector<std::string> names;
            names.reserve(prepared->size());
            for (std::size_t i = 0; i < prepared->size(); ++i) names.push_back(prepared->name(i));
            auto quiet = start_moments ? edi::magnetic_candidates_without_intensity(project, *prepared)
                                       : std::vector<std::string>{};
            nb::dict result;
            result["added"] = names;
            result["without_intensity"] = quiet;
            const edi::Edit add = edi::Edit::add_magnetic_candidates(project, std::move(prepared));
            change_with_names(&project, [&add] { add(); });
            return result;
        },
        "project"_a, "parent"_a, "graph"_a, "nodes"_a, "start_moments"_a = true,
        "parameters"_a = "moments",
        "Add the selected graph nodes as magnetic structures in one edit. Each is described by its sites' moments, or "
        "by symmetry modes with parameters='modes', which needs the irreps of k. The first is enabled in the parent "
        "structure's powder experiments. Raises ValueError if the parent changed since the graph was built.");
}

}  // namespace

NB_MODULE(_edi, m) {
    // The engine's threading policy (crysta — passive wait + max(1, cores-2) team, any present
    // caller wait variable standing the whole policy down, a caller OMP_NUM_THREADS winning
    // the team) is planted as ENVIRONMENT by edi's package preamble (lib/edi/__init__.py)
    // before this extension loads — that is the seam. This call is a defensive no-op once the
    // preamble has planted the environment.
    edi::apply_engine_thread_defaults();
    // The module binds itself to the source it was built from — the same contract as crysta's
    // `__build_commit__`.
    m.attr("__build_commit__") = edi::build_commit();
    // The from_cif_str core entries — private: the python factories wrap them. The one name -> path
    // decision (crysta's), for the Python CLI's calc writer — private, so edi keeps no naming policy
    // of its own and no public name.
    m.def("_entity_path", &edi::entity_path, "directory"_a, "kind"_a, "name"_a);
    m.def("_experiment_file", &edi::experiment_file, "project"_a, "block"_a);
    m.def(
        "_stopped_save_beside",
        [](const std::filesystem::path& path) { return edi::stopped_save_beside(path.string()); }, "path"_a);
    m.def(
        "_recover_project_writes",
        [](const std::filesystem::path& root) {
            const nb::gil_scoped_release unlocked;  // no callback: the lock wait holds no other thread
            edi::recover_project_writes(root.string());
        },
        "root"_a);
    // A project's lock held by Python across several reads (ADR-0137), after any write or publication a stopped writer
    // left part way is settled. The thread holding it may take it again, as the loader and the writers do inside.
    struct HeldProjectLock {
        std::shared_ptr<void> held;
    };
    m.def(
        "_set_new_folder_access",
        [](const std::filesystem::path& made, const std::filesystem::path& source) {
            edi::detail::set_new_folder_access(core_path(made), core_path(source));
        },
        "made"_a, "source"_a,
        "Internal: give the new project folder `made` the permissions of the project folder `source` (ADR-0137); the "
        "usual ones when `source` is an archive.");
    nb::class_<HeldProjectLock>(m, "_ProjectLock")
        .def(
            "__init__",
            [](HeldProjectLock* self, const std::filesystem::path& root, bool settle) {
                std::shared_ptr<void> held;
                {
                    const nb::gil_scoped_release unlocked;  // the lock may wait for another writer
                    held = edi::lock_project(core_path(root));
                    // A new name is only held: a stopped save beside it stays for its own project's next open.
                    if (settle) edi::settle_project(core_path(root));
                }
                new (self) HeldProjectLock{std::move(held)};
            },
            "root"_a, "settle"_a = true)
        .def("__enter__", [](HeldProjectLock& self) -> HeldProjectLock& { return self; }, nb::rv_policy::reference)
        .def("__exit__", [](HeldProjectLock& self, const nb::args&) { self.held.reset(); });
    m.def(
        "_settle_project",
        [](const std::filesystem::path& root) {
            const nb::gil_scoped_release unlocked;  // no callback: the lock wait holds no other thread
            edi::settle_project(root.string());
        },
        "root"_a);
    m.def(
        "_replace_project_files",
        [](const std::filesystem::path& root, const std::vector<std::pair<std::filesystem::path, std::string>>& files,
           const std::vector<std::string>& based_on, nb::object rebase, nb::object check) {
            std::vector<std::pair<std::string, std::string>> named;
            named.reserve(files.size());
            for (const auto& [path, text] : files) named.emplace_back(core_path(path), text);
            std::function<std::string(std::size_t, const std::string&)> again;
            if (!rebase.is_none()) {
                again = [&rebase](std::size_t index, const std::string& current) {
                    const nb::gil_scoped_acquire locked;
                    return nb::cast<std::string>(rebase(index, nb::str(current.data(), current.size())));
                };
            }
            std::function<void()> checked;
            if (!check.is_none()) {
                checked = [&check] {
                    const nb::gil_scoped_acquire locked;
                    check();
                };
            }
            const nb::gil_scoped_release unlocked;  // the write lock may wait for another writer
            edi::replace_project_files(core_path(root), named, based_on, again, checked);
        },
        "root"_a, "files"_a, "based_on"_a = std::vector<std::string>{}, "rebase"_a = nb::none(),
        "check"_a = nb::none(),
        "Internal: replace every (path, text) inside the project folder `root`, or none of them (edi ADR-0137).");
    // The private hooks of the crysta-vs-edi parity checks, named as crysta's own are.
    m.def("_model_dump", &edi::engine_model_dump, "project"_a);
    // A dict-built experiment's TCH X and Y become its phase's Isotropic Lorentzian terms, as a loaded file's do.
    // The experiment's project, through its linked structures' collection, lists a free moved term as one group.
    m.def(
        "_move_tch_lorentz",
        [](edi::ExperimentBase& experiment) {
            const auto& links = static_cast<const edi::detail::KeyedBase&>(experiment.linked_structures);
            edi::move_tch_lorentz(experiment, links.host(), [](const std::string& message) { warn_text(message); });
        },
        "experiment"_a);
    m.def("_folds_reflections", &edi::engine_folds_reflections, "project"_a);
    m.def("_structure_factor_evaluations", &edi::engine_structure_factor_evaluations);
    // `where` names the text in a refusal (the path, for a file); crysta's reports on a CIF are
    // Python warnings.
    m.def(
        "_structure_from_edi_text",
        [](const std::string& text, const std::string& where) {
            return edi::structure_from_edi_text(text, where, warn_python);
        },
        "text"_a, "where"_a = "<from_cif_str>");
    m.def(
        "_experiment_from_edi_text",
        [](const std::string& text, const std::string& where) {
            return edi::experiment_from_edi_text(text, where, warn_python);
        },
        "text"_a, "where"_a = "<from_cif_str>");
    // A single crystal for ExperimentFactory: diffraction-lib's defaults (wavelength 1.5406 at
    // constant wavelength, no extinction, as the loader
    // gives a block that declares none), and its reflections read from a FullProf .int or a plain
    // h k l F2 su [wavelength] file by crysta's reader, whose refusal names the line.
    m.def(
        "_single_crystal_from_scratch",
        [](const std::string& name, const std::string& beam_mode) {
            const bool tof = beam_mode == "time-of-flight";
            std::string text = "data_" + (name.empty() ? std::string("experiment") : name) +
                               "\n\n_edi.schema_version 6\n\n";
            text += "_experiment_type.sample_form \"single crystal\"\n";
            text += std::string("_experiment_type.beam_mode \"") +
                    (tof ? "time-of-flight" : "constant wavelength") + "\"\n";
            text += "_experiment_type.radiation_probe \"neutron\"\n_experiment_type.scattering_type \"bragg\"\n";
            if (!tof) {
                text += "\n_instrument.setup_wavelength 1.5406\n";
            }
            return edi::experiment_from_edi_text(text);
        },
        "name"_a, "beam_mode"_a);
    // An experiment with the data a file holds, read by the reader its kind takes (reflections, a plain pattern, or a
    // NeXus or GSAS pattern with the instrument values it gives).
    m.def(
        "_experiment_with_data_file",
        [](const edi::BraggPdExperiment& experiment, const std::string& path) {
            edi::PlainDataLoad load = load_made_for_file(experiment, path);
            if (!load.more.empty())
                throw edi::IoError(path + " holds " + std::to_string(load.more.size() + 1) +
                                   (experiment.effective_beam_mode() == edi::BeamModeEnum::TIME_OF_FLIGHT ? " TOF" : "") +
                                   " banks: read them with ExperimentFactory.banks_from_data_path");
#if defined(_WIN32)
            load.experiment.data_file = utf8_text(path_from_utf8(path).filename());
#endif
            return edi::BraggPdExperiment(load.experiment);
        },
        "experiment"_a, "path"_a);
    m.def("_is_gsas_data_file", [](const std::string& path) { return edi::is_gsas_data_file(core_path_text(path)); }, "path"_a);
    m.def("_is_bruker_data_file", [](const std::string& path) { return edi::is_bruker_data_file(core_path_text(path)); }, "path"_a);
    m.def(
        "_instrument_data_maker",
        [](const std::string& path) {
            return edi::maker_name(edi::instrument_data_maker(core_path_text(path)));
        },
        "path"_a);
    // Every pattern of a NeXus or GSAS file, one experiment per bank (`<name>_bank<k>`), or the one pattern it holds.
    m.def(
        "_experiments_with_data_file",
        [](const edi::BraggPdExperiment& experiment, const std::string& path) {
            edi::PlainDataLoad load = load_made_for_file(experiment, path);
            std::vector<const edi::BraggPdExperiment*> banks{&load.experiment};
            for (const edi::BraggPdExperiment& more : load.more) banks.push_back(&more);
            std::vector<edi::BraggPdExperiment> all;
            for (const std::size_t at :
                 edi::loaded_bank_order(banks, std::vector<std::string>(banks.size())))
                all.push_back(*banks[at]);
#if defined(_WIN32)
            for (edi::BraggPdExperiment& each : all) each.data_file = utf8_text(path_from_utf8(path).filename());
#endif
            return all;
        },
        "experiment"_a, "path"_a);
    m.def(
        "_single_crystal_with_reflections",
        [](const edi::BraggPdExperiment& experiment, const std::string& path) {
            const std::string file = core_path_text(path);
            edi::PlainDataLoad load = edi::experiment_with_plain_data(experiment, file, false);
            warn_uncertainties(file, load.uncertainties);
            warn_skipped_lines(file, load.skipped_lines);
#if defined(_WIN32)
            // The name the project records is UTF-8, as every name in its files, not the code-page text core read.
            load.experiment.data_file = utf8_text(path_from_utf8(path).filename());
#endif
            return edi::BraggPdExperiment(load.experiment);
        },
        "experiment"_a, "path"_a);
    // The one plain-data reader (crysta's), for ExperimentFactory.from_data_path: the rows and
    // what it dropped.
    m.def(
        "_read_plain_data",
        [](const std::string& path) {
            const std::string file = core_path_text(path);
            edi::PlainDataRows read = edi::read_plain_data(file);
            warn_uncertainties(file, read.uncertainties);
            nb::dict rows;
            rows["x"] = read.x;
            rows["y"] = read.y;
            rows["sigma"] = read.sigma;
            rows["skipped"] = read.skipped;
            rows["nonpositive"] = read.nonpositive;
            rows["duplicates"] = read.duplicates;
            rows["reordered"] = read.reordered;
            rows["derived"] = read.derived;
            return rows;
        },
        "path"_a);
    // The descent registry resolved from the LINKED crysta engine at call time, never a
    // transcribed copy.
    // `python -m edi` renders its `--descent` choices and help default from these, so every edi
    // advertisement of the set has crysta's registry as its single source.
    m.def("_collection_entries", [](const std::string& text) {
        nb::list out;
        for (const edi::online::Entry& e : edi::online::parse_index(text).entries) out.append(collection_entry(e));
        return out;
    }, "text"_a);
    m.def("_collection_search", [](const std::string& text, const std::string& kind, const std::map<std::string, std::string>& fields) {
        const edi::online::Index index = edi::online::parse_index(text);
        nb::list out;
        for (const edi::online::Entry* e : edi::online::search(index, kind, collection_query(fields))) out.append(collection_entry(*e));
        return out;
    }, "text"_a, "kind"_a, "fields"_a);
    m.def("_collection_find", [](const std::string& text, const std::string& id) -> nb::object {
        const edi::online::Index index = edi::online::parse_index(text);
        const edi::online::Entry* e = edi::online::find(index, id);
        return e == nullptr ? nb::none() : nb::object(collection_entry(*e));
    }, "text"_a, "id"_a);
    // Downloads from a collection (ADR-0075): the core resolves, falls back, checks and places; Python supplies only
    // `transport(url, limit) -> (bytes | None, message, outage)`, never more than `limit` bytes.
    m.def("_collection_listing", [](const std::string& text, const std::string& kind) {
        const edi::online::Index index = edi::online::parse_index(text);
        nb::list out;
        for (const edi::online::Entry* e : edi::online::listing(index, kind)) out.append(collection_entry(*e));
        return out;
    }, "text"_a, "kind"_a = "");
    m.def("_collection_resolve", [](const std::string& text, const std::string& name, const std::string& kind) {
        const edi::online::Index index = edi::online::parse_index(text);
        return collection_entry(edi::online::resolve(index, name, kind));
    }, "text"_a, "name"_a, "kind"_a = "");
    // The blocking download flow lives in the core (ADR-0075); Python supplies only the transport.
    const auto python_transport = [](const nb::callable& transport) {
        return edi::online::Transport([transport](const std::string& url, std::uint64_t limit) {
            const nb::gil_scoped_acquire gil;
            const nb::tuple answer = nb::cast<nb::tuple>(transport(url, limit));
            edi::online::Reply reply;
            if (answer[0].is_none()) {
                reply.error = nb::cast<std::string>(answer[1]);
                reply.outage = nb::cast<bool>(answer[2]);
            } else {
                const nb::bytes bytes = nb::cast<nb::bytes>(answer[0]);  // MSVC finds the direct constructor ambiguous
                if (bytes.size() > limit) {
                    reply.error = url + " is longer than the " + std::to_string(limit) + " bytes expected";
                    return reply;
                }
                reply.ok = true;
                reply.bytes.assign(bytes.c_str(), bytes.size());
            }
            return reply;
        });
    };
    // The one message level (owner record 2026-11-09); the package sets "warning" when imported.
    m.def("set_log_level", [](const std::string& level) { edi::set_log_level(level); }, nb::arg("level"),
          "Show messages at this level and above: 'error', 'warning' (the default), 'info' or 'debug'. "
          "Errors always show.");
    m.def("log_level", [] { return edi::log_level(); }, "The current message level.");
    m.def("_set_engine_threads", &edi::set_engine_threads, "count"_a);
    m.def("_set_scan_workers", &edi::set_scan_workers, "count"_a);
    m.def("_set_cores_for_fitting", &edi::set_cores_for_fitting, "count"_a);
    m.def("_apply_cores_for_mode", &edi::apply_cores_for_mode, "mode"_a);
    // One fit's cores, held for the fit (`with _cores_for_fit(mode):`), so another thread's fit does not change them.
    struct CoresForFit {
        explicit CoresForFit(const std::string& mode) : budget(edi::cores_budget_for_mode(mode)) {}
        edi::CoresBudget budget;
        std::optional<edi::ScopedCores> held;
    };
    // Holds the writing of a fit's results files until the command has saved the project (`with _HeldFitRecord()`).
    struct HeldFitRecord {
        std::optional<edi::detail::FitRecordLater> later;
    };
    nb::class_<HeldFitRecord>(m, "_HeldFitRecord")
        .def(nb::init<>())
        .def("__enter__",
             [](HeldFitRecord& self) -> HeldFitRecord& {
                 self.later.emplace();
                 return self;
             },
             nb::rv_policy::reference)
        .def("__exit__", [](HeldFitRecord& self, const nb::args&) { self.later.reset(); })
        .def("write",
             [](HeldFitRecord& self, edi::FitResultBase& outcome, const edi::Project* saved) {
                 if (!self.later) return;
                 if (const auto write = self.later->take()) {
                     const nb::gil_scoped_release unlocked;
                     outcome.results_problem = write(outcome, saved);
                 }
             },
             "outcome"_a, "saved"_a.none() = nb::none(),
             "Internal: write the results files of the last fit, once its project is saved, with the outcome the save "
             "left and from the values of `saved`, the project it saved.");

    nb::class_<CoresForFit>(m, "_cores_for_fit")
        .def(nb::init<const std::string&>(), "mode"_a)
        .def("__enter__",
             [](CoresForFit& self) { self.held.emplace(self.budget); })
        .def("__exit__", [](CoresForFit& self, const nb::args&) { self.held.reset(); });
    m.def("_collection_defaults", [] {
        return nb::make_tuple(edi::online::default_collection_sources(), edi::online::default_tutorials_source());
    });
    m.def("_collection_read_index", [python_transport](std::vector<std::string> sources, const nb::callable& transport) {
        std::string text = edi::online::read_index(sources, python_transport(transport));
        return nb::make_tuple(nb::str(text.c_str(), text.size()), sources);
    }, "sources"_a, "transport"_a);
    m.def("_collection_fetch", [python_transport](const std::vector<std::string>& sources, const std::string& text,
                                                  const std::string& id, const std::string& into,
                                                  const nb::callable& transport) {
        return python_path_text(
            edi::online::fetch(sources, text, id, core_path_text(into), python_transport(transport)));
    }, "sources"_a, "text"_a, "id"_a, "into"_a, "transport"_a);
    m.def("_collection_download", [python_transport](const std::vector<std::string>& sources, const std::string& text,
                                                     const std::string& name, const std::string& kind,
                                                     const std::string& format, const std::string& destination,
                                                     bool overwrite, const nb::callable& transport) {
        const edi::online::Transport read = python_transport(transport);
        std::string stored;
        {
            // It waits for the folder's lock: another Python thread may hold it while it needs the interpreter.
            const nb::gil_scoped_release unlocked;
            stored = edi::online::download(sources, text, name, kind, format, core_path_text(destination), overwrite, read);
        }
        return python_path_text(stored);
    }, "sources"_a, "text"_a, "name"_a, "kind"_a, "format"_a, "destination"_a, "overwrite"_a, "transport"_a);
    m.def("_fill_linked_data", [python_transport](edi::Project& project, const std::vector<std::string>& sources,
                                                  const nb::callable& transport, const nb::object& ranges,
                                                  const nb::object& to_file) {
        // A callable the core keeps after the call returns and calls from the fit, which runs with the GIL released:
        // it is let go under the GIL too, or left alone once Python has shut down (the reader's registry outlives the
        // interpreter).
        const auto keep = [](const nb::object& callable) {
            return std::shared_ptr<nb::object>(new nb::object(callable), [](nb::object* object) {
                if (Py_IsInitialized() == 0) {
                    object->release();
                } else {
                    const nb::gil_scoped_acquire gil;
                    object->reset();
                }
                delete object;
            });
        };
        edi::online::FileTransport file_transport;
        if (!to_file.is_none()) {
            file_transport = [held = keep(to_file)](const std::string& url, const std::string& path, std::uint64_t limit) {
                const nb::gil_scoped_acquire gil;
                edi::online::FileReply reply;
                try {
                    const nb::tuple answer = nb::cast<nb::tuple>((*held)(url, path, limit));
                    if (answer[0].is_none()) {
                        reply.error = nb::cast<std::string>(answer[1]);
                        reply.outage = nb::cast<bool>(answer[2]);
                    } else {
                        reply.ok = true;
                        reply.bytes = nb::cast<std::uint64_t>(answer[0]);
                    }
                } catch (const std::exception& error) {  // a Python error stays on this side of the GIL
                    reply = {};
                    reply.error = error.what();
                }
                return reply;
            };
        }
        edi::online::RangeTransport range_transport;
        if (!ranges.is_none()) {
            // Kept by the block reader, so it takes the GIL itself.
            const std::shared_ptr<nb::object> held = keep(ranges);
            range_transport = [held](const std::string& url, std::uint64_t first, std::uint64_t last) {
                const nb::gil_scoped_acquire gil;
                edi::online::RangeReply reply;
                try {
                    const nb::tuple answer = nb::cast<nb::tuple>((*held)(url, first, last));
                    reply.status = nb::cast<int>(answer[1]);
                    reply.content_range = nb::cast<std::string>(answer[2]);
                    if (answer[0].is_none()) {
                        reply.reply.error = nb::cast<std::string>(answer[3]);
                        reply.reply.outage = nb::cast<bool>(answer[4]);
                    } else {
                        const nb::bytes bytes = nb::cast<nb::bytes>(answer[0]);
                        reply.reply.ok = true;
                        reply.reply.bytes.assign(bytes.c_str(), bytes.size());
                    }
                } catch (const std::exception& error) {  // a Python error stays on this side of the GIL
                    reply = {};
                    reply.reply.error = error.what();
                }
                return reply;
            };
        }
        // A series read in blocks stays served for this project until its next fill or until the project goes (the
        // project holds the serving), so the fit that follows reads its points and a closed project serves nothing.
        edi::online::PreparedData prepared =
            edi::online::fill_linked_data(project, sources, python_transport(transport), range_transport, file_transport);
        project.linked_series_hold = std::move(prepared.serving);
        for (const std::string& warning : prepared.warnings)
            nb::module_::import_("warnings").attr("warn")(warning, nb::module_::import_("builtins").attr("UserWarning"));
    }, "project"_a, "sources"_a, "transport"_a, "ranges"_a = nb::none(), "to_file"_a = nb::none());
    m.def("_sha256_hex", [](const nb::bytes& bytes) { return edi::online::sha256_hex(std::string_view(bytes.c_str(), bytes.size())); },
          "bytes"_a);
    m.def("_descent_ids", [] { return edi::descent_ids(); },
          "The registered descent ids, in crysta's `--list-descents` order.");
    m.def("_default_descent", [] { return edi::default_descent(); },
          "The registry id an omitted descent selection runs.");

    m.doc() = "edi core bindings (thin nanobind over the C++ product core; ADR-0009)";

    // Fail-closed I/O errors surface as edi.IoError, a subclass of ValueError carrying a non-empty
    // `.diagnostics` mapping (category + message) so a rejection is structured, not opaque.
    nb::object io_error_type =
        nb::steal(PyErr_NewException("edi._edi.IoError", PyExc_ValueError, nullptr));
    m.attr("IoError") = io_error_type;
    g_io_error_type = new nb::object(io_error_type);
    nb::register_exception_translator(
        [](const std::exception_ptr& pointer, void* /*payload*/) {
            try {
                std::rethrow_exception(pointer);
            } catch (const edi::IoError& error) {
                nb::object exception = (*g_io_error_type)(python_text(error.what()));
                nb::dict entry;
                entry["code"] = "io-error";
                entry["message"] = python_text(error.what());
                nb::list diagnostics;
                diagnostics.append(entry);
                exception.attr("diagnostics") = diagnostics;
                PyErr_SetObject(g_io_error_type->ptr(), exception.ptr());
            }
        },
        nullptr);

    // Severity, Diagnostic and the ValidationError hierarchy.
    nb::enum_<edi::Severity>(m, "Severity")
        .value("Error", edi::Severity::Error)
        .value("Warning", edi::Severity::Warning)
        .value("Info", edi::Severity::Info);
    nb::class_<edi::Diagnostic>(m, "Diagnostic")
        .def_ro("code", &edi::Diagnostic::code)
        .def_ro("severity", &edi::Diagnostic::severity)
        .def_prop_ro("path", [](const edi::Diagnostic& diagnostic) { return python_text(diagnostic.path); })
        .def_prop_ro("message", [](const edi::Diagnostic& diagnostic) { return python_text(diagnostic.message); })
        .def_prop_ro("params",
                     [](const edi::Diagnostic& diagnostic) {
                         nb::dict params;
                         for (const auto& [key, value] : diagnostic.params) {
                             params[python_text(key)] = python_text(value);
                         }
                         return params;
                     })
        .def_ro("source", &edi::Diagnostic::source)
        .def("__repr__", [](const edi::Diagnostic& diagnostic) {
            std::string repr = "<Diagnostic " + diagnostic.code + " " +
                               std::string(edi::severity_name(diagnostic.severity));
            if (!diagnostic.path.empty()) {
                repr += " @" + diagnostic.path;
            }
            return python_text(repr + ": " + diagnostic.message + ">");
        });
    auto make_error_type = [&m](const char* name, const nb::object& base) {
        const std::string qualified = "edi._edi." + std::string(name);
        nb::object type = nb::steal(PyErr_NewException(qualified.c_str(), base.ptr(), nullptr));
        m.attr(name) = type;
        return type;
    };
    g_validation_types = new ValidationErrorTypes{};
    g_validation_types->base = make_error_type("ValidationError", io_error_type);
    g_validation_types->syntax = make_error_type("SyntaxValidationError", g_validation_types->base);
    g_validation_types->schema = make_error_type("SchemaValidationError", g_validation_types->base);
    g_validation_types->domain = make_error_type("DomainValidationError", g_validation_types->base);
    nb::register_exception_translator(
        [](const std::exception_ptr& pointer, void* /*payload*/) {
            try {
                std::rethrow_exception(pointer);
            } catch (const edi::ValidationError& error) {
                const ValidationErrorTypes& types = *g_validation_types;
                const nb::object& type = error.tier() == 1   ? types.syntax
                                         : error.tier() == 2 ? types.schema
                                         : error.tier() == 3 ? types.domain
                                                             : types.base;
                nb::object exception = type(python_text(error.what()));
                exception.attr("diagnostics") = nb::cast(error.diagnostics());
                PyErr_SetObject(type.ptr(), exception.ptr());
            }
        },
        nullptr);

    // A data or reflection object's computed columns are a value read. They are its experiment's
    // current ones, calculated first when they are not; a failed calculation raises and never
    // returns earlier numbers.
    const auto live_data = [](const edi::PdDataBase& p) -> const edi::PdDataBase& {
        return p.computed_for_read();
    };
    const auto live_refln = [](const edi::PowderReflnDataBase& r) -> const edi::PowderReflnDataBase& {
        return r.computed_for_read();
    };

    nb::class_<edi::Parameter>(m, "Parameter")
        .def("__setattr__",
             renewing_setattr<edi::Parameter>({"uncertainty", "uncertainty_state", "start_value", "start_uncertainty", "start_uncertainty_state", "free"}, renew_epoch), nb::arg("name"), nb::arg("value").none())
        // `uncertainty` is a number, 0.0 included, or None; `uncertainty_state` beside it tells the two kinds of None
        // apart: "unknown" (a fit could not give one) and "none" (no fit gave one).
        .def("__init__", [](edi::Parameter* self, double value, std::optional<double> uncertainty, bool free) {
                 new (self) edi::Parameter(value, given_uncertainty(uncertainty), free);
                 if (!uncertainty) self->given = edi::shortest_text(value);  // somebody gave it: a save keeps every digit
             }, "value"_a, "uncertainty"_a = nb::none(), "free"_a = false)
        .def_prop_rw(
            "value", [](const edi::Parameter& p) { return p.value.get(); },
            [](edi::Parameter& p, double value) {
                refuse_detached(p);
                refuse_estimated(p.category.get());
                check_range(p.spec, value, p.spec ? p.spec->name : "value");
                if (write_spherical_moment_parameter(p, value)) return;
                // The calibration items' one check (edi ADR-0126), for this parameter and every member of its shared
                // group that the value is forwarded to, before anything is written; outside a project, against the
                // experiment the handle came from.
                edi::Project* owner = project_of(p);
                edi::ValueWrites writes;
                if (owner != nullptr) {
                    for (const edi::Parameter* member : edi::shared_group(*owner, p)) writes.emplace_back(member, value);
                } else {
                    writes.emplace_back(&p, value);
                }
                if (const std::string refusal = edi::value_write_refusal(owner, writes); !refusal.empty())
                    throw std::invalid_argument(refusal);
                const double before = p.value.get();
                const crysta::Uncertainty before_uncertainty = p.uncertainty.get();
                const std::string before_text = p.given;
                edi::put_value(p, value);
                p.placeholder = false;
                try {
                    check_cell_metric_of(p);
                } catch (...) {
                    p.value = before;
                    p.uncertainty = before_uncertainty;
                    p.given = before_text;
                    throw;
                }
                complete_tensors_of(p.category.get());
                follow_amplitude_of(p, before);
                // ADR-0116: a shared group has one value.
                if (owner != nullptr) {
                    for (edi::Parameter* member : edi::shared_group(*owner, p)) {
                        if (member == &p) continue;
                        edi::put_value(*member, value);
                        member->placeholder = false;  // supplied, as the addressed one
                    }
                    if ((!before_uncertainty.is_none() && p.uncertainty.get().is_none()) ||
                        (before != value && edi::counts_by_fit_list(*owner, p)))
                        static_cast<void>(edi::apply_relations(*owner));  // what follows from it has none now either
                }
            })
        .def_prop_rw(
            "uncertainty", [](const edi::Parameter& p) { return p.uncertainty.get().number(); },
            [](edi::Parameter& p, std::optional<double> uncertainty) {
                refuse_detached(p);
                refuse_estimated(p.category.get());
                p.uncertainty = given_uncertainty(uncertainty);
            },
            "The standard uncertainty: a number, or None when there is none or it is unknown. After you change the "
            "uncertainty of a parameter that a constraint uses, set the constrained parameter's to None, so that a save "
            "works it out again; until then it can keep its earlier number.")
        .def_prop_rw(
            "uncertainty_state", [](const edi::Parameter& p) { return named_state(p.uncertainty.get()); },
            [](edi::Parameter& p, const NamedState& state) {
                refuse_detached(p);
                refuse_estimated(p.category.get());
                p.uncertainty = from_named_state(state);
            },
            "The standard uncertainty with what is known of it: (\"known\", number), (\"unknown\", None) when a fit "
            "could not give one, or (\"none\", None) when no fit gave one. The first and the last can be set.")
        // The persisted pre-fit snapshot (diffraction-lib spelling); None = disengaged,
        // no fit state recorded.
        .def_prop_rw(
            "start_value", [](const edi::Parameter& p) { return p.start_value.get(); },
            [](edi::Parameter& p, std::optional<double> start_value) {
                refuse_detached(p);
                refuse_estimated(p.category.get());
                p.start_value = start_value;
            })
        .def_prop_rw(
            "start_uncertainty", [](const edi::Parameter& p) { return p.start_uncertainty.get().number(); },
            [](edi::Parameter& p, std::optional<double> start_uncertainty) {
                refuse_detached(p);
                refuse_estimated(p.category.get());
                p.start_uncertainty = given_uncertainty(start_uncertainty);
            })
        .def_prop_ro(
            "fitted", [](const edi::Parameter& p) { return named_in_fit(p); },
            "Whether the last fit varied this parameter, as `Project.fitted_parameters` lists it. A parameter it held or "
            "that follows another reads False, and so does every parameter of a result that has no such list.")
        .def_prop_rw(
            "start_uncertainty_state", [](const edi::Parameter& p) { return named_state(p.start_uncertainty.get()); },
            [](edi::Parameter& p, const NamedState& state) {
                refuse_detached(p);
                refuse_estimated(p.category.get());
                p.start_uncertainty = from_named_state(state);
            },
            "The uncertainty before the last fit, as `uncertainty_state` gives it.")
        .def_prop_rw(
            "free", [](const edi::Parameter& p) { return p.free.get(); },
            [](edi::Parameter& p, bool free) {
                refuse_detached(p);
                (void)dependence_now(p);  // the marks as the relations are now
                fittability_now(p);       // and as the fit rule is now (ADR-0053)
                if (const std::string refusal = edi::free_refusal(p); free && !refusal.empty()) {
                    throw std::invalid_argument(parameter_name(p) + " " + refusal);
                }
                edi::Project* owner = project_of(p);  // a shared group has one free flag (ADR-0116)
                const bool was = p.free.get();
                if (!(owner != nullptr ? edi::set_group_free(*owner, p, free) : edi::set_free(p, free))) {
                    const std::string name = p.spec != nullptr ? p.spec->name : std::string("parameter");
                    const std::string message =
                        "crysta.domain.dependent_free_ignored: parameter '" + name + "' is " +
                        (p.dependence == edi::Dependence::Constrained ? "set by a constraint"
                         : p.dependence == edi::Dependence::SymmetryFixed ? "fixed by symmetry"
                                                                          : "constrained by symmetry") +
                        "; free = True is ignored and it stays dependent" +
                        (p.fit_reason.empty() ? std::string() : " (cannot be fitted: " + p.fit_reason + ")");
                    warn_text(message);
                } else if (owner != nullptr && was != free) {
                    edi::follow_free_flags(*owner, {&p});
                }
            })
        // ADR-0116: whether the parametric fit gives this parameter one value for every point, fixed or free. It is
        // independent of `free`.
        .def_prop_rw(
            "shared",
            [](const edi::Parameter& p) {
                const edi::Project* project = project_of(p);
                return project != nullptr && edi::parametric_shared(*project, p);
            },
            [](edi::Parameter& p, bool shared) {
                refuse_detached(p);
                edi::Project* project = project_of(p);
                if (project == nullptr) {
                    if (shared) {
                        throw std::invalid_argument(parameter_name(p) + " belongs to no project and cannot be shared");
                    }
                    return;
                }
                (void)dependence_now(p);
                edi::set_parametric_shared(*project, p, shared);
            })
        // Whether a declared constraint or the space group sets this parameter (diffraction-lib
        // GenericParameter.user_constrained / .symmetry_constrained), from crysta's relation graph.
        .def_prop_ro("user_constrained",
                     [](edi::Parameter& p) { return dependence_now(p) == edi::Dependence::Constrained; })
        .def_prop_ro("symmetry_constrained",
                     [](edi::Parameter& p) {
                         const edi::Dependence dependence = dependence_now(p);
                         return dependence == edi::Dependence::SymmetryFixed ||
                                dependence == edi::Dependence::SymmetryTied;
                     })
        // ADR-0012: whether a collection holds this parameter's row. A removed row's parameters
        // keep their last values and refuse writes.
        .def("is_attached", [](const edi::Parameter& p) { return p.is_attached(); })
        // Metadata (read-only; the spec is shared static data, never per-instance). The leaf
        // name (diffraction-lib `GenericDescriptorBase.name`), from the spec.
        .def_prop_ro("name", [](const edi::Parameter& p) { return require_spec(p).name; })
        // A size or strain coefficient's unit follows its basis label, so it is the one its value is shown with.
        .def_prop_ro("units",
                     [](edi::Parameter& p) {
                         const std::string uid = edi::uid_of(require_spec(p));
                         const bool coefficient = uid == "microstructure_size_coefficient.value" ||
                                                  uid == "microstructure_strain_coefficient.value";
                         return coefficient ? shown_parameter(p).units : std::string(require_spec(p).units);
                     })
        .def_prop_ro("description",
                     [](const edi::Parameter& p) { return edi::description(edi::uid_of(require_spec(p))); })
        .def_prop_ro("min_value", [](const edi::Parameter& p) { return require_spec(p).range.min; })
        .def_prop_ro("max_value", [](const edi::Parameter& p) { return require_spec(p).range.max; })
        // diffraction-lib's shape, `<name = value units (free=...)>`: the dictionary's label, and the value as every
        // surface shows it, both for the parameter's variant (an ADP by its site's type), by the rule of the project
        // that holds the parameter, else the default rule, with its dependence as the relations are now.
        .def("__repr__", [](edi::Parameter& p) {
            const ShownParameter shown = shown_parameter(p);
            std::string text = "<" + shown.label + " = " + shown.value;
            if (!shown.units.empty()) {
                text += " " + shown.units;
            }
            return text + (p.free.get() ? " (free=True)>" : " (free=False)>");
        });

    nb::class_<edi::AtomSite> atom_site(m, "AtomSite", nb::is_weak_referenceable());
    atom_site.def("__setattr__", renewing_setattr<edi::AtomSite>({}, renew_epoch), nb::arg("name"), nb::arg("value").none());
    // Shared-owned from birth (nb::new_), so a stored item releases its wrapper without
    // losing storage while add() still shares the caller's object.
    atom_site.def(nb::new_([]() { return std::make_shared<edi::AtomSite>(); }))
        // ADR-0016: assigning is a rename the owning structure admits; an anisotropic site's
        // tensor row, keyed by the site id, follows it.
        .def_prop_rw(
            "id", [](const edi::AtomSite& self) { return self.id.value(); },
            // Every assignment is a write, an equal one included; the collection carries a tensor row
            // along (detail::follow_site_rename).
            [](edi::AtomSite& self, std::string value) { self.id = std::move(value); })
        // A geometry input records its own writes, so it binds as a property.
        .def_prop_rw(
            "type_symbol", [](const edi::AtomSite& self) { return self.type_symbol.value(); },
            [](edi::AtomSite& self, std::string value) { self.type_symbol = std::move(value); })
        .def_prop_rw(
            "wyckoff_letter", [](const edi::AtomSite& self) { return self.wyckoff_letter.value(); },
            [](edi::AtomSite& self, std::string value) { self.wyckoff_letter = std::move(value); })
        // A new type converts the site's values (ADR-0027) at its structure's cell, its
        // uncertainty and fit start with them.
        .def_prop_rw(
            "adp_type", [](const edi::AtomSite& self) { return self.adp_type.value(); },
            [](edi::AtomSite& self, const std::string& value) {
                if (!edi::is_adp_type(value)) {
                    throw nb::value_error(("adp_type '" + value +
                                           "' is not one of Biso, Uiso, Bani, Uani, beta")
                                              .c_str());
                }
                // A site no structure holds yet is being declared: its values are taken as
                // given in the new type.
                if (!self.row.attached()) {
                    self.adp_type = value;
                    return;
                }
                edi::Structure* structure = holding_structure(self);
                if (structure == nullptr) {
                    throw nb::value_error("the site's collection names no structure");
                }
                edi::change_adp_type(*structure, self, value);
                edi::Project* project = host_of(self.id);
                if (project != nullptr && !project->constraints.empty()) warn_dependents(*project);
            });
    def_parameter_walks(atom_site);
    def_parameter_field(atom_site, "fract_x", &edi::AtomSite::fract_x);
    def_parameter_field(atom_site, "fract_y", &edi::AtomSite::fract_y);
    def_parameter_field(atom_site, "fract_z", &edi::AtomSite::fract_z);
    def_parameter_field(atom_site, "occupancy", &edi::AtomSite::occupancy);
    def_parameter_field(atom_site, "adp_iso", &edi::AtomSite::adp_iso);

    // An anisotropic site's tensor (diffraction-lib's AtomSiteAniso), keyed by the site id; its
    // components are in the site's declared type.
    nb::class_<edi::AtomSiteAniso> atom_site_aniso(m, "AtomSiteAniso");
    atom_site_aniso.def("__setattr__", renewing_setattr<edi::AtomSiteAniso>({}, renew_epoch),
                        nb::arg("name"), nb::arg("value").none());
    atom_site_aniso.def(nb::new_([]() { return std::make_shared<edi::AtomSiteAniso>(); }))
        // The key is the site's id: set while the row is being declared, renamed with its site;
        // a held row refuses a rename of its own (detail::follow_tensor_rename).
        .def_prop_rw(
            "id", [](const edi::AtomSiteAniso& self) { return self.id.value(); },
            [](edi::AtomSiteAniso& self, std::string value) { self.id = std::move(value); });
    def_parameter_walks(atom_site_aniso);
    def_parameter_field(atom_site_aniso, "adp_11", &edi::AtomSiteAniso::adp_11);
    def_parameter_field(atom_site_aniso, "adp_22", &edi::AtomSiteAniso::adp_22);
    def_parameter_field(atom_site_aniso, "adp_33", &edi::AtomSiteAniso::adp_33);
    def_parameter_field(atom_site_aniso, "adp_12", &edi::AtomSiteAniso::adp_12);
    def_parameter_field(atom_site_aniso, "adp_13", &edi::AtomSiteAniso::adp_13);
    def_parameter_field(atom_site_aniso, "adp_23", &edi::AtomSiteAniso::adp_23);

    // A magnetic site's moment (edi ADR-0078), keyed by the site id: three components in Bohr
    // magnetons along the cell axes, and the symmetry form crysta derives for them.
    nb::class_<edi::AtomSiteMoment> atom_site_moment(m, "AtomSiteMoment");
    atom_site_moment.def("__setattr__", renewing_setattr<edi::AtomSiteMoment>({}, renew_epoch),
                         nb::arg("name"), nb::arg("value").none());
    atom_site_moment.def(nb::new_([]() { return std::make_shared<edi::AtomSiteMoment>(); }))
        .def_prop_rw(
            "id", [](const edi::AtomSiteMoment& self) { return self.id.value(); },
            [](edi::AtomSiteMoment& self, std::string value) { self.id = std::move(value); })
        .def_prop_ro("symmform", [](const edi::AtomSiteMoment& self) { return self.symmform.value(); })
        .def_prop_ro(
            "spherical", [](const edi::AtomSiteMoment& self) { return edi::spherical_moment(self); },
            "The moment's spherical form with its s.u., computed by crysta; read-only.");
    def_parameter_walks(atom_site_moment);
    def_parameter_field(atom_site_moment, "crystalaxis_x", &edi::AtomSiteMoment::crystalaxis_x);
    def_parameter_field(atom_site_moment, "crystalaxis_y", &edi::AtomSiteMoment::crystalaxis_y);
    def_parameter_field(atom_site_moment, "crystalaxis_z", &edi::AtomSiteMoment::crystalaxis_z);
    // A moment held in spherical form: its modulus and angles, the parameters its components follow.
    atom_site_moment.def_prop_ro(
        "spherical_form", [](const edi::AtomSiteMoment& self) { return self.spherical_form.get(); },
        "Whether the modulus and angles are the moment's parameters.");
    def_parameter_field(atom_site_moment, "spherical_modulus", &edi::AtomSiteMoment::spherical_modulus);
    def_parameter_field(atom_site_moment, "spherical_polar", &edi::AtomSiteMoment::spherical_polar);
    def_parameter_field(atom_site_moment, "spherical_azimuthal", &edi::AtomSiteMoment::spherical_azimuthal);

    // An atom type's magnetic form factor, keyed by the type symbol: the ion (empty: the type's own),
    // the approximation (j0, dipole or beyond_dipole) and the coefficients C2, C4, C6 of the <j2>,
    // <j4> and <j6> terms.
    nb::class_<edi::MagneticFormFactor> magnetic_form_factor(m, "MagneticFormFactor");
    magnetic_form_factor.def("__setattr__", renewing_setattr<edi::MagneticFormFactor>({}, renew_epoch),
                             nb::arg("name"), nb::arg("value").none());
    magnetic_form_factor.def(nb::new_([]() { return std::make_shared<edi::MagneticFormFactor>(); }))
        .def_prop_rw(
            "id", [](const edi::MagneticFormFactor& self) { return self.id.value(); },
            [](edi::MagneticFormFactor& self, std::string value) { self.id = std::move(value); })
        .def_prop_rw(
            "ion", [](const edi::MagneticFormFactor& self) { return self.ion.value(); },
            [](edi::MagneticFormFactor& self, std::string value) { self.ion = std::move(value); })
        .def_prop_rw(
            "approximation", [](const edi::MagneticFormFactor& self) { return self.approximation.value(); },
            [](edi::MagneticFormFactor& self, std::string value) {
                if (value != "j0" && value != "dipole" && value != "beyond_dipole") {
                    throw nb::value_error(("magnetic form-factor approximation '" + value +
                                           "' is none of j0, dipole and beyond_dipole")
                                              .c_str());
                }
                self.approximation = std::move(value);
            });
    def_parameter_walks(magnetic_form_factor);
    def_parameter_field(magnetic_form_factor, "j2_coefficient", &edi::MagneticFormFactor::j2_coefficient);
    def_parameter_field(magnetic_form_factor, "j4_coefficient", &edi::MagneticFormFactor::j4_coefficient);
    def_parameter_field(magnetic_form_factor, "j6_coefficient", &edi::MagneticFormFactor::j6_coefficient);

    // One upstream PrefOrient row — the March-Dollase coefficient and random fraction (fit
    // parameters), the fixed integer texture axis, the structure it corrects.
    nb::class_<edi::PrefOrient> pref_orient(m, "PrefOrient");
    pref_orient.def("__setattr__", renewing_setattr<edi::PrefOrient>({}, renew_epoch), nb::arg("name"), nb::arg("value").none());
    pref_orient.def(nb::new_([]() { return std::make_shared<edi::PrefOrient>(); }))
        // ADR-0016: assigning is a rename the owning experiment admits.
        .def_prop_rw(
            "structure_id", [](const edi::PrefOrient& self) { return self.structure_id.value(); },
            [](edi::PrefOrient& self, std::string value) { self.structure_id = std::move(value); });
    for (const auto& [name, member] :
         {std::pair<const char*, edi::detail::Written<int> edi::PrefOrient::*>{
              "index_h", &edi::PrefOrient::index_h},
          std::pair<const char*, edi::detail::Written<int> edi::PrefOrient::*>{
              "index_k", &edi::PrefOrient::index_k},
          std::pair<const char*, edi::detail::Written<int> edi::PrefOrient::*>{
              "index_l", &edi::PrefOrient::index_l}}) {
        pref_orient.def_prop_rw(
            name, [member](const edi::PrefOrient& self) { return (self.*member).get(); },
            [member](edi::PrefOrient& self, int value) {
                if (value > edi::kPreferredOrientationAxisBound ||
                    value < -edi::kPreferredOrientationAxisBound) {  // review-4 F2
                    throw std::invalid_argument("a texture axis component exceeds the bound " +
                                                std::to_string(edi::kPreferredOrientationAxisBound));
                }
                const int previous = self.*member;
                self.*member = value;
                if (self.index_h == 0 && self.index_k == 0 && self.index_l == 0) {
                    self.*member = previous;
                    throw std::invalid_argument("the texture axis [0 0 0] has no direction");
                }
            });
    }
    def_parameter_walks(pref_orient);
    def_parameter_field(pref_orient, "march_r", &edi::PrefOrient::march_r);
    def_parameter_field(pref_orient, "march_random_fract", &edi::PrefOrient::march_random_fract);

    // ADR-0129: one structure's size and strain models, their shape, axis and fit parameters.
    // In a project a token's row and coefficients follow the new choice, as the app's selectors do; a lone row takes
    // the token as it is.
    const auto select_in_project = [](const auto& self, bool shape, const std::string& item,
                                      const std::string& value) {
        const edi::detail::KeyedBase* owner = self.structure_id.owner();
        edi::Project* project = owner != nullptr ? owner->host() : nullptr;
        if (project == nullptr) return false;
        for (const auto& experiment : project->experiments) {
            const auto* rows = shape ? static_cast<const edi::detail::KeyedBase*>(&experiment->microstructure_shape)
                                     : static_cast<const edi::detail::KeyedBase*>(&experiment->sample_broadening);
            if (rows != owner) continue;
            for (const auto& structure : project->structures) {
                if (structure->name == self.structure_id.value()) {
                    edi::select_sample_broadening(*experiment, *structure, item, value);
                    return true;
                }
            }
        }
        return false;
    };
    // The structure a row in a project belongs to; null for a lone row.
    const auto structure_of = [](const edi::SampleBroadening& self) -> const edi::Structure* {
        const edi::detail::KeyedBase* owner = self.structure_id.owner();
        const edi::Project* project = owner != nullptr ? owner->host() : nullptr;
        if (project == nullptr) return nullptr;
        for (const auto& structure : project->structures) {
            if (structure->name == self.structure_id.value()) return structure.get();
        }
        return nullptr;
    };
    const auto check_token = [](const std::string& item, const std::string& value) {
        if (!edi::sample_broadening_tokens(item)->contains(value)) {
            throw std::invalid_argument("_" + edi::microstructure::label(item) + " '" + value + "' is not one of its tokens");
        }
    };
    nb::class_<edi::SampleBroadening> sample_broadening(m, "Microstructure");
    sample_broadening.def("__setattr__", renewing_setattr<edi::SampleBroadening>({}, renew_epoch), nb::arg("name"),
                          nb::arg("value").none());
    sample_broadening.def(nb::new_([]() { return std::make_shared<edi::SampleBroadening>(); }))
        .def_prop_rw(
            "structure_id", [](const edi::SampleBroadening& self) { return self.structure_id.value(); },
            [](edi::SampleBroadening& self, std::string value) { self.structure_id = std::move(value); });
    // An Ellipsoid's frame is what an import read (ADR-0129): shown, never set.
    for (const char* name : {"size_ellipsoid_form"}) {
        const auto member = edi::sample_broadening_field(name);
        sample_broadening.def_prop_ro(name,
                                      [member](const edi::SampleBroadening& self) { return (self.*member).value(); });
    }
    for (const char* name : {"size_model", "size_axial_form", "strain_model"}) {
        const std::string item = name;
        const auto member = edi::sample_broadening_field(item);
        sample_broadening.def_prop_rw(
            name, [member](const edi::SampleBroadening& self) { return (self.*member).value(); },
            // A copy, not the const name: the closure then moves a string, which cannot throw.
            [item = item, check_token, select_in_project](edi::SampleBroadening& self, const std::string& value) {
                check_token(item, value);
                if (!select_in_project(self, false, item, value)) edi::set_sample_broadening_token(self, item, value);
            });
    }
    for (const auto& [name, member] :
         {std::pair<const char*, edi::detail::Written<int> edi::SampleBroadening::*>{"size_index_h",
                                                                                    &edi::SampleBroadening::axis_h},
          std::pair<const char*, edi::detail::Written<int> edi::SampleBroadening::*>{"size_index_k",
                                                                                    &edi::SampleBroadening::axis_k},
          std::pair<const char*, edi::detail::Written<int> edi::SampleBroadening::*>{"size_index_l",
                                                                                    &edi::SampleBroadening::axis_l}}) {
        sample_broadening.def_prop_rw(
            name, [member](const edi::SampleBroadening& self) { return (self.*member).get(); },
            [member, structure_of](edi::SampleBroadening& self, int value) {
                // The axis admission every entry point shares, with the structure's Laue class when the row is in a
                // project; a refused index leaves the axis as it was. `axis` sets all three at once.
                const int previous = self.*member;
                self.*member = value;
                try {
                    const std::array<double, 3> axis{static_cast<double>(self.axis_h.get()),
                                                     static_cast<double>(self.axis_k.get()),
                                                     static_cast<double>(self.axis_l.get())};
                    if (const edi::Structure* structure = structure_of(self)) {
                        edi::admit_structure_axis(*structure, axis);
                    } else {
                        edi::admit_axis(axis);
                    }
                } catch (const std::invalid_argument&) {
                    self.*member = previous;
                    throw;
                }
            });
    }
    // A Uniaxial's axis as three indices, set at once: the selector's admission in a project, so a change that keeps
    // the class need not pass through an axis it moves.
    sample_broadening.def_prop_rw(
        "axis",
        [](const edi::SampleBroadening& self) {
            return std::array<int, 3>{self.axis_h.get(), self.axis_k.get(), self.axis_l.get()};
        },
        [select_in_project](edi::SampleBroadening& self, const std::array<int, 3>& value) {
            const std::string token = "[" + std::to_string(value[0]) + " " + std::to_string(value[1]) + " " +
                                      std::to_string(value[2]) + "]";
            if (select_in_project(self, false, "axis", token)) return;
            const auto admitted = edi::admit_axis(
                {static_cast<double>(value[0]), static_cast<double>(value[1]), static_cast<double>(value[2])});
            self.axis_h = admitted[0];
            self.axis_k = admitted[1];
            self.axis_l = admitted[2];
        });
    def_parameter_walks(sample_broadening);
    def_parameter_field(sample_broadening, "size_mixing", &edi::SampleBroadening::size_mixing);
    def_parameter_field(sample_broadening, "strain_mixing", &edi::SampleBroadening::strain_mixing);
    // The phase's isotropic size and strain terms (ADR-0129).
    def_parameter_field(sample_broadening, "size_gauss", &edi::SampleBroadening::broad_gauss_size);
    def_parameter_field(sample_broadening, "strain_gauss", &edi::SampleBroadening::broad_gauss_strain);
    def_parameter_field(sample_broadening, "size_lorentz", &edi::SampleBroadening::broad_lorentz_size);
    def_parameter_field(sample_broadening, "strain_lorentz", &edi::SampleBroadening::broad_lorentz_strain);
    nb::class_<edi::MicrostructureShape> microstructure_shape(m, "MicrostructureShape");
    microstructure_shape.def("__setattr__", renewing_setattr<edi::MicrostructureShape>({}, renew_epoch),
                             nb::arg("name"), nb::arg("value").none());
    microstructure_shape.def(nb::new_([]() { return std::make_shared<edi::MicrostructureShape>(); }))
        .def_prop_rw(
            "structure_id", [](const edi::MicrostructureShape& self) { return self.structure_id.value(); },
            [](edi::MicrostructureShape& self, std::string value) { self.structure_id = std::move(value); });
    for (const char* name : {"shape", "shape_axis"}) {
        const std::string item = name;
        const auto member = edi::microstructure_shape_field(item);
        microstructure_shape.def_prop_rw(
            name, [member](const edi::MicrostructureShape& self) { return (self.*member).value(); },
            [item = item, check_token, select_in_project](edi::MicrostructureShape& self, const std::string& value) {
                check_token(item, value);
                if (!select_in_project(self, true, item, value)) {
                    edi::set_microstructure_shape_token(self, item, value);
                }
            });
    }
    def_parameter_walks(microstructure_shape);
    def_parameter_field(microstructure_shape, "length_1", &edi::MicrostructureShape::length_1);
    def_parameter_field(microstructure_shape, "length_2", &edi::MicrostructureShape::length_2);
    def_parameter_field(microstructure_shape, "length_3", &edi::MicrostructureShape::length_3);
    def_parameter_field(microstructure_shape, "angle_1", &edi::MicrostructureShape::angle_1);
    def_parameter_field(microstructure_shape, "angle_2", &edi::MicrostructureShape::angle_2);
    def_parameter_field(microstructure_shape, "angle_3", &edi::MicrostructureShape::angle_3);
    def_parameter_field(microstructure_shape, "size_tau", &edi::MicrostructureShape::size_tau);
    // A structure's shape items are reachable from its microstructure row too, so a script works with one
    // object; the values stay on the _microstructure_shape row, which exists while the size model is shape.
    const auto shape_of = [](const edi::SampleBroadening& self) -> std::shared_ptr<edi::MicrostructureShape> {
        const edi::detail::KeyedBase* owner = self.structure_id.owner();
        edi::Project* project = owner != nullptr ? owner->host() : nullptr;
        if (project == nullptr) return nullptr;
        for (const auto& experiment : project->experiments) {
            if (static_cast<const edi::detail::KeyedBase*>(&experiment->sample_broadening) != owner) continue;
            for (const auto& row : experiment->microstructure_shape) {
                if (row->structure_id.value() == self.structure_id.value()) return row;
            }
        }
        return nullptr;
    };
    for (const char* name : {"shape", "shape_axis", "length_1", "length_2", "length_3", "angle_1", "angle_2",
                             "angle_3", "size_tau"}) {
        const auto row_of = [shape_of, name](const edi::SampleBroadening& self) {
            std::shared_ptr<edi::MicrostructureShape> row = shape_of(self);
            if (row == nullptr) {
                throw nb::attribute_error((std::string("structure '") + self.structure_id.value() +
                                           "' has no crystallite shape: its size model is '" +
                                           self.size_model.value() + "', not 'shape' (" + name + ")")
                                              .c_str());
            }
            return nb::cast(row);
        };
        sample_broadening.def_prop_rw(
            name, [row_of, name](const edi::SampleBroadening& self) { return nb::getattr(row_of(self), name); },
            [row_of, name](const edi::SampleBroadening& self, const nb::object& value) {
                nb::setattr(row_of(self), name, value);
            });
    }
    const auto coefficient_class = [&m](auto tag, const char* name) {
        using Row = typename decltype(tag)::type;
        nb::class_<Row> cls(m, name);
        cls.def("__setattr__", renewing_setattr<Row>({}, renew_epoch), nb::arg("name"), nb::arg("value").none());
        cls.def(nb::new_([](std::string structure_id, std::string label) {
                    return std::make_shared<Row>(std::move(structure_id), std::move(label));
                }),
                nb::arg("structure_id"), nb::arg("basis_label"))
            .def_prop_rw(
                "id", [](const Row& self) { return self.id.value(); },
                [](Row& self, std::string value) { self.id = std::move(value); })
            .def_prop_rw(
                "structure_id", [](const Row& self) { return self.structure_id.value(); },
                [](Row& self, std::string value) { self.structure_id = std::move(value); })
            .def_prop_rw(
                "basis_label", [](const Row& self) { return self.label.value(); },
                [](Row& self, std::string value) { self.label = std::move(value); });
        def_parameter_walks(cls);
        def_parameter_field(cls, "value", &Row::value);
    };
    coefficient_class(std::type_identity<edi::SizeCoefficient>{}, "SizeCoefficient");
    coefficient_class(std::type_identity<edi::StrainCoefficient>{}, "StrainCoefficient");

    nb::class_<edi::Cell> cell(m, "Cell");
    cell.def("__setattr__", renewing_setattr<edi::Cell>({}, renew_epoch), nb::arg("name"), nb::arg("value").none());
    cell.def(nb::init<>());
    def_parameter_walks(cell);
    def_parameter_field(cell, "length_a", &edi::Cell::length_a);
    def_parameter_field(cell, "length_b", &edi::Cell::length_b);
    def_parameter_field(cell, "length_c", &edi::Cell::length_c);
    def_parameter_field(cell, "angle_alpha", &edi::Cell::angle_alpha);
    def_parameter_field(cell, "angle_beta", &edi::Cell::angle_beta);
    def_parameter_field(cell, "angle_gamma", &edi::Cell::angle_gamma);

    // The space-group category (name + ITA coordinate-system code as one object).
    nb::class_<edi::SpaceGroup>(m, "SpaceGroup")
        .def("__setattr__", renewing_setattr<edi::SpaceGroup>({}, renew_epoch), nb::arg("name"), nb::arg("value").none())
        .def(nb::init<>())
        .def_prop_rw(
            "name_h_m", [](const edi::SpaceGroup& self) { return self.name_h_m.value(); },
            // A new name takes that group's default setting, so the code and a stored IT number follow it (as
            // diffraction-lib's name_h_m setter resets the code); a name crysta's table lacks is kept as given.
            [](edi::SpaceGroup& self, const std::string& value) {
                change_setting(self, [&value](edi::SpaceGroup& group) {
                    const auto setting = edi::same_space_group_name(value, group.name_h_m.value())
                                             ? std::nullopt
                                             : edi::space_group_setting_for_name(value);
                    if (setting) {
                        edi::assign_space_group_setting(group, *setting, false);
                    } else {
                        group.name_h_m = value;
                    }
                });
            })
        .def_prop_rw(
            "coord_system_code",
            [](const edi::SpaceGroup& self) { return self.coord_system_code.value(); },
            [](edi::SpaceGroup& self, const std::string& value) {
                change_setting(self, [&value](edi::SpaceGroup& group) { group.coord_system_code = value; });
            })
        // The IUCr IT number, presence-tracked (`int | None`). A number takes that group's default setting: its
        // name and code follow.
        .def_prop_rw(
            "it_number", [](const edi::SpaceGroup& self) { return self.it_number; },
            [](edi::SpaceGroup& self, std::optional<int> value) {
                const auto setting = value ? edi::space_group_setting_for_number(*value) : std::nullopt;
                change_setting(self, [&setting, value](edi::SpaceGroup& group) {
                    if (setting) {
                        edi::assign_space_group_setting(group, *setting, true);
                    } else {
                        group.it_number = value;
                    }
                });
            });

    nb::class_<PropagationVectorRef>(m, "PropagationVector")
        .def_prop_ro("id", [](const PropagationVectorRef& self) { return self.id; })
        .def_prop_rw(
            "kxkykz", [](const PropagationVectorRef& self) { return self.kxkykz(); },
            [](PropagationVectorRef& self, const std::string& value) { self.set(value); },
            "`kx,ky,kz` in the parent's reciprocal basis. A value the cell and operators cannot carry is "
            "refused and the row keeps its value.")
        .def("__repr__", [](const PropagationVectorRef& self) {
            return "PropagationVector(id=" + self.id + ", kxkykz=" + self.kxkykz() + ")";
        });
    nb::class_<edi::Structure> structure(m, "Structure", nb::is_weak_referenceable());
    structure.def("__setattr__", renewing_setattr<edi::Structure>({}, renew_epoch), nb::arg("name"), nb::arg("value").none());
    def_parameter_walks(structure);
    // Shared-owned from birth (nb::new_), so a stored item releases its wrapper without
    // losing storage while add() still shares the caller's object.
    structure.def(nb::new_([]() { return std::make_shared<edi::Structure>(); }))
        .def_prop_rw(  // A rename the owning project admits
            "name", [](const edi::Structure& self) { return self.name.value(); },
            [](edi::Structure& self, std::string value) { self.name = std::move(value); })
        // A magnetic structure takes a new setting only through crysta's acceptance rule, tried on
        // a copy, so a refused one leaves the prior model (edi ADR-0078).
        .def_prop_rw(
            "space_group", [](edi::Structure& self) -> edi::SpaceGroup& { return self.space_group; },
            [](edi::Structure& self, const edi::SpaceGroup& value) {
                change_setting(self.space_group, [&value](edi::SpaceGroup& group) { group = value; });
            },
            nb::rv_policy::reference_internal)
        // A magnetic structure takes a new cell only through crysta's acceptance rule, tried on a
        // copy (the operators decide the metric, edi ADR-0078).
        .def_prop_rw(
            "cell", [](edi::Structure& self) -> edi::Cell& { return self.cell; },
            [](edi::Structure& self, const edi::Cell& value) {
                const bool magnetic = !self.magnetic->operations.empty();
                if (magnetic) {
                    edi::Structure trial = self;
                    trial.cell = value;
                    edi::check_magnetic_acceptance(trial);
                }
                self.cell = value;
                if (magnetic) {
                    edi::complete_atom_site_moments(self);
                }
                // The ties that read the metric (a moment's unit-axis coefficients) follow it now.
                if (magnetic && self.cell.row.attached()) {
                    if (edi::Project* project = self.cell.row.record()->owner->host()) {
                        static_cast<void>(edi::apply_relations(*project));
                    }
                }
            },
            nb::rv_policy::reference_internal)
        // The R15 keyed collection view (live; the def_rw list copy is retired).
        .def_prop_ro(
            "atom_sites",
            [](edi::Structure& self) {
                return edi::views::AtomSitesView{&self, &edi::Structure::atom_sites,
                                                 &edi::AtomSite::id};
            },
            nb::keep_alive<0, 1>())
        .def_prop_ro(
            "atom_site_aniso",
            [](edi::Structure& self) {
                return edi::views::AtomSiteAnisoView{&self, &edi::Structure::atom_site_aniso,
                                                     &edi::AtomSiteAniso::id};
            },
            nb::keep_alive<0, 1>())
        .def_prop_ro(
            "atom_site_moment",
            [](edi::Structure& self) {
                return edi::views::AtomSiteMomentView{&self, &edi::Structure::atom_site_moment,
                                                      &edi::AtomSiteMoment::id};
            },
            nb::keep_alive<0, 1>())
        .def_prop_rw(
            "scattering_lengths_fm",
            [](const edi::Structure& self) { return self.scattering_lengths_fm.get(); },
            [](edi::Structure& self, std::map<std::string, double> value) {
                self.scattering_lengths_fm = std::move(value);
            })
        // How the structure's intensities are calculated (edi ADR-0114). A switch follows crysta's rule: one crysta
        // does not offer raises ValueError with its reason, and back on Rietveld the structure's links take
        // crysta's scale start.
        .def_prop_rw(
            "calc_method", [](const edi::Structure& self) { return edi::calc_method_token(self); },
            [](edi::Structure& self, const std::string& value) { edi::select_calc_method(self, value); },
            "How the structure's reflection intensities are calculated: 'rietveld', 'le_bail' or 'pawley'.")
        .def_prop_rw(
            "mode_families", [](const edi::Structure& self) { return self.mode_families; },
            [](edi::Structure& self, const std::vector<std::string>& families) {
                edi::set_structure_mode_families(self, families);
            },
            "The selected symmetry-mode families in file order: 'displ', 'occ', 'strain', "
            "'mag'. An empty list selects none. A crystal cannot select 'mag'. Selecting a "
            "family converts the structure to its modes; clearing one keeps the values they gave.")
        // The bond cutoffs (an input), and crysta's computed structure categories — the
        // stored unit-cell result, each property read calculating through crysta when it is
        // not current and returning an object that holds what it read. edi computes none of
        // these numbers.
        .def_prop_ro(
            "geom", [](edi::Structure& self) -> edi::Geom& { return self.geom; },
            nb::rv_policy::reference_internal)
        .def_prop_ro(
            "space_group_symop",
            // NOLINTNEXTLINE(clang-analyzer-cplusplus.NewDeleteLeaks): the view owns the shared snapshot.
            [](edi::Structure& self) { return SymopView{{&self, stored_geometry(self)}}; },
            nb::keep_alive<0, 1>())
        .def_prop_ro(
            "expanded_atom_sites",
            [](edi::Structure& self) {
                return ExpandedAtomSitesView{{&self, stored_geometry(self)}};
            },  // NOLINT(clang-analyzer-cplusplus.NewDeleteLeaks): the view owns the shared snapshot.
            nb::keep_alive<0, 1>())
        .def_prop_ro(
            "geom_bond",
            // NOLINTNEXTLINE(clang-analyzer-cplusplus.NewDeleteLeaks): the view owns the shared snapshot.
            [](edi::Structure& self) { return GeomBondView{{&self, stored_geometry(self)}}; },
            nb::keep_alive<0, 1>())
        .def_prop_ro(
            "expanded_atom_site_moment",
            [](edi::Structure& self) {
                return ExpandedAtomSiteMomentsView{{&self, stored_geometry(self)}};
            },  // NOLINT(clang-analyzer-cplusplus.NewDeleteLeaks): the view owns the shared snapshot.
            nb::keep_alive<0, 1>())
        // The magnetic description besides the moments (edi ADR-0078), read as written: the
        // group's names, the signed operations and centring vectors, the parent group, the
        // propagation vectors and the form factors per atom type.
        .def_prop_ro("space_group_magn",
                     [](const edi::Structure& self) {
                         const crysta::MagneticGroupName& g = self.magnetic->group;
                         nb::dict out;
                         out["number_bns"] = g.number_bns;
                         out["name_bns"] = g.name_bns;
                         out["name_uni"] = g.name_uni;
                         out["number_og"] = g.number_og;
                         out["name_og"] = g.name_og;
                         out["point_group_name_uni"] = g.point_group_name_uni;
                         out["point_group_number_litvin"] = g.point_group_number_litvin;
                         return out;
                     })
        .def_prop_ro("space_group_symop_magn_operation",
                     [](const edi::Structure& self) { return self.magnetic->operations; })
        .def_prop_ro("space_group_symop_magn_centering",
                     [](const edi::Structure& self) { return self.magnetic->centerings; })
        .def_prop_ro("parent_space_group",
                     [](const edi::Structure& self) {
                         const crysta::ParentSpaceGroup& p = self.magnetic->parent;
                         nb::dict out;
                         out["name_h_m_alt"] = p.name_h_m_alt;
                         out["it_number"] = p.it_number;
                         out["transform_pp_abc"] = p.transform_pp_abc;
                         out["child_transform_pp_abc"] = p.child_transform_pp_abc;
                         out["reference_setting"] = p.reference_setting;
                         return out;
                     })
        .def_prop_rw(
            "parent_propagation_vector",
            [](nb::handle self) {
                nb::dict out;
                for (const auto& row : nb::cast<const edi::Structure&>(self).magnetic->propagation_vectors) {
                    out[nb::str(row.first.c_str())] = nb::cast(PropagationVectorRef{nb::borrow(self), row.first});
                }
                return out;
            },
            [](edi::Structure& self, nb::handle rows) {
                // Keyed by id: a dict {id: k} or {id: row}, or (id, k) pairs; checked as a whole.
                std::vector<std::pair<std::string, std::string>> parsed;
                if (nb::isinstance<nb::dict>(rows)) {
                    for (const auto& [id, k] : nb::borrow<nb::dict>(rows)) {
                        parsed.emplace_back(nb::cast<std::string>(nb::str(id)),
                                            nb::isinstance<PropagationVectorRef>(k)
                                                ? nb::cast<const PropagationVectorRef&>(k).kxkykz()
                                                : nb::cast<std::string>(k));
                    }
                } else {
                    for (nb::handle row : rows) {
                        parsed.push_back(nb::cast<std::pair<std::string, std::string>>(row));
                    }
                }
                edi::set_propagation_vectors(self, std::move(parsed));
            },
            "The propagation vectors by id, each a `PropagationVector` whose `kxkykz` is `kx,ky,kz` in the "
            "parent's reciprocal basis. Set as a whole or row by row; a set the cell and operators cannot "
            "carry is refused and the prior rows stay.")
        // An imported magCIF's `_iso_*` declarations, read only, as crysta keeps them.
        .def_prop_ro("iso_declarations",
                     [](const edi::Structure& self) {
                         nb::list out;
                         for (const crysta::KeptDeclaration& kept : self.magnetic->kept_iso) {
                             nb::dict row;
                             row["names"] = kept.names;
                             row["rows"] = kept.rows;
                             row["loop"] = kept.loop;
                             out.append(row);
                         }
                         return out;
                     })
        .def(
            "set_magnetic_symmetry",
            [](edi::Structure& self, nb::handle operations, nb::handle centerings) {
                // Triplets with their sign, or (id, triplet) pairs; ids number from 1 otherwise.
                const auto rows = [](nb::handle items) {
                    std::vector<std::pair<std::string, std::string>> out;
                    if (items.is_none()) {
                        return out;
                    }
                    std::size_t n = 0;
                    for (nb::handle item : items) {
                        ++n;
                        if (nb::isinstance<nb::str>(item)) {
                            out.emplace_back(std::to_string(n), nb::cast<std::string>(item));
                        } else {
                            out.push_back(nb::cast<std::pair<std::string, std::string>>(item));
                        }
                    }
                    return out;
                };
                const edi::MagneticDescription before = self.magnetic;
                change_with_names(self.atom_sites.host(), [&] { edi::set_magnetic_symmetry(self, rows(operations), rows(centerings)); });
                if (const std::string text = edi::replaced_magnetic_parent(before, self); !text.empty()) warn_text(text);
            },
            nb::arg("operations"), nb::arg("centerings") = nb::none(),
            "Replace the magnetic operators and centring vectors (`x,y,z,+1`), checked as a load "
            "checks them; a refused set leaves the structure unchanged.")
        .def(
            "set_magnetic_space_group",
            [](edi::Structure& self, const std::string& number_bns) {
                const edi::MagneticDescription before = self.magnetic;
                change_with_names(self.atom_sites.host(), [&] { edi::set_magnetic_space_group(self, number_bns); });
                if (const std::string text = edi::replaced_magnetic_parent(before, self); !text.empty()) warn_text(text);
            },
            nb::arg("number_bns"),
            "Take the operators, centring vectors and names of a group from crysta's table of "
            "the 1651 magnetic space groups, by BNS number, in its BNS setting.")
        .def_prop_ro(
            "magnetic_form_factor",
            [](edi::Structure& self) {
                return edi::views::MagneticFormFactorView{&self, &edi::Structure::magnetic_form_factors,
                                                          &edi::MagneticFormFactor::id};
            },
            nb::keep_alive<0, 1>())
        .def_prop_ro(
            "atom_sites_cartn_transform",
            [](edi::Structure& self) {
                return CartnTransformView{{&self, stored_geometry(self)}};
            },  // NOLINT(clang-analyzer-cplusplus.NewDeleteLeaks): the view owns the shared snapshot.
            nb::keep_alive<0, 1>())
        .def(
            "geometry",
            [](edi::Structure& self,
               const std::optional<std::vector<std::vector<double>>>& view_range) {
                return StructureGeometryView{
                    &self, std::make_shared<const edi::WindowGeometry>(
                               edi::window_geometry(self, view_window(view_range)))};
            },
            nb::arg("view_range") = nb::none(), nb::keep_alive<0, 1>(),
            "The computed structure categories for a view window: three (min, max) fractional "
            "pairs, one per axis; None is the unit cell.");

    nb::class_<edi::Geom>(m, "Geom")
        .def_prop_rw(
            "min_bond_distance_cutoff",
            [](const edi::Geom& self) {
                return self.min_bond_distance_cutoff->value_or(
                    edi::default_min_bond_distance_cutoff());
            },
            [](edi::Geom& self, std::optional<double> value) {
                // The field records the write, whatever value it leaves.
                self.min_bond_distance_cutoff = geom_value(value, "min_bond_distance_cutoff");
            },
            nb::arg("value").none(),
            "Minimum permitted bonded distance (angstrom); None restores the default 0.")
        .def_prop_rw(
            "bond_distance_inc",
            [](const edi::Geom& self) {
                return self.bond_distance_inc->value_or(edi::default_bond_distance_inc());
            },
            [](edi::Geom& self, std::optional<double> value) {
                self.bond_distance_inc = geom_value(value, "bond_distance_inc");
            },
            nb::arg("value").none(),
            "Increment added to the summed covalent radii (angstrom); None restores the default "
            "0.25.")
        .def_prop_rw(
            "bond_rules",
            [](const edi::Geom& self) {
                std::map<edi::ElementPair, std::tuple<double, double, bool>> out;
                for (const auto& [pair, rule] : self.bond_rules.get()) {
                    out.emplace(pair, std::tuple{rule.min_distance, rule.max_distance, rule.enabled});
                }
                return out;
            },
            [](edi::Geom& self, const std::map<edi::ElementPair, std::tuple<double, double, bool>>& value) {
                std::map<edi::ElementPair, edi::BondRule> rules;
                for (const auto& [given, row] : value) {
                    edi::ElementPair pair = edi::element_pair(given.first, given.second);
                    const edi::BondRule rule{std::get<0>(row), std::get<1>(row), std::get<2>(row)};
                    if (const std::string why = edi::bond_rule_refusal(pair, rule); !why.empty()) {
                        throw std::invalid_argument("geom.bond_rules: " + why);
                    }
                    if (!rules.emplace(std::move(pair), rule).second) {
                        throw std::invalid_argument("geom.bond_rules: the pair " + given.first + "-" + given.second +
                                                    " is given twice");
                    }
                }
                self.bond_rules = std::move(rules);
            },
            "The bond rules by element pair: {(element_1, element_2): (min_distance, max_distance, enabled)}, in "
            "angstrom. A pair's rule replaces the automatic bond test for it; a pair without one follows the automatic "
            "rule.");

    nb::class_<SymopView>(m, "SpaceGroupSymop")
        .def_prop_ro(
            "id",
            [](const SymopView& self) { return ordinal_array(self.get().space_group_symop.size()); })
        .def_prop_ro("operation_xyz", [](const SymopView& self) {
            return text_tuple(self.get().space_group_symop.operation_xyz);
        });

    nb::class_<ExpandedAtomSitesView> expanded(m, "ExpandedAtomSites");
    expanded
        .def_prop_ro("id",
                     [](const ExpandedAtomSitesView& self) {
                         return ordinal_array(self.get().expanded_atom_sites.size());
                     })
        .def_prop_ro("atom_site_id",
                     [](const ExpandedAtomSitesView& self) {
                         return text_tuple(self.get().expanded_atom_sites.atom_site_id);
                     })
        .def_prop_ro("site_symmetry",
                     [](const ExpandedAtomSitesView& self) {
                         return text_tuple(self.get().expanded_atom_sites.site_symmetry);
                     })
        .def_prop_ro("cluster_id", [](const ExpandedAtomSitesView& self) {
            return readonly_array(self.get().expanded_atom_sites.cluster_id);
        });
    for (const auto& [name, member] :
         {std::pair<const char*, edi::ComputedColumn<double> edi::ExpandedAtomSites::*>{
              "fract_x", &edi::ExpandedAtomSites::fract_x},
          {"fract_y", &edi::ExpandedAtomSites::fract_y},
          {"fract_z", &edi::ExpandedAtomSites::fract_z},
          {"cartn_x", &edi::ExpandedAtomSites::cartn_x},
          {"cartn_y", &edi::ExpandedAtomSites::cartn_y},
          {"cartn_z", &edi::ExpandedAtomSites::cartn_z},
          {"occupancy", &edi::ExpandedAtomSites::occupancy},
          {"u_iso", &edi::ExpandedAtomSites::u_iso}}) {
        expanded.def_prop_ro(name, [member](const ExpandedAtomSitesView& self) {
            return readonly_array(self.get().expanded_atom_sites.*member);
        });
    }

    // The moments of every magnetic atom in the cell after symmetry (edi ADR-0078), as crysta
    // computes them.
    nb::class_<ExpandedAtomSiteMomentsView> expanded_moments(m, "ExpandedAtomSiteMoments");
    expanded_moments
        .def_prop_ro("id",
                     [](const ExpandedAtomSiteMomentsView& self) {
                         return ordinal_array(self.get().expanded_atom_site_moments.size());
                     })
        .def_prop_ro("atom_site_id",
                     [](const ExpandedAtomSiteMomentsView& self) {
                         return text_tuple(self.get().expanded_atom_site_moments.atom_site_id);
                     })
        .def_prop_ro("site_symmetry", [](const ExpandedAtomSiteMomentsView& self) {
            return text_tuple(self.get().expanded_atom_site_moments.site_symmetry);
        });
    for (const auto& [name, member] :
         {std::pair<const char*, edi::ComputedColumn<double> edi::ExpandedAtomSiteMoments::*>{
              "crystalaxis_x", &edi::ExpandedAtomSiteMoments::crystalaxis_x},
          {"crystalaxis_y", &edi::ExpandedAtomSiteMoments::crystalaxis_y},
          {"crystalaxis_z", &edi::ExpandedAtomSiteMoments::crystalaxis_z}}) {
        expanded_moments.def_prop_ro(name, [member](const ExpandedAtomSiteMomentsView& self) {
            return readonly_array(self.get().expanded_atom_site_moments.*member);
        });
    }

    nb::class_<GeomBondView>(m, "GeomBond")
        .def_prop_ro(
            "id", [](const GeomBondView& self) { return ordinal_array(self.get().geom_bond.size()); })
        .def_prop_ro("expanded_atom_site_id_1",
                     [](const GeomBondView& self) {
                         return readonly_array(self.get().geom_bond.expanded_atom_site_id_1);
                     })
        .def_prop_ro("expanded_atom_site_id_2",
                     [](const GeomBondView& self) {
                         return readonly_array(self.get().geom_bond.expanded_atom_site_id_2);
                     })
        .def_prop_ro("atom_site_label_1",
                     [](const GeomBondView& self) {
                         return text_tuple(self.get().geom_bond.atom_site_label_1);
                     })
        .def_prop_ro("atom_site_label_2",
                     [](const GeomBondView& self) {
                         return text_tuple(self.get().geom_bond.atom_site_label_2);
                     })
        .def_prop_ro("site_symmetry_1",
                     [](const GeomBondView& self) {
                         return text_tuple(self.get().geom_bond.site_symmetry_1);
                     })
        .def_prop_ro("site_symmetry_2",
                     [](const GeomBondView& self) {
                         return text_tuple(self.get().geom_bond.site_symmetry_2);
                     })
        .def_prop_ro("distance", [](const GeomBondView& self) {
            return readonly_array(self.get().geom_bond.distance);
        });

    // r = M x, row-major: `mat_ij` is row i, column j, and the matrix's columns are the cell's
    // basis vectors. The members are the category's nine CIF items, as crysta computed them.
    nb::class_<CartnTransformView> cartn(m, "AtomSitesCartnTransform");
    cartn.def_prop_ro("axes", [](const CartnTransformView& self) {
        return self.get().atom_sites_cartn_transform.axes;
    });
    for (const auto& [name, index] :
         {std::pair<const char*, std::size_t>{"mat_11", 0}, {"mat_12", 1}, {"mat_13", 2},
          {"mat_21", 3}, {"mat_22", 4}, {"mat_23", 5},
          {"mat_31", 6}, {"mat_32", 7}, {"mat_33", 8}}) {
        cartn.def_prop_ro(name, [index](const CartnTransformView& self) {
            return self.get().atom_sites_cartn_transform.matrix[index];
        });
    }

    nb::class_<StructureGeometryView>(m, "StructureGeometry")
        .def_prop_ro("space_group_symop",
                     [](const StructureGeometryView& self) {
                         return SymopView{{self.structure, self.fixed()}};
                     })
        .def_prop_ro("expanded_atom_sites",
                     [](const StructureGeometryView& self) {
                         return ExpandedAtomSitesView{{self.structure, self.fixed()}};
                     })
        .def_prop_ro("geom_bond",
                     [](const StructureGeometryView& self) {
                         return GeomBondView{{self.structure, self.fixed()}};
                     })
        .def_prop_ro("atom_sites_cartn_transform",
                     [](const StructureGeometryView& self) {
                         return CartnTransformView{{self.structure, self.fixed()}};
                     })
        .def_prop_ro("view_range",
                     [](const StructureGeometryView& self) {
                         nb::list out;
                         for (std::size_t axis = 0; axis < 3; ++axis) {
                             out.append(nb::make_tuple(self.value->geometry.window.min[axis],
                                                       self.value->geometry.window.max[axis]));
                         }
                         return nb::tuple(out);
                     })
        .def(
            "is_current",
            [](const StructureGeometryView& self) {
                return edi::window_geometry_current(*self.structure, *self.value);
            },
            "Whether no input of the structure's geometry was written since this was computed.");

    nb::class_<edi::LineSegment> background_point(m, "LineSegment", nb::is_weak_referenceable());
    background_point.def("__setattr__", renewing_setattr<edi::LineSegment>({}, renew_epoch), nb::arg("name"), nb::arg("value").none());
    background_point
        .def(nb::new_([]() { return std::make_shared<edi::LineSegment>(); }))
        // Assigning is a rename the background admits, as a term's is.
        .def_prop_rw(
            "id", [](const edi::LineSegment& self) { return self.id.value(); },
            [](edi::LineSegment& self, std::string value) {
                refuse_estimated(&self.row);
                self.id = std::move(value);
            })
        .def_prop_rw(
            "position", [](const edi::LineSegment& self) { return self.position.get(); },
            [](edi::LineSegment& self, double value) {
                refuse_estimated(&self.row);
                self.position = value;
            });
    def_parameter_walks(background_point);
    def_parameter_field(background_point, "intensity", &edi::LineSegment::intensity);

    // One term of a polynomial or Chebyshev background — its fixed order and its refinable
    // coefficient.
    nb::class_<edi::PolynomialTerm> background_term(m, "PolynomialTerm");
    background_term.def("__setattr__", renewing_setattr<edi::PolynomialTerm>({}, renew_epoch), nb::arg("name"), nb::arg("value").none());
    background_term
        .def(nb::new_([]() { return std::make_shared<edi::PolynomialTerm>(); }))
        // Assigning is a rename the background admits (an id another term holds is refused); the aliases and
        // correlations naming the coefficient follow it.
        .def_prop_rw(
            "id", [](const edi::PolynomialTerm& self) { return self.id.value(); },
            [](edi::PolynomialTerm& self, std::string value) {
                refuse_estimated(&self.row);
                self.id = std::move(value);
            })
        .def_prop_rw(
            "order", [](const edi::PolynomialTerm& self) { return self.order.get(); },
            [](edi::PolynomialTerm& self, int value) {
                refuse_estimated(&self.row);
                self.order = value;
            });
    def_parameter_walks(background_term);
    def_parameter_field(background_term, "coef", &edi::PolynomialTerm::coef);

    // The four typed experiment-type axes (upstream's classification). Values and tokens
    // match diffraction-lib verbatim; consumers switch on a typed axis, never a string sniff.
    nb::enum_<edi::SampleFormEnum>(m, "SampleFormEnum")
        .value("POWDER", edi::SampleFormEnum::POWDER)
        .value("SINGLE_CRYSTAL", edi::SampleFormEnum::SINGLE_CRYSTAL);
    nb::enum_<edi::BeamModeEnum>(m, "BeamModeEnum")
        .value("CONSTANT_WAVELENGTH", edi::BeamModeEnum::CONSTANT_WAVELENGTH)
        .value("TIME_OF_FLIGHT", edi::BeamModeEnum::TIME_OF_FLIGHT);
    nb::enum_<edi::RadiationProbeEnum>(m, "RadiationProbeEnum")
        .value("NEUTRON", edi::RadiationProbeEnum::NEUTRON)
        .value("XRAY", edi::RadiationProbeEnum::XRAY);
    nb::enum_<edi::ScatteringTypeEnum>(m, "ScatteringTypeEnum")
        .value("BRAGG", edi::ScatteringTypeEnum::BRAGG)
        .value("TOTAL", edi::ScatteringTypeEnum::TOTAL);
    nb::enum_<edi::PeakProfileTypeEnum>(m, "PeakProfileTypeEnum")
        .value("TOF_JORGENSEN", edi::PeakProfileTypeEnum::TOF_JORGENSEN)
        .value("TOF_JORGENSEN_VON_DREELE", edi::PeakProfileTypeEnum::TOF_JORGENSEN_VON_DREELE)
        .value("CWL_GAUSSIAN", edi::PeakProfileTypeEnum::CWL_GAUSSIAN)
        .value("CWL_LORENTZIAN", edi::PeakProfileTypeEnum::CWL_LORENTZIAN)
        .value("CWL_PSEUDO_VOIGT", edi::PeakProfileTypeEnum::CWL_PSEUDO_VOIGT)
        .value("CWL_PSEUDO_VOIGT_BERAR_BALDINOZZI", edi::PeakProfileTypeEnum::CWL_PSEUDO_VOIGT_BERAR_BALDINOZZI)
        .value("CWL_TCH_PSEUDO_VOIGT", edi::PeakProfileTypeEnum::CWL_TCH_PSEUDO_VOIGT)
        .value("CWL_TCH_PSEUDO_VOIGT_FCJ", edi::PeakProfileTypeEnum::CWL_TCH_PSEUDO_VOIGT_FCJ)
        .value("CWL_PSEUDO_VOIGT_FCJ", edi::PeakProfileTypeEnum::CWL_PSEUDO_VOIGT_FCJ)
        .value("TOF_PSEUDO_VOIGT", edi::PeakProfileTypeEnum::TOF_PSEUDO_VOIGT)
        .value("TOF_IKEDA_CARPENTER", edi::PeakProfileTypeEnum::TOF_IKEDA_CARPENTER);

    // The experiment-type category: presence-tracked axes read as their EFFECTIVE value (the
    // declared edi defaults) and engage on assignment; the writer round-trips presence.
    using TypeNode = edi::views::ExperimentTypeNode;
    nb::class_<TypeNode> experiment_type(m, "ExperimentType");
    experiment_type.def(nb::init<>());
    const auto type_axis = [&experiment_type](const char* name, auto member, auto effective) {
        using Enum = decltype((std::declval<edi::ExperimentType>().*effective)());
        experiment_type.def_prop_rw(
            name,
            [effective](const TypeNode& node) { return (node.storage().*effective)(); },
            [member](TypeNode& node, Enum value) {
                auto& type = node.storage();
                if (node.experiment && type.*member != value && edi::has_instrument_calibration(*node.experiment)) {
                    throw std::invalid_argument(edi::experiment_type_refusal(*node.experiment));
                }
                change_with_names(node.experiment ? node.experiment->background.host() : nullptr, [&] { type.*member = value; });
                renew_epoch(type);
            });
    };
    type_axis("sample_form", &edi::ExperimentType::sample_form, &edi::ExperimentType::effective_sample_form);
    type_axis("beam_mode", &edi::ExperimentType::beam_mode, &edi::ExperimentType::effective_beam_mode);
    type_axis("radiation_probe", &edi::ExperimentType::radiation_probe, &edi::ExperimentType::effective_radiation_probe);
    type_axis("scattering_type", &edi::ExperimentType::scattering_type, &edi::ExperimentType::effective_scattering_type);
    experiment_type
        // ADR-0054: the description, read as its effective value and set as declared.
        .def_prop_rw(
            "dimensionality", [](const TypeNode& node) { return node.storage().effective_dimensionality(); },
            [](TypeNode& node, const std::string& value) {
                auto& t = node.storage();
                if (value != "1d") {
                    throw nb::value_error(("dimensionality '" + value + "' is not a known token (expected '1d')").c_str());
                }
                t.dimensionality = value;
                renew_epoch(t);
            })
        .def_prop_rw(
            "polarisation", [](const TypeNode& node) { return node.storage().effective_polarisation(); },
            [](TypeNode& node, const std::string& value) {
                auto& t = node.storage();
                const bool xray = t.effective_radiation_probe() == edi::RadiationProbeEnum::XRAY;
                if (value != (xray ? "." : "unpolarised")) {
                    throw nb::value_error(("polarisation '" + value + "' does not fit " +
                                           (xray ? "an X-ray experiment (expected '.')"
                                                 : "a neutron experiment (expected 'unpolarised')"))
                                              .c_str());
                }
                t.polarisation = value;
                renew_epoch(t);
            });

    // The peak-profile category: typed selector + TOF/CW parameter blocks (CW presence-tracked).
    nb::class_<edi::views::PeakProfileNode> peak_profile(m, "_PeakProfile");
    peak_profile.def("__setattr__", renewing_setattr<edi::views::PeakProfileNode>({}, renew_storage), nb::arg("name"), nb::arg("value").none());
    peak_profile.def(
        "show_supported",
        [](edi::views::PeakProfileNode& self) {
            const std::string current =
                edi::effective_peak_type(*self.experiment);
            const nb::object print = nb::module_::import_("builtins").attr("print");
            print("Supported peak types");
            // Only the profiles of this experiment's beam mode: the type refuses the others.
            const edi::BeamModeEnum mode = self.experiment->effective_beam_mode();
            for (nb::handle tag : active_tags(*g_peak_registry)) {
                const std::string token = nb::cast<std::string>(nb::str(tag));
                if (edi::peak_type_beam_mode(token).value_or(mode) != mode) continue;
                print((token == current ? "* " : "  ") + token);
            }
        },
        "Print the peak types this experiment's beam mode supports, marking the active one (diffraction-lib "
        "SwitchableCategoryBase.show_supported — ruling absorb-ten-26).");
    peak_profile.def_prop_rw(
            "function",
            [](edi::views::PeakProfileNode& self) -> nb::object {
                // The three shipped kernels keep their enum spelling (crysta parity); a
                // registered extension token reads back verbatim (seam 20); absent is None.
                if (!self.experiment->peak.type) {
                    return nb::none();
                }
                const std::string& stored = *self.experiment->peak.type;
                if (stored == "tof_jorgensen") {
                    return nb::cast(edi::PeakProfileTypeEnum::TOF_JORGENSEN);
                }
                if (stored == "tof_jorgensen_von_dreele") {
                    return nb::cast(edi::PeakProfileTypeEnum::TOF_JORGENSEN_VON_DREELE);
                }
                for (const edi::PeakProfileTypeEnum profile :
                     {edi::PeakProfileTypeEnum::CWL_GAUSSIAN,
                      edi::PeakProfileTypeEnum::CWL_LORENTZIAN,
                      edi::PeakProfileTypeEnum::CWL_PSEUDO_VOIGT,
                      edi::PeakProfileTypeEnum::CWL_PSEUDO_VOIGT_BERAR_BALDINOZZI,
                      edi::PeakProfileTypeEnum::CWL_TCH_PSEUDO_VOIGT,
                      edi::PeakProfileTypeEnum::CWL_TCH_PSEUDO_VOIGT_FCJ,
                      edi::PeakProfileTypeEnum::CWL_PSEUDO_VOIGT_FCJ,
                      edi::PeakProfileTypeEnum::TOF_PSEUDO_VOIGT,
                      edi::PeakProfileTypeEnum::TOF_IKEDA_CARPENTER}) {
                    if (stored == edi::token(profile)) {
                        return nb::cast(profile);
                    }
                }
                return nb::cast(stored);
            },
            [](edi::views::PeakProfileNode& self, const nb::object& value) {
                // The selector accepts any REGISTERED token (seam 20 / I15 — registration-live),
                // the enum, or None (presence-tracked); an unknown token refuses fail-closed.
                // Every switch reshapes the block to the slots the new profile carries, as the
                // app's select_peak_profile does. A declared beam mode refuses a profile of the other
                // one, as the app's per-beam-mode lists do; an undeclared one may still follow the type,
                // and the loader refuses a contradiction.
                edi::PeakBase& peak = self.experiment->peak;
                const bool fixed_mode = self.experiment->experiment_type.beam_mode.has_value();
                // A calibrated instrument keeps its profile here, where no Undo brings its values back (ADR-0129).
                if (std::string refusal = edi::profile_change_refusal(*self.experiment); !refusal.empty()) {
                    const std::string current = edi::effective_peak_type(*self.experiment);
                    const bool same = value && !value.is_none() &&
                                      (nb::isinstance<nb::str>(value)
                                           ? nb::cast<std::string>(value) == current
                                           : std::string(edi::token(nb::cast<edi::PeakProfileTypeEnum>(value))) == current);
                    if (!same) throw std::invalid_argument(refusal);
                    return;
                }
                if (!value || value.is_none()) {
                    // No type: the beam mode's default, whose slots the block takes as any switch.
                    peak.type = std::nullopt;
                    edi::conform_peak_slots(peak, edi::effective_peak_type(*self.experiment));
                    return;
                }
                if (nb::isinstance<nb::str>(value)) {
                    const std::string token = nb::cast<std::string>(value);
                    if (!edi::peak_type_known(token)) {
                        throw std::invalid_argument(
                            "peak type '" + token +
                            "' is neither a shipped profile token nor a registered extension "
                            "(register it via PeakFactory.register)");
                    }
                    if (fixed_mode) {
                        edi::select_peak_profile(*self.experiment, token);
                        return;
                    }
                    peak.type = token;
                    edi::conform_peak_slots(peak, token);
                    edi::engage_tch_z(peak, token);
                    return;
                }
                const std::string token(edi::token(nb::cast<edi::PeakProfileTypeEnum>(value)));
                if (fixed_mode) {
                    edi::select_peak_profile(*self.experiment, token);
                    return;
                }
                peak.type = token;
                edi::conform_peak_slots(peak, token);
                edi::engage_tch_z(peak, token);
            },
            nb::for_setter(nb::arg("value").none()))
        .def_prop_rw(
            "cutoff_widths", [](edi::views::PeakProfileNode& self) { return self.experiment->peak.cutoff_fwhm; },
            [](edi::views::PeakProfileNode& self, double value) { self.experiment->peak.cutoff_fwhm = value; })
        .def_prop_rw(
            "width_model", [](edi::views::PeakProfileNode& self) { return edi::width_model(*self.experiment); },
            [](edi::views::PeakProfileNode& self, const std::string& value) {
                edi::set_width_model(*self.experiment, value);
            },
            "'combined' (one set of widths for the instrument and the sample) or 'separate' (the instrument "
            "resolution plus each phase's microstructure). Setting 'combined' adds an isotropic size and strain to "
            "the widths, and refuses a microstructure it cannot add exactly.");

    const auto def_mixing = [&](const char* name, edi::OptionalParameter edi::PeakBase::* member,
                                const edi::ParameterSpec& spec) {
        peak_profile.def_prop_rw(
            name,
            [member](edi::views::PeakProfileNode& self) -> edi::Parameter* {
                edi::PeakBase& peak = self.storage();
                edi::OptionalParameter& field = peak.*member;
                if (!field) return nullptr;
                field->category.point_at(peak.row);
                held_by_experiment(self, *field);
                return &*field;
            },
            [member, &spec, name](edi::views::PeakProfileNode& self, std::optional<ParameterOrNumber> incoming) {
                edi::PeakBase& peak = self.storage();
                refuse_detached(peak.row.detached(), name);
                if (!edi::cwl_profile_slots(edi::effective_peak_type(*self.experiment)).mixing_eta) {
                    throw std::invalid_argument(std::string(name) + " is unavailable for this profile function");
                }
                assign_optional_parameter_slot(peak.*member, peak.row, std::move(incoming), spec, name);
            },
            nb::rv_policy::reference_internal);
    };
    def_mixing("mixing_eta_0", &edi::PeakBase::mixing_eta_0, edi::spec::peak_mixing_eta_0);
    def_mixing("mixing_eta_1", &edi::PeakBase::mixing_eta_1, edi::spec::peak_mixing_eta_1);

    nb::class_<edi::views::PeakNode> peak(m, "PeakBase");
    peak.def("__setattr__", renewing_setattr<edi::views::PeakNode>({}, renew_storage), nb::arg("name"),
             nb::arg("value").none());

    nb::class_<edi::views::TofJorgensen, edi::views::PeakNode> tof_jorgensen(m, "TofJorgensen");
    tof_jorgensen.def(nb::init<edi::ExperimentBase*>(), "experiment"_a, nb::keep_alive<1, 2>());
    // The widths before the back-to-back exponentials, as every listing orders them.
    def_view_parameter_field(tof_jorgensen, "broad_gauss_sigma_0", &edi::PeakBase::broad_gauss_sigma_0);
    def_view_parameter_field(tof_jorgensen, "broad_gauss_sigma_1", &edi::PeakBase::broad_gauss_sigma_1);
    def_view_parameter_field(tof_jorgensen, "broad_gauss_sigma_2", &edi::PeakBase::broad_gauss_sigma_2);
    def_view_parameter_field(tof_jorgensen, "rise_alpha_0", &edi::PeakBase::rise_alpha_0);
    def_view_parameter_field(tof_jorgensen, "rise_alpha_1", &edi::PeakBase::rise_alpha_1);
    def_view_parameter_field(tof_jorgensen, "decay_beta_0", &edi::PeakBase::decay_beta_0);
    def_view_parameter_field(tof_jorgensen, "decay_beta_1", &edi::PeakBase::decay_beta_1);

    nb::class_<edi::views::TofJorgensenVonDreele, edi::views::TofJorgensen> tof_jorgensen_von_dreele(
        m, "TofJorgensenVonDreele");
    tof_jorgensen_von_dreele.def(nb::init<edi::ExperimentBase*>(), "experiment"_a, nb::keep_alive<1, 2>());
    def_view_parameter_field(tof_jorgensen_von_dreele, "broad_lorentz_gamma_0",
                             &edi::PeakBase::broad_lorentz_gamma_0);
    def_view_parameter_field(tof_jorgensen_von_dreele, "broad_lorentz_gamma_1",
                             &edi::PeakBase::broad_lorentz_gamma_1);
    def_view_parameter_field(tof_jorgensen_von_dreele, "broad_lorentz_gamma_2",
                             &edi::PeakBase::broad_lorentz_gamma_2);

    // The constant-wavelength profiles, each with only its own members: the
    // Caglioti U, V, W on every one, then the TCH X, Y, Z or the pseudo-Voigt mixing, then the
    // asymmetry coefficients. The TOF pseudo-Voigt follows.
    const auto def_caglioti = [](auto& cls) {
        def_view_optional_parameter_field(cls, "broad_gauss_u", &edi::PeakBase::broad_gauss_u,
                                          edi::spec::peak_broad_gauss_u);
        def_view_optional_parameter_field(cls, "broad_gauss_v", &edi::PeakBase::broad_gauss_v,
                                          edi::spec::peak_broad_gauss_v);
        def_view_optional_parameter_field(cls, "broad_gauss_w", &edi::PeakBase::broad_gauss_w,
                                          edi::spec::peak_broad_gauss_w);
    };
    const auto def_tch = [&def_caglioti](auto& cls) {
        def_caglioti(cls);
        def_view_optional_parameter_field(cls, "broad_lorentz_x", &edi::PeakBase::broad_lorentz_x,
                                          edi::spec::peak_broad_lorentz_x);
        def_view_optional_parameter_field(cls, "broad_lorentz_y", &edi::PeakBase::broad_lorentz_y,
                                          edi::spec::peak_broad_lorentz_y);
        def_view_optional_parameter_field(cls, "broad_lorentz_z", &edi::PeakBase::broad_lorentz_z,
                                          edi::spec::peak_broad_lorentz_z);
    };
    nb::class_<edi::views::CwlGaussian, edi::views::PeakNode> cwl_gaussian(m, "CwlGaussian");
    cwl_gaussian.def(nb::init<edi::ExperimentBase*>(), "experiment"_a, nb::keep_alive<1, 2>());
    def_caglioti(cwl_gaussian);
    nb::class_<edi::views::CwlLorentzian, edi::views::PeakNode> cwl_lorentzian(m, "CwlLorentzian");
    cwl_lorentzian.def(nb::init<edi::ExperimentBase*>(), "experiment"_a, nb::keep_alive<1, 2>());
    def_caglioti(cwl_lorentzian);
    nb::class_<edi::views::CwlPseudoVoigt, edi::views::PeakNode> cwl_pseudo_voigt(m, "CwlPseudoVoigt");
    cwl_pseudo_voigt.def(nb::init<edi::ExperimentBase*>(), "experiment"_a, nb::keep_alive<1, 2>());
    def_caglioti(cwl_pseudo_voigt);
    nb::class_<edi::views::CwlTchPseudoVoigt, edi::views::PeakNode> cwl_tch_pseudo_voigt(
        m, "CwlTchPseudoVoigt");
    cwl_tch_pseudo_voigt.def(nb::init<edi::ExperimentBase*>(), "experiment"_a,
                             nb::keep_alive<1, 2>());
    def_tch(cwl_tch_pseudo_voigt);
    nb::class_<edi::views::CwlTchPseudoVoigtFcj, edi::views::PeakNode> cwl_tch_pseudo_voigt_fcj(
        m, "CwlTchPseudoVoigtFcj");
    cwl_tch_pseudo_voigt_fcj.def(nb::init<edi::ExperimentBase*>(), "experiment"_a,
                                 nb::keep_alive<1, 2>());
    def_tch(cwl_tch_pseudo_voigt_fcj);
    def_view_optional_parameter_field(cwl_tch_pseudo_voigt_fcj, "asym_fcj_sl",
                                      &edi::PeakBase::asym_fcj_1, edi::spec::peak_asym_fcj_1);
    def_view_optional_parameter_field(cwl_tch_pseudo_voigt_fcj, "asym_fcj_dl",
                                      &edi::PeakBase::asym_fcj_2, edi::spec::peak_asym_fcj_2);
    nb::class_<edi::views::CwlPseudoVoigtFcj, edi::views::PeakNode> cwl_pseudo_voigt_fcj(
        m, "CwlPseudoVoigtFcj");
    cwl_pseudo_voigt_fcj.def(nb::init<edi::ExperimentBase*>(), "experiment"_a,
                             nb::keep_alive<1, 2>());
    def_caglioti(cwl_pseudo_voigt_fcj);
    def_view_optional_parameter_field(cwl_pseudo_voigt_fcj, "asym_fcj_sl",
                                      &edi::PeakBase::asym_fcj_1, edi::spec::peak_asym_fcj_1);
    def_view_optional_parameter_field(cwl_pseudo_voigt_fcj, "asym_fcj_dl",
                                      &edi::PeakBase::asym_fcj_2, edi::spec::peak_asym_fcj_2);

    nb::class_<edi::views::CwlPseudoVoigtBerarBaldinozzi, edi::views::PeakNode> cwl_beba(
        m, "CwlPseudoVoigtBerarBaldinozzi");
    cwl_beba.def(nb::init<edi::ExperimentBase*>(), "experiment"_a, nb::keep_alive<1, 2>());
    def_caglioti(cwl_beba);
    def_view_optional_parameter_field(cwl_beba, "asym_bb_a0", &edi::PeakBase::asym_beba_a0,
                                      edi::spec::peak_asym_beba_a0);
    def_view_optional_parameter_field(cwl_beba, "asym_bb_b0", &edi::PeakBase::asym_beba_b0,
                                      edi::spec::peak_asym_beba_b0);
    def_view_optional_parameter_field(cwl_beba, "asym_bb_a1", &edi::PeakBase::asym_beba_a1,
                                      edi::spec::peak_asym_beba_a1);
    def_view_optional_parameter_field(cwl_beba, "asym_bb_b1", &edi::PeakBase::asym_beba_b1,
                                      edi::spec::peak_asym_beba_b1);
    def_view_optional_parameter_field(cwl_beba, "asym_bb_limit", &edi::PeakBase::asym_beba_limit,
                                      edi::spec::peak_asym_beba_limit);

    nb::class_<edi::views::TofPseudoVoigt, edi::views::PeakNode> tof_pseudo_voigt(
        m, "TofPseudoVoigt");
    tof_pseudo_voigt.def(nb::init<edi::ExperimentBase*>(), "experiment"_a, nb::keep_alive<1, 2>());
    def_view_parameter_field(tof_pseudo_voigt, "broad_gauss_sigma_0", &edi::PeakBase::broad_gauss_sigma_0);
    def_view_parameter_field(tof_pseudo_voigt, "broad_gauss_sigma_1", &edi::PeakBase::broad_gauss_sigma_1);
    def_view_parameter_field(tof_pseudo_voigt, "broad_gauss_sigma_2", &edi::PeakBase::broad_gauss_sigma_2);
    def_view_parameter_field(tof_pseudo_voigt, "broad_lorentz_gamma_0",
                             &edi::PeakBase::broad_lorentz_gamma_0);
    def_view_parameter_field(tof_pseudo_voigt, "broad_lorentz_gamma_1",
                             &edi::PeakBase::broad_lorentz_gamma_1);
    def_view_parameter_field(tof_pseudo_voigt, "broad_lorentz_gamma_2",
                             &edi::PeakBase::broad_lorentz_gamma_2);

    // Ikeda-Carpenter: FullProf's alph0, alph1, beta0 and kappa, then the JvD widths.
    nb::class_<edi::views::TofIkedaCarpenter, edi::views::PeakNode> tof_ikeda_carpenter(
        m, "TofIkedaCarpenter");
    tof_ikeda_carpenter.def(nb::init<edi::ExperimentBase*>(), "experiment"_a,
                            nb::keep_alive<1, 2>());
    def_view_parameter_field(tof_ikeda_carpenter, "rise_alpha_0", &edi::PeakBase::rise_alpha_0);
    def_view_parameter_field(tof_ikeda_carpenter, "rise_alpha_1", &edi::PeakBase::rise_alpha_1);
    def_view_parameter_field(tof_ikeda_carpenter, "decay_beta_0", &edi::PeakBase::decay_beta_0);
    // kappa is the fourth slot while the profile is Ikeda-Carpenter and absent otherwise, so it can be neither
    // cleared on that profile nor set through a view kept from before a switch away.
    tof_ikeda_carpenter.def_prop_rw(
        "storage_kappa",
        [](edi::views::TofIkedaCarpenter& self) -> edi::Parameter* {
            edi::OptionalParameter& field = self.storage().storage_kappa;
            if (!field) {
                return nullptr;
            }
            field->category.point_at(self.storage().row);
            held_by_experiment(self, *field);
            return &*field;
        },
        [](edi::views::TofIkedaCarpenter& self, std::optional<ParameterOrNumber> incoming) {
            refuse_detached(self.storage().row.detached(), "storage_kappa");
            if (edi::effective_peak_type_view(*self.experiment) != "tof_ikeda_carpenter") {
                throw nb::attribute_error(
                    "storage_kappa: the peak type is no longer tof_ikeda_carpenter; read experiment.instrument_profile again");
            }
            if (!incoming) {
                throw nb::value_error("storage_kappa: an Ikeda-Carpenter profile always has kappa; set a value");
            }
            assign_optional_parameter_slot(self.storage().storage_kappa, self.storage().row, std::move(incoming),
                                           edi::spec::peak_storage_kappa, "storage_kappa");
        },
        nb::rv_policy::reference_internal);
    for (const auto& [name, member] :
         {std::pair{"broad_gauss_sigma_0", &edi::PeakBase::broad_gauss_sigma_0},
          std::pair{"broad_gauss_sigma_1", &edi::PeakBase::broad_gauss_sigma_1},
          std::pair{"broad_gauss_sigma_2", &edi::PeakBase::broad_gauss_sigma_2},
          std::pair{"broad_lorentz_gamma_0", &edi::PeakBase::broad_lorentz_gamma_0},
          std::pair{"broad_lorentz_gamma_1", &edi::PeakBase::broad_lorentz_gamma_1},
          std::pair{"broad_lorentz_gamma_2", &edi::PeakBase::broad_lorentz_gamma_2}}) {
        def_view_parameter_field(tof_ikeda_carpenter, name, member);
    }

    // The instrument category: the d<->TOF calibration + bank take-off angle, CW pair
    // presence-tracked.
    nb::class_<edi::views::InstrumentNode> instrument(m, "InstrumentBase");
    instrument.def("__setattr__", renewing_setattr<edi::views::InstrumentNode>({}, renew_storage), nb::arg("name"), nb::arg("value").none());
    // ADR-0054: the instrument's and its facility's names, `?` when unknown.
    instrument.def_prop_rw(
        "name",
        [](const edi::views::InstrumentNode& self) {
            return self.storage().name.empty() ? std::string("?") : self.storage().name;
        },
        [](edi::views::InstrumentNode& self, const std::string& value) { self.storage().name = value; });
    instrument.def_prop_rw(
        "facility",
        [](const edi::views::InstrumentNode& self) {
            return self.storage().facility.empty() ? std::string("?") : self.storage().facility;
        },
        [](edi::views::InstrumentNode& self, const std::string& value) { self.storage().facility = value; });

    static_cast<void>(nb::class_<edi::views::CwlInstrumentBase, edi::views::InstrumentNode>(m, "CwlInstrumentBase"));
    static_cast<void>(nb::class_<edi::views::CwlPdInstrumentBase, edi::views::CwlInstrumentBase>(
        m, "CwlPdInstrumentBase"));

    nb::class_<edi::views::TofPdInstrument, edi::views::InstrumentNode> tof_pd_instrument(
        m, "TofPdInstrument");
    tof_pd_instrument.def(nb::init<edi::ExperimentBase*>(), "experiment"_a, nb::keep_alive<1, 2>());
    def_view_parameter_field(tof_pd_instrument, "setup_twotheta_bank",
                             &edi::InstrumentBase::setup_twotheta_bank);
    def_view_parameter_field(tof_pd_instrument, "calib_d_to_tof_offset",
                             &edi::InstrumentBase::calib_d_to_tof_offset);
    def_view_parameter_field(tof_pd_instrument, "calib_d_to_tof_linear",
                             &edi::InstrumentBase::calib_d_to_tof_linear);
    def_view_parameter_field(tof_pd_instrument, "calib_d_to_tof_quadratic",
                             &edi::InstrumentBase::calib_d_to_tof_quadratic);
    def_view_parameter_field(tof_pd_instrument, "calib_d_to_tof_reciprocal",
                             &edi::InstrumentBase::calib_d_to_tof_reciprocal);

    nb::class_<edi::views::CwlPdNeutronInstrument, edi::views::CwlPdInstrumentBase>
        cwl_pd_neutron_instrument(m, "CwlPdNeutronInstrument");
    cwl_pd_neutron_instrument.def(nb::init<edi::ExperimentBase*>(), "experiment"_a, nb::keep_alive<1, 2>());
    def_view_optional_parameter_field(cwl_pd_neutron_instrument, "setup_wavelength",
                                      &edi::InstrumentBase::setup_wavelength,
                                      edi::spec::instrument_wavelength);
    def_view_optional_parameter_field(cwl_pd_neutron_instrument, "calib_twotheta_offset",
                                      &edi::InstrumentBase::calib_twotheta_offset,
                                      edi::spec::instrument_twotheta_offset);
    def_view_optional_parameter_field(cwl_pd_neutron_instrument, "calib_sample_displacement",
                                      &edi::InstrumentBase::calib_sample_displacement,
                                      edi::spec::instrument_sample_displacement);
    def_view_optional_parameter_field(cwl_pd_neutron_instrument, "calib_sample_transparency",
                                      &edi::InstrumentBase::calib_sample_transparency,
                                      edi::spec::instrument_sample_transparency);

    // The CW X-ray instrument — the same CW slots as the neutron one; adds the monochromator
    // polarization pair, X-ray only.
    nb::class_<edi::views::CwlPdXrayInstrument, edi::views::CwlPdInstrumentBase>
        cwl_pd_xray_instrument(m, "CwlPdXrayInstrument");
    cwl_pd_xray_instrument.def(nb::init<edi::ExperimentBase*>(), "experiment"_a, nb::keep_alive<1, 2>());
    def_view_optional_parameter_field(cwl_pd_xray_instrument, "setup_wavelength",
                                      &edi::InstrumentBase::setup_wavelength,
                                      edi::spec::instrument_wavelength);
    def_view_optional_parameter_field(cwl_pd_xray_instrument, "calib_twotheta_offset",
                                      &edi::InstrumentBase::calib_twotheta_offset,
                                      edi::spec::instrument_twotheta_offset);
    def_view_optional_parameter_field(cwl_pd_xray_instrument, "calib_sample_displacement",
                                      &edi::InstrumentBase::calib_sample_displacement,
                                      edi::spec::instrument_sample_displacement);
    def_view_optional_parameter_field(cwl_pd_xray_instrument, "calib_sample_transparency",
                                      &edi::InstrumentBase::calib_sample_transparency,
                                      edi::spec::instrument_sample_transparency);
    def_view_optional_parameter_field(cwl_pd_xray_instrument, "setup_polarization_coefficient",
                                      &edi::InstrumentBase::setup_polarization_coefficient,
                                      edi::spec::instrument_polarization_coefficient);
    def_view_optional_parameter_field(cwl_pd_xray_instrument, "setup_monochromator_twotheta",
                                      &edi::InstrumentBase::setup_monochromator_twotheta,
                                      edi::spec::instrument_monochromator_twotheta);
    def_view_optional_parameter_field(cwl_pd_xray_instrument, "setup_wavelength_2",
                                      &edi::InstrumentBase::setup_wavelength_2,
                                      edi::spec::instrument_wavelength_2);
    def_view_optional_parameter_field(cwl_pd_xray_instrument, "setup_wavelength_2_to_1_ratio",
                                      &edi::InstrumentBase::setup_wavelength_2_to_1_ratio,
                                      edi::spec::instrument_wavelength_2_to_1_ratio);

    // One linked structure (phase): the structure it names, its scale and whether it takes part.
    nb::class_<edi::LinkedStructure> linked_structure(m, "LinkedStructure");
    linked_structure.def("__setattr__", renewing_setattr<edi::LinkedStructure>({}, renew_epoch), nb::arg("name"), nb::arg("value").none());
    linked_structure.def(nb::new_([]() { return std::make_shared<edi::LinkedStructure>(); }))
        // ADR-0016: assigning is a rename the owning experiment admits.
        .def_prop_rw(
            "structure_id", [](const edi::LinkedStructure& self) { return self.structure_id.value(); },
            [](edi::LinkedStructure& self, std::string value) {
                // Within a project the old phase's size and strain go (edi::retarget_phase).
                const edi::detail::Membership* membership = self.row.record();
                const edi::detail::KeyedBase* owner = membership != nullptr ? membership->owner : nullptr;
                edi::Project* project = owner != nullptr ? owner->host() : nullptr;
                if (project != nullptr) {
                    for (const auto& experiment : project->experiments) {
                        if (static_cast<const edi::detail::KeyedBase*>(&experiment->linked_structures) == owner) {
                            edi::retarget_phase(*project, *experiment, self, value);
                            return;
                        }
                    }
                }
                self.structure_id = std::move(value);
            })
        .def_prop_rw(
            "enabled", [](const edi::LinkedStructure& self) { return self.enabled.get(); },
            [](edi::LinkedStructure& self, bool value) { self.enabled = value; },
            "Whether the phase takes part: a disabled link is kept and saved, but neither calculated "
            "nor fitted.")
        .def_prop_rw(
            "magnetic_d_min_mode", [](const edi::LinkedStructure& self) { return self.magnetic_d_min_mode.value(); },
            [](edi::LinkedStructure& self, const std::string& mode) {
                if (mode != "auto" && mode != "manual" && mode != "full") {
                    throw nb::value_error(
                        ("magnetic_d_min_mode is '" + mode + "', expected auto, manual or full").c_str());
                }
                if (mode != "auto") {
                    if (const auto why = edi::magnetic_d_limit_refusal(self)) throw nb::value_error(why->c_str());
                }
                if (mode == "manual" && !self.magnetic_d_min.get()) {
                    // Start from the derived d, else the smallest measured d.
                    const std::optional<double> start = edi::manual_start_d(self);
                    if (!start) {
                        throw nb::value_error("magnetic_d_min_mode 'manual' needs magnetic_d_min: nothing is derived "
                                              "and no pattern is measured to start from");
                    }
                    self.magnetic_d_min = start;
                }
                self.magnetic_d_min_mode = mode;
            },
            "How the lower d of the phase's magnetic reflections is set: 'auto' derives it from the "
            "magnetic form factors, 'manual' takes magnetic_d_min, as FullProf's DLIM, 'full' calculates every "
            "magnetic reflection. Manual starts from the derived d, or the smallest measured d when nothing is "
            "derived. Powder patterns only: a single crystal refuses any mode but 'auto'.")
        .def_prop_rw(
            "magnetic_d_min", [](const edi::LinkedStructure& self) { return edi::magnetic_d_min_in_use(self); },
            [](edi::LinkedStructure& self, std::optional<double> d) {
                if (d && (!std::isfinite(*d) || *d <= 0.0)) {
                    throw nb::value_error("magnetic_d_min must be a positive d in Å");
                }
                if (d) {
                    if (const auto why = edi::magnetic_d_limit_refusal(self)) throw nb::value_error(why->c_str());
                }
                self.magnetic_d_min = d;
                self.magnetic_d_min_mode = std::string(d ? "manual" : "auto");
            },
            nb::arg("value").none(),
            "The lower d (Å) of the phase's magnetic reflections in use: derived when the mode is "
            "'auto', typed when 'manual'; None when the mode is 'full' and, on auto, for a structure without moments "
            "or when nothing is left out. Setting a number makes the mode manual, None makes it auto.");
    def_parameter_field(linked_structure, "scale", &edi::LinkedStructure::scale);
    // A time-of-flight phase's Sabine extinction; 0 and fixed is none.
    def_parameter_field(linked_structure, "extinction", &edi::LinkedStructure::extinction);
    linked_structure.def_prop_ro(
        "magnetic_reflections",
        [](const edi::LinkedStructure& self) -> std::optional<std::size_t> {
            const std::optional<edi::MagneticReflectionCount> count = edi::magnetic_reflection_count(self);
            return count ? std::optional<std::size_t>(count->kept) : std::nullopt;
        },
        "How many reflections the phase's calculated pattern paints on an included point with a magnetic part, "
        "with the mode and d in use; for a Le Bail or Pawley phase every reflection it paints. 0 for a disabled "
        "phase; None without moments or a measured powder pattern.");
    linked_structure.def_prop_ro(
        "weight_fraction", [](const edi::LinkedStructure& self) { return edi::weight_fraction(self); },
        "The phase's Hill-Howard weight fraction in its experiment and its uncertainty, derived from the "
        "current model; None when it takes no part or belongs to no project.");
    nb::class_<edi::DerivedQuantity>(m, "DerivedQuantity", "A derived value and its s.u., read-only.")
        .def_ro("value", &edi::DerivedQuantity::value, "The derived value.")
        .def_prop_ro("uncertainty", [](const edi::DerivedQuantity& self) { return self.uncertainty.number(); },
                     "Its standard uncertainty, or None when it has none or it is unknown.")
        .def_prop_ro("uncertainty_state", [](const edi::DerivedQuantity& self) { return named_state(self.uncertainty); },
                     "The uncertainty with its state, as a parameter's `uncertainty_state` gives it.");
    nb::class_<edi::SphericalMoment>(m, "SphericalMoment", "A moment's spherical form, read-only.")
        .def_ro("modulus", &edi::SphericalMoment::modulus, "The moment's size, in uB.")
        .def_ro("polar", &edi::SphericalMoment::polar, "Its angle from +z (along c*), in degrees.")
        .def_ro("azimuth", &edi::SphericalMoment::azimuthal, "Its angle about z from +x (along a), in degrees.");
    nb::class_<ExtractedIntensityRow>(m, "ExtractedIntensity",
                                      "One extracted intensity of a Le Bail or Pawley structure, read-only.")
        .def_ro("structure_id", &ExtractedIntensityRow::structure_id, "The structure it belongs to.")
        .def_ro("index_h", &ExtractedIntensityRow::index_h, "The h index of its reflection's Laue orbit.")
        .def_ro("index_k", &ExtractedIntensityRow::index_k, "The k index of its reflection's Laue orbit.")
        .def_ro("index_l", &ExtractedIntensityRow::index_l, "The l index of its reflection's Laue orbit.")
        .def_ro("f_squared", &ExtractedIntensityRow::f_squared, "Its |F|², in the units of F² calc.")
        .def_ro("f_squared_su", &ExtractedIntensityRow::f_squared_su,
                "Its standard uncertainty (a fitted Pawley value), or None.");
    // A time-of-flight special reflection: its orbit is fixed, its three terms are parameters.
    nb::class_<edi::SpecialReflection> special_reflection(
        m, "SpecialReflection", "One time-of-flight reflection with its own width and position additions.");
    special_reflection
        .def_prop_ro(
            "structure_id", [](const edi::SpecialReflection& self) { return self.structure_id.value(); },
            "The structure it belongs to.")
        .def_prop_ro(
            "index_h", [](const edi::SpecialReflection& self) { return self.index_h.get(); }, "Its h index.")
        .def_prop_ro(
            "index_k", [](const edi::SpecialReflection& self) { return self.index_k.get(); }, "Its k index.")
        .def_prop_ro(
            "index_l", [](const edi::SpecialReflection& self) { return self.index_l.get(); }, "Its l index.");
    def_parameter_field(special_reflection, "broad_gauss_sigma_0", &edi::SpecialReflection::broad_gauss_sigma_0);
    def_parameter_field(special_reflection, "broad_lorentz_gamma_0", &edi::SpecialReflection::broad_lorentz_gamma_0);
    def_parameter_field(special_reflection, "calib_d_to_tof_offset", &edi::SpecialReflection::calib_d_to_tof_offset);
    nb::class_<edi::WeightFraction>(m, "WeightFraction", "A derived weight fraction, read-only.")
        .def_ro("value", &edi::WeightFraction::value, "The weight fraction, 0 to 1.")
        .def_prop_ro("uncertainty", [](const edi::WeightFraction& self) { return self.uncertainty.number(); },
                     "Its standard uncertainty, or None when it has none or it is unknown.")
        .def_prop_ro("uncertainty_state", [](const edi::WeightFraction& self) { return named_state(self.uncertainty); },
                     "The uncertainty with its state, as a parameter's `uncertainty_state` gives it.");

    // The experiment's linked structures (phases), keyed by structure_id (R15).
    nb::class_<edi::views::LinkedStructuresView> linked_structures_view(
        m, "LinkedStructures",
        "Live keyed collection of an experiment's linked structures (key: structure_id).");
    nb::class_<edi::views::LinkedStructuresIter> linked_structures_iter(m, "_LinkedStructuresIterator");
    def_keyed_collection<edi::views::LinkedStructuresView, edi::views::LinkedStructuresIter, edi::LinkedStructure>(
        linked_structures_view, linked_structures_iter);
    linked_structures_view.def(
        "create",
        [](edi::views::LinkedStructuresView& self, const nb::kwargs& kwargs) {
            // Upstream CategoryCollection.create, as AtomSites.create.
            auto built = std::make_shared<edi::LinkedStructure>();
            nb::object obj = nb::cast(built);
            for (auto kv : kwargs) {
                nb::setattr(obj, kv.first, kv.second);
            }
            const std::string key = built->structure_id;
            // Through the membership transaction, as add: a new phase joins the project's shared groups.
            change_collection_membership(self, [&](edi::views::LinkedStructuresView& target, auto) {
                target.set_item(key, built);
            });
        },
        "Link a structure from keyword attributes (structure_id, scale, enabled) and add it.");

    // The absorption category, presence-tracked; ABSCOR1 keeps FullProf's spelling (parity doc).
    nb::class_<edi::views::AbsorptionNode> absorption(m, "AbsorptionBase");
    absorption.def("__setattr__", renewing_setattr<edi::views::AbsorptionNode>({}, renew_storage), nb::arg("name"), nb::arg("value").none());
    absorption.def_prop_rw(
        "type", [](edi::views::AbsorptionNode& self) { return self.storage().type; },
        [](edi::views::AbsorptionNode& self, const std::optional<std::string>& value) {
            // Review-8 F4: mutation goes through the ruled family contract — none clears the
            // family body, a typed token initialises it, anything else refuses. None spells
            // the loader's absent-means-none state. The vocabulary is beam-scoped exactly as
            // at the loader — a CW experiment spells none/cylinder-hewat/ cylinder-lobanov
            // (the mu_r body); a TOF one none/cylinder (ABSCOR1), with the
            // "cylinder-hewat" inventory token mapping to its TOF file token. The rule is
            // edi::select_absorption's, on crysta's own
            // vocabulary (the adapter asks it); nothing is listed or mapped here.
            edi::select_absorption(*self.experiment, value.value_or("none"));
        });

    nb::class_<edi::views::CylinderHewatAbsorption, edi::views::AbsorptionNode>
        cylinder_hewat_absorption(m, "CylinderHewatAbsorption");
    cylinder_hewat_absorption.def(nb::init<edi::ExperimentBase*>(), "experiment"_a, nb::keep_alive<1, 2>());
    def_view_optional_parameter_field(cylinder_hewat_absorption, "abscor1",
                                      &edi::AbsorptionBase::abscor1,
                                      edi::spec::absorption_abscor1);
    // The CW face of the same lens — muR = mu * R (cylinder radius) at the reflection's
    // Bragg theta, beside the TOF ABSCOR1 on the one cylinder-Hewat node (crysta's D9/R46
    // shape); each member resolves against the experiment's own family block.
    def_view_optional_parameter_field(cylinder_hewat_absorption, "mu_r",
                                      &edi::AbsorptionBase::mu_r,
                                      edi::spec::absorption_mu_r);

    // The Lobanov concrete is bound and registry-seeded so the getter can return a loaded
    // built-in and the factory can enumerate and construct it — but it is NOT re-exported in
    // edi.__all__: crysta demonstrates the shape (internal-but-correct until a follow-up
    // declares the public pair in both products).
    nb::class_<edi::views::CylinderLobanovAbsorption, edi::views::AbsorptionNode>
        cylinder_lobanov_absorption(m, "CylinderLobanovAbsorption");
    cylinder_lobanov_absorption.def(nb::init<edi::ExperimentBase*>(), "experiment"_a,
                                    nb::keep_alive<1, 2>());
    def_view_optional_parameter_field(cylinder_lobanov_absorption, "mu_r",
                                      &edi::AbsorptionBase::mu_r,
                                      edi::spec::absorption_mu_r);

    nb::class_<edi::views::NoAbsorption, edi::views::AbsorptionNode>(m, "NoAbsorption")
        .def(nb::init<edi::ExperimentBase*>(), "experiment"_a, nb::keep_alive<1, 2>());

    // The surface roughness of a flat specimen in reflection: one class per model.
    nb::class_<edi::views::SurfaceRoughnessNode> surface_roughness(m, "SurfaceRoughnessBase");
    surface_roughness.def("__setattr__", renewing_setattr<edi::views::SurfaceRoughnessNode>({}, renew_storage), nb::arg("name"), nb::arg("value").none());
    nb::class_<edi::views::NoSurfaceRoughness, edi::views::SurfaceRoughnessNode>(m, "NoSurfaceRoughness",
                                                                                 "No surface roughness correction.")
        .def(nb::init<edi::ExperimentBase*>(), "experiment"_a, nb::keep_alive<1, 2>());
    nb::class_<edi::views::SuorttiSurfaceRoughness, edi::views::SurfaceRoughnessNode> suortti_roughness(
        m, "SuorttiSurfaceRoughness",
        "Suortti's loss of intensity at low angles from a rough flat specimen in symmetric reflection, "
        "S = [a + (1 - a) exp(-b/s)] / [a + (1 - a) exp(-b)] with s = sin(theta). There is no loss at b = 0, where a "
        "is not measured, or at a = 1, where b is not measured. At a = 0 there is a loss and b is still measured.");
    suortti_roughness.def(nb::init<edi::ExperimentBase*>(), "experiment"_a, nb::keep_alive<1, 2>());
    def_view_optional_parameter_field(suortti_roughness, "suortti_a", &edi::SurfaceRoughnessBase::suortti_a,
                                      edi::spec::surface_roughness_suortti_a);
    def_view_optional_parameter_field(suortti_roughness, "suortti_b", &edi::SurfaceRoughnessBase::suortti_b,
                                      edi::spec::surface_roughness_suortti_b);
    nb::class_<edi::views::PitschkeSurfaceRoughness, edi::views::SurfaceRoughnessNode> pitschke_roughness(
        m, "PitschkeSurfaceRoughness",
        "The loss of intensity at low angles by Pitschke, Hermann and Mattern, for a rough flat specimen in "
        "symmetric reflection, S = [1 - (a/s)(1 - b/s)] / [1 - a(1 - b)] with s = sin(theta). There is no loss at a = 0: "
        "where a cannot be told from 0, b describes nothing, however small its uncertainty.");
    pitschke_roughness.def(nb::init<edi::ExperimentBase*>(), "experiment"_a, nb::keep_alive<1, 2>());
    def_view_optional_parameter_field(pitschke_roughness, "pitschke_a", &edi::SurfaceRoughnessBase::pitschke_a,
                                      edi::spec::surface_roughness_pitschke_a);
    def_view_optional_parameter_field(pitschke_roughness, "pitschke_b", &edi::SurfaceRoughnessBase::pitschke_b,
                                      edi::spec::surface_roughness_pitschke_b);

    // A single crystal's isotropic Becker-Coppens extinction: its type, mosaic distribution, domain
    // radius, mosaic spread and crystal radius; a type's setter keeps that type's items alone (edi ADR-0049).
    nb::class_<edi::views::ExtinctionNode> extinction(m, "BeckerCoppensExtinction");
    extinction.def("__setattr__", renewing_setattr<edi::views::ExtinctionNode>({}, [](edi::views::ExtinctionNode&) {}),
                   nb::arg("name"), nb::arg("value").none());
    extinction.def_prop_rw(
        "type", [](edi::views::ExtinctionNode& self) { return self.storage().type.value_or("none"); },
        [](edi::views::ExtinctionNode& self, const std::string& token) {
            edi::select_extinction(*self.experiment, token);
        });
    extinction.def_prop_rw(
        "mosaic_distribution",
        [](edi::views::ExtinctionNode& self) { return self.storage().mosaic_distribution; },
        [](edi::views::ExtinctionNode& self, const std::string& token) {
            edi::select_mosaic_distribution(*self.experiment, token);
        });
    def_view_optional_parameter_field(extinction, "domain_radius", &edi::ExtinctionBase::domain_radius,
                                      edi::spec::extinction_domain_radius);
    def_view_optional_parameter_field(extinction, "mosaic_spread", &edi::ExtinctionBase::mosaic_spread,
                                      edi::spec::extinction_mosaic_spread);
    def_view_optional_parameter_field(extinction, "crystal_radius", &edi::ExtinctionBase::crystal_radius,
                                      edi::spec::extinction_crystal_radius);
    def_view_optional_parameter_field(extinction, "coefficient", &edi::ExtinctionBase::coefficient,
                                      edi::spec::extinction_coefficient);
    def_view_optional_parameter_field(extinction, "coefficient_11", &edi::ExtinctionBase::coefficient_11,
                                      edi::spec::extinction_coefficient_11);
    def_view_optional_parameter_field(extinction, "coefficient_22", &edi::ExtinctionBase::coefficient_22,
                                      edi::spec::extinction_coefficient_22);
    def_view_optional_parameter_field(extinction, "coefficient_33", &edi::ExtinctionBase::coefficient_33,
                                      edi::spec::extinction_coefficient_33);
    def_view_optional_parameter_field(extinction, "coefficient_12", &edi::ExtinctionBase::coefficient_12,
                                      edi::spec::extinction_coefficient_12);
    def_view_optional_parameter_field(extinction, "coefficient_13", &edi::ExtinctionBase::coefficient_13,
                                      edi::spec::extinction_coefficient_13);
    def_view_optional_parameter_field(extinction, "coefficient_23", &edi::ExtinctionBase::coefficient_23,
                                      edi::spec::extinction_coefficient_23);

    def_parameters(peak_profile);
    def_parameters(peak);
    def_parameters(instrument);
    def_parameters(linked_structure);
    def_parameters(absorption);
    def_parameters(surface_roughness);

    nb::class_<edi::ExperimentBase> experiment(m, "ExperimentBase");
    experiment.def("__setattr__", renewing_setattr<edi::ExperimentBase>({"dataset_weight"}, renew_epoch), nb::arg("name"), nb::arg("value").none());
    def_parameter_walks(experiment);
    experiment
        .def_prop_rw(  // A rename the owning project admits
            "name", [](const edi::ExperimentBase& self) { return self.name.value(); },
            [](edi::ExperimentBase& self, std::string value) { self.name = std::move(value); })
        .def_prop_rw(
            "experiment_type",
            [](edi::ExperimentBase& self) { return TypeNode{&self, {}}; },
            [](edi::ExperimentBase& self, const TypeNode& incoming) {
                const auto& from = incoming.storage();
                auto& current = self.experiment_type;
                if (edi::has_instrument_calibration(self) &&
                    (from.sample_form != current.sample_form || from.beam_mode != current.beam_mode ||
                     from.radiation_probe != current.radiation_probe || from.scattering_type != current.scattering_type)) {
                    throw std::invalid_argument(edi::experiment_type_refusal(self));
                }
                current = from;
                renew_epoch(current);
            },
            nb::for_getter(nb::keep_alive<0, 1>()))
        .def_prop_rw(
            "linked_structure",
            [](edi::ExperimentBase& self) {
                self.linked_structure();  // refuses a bank of no or several links
                return self.linked_structures.front();
            },
            [](edi::ExperimentBase& self, const edi::LinkedStructure& value) {
                // The single-phase shortcut: the one link takes the value's fields. Another structure is a new phase,
                // so in a project it is swapped through the membership transaction, as a delete and create would be.
                edi::LinkedStructure& only = self.linked_structure();
                if (edi::datablock_key(only.structure_id.value(), "structure") !=
                    edi::datablock_key(value.structure_id.value(), "structure")) {
                    edi::views::LinkedStructuresView view{&self, &edi::ExperimentBase::linked_structures,
                                                          &edi::LinkedStructure::structure_id};
                    change_collection_membership(view, [&](edi::views::LinkedStructuresView& target, auto) {
                        auto link = std::make_shared<edi::LinkedStructure>(value);
                        target.owner->linked_structures.assign({link});
                    });
                    return;
                }
                only.scale = value.scale;
                only.enabled = value.enabled.get();
            },
            "The one linked structure (the single-phase shortcut); refused when the experiment links several.")
        .def_prop_ro(
            "linked_structures",
            [](edi::ExperimentBase& self) {
                return edi::views::LinkedStructuresView{&self, &edi::ExperimentBase::linked_structures,
                                                        &edi::LinkedStructure::structure_id};
            },
            nb::keep_alive<0, 1>(), "The linked structures (phases), keyed by structure_id.")
        .def_rw("dataset_weight", &edi::ExperimentBase::dataset_weight)
        // The intensities a Le Bail or Pawley fit holds, a copy of each row (edi ADR-0114).
        .def_prop_ro(
            "extracted_intensities",
            [](const edi::ExperimentBase& self) {
                std::vector<ExtractedIntensityRow> rows;
                rows.reserve(self.extracted_intensities.size());
                for (const auto& row : self.extracted_intensities) {
                    rows.push_back({row->structure_id.value(), row->index_h.get(), row->index_k.get(),
                                    row->index_l.get(), row->f_squared.value.get(), row->f_squared.uncertainty.get().number()});
                }
                return rows;
            },
            "The intensities a Le Bail or Pawley fit holds, one row per structure and Laue orbit, read-only.");
    experiment
        .def_prop_ro(
            "special_reflections",
            [](edi::ExperimentBase& self) {
                std::vector<edi::SpecialReflection*> rows;
                for (const auto& row : self.special_reflections) {
                    rows.push_back(row.get());
                }
                return rows;
            },
            nb::rv_policy::reference_internal,
            "The time-of-flight special reflections, each with its own width and position additions.");
    // The scattering tables (`_scattering_source`), as the app's Experiment page chooses them: each
    // reads the table the calculation uses, None when the item is of the other probe; setting None
    // goes back to the default.
    struct ScatteringSourceAttribute {
        const char* name;
        edi::ScatteringSourceItem item;
        const char* doc;
    };
    for (const ScatteringSourceAttribute& source : {
             ScatteringSourceAttribute{"neutron_scattering_length", edi::ScatteringSourceItem::NEUTRON_SCATTERING_LENGTH,
                                       "The neutron scattering lengths: rauch2003ext (the default) or sears1992; "
                                       "None on an X-ray experiment."},
             ScatteringSourceAttribute{"xray_form_factor", edi::ScatteringSourceItem::XRAY_FORM_FACTOR,
                                       "The X-ray form factors: wk1995 (the default) or it1992; None on a neutron "
                                       "experiment."},
             ScatteringSourceAttribute{"xray_dispersion", edi::ScatteringSourceItem::XRAY_DISPERSION,
                                       "The X-ray anomalous dispersion: cromer-liberman (the default), sasaki1989, "
                                       "it1992 or none; None on a neutron experiment."}}) {
        const edi::ScatteringSourceItem item = source.item;
        experiment.def_prop_rw(
            source.name,
            [item](const edi::ExperimentBase& self) -> std::optional<std::string> {
                const auto applies = edi::scattering_source_items(self.experiment_type.effective_radiation_probe());
                if (std::find(applies.begin(), applies.end(), item) == applies.end()) {
                    return std::nullopt;
                }
                const std::optional<std::string>& field =
                    item == edi::ScatteringSourceItem::XRAY_FORM_FACTOR  ? self.xray_form_factor
                    : item == edi::ScatteringSourceItem::XRAY_DISPERSION ? self.xray_dispersion
                                                                         : self.neutron_scattering_length;
                return field ? *field : edi::supported_scattering_sources(item).front();
            },
            [item](edi::ExperimentBase& self, const std::optional<std::string>& token) {
                edi::select_scattering_source(self, item, token.value_or(std::string{}));
            },
            nb::arg("value").none(), source.doc);
    }

    // The abstract intermediates: the powder base homes the pd-shared members exactly where upstream
    // places them; the single-crystal base exists and refuses construction until its physics arrives.
    nb::class_<edi::PdExperimentBase, edi::ExperimentBase> pd_experiment_base(
        m, "PdExperimentBase");
    pd_experiment_base
        .def_prop_ro(
            "peak_profile",
            [](edi::ExperimentBase& self) { return edi::views::PeakProfileNode{&self}; },
            nb::keep_alive<0, 1>())
        .def_prop_ro(
            "instrument_profile",
            [](edi::ExperimentBase& self) -> nb::object {
                nb::object cls = registry_lookup(*g_peak_registry, peak_token_of(self));
                return cls(nb::cast(&self, nb::rv_policy::reference));
            },
            nb::keep_alive<0, 1>())
        .def_prop_rw(
            "data",
            [](nb::handle self_object) -> nb::object {
                edi::ExperimentBase& self = nb::cast<edi::ExperimentBase&>(self_object);
                if (!self.data) {
                    return nb::none();
                }
                // The leaf matching the engaged axis, as a copy. Its computed columns only while
                // they describe the experiment as it is now; and linked to this experiment's node,
                // so a write through it reaches the node, as diffraction-lib's live category does
                // (PdDataBase::write_column). The object keeps the experiment alive, so the link
                // never dangles.
                edi::PdDataBase node = *self.data;
                if (!self.computed_current()) {
                    node.clear_computed();
                }
                const bool cwl = node.two_theta.has_value();
                nb::object out = cwl ? nb::cast(edi::PdCwlData(std::move(node)))
                                     : nb::cast(edi::PdTofData(std::move(node)));
                nb::cast<edi::PdDataBase&>(out).source.link(self, self.data->epoch.value());
                return out;
            },
            [](edi::ExperimentBase& self, std::optional<edi::PdDataBase> incoming) {
                self.replace_powder_data(std::move(incoming));
            },
            nb::for_getter(nb::keep_alive<0, 1>()))
        // ADR-0129: each reflection's apparent sizes and strain, of one structure or all: its structure, hkl
        // and d, LVol and LArea (nm), FullProf's apparent size 1/β_V (Å) and the apparent strain (a fraction). Read from
        // `refln`, so it calculates first when needed; NaN where a phase models no size or strain.
        .def(
            "apparent_sizes",
            [](nb::handle self_object, std::optional<std::string> structure_id) -> nb::dict {
                const edi::ExperimentBase& self = nb::cast<const edi::ExperimentBase&>(self_object);
                if (self.reflections) {
                    throw std::invalid_argument("apparent sizes are a powder experiment's; '" + self.name +
                                                "' is a single crystal");
                }
                nb::module_ np = nb::module_::import_("numpy");
                nb::object refln = self_object.attr("refln");
                nb::object ids = np.attr("asarray")(refln.attr("structure_id"));
                const std::size_t count = nb::len(ids);
                const auto column = [&](const char* name) -> nb::object {
                    nb::object values = np.attr("asarray")(refln.attr(name), "float64");
                    return nb::len(values) == count ? values : np.attr("full")(count, np.attr("nan"));
                };
                nb::object keep = structure_id ? ids.attr("__eq__")(*structure_id)
                                               : np.attr("ones")(count, "bool");
                nb::object lvol = column("size_lvol");
                nb::dict out;
                out["structure_id"] = ids[keep];
                out["index_h"] = np.attr("asarray")(refln.attr("index_h"))[keep];
                out["index_k"] = np.attr("asarray")(refln.attr("index_k"))[keep];
                out["index_l"] = np.attr("asarray")(refln.attr("index_l"))[keep];
                out["d_spacing"] = column("d_spacing")[keep];
                out["size_lvol"] = lvol[keep];
                out["size_larea"] = column("size_larea")[keep];
                out["apparent_size"] = (lvol * nb::int_(10))[keep];
                out["strain"] = column("strain")[keep];
                // Their s.u. from the held fit's covariance, per structure (ADR-0129).
                std::vector<double> su_lvol(count), su_larea(count), su_apparent(count), su_strain(count);
                const auto h = nb::cast<std::vector<int>>(np.attr("asarray")(refln.attr("index_h"), "int64").attr("tolist")());
                const auto k = nb::cast<std::vector<int>>(np.attr("asarray")(refln.attr("index_k"), "int64").attr("tolist")());
                const auto l = nb::cast<std::vector<int>>(np.attr("asarray")(refln.attr("index_l"), "int64").attr("tolist")());
                const auto names = nb::cast<std::vector<std::string>>(ids.attr("tolist")());
                const auto& links = static_cast<const edi::detail::KeyedBase&>(self.linked_structures);
                const edi::Project* project = links.host();
                std::map<std::string, std::vector<std::size_t>> rows;
                for (std::size_t r = 0; r < count && r < names.size(); ++r) rows[names[r]].push_back(r);
                const double nan = std::numeric_limits<double>::quiet_NaN();
                for (std::size_t r = 0; r < count; ++r) su_lvol[r] = su_larea[r] = su_apparent[r] = su_strain[r] = nan;
                for (const auto& [name, at] : rows) {
                    if (project == nullptr || h.size() != count || k.size() != count || l.size() != count) break;
                    std::vector<std::array<int, 3>> hkl;
                    for (std::size_t r : at) hkl.push_back({h[r], k[r], l[r]});
                    const auto su = edi::apparent_size_uncertainties(*project, self, name, hkl);
                    for (std::size_t i = 0; i < at.size() && i < su.size(); ++i) {
                        su_lvol[at[i]] = su[i][0];
                        su_larea[at[i]] = su[i][1];
                        su_apparent[at[i]] = su[i][0] * 10.;  // apparent_size is LVol in angstrom
                        su_strain[at[i]] = su[i][3];
                    }
                }
                // An nb::object, not the item accessor, which would outlive the array it indexes.
                const auto array = [&](const std::vector<double>& values) -> nb::object {
                    nb::object all = np.attr("asarray")(nb::cast(values), "float64");
                    return all[keep];
                };
                out["size_lvol_su"] = array(su_lvol);
                out["size_larea_su"] = array(su_larea);
                out["apparent_size_su"] = array(su_apparent);
                out["strain_su"] = array(su_strain);
                return out;
            },
            nb::arg("structure_id") = nb::none(),
            "Each reflection's apparent sizes and strain, of one structure or all, with their s.u. from the held fit "
            "(ADR-0129).")
        .def(
            "crystallite",
            [](const edi::ExperimentBase& self, const std::string& structure_id) -> nb::dict {
                // The experiment's project, through its linked structures' collection (as weight_fraction finds it).
                const auto& links = static_cast<const edi::detail::KeyedBase&>(self.linked_structures);
                const edi::Project* project = links.host();
                if (project == nullptr) {
                    throw std::invalid_argument("experiment '" + self.name + "' belongs to no project");
                }
                nb::dict out;
                for (const auto& value : edi::crystallite_values(*project, self, structure_id)) {
                    out[nb::str(value.item.c_str())] =
                        nb::make_tuple(value.value, value.uncertainty.is_known() ? nb::cast(*value.uncertainty) : nb::none());
                }
                return out;
            },
            nb::arg("structure_id"),
            "A shape model's crystallite (ADR-0129): its volume (nm³), equivalent-sphere diameter (nm) and "
            "LVol and LArea along each shape axis (nm), each as (value, s.u.); empty unless the phase has a shape model.")
        // The reflections crysta computed, as the leaf matching the beam mode. The getter itself
        // never calculates; a column read does (live_refln).
        .def_prop_ro("refln",
                     [](nb::handle self_object) -> nb::object {
                         // Linked to this experiment; the getter's keep_alive makes the view
                         // retain its experiment and read it as it is then.
                         edi::ExperimentBase& self = nb::cast<edi::ExperimentBase&>(self_object);
                         // A single crystal's reflections are its measured ones with their F2calc.
                         if (self.reflections) {
                             nb::object view =
                                 self.effective_beam_mode() == edi::BeamModeEnum::CONSTANT_WAVELENGTH
                                     ? nb::cast(edi::views::ScCwlReflnView(&self))
                                     : nb::cast(edi::views::ScTofReflnView(&self));
                             return view;
                         }
                         edi::PowderReflnDataBase rows =
                             self.computed_current() ? self.refln : edi::PowderReflnDataBase{};
                         nb::object out =
                             self.effective_beam_mode() == edi::BeamModeEnum::CONSTANT_WAVELENGTH
                                 ? nb::cast(edi::PowderCwlReflnData(std::move(rows)))
                                 : nb::cast(edi::PowderTofReflnData(std::move(rows)));
                         nb::cast<edi::PowderReflnDataBase&>(out).source.link(self, 0);
                         return out;
                     },
                     nb::keep_alive<0, 1>())
        // The calculation range (diffraction-lib ScDataRange, CwlPdDataRange or TofPdDataRange).
        .def_prop_ro(
            "data_range",
            [](edi::ExperimentBase& self) -> nb::object {
                if (self.reflections) {
                    return nb::cast(edi::views::ScDataRangeNode{&self});
                }
                if (self.effective_beam_mode() == edi::BeamModeEnum::CONSTANT_WAVELENGTH) {
                    return nb::cast(edi::views::CwlPdDataRangeNode{{&self}});
                }
                return nb::cast(edi::views::TofPdDataRangeNode{{&self}});
            },
            nb::keep_alive<0, 1>())
        // A single crystal's extinction; None for a powder.
        .def_prop_ro(
            "extinction",
            [](edi::ExperimentBase& self) -> nb::object {
                if (!self.reflections) {
                    return nb::none();
                }
                return nb::cast(edi::views::ExtinctionNode(&self));
            },
            nb::keep_alive<0, 1>())
        // Immutable tuple out — no mutable copy can exist; the replacement setter stays (ExcludedRegion
        // items are D8's own task). A powder's region is a (start, end) pair on its pattern's axis; a
        // single crystal's is (start, end, axis), the axis 'd_spacing' or 'sin_theta_over_lambda'.
        .def_prop_rw(
            "excluded_regions",
            [](const edi::ExperimentBase& self) {
                nb::list out;
                for (const auto& region : self.excluded_regions) {
                    if (region->axis.value().empty()) {
                        out.append(nb::make_tuple(region->first.get(), region->second.get()));
                    } else {
                        out.append(nb::make_tuple(region->first.get(), region->second.get(),
                                                  region->axis.value()));
                    }
                }
                return nb::tuple(out);
            },
            [](edi::ExperimentBase& self, const std::vector<nb::object>& regions) {
                std::vector<std::shared_ptr<edi::ExcludedRegion>> rows;
                rows.reserve(regions.size());
                for (const nb::object& region : regions) {
                    const nb::tuple item = nb::tuple(region);
                    if (item.size() != 2 && item.size() != 3) {
                        throw std::invalid_argument(
                            "an excluded region is (start, end), or (start, end, axis) on a single crystal");
                    }
                    auto row = std::make_shared<edi::ExcludedRegion>(nb::cast<double>(item[0]),
                                                                     nb::cast<double>(item[1]));
                    const std::string axis = item.size() == 3 ? nb::cast<std::string>(item[2]) : std::string();
                    row->axis = edi::check_excluded_region_axis(self, axis);
                    rows.push_back(std::move(row));
                }
                self.excluded_regions.assign(std::move(rows));
            })
        .def_prop_ro("excluded_region_ids", [](const edi::ExperimentBase& self) {
            nb::list ids;
            for (const auto& region : self.excluded_regions) {
                ids.append(nb::str(region->id.value().c_str()));
            }
            return nb::tuple(ids);
        })
        // ADR-0129: the instrument file and the instrument lock. The format of a file is its suffix's.
        .def(
            "load_instrument_file",
            [](edi::ExperimentBase& self, const std::string& path, const nb::object& bank) {
                const std::string chosen = bank.is_none() ? std::string() : nb::str(bank).c_str();
                edi::load_initial_instrument(self, edi::read_instrument_file(path), chosen);
            },
            "path"_a, "bank"_a = nb::none(),
            "Load and lock the instrument, replacing the one the experiment holds. Use bank to select one bank of a\n"
            "multi-bank file.")
        .def(
            "save_instrument_file",
            [](const edi::ExperimentBase& self, const std::string& path) {
                const std::optional<edi::InstrumentFormat> format = edi::instrument_format_for(path);
                if (!format) throw edi::IoError(path + " is not an instrument file edi writes");
                edi::write_instrument_file(self, path, format->key);
            },
            "path"_a, "Write the instrument part in the format of the file's suffix (.irf, .instprm or .edi).")
        .def_prop_ro(
            "instrument_file",
            [](const edi::ExperimentBase& self) -> std::optional<std::string> {
                if (self.instrument_file_name.empty()) return std::nullopt;
                return self.instrument_file_name;
            },
            "The name of the instrument file the resolution came from, or None.")
        .def_prop_ro(
            "instrument_file_note",
            [](const edi::ExperimentBase& self) -> std::optional<std::string> {
                if (self.instrument_file_note.empty()) return std::nullopt;
                return self.instrument_file_note;
            },
            "What to know about the loaded instrument file, such as a converted asymmetry or widths that include a sample's "
            "broadening, or None.")
        .def_prop_ro(
            "unmeasured_points", &edi::unmeasured_points,
            "How many points of the measured powder data were never measured (an uncertainty of zero beside positive "
            "ones), with the empty bins (no counts, no uncertainty), which the warning of a load does not count. No fit "
            "takes them.")
        .def_prop_ro(
            "unmeasured_regions",
            [](const edi::ExperimentBase& self) {
                nb::list out;
                for (const auto& [start, end] : edi::unmeasured_runs(self)) out.append(nb::make_tuple(start, end));
                return nb::tuple(out);
            },
            "The runs of points the measured powder data mark as never measured (an uncertainty of zero beside "
            "positive ones), as (start, end) pairs. No fit takes them; they are worked out from the data and are "
            "not among excluded_regions, which are the user's own.")
        .def(
            "_included_points",
            [](const edi::ExperimentBase& self) {
                nb::list out;
                for (const edi::PointExclusion& row : edi::point_exclusions(self)) out.append(!row.out());
                return out;
            },
            "Whether a fit takes each row of the powder data.")
        // The regions crysta detects in a measured powder pattern (edi ADR-0126 §4): a
        // constant-wavelength pattern's direct beam, a time-of-flight pattern's unreliable ends, the points that were
        // not measured, as (start, end) rows; excluded_regions.auto_detect() keeps those of measured points.
        .def(
            "_detected_regions",
            [](const edi::ExperimentBase& self, bool measured_only) {
                nb::list out;
                for (const edi::DetectedRegion& found : edi::detect_excluded_regions(self))
                    if (!measured_only || !found.unmeasured) out.append(nb::make_tuple(found.start, found.end));
                return nb::tuple(out);
            },
            nb::arg("measured_only") = false)
        .def(
            "essential_values",
            [](const edi::ExperimentBase& self) {
                nb::list out;
                for (const edi::EssentialValue& value : edi::essential_values(self)) {
                    nb::dict row;
                    row["item"] = value.item;
                    row["label"] = value.label;
                    row["unit"] = value.unit;
                    row["value"] = value.value;
                    row["known"] = value.known;
                    row["present"] = value.present;
                    row["optional"] = value.optional;
                    out.append(row);
                }
                return nb::tuple(out);
            },
            "The values this experiment's type needs that a measured-data file cannot supply (edi ADR-0126): the "
            "wavelength of constant-wavelength data (with the second line and its ratio for X-ray powder data), the "
            "d-to-TOF conversion of time-of-flight powder data (offset, linear DIFC, quadratic DIFA); each a dict of "
            "item, label, unit, value, known (set by the user, a file or a project, so not the start value a new "
            "experiment is built with; a value asked with another is known with it), present (the experiment holds "
            "a value) and optional (may stay empty). The app's load popup asks the ones not known.")
        // A single crystal's reflections left out of the fit by their indices, as (h, k, l) rows; under a
        // merge mode the indices name their equivalents too. Assigning a list of rows replaces them all.
        .def_prop_rw(
            "excluded_reflections",
            [](const edi::ExperimentBase& self) {
                nb::list out;
                for (const auto& row : self.excluded_reflections) {
                    out.append(nb::make_tuple(row->index_h.get(), row->index_k.get(), row->index_l.get()));
                }
                return nb::tuple(out);
            },
            [](edi::ExperimentBase& self, const std::vector<std::tuple<int, int, int>>& rows) {
                if (!self.reflections && !rows.empty()) {
                    throw std::invalid_argument("only a single crystal leaves out reflections by their indices");
                }
                std::vector<std::shared_ptr<edi::ExcludedReflection>> made;
                made.reserve(rows.size());
                for (const auto& [h, k, l] : rows) {
                    made.push_back(std::make_shared<edi::ExcludedReflection>(h, k, l));
                }
                self.excluded_reflections.assign(std::move(made));
            })
        .def_prop_rw(
            "reflns_merge",
            [](const edi::ExperimentBase& self) { return self.reflns_merge; },
            [](edi::ExperimentBase& self, std::optional<std::string> mode) {
                edi::set_reflns_merge(self, std::move(mode));
            },
            "How a single crystal's equivalent reflections are merged: 'none', 'point_group' or 'laue_class'; "
            "None until set (reads as none). A time-of-flight single crystal merges nothing (_reflns.merge).")
        .def_prop_rw(
            "reflns_absences",
            [](const edi::ExperimentBase& self) { return self.reflns_absences; },
            [](edi::ExperimentBase& self, std::optional<std::string> absences) {
                edi::set_reflns_absences(self, std::move(absences));
            },
            "Whether a single crystal's systematic absences are left out of the fit: 'exclude' or 'include'; "
            "None until set (reads as include) (_reflns.absences).");

    static_cast<void>(nb::class_<edi::ScExperimentBase, edi::ExperimentBase>(m, "ScExperimentBase"));

    // The concrete experiment leaf: the loader builds it and Python constructs it — the bases above
    // carry the shared surface, the leaf its own categories.
    nb::class_<edi::BraggPdExperiment, edi::PdExperimentBase>(m, "BraggPdExperiment",
                                                              nb::is_weak_referenceable())
        .def(nb::new_([]() { return std::make_shared<edi::BraggPdExperiment>(); }))
        .def_prop_ro(
            "instrument",
            [](edi::ExperimentBase& self) -> nb::object {
                const bool cw = self.effective_beam_mode() ==
                                edi::BeamModeEnum::CONSTANT_WAVELENGTH;
                const bool xray =
                    self.experiment_type.effective_radiation_probe() == edi::RadiationProbeEnum::XRAY;
                nb::object cls = registry_lookup(
                    *g_instrument_registry,
                    !cw ? "tof-pd" : xray ? "cwl-pd-xray" : "cwl-pd-neutron");
                return cls(nb::cast(&self, nb::rv_policy::reference));
            },
            nb::keep_alive<0, 1>())
        .def_prop_ro(
            "preferred_orientation",
            [](edi::ExperimentBase& self) {
                return edi::views::PrefOrientsView{&self,
                                                   &edi::ExperimentBase::preferred_orientation,
                                                   &edi::PrefOrient::structure_id};
            },
            nb::keep_alive<0, 1>(),
            "The per-structure March-Dollase preferred-orientation rows.")
        .def_prop_ro(
            "microstructure",
            [](edi::ExperimentBase& self) {
                return edi::views::SampleBroadeningView{&self, &edi::ExperimentBase::sample_broadening,
                                                        &edi::SampleBroadening::structure_id};
            },
            nb::keep_alive<0, 1>(), "Each linked structure's size and strain models (ADR-0129).")
        .def_prop_ro(
            "microstructure_shape",
            [](edi::ExperimentBase& self) {
                return edi::views::MicrostructureShapeView{&self, &edi::ExperimentBase::microstructure_shape,
                                                           &edi::MicrostructureShape::structure_id};
            },
            nb::keep_alive<0, 1>(), "The crystallite shape of each structure whose size model is a shape.")
        .def_prop_ro(
            "microstructure_size_coefficients",
            [](edi::ExperimentBase& self) {
                return edi::views::SizeCoefficientsView{&self, &edi::ExperimentBase::size_coefficients,
                                                        &edi::SizeCoefficient::id};
            },
            nb::keep_alive<0, 1>(), "The size models' coefficients, each named by its structure and label.")
        .def_prop_ro(
            "microstructure_strain_coefficients",
            [](edi::ExperimentBase& self) {
                return edi::views::StrainCoefficientsView{&self, &edi::ExperimentBase::strain_coefficients,
                                                          &edi::StrainCoefficient::id};
            },
            nb::keep_alive<0, 1>(), "The strain models' coefficients, each named by its structure and label.")
        .def_prop_ro(
            "absorption",
            [](edi::ExperimentBase& self) -> nb::object {
                const edi::AbsorptionBase& a = self.absorption;
                std::string token =
                    a.type ? *a.type
                           : ((a.abscor1 || a.mu_r) ? std::string("cylinder-hewat")
                                                                 : std::string("none"));
                if (a.type) {
                    // The declared file spelling classifies as its registry token, which is
                    // crysta's mapping.
                    token = edi::absorption_registry_token(self.effective_beam_mode(), token);
                }
                nb::object cls = registry_lookup(*g_absorption_registry, token);
                return cls(nb::cast(&self, nb::rv_policy::reference));
            },
            nb::keep_alive<0, 1>())
        .def_prop_ro(
            "surface_roughness",
            [](edi::ExperimentBase& self) -> nb::object {
                nb::object cls = registry_lookup(*g_surface_roughness_registry,
                                                 self.surface_roughness.type.value_or("none"));
                return cls(nb::cast(&self, nb::rv_policy::reference));
            },
            nb::keep_alive<0, 1>(), "The surface roughness: the class of the declared model.")
        .def_prop_rw(
            "surface_roughness_type",
            [](const edi::ExperimentBase& self) { return self.surface_roughness.type.value_or("none"); },
            [](edi::ExperimentBase& self, const std::string& token) { edi::select_surface_roughness(self, token); },
            "The surface roughness model: none, suortti or pitschke. A model states that the specimen is flat and "
            "measured in symmetric reflection, and is refused for data that cannot be. For neutron data a and b only "
            "describe an angular trend.")
        // Positional live view (R12: id -> list position, not a keyed category); the
        // replacement setter stays the population verb until background plane.
        .def_prop_rw(
            "background",
            [](edi::ExperimentBase& self) { return edi::views::BackgroundView{&self}; },
            [](edi::ExperimentBase& self,
               std::vector<std::shared_ptr<edi::LineSegment>> points) {
                // Points are a line-segment model's rows only.
                if (self.background_type != "line-segment") {
                    throw std::invalid_argument("a " + self.background_type +
                                                " background holds terms, not line-segment points; "
                                                "set background_type first");
                }
                edi::require_background_edit(self);
                self.background.assign(std::move(points));
            },
            nb::keep_alive<0, 1>())
        .def_prop_ro(
            "background_estimate",
            [](edi::ExperimentBase& self) { return edi::views::BackgroundEstimateView{&self}; },
            nb::keep_alive<0, 1>(), "The automatic background estimate settings (`_background_estimate`, ADR-0040).")
        // The declared background model — its selector, its constants and its term rows,
        // the fields the declaration owns.
        .def_prop_rw(
            "background_type", [](const edi::ExperimentBase& self) { return self.background_type; },
            [](edi::ExperimentBase& self, const std::string& token) { set_background_type(self, token); },
            "The declared background model: line-segment, chebyshev or polynomial. Another type removes the points or "
            "terms and sets the Chebyshev domain or the polynomial origin from the measured range.")
        .def_prop_rw(
            "background_origin", [](const edi::ExperimentBase& self) { return self.background_origin; },
            [](edi::ExperimentBase& self, std::optional<double> value) { self.background_origin = value; },
            nb::arg("origin").none(), "The polynomial background's origin (FullProf Bkpos), or None.")
        .def_prop_rw(
            "background_x_min", [](const edi::ExperimentBase& self) { return self.background_x_min; },
            [](edi::ExperimentBase& self, std::optional<double> value) { self.background_x_min = value; },
            nb::arg("x_min").none(), "The lower end of the Chebyshev background's domain, or None.")
        .def_prop_rw(
            "background_x_max", [](const edi::ExperimentBase& self) { return self.background_x_max; },
            [](edi::ExperimentBase& self, std::optional<double> value) { self.background_x_max = value; },
            nb::arg("x_max").none(), "The upper end of the Chebyshev background's domain, or None.")
        .def_prop_rw(
            "background_terms",
            [](edi::ExperimentBase& self) {
                std::vector<std::shared_ptr<edi::PolynomialTerm>> out;
                for (const std::shared_ptr<edi::PolynomialTerm>& term : self.background_terms) {
                    out.push_back(term);
                }
                return out;
            },
            [](edi::ExperimentBase& self, std::vector<std::shared_ptr<edi::PolynomialTerm>> terms) {
                if (self.background_type == "line-segment") {
                    throw std::invalid_argument(
                        "a line-segment background holds points, not terms; set background_type first");
                }
                edi::require_background_edit(self);
                self.background_terms.assign(std::move(terms));
            },
            "The polynomial or Chebyshev background's term rows (order, coef).");

    // The family factories, public and registry-backed: `registry()` lists every selector token with
    // its class (None = reserved); `register()` is the Python extension seam for the view layer (edi's
    // own .edi grammar stays its loader's contract).
    nb::class_<edi::views::PeakFactory>(m, "PeakFactory")
        .def_static("supported_tags", [] { return active_tags(*g_peak_registry); })
        .def_static("default_tag", [] { return "tof_jorgensen"; })
        .def_static(
            "show_supported",
            [] {
                const nb::object print = nb::module_::import_("builtins").attr("print");
                print("Supported peak types");
                for (nb::handle tag : active_tags(*g_peak_registry)) {
                    print("  " + nb::cast<std::string>(nb::str(tag)));
                }
            },
            "Print the supported peak types (diffraction-lib FactoryBase.show_supported — "
            "ruling absorb-ten-26).")
        .def_static(
            "create", &peak_factory_create,
            "tag"_a = "tof_jorgensen", "experiment"_a = nb::none())
        .def_static(
            "create_default_for",
            [](const std::string& value, nb::object experiment) {
                const std::string tag = (value == "constant wavelength" || value == "cwl")
                                            ? "cwl_tch_pseudo_voigt"
                                            : "tof_jorgensen";
                return peak_factory_create(tag, std::move(experiment));
            },
            "value"_a, "experiment"_a = nb::none())
        .def_static("registry", [] { return copy_registry(*g_peak_registry); })
        .def_static(
            "register",
            [](const nb::object& token_or_cls, const nb::object& cls, const std::string& beam_mode) {
                std::string token;
                nb::object klass;
                if (cls.is_none()) {
                    klass = token_or_cls;
                    token = derive_registration_token(klass, '_');
                } else {
                    token = nb::cast<std::string>(token_or_cls);
                    klass = cls;
                }
                (*g_peak_registry)[nb::str(token.c_str())] = klass;
                // seam 20 / I15: the loader's token map is registration-live (crysta parity).
                edi::register_peak_type(token, beam_mode == "constant wavelength"
                                                   ? edi::BeamModeEnum::CONSTANT_WAVELENGTH
                                                   : edi::BeamModeEnum::TIME_OF_FLIGHT);
                return klass;
            },
            "token_or_cls"_a, "cls"_a = nb::none(), nb::kw_only(),
            "beam_mode"_a = "time-of-flight");

    nb::class_<edi::views::InstrumentFactory>(m, "InstrumentFactory")
        .def_static("supported_tags", [] { return active_tags(*g_instrument_registry); })
        .def_static("default_tag", [] { return "tof-pd"; })
        .def_static(
            "create",
            [](const std::string& tag, nb::object experiment) {
                return factory_create(*g_instrument_registry, tag, std::move(experiment));
            },
            "tag"_a = "tof-pd", "experiment"_a = nb::none())
        .def_static(
            "create_default_for",
            [](const std::string& value, nb::object experiment) {
                const bool cw = value == "constant wavelength" || value == "cwl";
                const bool xray = cw && !experiment.is_none() &&
                                  nb::cast<edi::ExperimentBase&>(experiment)
                                          .experiment_type.effective_radiation_probe() ==
                                      edi::RadiationProbeEnum::XRAY;
                const std::string tag = !cw ? "tof-pd" : xray ? "cwl-pd-xray" : "cwl-pd-neutron";
                return factory_create(*g_instrument_registry, tag, std::move(experiment));
            },
            "value"_a, "experiment"_a = nb::none())
        .def_static("registry", [] { return copy_registry(*g_instrument_registry); })
        .def_static(
            "register",
            [](const nb::object& token_or_cls, const nb::object& cls) {
                std::string token;
                nb::object klass;
                if (cls.is_none()) {
                    klass = token_or_cls;
                    token = derive_registration_token(klass);
                } else {
                    token = nb::cast<std::string>(token_or_cls);
                    klass = cls;
                }
                (*g_instrument_registry)[nb::str(token.c_str())] = klass;
                return klass;
            },
            "token_or_cls"_a, "cls"_a = nb::none());

    nb::class_<edi::views::AbsorptionFactory>(m, "AbsorptionFactory")
        .def_static("supported_tags", [] { return active_tags(*g_absorption_registry); })
        .def_static("default_tag", [] { return "none"; })
        .def_static(
            "create",
            [](const std::string& tag, nb::object experiment) {
                nb::object node =
                    factory_create(*g_absorption_registry, tag, std::move(experiment));
                // The selection is imprinted into the model AS THE RULED FILE TOKEN and
                // through the ruled family contract: selecting none CLEARS the coefficient
                // body, selecting cylinder INITIALISES a missing coefficient to the owner's
                // default — a typed family's parameters exist iff the type says so, on
                // mutation exactly as on load. "cylinder-hewat" persists as "cylinder"; the
                // classify view maps it back to the inventory class.
                edi::views::AbsorptionNode& view = nb::cast<edi::views::AbsorptionNode&>(node);
                const bool cw = view.experiment->effective_beam_mode() ==
                                edi::BeamModeEnum::CONSTANT_WAVELENGTH;
                // On a CW experiment "cylinder-hewat" IS the ruled file token (the mu_r
                // body); the inventory→file mapping is TOF-only. Review-4: the factory
                // enforces the same beam-scoped vocabulary as the type setter and the loader,
                // so a construction can never imprint a family the model's own loaders would
                // refuse (TOF has no Lobanov spelling).
                std::string family_token = tag;
                if (!cw && tag == "cylinder-hewat") {
                    family_token = "cylinder";
                }
                if (!cw && family_token != "none" && family_token != "cylinder") {
                    throw std::invalid_argument(
                        "unknown TOF _absorption.type '" + tag +
                        "' (the registry spells none or cylinder-hewat)");
                }
                edi::require_absorption_choice(*view.experiment, family_token);
                edi::apply_absorption_family(view.storage(), family_token);
                return node;
            },
            "tag"_a = "none", "experiment"_a = nb::none())
        .def_static(
            "create_default_for",
            [](const std::string& value, nb::object experiment) {
                (void)value;
                nb::object node =
                    factory_create(*g_absorption_registry, "none", std::move(experiment));
                edi::apply_absorption_family(
                    nb::cast<edi::views::AbsorptionNode&>(node).storage(), "none");
                return node;
            },
            "value"_a, "experiment"_a = nb::none())
        .def_static("registry", [] { return copy_registry(*g_absorption_registry); })
        .def_static(
            "register",
            [](const nb::object& token_or_cls, const nb::object& cls) {
                std::string token;
                nb::object klass;
                if (cls.is_none()) {
                    klass = token_or_cls;
                    token = derive_registration_token(klass);
                } else {
                    token = nb::cast<std::string>(token_or_cls);
                    klass = cls;
                }
                (*g_absorption_registry)[nb::str(token.c_str())] = klass;
                return klass;
            },
            "token_or_cls"_a, "cls"_a = nb::none());

    g_bragg_experiment_cls = new nb::object(m.attr("BraggPdExperiment"));
    g_peak_registry = new nb::object(nb::dict());
    (*g_peak_registry)["tof_jorgensen"] = m.attr("TofJorgensen");
    (*g_peak_registry)["tof_jorgensen_von_dreele"] = m.attr("TofJorgensenVonDreele");
    // The constant-wavelength profiles and the TOF pseudo-Voigt, each with its
    // class.
    (*g_peak_registry)["cwl_gaussian"] = m.attr("CwlGaussian");
    (*g_peak_registry)["cwl_lorentzian"] = m.attr("CwlLorentzian");
    (*g_peak_registry)["cwl_pseudo_voigt"] = m.attr("CwlPseudoVoigt");
    (*g_peak_registry)["cwl_pseudo_voigt_berar_baldinozzi"] =
        m.attr("CwlPseudoVoigtBerarBaldinozzi");
    (*g_peak_registry)["cwl_pseudo_voigt_fcj"] = m.attr("CwlPseudoVoigtFcj");
    (*g_peak_registry)["cwl_tch_pseudo_voigt"] = m.attr("CwlTchPseudoVoigt");
    (*g_peak_registry)["cwl_tch_pseudo_voigt_fcj"] = m.attr("CwlTchPseudoVoigtFcj");
    (*g_peak_registry)["tof_pseudo_voigt"] = m.attr("TofPseudoVoigt");
    (*g_peak_registry)["tof_ikeda_carpenter"] = m.attr("TofIkedaCarpenter");
    g_instrument_registry = new nb::object(nb::dict());
    (*g_instrument_registry)["tof-pd"] = m.attr("TofPdInstrument");
    (*g_instrument_registry)["cwl-pd-neutron"] = m.attr("CwlPdNeutronInstrument");
    (*g_instrument_registry)["cwl-pd-xray"] = m.attr("CwlPdXrayInstrument");
    g_absorption_registry = new nb::object(nb::dict());
    (*g_absorption_registry)["cylinder-hewat"] = m.attr("CylinderHewatAbsorption");
    // The loaded built-in resolves — enumerable and constructible — while the class itself
    // stays out of edi.__all__ (internal, crysta's shape).
    (*g_absorption_registry)["cylinder-lobanov"] = m.attr("CylinderLobanovAbsorption");
    (*g_absorption_registry)["none"] = m.attr("NoAbsorption");
    g_surface_roughness_registry = new nb::object(nb::dict());
    (*g_surface_roughness_registry)["suortti"] = m.attr("SuorttiSurfaceRoughness");
    (*g_surface_roughness_registry)["pitschke"] = m.attr("PitschkeSurfaceRoughness");
    (*g_surface_roughness_registry)["none"] = m.attr("NoSurfaceRoughness");

    // One bank's measured pattern: the axis is MODE-NAMED — construct with exactly one of
    // two_theta / time_of_flight (I13) — and `axis()` is the mode-agnostic accessor. Measured
    // data is not part of the persisted .edi model, so the caller supplies it.
    nb::class_<edi::PdDataBase>(m, "PdDataBase")
        .def("__setattr__", renewing_setattr<edi::PdDataBase>({}, [](edi::PdDataBase& data) { data.written = edi::detail::Epoch(); }), nb::arg("name"), nb::arg("value").none())
        .def("axis", [](const edi::PdDataBase& p) { return p.axis(); },
             "The engaged axis (two_theta or time_of_flight) — fails closed on none-or-both.")
        // A write reaches the experiment node the object came from.
        .def_prop_rw(
            "intensity_meas", [](const edi::PdDataBase& p) { return p.intensity_meas.get(); },
            [](edi::PdDataBase& p, std::vector<double> values) {
                p.write_column(&edi::PdDataBase::intensity_meas, std::move(values));
            })
        .def_prop_rw(
            "intensity_meas_su", [](const edi::PdDataBase& p) { return p.intensity_meas_su.get(); },
            [](edi::PdDataBase& p, std::vector<double> values) {
                p.write_column(&edi::PdDataBase::intensity_meas_su, std::move(values));
            })
        // The calculated pattern lands in the model (written by Project.calculate).
        // Diffraction-lib's computed `_data` columns, crysta's published buffers as read-only
        // arrays; NaN on an excluded row. Read lazily (live_data).
        .def_prop_ro("d_spacing",
                     [live_data](const edi::PdDataBase& p) {
                         return readonly_array(live_data(p).d_spacing);
                     })
        .def_prop_ro("intensity_calc",
                     [live_data](const edi::PdDataBase& p) {
                         return readonly_array(live_data(p).intensity_calc);
                     })
        .def_prop_ro("calculated_not_physical",
                     [live_data](const edi::PdDataBase& p) -> std::optional<bool> {
                         const edi::PdDataBase& data = live_data(p);
                         if (data.intensity_calc.empty()) return std::nullopt;
                         return data.negative_roughness;
                     },
                     "Whether the calculated pattern has a reflection with a negative surface roughness factor; None "
                     "without a calculated pattern.")
        .def_prop_ro("intensity_bkg",
                     [live_data](const edi::PdDataBase& p) {
                         return readonly_array(live_data(p).intensity_bkg);
                     })
        .def_prop_ro("calc_status",
                     [live_data](const edi::PdDataBase& p) { return text_tuple(live_data(p).calc_status); })
        // crysta's structure curves (its ADR-0096), as crysta-py spells them.
        .def_prop_ro(
            "component_intensities_net",
            [live_data](const edi::PdDataBase& p) {
                const edi::PdDataBase& data = live_data(p);
                return readonly_matrix(data.component_intensities_net, data.component_order.size());
            },
            "Each linked structure's calculated curve above the background: one row per point, one column per "
            "structure in component_presentation_order; NaN on an excluded row. The background plus the row's "
            "values is intensity_calc.")
        .def_prop_ro(
            "component_intensities_magnetic",
            [live_data](const edi::PdDataBase& p) {
                const edi::PdDataBase& data = live_data(p);
                return readonly_matrix(data.component_intensities_magnetic, data.component_order.size());
            },
            "The magnetic part of each structure's curve in component_intensities_net, in the same layout. Empty "
            "unless a linked structure is magnetic and seen by neutrons.")
        .def_prop_ro(
            "component_intensities_nuclear",
            [live_data](const edi::PdDataBase& p) {
                const edi::PdDataBase& data = live_data(p);
                return readonly_matrix(data.component_intensities_nuclear, data.component_order.size());
            },
            "The nuclear part of each structure's curve: component_intensities_net less "
            "component_intensities_magnetic. Empty when no linked structure is magnetic.")
        .def_prop_ro(
            "component_presentation_order",
            [live_data](const edi::PdDataBase& p) { return text_tuple(live_data(p).component_order); },
            "The ids of the structures whose curves component_intensities_net holds, in its column order.");

    // The data leaves: the axis member lives on the concrete class, upstream's schema; construction
    // takes exactly that axis.
    nb::class_<edi::PdCwlData, edi::PdDataBase>(m, "PdCwlData")
        .def(
            "__init__",
            [](edi::PdCwlData* self, std::vector<double> two_theta,
               std::vector<double> intensity_meas, std::vector<double> intensity_meas_su) {
                new (self) edi::PdCwlData();
                self->two_theta = std::move(two_theta);
                self->intensity_meas = std::move(intensity_meas);
                self->intensity_meas_su = std::move(intensity_meas_su);
                self->axis();  // I13: exactly one engaged axis, checked at construction
            },
            nb::kw_only(), "two_theta"_a, "intensity_meas"_a, "intensity_meas_su"_a)
        .def_prop_rw(
            "two_theta", [](const edi::PdDataBase& p) { return p.two_theta.get(); },
            [](edi::PdDataBase& p, std::optional<std::vector<double>> values) {
                p.write_axis(&edi::PdDataBase::two_theta, std::move(values));
            });

    nb::class_<edi::PdTofData, edi::PdDataBase>(m, "PdTofData")
        .def(
            "__init__",
            [](edi::PdTofData* self, std::vector<double> time_of_flight,
               std::vector<double> intensity_meas, std::vector<double> intensity_meas_su) {
                new (self) edi::PdTofData();
                self->time_of_flight = std::move(time_of_flight);
                self->intensity_meas = std::move(intensity_meas);
                self->intensity_meas_su = std::move(intensity_meas_su);
                self->axis();  // I13: exactly one engaged axis, checked at construction
            },
            nb::kw_only(), "time_of_flight"_a, "intensity_meas"_a, "intensity_meas_su"_a)
        .def_prop_rw(
            "time_of_flight", [](const edi::PdDataBase& p) { return p.time_of_flight.get(); },
            [](edi::PdDataBase& p, std::optional<std::vector<double>> values) {
                p.write_axis(&edi::PdDataBase::time_of_flight, std::move(values));
            });

    // The reflections crysta computed, read-only by column (diffraction-lib `PowderReflnDataBase`
    // and its mode-named leaves). `id` is the row ordinal, as the saved loop spells it.
    nb::class_<edi::PowderReflnDataBase>(m, "PowderReflnDataBase")
        .def_prop_ro("id",
                     [live_refln](const edi::PowderReflnDataBase& r) {
                         nb::list out;
                         for (std::size_t row = 1; row <= live_refln(r).size(); ++row) {
                             out.append(std::to_string(row));
                         }
                         return nb::tuple(out);
                     })
        .def_prop_ro("structure_id",
                     [live_refln](const edi::PowderReflnDataBase& r) { return text_tuple(live_refln(r).structure_id); })
        .def_prop_ro("d_spacing",
                     [live_refln](const edi::PowderReflnDataBase& r) { return readonly_array(live_refln(r).d_spacing); })
        .def_prop_ro("sin_theta_over_lambda",
                     [live_refln](const edi::PowderReflnDataBase& r) {
                         return readonly_array(live_refln(r).sin_theta_over_lambda);
                     })
        .def_prop_ro("index_h",
                     [live_refln](const edi::PowderReflnDataBase& r) { return readonly_array(live_refln(r).index_h); })
        .def_prop_ro("index_k",
                     [live_refln](const edi::PowderReflnDataBase& r) { return readonly_array(live_refln(r).index_k); })
        .def_prop_ro("index_l",
                     [live_refln](const edi::PowderReflnDataBase& r) { return readonly_array(live_refln(r).index_l); })
        .def_prop_ro("f_calc",
                     [live_refln](const edi::PowderReflnDataBase& r) { return readonly_array(live_refln(r).f_calc); })
        .def_prop_ro("f_m_perp_squared_calc", [live_refln](const edi::PowderReflnDataBase& r) {
            return readonly_array(live_refln(r).f_m_perp_squared_calc);
        })
        .def_prop_ro("f_squared_calc", [live_refln](const edi::PowderReflnDataBase& r) {
            return readonly_array(live_refln(r).f_squared_calc);
        })
        .def_prop_ro("f_squared_total_calc", [live_refln](const edi::PowderReflnDataBase& r) {
            return readonly_array(live_refln(r).f_squared_total_calc);
        })
        // ADR-0129: each reflection's LVol and LArea (nm) and apparent strain (a fraction), NaN for a part its phase
        // does not model; empty when no phase has a size or strain model.
        .def_prop_ro("size_lvol",
                     [live_refln](const edi::PowderReflnDataBase& r) { return readonly_array(live_refln(r).size_lvol); })
        .def_prop_ro("size_larea",
                     [live_refln](const edi::PowderReflnDataBase& r) { return readonly_array(live_refln(r).size_larea); })
        .def_prop_ro("strain",
                     [live_refln](const edi::PowderReflnDataBase& r) { return readonly_array(live_refln(r).strain); });
    nb::class_<edi::PowderCwlReflnData, edi::PowderReflnDataBase>(m, "PowderCwlReflnData")
        .def_prop_ro("two_theta",
                     [live_refln](const edi::PowderReflnDataBase& r) { return readonly_array(live_refln(r).position); });
    // A single crystal's reflections, by column, as diffraction-lib's CwlReflnData and TofReflnData
    // give them: the measured columns from the experiment's own loop, d, sin(theta)/lambda and
    // F2calc from its calculation.
    // A simulated single crystal (no measured rows, a resolution limit) lists the reflections its calculation
    // generated; a measured one its measured indices.
    const auto simulated = [](const edi::views::ScReflnView& self) {
        return self.measured().size() == 0 && self.experiment->sin_theta_over_lambda_max.has_value();
    };
    nb::class_<edi::views::ScDataRangeNode>(
        m, "ScDataRange", "A single crystal's calculation range (diffraction-lib ScDataRange).")
        .def_prop_rw(
            "sin_theta_over_lambda_max",
            [](const edi::views::ScDataRangeNode& self) { return self.experiment->sin_theta_over_lambda_max; },
            [](edi::views::ScDataRangeNode& self, std::optional<double> limit) {
                edi::set_sin_theta_over_lambda_max(*self.experiment, limit);
            },
            nb::arg("value").none(),
            "The resolution limit of a single crystal without measured reflections, in 1/angstrom: it calculates the "
            "reflections its space group allows up to this sin(theta)/lambda. None: no limit.");
    // A powder's calculation range (edi::pd_calculation_range owns its rules): setting one value builds the grid
    // again from it and the other two.
    const auto def_pd_range = [](auto& cls, const char* axis_name) {
        using Node = typename std::remove_reference_t<decltype(cls)>::Type;
        const std::string prefix = axis_name;
        static const edi::PdRangeValue values[] = {edi::PdRangeValue::Min, edi::PdRangeValue::Max,
                                                   edi::PdRangeValue::Step};
        for (int which = 0; which < 3; ++which) {
            static const char* const suffixes[] = {"_min", "_max", "_inc"};
            static std::deque<std::string> names;  // nanobind keeps the name pointer; a deque never moves it
            names.push_back(prefix + suffixes[which]);
            const edi::PdRangeValue value = values[which];
            cls.def_prop_rw(
                names.back().c_str(),
                [value](const Node& self) {
                    const auto range = edi::pd_calculation_range(*self.experiment);
                    return value == edi::PdRangeValue::Min   ? range.min
                           : value == edi::PdRangeValue::Max ? range.max
                                                             : range.step.value_or(std::nan(""));
                },
                [value](Node& self, double number) { edi::set_pd_calculation_range(*self.experiment, value, number); });
        }
        cls.def_prop_ro("x_min", [](const Node& self) { return edi::pd_calculation_range(*self.experiment).min; });
        cls.def_prop_ro("x_max", [](const Node& self) { return edi::pd_calculation_range(*self.experiment).max; });
        cls.def_prop_ro("x_step", [](const Node& self) { return edi::pd_calculation_range(*self.experiment).step; });
    };
    nb::class_<edi::views::CwlPdDataRangeNode> cwl_pd_data_range(
        m, "CwlPdDataRange", "A constant-wavelength powder's calculation range (diffraction-lib CwlPdDataRange).");
    def_pd_range(cwl_pd_data_range, "two_theta");
    nb::class_<edi::views::TofPdDataRangeNode> tof_pd_data_range(
        m, "TofPdDataRange", "A time-of-flight powder's calculation range (diffraction-lib TofPdDataRange).");
    def_pd_range(tof_pd_data_range, "time_of_flight");
    nb::class_<edi::views::ScReflnView>(m, "ReflnDataBase")
        .def_prop_ro("index_h",
                     [simulated](const edi::views::ScReflnView& self) -> nb::object {
                         if (simulated(self)) {
                             return readonly_array(self.calculated().generated_index_h);
                         }
                         return nb::cast(copied_array(self.measured().index_h.get()));
                     })
        .def_prop_ro("index_k",
                     [simulated](const edi::views::ScReflnView& self) -> nb::object {
                         if (simulated(self)) {
                             return readonly_array(self.calculated().generated_index_k);
                         }
                         return nb::cast(copied_array(self.measured().index_k.get()));
                     })
        .def_prop_ro("index_l",
                     [simulated](const edi::views::ScReflnView& self) -> nb::object {
                         if (simulated(self)) {
                             return readonly_array(self.calculated().generated_index_l);
                         }
                         return nb::cast(copied_array(self.measured().index_l.get()));
                     })
        .def_prop_ro("intensity_meas",
                     [](const edi::views::ScReflnView& self) { return copied_array(self.measured().intensity_meas.get()); })
        .def_prop_ro("intensity_meas_su",
                     [](const edi::views::ScReflnView& self) { return copied_array(self.measured().intensity_meas_su.get()); })
        .def_prop_ro("d_spacing",
                     [](const edi::views::ScReflnView& self) { return readonly_array(self.calculated().d_spacing); })
        .def_prop_ro("sin_theta_over_lambda",
                     [](const edi::views::ScReflnView& self) {
                         return readonly_array(self.calculated().sin_theta_over_lambda);
                     })
        .def_prop_ro("intensity_calc",
                     [](const edi::views::ScReflnView& self) { return readonly_array(self.calculated().intensity_calc); });
    static_cast<void>(nb::class_<edi::views::ScCwlReflnView, edi::views::ScReflnView>(m, "CwlReflnData"));
    nb::class_<edi::views::ScTofReflnView, edi::views::ScReflnView>(m, "TofReflnData")
        .def_prop_ro("wavelength",
                     [](const edi::views::ScReflnView& self) { return copied_array(self.measured().wavelength.get()); });

    nb::class_<edi::PowderTofReflnData, edi::PowderReflnDataBase>(m, "PowderTofReflnData")
        .def_prop_ro("time_of_flight",
                     [live_refln](const edi::PowderReflnDataBase& r) { return readonly_array(live_refln(r).position); });

    // Whole-fit result: edi's own value type returned by Project.fit — no crysta type crosses the boundary.
    // `values`/`uncertainty` are label->number dicts (the fit's parameter identities). The reader's
    // unknown-tag policy, exposed so it can be CHECKED against the reference dictionary it was derived from
    // rather than trusted to stay in step with it.

    // The committed parameter-metadata table, enumerable for gates and the parity document
    // — one dict per Parameter-typed model field kind, sorted by (category, name).

    // One bank's post-fit metrics. Every field is the engine's own number, carried into edi's
    // value type — nothing on the Python side recomputes a metric. reporting types. edi's OWN, not
    // the engine's: the bindings are a thin marshaller over edi's core (ADR-0009) and the core's
    // public surface is engine-free (ADR-0003), so no crysta type crosses the `import edi`
    // boundary here any more than elsewhere.
    nb::enum_<edi::FitStatus>(m, "FitStatus")
        .value("DONE", edi::FitStatus::DONE)
        .value("MAX_ITER", edi::FitStatus::MAX_ITER)
        .value("NO_STEP", edi::FitStatus::NO_STEP)
        .value("CANCELLED", edi::FitStatus::CANCELLED)
        .value("ERROR", edi::FitStatus::ERROR)
        // The Python surface must be able to SAY unavailable, or a resumed scan's honest status
        // has nowhere to land and reverts to an invented one at the boundary.
        .value("UNAVAILABLE", edi::FitStatus::UNAVAILABLE)
        // A model input was written while the fit ran, so it published nothing.
        .value("SUPERSEDED", edi::FitStatus::SUPERSEDED)
        // The fit ended at values that describe no specimen; they are kept.
        .value("NOT_PHYSICAL", edi::FitStatus::NOT_PHYSICAL);

    // One verbosity for both channels, so `--verbosity` means the same thing whichever `--report`
    // is chosen.
    nb::enum_<edi::VerbosityEnum>(m, "VerbosityEnum")
        .value("OFF", edi::VerbosityEnum::OFF)
        .value("COMPACT", edi::VerbosityEnum::COMPACT)
        .value("FULL", edi::VerbosityEnum::FULL);

    // Default-constructible with writable fields: a caller (and a conformance test) constructs
    // synthetic records to exercise the formatters on fixed values, independent of a live fit.
    // Reading them off a FitResultBase is unchanged.
    nb::class_<edi::IterationRecord>(m, "IterationRecord")
        .def(nb::init<>())
        .def_rw("iteration", &edi::IterationRecord::iteration)
        .def_rw("rwp", &edi::IterationRecord::rwp)
        .def_rw("reduced_chi_square", &edi::IterationRecord::reduced_chi_square);

    // The streaming preamble — the facts a live surface prints its header + pre-fit row from before
    // iteration 1. Delivered to `on_start`; edi-owned and adapter-local (never a crysta seam).
    nb::class_<edi::FitPreamble>(m, "FitPreamble")
        .def(nb::init<>())
        .def_rw("pre_fit", &edi::FitPreamble::pre_fit);

    // One completed scan file — the facts of its committed results.csv row, delivered to
    // `on_file_complete` after crysta's driver appended the row (numbers commit as produced).
    // Bound before ScanPreamble, which carries a list of them.
    nb::class_<edi::ScanFileRecord>(m, "ScanFileRecord")
        .def(nb::init<>())
        .def_rw("file_name", &edi::ScanFileRecord::file_name)
        .def_rw("converged", &edi::ScanFileRecord::converged)
        .def_rw("reduced_chi_square", &edi::ScanFileRecord::reduced_chi_square)
        .def_rw("iterations", &edi::ScanFileRecord::iterations);

    // The whole-scan preamble — the seam a progress surface takes its N from (never from
    // counting iteration restarts). Delivered to `on_scan_start` once, before the first file's
    // fit; `completed_rows` is every row already committed to results.csv, published as the
    // ROWS rather than counts over them so a resumed scan's names, χ² values and counts are
    // all folds over ONE population.
    nb::class_<edi::ScanPreamble>(m, "ScanPreamble")
        .def(nb::init<>())
        .def_rw("total_files", &edi::ScanPreamble::total_files)
        .def_rw("completed_rows", &edi::ScanPreamble::completed_rows);

    // Both formatters RETURN a string and print nothing: `import edi` + project.fit() must emit
    // nothing at all unless the caller asks, so choosing a stream is the caller's decision. The
    // machine record is the engine's emitter; the human view is edi's own, shared across surfaces.
    m.def("machine_report", &edi::machine_report, "project"_a, "outcome"_a, "verbosity"_a,
          "The machine record for this outcome, rendered by the shared crysta emitter.");
    m.def("error_report", &edi::error_report, "verbosity"_a,
          "The minimal machine failure record: no numeric rows, ever.");
    // Streaming seams (edi-owned presentation; the retired post-hoc report composed the same pieces so the live
    // and after-the-fact tables cannot drift).
    m.def("iteration_line", &edi::iteration_line, "record"_a, "previous_reduced_chi2"_a, "variant"_a = "",
          "One per-iteration table row; `change` is computed against the previous reduced χ².");
    m.def("stream_header", &edi::stream_header, "preamble"_a, "project_name"_a, "variant"_a = "",
          "The header line + iteration-table header + pre-fit starting row, from a FitPreamble.");
    m.def("sample_broadening_summary", &edi::sample_broadening_summary, "project"_a,
          "Per experiment and phase with a size or strain model: the models and a shape's LVol and LArea per axis.");
    m.def(
        "_copy_scan_file",
        [](const std::string& from, const std::string& directory) {
            return edi::copy_scan_file(from, directory, edi::BeamModeEnum::CONSTANT_WAVELENGTH);
        },
        "source"_a, "directory"_a);
    m.def("_scan_outcome_line", &edi::scan_outcome_line, "outcome"_a);
    m.def("_fit_notes_text", [](const edi::Project& project) { return edi::fit_notes_text(edi::fit_notes(project)); }, "project"_a);
    m.def("summary_line", &edi::summary_line, "outcome"_a, "variant"_a = "",
          "The trailing `done · …` summary line.");
    m.def("_metric_variant", &edi::metric_variant, "project"_a,
          "The sample form a fit's metrics are named by: `single crystal` for a single-crystal fit, else empty.");
    // Scan renderers: the core owns every line; a surface only chooses the emission mode (in
    // place on a TTY, one line per file otherwise) and supplies the injected-clock elapsed.
    m.def("_scan_progress_heading", &edi::detail::scan_progress_heading);
    m.def("_scan_progress_row", &edi::detail::scan_progress_row, "completed"_a, "total_files"_a.none(),
          "elapsed_seconds"_a, "measured_completed"_a, "ok_count"_a, "fail_count"_a, "reduced_chi_square"_a,
          "chi2_low"_a, "chi2_high"_a, "file_name"_a, "columns"_a, "final_row"_a = false);
    m.def("_scan_progress_rewrite", &edi::detail::scan_progress_rewrite);
    m.def("scan_progress_line", &edi::scan_progress_line, "completed"_a,
          "total_files"_a.none() = nb::none(), "elapsed_seconds"_a, "measured_completed"_a,
          "ok_count"_a, "fail_count"_a, "file_name"_a, "reduced_chi_square"_a,
          "One scan progress line (bar · count · percent · elapsed · eta · ok · fail · file · "
          "χ²). With total_files None the line degrades to a bare count — no bar, percentage or "
          "eta; the eta is mean(elapsed over measured_completed) × remaining, labelled as the "
          "estimate it is; elapsed_seconds is the caller's injected-clock reading, never a "
          "wall-clock read here. measured_completed is how many of the completed files that "
          "reading covers (all of them on a fresh scan, only this call's on a resume) — it is "
          "required so the time basis is always stated, and below `completed` the elapsed group "
          "says `this run`.");
    m.def("scan_summary", &edi::scan_summary, "total_files"_a, "ok_count"_a, "fail_count"_a,
          "chi2_min"_a, "chi2_max"_a, "elapsed_seconds"_a, "measured_completed"_a,
          "The scan summary after the frozen progress line: failures are COUNTED, never listed "
          "(the per-file outcome is in analysis/results.csv). Every population "
          "quantity is the caller's fold over the scan's committed rows; measured_completed says "
          "how many completions "
          "elapsed_seconds covers, so a no-op resume (0) renders no duration at all and a "
          "partial one names its basis.");
    m.def(
        "parameter_table",
        [](const edi::FitResultBase& outcome, const edi::Project* project) {
            return edi::parameter_table(outcome, project);
        },
        "outcome"_a, "project"_a = nb::none(),
        "The per-bank + refined-parameter block (the surface prints it only at full verbosity); with the project, "
        "each ADP by its site's type and each value by its s.u. under the project's rule.");
    m.def("progress_report", &edi::progress_report, "record"_a,
          "The machine streamed record=progress for one iteration (crysta's shared emitter).");
    // The machine calc record, rendered by crysta's shared emitter so `python -m edi calc` and
    // `crysta <dir> calc` emit byte-comparable records by construction.
    m.def("_with_calculated_series", &edi::with_calculated_series, "text"_a, "series"_a,
          "not_physical"_a = std::vector<std::string>{},
          "An experiment file's text with each block's calculated series (crysta's shared writer), without those of "
          "the blocks in not_physical.");
    m.def("_cif_experiment_file", &edi::cif_experiment_file, "folder"_a, "block"_a,
          "The .cif file of a project's experiments folder that holds an experiment's block, or None.");
    m.def("_calc_report", &edi::calc_report, "n_points"_a, "checksum"_a, "elapsed_ms"_a,
          "verbosity"_a,
          "The machine record=calc for a forward calculation (crysta's shared emitter).");

    nb::class_<edi::BankMetric>(m, "BankMetric")
        .def_ro("name", &edi::BankMetric::name)
        .def_ro("n_points", &edi::BankMetric::n_points)
        .def_ro("rwp", &edi::BankMetric::rwp)
        .def_ro("chi_square", &edi::BankMetric::chi_square);

    // A fitted value without a physical meaning, kept all the same.
    nb::class_<edi::FitValueWarning>(m, "FitValueWarning")
        .def_ro("kind", &edi::FitValueWarning::kind)
        .def_ro("path", &edi::FitValueWarning::path)
        .def_ro("structure", &edi::FitValueWarning::structure)
        .def_ro("atoms", &edi::FitValueWarning::atoms)
        .def_ro("value", &edi::FitValueWarning::value)
        .def_ro("su", &edi::FitValueWarning::su)
        .def_ro("message", &edi::FitValueWarning::message)
        .def_ro("look_at", &edi::FitValueWarning::look_at);

    // One pair of a fit's free parameters and their correlation (diffraction-lib FitParameterCorrelationItem).
    nb::class_<edi::FitParameterCorrelation>(m, "FitParameterCorrelationItem")
        .def_prop_ro("id", [](const edi::FitParameterCorrelation& self) { return self.id.value(); })
        .def_prop_ro("source_kind",
                     [](const edi::FitParameterCorrelation& self) { return self.source_kind.value(); })
        .def_prop_ro("parameter_unique_name_i",
                     [](const edi::FitParameterCorrelation& self) { return self.parameter_unique_name_i.value(); })
        .def_prop_ro("parameter_unique_name_j",
                     [](const edi::FitParameterCorrelation& self) { return self.parameter_unique_name_j.value(); })
        .def_prop_ro("correlation",
                     [](const edi::FitParameterCorrelation& self) { return self.correlation.get(); });

    nb::class_<edi::FitResultBase>(m, "FitResultBase")
        .def_ro("values", &edi::FitResultBase::values)
        .def_ro("uncertainty", &edi::FitResultBase::uncertainty)
        // Pre-fit value per identity path; shares its key set with `values`, so a caller can render
        // a start-vs-value change column without re-reading the project. Per-bank metrics:
        // populated for a joint refinement, EMPTY for a single-bank one, mirroring crysta, whose
        // single-file result carries no per-bank block.
        .def_ro("banks", &edi::FitResultBase::banks)
        .def_prop_ro(
            "correlations",
            [](const edi::FitResultBase& self) {
                nb::list out;
                for (const edi::FitParameterCorrelation& pair : self.correlations) {
                    out.append(nb::cast(pair));
                }
                return out;
            },
            "The free parameters' correlations, every pair once in the fit's order, as analysis.edi's "
            "_fit_parameter_correlation rows hold them (diffraction-lib analysis.fit_parameter_correlations).")
        .def_ro("warnings", &edi::FitResultBase::warnings,
                "The fitted values without a physical meaning, each with a message and what to look at; "
                "the status does not depend on them.")
        .def_ro("rwp", &edi::FitResultBase::rwp)
        .def_ro("reduced_chi_square", &edi::FitResultBase::reduced_chi_square)
        .def_ro("iterations", &edi::FitResultBase::iterations)
        // The engine's work counters, as crysta's own Python result spells them — private,
        // compared by the crysta-vs-edi parity checks.
        .def_prop_ro("_folded",
                     [](const edi::FitResultBase& self) {
                         nb::list out;
                         for (const bool folded : self.reflections_folded) {
                             out.append(folded);
                         }
                         return nb::tuple(out);
                     })
        .def_ro("_structure_factor_evaluations",
                &edi::FitResultBase::structure_factor_evaluations)
        // The directions crysta's covariance dropped and the parameters, by the paths `uncertainty` uses, whose
        // s.u. they leave undetermined — as crysta's own Python result spells them.
        .def_ro("_rank_deficiency", &edi::FitResultBase::rank_deficiency)
        .def_ro("_undetermined_columns", &edi::FitResultBase::undetermined_columns)
        .def_ro("_zero_jacobian_columns", &edi::FitResultBase::zero_jacobian_columns)
        // A parametric series' points: each one's own parameters, s.u., rank and undetermined parameters by
        // identity path, as crysta's `_series_points` gives them by label; empty for any other fit.
        .def_prop_ro("_series_points",
                     [](const edi::FitResultBase& self) {
                         nb::list points;
                         for (const edi::SeriesPointResult& point : self.series_points) {
                             nb::dict entry;
                             entry["point"] = point.point;
                             entry["values"] = point.values;
                             entry["uncertainty"] = point.uncertainty;
                             entry["undetermined_columns"] = point.undetermined_columns;
                             entry["rank_deficiency"] = point.rank_deficiency;
                             entry["zero_jacobian_columns"] = point.zero_jacobian_columns;
                             points.append(entry);
                         }
                         return points;
                     })
        .def_ro("converged", &edi::FitResultBase::converged)
        .def_ro("patterns_saved", &edi::FitResultBase::patterns_saved,
                "How many CSV files a scan's fit wrote in analysis/patterns (sequential_fit.save_patterns).")
        .def_prop_ro("_results_problem", [](const edi::FitResultBase& self) {
            return self.results_problem.empty() ? std::string() : edi::results_problem_text(self.results_problem);
        })
        .def_ro("patterns_problem", &edi::FitResultBase::patterns_problem,
                "Why the rest of a scan's patterns could not be saved; empty when all were.")
        .def_ro("stopping_rule", &edi::FitResultBase::stopping_rule,
                "What stopped the fit: chi_square_change, shift_su, max_iterations, or another stop.")
        .def_ro("stopping_value", &edi::FitResultBase::stopping_value,
                "The stopping rule's value: the relative χ² change, the largest shift/s.u., or the iteration count.")
        .def_ro("last_shift_su", &edi::FitResultBase::last_shift_su,
                "The largest move of a free parameter in the last step, over its s.u.")
        .def_ro("status", &edi::FitResultBase::status)
        .def_ro("where", &edi::FitResultBase::where,
                "The dataset or experiment this fit or its failure belongs to; empty for one fit.")
        .def_ro("values_of", &edi::FitResultBase::values_of,
                "The dataset of a parametric fit whose values and uncertainties this result holds; empty for any other "
                "fit.")
        .def_prop_ro(
            "scan_outcome", [](const edi::FitResultBase& self) { return self.scan_outcome.get(); },
            nb::rv_policy::reference_internal, nb::sig("def scan_outcome(self) -> FitResultBase | None"),
            "The fit a scan is judged by, whole: its first dataset with a negative surface roughness factor, else its "
            "first other failure, else its last dataset. None for any other fit.")
        // The three cheap absorb projections of data already carried.
        .def_prop_ro(
            "success", [](const edi::FitResultBase& self) { return self.converged; },
            "Whether the fit succeeded (diffraction-lib FitResultBase.success).")
        .def_prop_ro(
            "result_kind", [](const edi::FitResultBase&) { return "deterministic"; },
            "Kind of the fit result (diffraction-lib FitResultKindEnum spelling).")
        .def_prop_ro(
            "fitting_time",
            [](const edi::FitResultBase& self) -> nb::object {
                if (self.elapsed_ms <= 0.0) {
                    return nb::none();
                }
                return nb::cast(self.elapsed_ms / 1000.0);
            },
            "Fitting time in seconds (diffraction-lib FitResultBase.fitting_time; None until a "
            "solve ran).");

    static_cast<void>(nb::class_<edi::LeastSquaresFitResult, edi::FitResultBase>(m, "LeastSquaresFitResult"));

    nb::class_<edi::ProjectMetadata>(m, "ProjectMetadata")
        .def(nb::init<>())
        .def_prop_rw(
            "name", [](const edi::ProjectMetadata& self) { return self.name; },
            [](edi::ProjectMetadata& self, const std::string& value) {
                self.name = validated_project_name(value);
            },
            "The project name (validated: no path separators).")
        .def_prop_ro(
            "unique_name", [](const edi::ProjectMetadata& self) { return self.name; },
            "Unique name for diagnostics (upstream: the project name).")
        .def_rw("title", &edi::ProjectMetadata::title)
        .def_prop_rw(
            "description", [](const edi::ProjectMetadata& self) { return self.description; },
            [](edi::ProjectMetadata& self, const std::string& value) {
                std::istringstream words(value);
                std::string word;
                std::string out;
                while (words >> word) {
                    if (!out.empty()) {
                        out += ' ';
                    }
                    out += word;
                }
                self.description = out;
            },
            "The project description, sanitized to single spaces.")
        .def_prop_rw(
            "authors", [](const edi::ProjectMetadata& self) { return self.authors; },
            [](edi::ProjectMetadata& self, const std::string& value) {
                // The project record keeps the authors on one line.
                if (value.find_first_of("\n\r") != std::string::npos) {
                    throw std::invalid_argument("the authors cannot hold a line break");
                }
                self.authors = value;
            },
            "The project's authors as one text, separated by '; ' (project.edi _metadata.authors).")
        .def_prop_rw(
            "path",
            [](const edi::ProjectMetadata& self) -> nb::object {
                if (self.path.empty()) {
                    return nb::none();
                }
                return nb::cast(std::filesystem::path(self.path));
            },
            [](edi::ProjectMetadata& self, const std::filesystem::path& value) {
                self.path = core_path(value);
            },
            "The project directory as a Path (None until loaded or saved).")
        .def_prop_ro(
            "created",
            [](const edi::ProjectMetadata& self) { return star_datetime(self.created); },
            "The creation timestamp as a UTC-aware datetime (the counterpart value semantics).")
        .def_prop_ro(
            "last_modified",
            [](const edi::ProjectMetadata& self) { return star_datetime(self.last_modified); },
            "The last-modified timestamp as a UTC-aware datetime; save()/save_as() advance it.")
        .def_prop_rw(
            "timestamp",
            [](const edi::ProjectMetadata& self) -> nb::object {
                if (self.timestamp.empty()) {
                    return nb::none();
                }
                return nb::cast(self.timestamp);
            },
            [](edi::ProjectMetadata& self, const nb::object& value) {
                self.timestamp = value.is_none() ? "" : nb::cast<std::string>(value);
            },
            "The latest fit timestamp (None until set).")
        .def("update_last_modified", &edi::ProjectMetadata::update_last_modified,
             "Update the last modified timestamp.")
        .def(
            "show_as_text",
            [](const edi::ProjectMetadata& self) {
                const nb::object print = nb::module_::import_("builtins").attr("print");
                print("_metadata.name " + self.name);
                print("_metadata.title " + self.title);
                if (!self.description.empty()) {
                    print("_metadata.description " + self.description);
                }
                print("_metadata.created " + self.created);
                print("_metadata.last_modified " + self.last_modified);
                if (!self.timestamp.empty()) {
                    print("_metadata.timestamp " + self.timestamp);
                }
            },
            "Pretty-print the project metadata as text (the .edi _metadata.* spellings — "
            "diffraction-lib ProjectMetadata.show_as_text).");

    def_collection_views(m);

    // ADR-0036: the report model, a project's report as data, as JSON both ways (the JS seam and its gate).
    // A notebook view of one part of a report model (edi ADR-0079), with the chart libraries embedded when `offline`.
    m.def(
        "_report_view_html",
        [](const edi::ReportModel& model, const std::filesystem::path& data_dir, bool offline, const std::string& kind,
           std::size_t index, std::optional<double> x_min, std::optional<double> x_max, const std::string& parameters,
           std::optional<std::vector<double>> x, std::optional<std::vector<double>> reference,
           std::optional<std::vector<double>> candidate, const std::string& reference_label,
           const std::string& candidate_label) {
            static const std::map<std::string, edi::ReportViewKind> kinds{
                {"pattern", edi::ReportViewKind::Pattern},
                {"structure", edi::ReportViewKind::Structure},
                {"fit_results", edi::ReportViewKind::FitResults},
                {"correlations", edi::ReportViewKind::Correlations},
                {"evolution", edi::ReportViewKind::Evolution},
                {"parameters", edi::ReportViewKind::Parameters},
                {"relations", edi::ReportViewKind::Relations},
                {"comparison", edi::ReportViewKind::Comparison}};
            static const std::map<std::string, edi::ReportParameterSet> sets{
                {"free", edi::ReportParameterSet::Free},
                {"fittable", edi::ReportParameterSet::Fittable},
                {"all", edi::ReportParameterSet::All}};
            const auto found_kind = kinds.find(kind);
            const auto found_set = sets.find(parameters);
            if (found_kind == kinds.end() || found_set == sets.end()) {
                throw std::invalid_argument("report view: unknown view '" + kind + "' or parameter set '" + parameters +
                                            "'");
            }
            edi::ReportView view;
            view.kind = found_kind->second;
            view.index = index;
            view.x_min = x_min;
            view.x_max = x_max;
            view.parameters = found_set->second;
            if (x || reference || candidate) {
                view.comparison = edi::ReportComparison{std::move(x).value_or(std::vector<double>{}),
                                                        std::move(reference).value_or(std::vector<double>{}),
                                                        std::move(candidate).value_or(std::vector<double>{}), reference_label,
                                                        candidate_label};
            }
            return edi::report_view_html(model, view,
                                         offline ? edi::read_report_libraries(data_dir) : edi::ReportLibraries{});
        },
        "model"_a, "data_dir"_a, "offline"_a, "kind"_a, "index"_a = 0, "x_min"_a = nb::none(), "x_max"_a = nb::none(),
        "parameters"_a = "free", "x"_a = nb::none(), "reference"_a = nb::none(), "candidate"_a = nb::none(),
        "reference_label"_a = "Reference", "candidate_label"_a = "EasyDiffraction");
    nb::class_<edi::ReportModel>(m, "ReportModel")
        .def("to_json", [](const edi::ReportModel& self) { return edi::report_to_json(self); },
             "The model as JSON (every field; doubles in their shortest round-trip form).")
        .def_static(
            "from_json", [](const std::string& text) { return edi::report_from_json(text); }, "text"_a,
            "A model from its JSON; ValueError for malformed JSON, a missing field or another schema version.");

    m.def(
        "instrument_formats",
        [] {
            nb::list out;
            for (const auto& format : edi::instrument_formats()) {
                nb::dict row;
                row["key"] = format.key;
                row["program"] = format.program;
                row["suffixes"] = nb::tuple(nb::cast(format.suffixes));
                row["writes"] = static_cast<bool>(format.write);
                out.append(row);
            }
            return out;
        },
        "The instrument file formats edi reads, in the Load instrument file dialog's order, and whether it writes each.");

    // Importing another program's project (ADR-0098): the importers, adding one, and the save-and-reopen check.
    m.def(
        "project_importers",
        [] {
            nb::list out;
            for (const auto& importer : edi::project_importers()) {
                out.append(nb::make_tuple(importer.program, nb::tuple(nb::cast(importer.suffixes))));
            }
            return out;
        },
        "The project importers as (program, suffixes) pairs, in the Load project menu's order.");
    m.def(
        "register_project_importer",
        [](const std::string& program, const std::vector<std::string>& suffixes, const nb::callable& convert) {
            // The registry outlives the interpreter, so it keeps its own reference and never releases it.
            PyObject* function = convert.inc_ref().ptr();
            edi::register_project_importer(
                {program, suffixes, [function](const std::string& path, const edi::WarningSink&) {
                     nb::gil_scoped_acquire gil;
                     return nb::cast<edi::Project>(nb::handle(function)(python_path_text(path)));
                 }});
        },
        "program"_a, "suffixes"_a, "convert"_a,
        "Add an importer: convert(path) returns an edi.Project, and opening a file with one of the suffixes runs it "
        "followed by the steps every import shares.");
    m.def(
        "check_import_roundtrip",
        [](edi::Project& project, const std::filesystem::path& directory) {
            edi::check_import_roundtrip(project, core_path(directory));
        },
        "project"_a, "directory"_a,
        "Save an imported project into directory, open it again and compare every parameter; raises edi.IoError at "
        "the first difference.");
    nb::class_<edi::Project> project(m, "Project");
    def_magnetic_analysis(m);
    def_parameter_walks(project);
    def_free_parameters(project);
    project.def_prop_ro(
        "fitted_parameters",
        [](const edi::Project& self) -> nb::object {
            if (!self.fit_result.members_recorded) return nb::none();
            nb::dict out;
            for (const auto& row : self.fit_result.members) {
                const auto [state, number] = named_state(row->uncertainty.get());
                out[row->unique_name.value().c_str()] = nb::make_tuple(row->value.get(), state, number);
            }
            return out;
        },
        "What the last fit varied, by unique name: each value, then 'known' and its uncertainty, or 'unknown' and None "
        "when the fit could not give one. Kept as the fit left it, whatever is fixed, freed or changed since. Empty "
        "without a fit; None for the result of an older file, which does not say.");
    // ADR-0087: experiment sets and their two switches, which write ordinary alias and constraint rows.
    // Each handle holds the project's Python object, so it cannot outlive the project it reads.
    struct ExperimentSetRef {
        edi::Project* project = nullptr;
        nb::object owner;
        std::string id;
        std::string leader() const {
            for (const auto& set : project->experiment_sets) {
                if (set->id.value() == id) {
                    return set->template_experiment_id.value();
                }
            }
            throw nb::key_error(("no experiment set '" + id + "'").c_str());
        }
    };
    struct ExperimentSetsRef {
        edi::Project* project = nullptr;
        nb::object owner;
    };
    nb::class_<ExperimentSetRef>(m, "ExperimentSet", "An experiment set: a template experiment and its members.")
        .def_prop_ro("id", [](const ExperimentSetRef& self) { return self.id; })
        .def_prop_ro("template", [](const ExperimentSetRef& self) { return self.leader(); })
        .def_prop_ro("members",
                     [](const ExperimentSetRef& self) {
                         std::vector<std::string> members;
                         for (const auto& member : self.project->experiment_set_members) {
                             if (member->set_id.value() == self.id) {
                                 members.push_back(member->experiment_id.value());
                             }
                         }
                         return members;
                     })
        .def(
            "share",
            [](const ExperimentSetRef& self, const std::string& path) {
                edi::share_across_experiments(*self.project, self.leader(), path);
            },
            "path"_a, "Make a parameter (its name without the datablock) the same for all members.")
        .def(
            "unshare",
            [](const ExperimentSetRef& self, const std::string& path) {
                edi::unshare_across_experiments(*self.project, self.leader(), path);
            },
            "path"_a, "Remove the rows share wrote for the parameter.")
        .def_prop_ro(
            "shared",
            [](const ExperimentSetRef& self) {
                // Every parameter of the template the switch reads as on, by its name without the datablock.
                const std::string leader = self.leader();
                const std::string prefix = edi::datablock_key(leader, "experiment") + ".";
                std::vector<std::string> paths;
                for (const auto& alias : self.project->aliases) {
                    const std::string& name = alias->parameter_unique_name.value();
                    if (name.rfind(prefix, 0) == 0) {
                        const std::string path = name.substr(prefix.size());
                        if (std::find(paths.begin(), paths.end(), path) == paths.end() &&
                            edi::shared_across_experiments(*self.project, leader, path)) {
                            paths.push_back(path);
                        }
                    }
                }
                return paths;
            },
            "The parameters the members share, by their names without the datablock.")
        .def_prop_rw(
            "phase_ratios_shared",
            [](const ExperimentSetRef& self) { return edi::phase_ratios_shared(*self.project, self.leader()); },
            [](const ExperimentSetRef& self, bool on) { edi::share_phase_ratios(*self.project, self.leader(), on); },
            "Whether the members' patterns share their phase ratios, each keeping its own overall scale.");
    nb::class_<ExperimentSetsRef>(m, "ExperimentSets", "A project's experiment sets.")
        .def(
            "create",
            [](const ExperimentSetsRef& self, const std::string& id, const std::string& template_experiment,
               const std::vector<std::string>& members) {
                edi::Project& project = *self.project;
                std::vector<std::string> all = members;
                if (std::find(all.begin(), all.end(), template_experiment) == all.end()) {
                    all.insert(all.begin(), template_experiment);  // the template is a member
                }
                // The whole set is checked before anything is added, so a refusal changes nothing.
                for (const auto& set : project.experiment_sets) {
                    if (set->id.value() == id) {
                        throw nb::value_error(("experiment set '" + id + "' already exists").c_str());
                    }
                }
                for (std::size_t k = 0; k < all.size(); ++k) {
                    const std::string& name = all[k];
                    if (std::find(all.begin(), all.begin() + static_cast<std::ptrdiff_t>(k), name) !=
                        all.begin() + static_cast<std::ptrdiff_t>(k)) {
                        throw nb::value_error(("experiment '" + name + "' is listed twice").c_str());
                    }
                    const bool known = std::any_of(project.experiments.begin(), project.experiments.end(),
                                                   [&name](const auto& experiment) {
                                                       return experiment->name.value() == name;
                                                   });
                    if (!known) {
                        throw nb::value_error(("the project has no experiment '" + name + "'").c_str());
                    }
                    for (const auto& member : project.experiment_set_members) {
                        if (member->experiment_id.value() == name) {
                            throw nb::value_error(("experiment '" + name + "' is already in set '" +
                                                   member->set_id.value() + "'")
                                                      .c_str());
                        }
                    }
                }
                const std::vector<edi::ItemVec<edi::ExperimentSet>::Ptr> sets_before(
                    project.experiment_sets.begin(), project.experiment_sets.end());
                const std::vector<edi::ItemVec<edi::ExperimentSetMember>::Ptr> members_before(
                    project.experiment_set_members.begin(), project.experiment_set_members.end());
                try {
                    edi::ExperimentSet set;
                    set.id = id;
                    set.template_experiment_id = template_experiment;
                    project.experiment_sets.push_back(set);
                    for (const std::string& name : all) {
                        edi::ExperimentSetMember member;
                        member.experiment_id = name;
                        member.set_id = id;
                        project.experiment_set_members.push_back(member);
                    }
                } catch (...) {
                    project.experiment_sets.assign(sets_before);
                    project.experiment_set_members.assign(members_before);
                    throw;
                }
                return ExperimentSetRef{self.project, self.owner, id};
            },
            nb::kw_only(), "id"_a, "template"_a, "members"_a,
            "Group experiments made from one template; each member stays an ordinary experiment.")
        .def("__len__", [](const ExperimentSetsRef& self) { return self.project->experiment_sets.size(); })
        .def("keys",
             [](const ExperimentSetsRef& self) {
                 std::vector<std::string> ids;
                 for (const auto& set : self.project->experiment_sets) {
                     ids.push_back(set->id.value());
                 }
                 return ids;
             })
        .def("__getitem__",
             [](const ExperimentSetsRef& self, const std::string& id) {
                 ExperimentSetRef ref{self.project, self.owner, id};
                 static_cast<void>(ref.leader());  // refuses an unknown id
                 return ref;
             })
        .def("__iter__", [](const ExperimentSetsRef& self) {
            nb::list out;
            for (const auto& set : self.project->experiment_sets) {
                out.append(ExperimentSetRef{self.project, self.owner, set->id.value()});
            }
            return out.attr("__iter__")();
        });
    project.def_prop_ro(
        "experiment_sets",
        [](nb::handle self) { return ExperimentSetsRef{nb::cast<edi::Project*>(self), nb::borrow(self)}; },
        "The project's experiment sets.");
    project.def(nb::init<>())
        // NAMED construction — the port's spelling
        // `Project(name='si_sepd')`. The positional `Project(structure, experiment)` constructor
        // is RETIRED by the same ruling: calling it raises TypeError, and populating a project
        // goes through the collections/factories.
        .def(
            "__init__",
            [](edi::Project* self, const std::string& name) {
                // The app's New project: no structure and no experiment (edi ADR-0079).
                new (self) edi::Project(edi::empty_project(name, ""));
            },
            nb::kw_only(), "name"_a,
            "Construct an empty project with the given name (diffraction-lib Project(name=...)).")
        // Plural storage with the singular accessors as documented first-element shortcuts —
        // VIEWS into the collections (reference_internal), fail-closed on an empty collection;
        // the singular setters auto-create on empty. The R15 keyed collection views (live).
        .def_prop_ro(
            "structures",
            [](edi::Project& p) {
                return edi::views::StructuresView{&p, &edi::Project::structures,
                                                  &edi::Structure::name};
            },
            nb::keep_alive<0, 1>())
        .def_prop_ro(
            "_aliases",
            [](edi::Project& p) {
                return edi::views::AliasesView{&p, &edi::Project::aliases, &edi::ParameterAlias::id};
            },
            nb::keep_alive<0, 1>())
        .def_prop_ro(
            "_constraints",
            [](edi::Project& p) {
                return edi::views::ConstraintsView{&p, &edi::Project::constraints,
                                                   &edi::ParameterConstraint::id};
            },
            nb::keep_alive<0, 1>())
        .def_prop_ro(
            "experiments",
            [](edi::Project& p) {
                return edi::views::ExperimentsView{&p, &edi::Project::experiments,
                                                   &edi::ExperimentBase::name};
            },
            nb::keep_alive<0, 1>())
        // ADR-0134: the experiments as groups of datasets, for the Python experiments view (edi/__init__.py).
        .def("_experiment_groups",
             [](const edi::Project& p) {
                 nb::list out;
                 for (const edi::ExperimentGroup& group : edi::experiment_groups(p)) {
                     nb::list datasets;
                     for (const edi::DatasetGroup& dataset : group.datasets) {
                         datasets.append(nb::make_tuple(dataset.name, dataset.blocks, dataset.banked));
                     }
                     out.append(nb::make_tuple(group.name, datasets, group.blocks.front()));
                 }
                 return out;
             })
        .def("_set_experiment_datasets",
             [](edi::Project& p, const std::string& name, const std::vector<std::string>& datasets) {
                 edi::set_experiment_datasets(p, name, datasets);
             },
             "name"_a, "datasets"_a)
        .def_prop_rw(
            "structure",
            [](edi::Project& p) -> edi::Structure& {
                return p.structure();
            },
            [](edi::Project& p, const edi::Structure& incoming) {
                if (!p.structures.empty() && &incoming == p.structures.front().get()) return;
                edi::Structure own = incoming;
                edi::drop_fit_results(own, incoming, project_holding(incoming));  // no fit of this project gave them
                if (p.structures.empty()) {
                    p.structures.push_back(own);
                } else {
                    *p.structures.front() = own;
                }
            },
            nb::rv_policy::reference_internal)
        .def_prop_rw(
            "experiment",
            [](edi::Project& p) -> edi::BraggPdExperiment& {
                return p.experiment();
            },
            [](edi::Project& p, const edi::BraggPdExperiment& incoming) {
                if (!p.experiments.empty() && &incoming == p.experiments.front().get()) return;
                if (!p.experiments.empty()) {
                    const auto& held = *p.experiments.front();
                    if (edi::has_instrument_calibration(held) || edi::has_instrument_calibration(incoming)) {
                        throw std::invalid_argument("experiment '" + held.name +
                                                    "': add a new experiment for an instrument calibration");
                    }
                }
                edi::check_resolution_table(incoming, "Project.experiment");
                // The single-block shortcut: an experiment made from code links nothing, so set here it links the
                // project's only structure, as the blank link did (edi ADR-0079).
                edi::BraggPdExperiment linked = incoming;
                edi::drop_fit_results(linked, incoming, project_holding(incoming));  // no fit of this project gave them
                if (linked.linked_structures.empty()) {
                    linked.linked_structures.push_back(edi::LinkedStructure());
                }
                if (p.experiments.empty()) {
                    p.experiments.push_back(linked);
                } else {
                    *p.experiments.front() = linked;
                }
            },
            nb::rv_policy::reference_internal)
        // The diffraction-lib spelling is `project.analysis.fitting_mode` (ruled C); the
        // engine-project property is PUBLIC too: crysta adapts the selector onto its engine
        // Project (D3), and I11 needs edi to carry every crysta Project member, so both
        // spellings read one storage stays on the core Project, reachable for the facade under
        // the private spelling. Review-1 F4: the setter is CLOSED, mirroring crysta's.
        // Assignment is the second way a mode reaches the model (the loader is the first), and
        // an open setter meant a lookalike or an unimplemented value was only discovered a whole
        // fit later — or, on the single-bank path, never.
        // Whether the project declares a scan: independent without one fits each experiment alone (edi ADR-0081).
        .def_prop_ro("_scan_declared", [](const edi::Project& self) { return self.sequential_fit.declared(); })
        .def_prop_rw(
            "_template_file",
            [](const edi::Project& self) { return python_path_text(self.sequential_fit.template_file); },
            [](edi::Project& self, const std::string& file) {
                edi::set_scan_template_file(self, core_path_text(file));
            })
        // The scan block (`_sequential_fit`), as the loader takes it, for the analysis facade's
        // sequential_fit and sequential_fit_extract.
        .def_prop_rw(
            "_sequential_data_dir",
            [](const edi::Project& self) { return python_path_text(self.sequential_fit.data_dir); },
            [](edi::Project& self, const std::string& text) {
                const std::string data_dir = core_path_text(text);
                edi::validate_sequential_data_dir(data_dir, " (sequential_fit.data_dir)");
                // Another folder, or the same one anew, can hold other data under the same names.
                if (self.sequential_fit.declared()) edi::clear_fit_result(self);
                self.sequential_fit.data_dir = data_dir;
            })
        .def_prop_rw(
            "_sequential_file_pattern", [](const edi::Project& self) { return self.sequential_fit.file_pattern; },
            [](edi::Project& self, const std::string& pattern) {
                if (pattern.empty()) {
                    throw std::invalid_argument("sequential_fit.file_pattern is empty");
                }
                // A series of joint fits picks each experiment's files by that experiment's own pattern; this one
                // would select nothing.
                if (self.sequential_fit.joint() && pattern != self.sequential_fit.file_pattern) {
                    throw std::invalid_argument(
                        "sequential_fit.file_pattern is not used by a series of joint fits: each experiment's files "
                        "are picked by its sequential_fit_experiment.file_pattern");
                }
                self.sequential_fit.file_pattern = pattern;
            })
        .def_prop_rw(
            "_sequential_parallel_fits", [](const edi::Project& self) { return self.sequential_fit.parallel_fits; },
            [](edi::Project& self, int count) {
                if (count < 1 || count > 1024) {
                    throw std::invalid_argument("parallel_fits must be a whole number from 1 to 1024");
                }
                self.sequential_fit.parallel_fits = count;
            })
        .def_prop_rw(
            "_sequential_reverse", [](const edi::Project& self) { return self.sequential_fit.reverse; },
            [](edi::Project& self, bool reverse) { self.sequential_fit.reverse = reverse; })
        .def_prop_rw(
            "_sequential_save_patterns", [](const edi::Project& self) { return self.sequential_fit.save_patterns; },
            [](edi::Project& self, bool on) { self.sequential_fit.save_patterns = on; })
        .def(
            "_sequential_extract_create",
            [](edi::Project& self, const std::string& id, const std::string& target, const std::string& pattern,
               bool required) {
                if (id.empty() || target.empty() || pattern.empty()) {
                    throw std::invalid_argument("a sequential_fit_extract rule needs an id, a target and a pattern");
                }
                for (const auto& rule : self.sequential_fit.extract) {
                    if (rule->id.value() == id) {
                        throw std::invalid_argument("sequential_fit_extract already has a rule '" + id + "'");
                    }
                }
                edi::SequentialExtractRule rule;
                rule.id = id;
                rule.target = target;
                rule.pattern = pattern;
                rule.required = required;
                self.sequential_fit.extract.push_back(rule);
            },
            "id"_a, "target"_a, "pattern"_a, "required"_a)
        .def_prop_ro("_sequential_extract_rows", [](const edi::Project& self) {
            std::vector<std::tuple<std::string, std::string, std::string, bool>> rows;
            for (const auto& rule : self.sequential_fit.extract) {
                rows.emplace_back(rule->id.value(), rule->target.value(), rule->pattern.value(), rule->required.get());
            }
            return rows;
        })
        .def_prop_rw(
            "fitting_mode", [](const edi::Project& self) { return self.fitting_mode; },
            [](edi::Project& self, const std::string& value) {
                // Review-2 F2: no empty-token exemption — "" bypassed the closed set and fell
                // through as a single fit, and " "/"\t" rode the same guard.
                if (!edi::is_declared_fitting_mode(value)) {
                    throw std::invalid_argument("_fitting_mode.type is '" + value + "', expected " +
                                                edi::declared_fitting_modes());
                }
                // The stored shared groups are admitted again for the mode now in effect, as the app's mode
                // edit admits them (ADR-0116): a group no longer whole is dropped and said. Worked out on a copy and
                // said first, so a warning raised as an error leaves the project as it was.
                edi::Project trial = self;
                trial.fitting_mode = value;
                for (const std::string& note : edi::settle_parametric_shared(trial)) {
                    if (PyErr_WarnEx(PyExc_UserWarning, ("crysta.domain.shared_ignored: " + note).c_str(), 1) != 0) {
                        throw nb::python_error();
                    }
                }
                self.fitting_mode = value;
                (void)edi::settle_parametric_shared(self);
            })
        .def(
            "reflection_admission",
            [](const edi::Project& self, const std::string& experiment) -> nb::object {
                const std::string key = edi::KeyTraits<edi::BraggPdExperiment>::canonical(experiment);
                for (std::size_t index = 0; index < self.experiments.size(); ++index) {
                    if (edi::KeyTraits<edi::BraggPdExperiment>::canonical(self.experiments[index]->name) != key) {
                        continue;
                    }
                    const std::optional<edi::ReflectionAdmission> reduced = edi::reflection_admission(self, index);
                    if (!reduced) {
                        return nb::none();
                    }
                    nb::dict out;
                    out["measured"] = reduced->measured;
                    out["unique"] = reduced->unique;
                    out["used"] = reduced->used;
                    out["excluded"] = reduced->excluded;
                    out["absent"] = reduced->absent;
                    out["r_int"] = reduced->r_int ? nb::cast(*reduced->r_int) : nb::none();
                    out["r_sigma"] = reduced->r_sigma ? nb::cast(*reduced->r_sigma) : nb::none();
                    out["absent_mean_i_over_sigma"] = reduced->absent_mean_i_over_sigma;
                    nb::list status;
                    for (const char code : reduced->status) {
                        status.append(std::string(1, code));
                    }
                    out["status"] = nb::tuple(status);
                    return out;
                }
                throw std::invalid_argument("the project has no experiment '" + experiment + "'");
            },
            nb::arg("experiment"),
            "Which of a single crystal's measured reflections a fit uses and why (crysta's admission): the "
            "counts measured, unique, used, excluded and absent, r_int and r_sigma (None when undefined), "
            "the absences' mean I/su and each reflection's _refln.include_status code ('o' used, 'x' "
            "excluded, '-' absent, '<' below the fit's cutoff); None for a powder or a single crystal "
            "without measured reflections.")
        .def_prop_rw(
            "su_rule", [](const edi::Project& self) { return self.su_rule; },
            [](edi::Project& self, const std::string& value) {
                if (value != "iucr_19" && value != "iucr_99") {
                    throw std::invalid_argument("_su_format.rule is '" + value +
                                                "', expected iucr_19 or iucr_99");
                }
                edi::Edit::standard_uncertainty_rule(self, value)();
            },
            "How values with a standard uncertainty are written: 'iucr_19' (IUCr recommendation "
            "12, the default) or 'iucr_99' (always two digits) (project.edi _su_format.rule).")
        // The declared `_minimizer.max_iterations` (0 = absent -> 50). Underscored:
        // engine-internal model state set by the loader (crysta parity — the internal budget
        // seam for tooling that pins its own bound).
        .def_rw("_minimizer_max_iterations", &edi::Project::minimizer_max_iterations)
        // The declared `_minimizer.chi_square_tolerance` (0 = absent -> crysta's
        // default), same shape; the declared descent is the public `descent` below.
        .def_rw("_minimizer_chi_square_tolerance", &edi::Project::minimizer_chi_square_tolerance)
        .def_prop_ro(
            "name", [](const edi::Project& self) { return self.metadata.name; },
            "Convenience property for the project name (diffraction-lib Project.name).")
        .def_prop_ro(
            "metadata", [](edi::Project& self) -> edi::ProjectMetadata& { return self.metadata; },
            nb::rv_policy::reference_internal,
            "Project metadata container (diffraction-lib Project.metadata).")
        .def_static(
            "load",
            [](const std::filesystem::path& directory) {
                const std::string where = core_path(directory);
                // crysta's coded warnings reach Python as warnings led by the code; the loader's
                // own notes keep their stderr line.
                std::optional<edi::Project> loaded;
                {
                    // The load waits for the project's lock: another Python thread may hold it while it needs the
                    // interpreter.
                    const nb::gil_scoped_release unlocked;
                    loaded.emplace(edi::load_project(where, [](const std::string& message) {
                        if (message.rfind("crysta.", 0) == 0) {
                            const nb::gil_scoped_acquire locked;
                            warn_text(message);
                            return;
                        }
                        std::cerr << "Warning: " << message << "\n";
                    }));
                }
                edi::Project project = std::move(*loaded);
                // A project opened from a .zip works in the folder it was unpacked into, and save() rewrites the
                // archive from it (edi ADR-0052): the archive is its location.
                if (edi::is_project_archive(where)) {
                    project.path = project.scan_data_root;
                    project.scan_data_root.clear();
                    project.archive = core_path(std::filesystem::absolute(directory));
                }
                return project;
            },
            "directory"_a,
            "Load a COMPLETE declarative .edi project directory (structures/, experiments/, "
            "analysis/) — THE ONE LOADER.\n\n"
            "The project's own contents select the mode (owner ruling: one loader, project "
            "contents select calculate vs fit): an experiment declaring an embedded _data loop is "
            "fit-ready and a successful return proves non-empty, finite, positive-sigma measured "
            "data on that bank; one declaring _data_range.<axis>_min/_max/_step is "
            "calculation-only and carries a generated grid instead (the data postconditions do "
            "not apply); declaring neither, or both, raises edi.IoError naming the offending "
            "file. A partially-loaded project is unrepresentable; after a fit-ready load, "
            "fit()/fit_joint() can be called with no arguments and cannot fail for a data "
            "reason.")
        // ADR-0036 §7: the report's settings (reports/report.edi, analysis/analysis.edi), each None until stated,
        // and its run-time entry points; the `project.report` facade (lib/edi) is their Python surface.
        .def_rw("_report_html", &edi::Project::report_html)
        .def_rw("_report_pdf", &edi::Project::report_pdf)
        .def_rw("_report_cif", &edi::Project::report_cif)
        .def_rw("_report_html_offline", &edi::Project::report_html_offline)
        .def_prop_rw(
            "_report_excluded", [](const edi::Project& self) { return self.report_excluded; },
            [](edi::Project& self, std::optional<std::string> keys) {
                if (keys) {
                    edi::check_report_setting("_report.excluded", *keys);
                }
                self.report_excluded = std::move(keys);
            })
        .def_prop_rw(
            "_correlation_threshold", [](const edi::Project& self) { return self.correlation_threshold; },
            [](edi::Project& self, std::optional<double> threshold) {
                if (threshold) {
                    edi::check_report_setting("_correlation_chart.threshold", report_number_text(*threshold));
                }
                self.correlation_threshold = threshold;
            })
        .def_prop_rw(
            "_pattern_x_axis", [](const edi::Project& self) { return self.pattern_x_axis; },
            [](edi::Project& self, std::optional<std::string> axis) {
                if (axis) {
                    edi::check_report_setting("_pattern_chart.x_axis", *axis);
                }
                self.pattern_x_axis = std::move(axis);
            })
        .def(
            "_report_model",
            [](edi::Project& self, std::optional<bool> offline, std::optional<std::string> x_axis,
               std::optional<double> correlation_threshold, std::optional<std::vector<std::string>> excluded,
               std::optional<std::string> colour_scheme, std::optional<std::string> correlation_experiment) {
                calculate_for_report(self);
                const edi::ReportOverrides overrides =
                    report_overrides(offline, std::move(x_axis), correlation_threshold, std::move(excluded),
                                     std::move(colour_scheme), std::move(correlation_experiment));
                return edi::build_report(self, edi::effective_report_options(self, overrides));
            },
            "offline"_a = nb::none(), "x_axis"_a = nb::none(), "correlation_threshold"_a = nb::none(),
            "excluded"_a = nb::none(), "colour_scheme"_a = nb::none(), "correlation_experiment"_a = nb::none())
        .def(
            "_report_html_text",
            [](edi::Project& self, const std::filesystem::path& data_dir, std::optional<bool> offline,
               std::optional<std::string> x_axis, std::optional<double> correlation_threshold,
               std::optional<std::vector<std::string>> excluded, std::optional<std::string> colour_scheme,
               std::optional<std::string> correlation_experiment) {
                calculate_for_report(self);
                const edi::ReportOverrides overrides =
                    report_overrides(offline, std::move(x_axis), correlation_threshold, std::move(excluded),
                                     std::move(colour_scheme), std::move(correlation_experiment));
                const edi::ReportModel model = edi::build_report(self, edi::effective_report_options(self, overrides));
                return edi::report_html(model, report_libraries(self, overrides, data_dir));
            },
            "data_dir"_a, "offline"_a = nb::none(), "x_axis"_a = nb::none(), "correlation_threshold"_a = nb::none(),
            "excluded"_a = nb::none(), "colour_scheme"_a = nb::none(), "correlation_experiment"_a = nb::none())
        // Save structure as CIF, Save data as CSV and the files a scan's export writes (ADR-0145), for the tests.
        .def("_structure_cif_text",
             [](edi::Project& self, std::size_t index) {
                 return edi::cif_report_file(edi::cif_structure_text(self, index));
             },
             "index"_a)
        .def("_experiment_csv", &edi::experiment_csv, "index"_a)
        .def("_save_scan_patterns",
             [](const edi::Project& self, const std::filesystem::path& folder) {
                 const edi::PatternsWritten written = edi::export_scan_patterns(
                     edi::ScanPatterns(self), [&folder](const std::string& name, const std::string& text) {
                         edi::write_pattern_file(core_path(folder), {}, name, text);
                     });
                 return nb::make_tuple(written.files, written.failed);
             },
             "folder"_a)
        .def("_report_cif_text", [](edi::Project& self) { return edi::cif_report_file(edi::cif_report_text(self)); })
        .def("_refuse_report_of_mixed_displacements", &edi::refuse_report_of_mixed_displacements)
        .def(
            "_report_save",
            [](edi::Project& self, const std::filesystem::path& data_dir, std::optional<bool> offline,
               std::optional<std::string> x_axis, std::optional<double> correlation_threshold,
               std::optional<std::vector<std::string>> excluded, std::optional<std::string> colour_scheme,
               std::optional<std::string> correlation_experiment) {
                // Asked before the calculation, which clears the pattern shown.
                edi::refuse_report_of_mixed_displacements(self);
                calculate_for_report(self);
                const edi::ReportOverrides overrides =
                    report_overrides(offline, std::move(x_axis), correlation_threshold, std::move(excluded),
                                     std::move(colour_scheme), std::move(correlation_experiment));
                const edi::ReportSaveResult result =
                    edi::save_report(self, overrides, report_libraries(self, overrides, data_dir));
                std::vector<std::string> written;
                written.reserve(result.written.size());
                for (const std::string& file : result.written) written.push_back(python_path_text(file));
                return std::make_pair(written, result.pdf_left);
            },
            "data_dir"_a, "offline"_a = nb::none(), "x_axis"_a = nb::none(), "correlation_threshold"_a = nb::none(),
            "excluded"_a = nb::none(), "colour_scheme"_a = nb::none(), "correlation_experiment"_a = nb::none())
        .def(
            "_report_states",
            [](edi::Project& self, const std::filesystem::path& data_dir) {
                calculate_for_report(self);
                std::vector<std::tuple<std::string, std::string, std::string>> states;
                for (const edi::ReportFileState& state :
                     edi::report_file_states(self, report_libraries(self, {}, data_dir))) {
                    states.emplace_back(state.name, state.format, state.state);
                }
                return states;
            },
            "data_dir"_a)
        .def(
            "save_as",
            [](edi::Project& self, const std::filesystem::path& directory) {
                warn_unfitted_edits(self);
                // edi NARRATES its saves (the display facade is edi's, R6); the write itself
                // is delegated to crysta's silent writer (:save_project validates and hands
                // over).
                nb::module_::import_("builtins").attr("print")(
                    "Saving project to '" + utf8_text(directory) + "'");
                const edi::UnsavedCorrelations left_out;
                // A path ending in .h5 or .zip saves the project as that one file (ADR-0052, ADR-0130). It then
                // works from a temporary folder, as a project loaded from that file does, and save() rewrites it.
                std::string suffix = directory.extension().string();
                suffix = edi::ascii_lower(std::move(suffix));
                if (suffix == ".h5" || suffix == ".zip") {
                    refuse_taken_name(new_name_target(directory));
                    warn_missing_files(self);
                    save_archive_then_adopt(self, archive_stage(),
                                            core_path(new_name_target(directory)), true);
                } else {
                    refuse_taken_name(new_name_target(directory));
                    warn_missing_files(self);
                    save_to_new_folder(self, directory);
                }
                warn_unsaved(left_out);
            },
            "directory"_a,
            "Write the project out as a .edi project directory and remember it (inverse of "
            "load). The project then holds the values its files hold, as a reopen reads them. A project "
            "opened from a .zip is in that folder from now on, and its archive is left as it was. A path "
            "ending in .h5 or .zip writes the project as that one file, a NeXus file or a zip archive, "
            "and later saves rewrite it, as for a project loaded from such a file. Only a name nothing holds is "
            "written: an existing folder or file, an empty folder and the project's own earlier place included, is "
            "refused and left as it is; use save() for the open project.")
        .def(
            "_save_as_new_archive",
            [](edi::Project& self, const std::filesystem::path& archive) {
                warn_unfitted_edits(self);
                warn_missing_files(self);
                save_archive_then_adopt(self, archive_stage(),
                                        core_path(std::filesystem::absolute(archive)), true);
            },
            "archive"_a,
            "Internal: Save As one .zip or .h5 file at a name nothing holds; refuses, writing nothing there, when "
            "another writer has made it meanwhile.")
        .def(
            "_background_estimates_due",
            [](const edi::Project& self) { return edi::background_estimates_due(self); },
            "Internal: whether the next calculation estimates a background.")
        .def(
            "_undo_fit",
            [](edi::Project& self) {
                // Undo the last fit — restore the persisted start state, clear the snapshot,
                // report (restored ids, was_no_op). The CLI's undo verb.
                const edi::UndoFitOutcome outcome = edi::undo_fit(self);
                return nb::make_tuple(outcome.restored_parameters, outcome.was_no_op);
            },
            "Internal: undo the last fit (restored slot ids, was_no_op).")
        .def("_scan_unfitted_reason", &edi::scan_unfitted_reason,
             "Internal: why the scan fitted none of its files, else empty (edi fit's exit code).")
        .def(
            "_scan_notes",
            [](edi::Project& self) {
                const edi::ScanNotesReport report = edi::scan_notes_report(self);
                nb::list refused;
                for (const auto& [file, why] : report.refused) {
                    refused.append(nb::make_tuple(file, why));
                }
                nb::dict out;
                out["skipped"] = report.skipped;
                out["negative_points"] = report.negative_points;
                out["refused"] = refused;
                nb::list empty;
                for (const std::string& file : report.empty) {
                    empty.append(file);
                }
                out["empty"] = empty;
                return out;
            },
            "Internal: the scan's skipped and refused files as its results index reads them (edi fit's "
            "summary). Raises ValueError when the results or analysis/scan-notes.csv break their rules.")
        .def(
            "_dry_run_into",
            [](edi::Project& self, const std::filesystem::path& directory) {
                // The CLI's --dry. What a fit writes lands under
                // `directory` (the project's path from here on; a scan's analysis/results*.csv),
                // while a scan's data are read in place from the directory this project was
                // loaded from — never copied.
                const std::string where = core_path(directory);
                if (self.path.empty() && self.scan_data_root.empty()) {
                    throw std::invalid_argument(
                        "this project has no directory (never loaded or saved): nothing to run "
                        "dry against");
                }
                // A project opened from an archive already reads its data from the unpacked folder.
                if (!self.path.empty()) {
                    self.scan_data_root = self.path;
                }
                self.path = where;
                self.metadata.path = self.path;
                // A dry run writes nothing back: an archive the project came from is not its output.
                self.archive.clear();
            },
            "directory"_a,
            "Internal: route this project's fit outputs into `directory` and read scan data in "
            "place (the CLI's --dry).")
        .def(
            "_save_as_silent",
            [](edi::Project& self, const std::filesystem::path& directory) {
                // The CLI's --output: save_as without the narration line, so the machine channel's
                // stdout stays the record.
                const std::string where = core_path(directory);
                save_project_advancing_last_modified(self, where, false, edi::kOverwriteCommand);
                edi::adopt_save_location(self, where);
                self.archive.clear();
            },
            "directory"_a, "Internal: save_as without narration (the CLI's --output).")
        .def(
            "_export_project",
            [](const edi::Project& self, const std::string& program, const std::filesystem::path& directory,
               bool fixed) { return edi::export_project(program, self, core_path(directory), fixed); },
            "program"_a, "directory"_a, "fixed"_a = false,
            "Internal: write the project for another program, as the app's Export does.")
        .def(
            "export_zip",
            [](edi::Project& self, const std::filesystem::path& archive) {
                // edi ADR-0052: the project's folder as one .zip, the same archive every surface writes. A project
                // opened from an archive exports the folder it was unpacked into; one with no folder yet is written
                // to a temporary folder first. Both lock waits, for the name and for the folder the archive is read
                // from, may wait for another Python thread, so they run without the interpreter.
                warn_missing_files(self);
                const nb::gil_scoped_release unlocked;
                edi::require_same_place(self);
                std::string folder = !self.path.empty() ? self.path : self.scan_data_root;
                if (folder.empty()) {
                    folder = edi::fresh_archive_directory("export");
                    edi::Project written = self;
                    edi::save_settled_project(written, folder);
                }
                const std::filesystem::path target = new_name_target(archive);
                refuse_taken_name(target);
                // The open project's checksums of its outside files too: its folder's text keeps none (ADR-0069).
                publish_to_new_name(target, [&] {
                    edi::detail::write_project_archive_fresh(folder, core_path(target), self, own_place(self));
                });
            },
            "archive"_a,
            "Write the project's folder, as last saved and with its reports, as one .zip archive at `archive` "
            "(build and cache files left out), a name nothing holds. Project.load opens it again, as the app's Open "
            "does.")
        .def(
            "_save_silent",
            [](edi::Project& self, bool overwrite, bool fitted) {
                // The machine channel's persistence — the write without the narration line, so
                // `python -m edi fit --report machine` stdout stays the versioned record and
                // nothing else (byte-comparable with `crysta fit`).
                if (self.path.empty()) {
                    throw std::invalid_argument(
                        "this project has no directory yet (never loaded or saved): use "
                        "save_as(directory) first");
                }
                const edi::UnsavedCorrelations left_out;
                try {
                    if (!self.archive.empty()) {
                        resave_archive(self, overwrite, edi::kOverwriteCommand,
                                       "Run the command again with --overwrite to remove them");
                    } else {
                        save_project_advancing_last_modified(self, self.path, overwrite, edi::kOverwriteCommand);
                    }
                } catch (const edi::ChangedElsewhere& refusal) {
                    if (!fitted) throw;
                    throw edi::IoError(
                        edi::keep_fit_beside(self, self.archive.empty() ? self.path : self.archive, refusal));
                }
                return left_out.note();
            },
            "overwrite"_a = false, "fitted"_a = false,
            "Internal: write the project back silently (the machine channel's save). With `fitted`, a save refused "
            "for another program's changes keeps the project in a new folder beside its own. Returns what it left out, "
            "for the command to say.")
        .def(
            "_save_fitted",
            [](edi::Project& self, edi::FitResultBase& outcome, bool overwrite) {
                const edi::UnsavedCorrelations left_out;
                try {
                    save_project_advancing_last_modified(self, self.path, overwrite, edi::kOverwriteCommand);
                } catch (const edi::ChangedElsewhere& refusal) {
                    throw edi::IoError(edi::keep_fit_beside(self, self.path, refusal, &outcome));
                }
                (void)edi::take_saved_outcome(self, outcome);
                return left_out.note();
            },
            "outcome"_a, "overwrite"_a = false,
            "Internal: write a fitted project folder back silently; `outcome` takes how the fit ended at the values the "
            "files hold. The commands report the fit after it. Returns what it left out, for the command to say.")
        .def(
            "save",
            [](edi::Project& self, bool overwrite) {
                if (self.path.empty()) {
                    throw std::invalid_argument(
                        "this project has no directory yet (never loaded or saved): use "
                        "save_as(directory) first");
                }
                const std::string advice =
                    "Use save_as with another name to keep both, or save(overwrite=True) to save over them";
                warn_unfitted_edits(self);
                nb::module_::import_("builtins").attr("print")(
                    "Saving project to '" + python_path_text(self.archive.empty() ? self.path : self.archive) + "'");
                const edi::UnsavedCorrelations left_out;
                // review-32 F2 +: advance before the write, roll back on failure.
                // A project opened from a .zip or .h5: the archive is rewritten from a copy of the folder it works in,
                // and the project takes the saved state only once the archive is written (edi ADR-0052).
                if (!self.archive.empty()) {
                    resave_archive(self, overwrite, advice,
                                   "Use save_as with another name: this archive then stays as it is. "
                                   "save(overwrite=True) removes them");
                } else {
                    save_project_advancing_last_modified(self, self.path, overwrite, advice);
                }
                warn_unsaved(left_out);
            },
            nb::kw_only(), "overwrite"_a = false,
            "Write the project back to where it is: the directory it was loaded from or last saved to, or the "
            ".zip it was loaded from, rewritten whole. The project then holds the values its files hold, as a "
            "reopen reads them. Raises edi.IoError, naming the files and writing nothing, when another program "
            "changed them since the project was loaded or last saved, or when the .zip also holds files beside the "
            "project, which a rewrite would remove. overwrite=True saves all the same.")
        .def_prop_ro(
            "location",
            [](const edi::Project& self) -> nb::object {
                const std::string& where = self.archive.empty() ? self.path : self.archive;
                if (where.empty()) {
                    return nb::none();
                }
                return nb::cast(std::filesystem::path(where));
            },
            "Where save() writes, as a Path: the project's directory, or the .zip it was loaded from (edi "
            "ADR-0052); None for a project never loaded or saved.")
        .def(
            "calculate",
            [](edi::Project& self) {
                prepare_linked(self);  // every entry that reads measured data checks its links first
                edi::read_linked_scan_start(self);
                // The model is the single source of truth — no grid, bank, cutoff or
                // scattering argument exists; the result is read from
                // experiment.data.intensity_calc.
                warn_dependents(self);  // a stale free flag on a dependent warns, as crysta's does
                nb::gil_scoped_release nogil;
                self.calculate();
            },
            "Forward-calculate every experiment from the model alone (diffraction-lib "
            "Analysis.calculate): inputs are read from the project and the result is written "
            "into each experiment's data.intensity_calc.")
        // The one-call forms: refine against the project's OWN embedded data — the only public
        // shape (the explicit-data overloads are retired).
        .def(
            "fit",
            [](edi::Project& self, const std::optional<nb::callable>& on_iteration,
               const std::optional<nb::callable>& on_start,
               const std::optional<nb::callable>& should_cancel) {
                prepare_linked(self);  // every entry that reads measured data checks its links first
                warn_dependents(self);
                return fit_with_callbacks(
                    on_iteration, on_start, should_cancel,
                    [&](const edi::IterationCallback& cb, const edi::PreambleCallback& pre,
                        const edi::CancelCallback& cancel) {
                        return self.fit(cb, pre, cancel);
                    });
            },
            "on_iteration"_a = nb::none(), "on_start"_a = nb::none(),
            "should_cancel"_a = nb::none(),
            "Whole-fit refinement against the project's own embedded measured data — the one-call "
            "form: the bank's data comes from the model, so the caller assembles nothing. `on_start` is an optional one-shot "
            "preamble subscriber, fired once before iteration 1 with the FitPreamble (bank names, "
            "point counts, free count, pre-fit record) — the live-streaming header seam. Raises "
            "ValueError if this experiment carries no measured data — a calculation-only or "
            "hand-assembled experiment (impossible for a fit-ready load). `should_cancel` is polled between iterations; true, or a "
            "KeyboardInterrupt raised in any callback, stops the fit cleanly with a CANCELLED "
            "result.")
        .def(
            "fit_joint",
            [](edi::Project& self, const std::optional<nb::callable>& on_iteration,
               const std::optional<nb::callable>& on_start,
               const std::optional<nb::callable>& should_cancel) {
                prepare_linked(self);  // every entry that reads measured data checks its links first
                warn_dependents(self);
                return fit_with_callbacks(
                    on_iteration, on_start, should_cancel,
                    [&](const edi::IterationCallback& cb, const edi::PreambleCallback& pre,
                        const edi::CancelCallback& cancel) {
                        return self.fit_joint(cb, pre, cancel);
                    });
            },
            "on_iteration"_a = nb::none(), "on_start"_a = nb::none(),
            "should_cancel"_a = nb::none(),
            "Joint multi-bank refinement against every bank's own embedded measured data — the "
            "one-call form: each pattern comes from the model. `on_start` fires once before iteration 1 with the FitPreamble. Raises "
            "ValueError if any bank carries no measured data — a calculation-only or "
            "hand-assembled experiment (impossible for a fit-ready load). `should_cancel` is polled between iterations; true, or a "
            "KeyboardInterrupt raised in any callback, stops the fit cleanly with a CANCELLED "
            "result.")
        .def(
            "fit_sequence",
            [](edi::Project& self, const std::optional<nb::dict>& scope, const std::optional<nb::dict>& givens,
               const std::optional<nb::callable>& on_iteration, const std::optional<nb::callable>& should_cancel) {
                prepare_linked(self);  // every entry that reads measured data checks its links first
                const auto json = nb::module_::import_("json");
                const auto text = [&](const std::optional<nb::dict>& value) {
                    return value ? nb::cast<std::string>(json.attr("dumps")(*value)) : std::string();
                };
                const auto options = edi::fit_sequence_options(text(scope), text(givens));
                std::shared_ptr<nb::callable> it_anchor = make_callback_anchor(on_iteration);
                std::shared_ptr<nb::callable> cn_anchor = make_callback_anchor(should_cancel);
                auto cancel = std::make_shared<CancelState>();
                edi::FitSequenceCallbacks callbacks;
                callbacks.on_iteration = iteration_trampoline(it_anchor, cancel);
                callbacks.should_cancel = cancel_trampoline(cn_anchor, cancel);
                edi::FitSequenceReport report;
                {
                    nb::gil_scoped_release release;
                    report = edi::run_fit_sequence(self, options, callbacks);
                    // The pattern left beside the record is the fitted one, as the app leaves it: a due background
                    // estimate waits for the next calculation.
                    if (!report.project_restored) self.refresh_calculated_pattern(edi::DueEstimates::Defer);
                }
                if (report.result) warn_of_old_results(*report.result);
                nb::object result = json.attr("loads")(edi::fit_sequence_report_json(report));
                result["table"] = edi::fit_sequence_report_text(report);
                result["notes"] = fit_note_rows(edi::fit_notes(self, &report));
                nb::list steps;
                for (const auto& step : edi::fit_steps(self, report)) {
                    nb::dict row;
                    row["number"] = step.number;
                    row["mark"] = step.mark;
                    row["text"] = step.text;
                    row["chi_square"] = step.chi_square;
                    row["reason"] = step.reason;
                    steps.append(row);
                }
                result["steps"] = steps;
                return result;
            },
            "scope"_a = nb::none(), "givens"_a = nb::none(), "on_iteration"_a = nb::none(),
            "should_cancel"_a = nb::none(),
            "Runs Auto fit (ADR-0124), the one the app and the assistant run. The free parameters are fitted at once, twice "
            "when a scale is free, and the lower end stays; when that fails, or nothing is free, they are fitted in groups: "
            "the profile, the structure, then everything. With nothing free it also tries the corrections the data may "
            "need. A term the data do not tell is held. `scope` is "
            "{'experiments': [...]}; `givens` is {'fixed': [...], 'subset': [...], 'anchors': [...], "
            "'keep_distinct_adp': bool}, parameter paths as fit results name them. Returns the report as a dict, "
            "with its plain-text table under 'table', the lines the app shows below its result tables under 'notes' and "
            "the steps in plain words under 'steps'. A completed run or a hand-back leaves the last accepted "
            "state on the project; a cancellation or a refusal leaves it unchanged. Raises ValueError for an unknown "
            "scope member or given.")
        .def(
            "fit_sequential",
            [](edi::Project& self, const std::optional<nb::callable>& on_iteration,
               const std::optional<nb::callable>& on_start,
               const std::optional<nb::callable>& on_scan_start,
               const std::optional<nb::callable>& on_file_complete,
               const std::optional<nb::callable>& should_cancel) {
                prepare_linked(self);  // every entry that reads measured data checks its links first
                warn_dependents(self);
                return fit_with_scan_callbacks(
                    on_iteration, on_start, on_scan_start, on_file_complete, should_cancel,
                    [&](const edi::IterationCallback& cb, const edi::PreambleCallback& pre,
                        const edi::ScanStartCallback& scan_start,
                        const edi::FileCompleteCallback& file_complete,
                        const edi::CancelCallback& cancel) {
                        return self.fit_sequential(cb, pre, scan_start, file_complete, cancel);
                    });
            },
            "on_iteration"_a = nb::none(), "on_start"_a = nb::none(),
            "on_scan_start"_a = nb::none(), "on_file_complete"_a = nb::none(),
            "should_cancel"_a = nb::none(),
            "Sequential scan refinement — the one native entry point the `sequential` "
            "fitting mode delegates to: crysta's own driver fits the declared "
            "_sequential_fit.data_dir files one after another against the single template "
            "experiment, carries each fit's converged values into the next, and appends one "
            "analysis/results.csv row per newly fitted file (resume: a completed scan adds zero "
            "rows). Raises ValueError unless the fitting mode is exactly 'sequential', the "
            "project was loaded or saved (it needs a directory), and the scan block is declared. "
            "`on_start` never fires: the per-file preambles belong to the per-file fits. "
            "`on_scan_start` fires once with the ScanPreamble (walk total + the "
            "already-committed resume rows); `on_file_complete` fires once per file completed "
            "during this call, with its committed "
            "results.csv row's facts; `on_iteration` receives the scan-level renumbered records "
            "the history collects. `should_cancel` is polled between iterations; true, or a "
            "KeyboardInterrupt raised in any callback, stops the fit cleanly with a CANCELLED "
            "result.")
        .def(
            "fit_independent",
            [](edi::Project& self, const std::optional<nb::callable>& on_iteration,
               const std::optional<nb::callable>& on_start,
               const std::optional<nb::callable>& on_scan_start,
               const std::optional<nb::callable>& on_file_complete,
               const std::optional<nb::callable>& should_cancel) {
                prepare_linked(self);  // every entry that reads measured data checks its links first
                warn_dependents(self);
                return fit_with_scan_callbacks(
                    on_iteration, on_start, on_scan_start, on_file_complete, should_cancel,
                    [&](const edi::IterationCallback& cb, const edi::PreambleCallback& pre,
                        const edi::ScanStartCallback& scan_start,
                        const edi::FileCompleteCallback& file_complete,
                        const edi::CancelCallback& cancel) {
                        return self.fit_independent(cb, pre, scan_start, file_complete, cancel);
                    });
            },
            "on_iteration"_a = nb::none(), "on_start"_a = nb::none(),
            "on_scan_start"_a = nb::none(), "on_file_complete"_a = nb::none(),
            "should_cancel"_a = nb::none(),
            "Independent scan refinement — the native entry point the 'independent' "
            "fitting mode delegates to. Identical to `fit_sequential` except where each file's "
            "fit STARTS: every file is fitted from the same initial parameters, so each row is "
            "what fitting that file alone against the untouched project produces. Both scan modes "
            "execute serially. Raises ValueError unless the fitting mode is exactly 'independent'. "
            "Carries the same scan-event subscribers as `fit_sequential`. `should_cancel` is polled between iterations; true, or a "
            "KeyboardInterrupt raised in any callback, stops the fit cleanly with a CANCELLED "
            "result.")
        .def(
            "fit_joint_scan",
            [](edi::Project& self, const std::optional<nb::callable>& on_iteration,
               const std::optional<nb::callable>& on_start,
               const std::optional<nb::callable>& on_scan_start,
               const std::optional<nb::callable>& on_file_complete,
               const std::optional<nb::callable>& should_cancel) {
                prepare_linked(self);  // every entry that reads measured data checks its links first
                warn_dependents(self);
                return fit_with_scan_callbacks(
                    on_iteration, on_start, on_scan_start, on_file_complete, should_cancel,
                    [&](const edi::IterationCallback& cb, const edi::PreambleCallback& pre,
                        const edi::ScanStartCallback& scan_start,
                        const edi::FileCompleteCallback& file_complete,
                        const edi::CancelCallback& cancel) {
                        return self.fit_parametric(cb, pre, scan_start, file_complete, cancel);
                    });
            },
            "on_iteration"_a = nb::none(), "on_start"_a = nb::none(),
            "on_scan_start"_a = nb::none(), "on_file_complete"_a = nb::none(),
            "should_cancel"_a = nb::none(),
            "The joint fit of a scan: every file of the scan in one fit, the shared parameters "
            "(Parameter.shared) one value for all files. Rows are written as the 'independent' mode "
            "writes them. Raises ValueError unless the fitting mode is 'joint' over a declared scan.")
        // The stop rules are model state too, as crysta reads them; the setter validates the list.
        .def_prop_rw(
            "stop_rules",
            [](const edi::Project& self) {
                return self.minimizer_stop_rules.empty() ? std::string("chi_square_change shift_su")
                                                         : self.minimizer_stop_rules;
            },
            [](edi::Project& self, const std::optional<std::string>& value) {
                edi::set_minimizer_stop_rules(self, value.value_or(std::string{}));
            },
            "What ends a fit as converged: 'chi_square_change', 'shift_su' or both, separated by a space "
            "(project analysis.edi _minimizer.stop_rules). Reading gives the rules the fit uses (both when "
            "none are declared); assigning None restores that default.")
        .def_prop_rw(
            "threshold_sigma", [](const edi::Project& self) { return self.refine_ls_threshold_sigma; },
            [](edi::Project& self, std::optional<double> value) {
                edi::Edit::refine_ls_threshold_sigma(self, value)();
            },
            nb::arg().none(),
            "The single-crystal fit's limit n: only reflections with F² above n su(F²) are fitted; None fits "
            "every one (project analysis.edi _refine_ls.threshold_sigma).")
        // The descent selection is MODEL STATE, public on the engine Project exactly as
        // `fitting_mode` is; the analysis facade's `descent` property (lib/edi) delegates here.
        // The setter validates fail-closed against the linked crysta registry, naming the
        // registered set; None or the empty string clears the selection back to the engine
        // default. The getter returns the EFFECTIVE id (the engine default when nothing is
        // selected), so a reader always sees the id the next fit would run and record.
        .def_prop_rw(
            "descent",
            [](const edi::Project& self) {
                return self.descent.empty() ? edi::default_descent() : edi::current_descent_id(self.descent);
            },
            [](edi::Project& self, const std::optional<std::string>& value) {
                // The default's former id is stored under its current one.
                const std::string id = edi::current_descent_id(value.value_or(std::string{}));
                edi::validate_descent(id, "edi descent");
                self.descent = id;
            },
            "The selected descent-flow registry id — model state, resolved from the "
            "linked crysta registry (`crysta fit --list-descents` prints the same set). Reading "
            "gives the effective id (the engine default when nothing is selected); assigning an "
            "unknown id raises ValueError naming the registered set; assigning None restores "
            "the default.")
        // Review-1 F1: the explicit-data fit(grid, observed, sigma) and
        // fit_joint(patterns) overloads are gone from the public surface — the model is the
        // single source of truth for fit inputs, and an argument-bearing overload was the exact
        // seam the task retires. The C++ methods remain the internal engine seam; only the
        // one-call forms above are bound.
        ;
}
