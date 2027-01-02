// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_MODEL_HPP
#define EDI_MODEL_HPP

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include "edi/bond_rule.hpp"
#include "edi/fit_status.hpp"
#include <exception>
#include <functional>
#include <iterator>
#include <map>
#include <atomic>
#include <memory>
#include <optional>
#include <ostream>
#include <set>
#include <stdexcept>
#include <filesystem>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <type_traits>
#include <utility>
#include <vector>

// ADR-0018: edi's tables are built from crysta's columns, table cells and row anchors, shipped
// as headers in the SDK. No engine type crosses here: the engine model stays behind the adapter.
#include "crysta/anchors.hpp"
#include "crysta/column.hpp"
#include "crysta/magnetic_types.hpp"
#include "crysta/microstructure_names.hpp"
#include "crysta/schema.hpp"
#include "crysta/stamped.hpp"
#include "crysta/uncertainty.hpp"

// edi's user-facing product model (ADR-0009): Qt-free, engine-free value types the Python surface
// (E02) mirrors from diffraction-lib. It is edi's own model, insulated from crysta's engine model
// (ADR-0003 pt 5); the crysta adapter (adapter.cpp) is the only place that touches the engine.
// covers the TOF-Jorgensen calculate() path.edi/CIF file I/O is, refinement.

#include "edi/parameter_spec.hpp"

namespace crysta {
struct SingleCrystalReduction;
}  // namespace crysta

namespace edi {

// A value's uncertainty: known, unknown or none (ADR-0152).
using Uncertainty = crysta::Uncertainty;

struct SavedScanNames;
struct ProjectFiles;
struct WrittenDigits;

// The engine's file and presentation vocabulary, exposed without an engine header.
namespace microstructure {
extern const std::string_view kCategory;
extern const std::string_view kShapeCategory;
extern const std::string_view kSizeCoefficientCategory;
extern const std::string_view kStrainCoefficientCategory;
std::string label(std::string_view item);
}  // namespace microstructure

struct ExperimentBase;
struct BraggPdExperiment;
class ScanDemand;
struct Structure;
struct Cell;
struct AtomSite;
struct AtomSiteAniso;
struct AtomSiteMoment;
struct MagneticFormFactor;
struct ModeAmplitude;
class Project;
class ItemKey;
struct Parameter;
// ADR-0129: check the whole instrument table before an experiment enters a project.
void check_resolution_table(const ExperimentBase& experiment, const std::string& where);
// ADR-0020: the publication transaction, declared in edi/calculation.hpp.
struct WorkSnapshot;
struct WorkStamps;
struct CalculationResult;
enum class PublishOutcome : std::uint8_t;

namespace detail {

// The structure a one-row category (its cell, its space group) belongs to, set by the structure
// itself. A copy starts unheld and an assignment keeps the target's own, so a cell or setting
// copied into another structure never points back at the first.
struct HolderSlot {
    Structure* structure = nullptr;
    HolderSlot() noexcept = default;
    HolderSlot(const HolderSlot& /*other*/) noexcept {}
    // NOLINTNEXTLINE(bugprone-unhandled-self-assignment,cert-oop54-cpp): keeps its own holder, so self-assignment is a no-op
    HolderSlot& operator=(const HolderSlot& /*other*/) noexcept { return *this; }  // cppcheck-suppress operatorEqVarError ; keeps its own holder and links
    ~HolderSlot() = default;
    friend bool operator==(const HolderSlot& /*a*/, const HolderSlot& /*b*/) noexcept { return true; }
};

class KeyedBase;
// Renames every link and texture row of `project` that names the structure `from` to `to`, all or
// none (defined after Project).
inline void rename_structure_links(Project& project, const std::string& from, const std::string& to);
// The same for the scan, set and dataset rows that name the experiment `from`.
inline void rename_experiment_rows(Project& project, const std::string& from,
                                   const std::string& to);
// The parameter names a structure's or an experiment's rename changes (io.cpp's slot walk), old to new: the block's
// own parameters and, for a structure, its links' and texture rows', by their unique names and, apart, by their
// `_fit_parameter.id` spellings. A name no current parameter has (a correlation's history) is renamed by its place
// in the address: `<block>.<category>.…` for a category of the renamed kind, and for a structure also
// `<experiment>.linked_structure.<structure>.<field>` and `.preferred_orientation.…`.
struct ParameterRenames {
    std::map<std::string, std::string> unique;
    std::map<std::string, std::string> compact;
    std::set<std::string> current_unique;
    std::set<std::string> current_compact;
    bool structure = false;
    std::string from;
    std::string to;
    std::optional<std::string> operator()(const std::string& name) const;
};
ParameterRenames parameter_renames(const Project& project, const char* kind, const ItemKey& key, const std::string& to);
// Renames a parameter wherever the project keeps its name; `renamed` maps a name to its new
// spelling, or to nothing.
template <typename Renamed>
void follow_parameter_renames(Project& project, const Renamed& renamed);

// The membership record an ItemVec owns and its attached items share. Items hold it STRONGLY —
// ADR-0013 prohibits production weak references — and the collection revokes it (owner =
// nullptr) in its destructor and re-points it in its move operations, so a held item that outlives
// its collection (ADR-0012 §1) can never reach it.
struct Membership {
    const KeyedBase* owner = nullptr;
};

// ADR-0012: whether a row is held by its collection, as the row and each of its parameter
// categories see it — a share of the collection's membership record, which the collection sets on
// insertion and removes on removal. A row a collection once held stays marked, so a detached row
// (removed, or its collection destroyed) is distinguishable from one no collection ever held. The
// link belongs to the object that carries it, never to its value: a copy starts unlinked and an
// assignment keeps its own.
class RowLink {
   public:
    RowLink() = default;
    RowLink(const RowLink&) noexcept {}
    // NOLINTNEXTLINE(bugprone-unhandled-self-assignment,cert-oop54-cpp): keeps its own link, so self-assignment is a no-op
    RowLink& operator=(const RowLink&) noexcept { return *this; }
    ~RowLink() = default;

    bool attached() const noexcept { return record_ != nullptr && record_->owner != nullptr; }
    bool detached() const noexcept { return held_ && !attached(); }
    const Membership* record() const noexcept { return record_.get(); }

    void link(const std::shared_ptr<Membership>& record) noexcept {
        record_ = record;
        held_ = true;
    }
    void unlink() noexcept { record_.reset(); }

   private:
    std::shared_ptr<Membership> record_;
    bool held_ = false;
};

// An object's identity as a calculation input — a process-unique number each row and data node is
// born with, which a copy does not share and an assignment renews. So a replacement or a whole
// assignment is a write the currentness record sees even when every value is equal
// (ExperimentBase::computed_current).
class Epoch {
   public:
    Epoch() noexcept : value_(next()) {}
    Epoch(const Epoch& /*other*/) noexcept : value_(next()) {}
    // NOLINTNEXTLINE(bugprone-unhandled-self-assignment,cert-oop54-cpp) — every assignment renews
    Epoch& operator=(const Epoch& /*other*/) noexcept {
        value_ = next();
        return *this;
    }
    ~Epoch() = default;
    std::uint64_t value() const noexcept { return value_; }

   private:
    static std::uint64_t next() noexcept {
        static std::atomic<std::uint64_t> counter{0};
        return counter.fetch_add(1, std::memory_order_relaxed) + 1;
    }
    std::uint64_t value_;
};

// Which structure or experiment an object is, for a step of the history (edi ADR-0149): the same in every copy of the
// project, and kept when another structure is assigned into it. A copy added beside its source gets its own before a
// step names either (history.cpp).
class EntityId {
   public:
    EntityId() noexcept : value_(next()) {}
    EntityId(const EntityId&) noexcept = default;
    // NOLINTNEXTLINE(bugprone-unhandled-self-assignment,cert-oop54-cpp): an object stays itself
    EntityId& operator=(const EntityId& /*other*/) noexcept { return *this; }  // cppcheck-suppress operatorEqVarError
    ~EntityId() = default;
    std::uint64_t value() const noexcept { return value_; }
    void renew() noexcept { value_ = next(); }
    // Makes this the object a step names, put back into the project.
    void take(std::uint64_t entity) noexcept { value_ = entity; }

   private:
    static std::uint64_t next() noexcept {
        static std::atomic<std::uint64_t> counter{0};
        return counter.fetch_add(1, std::memory_order_relaxed) + 1;
    }
    std::uint64_t value_;
};

// ADR-0018: the row of an object's non-loop categories. Its token comes from the process-wide
// counter crysta's tables use and is never reused. The non-loop categories of one object are one
// row, split by category, and the token names that row in each. A copy is a new row with a new
// token, as every edi identity is new on a copy; an assignment replaces the row's content and
// keeps the target's token.
class CategoryRow {
   public:
    CategoryRow() noexcept = default;
    CategoryRow(const CategoryRow& /*other*/) noexcept {}
    // NOLINTNEXTLINE(bugprone-unhandled-self-assignment,cert-oop54-cpp) — keeps its own token
    CategoryRow& operator=(const CategoryRow& /*other*/) noexcept { return *this; }
    ~CategoryRow() = default;
    crysta::RowToken token() const noexcept { return token_; }

   private:
    crysta::RowToken token_ = crysta::next_row_token();
};

// ADR-0018 §1 and §4: a table's columns, as the cells of its rows reach them. A loop table stores
// every cell of its rows in a typed value column, `crysta::Column<V>`, one for each column of its
// schema (a parameter is five columns), in row order. `values` are those columns in schema order,
// each the `crysta::Column<V>` of its cell's value type; `columns` are their stamps, and `newest`
// is the newest write to any cell the table holds.
//
// The item of a row keeps a read image of the row's cells, as a field that holds a loop in one
// cell keeps a read image of the table behind it. The image is what a read by reference returns,
// so that reference stays valid and current for as long as the item lives: in a table, out of
// one, and in several. Every write to a cell writes the image and the cell's column in every
// table that holds the row, in one step (`RowHold::write`).
struct TableNotes {
    std::vector<void*> values;
    std::vector<std::uint64_t> columns;
    std::uint64_t newest = 0;

    void note(std::size_t column, std::uint64_t identity) noexcept {
        columns[column] = std::max(columns[column], identity);
        newest = std::max(newest, identity);
    }
};
// One holding of a row: the table, and the row's position in it.
struct Holding {
    TableNotes* table = nullptr;
    std::size_t row = 0;
};
// The tables that hold one row, with one entry for each time a table holds it: an unkeyed table
// admits a row that another table holds, and the same row twice (ADR-0012 §1). The cells of the
// row point here for as long as any table holds it.
struct RowHold : std::enable_shared_from_this<RowHold> {
    std::vector<Holding> tables;

    // A write of a cell: its value goes to the cell's column at every position the row has, in
    // every table that holds it, and each of those tables notes the write. `V` is the column's
    // value type. Writing a number, a flag or an optional of one cannot fail. Copying a text can
    // fail to allocate, and that ends the program rather than leave a column that disagrees with
    // its row.
    template <typename V>
    // NOLINTNEXTLINE(bugprone-exception-escape): only libc++'s container growth past max_size() raises length_error here
    void write(std::size_t column, std::uint64_t identity, const V& value) const noexcept {
        for (const Holding& held : tables) {
            static_cast<crysta::Column<V>*>(held.table->values[column])->write(held.row, value);
            held.table->note(column, identity);
        }
    }
};
// The value type of a cell's column: the cell's own, except a flag, which a column holds as a
// byte, because a column's buffer is one contiguous array and a vector of flags is none.
template <typename U>
struct ColumnValue {
    using type = U;
};
template <>
struct ColumnValue<bool> {
    using type = std::uint8_t;
};
class CellHold;

// The table behind a recording field that holds a loop category in one cell: crysta's, for a
// vector of pairs and for a map. A carried loop (CarriedLoop) keeps its item names as one string
// column and its cells as one string column for each carried column.
struct CarriedNames {
    static constexpr bool kTable = true;
    crysta::Column<std::string> names;

    std::size_t rows() const noexcept { return names.size(); }
    static CarriedNames of(const std::vector<std::string>& image) {
        return CarriedNames{crysta::Column<std::string>(image)};
    }
};
struct CarriedCells {
    static constexpr bool kTable = true;
    std::vector<crysta::Column<std::string>> columns;

    std::size_t rows() const noexcept { return columns.empty() ? 0 : columns.front().size(); }
    static CarriedCells of(const std::vector<std::vector<std::string>>& image) {
        std::size_t width = 0;
        for (const std::vector<std::string>& row : image) {
            width = std::max(width, row.size());
        }
        std::vector<std::vector<std::string>> cells(width);
        for (std::vector<std::string>& column : cells) {
            column.reserve(image.size());
        }
        for (const std::vector<std::string>& row : image) {
            for (std::size_t index = 0; index < width; ++index) {
                cells[index].push_back(index < row.size() ? row[index] : std::string());
            }
        }
        CarriedCells made;
        made.columns.reserve(width);
        for (std::vector<std::string>& column : cells) {
            made.columns.emplace_back(std::move(column));
        }
        return made;
    }
};
template <typename T>
struct TableBehind {
    using type = crysta::detail::AggregateTable<T>;
};
template <>
struct TableBehind<std::vector<std::string>> {
    using type = CarriedNames;
};
template <>
struct TableBehind<std::vector<std::vector<std::string>>> {
    using type = CarriedCells;
};

template <typename T>
struct is_optional : std::false_type {};
template <typename U>
struct is_optional<std::optional<U>> : std::true_type {};

// ADR-0018 §5: whether a move took content from its source, asked of the value the destination
// holds afterwards. A move copies a number, a flag or an optional of one, and takes nothing from an
// empty text or container, so their sources stay as they were. A text or a container that is not
// empty, and an optional that holds one, was taken from its source, which the move left empty.
template <typename T>
bool move_took(const T& taken) noexcept {
    if constexpr (std::is_trivially_copyable_v<T>) {
        return false;
    } else if constexpr (is_optional<T>::value) {
        return taken.has_value() && move_took(*taken);
    } else if constexpr (requires { taken.empty(); }) {
        return !taken.empty();
    } else {
        return true;
    }
}

// ADR-0018 §5: gives `live` the content of the working copy a `modify` callback edited. `live`
// stays the object it is, and a map keeps the node of every key that stays, so a held `const`
// reference to the value, or to an element the edit kept, is valid and current.
template <typename T>
void take_edit(T& live, const T& work) {
    if constexpr (requires {
                      typename T::key_type;
                      typename T::mapped_type;
                  }) {
        for (auto row = live.begin(); row != live.end();) {
            row = work.find(row->first) != work.end() ? std::next(row) : live.erase(row);
        }
        for (const auto& [key, mapped] : work) {
            live.insert_or_assign(key, mapped);
        }
    } else {
        live = work;
    }
}

template <typename T>
inline constexpr bool reads_as_optional = is_optional<T>::value || std::is_same_v<T, crysta::Uncertainty>;

template <typename T>
concept arrow_reaches_value = is_optional<T>::value && std::is_class_v<typename T::value_type>;

template <typename T>
class Written;
template <typename T>
struct is_written : std::false_type {};
template <typename T>
struct is_written<Written<T>> : std::true_type {};
// Whether a type is a class template specialisation that names a recording field among its type
// arguments (a test framework's expression wrapper is one). A comparison with such a type would
// ask the field's comparison about itself, so the field does not offer one.
template <typename U>
struct wraps_written : std::false_type {};
template <template <typename...> class Wrapper, typename... A>
struct wraps_written<Wrapper<A...>>
    : std::bool_constant<(is_written<std::remove_cvref_t<A>>::value || ...)> {};
// A class iterator never compares with a field's value. Ruling it out first keeps the comparisons
// with other types from being considered for iterators over the field's own type, where checking
// their constraint would need that same constraint (libc++ 23's optional and destroy).
template <typename U>
concept class_iterator = std::is_class_v<U> && requires { typename U::iterator_category; };

// A model field that records its own writes. Every assignment — an equal value, a
// self-assignment and a whole-object assignment included — gives the field a new write identity
// (`written()`); a copy is a new field with an identity of its own. The structure geometry's
// freshness record encodes these identities (geometry_inputs), so a write to a geometry input
// cannot be spelled, natively or from Python, without staling the geometry: the field has no
// other way in. Reads convert to `const T&`.
//
// ADR-0018: a recording field is the cell view of edi's tables. It holds its value and its write
// identity in place, always. While a table holds the field's row, every write also tells that
// table (detail::RowHold); only a table makes it so, and a copy of a held field is held by no
// table. It offers the reads a former plain member took — the conversion, `get()`, `->` and `*`,
// an optional's and a container's const members, comparison and streaming — so a read site
// compiles unchanged. No non-const reference to the value exists: a write is an assignment, a
// compound assignment, `set`, `modify`, or an optional's `reset` and `emplace`, and each records
// itself.
//
// A field that holds a loop category in one cell — a vector of pairs, a map, a carried loop — has
// that loop's table behind it (`table()`): `get()` returns a read image of the table, which the
// write that changes the table rebuilds.
template <typename T>
class Written {
   public:
    using value_type = T;

    Written() = default;
    explicit Written(T value) : state_(std::move(value)) {}
    // The same, `noexcept` wherever taking the value is: for a member's default initialiser, so
    // that the class keeps the default-construction trait the plain member gave it. The
    // constructor above keeps its signature.
    Written(std::in_place_t /*tag*/, T value) noexcept(std::is_nothrow_constructible_v<State, T>)
        : state_(std::move(value)) {}
    template <typename U>
        requires(!std::same_as<std::remove_cvref_t<U>, Written> && std::convertible_to<U, T>)
    Written& operator=(U&& value) {
        T next = std::forward<U>(value);
        state_.store(std::move(next));
        return *this;
    }
    // One braced value of a list assignment (below): it is made from one value and from nothing
    // else, so an empty list and a list of several values never select it.
    struct Braced {
        template <typename U>
            requires(!std::same_as<std::remove_cvref_t<U>, Written> && std::convertible_to<U, T>)
        Braced(U&& from) : value(std::forward<U>(from)) {}  // NOLINT(google-explicit-constructor)
        T value;
    };
    // The assignments a former plain member took from a braced list. A container takes a list of
    // its elements: `regions = {{1.0, 2.0}}`, `values = {1, 2.0}`, `values = {}`. A member that
    // is no container takes `x = {}` as the assignment of a new field, which holds a
    // value-initialised `T`, and one braced value as that value.
    template <typename C = T>
        requires(!is_optional<C>::value) &&
                std::constructible_from<C, std::initializer_list<typename C::value_type>>
    Written& operator=(std::initializer_list<typename C::value_type> values) {
        state_.store(T(values));
        return *this;
    }
    Written& operator=(Braced one) {
        state_.store(std::move(one.value));
        return *this;
    }
    // Compound writes, for the arithmetic fields.
    Written& operator+=(const T& other) { return *this = state_.v() + other; }
    Written& operator-=(const T& other) { return *this = state_.v() - other; }
    Written& operator*=(const T& other) { return *this = state_.v() * other; }
    Written& operator/=(const T& other) { return *this = state_.v() / other; }
    void set(T value) { state_.store(std::move(value)); }
    // Changes the value through `edit(T&)` and records the write, also when `edit` throws
    // part-way, because the value may already have changed.
    //
    // The callback edits a working copy, never the field's own value, and the field takes the
    // copy's content when the callback ends. So a pointer or a reference the callback keeps,
    // to the value or to an element of it, names a local of this call: nothing it writes later
    // reaches the field unrecorded.
    template <typename Edit>
    void modify(Edit&& edit) {
        T work = state_.v();
        std::exception_ptr thrown;  // what the callback threw: rethrown once the write is recorded
        try {
            std::forward<Edit>(edit)(work);
        } catch (...) {
            thrown = std::current_exception();  // the cell still takes the part it wrote
        }
        try {
            take_edit(state_.v(), work);
        } catch (...) {
            state_.retabulate();  // a part of the content may have arrived
            state_.renew();
            throw;
        }
        state_.retabulate();
        state_.renew();
        if (thrown) {
            std::rethrow_exception(thrown);
        }
    }

    operator const T&() const noexcept { return state_.v(); }  // NOLINT(google-explicit-constructor)
    const T& get() const noexcept { return state_.v(); }
    // The value's members. An optional of a class value (an axis: an optional vector) reaches the
    // contained value, as `std::optional`'s arrow did on the plain member; every other field
    // keeps the arrow it had, to the value itself.
    const T* operator->() const noexcept
        requires(!arrow_reaches_value<T>)
    {
        return &state_.v();
    }
    auto operator->() const noexcept
        requires arrow_reaches_value<T>
    {
        return std::addressof(*state_.v());  // NOLINT(bugprone-unchecked-optional-access): unchecked as std::optional's own operator->
    }
    // The value, or an optional's contained value, read-only.
    decltype(auto) operator*() const {
        if constexpr (reads_as_optional<T>) {
            return (*state_.v());  // NOLINT(bugprone-unchecked-optional-access): unchecked as std::optional's own operator*
        } else {
            return (state_.v());
        }
    }
    // The identity of the last write.
    std::uint64_t written() const noexcept { return state_.w(); }
    // Whether a table holds this cell's row.
    bool bound() const noexcept { return state_.hold != nullptr; }
    // The table behind a field that holds a loop category in one cell: its columns, in row order.
    const typename TableBehind<T>::type& table() const noexcept
        requires TableBehind<T>::type::kTable
    {
        return state_.table;
    }

    // An optional's reads and its two writes. An uncertainty reads its number the same way.
    explicit operator bool() const noexcept
        requires reads_as_optional<T>
    {
        return state_.v().has_value();
    }
    bool has_value() const noexcept
        requires reads_as_optional<T>
    {
        return state_.v().has_value();
    }
    decltype(auto) value() const
        requires reads_as_optional<T>
    {
        return state_.v().value();
    }
    template <typename U>
    auto value_or(U&& fallback) const
        requires reads_as_optional<T>
    {
        return state_.v().value_or(std::forward<U>(fallback));
    }
    void reset() noexcept
        requires reads_as_optional<T>
    {
        state_.v() = T{};
        state_.renew();
    }
    // As `std::optional::emplace`: the old value is destroyed first, so a construction that throws
    // leaves the optional empty. That is a change too, and it is recorded on both exits.
    template <typename... Args>
    void emplace(Args&&... args)
        requires is_optional<T>::value
    {
        try {
            state_.v().emplace(std::forward<Args>(args)...);
        } catch (...) {
            state_.renew();
            throw;
        }
        state_.renew();
    }

    // A container's and a string's const reads.
    auto begin() const
        requires requires(const T& t) { t.begin(); }
    {
        return state_.v().begin();
    }
    auto end() const
        requires requires(const T& t) { t.end(); }
    {
        return state_.v().end();
    }
    auto size() const
        requires requires(const T& t) { t.size(); }
    {
        return state_.v().size();
    }
    bool empty() const
        requires requires(const T& t) { t.empty(); }
    {
        return state_.v().empty();
    }
    template <typename K>
    decltype(auto) operator[](K&& key) const
        requires requires(const T& t, K&& k) { t[std::forward<K>(k)]; }
    {
        return state_.v()[std::forward<K>(key)];
    }
    template <typename K>
    decltype(auto) at(K&& key) const
        requires requires(const T& t, K&& k) { t.at(std::forward<K>(k)); }
    {
        return state_.v().at(std::forward<K>(key));
    }
    template <typename K>
    auto find(K&& key) const
        requires requires(const T& t, K&& k) { t.find(std::forward<K>(k)); }
    {
        return state_.v().find(std::forward<K>(key));
    }
    template <typename K>
    auto count(K&& key) const
        requires requires(const T& t, K&& k) { t.count(std::forward<K>(k)); }
    {
        return state_.v().count(std::forward<K>(key));
    }
    decltype(auto) front() const
        requires requires(const T& t) { t.front(); }
    {
        return state_.v().front();
    }
    decltype(auto) back() const
        requires requires(const T& t) { t.back(); }
    {
        return state_.v().back();
    }
    template <typename... A>
    decltype(auto) cbegin(A&&... a) const
        requires requires(const T& held) { held.cbegin(std::forward<A>(a)...); }
    {
        return state_.v().cbegin(std::forward<A>(a)...);
    }
    template <typename... A>
    decltype(auto) cend(A&&... a) const
        requires requires(const T& held) { held.cend(std::forward<A>(a)...); }
    {
        return state_.v().cend(std::forward<A>(a)...);
    }
    template <typename... A>
    decltype(auto) rbegin(A&&... a) const
        requires requires(const T& held) { held.rbegin(std::forward<A>(a)...); }
    {
        return state_.v().rbegin(std::forward<A>(a)...);
    }
    template <typename... A>
    decltype(auto) rend(A&&... a) const
        requires requires(const T& held) { held.rend(std::forward<A>(a)...); }
    {
        return state_.v().rend(std::forward<A>(a)...);
    }
    template <typename... A>
    decltype(auto) crbegin(A&&... a) const
        requires requires(const T& held) { held.crbegin(std::forward<A>(a)...); }
    {
        return state_.v().crbegin(std::forward<A>(a)...);
    }
    template <typename... A>
    decltype(auto) crend(A&&... a) const
        requires requires(const T& held) { held.crend(std::forward<A>(a)...); }
    {
        return state_.v().crend(std::forward<A>(a)...);
    }
    template <typename... A>
    decltype(auto) data(A&&... a) const
        requires requires(const T& held) { held.data(std::forward<A>(a)...); }
    {
        return state_.v().data(std::forward<A>(a)...);
    }
    template <typename... A>
    decltype(auto) capacity(A&&... a) const
        requires requires(const T& held) { held.capacity(std::forward<A>(a)...); }
    {
        return state_.v().capacity(std::forward<A>(a)...);
    }
    template <typename... A>
    decltype(auto) max_size(A&&... a) const
        requires requires(const T& held) { held.max_size(std::forward<A>(a)...); }
    {
        return state_.v().max_size(std::forward<A>(a)...);
    }
    template <typename... A>
    decltype(auto) contains(A&&... a) const
        requires requires(const T& held) { held.contains(std::forward<A>(a)...); }
    {
        return state_.v().contains(std::forward<A>(a)...);
    }
    template <typename... A>
    decltype(auto) lower_bound(A&&... a) const
        requires requires(const T& held) { held.lower_bound(std::forward<A>(a)...); }
    {
        return state_.v().lower_bound(std::forward<A>(a)...);
    }
    template <typename... A>
    decltype(auto) upper_bound(A&&... a) const
        requires requires(const T& held) { held.upper_bound(std::forward<A>(a)...); }
    {
        return state_.v().upper_bound(std::forward<A>(a)...);
    }
    template <typename... A>
    decltype(auto) equal_range(A&&... a) const
        requires requires(const T& held) { held.equal_range(std::forward<A>(a)...); }
    {
        return state_.v().equal_range(std::forward<A>(a)...);
    }
    template <typename... A>
    decltype(auto) key_comp(A&&... a) const
        requires requires(const T& held) { held.key_comp(std::forward<A>(a)...); }
    {
        return state_.v().key_comp(std::forward<A>(a)...);
    }
    template <typename... A>
    decltype(auto) value_comp(A&&... a) const
        requires requires(const T& held) { held.value_comp(std::forward<A>(a)...); }
    {
        return state_.v().value_comp(std::forward<A>(a)...);
    }
    template <typename... A>
    decltype(auto) get_allocator(A&&... a) const
        requires requires(const T& held) { held.get_allocator(std::forward<A>(a)...); }
    {
        return state_.v().get_allocator(std::forward<A>(a)...);
    }

    // Comparison with whatever the value compares with. A type that compares through a template
    // (an optional, a container) would not find the conversion alone. Iterators are left out first:
    // an iterator over values that mention a cell finds these operators too, and libc++ 23 then
    // checks the requirement below in terms of itself.
    template <typename U>
        requires(!std::same_as<U, Written> && !wraps_written<U>::value && !class_iterator<U>) &&
                requires(const T& t, const U& u) { t == u; }
    friend bool operator==(const Written& a, const U& b) {
        return a.state_.v() == b;
    }
    // An optional on the other side. Without these the standard library's comparison of a value
    // with an optional is the better match: it takes this cell as the VALUE, so an empty cell
    // would compare unequal to an empty optional (the app's publish compares a parameter's
    // uncertainty with its last published one this way).
    template <typename V>
    friend bool operator==(const Written& a, const std::optional<V>& b) {
        return a.state_.v() == b;
    }
    template <typename V>
    friend bool operator==(const std::optional<V>& a, const Written& b) {
        return a == b.state_.v();
    }
    template <typename V>
    friend bool operator!=(const Written& a, const std::optional<V>& b) {
        return !(a.state_.v() == b);
    }
    template <typename V>
    friend bool operator!=(const std::optional<V>& a, const Written& b) {
        return !(a == b.state_.v());
    }
    friend bool operator==(const Written& a, const Written& b)
        requires requires(const T& t) { t == t; }
    {
        return a.state_.v() == b.state_.v();
    }
    // Ordering, as the value orders: with another field, and with whatever the value orders with,
    // on either side.
    friend auto operator<=>(const Written& a, const Written& b)
        requires requires(const T& t) { t <=> t; }
    {
        return a.state_.v() <=> b.state_.v();
    }
    template <typename U>
        requires(!std::same_as<U, Written> && !wraps_written<U>::value && !class_iterator<U>) &&
                requires(const T& t, const U& u) { t <=> u; }
    friend auto operator<=>(const Written& a, const U& b) {
        return a.state_.v() <=> b;
    }
    friend std::ostream& operator<<(std::ostream& out, const Written& field)
        requires requires(std::ostream& o, const T& t) { o << t; }
    {
        return out << field.state_.v();
    }

   private:
    friend class CellHold;  // a table's holding of its rows' cells
    using Table = typename TableBehind<T>::type;

    // The cell's state, as one member, so the field's own copies and moves stay the compiler's. A
    // copy and a move give a state no table holds, with the source's content and a write identity
    // of their own; an assignment is a write of the target, which stays held as it was. A move
    // that takes the source's content is a write of the source too (`drained`).
    struct State {
        // A copy and a construction from a value throw only where the value's own copy or move, or
        // the building of a loop's table, can: a cell of a number, a flag or an optional of one keeps
        // the `noexcept` copy the plain member had. The default state allocates nothing, whatever the
        // table behind a loop cell declares (a default column holds no buffer), so it is `noexcept`
        // wherever the value's is.
        State() noexcept(std::is_nothrow_default_constructible_v<T>) {}
        explicit State(T held) noexcept(std::is_nothrow_move_constructible_v<T> && !Table::kTable)
            : value(std::move(held)) {
            tabulate();
        }
        State(const State& other) noexcept(std::is_nothrow_copy_constructible_v<T> &&
                                           std::is_nothrow_copy_constructible_v<Table>)
            : value(other.v()), table(other.table) {}
        State(State&& other) noexcept(std::is_nothrow_move_constructible_v<T>)
            : value(std::move(other.v())), table(std::move(other.table)) {
            if (move_took(value)) {
                other.drained();
            }
        }
        // cppcheck-suppress operatorEqVarError ; the assignment copies values and keeps this object's own holder and links
        State& operator=(const State& other) noexcept(
            std::is_nothrow_copy_constructible_v<T> && std::is_nothrow_move_assignable_v<T> &&
            std::is_nothrow_copy_constructible_v<Table> &&
            std::is_nothrow_move_assignable_v<Table>) {
            if (this != &other) {
                T next = other.v();  // the one step that can throw, taken before any change
                Table made = other.table;
                v() = std::move(next);
                table = std::move(made);
            }
            renew();  // a self-assignment is a write too
            return *this;
        }
        // cppcheck-suppress operatorEqVarError ; the assignment copies values and keeps this object's own holder and links
        State& operator=(State&& other) noexcept(std::is_nothrow_move_assignable_v<T>) {
            if (this != &other) {
                v() = std::move(other.v());
                table = std::move(other.table);
                if (move_took(v())) {
                    other.drained();
                }
            }
            renew();
            return *this;
        }
        ~State() = default;

        // The state, in place.
        const T& v() const noexcept { return value; }
        T& v() noexcept { return value; }
        std::uint64_t w() const noexcept { return identity; }
        // A write: a new identity. Every table that holds the row takes the value into the
        // cell's column and notes the write in that column's stamp and in its generation.
        void renew() noexcept {
            identity = Epoch().value();
            if constexpr (!Table::kTable) {
                if (hold != nullptr) {
                    using V = typename ColumnValue<T>::type;
                    if constexpr (std::is_same_v<V, T>) {
                        hold->template write<V>(column, identity, value);
                    } else {
                        hold->template write<V>(column, identity, static_cast<V>(value));
                    }
                }
            }
        }
        // A loop held in one cell: `store` builds the table of the new rows before anything
        // changes. After an in-place edit the rows have already changed: `retabulate` rebuilds
        // the table from them, and a failure to allocate it ends the program rather than leave a
        // table that disagrees with its read image. A moved-from loop is empty, as its table is.
        void tabulate() {
            if constexpr (Table::kTable) {
                table = Table::of(value);
            }
        }
        void retabulate() noexcept {
            try {
                tabulate();
            } catch (...) {
                std::terminate();
            }
        }
        void store(T next) {
            if constexpr (Table::kTable) {
                Table made = Table::of(next);
                value = std::move(next);
                table = std::move(made);
            } else {
                v() = std::move(next);
            }
            renew();
        }
        // The source of a move that took its content (`move_took`): its value has changed, so it
        // records a write, and the tables that hold its row take the value it is left with and
        // note the write. A move that takes nothing leaves its source as it was and unwritten.
        void drained() noexcept {
            if constexpr (Table::kTable) {
                value.clear();
            }
            renew();
        }

        T value{};
        std::uint64_t identity = Epoch().value();
        [[no_unique_address]] Table table;  // a loop's rows; `value` is their read image
        std::uint32_t column = 0;       // held: this cell's column in the tables that hold its row
        const RowHold* hold = nullptr;  // held: the tables that hold this cell's row
    };
    State state_;

    // A table's own step, which only CellHold calls: the row is held (or, with null, no longer
    // held). It is not a write, and nothing moves.
    void held_by(const RowHold* hold, std::size_t column) noexcept {
        static_assert(!Table::kTable, "a loop held in one cell is a table of its own");
        state_.hold = hold;
        state_.column = static_cast<std::uint32_t>(column);
    }
};

// The text form of Written: it reads as a string (ItemKey's read surface), and every assignment
// is a recorded write. The text is held privately, so no reference to it can be written through.
// It is a cell view too, as Written is.
class WrittenText {
   public:
    WrittenText() = default;
    WrittenText(std::string value) : state_(std::move(value)) {}  // NOLINT(google-explicit-constructor)
    WrittenText(const char* value) : state_(std::string(value)) {}  // NOLINT(google-explicit-constructor)
    WrittenText& operator=(std::string next) {
        state_.v() = std::move(next);
        state_.renew();
        return *this;
    }
    WrittenText& operator=(const char* next) { return *this = std::string(next); }

    const std::string& value() const noexcept { return state_.v(); }
    operator const std::string&() const noexcept { return state_.v(); }  // NOLINT(google-explicit-constructor)
    operator std::string_view() const noexcept { return state_.v(); }  // NOLINT(google-explicit-constructor)
    bool empty() const noexcept { return state_.v().empty(); }
    const char* c_str() const noexcept { return state_.v().c_str(); }
    std::size_t size() const noexcept { return state_.v().size(); }
    // The rest of a string's const reads, for the members that were plain strings.
    static constexpr std::size_t npos = std::string::npos;
    const char& operator[](std::size_t index) const { return state_.v()[index]; }
    template <typename... A>
    decltype(auto) at(A&&... a) const
        requires requires(const std::string& held) { held.at(std::forward<A>(a)...); }
    {
        return state_.v().at(std::forward<A>(a)...);
    }
    template <typename... A>
    decltype(auto) front(A&&... a) const
        requires requires(const std::string& held) { held.front(std::forward<A>(a)...); }
    {
        return state_.v().front(std::forward<A>(a)...);
    }
    template <typename... A>
    decltype(auto) back(A&&... a) const
        requires requires(const std::string& held) { held.back(std::forward<A>(a)...); }
    {
        return state_.v().back(std::forward<A>(a)...);
    }
    template <typename... A>
    decltype(auto) data(A&&... a) const
        requires requires(const std::string& held) { held.data(std::forward<A>(a)...); }
    {
        return state_.v().data(std::forward<A>(a)...);
    }
    template <typename... A>
    decltype(auto) begin(A&&... a) const
        requires requires(const std::string& held) { held.begin(std::forward<A>(a)...); }
    {
        return state_.v().begin(std::forward<A>(a)...);
    }
    template <typename... A>
    decltype(auto) cbegin(A&&... a) const
        requires requires(const std::string& held) { held.cbegin(std::forward<A>(a)...); }
    {
        return state_.v().cbegin(std::forward<A>(a)...);
    }
    template <typename... A>
    decltype(auto) end(A&&... a) const
        requires requires(const std::string& held) { held.end(std::forward<A>(a)...); }
    {
        return state_.v().end(std::forward<A>(a)...);
    }
    template <typename... A>
    decltype(auto) cend(A&&... a) const
        requires requires(const std::string& held) { held.cend(std::forward<A>(a)...); }
    {
        return state_.v().cend(std::forward<A>(a)...);
    }
    template <typename... A>
    decltype(auto) rbegin(A&&... a) const
        requires requires(const std::string& held) { held.rbegin(std::forward<A>(a)...); }
    {
        return state_.v().rbegin(std::forward<A>(a)...);
    }
    template <typename... A>
    decltype(auto) crbegin(A&&... a) const
        requires requires(const std::string& held) { held.crbegin(std::forward<A>(a)...); }
    {
        return state_.v().crbegin(std::forward<A>(a)...);
    }
    template <typename... A>
    decltype(auto) rend(A&&... a) const
        requires requires(const std::string& held) { held.rend(std::forward<A>(a)...); }
    {
        return state_.v().rend(std::forward<A>(a)...);
    }
    template <typename... A>
    decltype(auto) crend(A&&... a) const
        requires requires(const std::string& held) { held.crend(std::forward<A>(a)...); }
    {
        return state_.v().crend(std::forward<A>(a)...);
    }
    template <typename... A>
    decltype(auto) length(A&&... a) const
        requires requires(const std::string& held) { held.length(std::forward<A>(a)...); }
    {
        return state_.v().length(std::forward<A>(a)...);
    }
    template <typename... A>
    decltype(auto) max_size(A&&... a) const
        requires requires(const std::string& held) { held.max_size(std::forward<A>(a)...); }
    {
        return state_.v().max_size(std::forward<A>(a)...);
    }
    template <typename... A>
    decltype(auto) capacity(A&&... a) const
        requires requires(const std::string& held) { held.capacity(std::forward<A>(a)...); }
    {
        return state_.v().capacity(std::forward<A>(a)...);
    }
    template <typename... A>
    decltype(auto) compare(A&&... a) const
        requires requires(const std::string& held) { held.compare(std::forward<A>(a)...); }
    {
        return state_.v().compare(std::forward<A>(a)...);
    }
    template <typename... A>
    decltype(auto) starts_with(A&&... a) const
        requires requires(const std::string& held) { held.starts_with(std::forward<A>(a)...); }
    {
        return state_.v().starts_with(std::forward<A>(a)...);
    }
    template <typename... A>
    decltype(auto) ends_with(A&&... a) const
        requires requires(const std::string& held) { held.ends_with(std::forward<A>(a)...); }
    {
        return state_.v().ends_with(std::forward<A>(a)...);
    }
    template <typename... A>
    decltype(auto) substr(A&&... a) const
        requires requires(const std::string& held) { held.substr(std::forward<A>(a)...); }
    {
        return state_.v().substr(std::forward<A>(a)...);
    }
    template <typename... A>
    decltype(auto) copy(A&&... a) const
        requires requires(const std::string& held) { held.copy(std::forward<A>(a)...); }
    {
        return state_.v().copy(std::forward<A>(a)...);
    }
    template <typename... A>
    decltype(auto) find(A&&... a) const
        requires requires(const std::string& held) { held.find(std::forward<A>(a)...); }
    {
        return state_.v().find(std::forward<A>(a)...);
    }
    template <typename... A>
    decltype(auto) rfind(A&&... a) const
        requires requires(const std::string& held) { held.rfind(std::forward<A>(a)...); }
    {
        return state_.v().rfind(std::forward<A>(a)...);
    }
    template <typename... A>
    decltype(auto) find_first_of(A&&... a) const
        requires requires(const std::string& held) { held.find_first_of(std::forward<A>(a)...); }
    {
        return state_.v().find_first_of(std::forward<A>(a)...);
    }
    template <typename... A>
    decltype(auto) find_first_not_of(A&&... a) const
        requires requires(const std::string& held) { held.find_first_not_of(std::forward<A>(a)...); }
    {
        return state_.v().find_first_not_of(std::forward<A>(a)...);
    }
    template <typename... A>
    decltype(auto) find_last_of(A&&... a) const
        requires requires(const std::string& held) { held.find_last_of(std::forward<A>(a)...); }
    {
        return state_.v().find_last_of(std::forward<A>(a)...);
    }
    template <typename... A>
    decltype(auto) find_last_not_of(A&&... a) const
        requires requires(const std::string& held) { held.find_last_not_of(std::forward<A>(a)...); }
    {
        return state_.v().find_last_not_of(std::forward<A>(a)...);
    }
    template <typename... A>
    decltype(auto) get_allocator(A&&... a) const
        requires requires(const std::string& held) { held.get_allocator(std::forward<A>(a)...); }
    {
        return state_.v().get_allocator(std::forward<A>(a)...);
    }
    std::uint64_t written() const noexcept { return state_.w(); }
    bool bound() const noexcept { return state_.hold != nullptr; }

    friend bool operator==(const WrittenText& a, const WrittenText& b) { return a.value() == b.value(); }
    friend bool operator!=(const WrittenText& a, const WrittenText& b) { return a.value() != b.value(); }
    friend bool operator==(const WrittenText& a, const std::string& b) { return a.value() == b; }
    friend bool operator!=(const WrittenText& a, const std::string& b) { return a.value() != b; }
    friend bool operator==(const std::string& a, const WrittenText& b) { return a == b.value(); }
    friend bool operator!=(const std::string& a, const WrittenText& b) { return a != b.value(); }
    friend bool operator==(const WrittenText& a, const char* b) { return a.value() == b; }
    friend bool operator!=(const WrittenText& a, const char* b) { return a.value() != b; }
    friend auto operator<=>(const WrittenText& a, const WrittenText& b) { return a.value() <=> b.value(); }
    friend auto operator<=>(const WrittenText& a, const std::string& b) { return a.value() <=> b; }
    friend auto operator<=>(const WrittenText& a, const char* b) { return a.value() <=> b; }
    friend std::string operator+(const WrittenText& a, const WrittenText& b) { return a.value() + b.value(); }
    friend std::string operator+(const WrittenText& a, char b) { return a.value() + b; }
    friend std::string operator+(char a, const WrittenText& b) { return a + b.value(); }
    friend std::string operator+(const std::string& a, const WrittenText& b) { return a + b.value(); }
    friend std::string operator+(const WrittenText& a, const std::string& b) { return a.value() + b; }
    friend std::string operator+(const char* a, const WrittenText& b) { return a + b.value(); }
    friend std::string operator+(const WrittenText& a, const char* b) { return a.value() + b; }
    friend std::ostream& operator<<(std::ostream& out, const WrittenText& text) {
        return out << text.value();
    }

   private:
    friend class CellHold;  // a table's holding of its rows' cells

    // The cell's state, as one member (see Written::State).
    struct TextState {
        TextState() = default;
        explicit TextState(std::string held) : text(std::move(held)) {}
        TextState(const TextState& other) : text(other.v()) {}
        // A move that takes the source's text is a write of the source, which the tables that
        // hold its row note. A move of an empty text takes nothing.
        TextState(TextState&& other) noexcept : text(std::move(other.v())) {
            if (move_took(text)) {
                other.renew();
            }
        }
        // cppcheck-suppress operatorEqVarError ; the assignment copies values and keeps this object's own holder and links
        TextState& operator=(const TextState& other) {
            if (this != &other) {
                v() = other.v();
            }
            renew();
            return *this;
        }
        // cppcheck-suppress operatorEqVarError ; the assignment copies values and keeps this object's own holder and links
        TextState& operator=(TextState&& other) noexcept {
            if (this != &other) {
                v() = std::move(other.v());
                if (move_took(text)) {
                    other.renew();
                }
            }
            renew();
            return *this;
        }
        ~TextState() = default;

        const std::string& v() const noexcept { return text; }
        std::string& v() noexcept { return text; }
        std::uint64_t w() const noexcept { return identity; }
        void renew() noexcept {
            identity = Epoch().value();
            if (hold != nullptr) {
                hold->write<std::string>(column, identity, text);
            }
        }

        std::string text;
        std::uint64_t identity = Epoch().value();
        std::uint32_t column = 0;
        const RowHold* hold = nullptr;
    };
    TextState state_;

    void held_by(const RowHold* hold, std::size_t column) noexcept {
        state_.hold = hold;
        state_.column = static_cast<std::uint32_t>(column);
    }
};

// The experiment data node a handed-out data object was copied from — the experiment and the node's
// identity then, so computed reads can follow the same node. Set only by the Python `data`
// getter, which keeps the experiment alive for as long as the object lives. A copy
// starts unlinked and an assignment keeps its own, so an experiment's own node, which is always
// assigned or copied in, is never linked.
class DataSource {
   public:
    DataSource() = default;
    DataSource(const DataSource& /*other*/) noexcept {}
    // NOLINTNEXTLINE(bugprone-unhandled-self-assignment,cert-oop54-cpp) — keeps its own link
    DataSource& operator=(const DataSource& /*other*/) noexcept { return *this; }  // cppcheck-suppress operatorEqVarError ; keeps its own holder and links
    ~DataSource() = default;

    void link(ExperimentBase& experiment, std::uint64_t node) noexcept {
        experiment_ = &experiment;
        node_ = node;
    }
    ExperimentBase* experiment() const noexcept { return experiment_; }
    std::uint64_t node() const noexcept { return node_; }

   private:
    ExperimentBase* experiment_ = nullptr;
    std::uint64_t node_ = 0;
};

// The category holding a parameter, as the parameter's Python handle last reached it (X12). It
// points at a sibling inside the same enclosing object, so it never outlives what it names; a copy
// starts without one and an assignment keeps its own, so no copy or assignment carries another
// row's attachment.
class CategoryRef {
   public:
    CategoryRef() = default;
    CategoryRef(const CategoryRef&) noexcept {}
    // NOLINTNEXTLINE(bugprone-unhandled-self-assignment,cert-oop54-cpp): keeps its own attachment, so self-assignment is a no-op
    CategoryRef& operator=(const CategoryRef&) noexcept { return *this; }  // cppcheck-suppress operatorEqVarError ; keeps its own holder and links
    ~CategoryRef() = default;

    void point_at(const RowLink& link) noexcept { link_ = &link; }
    const RowLink* get() const noexcept { return link_; }
    // The site or the experiment holding the parameter, as its handle last reached it, so its display
    // variant follows its owner in a project or not. Like the row, each encloses the parameter.
    void held_by(const AtomSite& site) noexcept { site_ = &site; }
    void held_by(const ExperimentBase& experiment) noexcept { experiment_ = &experiment; }
    // The cell holding a cell parameter, so an edit can reach its structure (edi ADR-0078).
    void held_by(const Cell& cell) noexcept { cell_ = &cell; }
    const AtomSite* site() const noexcept { return site_; }
    const ExperimentBase* experiment() const noexcept { return experiment_; }
    const Cell* cell() const noexcept { return cell_; }

   private:
    const RowLink* link_ = nullptr;
    const AtomSite* site_ = nullptr;
    const ExperimentBase* experiment_ = nullptr;
    const Cell* cell_ = nullptr;
};

}  // namespace detail

// What a parameter's relation makes it (edi ADR-0024): free to vary, fixed or tied by symmetry, or set
// by a declared constraint. Derived from crysta's relation graph (refresh_relations, io.hpp); never
// saved.
enum class Dependence : std::uint8_t { Independent, SymmetryFixed, SymmetryTied, Constrained };

// What keeps a fit from varying a parameter (ADR-0053), the first that applies: a descriptor,
// symmetry, a declared constraint, no fitted experiment using it that measures what it needs, or no derivative for
// it in crysta. Set by refresh_fittability (fittability.hpp) from crysta's one rule; never saved.
enum class FitBlocker : std::uint8_t { None, Descriptor, Symmetry, Constraint, Data, Capability };

// A user-facing scalar with refinement state: value, standard uncertainty (absolute), and a
// free/fit flag. Maps 1:1 onto the engine's ParameterState.
struct Parameter {
    // The value records its own writes, so a raw assignment of the value it already holds is a
    // write the structure geometry sees. It reads as a double.
    detail::Written<double> value{0.0};
    // The standard uncertainty: a known number (0 included), unknown (a fit could not give one), or none (nothing
    // fitted the value), in crysta's own type (edi ADR-0152). The free flag and the relations never change it.
    // ADR-0018: the attributes are cells too, and record their writes.
    detail::Written<crysta::Uncertainty> uncertainty;
    detail::Written<bool> free{false};
    // The persisted pre-fit snapshot upstream's fit-undo restores from (diffraction-lib
    // `start_value`/`start_uncertainty`). Captured for each free parameter at fit start,
    // serialized in analysis.edi's `_fit_parameter` loop (schema 3), cleared by undo
    // (single-level fit-undo). Disengaged = no fit state recorded.
    detail::Written<std::optional<double>> start_value;
    detail::Written<crysta::Uncertainty> start_uncertainty;
    // Shared static metadata. Attached by model constructors and the spec-preserving write paths;
    // null only on a bare Parameter{} that no reachable Project may carry (the substrate gate
    // proves it). Copies share the pointer.
    const ParameterSpec* spec = nullptr;
    // The category that holds this parameter, for the Python handle's attachment answer.
    // Never copied: see detail::CategoryRef.
    detail::CategoryRef category;
    // Renewed by every admitted write of the value, whatever value it leaves, so an equal-value
    // write stales the computed categories it feeds. A write to the uncertainty, free flag or fit
    // start is not a write to an input and leaves it.
    detail::Epoch epoch;
    // Set by refresh_relations and apply_relations; a dependent's free flag stays false.
    Dependence dependence = Dependence::Independent;
    // Set with it: the relation that sets a constrained value is crysta's own (an anisotropic site's equivalent
    // isotropic value), not a constraint a user declared. The pages mark the two apart (edi ADR-0116 §8).
    bool computed = false;
    // Set by refresh_fittability: what keeps a fit from varying it, and crysta's reason for it (empty when
    // fittable).
    FitBlocker fit_blocker = FitBlocker::None;
    std::string fit_reason;
    // Set with them: no enabled link reads the value (a disabled link's scale and texture, a structure no enabled link
    // names). Its free flag is kept for when a link reads it again, so a fit leaves it out and neither a fit nor a load
    // refuses or clears it.
    bool fit_idle = false;
    // Set with them: idle because a Le Bail or Pawley structure's method does not use it (its atoms, its link's scale
    // and texture). Pages draw such a value fixed whatever its flag, which waits for a switch back to Rietveld.
    bool fit_method_idle = false;
    // The value as a file or a person gave it, character for character. A save writes it while it still reads as the
    // value held (crysta's own rule), so no write of the value has to clear it. Empty for a computed value.
    std::string given;
    // A start value a new experiment is built with that nobody has set yet (edi ADR-0126): the wavelength or the
    // d-to-TOF conversion `simulation_experiment` writes. Every write clears it, whatever the value; a copy keeps it;
    // a file never carries it, so a loaded value is one somebody supplied.
    bool placeholder = false;

    Parameter() = default;
    Parameter(double value_, crysta::Uncertainty esd_ = {}, bool free_ = false)
        : value(value_), uncertainty(esd_), free(free_) {}

    // Whether a collection holds this parameter's row. False for a parameter no row ever held.
    bool is_attached() const noexcept { return category.get() != nullptr && category.get()->attached(); }
    // Whether its row was held and no longer is — removed, or its collection destroyed. Such a
    // parameter keeps its last values and refuses writes through its Python handle.
    bool is_detached() const noexcept { return category.get() != nullptr && category.get()->detached(); }
    // ADR-0018: whether a table holds this parameter's row.
    bool bound() const noexcept { return value.bound(); }
};

// Whether a term takes part: set to a value or free to move. A fixed 0 is the same as none.
inline bool in_use(const Parameter& term) { return term.value.get() != 0. || term.free.get(); }

// An optional parameter of a one-row category (a peak profile slot, an instrument shift, an absorption
// coefficient) with edi ADR-0012's detached-item lifetime. The parameter lives in its own cell, and
// clearing or replacing the field keeps the old cell, detached, for as long as the field lives: a handle
// to a removed slot keeps its last values and refuses writes, as a removed row's does, and never points
// at storage a later value reuses. It reads like std::optional<Parameter>.
namespace detail { struct PreparedPeakRestore; struct PreparedAbsorptionRestore; struct PreparedExtinctionRestore; }
class OptionalParameter {
    friend struct detail::PreparedPeakRestore;
    friend struct detail::PreparedAbsorptionRestore;
    friend struct detail::PreparedExtinctionRestore;
   public:
    using value_type = Parameter;
    OptionalParameter() = default;
    OptionalParameter(std::nullopt_t /*none*/) noexcept {}  // NOLINT(google-explicit-constructor)
    OptionalParameter(Parameter value) { engage(std::move(value)); }  // NOLINT(google-explicit-constructor)
    OptionalParameter(const std::optional<Parameter>& value) {  // NOLINT(google-explicit-constructor)
        if (value) {
            engage(*value);
        }
    }
    // A copy is a new cell with the source's values; nothing detached is copied.
    OptionalParameter(const OptionalParameter& other) {
        if (other.live_) {
            engage(other.live_->parameter);
        }
    }
    // A move takes the cells whole, so every handle stays where it was.
    OptionalParameter(OptionalParameter&& other) noexcept = default;
    ~OptionalParameter() = default;

    // Assignments follow std::optional: an engaged field takes the value in place, so its handles stay
    // attached; clearing it detaches them.
    OptionalParameter& operator=(const OptionalParameter& other) {
        if (this != &other) {
            other.live_ ? assign(other.live_->parameter) : reset();
        }
        return *this;
    }
    // NOLINTNEXTLINE(bugprone-exception-escape): only libc++'s container growth past max_size() raises length_error here
    OptionalParameter& operator=(OptionalParameter&& other) noexcept {
        if (this != &other) {
            reset();
            live_ = std::move(other.live_);
            for (std::shared_ptr<ParameterCell>& cell : other.retired_) {
                retired_.push_back(std::move(cell));
            }
            other.retired_.clear();
        }
        return *this;
    }
    OptionalParameter& operator=(std::nullopt_t /*none*/) {
        reset();
        return *this;
    }
    OptionalParameter& operator=(Parameter value) {
        assign(std::move(value));
        return *this;
    }
    OptionalParameter& operator=(const std::optional<Parameter>& value) {
        value ? assign(*value) : reset();
        return *this;
    }

    bool has_value() const noexcept { return live_ != nullptr; }
    explicit operator bool() const noexcept { return has_value(); }
    Parameter& operator*() { return live_->parameter; }
    const Parameter& operator*() const { return live_->parameter; }
    Parameter* operator->() { return &live_->parameter; }
    const Parameter* operator->() const { return &live_->parameter; }
    Parameter& value() {
        if (!live_) {
            throw std::bad_optional_access();
        }
        return live_->parameter;
    }
    const Parameter& value() const {
        if (!live_) {
            throw std::bad_optional_access();
        }
        return live_->parameter;
    }
    Parameter value_or(const Parameter& fallback) const { return live_ ? live_->parameter : fallback; }

    // Detaches the current parameter: its handles keep their last values and refuse writes.
    void reset() {
        if (!live_) {
            return;
        }
        detail::RowLink& link = live_->removed;
        link.link(std::make_shared<detail::Membership>());  // once held ...
        link.unlink();                                       // ... and no longer: detached
        live_->parameter.category.point_at(link);
        retired_.push_back(std::move(live_));
    }
    template <typename... Args>
    Parameter& emplace(Args&&... args) {
        reset();
        engage(Parameter(std::forward<Args>(args)...));
        return live_->parameter;
    }

   private:
    struct ParameterCell {
        explicit ParameterCell(Parameter value) : parameter(std::move(value)) {}
        Parameter parameter;
        detail::RowLink removed;  // what a removed parameter's category points at
    };
    void engage(Parameter value) { live_ = std::make_shared<ParameterCell>(std::move(value)); }
    void assign(Parameter value) {
        if (live_) {
            live_->parameter = std::move(value);
        } else {
            engage(std::move(value));
        }
    }
    std::shared_ptr<ParameterCell> live_;
    std::vector<std::shared_ptr<ParameterCell>> retired_;
};

// Why freeing `parameter` is refused, as of its last refresh_fittability: "cannot be fitted: <reason>" for a
// descriptor, a value no fitted experiment can determine, or one crysta cannot differentiate (edi ADR-0053); empty
// otherwise. A dependent's flag is ignored instead (edi ADR-0024).
inline std::string free_refusal(const Parameter& parameter) {
    const FitBlocker blocker = parameter.fit_blocker;
    if (blocker != FitBlocker::Descriptor && blocker != FitBlocker::Data && blocker != FitBlocker::Capability) {
        return {};
    }
    return "cannot be fitted: " + parameter.fit_reason;
}

// The free flag's rule (edi ADR-0024, ADR-0053): a dependent stays dependent, so freeing one changes nothing and
// answers false; the caller says so with crysta's `crysta.domain.dependent_free_ignored`. Freeing a parameter
// free_refusal names is refused (std::invalid_argument).
inline bool set_free(Parameter& parameter, bool free) {
    if (free && parameter.dependence != Dependence::Independent) {
        return false;
    }
    if (const std::string refusal = free_refusal(parameter); free && !refusal.empty()) {
        throw std::invalid_argument((parameter.spec != nullptr ? parameter.spec->name : std::string("parameter")) +
                                    " " + refusal);
    }
    parameter.free = free;
    return true;
}

// Whether `value` is the number `parameter` has already, in the digits its uncertainty gives it.
bool same_number(const Parameter& parameter, double value);

// The fewest digits that read back as `value`, without an exponent.
std::string shortest_text(double value);
// In place of a typed text: the program worked the number out, so it has none.
inline constexpr std::string_view kComputedText = "computed";
// `text` as the value of `parameter` as given, when it reads as the number it holds; any other text changes nothing.
void give_text(Parameter& parameter, const std::string& text);
// A number read from a file and kept unchanged, with its shortest text as the value as given. A converted number is set
// without a text, and a save gives it six significant digits (ADR-0098).
inline void take_value(Parameter& parameter, double value) {
    parameter.value = value;
    parameter.given = shortest_text(value);
}
// Whether `given` still reads as the number the parameter holds.
bool holds_given(const Parameter& parameter);

// The value of a parameter somebody sets, a number typed or dragged. The uncertainty was the old value's, so another
// value has none (ADR-0152); the same number again keeps it. Its shortest text is the value as given; a typed one
// takes its place (give_text).
inline void put_value(Parameter& parameter, double value) {
    if (!parameter.uncertainty.get().is_none() && !same_number(parameter, value))
        parameter.uncertainty = crysta::Uncertainty::none();
    if (parameter.value.get() != value) parameter.given = shortest_text(value);
    parameter.value = value;
}

// Set a parameter's value under its admissible range — the Python
// `Parameter.value` setter's rule and message (check_admissible), for the app's writes. A wavelength of 0 or below is
// refused too (check_enterable), as a load refuses it.
inline void assign_value(Parameter& parameter, double value) {
    check_enterable(parameter.spec, value);
    check_admissible(parameter.spec, value, parameter.spec != nullptr ? parameter.spec->name : "value");
    put_value(parameter, value);
    parameter.placeholder = false;  // somebody set it, whatever the value
    parameter.epoch = detail::Epoch();  // A write, whatever the value
}

namespace detail {
// An id as a refusal message spells it — crysta's `printable_id` (printable ASCII and well-formed
// UTF-8 text as is, every other byte as `\xHH`), reached through the
// adapter (core/src/adapter.cpp, edi's one crysta contact), so edi names ids exactly as crysta
// does. A raw NUL would end what() there, dropping the id and the rule after it.
std::string printable_id(const std::string& id);
}  // namespace detail

// ADR-0016: collection-owned loop ids — the one uniqueness predicate of edi's model plane. Refuses
// (std::invalid_argument) the first id that occurs twice, naming the category, the id and `where`.
// Inline (like the rest of this header) so every consumer TU list links unchanged.
inline void require_unique_ids(const std::vector<std::string>& ids, const std::string& category,
                               const std::string& where) {
    const auto refuse = [&](const std::string& id) {
        throw std::invalid_argument(where + " refuses two " + category + "s named '" + detail::printable_id(id) +
                                    "': ids are unique within a loop category");
    };
    // The first id that appeared before is refused. A short loop is compared pair by pair and allocates nothing; a
    // long one is hashed, so its check stays linear.
    constexpr std::size_t pairwise = 32;
    if (ids.size() <= pairwise) {
        for (std::size_t index = 1; index < ids.size(); ++index) {
            for (std::size_t earlier = 0; earlier < index; ++earlier) {
                if (ids[earlier] == ids[index]) refuse(ids[index]);
            }
        }
        return;
    }
    std::unordered_set<std::string_view> seen;
    seen.reserve(ids.size());
    for (const std::string& id : ids) {
        if (!seen.insert(id).second) refuse(id);
    }
}

// ADR-0016: a datablock's canonical key — the name, or the category's default spelling when
// empty (crysta's `datablock_key`, which every persisted form uses).
inline std::string datablock_key(const std::string& name, const std::string& default_spelling) {
    return name.empty() ? default_spelling : name;
}

class ItemKey;
struct LineSegment;
struct PolynomialTerm;
struct ParameterAlias;

namespace detail {

// The constraints that name an alias by its id, given its next one.
void rename_alias_in_constraints(Project& project, const std::string& from, const std::string& to);

// A project's revocable reference to itself, as crysta's ProjectOwnerLink: one record per project
// object, set to the project while it lives and cleared when it is destroyed. Every collection of the
// project, and every collection inside its structures and experiments, holds the record, so one that
// outlives its project, or has left it, reads none (edi ADR-0024).
struct ProjectLink {
    Project* project = nullptr;
    std::shared_ptr<const SavedScanNames> saved_scan_names;
    // What the project's files held when it was read from them or last saved (project_files.hpp).
    std::shared_ptr<const ProjectFiles> files;
    // Which values the project's files hold with every digit, while its numbers stay as they are (display.hpp).
    std::shared_ptr<const WrittenDigits> digits;

    // An assignment, such as an Undo's, brings an earlier state of the project: never an earlier state of the disk.
    void keep_files(std::shared_ptr<const ProjectFiles> other) noexcept {
        if (!files) files = std::move(other);
    }
};

// The project being built on this thread, from its first base to its last member.
inline thread_local Project* project_being_built = nullptr;

// The project's own record, as a base so it exists before any member: every constructor, copies and
// moves included, makes a record naming this project. An assignment keeps each side's.
class ProjectAnchor {
   public:
    const std::shared_ptr<ProjectLink>& link() const noexcept { return link_; }

   protected:
    ProjectAnchor() { open(); }
    ProjectAnchor(const ProjectAnchor& other) {
        open();
        link_->saved_scan_names = other.link_->saved_scan_names;
        link_->files = other.link_->files;
        link_->digits = other.link_->digits;
    }
    // NOLINTNEXTLINE(performance-noexcept-move-constructor): a move opens a fresh record, which allocates
    ProjectAnchor(ProjectAnchor&& other) {
        open();
        link_->saved_scan_names = std::move(other.link_->saved_scan_names);
        link_->files = std::move(other.link_->files);
        link_->digits = std::move(other.link_->digits);
    }
    // cppcheck-suppress operatorEqVarError ; an assignment keeps this object's own record
    // NOLINTNEXTLINE(bugprone-unhandled-self-assignment,cert-oop54-cpp) — keeps its own record
    ProjectAnchor& operator=(const ProjectAnchor& other) noexcept {
        link_->saved_scan_names = other.link_->saved_scan_names;
        link_->digits = other.link_->digits;
        link_->keep_files(other.link_->files);
        return *this;
    }
    // cppcheck-suppress operatorEqVarError ; the assignment copies values and keeps this object's own holder and links
    ProjectAnchor& operator=(ProjectAnchor&& other) noexcept {
        if (this != &other) {
            link_->saved_scan_names = std::move(other.link_->saved_scan_names);
            link_->keep_files(std::move(other.link_->files));
        }
        return *this;
    }
    ~ProjectAnchor();

   private:
    friend class ProjectTail;
    void open();
    std::shared_ptr<ProjectLink> link_;
    Project* outer_ = nullptr;  // the project being built when this one began (a nested build)
};

// The project's last member: built after every collection, it links them all to the record, and so does
// every assignment, which runs it last too. So a project made any way (built, loaded, copied, moved or
// assigned) has its links from the start (edi ADR-0024).
class ProjectTail {
   public:
    ProjectTail() { close(); }
    ProjectTail(const ProjectTail& /*other*/) { close(); }
    ProjectTail(ProjectTail&& /*other*/) noexcept { close(); }
    // NOLINTNEXTLINE(bugprone-unhandled-self-assignment,cert-oop54-cpp) — relinks its own project
    ProjectTail& operator=(const ProjectTail& /*other*/) noexcept {  // cppcheck-suppress operatorEqVarError ; keeps its own holder and links
        relink();
        return *this;
    }
    // cppcheck-suppress operatorEqVarError ; the assignment copies values and keeps this object's own holder and links
    ProjectTail& operator=(ProjectTail&& /*other*/) noexcept {
        relink();
        return *this;
    }
    ~ProjectTail() = default;

   private:
    void close() noexcept;
    void relink() const noexcept;
    Project* owner_ = nullptr;
};

// The collections inside a structure or an experiment take the link of the collection that admits it
// (null when it leaves), so a retained one follows its item from project to project.
inline void link_nested(Structure& structure, const std::shared_ptr<const ProjectLink>& link) noexcept;
inline void link_nested(ExperimentBase& experiment, const std::shared_ptr<const ProjectLink>& link) noexcept;
// An anisotropic site's tensor row is keyed by the site's id: a site rename renames its row too,
// and a row is never renamed on its own while its site holds it (defined after Structure).
inline void follow_site_rename(Structure* structure, const std::string& from, const std::string& to);
inline void follow_site_references(Project* project, Structure* structure, const std::string& from, const std::string& to);
inline void follow_background_aliases(Project& project, const ItemKey& key, const std::string& next);
inline void follow_tensor_rename(Structure* structure, const std::string& from, const std::string& to);

// A keyed collection, as its members' ids see it.
class KeyedBase {
   public:
    KeyedBase() = default;
    // The host belongs to the collection object, never to its value. A copied or moved-into
    // collection starts without one and an assignment keeps its own, so the host is either null
    // or the project this very collection is a member of.
    KeyedBase(const KeyedBase& /*other*/) noexcept {}
    KeyedBase(KeyedBase&& /*other*/) noexcept {}
    // NOLINTNEXTLINE(bugprone-unhandled-self-assignment,cert-oop54-cpp) — keeps its own host
    KeyedBase& operator=(const KeyedBase& /*other*/) noexcept { return *this; }  // cppcheck-suppress operatorEqVarError ; keeps its own holder and links
    // cppcheck-suppress operatorEqVarError ; the assignment copies values and keeps this object's own holder and links
    KeyedBase& operator=(KeyedBase&& /*other*/) noexcept { return *this; }
    virtual ~KeyedBase() = default;
    // Admit renaming `key` — the id of one of this collection's items — to `next`, or throw. Returns
    // false when `key` is not stored here (a stale record): the caller renames as detached.
    virtual bool admit_rename(const ItemKey& key, const std::string& next) const = 0;
    // Called once a rename of `key` to `next` is admitted, before it is written: renames what names
    // the item elsewhere in its project, or throws having written nothing.
    virtual void rename_references(const ItemKey& /*key*/, const std::string& /*next*/) const {}
    // The live project this collection belongs to, as a member or inside one of its structures or
    // experiments; null otherwise (edi ADR-0024).
    Project* host() const noexcept { return host_link_ ? host_link_->project : nullptr; }
    // The structure this collection is a member of (its sites, its tensors), in a project or not;
    // null for any other collection. Like the host it belongs to the collection object.
    Structure* holder() const noexcept { return holder_; }

   protected:
    const std::shared_ptr<const ProjectLink>& host_link() const noexcept { return host_link_; }

   private:
    friend class edi::Project;
    friend void link_nested(Structure& structure, const std::shared_ptr<const ProjectLink>& link) noexcept;
    friend void link_nested(ExperimentBase& experiment,
                            const std::shared_ptr<const ProjectLink>& link) noexcept;
    friend struct edi::Structure;
    std::shared_ptr<const ProjectLink> host_link_;
    Structure* holder_ = nullptr;
};


}  // namespace detail

// The id of a keyed item — its FIRST data member, so a whole-item assignment runs this check
// before it copies anything else. Reads as a string; every write is a rename the owning collection
// admits; a copy is detached.
class ItemKey {
   public:
    ItemKey() = default;
    ItemKey(std::string value) : value_(std::move(value)) {}  // NOLINT(google-explicit-constructor)
    ItemKey(const char* value) : value_(value) {}             // NOLINT(google-explicit-constructor)
    // A copy is detached and standalone, whatever its source is bound to.
    ItemKey(const ItemKey& other) : value_(other.v()) {}
    // No moves. A keyed item's implicit move would move every OTHER member out of an attached item
    // while its key only copies, so a refused `std::swap` of two siblings — its temporary
    // move-constructed from the first — destroyed the first one's payload (a structure's sites, an
    // experiment's rows) on unwinding. Deleting the key's moves defines each keyed item's
    // defaulted moves as deleted, which overload resolution ignores: moving a keyed item COPIES
    // it, and the source is never drained.
    ItemKey(ItemKey&&) = delete;
    ItemKey& operator=(ItemKey&&) = delete;
    ~ItemKey() = default;
    ItemKey& operator=(const ItemKey& other) {
        if (this != &other) {
            rename(other.v());
        } else {
            renew();  // a self-assignment is a write too
        }
        return *this;
    }
    ItemKey& operator=(std::string next) {
        rename(std::move(next));
        return *this;
    }
    ItemKey& operator=(const char* next) {
        rename(std::string(next));
        return *this;
    }

    const std::string& value() const { return v(); }
    operator const std::string&() const { return v(); }  // NOLINT(google-explicit-constructor)
    bool empty() const { return v().empty(); }
    const char* c_str() const { return v().c_str(); }
    std::size_t size() const { return v().size(); }
    bool attached() const { return membership_ != nullptr && membership_->owner != nullptr; }
    // The collection this id belongs to, or nullptr (a detached item).
    const detail::KeyedBase* owner() const { return attached() ? membership_->owner : nullptr; }

    void rename(std::string next) {
        if (attached() && membership_->owner->admit_rename(*this, next)) {
            membership_->owner->rename_references(*this, next);
            v() = std::move(next);
            renew();
            return;
        }
        membership_.reset();
        v() = std::move(next);
        renew();
    }
    // The identity of the last admitted rename, an equal one included.
    std::uint64_t written() const noexcept { return written_; }
    // ADR-0018: whether a table holds this id's row.
    bool bound() const noexcept { return hold_ != nullptr; }

    friend bool operator==(const ItemKey& a, const ItemKey& b) { return a.v() == b.v(); }
    friend bool operator!=(const ItemKey& a, const ItemKey& b) { return a.v() != b.v(); }
    friend bool operator==(const ItemKey& a, const std::string& b) { return a.v() == b; }
    friend bool operator!=(const ItemKey& a, const std::string& b) { return a.v() != b; }
    friend bool operator==(const std::string& a, const ItemKey& b) { return a == b.v(); }
    friend bool operator!=(const std::string& a, const ItemKey& b) { return a != b.v(); }
    friend bool operator==(const ItemKey& a, const char* b) { return a.v() == b; }
    friend bool operator!=(const ItemKey& a, const char* b) { return a.v() != b; }
    friend bool operator<(const ItemKey& a, const ItemKey& b) { return a.v() < b.v(); }
    friend std::string operator+(const std::string& a, const ItemKey& b) { return a + b.v(); }
    friend std::string operator+(const ItemKey& a, const std::string& b) { return a.v() + b; }
    friend std::string operator+(const char* a, const ItemKey& b) { return a + b.v(); }
    friend std::string operator+(const ItemKey& a, const char* b) { return a.v() + b; }
    friend std::string operator+(const ItemKey& a, char b) { return a.v() + b; }
    friend std::ostream& operator<<(std::ostream& out, const ItemKey& key) {
        return out << key.v();
    }

   private:
    template <typename>
    friend class ItemVec;
    friend class detail::CellHold;  // a table's holding of its rows' cells

    const std::string& v() const noexcept { return value_; }
    std::string& v() noexcept { return value_; }
    // A write: a new identity. Every table that holds the row takes the id into its id column
    // and notes the write in that column's stamp and in its generation.
    void renew() noexcept {
        written_ = detail::Epoch().value();
        if (hold_ != nullptr) {
            hold_->write<std::string>(column_, written_, value_);
        }
    }
    void held_by(const detail::RowHold* hold, std::size_t column) noexcept {
        hold_ = hold;
        column_ = static_cast<std::uint32_t>(column);
    }

    std::string value_;
    std::shared_ptr<detail::Membership> membership_;
    std::uint64_t written_ = detail::Epoch().value();
    std::uint32_t column_ = 0;                // held: the id column of the tables that hold the row
    const detail::RowHold* hold_ = nullptr;  // held: the tables that hold this id's row
};

template <typename T>
class ItemVec;

namespace detail {
// ADR-0018 §1: the typed value columns that store one cell field of every row of a table, in
// row order. A cell of a value has one column of that value; a text and an id have a column of
// strings; a parameter has five.
struct ParameterColumns {
    crysta::Column<double> value;
    crysta::Column<crysta::Uncertainty> uncertainty;
    crysta::Column<std::uint8_t> free;
    crysta::Column<std::optional<double>> start_value;
    crysta::Column<crysta::Uncertainty> start_uncertainty;
};
template <typename Field>
struct FieldColumns;
template <typename U>
struct FieldColumns<Written<U>> {
    using type = crysta::Column<typename ColumnValue<U>::type>;
};
template <>
struct FieldColumns<WrittenText> {
    using type = crysta::Column<std::string>;
};
template <>
struct FieldColumns<ItemKey> {
    using type = crysta::Column<std::string>;
};
template <>
struct FieldColumns<Parameter> {
    using type = ParameterColumns;
};
template <typename Member>
struct MemberField;
template <typename Field, typename Class>
struct MemberField<Field Class::*> {
    using type = Field;
};
template <typename Fields>
struct ColumnsFor;
template <typename... Members>
struct ColumnsFor<std::tuple<Members...>> {
    using type =
        std::tuple<typename FieldColumns<typename MemberField<Members>::type>::type...>;
};
// The value columns of a row type's table: one entry for each field its schema names, in schema
// order.
template <typename Row>
using RowColumns =
    typename ColumnsFor<std::remove_const_t<decltype(crysta::RowSchema<Row>::fields)>>::type;

// ADR-0018 §1: the one way a table reaches the cells of its rows. It tells them which tables
// hold their row, reads that back, reads their write identities, and gathers their values into
// the columns of a table. Only ItemVec uses it.
class CellHold {
   private:
    template <typename>
    friend class ::edi::ItemVec;

    template <typename U>
    static constexpr std::size_t width(const Written<U>* /*cell*/) noexcept { return 1; }
    static constexpr std::size_t width(const WrittenText* /*cell*/) noexcept { return 1; }
    static constexpr std::size_t width(const ItemKey* /*cell*/) noexcept { return 1; }
    static constexpr std::size_t width(const Parameter* /*cell*/) noexcept { return 5; }

    template <typename U>
    static void set(Written<U>& cell, const RowHold* hold, std::size_t& column) noexcept {
        cell.held_by(hold, column++);
    }
    static void set(WrittenText& cell, const RowHold* hold, std::size_t& column) noexcept {
        cell.held_by(hold, column++);
    }
    static void set(ItemKey& cell, const RowHold* hold, std::size_t& column) noexcept {
        cell.held_by(hold, column++);
    }
    static void set(Parameter& cell, const RowHold* hold, std::size_t& column) noexcept {
        set(cell.value, hold, column);
        set(cell.uncertainty, hold, column);
        set(cell.free, hold, column);
        set(cell.start_value, hold, column);
        set(cell.start_uncertainty, hold, column);
    }

    template <typename U>
    static const RowHold* of(const Written<U>& cell) noexcept { return cell.state_.hold; }
    static const RowHold* of(const WrittenText& cell) noexcept { return cell.state_.hold; }
    static const RowHold* of(const ItemKey& cell) noexcept { return cell.hold_; }
    static const RowHold* of(const Parameter& cell) noexcept { return of(cell.value); }

    template <typename U>
    static void note(const Written<U>& cell, TableNotes& notes, std::size_t& column) noexcept {
        notes.note(column++, cell.written());
    }
    static void note(const WrittenText& cell, TableNotes& notes, std::size_t& column) noexcept {
        notes.note(column++, cell.written());
    }
    static void note(const ItemKey& cell, TableNotes& notes, std::size_t& column) noexcept {
        notes.note(column++, cell.written());
    }
    static void note(const Parameter& cell, TableNotes& notes, std::size_t& column) noexcept {
        note(cell.value, notes, column);
        note(cell.uncertainty, notes, column);
        note(cell.free, notes, column);
        note(cell.start_value, notes, column);
        note(cell.start_uncertainty, notes, column);
    }

    // The columns the cells of a row type make, in schema order.
    template <typename Row>
    static constexpr std::size_t columns() noexcept {
        return std::apply(
            [](const auto&... field) {
                return (std::size_t{0} + ... +
                        width(static_cast<const std::remove_cvref_t<
                                  decltype(std::declval<Row&>().*field)>*>(nullptr)));
            },
            crysta::RowSchema<Row>::fields);
    }
    // Every cell of `row` points at `hold`: the tables that hold the row, or none.
    template <typename Row>
    static void hold(Row& row, const RowHold* hold) noexcept {
        std::size_t column = 0;
        std::apply([&](const auto&... field) { (set(row.*field, hold, column), ...); },
                   crysta::RowSchema<Row>::fields);
    }
    // The tables that hold `row`, read from the first cell its schema lists; null for a row no
    // table holds and for a row type without cells.
    template <typename Row>
    static const RowHold* held(const Row& row) noexcept {
        using Fields = std::remove_const_t<decltype(crysta::RowSchema<Row>::fields)>;
        if constexpr (std::tuple_size_v<Fields> == 0) {
            return nullptr;
        } else {
            return of(row.*std::get<0>(crysta::RowSchema<Row>::fields));
        }
    }
    // A table that takes `row` notes the last write of each of its cells in the cell's column.
    template <typename Row>
    static void note_all(const Row& row, TableNotes& notes) noexcept {
        std::size_t column = 0;
        std::apply([&](const auto&... field) { (note(row.*field, notes, column), ...); },
                   crysta::RowSchema<Row>::fields);
    }

    // The value columns, in schema column order: what a cell's write reaches by its column.
    template <typename V>
    static void reach(crysta::Column<V>& column, std::vector<void*>& found) {
        found.push_back(&column);
    }
    static void reach(ParameterColumns& columns, std::vector<void*>& found) {
        found.push_back(&columns.value);
        found.push_back(&columns.uncertainty);
        found.push_back(&columns.free);
        found.push_back(&columns.start_value);
        found.push_back(&columns.start_uncertainty);
    }
    template <typename Columns>
    static std::vector<void*> value_columns(Columns& columns) {
        std::vector<void*> found;
        std::apply([&found](auto&... column) { (reach(column, found), ...); }, columns);
        return found;
    }

    // One value column of `rows`: what `read` returns for each row, in row order.
    template <typename V, typename Rows, typename Read>
    static crysta::Column<V> gathered(const Rows& rows, const Read& read) {
        std::vector<V> values;
        values.reserve(rows.size());
        for (const auto& row : rows) {
            values.push_back(static_cast<V>(read(*row)));
        }
        return crysta::Column<V>(std::move(values));
    }
    template <typename U, typename Rows, typename Member>
    static void gather(crysta::Column<typename ColumnValue<U>::type>& column, const Rows& rows,
                       Member member, const Written<U>* /*cell*/) {
        column = gathered<typename ColumnValue<U>::type>(
            rows, [member](const auto& row) -> const U& { return (row.*member).get(); });
    }
    template <typename Rows, typename Member>
    static void gather(crysta::Column<std::string>& column, const Rows& rows, Member member,
                       const WrittenText* /*cell*/) {
        column = gathered<std::string>(
            rows, [member](const auto& row) -> const std::string& { return (row.*member).value(); });
    }
    template <typename Rows, typename Member>
    static void gather(crysta::Column<std::string>& column, const Rows& rows, Member member,
                       const ItemKey* /*cell*/) {
        column = gathered<std::string>(
            rows, [member](const auto& row) -> const std::string& { return (row.*member).value(); });
    }
    template <typename Rows, typename Member>
    static void gather(ParameterColumns& columns, const Rows& rows, Member member,
                       const Parameter* /*cell*/) {
        columns.value = gathered<double>(
            rows, [member](const auto& row) { return (row.*member).value.get(); });
        columns.uncertainty = gathered<crysta::Uncertainty>(
            rows, [member](const auto& row) { return (row.*member).uncertainty.get(); });
        columns.free = gathered<std::uint8_t>(
            rows, [member](const auto& row) { return (row.*member).free.get(); });
        columns.start_value = gathered<std::optional<double>>(
            rows, [member](const auto& row) { return (row.*member).start_value.get(); });
        columns.start_uncertainty = gathered<crysta::Uncertainty>(
            rows, [member](const auto& row) { return (row.*member).start_uncertainty.get(); });
    }
    // The value columns of `rows`, gathered from the rows' cells: the allocating step of a change
    // of a table's rows. It changes nothing.
    template <typename Row, typename Rows>
    static RowColumns<Row> columns_of(const Rows& rows) {
        RowColumns<Row> made;
        gather_fields<Row>(made, rows,
                           std::make_index_sequence<std::tuple_size_v<RowColumns<Row>>>());
        return made;
    }
    template <typename Row, typename Rows, std::size_t... Index>
    static void gather_fields(RowColumns<Row>& made, const Rows& rows,
                              std::index_sequence<Index...> /*fields*/) {
        (gather(std::get<Index>(made), rows, std::get<Index>(crysta::RowSchema<Row>::fields),
                static_cast<const typename MemberField<std::remove_cvref_t<decltype(std::get<Index>(
                    crysta::RowSchema<Row>::fields))>>::type*>(nullptr)),
         ...);
    }
};
}  // namespace detail

namespace detail {
// ADR-0018: the canonical encoding of one cell of a one-row table. A cell that records its writes
// contributes the identity of its last write, so an equal-value write changes the encoding. A
// plain member contributes its value: the encoding sees every changed value of it and nothing
// else, because a plain member has no write identity (I18). Numbers are their exact bit patterns,
// text is length-prefixed and presence is encoded apart from any value.
inline void encode_bits(std::string& out, std::uint64_t value) {
    static constexpr char kHex[] = "0123456789abcdef";
    for (int shift = 60; shift >= 0; shift -= 4) {
        out += kHex[(value >> shift) & 0xFU];
    }
}
template <typename T>
void encode_cell(std::string& out, const std::optional<T>& cell);
inline void encode_cell(std::string& out, const std::string& text) {
    encode_bits(out, text.size());
    out += text;
    out += '\x1e';
}
inline void encode_cell(std::string& out, const std::vector<std::string>& values) {
    encode_bits(out, values.size());
    for (const auto& value : values) encode_cell(out, value);
}
inline void encode_cell(std::string& out, double value) {
    encode_bits(out, std::bit_cast<std::uint64_t>(value));
}
template <typename T>
    requires(std::is_integral_v<T> || std::is_enum_v<T>)
void encode_cell(std::string& out, T value) {
    encode_bits(out, static_cast<std::uint64_t>(static_cast<std::int64_t>(value)));
}
template <typename T>
void encode_cell(std::string& out, const Written<T>& cell) {
    encode_bits(out, cell.written());
}
inline void encode_cell(std::string& out, const WrittenText& cell) {
    encode_bits(out, cell.written());
}
inline void encode_cell(std::string& out, const ItemKey& key) { encode_bits(out, key.written()); }
// A parameter is a column: its value's last write and its own identity, then its attributes.
inline void encode_cell(std::string& out, const Parameter& parameter) {
    encode_cell(out, parameter.value);
    encode_bits(out, parameter.epoch.value());
    encode_cell(out, parameter.uncertainty);
    encode_cell(out, parameter.free);
    encode_cell(out, parameter.start_value);
    encode_cell(out, parameter.start_uncertainty);
}
template <typename T>
void encode_cell(std::string& out, const std::optional<T>& cell) {
    out += cell.has_value() ? 'S' : '-';
    if (cell.has_value()) {
        encode_cell(out, *cell);
    }
}
inline void encode_cell(std::string& out, const OptionalParameter& cell) {
    out += cell.has_value() ? 'S' : '-';
    if (cell.has_value()) {
        encode_cell(out, *cell);
    }
}
}  // namespace detail

// ADR-0018: the table view of one non-loop category of `owner`. A non-loop category is a table
// of one row whose cells stand in the object that owns it. `Category` is its
// schema (below, after the model): `Owner`, `name`, `columns` — pointers to the owner's members
// that hold the cells — and `items`.
template <typename Category>
class OneRow {
   public:
    using Owner = typename Category::Owner;

    explicit OneRow(const Owner& owner) noexcept : owner_(&owner) {}

    static constexpr std::size_t rows() noexcept { return 1; }
    crysta::RowToken token() const noexcept { return owner_->table_row.token(); }
    // The table's generation: the canonical encoding of exactly the schema's columns. A write
    // that changes one of them changes it; a write to any other cell of the owner does not.
    std::string generation() const {
        std::string out;
        std::apply(
            [this, &out](const auto&... column) {
                (detail::encode_cell(out, owner_->*column), ...);
            },
            Category::columns);
        return out;
    }

   private:
    const Owner* owner_;
};

namespace detail {
// A schema names one file-item entry per column.
template <typename Columns, typename Items>
constexpr bool one_entry_per_column(const Columns& /*columns*/, const Items& items) noexcept {
    return std::tuple_size_v<Columns> == std::size(items);
}
}  // namespace detail

// How a keyed collection reads its items' ids (specialised beside each keyed type): where the id
// lives, the key it compares (an empty datablock name compares as its default spelling) and the
// category a refusal names. An item type without a specialisation is unkeyed (a background point).
template <typename T>
struct KeyTraits;

// How a collection links the rows it holds — every RowLink a row carries, its own and each
// parameter category's inside it. Specialised beside each item type that holds parameters; an
// item type without parameters has nothing to link. Linking cannot throw, so a collection's
// commit stays nothrow (ADR-0016 §2).
template <typename T>
struct RowTraits {
    static void link(T&, const std::shared_ptr<detail::Membership>&) noexcept {}
    static void unlink(T&) noexcept {}
    static const detail::RowLink* primary(const T&) noexcept { return nullptr; }
};

template <typename T>
concept KeyedItem = requires(T& item) {
    { KeyTraits<T>::key(item) } -> std::same_as<ItemKey&>;
};

// Item storage for the model's collections. Items are held by shared_ptr so a binding-surface
// reference to an item stays valid across every collection mutation and a removed item survives
// while a caller still holds it (reference identity INSIDE one live collection) — while COPYING
// an owner deep-clones every item (`Project probe = model` in adapter.cpp::validate_index writes
// sentinels into the copy and the live model must never see them). Putting the deep copy on the
// member type instead of rule-of-five on each owner means no owner class can forget it.
//
// ADR-0016: for a keyed item type the collection OWNS its items' ids. Storage is private: access
// hands out `const Ptr&` and const iterators, so a slot cannot be reseated from outside; each
// mutator validates the candidate result before it commits (the ids unique by their canonical key,
// and no item another live collection holds — one collection per item) and (re-)attaches every
// stored item after it, so no path leaves an attached item unchecked or an item attached to a
// collection that does not hold it. A mutator that throws — a refusal, or an allocation failure —
// leaves the collection as it was: everything that can throw (clones, the candidate storage, the
// membership record) is prepared before the commit, and the commit and re-attachment cannot throw.
//
// ADR-0018: the collection is a column table. Its schema (`crysta::RowSchema`) names its
// columns, each row has a token that is never reused, and it has a generation. Every cell of its
// rows is stored in a typed value column of the table, a
// `crysta::Column<V>` for each schema column, in row order (`column`). A snapshot
// of a column never changes under its holder: a write moves the column to another buffer first.
//
// The item of a row is the row's handle. It keeps a read image of the row's cells, and a read by
// reference returns the image, so that reference stays valid and current for as long as the item
// lives: before the collection takes it, while it holds it, after it removes it, and when
// another unkeyed collection holds it too (ADR-0012 §1). A write to a cell writes the image and
// the cell's column in every table that holds the row, in one step, so the table's generation is
// the newest change of its rows or of any cell of them. An item no table holds is a standalone
// row with its last values.
//
// The table's own state — the value columns, the row anchors, the column stamps and the hold
// records — is one heap object that never moves, so the collection itself may move. A change of
// the rows does its allocating work first (the candidate, its value columns, the hold records
// and the anchors), and its commit cannot throw.
template <typename T>
class ItemVec final : public detail::KeyedBase {
   public:
    using Ptr = std::shared_ptr<T>;
    using const_iterator = typename std::vector<Ptr>::const_iterator;

    ItemVec() = default;
    // Admission of a whole collection of shared items (the loader's and the bulk paths' spelling).
    explicit ItemVec(std::vector<Ptr> items) { assign(std::move(items)); }
    ItemVec(const ItemVec& other) : detail::KeyedBase() { *this = other; }
    ItemVec& operator=(const ItemVec& other) {
        if (this != &other) {
            std::vector<Ptr> clones;
            clones.reserve(other.store_.items().size());
            for (const Ptr& item : other.store_.items()) {
                clones.push_back(std::make_shared<T>(*item));  // a clone's id is detached
            }
            require_admissible(clones, "copy");
            replace_rows(std::move(clones));
        } else {
            store_.touch();  // a self-assignment is a write
        }
        return *this;
    }
    // A move hands the items, their membership record and their table over, re-pointed at the new
    // owner; the moved-from collection is left empty with neither.
    ItemVec(ItemVec&& other) noexcept
        : detail::KeyedBase(),
          membership_(std::move(other.membership_)),
          table_(std::move(other.table_)) {
        store_.edit() = std::move(other.store_.edit());  // the moved-from collection is written too
        if (membership_) {
            membership_->owner = this;
        }
        if (table_) {
            table_->store = &store_;
        }
        other.store_.edit().clear();
    }
    ItemVec& operator=(ItemVec&& other) noexcept {
        if (this != &other) {
            release_all();
            detach_all();
            if (membership_) {
                membership_->owner = nullptr;
            }
            membership_ = std::move(other.membership_);
            table_ = std::move(other.table_);
            store_.edit() = std::move(other.store_.edit());
            if (membership_) {
                membership_->owner = this;
            }
            if (table_) {
                table_->store = &store_;
            }
            other.store_.edit().clear();
            link_items();  // the items now belong where this collection does
        } else {
            store_.touch();  // a self-move-assignment is a write
        }
        return *this;
    }
    ~ItemVec() override {
        release_all();  // a held item outlives its collection with its values (ADR-0012 §1)
        detach_all();
        if (membership_) {
            membership_->owner = nullptr;  // revoked: a held item can never reach this collection
        }
    }

    const_iterator begin() const { return store_.items().begin(); }
    const_iterator end() const { return store_.items().end(); }
    // The collection's membership record — its identity, which a calculation records for the
    // collections it read. Null until the collection first held an item.
    std::shared_ptr<const detail::Membership> record() const noexcept { return membership_; }
    // The identity of the last admitted write. Every non-const member renews it — an insertion, a
    // removal, a replacement or an assignment, of the very items the collection already held and
    // of the collection to itself included — so removing a row and adding the same object back,
    // assigning the same pointers in the same order, and `sites = sites` are each a write its
    // readers see. The store below makes it so by construction; a refused mutation changes nothing
    // and records nothing.
    std::uint64_t generation() const noexcept { return store_.generation(); }
    // ADR-0018: the table's generation — the newer of the last change of the rows and the last
    // write to any cell the table holds.
    std::uint64_t category_stamp() const noexcept {
        return table_ ? table_->category_stamp() : store_.generation();
    }
    // The token of row `i`: from the process-wide counter, never reused. A replacement of the rows
    // gives every row a new one.
    crysta::RowToken token(std::size_t i) const { return table_->anchors.token(i); }
    std::size_t size() const { return store_.items().size(); }
    bool empty() const { return store_.items().empty(); }
    const Ptr& front() const { return store_.items().front(); }
    const Ptr& back() const { return store_.items().back(); }
    const Ptr& operator[](std::size_t i) const { return store_.items()[i]; }

    // By column (ADR-0018 §2): the typed value column that stores one cell field of every row,
    // in row order — `crysta::Column<V>` for a cell of a value, a text or an id, and a
    // parameter's five columns for a parameter. `member` is a field the row's schema names.
    // Read-only: a write goes through the row's cell. A reader that keeps a column's buffer
    // keeps those values: a later write moves the column to another buffer.
    template <typename Field, typename Class>
    const typename detail::FieldColumns<Field>::type& column(Field Class::* member) const {
        using Found = typename detail::FieldColumns<Field>::type;
        static const Found none{};
        const Found* found = nullptr;
        find_column(member, found, none,
                    std::make_index_sequence<std::tuple_size_v<detail::RowColumns<T>>>());
        if (found == nullptr) {
            throw std::invalid_argument(std::string(crysta::RowSchema<T>::name) +
                                        " has no column of that member");
        }
        return *found;
    }

    // Appends the caller's item (shared — reference semantics, ADR-0012 §1), refused when its id is
    // taken or another live collection holds it.
    void push_back(Ptr item) {
        std::vector<Ptr> candidate = store_.items();
        candidate.push_back(std::move(item));
        DefaultIds defaults(candidate);
        require_admissible(candidate, "insertion");
        std::shared_ptr<detail::Membership> record = first_record();
        std::unique_ptr<Table> made = first_table();
        Table& table = made ? *made : *table_;
        std::shared_ptr<crysta::detail::RowAnchor> anchor =
            crysta::detail::AnchorList::fresh(&table, &Table::anchors);
        std::shared_ptr<detail::RowHold> hold = Table::record_of(*candidate.back(), 1);
        table.holds.reserve(candidate.size());
        typename Table::Columns columns = detail::CellHold::columns_of<T>(candidate);
        table.anchors.add_slot();  // the last step that can throw; nothing has changed yet
        install(record, made);
        store_.edit() = std::move(candidate);
        table_->columns = std::move(columns);
        table_->take(*store_.items().back(), std::move(hold), store_.items().size() - 1);
        table_->anchors.fill_last(std::move(anchor), table_.get());
        attach_all();
        defaults.commit();
    }
    // Appends a copy of a value.
    // NOLINTNEXTLINE(performance-unnecessary-value-param): moved into the row for the types that move (experiments)
    void push_back(T value) { push_back(std::make_shared<T>(std::move(value))); }
    // Replaces the item at `i` (the old one is detached; a held reference survives).
    void replace_at(std::size_t i, Ptr item) {
        std::vector<Ptr> candidate = store_.items();
        candidate.at(i) = std::move(item);
        DefaultIds defaults(candidate);
        require_admissible(candidate, "replacement");
        replace_rows(std::move(candidate));
        defaults.commit();
    }
    // Wholesale replacement sharing the passed items (a reordering of this collection's own items
    // included); refused when two share an id or another live collection holds one.
    void assign(std::vector<Ptr> items) {
        DefaultIds defaults(items);
        require_admissible(items, "assignment");
        replace_rows(std::move(items));
        defaults.commit();
    }
    void erase_at(std::size_t i) {
        const Ptr old = store_.items().at(i);
        std::vector<Ptr> rest = store_.items();
        rest.erase(rest.begin() + static_cast<std::ptrdiff_t>(i));
        typename Table::Columns columns = detail::CellHold::columns_of<T>(rest);
        std::vector<std::shared_ptr<const void>> kept(1);
        // The commit: nothing below can throw.
        store_.edit() = std::move(rest);
        table_->release(*old, i);
        table_->columns = std::move(columns);
        table_->anchors.revoke_and_erase(i, i + 1, std::move(kept));
        detach_one(old);
    }
    void clear() {
        if (table_) {
            std::vector<std::shared_ptr<const void>> kept(table_->anchors.size());
            release_all();
            detach_all();
            store_.edit().clear();
            table_->columns = typename Table::Columns();
            table_->anchors.revoke_and_erase(0, table_->anchors.size(), std::move(kept));
            return;
        }
        detach_all();
        store_.edit().clear();
    }

    bool admit_rename(const ItemKey& key, const std::string& next) const override {
        if constexpr (KeyedItem<T>) {
            std::size_t at = store_.items().size();
            for (std::size_t index = 0; index < store_.items().size(); ++index) {
                if (&KeyTraits<T>::key(*store_.items()[index]) == &key) {
                    at = index;
                    break;
                }
            }
            if (at == store_.items().size()) {
                return false;
            }
            const std::string wanted = KeyTraits<T>::canonical(next);
            for (std::size_t index = 0; index < store_.items().size(); ++index) {
                if (index != at &&
                    KeyTraits<T>::canonical(KeyTraits<T>::key(*store_.items()[index]).value()) == wanted) {
                    throw std::invalid_argument(
                        std::string(KeyTraits<T>::category()) + " '" +
                        detail::printable_id(key.value()) + "' cannot be renamed to '" +
                        detail::printable_id(next) + "': another " +
                        KeyTraits<T>::category() + " already has that id, and ids are unique");
                }
            }
            return true;
        } else {
            (void)key;
            (void)next;
            return false;
        }
    }
    // The rows that name a structure or an experiment by id follow its rename; a site's tensor row
    // follows the site's.
    void rename_references(const ItemKey& key, const std::string& next) const override {
        if constexpr (std::is_same_v<T, Structure>) {
            if (Project* project = host()) {
                // Named while the links still name the structure as it was.
                const auto names = detail::parameter_renames(*project, "structure", key, next);
                detail::rename_structure_links(*project, key.value(), next);
                detail::follow_parameter_renames(*project, names);
            }
        } else if constexpr (std::is_same_v<T, BraggPdExperiment>) {
            if (Project* project = host()) {
                const auto names = detail::parameter_renames(*project, "experiment", key, next);
                detail::rename_experiment_rows(*project, key.value(), next);
                detail::follow_parameter_renames(*project, names);
            }
        } else if constexpr (std::is_same_v<T, LineSegment> || std::is_same_v<T, PolynomialTerm>) {
            if (Project* project = host()) detail::follow_background_aliases(*project, key, next);
        } else if constexpr (std::is_same_v<T, AtomSite>) {
            detail::follow_site_references(host(), holder(), key.value(), next);
        } else if constexpr (std::is_same_v<T, AtomSiteAniso> || std::is_same_v<T, AtomSiteMoment>) {
            detail::follow_tensor_rename(holder(), key.value(), next);
        } else if constexpr (std::is_same_v<T, ParameterAlias>) {
            if (Project* project = host()) detail::rename_alias_in_constraints(*project, key.value(), next);
        } else {
            (void)key;
            (void)next;
        }
    }

   private:
    // Admission of a candidate storage: every item is new to this collection or already its own,
    // appears once, is held by no other live collection, and the ids are unique by canonical key.
    class DefaultIds {
       public:
        explicit DefaultIds(const std::vector<Ptr>& candidate) {
            if constexpr (requires { KeyTraits<T>::ordinal_defaults; }) {
                std::unordered_set<std::string> used;
                std::unordered_set<const T*> seen;
                used.reserve(candidate.size());
                seen.reserve(candidate.size());
                std::vector<std::pair<ItemKey*, std::string>> planned;
                planned.reserve(candidate.size());
                changed_.reserve(candidate.size());
                for (const Ptr& item : candidate) {
                    if (!item) throw std::invalid_argument("admission refuses an empty item");
                    if (!seen.insert(item.get()).second)
                        throw std::invalid_argument("admission refuses the same item twice");
                    const auto& key = KeyTraits<T>::key(*item);
                    if (!key.empty() && !used.insert(KeyTraits<T>::canonical(key.value())).second)
                        throw std::invalid_argument(std::string("admission refuses duplicate ") + KeyTraits<T>::category() + " id '" + detail::printable_id(key.value()) + "'");
                }
                // `used` only grows, so the smallest free ordinal never moves back: one pass for all items.
                std::size_t ordinal = 1;
                for (const Ptr& item : candidate) {
                    auto& key = KeyTraits<T>::key(*item);
                    if (!key.empty()) continue;
                    if (key.attached()) throw std::invalid_argument("an attached id must not be empty");
                    while (used.contains(std::to_string(ordinal))) ++ordinal;
                    auto id = std::to_string(ordinal);
                    used.insert(id);
                    planned.emplace_back(&key, std::move(id));
                }
                for (auto& [key, id] : planned) {
                    changed_.emplace_back(key, key->written());
                    key->rename(std::move(id));
                }
            }
        }
        ~DefaultIds() {
            for (auto [key, written] : changed_) {
                key->rename({});
                key->written_ = written;
            }
        }
        void commit() noexcept { changed_.clear(); }
       private:
        std::vector<std::pair<ItemKey*, std::uint64_t>> changed_;
    };
    void require_admissible(const std::vector<Ptr>& candidate, const std::string& where) const {
        if constexpr (KeyedItem<T>) {
            // The first empty item, or the first item that appears again, is refused, in the order of the candidate.
            // Counted once, so a large table is checked in linear time.
            std::unordered_map<const T*, std::size_t> times;
            times.reserve(candidate.size());
            for (const Ptr& item : candidate) {
                if (item) {
                    ++times[item.get()];
                }
            }
            for (const Ptr& item : candidate) {
                if (!item) {
                    throw std::invalid_argument(where + " refuses an empty item");
                }
                if (times[item.get()] > 1) {
                    throw std::invalid_argument(where + " refuses " + KeyTraits<T>::category() + " '" +
                                                detail::printable_id(KeyTraits<T>::key(*item).value()) +
                                                "' twice: one item is stored once, and ids are unique");
                }
            }
            std::vector<std::string> keys;
            keys.reserve(candidate.size());
            for (const Ptr& item : candidate) {
                const ItemKey& key = KeyTraits<T>::key(*item);
                if (key.owner() != nullptr && key.owner() != this) {
                    throw std::invalid_argument(
                        where + " refuses " + KeyTraits<T>::category() + " '" +
                        detail::printable_id(key.value()) +
                        "': it already belongs to another collection — add a copy instead");
                }
                keys.push_back(KeyTraits<T>::canonical(key.value()));
            }
            require_unique_ids(keys, KeyTraits<T>::category(), where);
            if constexpr (std::is_same_v<T, BraggPdExperiment>) {
                for (const Ptr& item : candidate) check_resolution_table(*item, where);
            }
        } else {
            (void)candidate;
            (void)where;  // an unkeyed collection (the background) admits as it always did
        }
    }
    void attach_all() noexcept {
        for (const Ptr& item : store_.items()) {
            if constexpr (KeyedItem<T>) {
                KeyTraits<T>::key(*item).membership_ = membership_;
            }
            RowTraits<T>::link(*item, membership_);
        }
        link_items();
    }
    // A structure's or experiment's own collections take this collection's project link (edi ADR-0024).
    void link_items() noexcept {
        if constexpr (std::is_same_v<T, Structure> || std::is_base_of_v<ExperimentBase, T>) {
            for (const Ptr& item : store_.items()) {
                detail::link_nested(*item, host_link());
            }
        }
    }
    void detach_one(const Ptr& item) noexcept {
        if (!item) {
            return;
        }
        if constexpr (KeyedItem<T>) {
            if (KeyTraits<T>::key(*item).membership_ == membership_) {
                KeyTraits<T>::key(*item).membership_.reset();
            }
        }
        const detail::RowLink* row = RowTraits<T>::primary(*item);
        if (row != nullptr && row->record() == membership_.get()) {
            RowTraits<T>::unlink(*item);
            if constexpr (std::is_same_v<T, Structure> || std::is_base_of_v<ExperimentBase, T>) {
                detail::link_nested(*item, nullptr);  // it left this project
            }
        }
    }
    void detach_all() noexcept {
        for (const Ptr& item : store_.items()) {
            detach_one(item);
        }
    }

    // The items and the identity of their last write, in one place. The vector is private to the
    // store and the only non-const way to it is edit(), which renews the generation first. So no
    // member of the collection — present or future — can change what it holds without recording
    // a write: the compiler refuses the attempt. touch() records a write that changes nothing,
    // which only a self-assignment is.
    class Store {
       public:
        const std::vector<Ptr>& items() const noexcept { return items_; }
        std::vector<Ptr>& edit() noexcept {
            generation_ = detail::Epoch();
            return items_;
        }
        void touch() noexcept { generation_ = detail::Epoch(); }
        std::uint64_t generation() const noexcept { return generation_.value(); }

       private:
        std::vector<Ptr> items_;
        detail::Epoch generation_;
    };

    // ADR-0018: the table's own state — the row anchors, the stamps of its columns and the hold
    // record of each row — as one heap object. It never moves, so it is the owner crysta's anchors
    // name and the address its rows' cells report their writes to, while the collection that holds
    // it may move.
    class Table final : public crysta::detail::RowsBase {
       public:
        Table() : notes{detail::CellHold::value_columns(columns), {}, 0} {
            notes.columns.assign(detail::CellHold::columns<T>(), 0);
        }
        Table(const Table&) = delete;
        Table(Table&&) = delete;
        Table& operator=(const Table&) = delete;
        Table& operator=(Table&&) = delete;
        ~Table() override = default;

        void* row_of(const crysta::detail::RowAnchor* anchor) noexcept override {
            const std::size_t index = anchors.index_of(anchor);
            return index < store->items().size() ? store->items()[index].get() : nullptr;
        }
        const void* row_of(const crysta::detail::RowAnchor* anchor) const noexcept override {
            const std::size_t index = anchors.index_of(anchor);
            return index < store->items().size() ? store->items()[index].get() : nullptr;
        }
        std::uint64_t category_stamp() const noexcept override {
            return std::max(store->generation(), notes.newest);
        }

        // The hold record of `item`, with room for `more` further entries: the record its cells
        // already point at when a table holds it (this one or another), else a new one. This is
        // the allocating step of taking a row, and it changes nothing.
        static std::shared_ptr<detail::RowHold> record_of(const T& item, std::size_t more) {
            const detail::RowHold* held = detail::CellHold::held(item);
            // NOLINTNEXTLINE(cppcoreguidelines-pro-type-const-cast): the record is the tables' own
            std::shared_ptr<detail::RowHold> record =
                held != nullptr ? const_cast<detail::RowHold*>(held)->shared_from_this()
                                : std::make_shared<detail::RowHold>();
            record->tables.reserve(record->tables.size() + more);
            return record;
        }
        // Takes `item` as row `row`, whose values the columns already hold: its cells write to
        // this table from now on, beside every other table that holds the row, and the table
        // notes what they hold.
        // NOLINTNEXTLINE(bugprone-exception-escape): only libc++'s container growth past max_size() raises length_error here
        void take(T& item, std::shared_ptr<detail::RowHold> record, std::size_t row) noexcept {
            record->tables.push_back(detail::Holding{&notes, row});  // room: record_of
            detail::CellHold::hold(item, record.get());
            detail::CellHold::note_all(item, notes);
            holds.push_back(std::move(record));  // room was reserved by the caller
        }
        // Lets row `row` go, and gives every later row the position it moves to. The item's cells
        // no longer write to this row. An item no table holds any more is a standalone row with
        // its last values.
        void release(T& item, std::size_t row) noexcept {
            const std::shared_ptr<detail::RowHold> record = std::move(holds[row]);
            holds.erase(holds.begin() + static_cast<std::ptrdiff_t>(row));
            drop(item, *record, row);
            for (std::size_t later = row; later < holds.size(); ++later) {
                for (detail::Holding& held : holds[later]->tables) {
                    if (held.table == &notes && held.row == later + 1) {
                        held.row = later;
                        break;
                    }
                }
            }
        }
        void drop(T& item, detail::RowHold& record, std::size_t row) noexcept {
            const auto mine = std::find_if(
                record.tables.begin(), record.tables.end(), [this, row](const detail::Holding& held) {
                    return held.table == &notes && held.row == row;
                });
            if (mine != record.tables.end()) {
                record.tables.erase(mine);
            }
            if (record.tables.empty()) {
                detail::CellHold::hold(item, nullptr);
            }
        }

        // The value columns: every cell of every row, a typed column for each schema column.
        using Columns = detail::RowColumns<T>;
        Columns columns;
        crysta::detail::AnchorList anchors;
        detail::TableNotes notes;
        std::vector<std::shared_ptr<detail::RowHold>> holds;  // each row's hold record, in row order
        const Store* store = nullptr;  // the collection's rows; re-pointed when it moves
    };

    // A collection that never held an item has neither a membership record nor a table. The
    // first admission makes both BEFORE its commit, privately, and `install` hands them to the
    // collection at the commit: a step of the preparation that throws leaves the collection with
    // neither, as it was, so `record()` has not changed for a mutator that refused. A collection
    // holding items always has its record, and the record moves with them. Every collection has
    // the record, keyed or not — an unkeyed row's parameters report their attachment through it
    // too (X12).
    std::shared_ptr<detail::Membership> first_record() const {
        if (membership_) {
            return nullptr;
        }
        std::shared_ptr<detail::Membership> made = std::make_shared<detail::Membership>();
        made->owner = this;
        return made;
    }
    std::unique_ptr<Table> first_table() const {
        if (table_) {
            return nullptr;
        }
        std::unique_ptr<Table> made = std::make_unique<Table>();
        made->store = &store_;
        return made;
    }
    void install(std::shared_ptr<detail::Membership>& record,
                 std::unique_ptr<Table>& table) noexcept {
        if (record) {
            membership_ = std::move(record);
        }
        if (table) {
            table_ = std::move(table);
        }
    }
    // Every row is let go: the cells of each no longer report to this table.
    void release_all() noexcept {
        if (table_) {
            const std::vector<Ptr>& items = store_.items();
            for (std::size_t index = 0; index < items.size(); ++index) {
                table_->drop(*items[index], *table_->holds[index], index);
            }
            table_->holds.clear();
        }
    }
    // Replaces the rows by `candidate`, which the caller has admitted. The table lets every old
    // row go, takes the value columns of the result and every row of it; no item's image moves.
    // Every row of the result gets a new anchor (a whole replacement revokes every prior
    // anchor).
    void replace_rows(std::vector<Ptr> candidate) {
        std::shared_ptr<detail::Membership> record = first_record();
        std::unique_ptr<Table> made = first_table();
        Table& table = made ? *made : *table_;
        // Everything that allocates: the value columns of the result, one hold record for each
        // distinct item of it, with room for every time the result holds it, the list of them,
        // and the anchors.
        typename Table::Columns columns = detail::CellHold::columns_of<T>(candidate);
        std::vector<std::shared_ptr<detail::RowHold>> records;
        records.reserve(candidate.size());
        std::unordered_map<const T*, std::size_t> times;
        std::unordered_map<const T*, std::size_t> first;
        times.reserve(candidate.size());
        first.reserve(candidate.size());
        for (const Ptr& item : candidate) {
            ++times[item.get()];
        }
        for (std::size_t index = 0; index < candidate.size(); ++index) {
            const auto [at, added] = first.emplace(candidate[index].get(), index);
            if (!added) {
                records.push_back(records[at->second]);  // the same item again: its one record
                continue;
            }
            records.push_back(Table::record_of(*candidate[index], times[candidate[index].get()]));
        }
        std::vector<std::shared_ptr<detail::RowHold>> next_holds;
        next_holds.reserve(candidate.size());
        crysta::detail::AnchorList next =
            crysta::detail::AnchorList::fresh(&table, &Table::anchors, candidate.size());
        std::vector<std::shared_ptr<const void>> kept(table.anchors.size());
        // The items the result keeps, so the ones it drops are found in linear time.
        std::unordered_set<const T*> kept_items;
        kept_items.reserve(candidate.size());
        for (const Ptr& item : candidate) {
            kept_items.insert(item.get());
        }
        // The commit: nothing below can throw.
        install(record, made);
        std::vector<Ptr>& stored = store_.edit();
        const std::vector<Ptr> old = std::move(stored);
        for (std::size_t index = 0; index < old.size(); ++index) {
            table_->drop(*old[index], *table_->holds[index], index);
        }
        table_->holds = std::move(next_holds);
        stored = std::move(candidate);
        table_->columns = std::move(columns);
        for (std::size_t index = 0; index < stored.size(); ++index) {
            table_->take(*stored[index], std::move(records[index]), index);
        }
        table_->anchors.swap(next);
        next.revoke_and_erase(0, next.size(), std::move(kept));
        table_->anchors.repoint(table_.get());
        for (const Ptr& item : old) {
            if (!kept_items.contains(item.get())) {
                detach_one(item);
            }
        }
        attach_all();
    }

    // The column of schema field `Index`, when that field is `member`.
    template <std::size_t Index, typename Member, typename Found>
    void pick_column(Member member, const Found*& found, const Found& none) const {
        const auto field = std::get<Index>(crysta::RowSchema<T>::fields);
        if constexpr (std::is_same_v<std::remove_const_t<decltype(field)>, Member>) {
            if (field == member) {
                found = table_ ? &std::get<Index>(table_->columns) : &none;
            }
        }
    }
    template <typename Member, typename Found, std::size_t... Index>
    void find_column(Member member, const Found*& found, const Found& none,
                     std::index_sequence<Index...> /*fields*/) const {
        (pick_column<Index>(member, found, none), ...);
    }

    std::shared_ptr<detail::Membership> membership_;
    Store store_;
    std::unique_ptr<Table> table_;
};

// A column crysta computed and published, held as crysta's own immutable buffer. The adapter
// shares it and never copies it, and nothing in edi writes it: edi computes none of these numbers
// (ADR-0073 §1). Empty until a calculation published one.
template <typename T>
class ComputedColumn {
   public:
    using Buffer = std::shared_ptr<const std::vector<T>>;

    ComputedColumn() = default;
    explicit ComputedColumn(Buffer buffer) : buffer_(std::move(buffer)) {}

    const std::vector<T>& values() const noexcept { return buffer_ ? *buffer_ : none(); }
    const Buffer& buffer() const noexcept { return buffer_; }
    std::size_t size() const noexcept { return values().size(); }
    bool empty() const noexcept { return values().empty(); }
    const T& operator[](std::size_t index) const { return values()[index]; }
    auto begin() const noexcept { return values().begin(); }
    auto end() const noexcept { return values().end(); }
    void clear() noexcept { buffer_.reset(); }

   private:
    static const std::vector<T>& none() noexcept {
        static const std::vector<T> empty;
        return empty;
    }

    Buffer buffer_;
};

// One crystallographic site (field names match diffraction-lib and the
// `.edi` format — `_atom_site.id/type_symbol/wyckoff_letter/adp_iso`).
// enable_shared_from_this on the four item types: nanobind's shared_ptr caster then returns a
// true co-owner for an already-shared object instead of an owner-capturing pointer that would
// pin the Python wrapper inside the collection (I4: wrapper release without storage loss). A
// value COPY of an item gets fresh, empty weak state (standard semantics) — deep copies stay
// independent.
struct AtomSite : std::enable_shared_from_this<AtomSite> {
    ItemKey id;  // site id, e.g. "Ca" (the identity-path key);: owned by atom_sites
    // Scattering type symbol, e.g. "Ca". A geometry input: it records its own writes.
    detail::WrittenText type_symbol;
    detail::WrittenText wyckoff_letter = "";  // Wyckoff letter (optional; "" = general)
    // A type IV site's signed stabiliser as its file saved it (`;`-joined signed triplets), so a load restores the
    // site's symmetry as written and never detects it again.
    detail::WrittenText signed_site_symmetry = "";
    // `_atom_site.adp_type`, the type the site's values are in: Biso, Uiso, Bani, Uani or beta
    // (ADR-0027). A file that declares none reads as Biso; a save writes it. A geometry
    // input: it records its own writes.
    detail::WrittenText adp_type = "Biso";
    Parameter fract_x;
    Parameter fract_y;
    Parameter fract_z;
    Parameter occupancy{1.0};
    // The isotropic ADP in the declared type (B or U, Å²); for an anisotropic site, its tensor's
    // equivalent value, which crysta derives.
    Parameter adp_iso{0.0};

    // Attaches the parameter specs. Defined inline in this header so every consumer TU list
    // (the hidden C++ probes compile core sources directly) links unchanged.
    AtomSite();

    // The node's parameters in field order, and the free subset (diffraction-lib's
    // `parameters` / `free_parameters` on every node; the absorbed rows).
    std::vector<Parameter*> parameters() {
        return {&fract_x, &fract_y, &fract_z, &occupancy, &adp_iso};
    }
    std::vector<Parameter*> free_parameters();
    // Whether a collection holds the row this belongs to; that collection sets it.
    detail::RowLink row;
    // This row's identity as a calculation input.
    detail::Epoch epoch;
};

// ADR-0016: an atom-site id keys the site's identity paths and storage.
template <>
struct KeyTraits<AtomSite> {
    static ItemKey& key(AtomSite& site) { return site.id; }
    static const ItemKey& key(const AtomSite& site) { return site.id; }
    static std::string canonical(const std::string& id) { return id; }
    static const char* category() { return "atom site"; }
};

// An atom site is a row of its structure's `atom_sites`.
template <>
struct RowTraits<AtomSite> {
    static void link(AtomSite& site, const std::shared_ptr<detail::Membership>& record) noexcept {
        site.row.link(record);
    }
    static void unlink(AtomSite& site) noexcept { site.row.unlink(); }
    static const detail::RowLink* primary(const AtomSite& site) noexcept { return &site.row; }
};

// The ADP types a site can declare, and which of them hold a tensor (ADR-0027).
inline bool is_adp_type(const std::string& type) {
    return type == "Biso" || type == "Uiso" || type == "Bani" || type == "Uani" || type == "beta";
}
inline bool is_anisotropic_adp_type(const std::string& type) {
    return type == "Bani" || type == "Uani" || type == "beta";
}

// An anisotropic site's displacement tensor (diffraction-lib's `atom_site_aniso`), keyed by the
// site id. The six components are in the site's declared type: U_ij (Uani), B_ij (Bani) or the
// dimensionless beta_ij (beta). Rows exist exactly for the anisotropic sites.
struct AtomSiteAniso : std::enable_shared_from_this<AtomSiteAniso> {
    ItemKey id;  // the site id;: owned by atom_site_aniso
    Parameter adp_11;
    Parameter adp_22;
    Parameter adp_33;
    Parameter adp_12;
    Parameter adp_13;
    Parameter adp_23;

    AtomSiteAniso();

    std::vector<Parameter*> parameters() {
        return {&adp_11, &adp_22, &adp_33, &adp_12, &adp_13, &adp_23};
    }
    std::vector<Parameter*> free_parameters();
    // Whether a collection holds the row this belongs to; that collection sets it.
    detail::RowLink row;
    // This row's identity as a calculation input.
    detail::Epoch epoch;
};

template <>
struct KeyTraits<AtomSiteAniso> {
    static ItemKey& key(AtomSiteAniso& row) { return row.id; }
    static const ItemKey& key(const AtomSiteAniso& row) { return row.id; }
    static std::string canonical(const std::string& id) { return id; }
    static const char* category() { return "anisotropic atom site"; }
};

// A tensor is a row of its structure's `atom_site_aniso`.
template <>
struct RowTraits<AtomSiteAniso> {
    static void link(AtomSiteAniso& row, const std::shared_ptr<detail::Membership>& record) noexcept {
        row.row.link(record);
    }
    static void unlink(AtomSiteAniso& row) noexcept { row.row.unlink(); }
    static const detail::RowLink* primary(const AtomSiteAniso& row) noexcept { return &row.row; }
};

// A magnetic site's moment, keyed by the site id: three components in Bohr magnetons along the cell
// axes, and the symmetry form crysta derives for the site.
struct AtomSiteMoment : std::enable_shared_from_this<AtomSiteMoment> {
    ItemKey id;  // the site id;: owned by atom_site_moment
    Parameter crystalaxis_x;
    Parameter crystalaxis_y;
    Parameter crystalaxis_z;
    detail::WrittenText symmform;
    // A moment fitted in spherical form (crysta's spherical_form): the modulus and two angles are its parameters and
    // the components follow them (follow_spherical_moments). The file writes the components as `.`.
    detail::Written<bool> spherical_form{false};
    Parameter spherical_modulus;
    Parameter spherical_polar;
    Parameter spherical_azimuthal;

    AtomSiteMoment();

    std::vector<Parameter*> parameters() { return {&crystalaxis_x, &crystalaxis_y, &crystalaxis_z}; }
    std::vector<Parameter*> spherical_parameters() { return {&spherical_modulus, &spherical_polar, &spherical_azimuthal}; }
    std::vector<Parameter*> moment_inputs() {
        return spherical_form.get() ? spherical_parameters() : parameters();
    }
    std::vector<Parameter*> free_parameters();
    detail::RowLink row;
    detail::Epoch epoch;
};

template <>
struct KeyTraits<AtomSiteMoment> {
    static ItemKey& key(AtomSiteMoment& row) { return row.id; }
    static const ItemKey& key(const AtomSiteMoment& row) { return row.id; }
    static std::string canonical(const std::string& id) { return id; }
    static const char* category() { return "magnetic atom site"; }
};

template <>
struct RowTraits<AtomSiteMoment> {
    static void link(AtomSiteMoment& row, const std::shared_ptr<detail::Membership>& record) noexcept {
        row.row.link(record);
    }
    static void unlink(AtomSiteMoment& row) noexcept { row.row.unlink(); }
    static const detail::RowLink* primary(const AtomSiteMoment& row) noexcept { return &row.row; }
};

// An atom type's magnetic form factor, keyed by the type symbol: the ion (empty: the type's own), the
// approximation (`j0`, `dipole` or `beyond_dipole`) and the weights C2, C4, C6 of the <j2>, <j4> and
// <j6> terms, which a fit can free. crysta checks and calculates it.
struct MagneticFormFactor : std::enable_shared_from_this<MagneticFormFactor> {
    ItemKey id;  // the type symbol;: owned by magnetic_form_factors
    detail::WrittenText ion = "";
    detail::WrittenText approximation = "j0";
    Parameter j2_coefficient;
    Parameter j4_coefficient;
    Parameter j6_coefficient;

    MagneticFormFactor();

    std::vector<Parameter*> parameters() { return {&j2_coefficient, &j4_coefficient, &j6_coefficient}; }
    std::vector<Parameter*> free_parameters();
    detail::RowLink row;
    detail::Epoch epoch;
};

template <>
struct KeyTraits<MagneticFormFactor> {
    static ItemKey& key(MagneticFormFactor& row) { return row.id; }
    static const ItemKey& key(const MagneticFormFactor& row) { return row.id; }
    static std::string canonical(const std::string& id) { return id; }
    static const char* category() { return "magnetic form factor"; }
};

template <>
struct RowTraits<MagneticFormFactor> {
    static void link(MagneticFormFactor& row, const std::shared_ptr<detail::Membership>& record) noexcept {
        row.row.link(record);
    }
    static void unlink(MagneticFormFactor& row) noexcept { row.row.unlink(); }
    static const detail::RowLink* primary(const MagneticFormFactor& row) noexcept { return &row.row; }
};

// One symmetry-mode amplitude of a Mode-based structure (ADR-0078), keyed `<type>.<number>` as crysta keys it
// (`displacive.1`, `occupancy.2`, `strain.3`): the mode basis stays in the structure's `_iso_` text, and the
// coordinates, occupancies or cell follow the amplitudes. A fit can free one.
struct ModeAmplitude : std::enable_shared_from_this<ModeAmplitude> {
    ItemKey id;  // `<type>.<number>`;: owned by mode_amplitudes
    Parameter value;

    ModeAmplitude();
    // The mode type, `magnetic`, `displacive`, `occupancy` or `strain`, and the mode number.
    std::string type() const { return id.value().substr(0, id.value().find('.')); }
    std::string number() const {
        const std::size_t dot = id.value().find('.');
        return dot == std::string::npos ? std::string() : id.value().substr(dot + 1);
    }

    std::vector<Parameter*> parameters() { return {&value}; }
    std::vector<Parameter*> free_parameters();
    detail::RowLink row;
    detail::Epoch epoch;
};

template <>
struct KeyTraits<ModeAmplitude> {
    static ItemKey& key(ModeAmplitude& row) { return row.id; }
    static const ItemKey& key(const ModeAmplitude& row) { return row.id; }
    static std::string canonical(const std::string& id) { return id; }
    static const char* category() { return "mode amplitude"; }
};

template <>
struct RowTraits<ModeAmplitude> {
    static void link(ModeAmplitude& row, const std::shared_ptr<detail::Membership>& record) noexcept {
        row.row.link(record);
    }
    static void unlink(ModeAmplitude& row) noexcept { row.row.unlink(); }
    static const detail::RowLink* primary(const ModeAmplitude& row) noexcept { return &row.row; }
};

// A structure's magnetic description besides its moments, each category as written: crysta reads,
// checks and writes it.
// One atom type's <jn> coefficients as crysta holds them, and their item names in crysta's order: io.cpp reads them
// through these names, never crysta's own (ADR-0003).
using MagneticRadialCoefficients = crysta::MagneticRadialCoefficients;
inline constexpr const auto& kMagneticRadialItems = crysta::kMagneticRadialItems;
// Where names came from, not what the structure is: two descriptions that differ only in it are the same, so a save
// read back equals what was saved.
struct MagneticNameProvenance : crysta::MagneticGroupName {
    // The parent space group was filled in from the magnetic group (not given by the file or the user): an edit of the
    // group or its setting replaces it. Not saved: a project read back states its parent as given.
    bool parent_inferred = false;
    // The names, keeping where the parent came from.
    void set_names(const crysta::MagneticGroupName& names) { static_cast<crysta::MagneticGroupName&>(*this) = names; }
    friend bool operator==(const MagneticNameProvenance&, const MagneticNameProvenance&) { return true; }
};
struct MagneticDescription {
    crysta::MagneticGroupName group;
    // The names of `group` the program filled from crysta's table (a group chosen by its number, or named from its
    // operators), not the file: the app shows them as derived (edi ADR-0118). A save writes them, so a file read back
    // states them.
    MagneticNameProvenance derived;
    std::vector<std::pair<std::string, crysta::MagneticTransform>> transforms;
    std::vector<std::pair<std::string, std::string>> operations;
    std::vector<std::pair<std::string, std::string>> centerings;
    crysta::ParentSpaceGroup parent;
    std::vector<std::pair<std::string, std::string>> propagation_vectors;
    // The order parameter Add chose: its `_irrep_*` rows and the `_edi_k_selection` restriction,
    // held as written so a reopen, fit and save keep the order the user picked.
    std::vector<std::pair<std::string, crysta::IrrepRow>> irrep_rows;
    crysta::KSelectionRestriction k_selection;
    // An imported magCIF's `_iso_*` declarations, read-only: crysta writes them back unchanged.
    std::vector<crysta::KeptDeclaration> kept_iso;
    // Whether the symmetry-mode family in `kept_iso` failed crysta's checks when the file was read.
    // A family that passed is the structure's mode basis from then on, through every edit and fit;
    // one that failed stays text. Decided once, at reading, and never saved.
    bool mode_family_refused = false;
    // The admitted magnetic matrix and the cell it describes.
    std::vector<std::pair<std::string, crysta::IsoMatrixEntry>> mode_family_matrix;
    std::vector<double> mode_family_cell;
    // The <jn> coefficients a file gives per atom type (`_atom_type_scat`, edi ADR-0078), held as written; crysta
    // takes a type's whole <j0> in place of its ion's table.
    std::vector<std::pair<std::string, MagneticRadialCoefficients>> radial_coefficients;
    // False for a magnetic structure read without `_space_group`: its symmetry comes from its
    // operators (held under P 1), and a save writes no `_space_group`, as crysta decides.
    bool space_group_declared = true;

    bool empty() const noexcept {
        return group.empty() && transforms.empty() && operations.empty() && centerings.empty() &&
               parent.empty() && propagation_vectors.empty() && irrep_rows.empty() && k_selection.empty() &&
               kept_iso.empty() && radial_coefficients.empty();
    }
    friend bool operator==(const MagneticDescription&, const MagneticDescription&) = default;
};

}  // namespace edi

// ADR-0018: the columns of the `_atom_site` table.
namespace crysta {
template <>
struct RowSchema<edi::AtomSite> {
    static constexpr const char* name = "_atom_site";
    static constexpr std::array legacy{"_edi_atom_site"};
    static constexpr auto fields = std::tuple{&edi::AtomSite::id, &edi::AtomSite::type_symbol, &edi::AtomSite::wyckoff_letter, &edi::AtomSite::signed_site_symmetry, &edi::AtomSite::adp_type, &edi::AtomSite::fract_x, &edi::AtomSite::fract_y, &edi::AtomSite::fract_z, &edi::AtomSite::occupancy, &edi::AtomSite::adp_iso};
    static constexpr std::array items{"id", "type_symbol", "wyckoff_letter", "signed_site_symmetry", "adp_type", "fract_x", "fract_y", "fract_z", "occupancy", "adp_iso"};
};

// The columns of the `_atom_site_aniso` table.
template <>
struct RowSchema<edi::AtomSiteAniso> {
    static constexpr const char* name = "_atom_site_aniso";
    static constexpr auto fields = std::tuple{&edi::AtomSiteAniso::id, &edi::AtomSiteAniso::adp_11, &edi::AtomSiteAniso::adp_22, &edi::AtomSiteAniso::adp_33, &edi::AtomSiteAniso::adp_12, &edi::AtomSiteAniso::adp_13, &edi::AtomSiteAniso::adp_23};
    static constexpr std::array items{"id", "adp_11", "adp_22", "adp_33", "adp_12", "adp_13", "adp_23"};
};

// The columns of the `_atom_site_moment` table (ADR-0078).
template <>
struct RowSchema<edi::AtomSiteMoment> {
    static constexpr const char* name = "_atom_site_moment";
    static constexpr auto fields = std::tuple{&edi::AtomSiteMoment::id,
                                              &edi::AtomSiteMoment::crystalaxis_x,
                                              &edi::AtomSiteMoment::crystalaxis_y,
                                              &edi::AtomSiteMoment::crystalaxis_z,
                                              &edi::AtomSiteMoment::symmform,
                                              &edi::AtomSiteMoment::spherical_modulus,
                                              &edi::AtomSiteMoment::spherical_polar,
                                              &edi::AtomSiteMoment::spherical_azimuthal};
    static constexpr std::array items{
        "id",       "crystalaxis_x",     "crystalaxis_y",   "crystalaxis_z",
        "symmform", "spherical_modulus", "spherical_polar", "spherical_azimuthal"};
};

// The columns of the `_magnetic_form_factor` table.
template <>
struct RowSchema<edi::MagneticFormFactor> {
    static constexpr const char* name = "_magnetic_form_factor";
    static constexpr auto fields =
        std::tuple{&edi::MagneticFormFactor::id, &edi::MagneticFormFactor::ion, &edi::MagneticFormFactor::approximation,
                   &edi::MagneticFormFactor::j2_coefficient, &edi::MagneticFormFactor::j4_coefficient,
                   &edi::MagneticFormFactor::j6_coefficient};
    static constexpr std::array items{"type_symbol", "ion", "approximation", "j2_coefficient", "j4_coefficient",
                                      "j6_coefficient"};
    // The CIF spelling: magCIF has no form-factor items, so CIF takes local names.
    static constexpr std::array legacy{"_edi_magnetic_form_factor"};
};

// The symmetry-mode amplitudes (edi ADR-0078): one row type for the magnetic, displacive, occupancy and strain modes,
// ISODISTORT's four mode loops, whose rows crysta reads and writes with the rest of the family.
template <>
struct RowSchema<edi::ModeAmplitude> {
    static constexpr const char* name = "_iso_displacivemode";
    static constexpr auto fields = std::tuple{&edi::ModeAmplitude::id, &edi::ModeAmplitude::value};
    static constexpr std::array items{"ID", "value"};
    static constexpr std::array legacy{"_iso_magneticmode", "_iso_occupancymode", "_iso_strainmode"};
    // The magnetic loop keys the amplitude by ID and keeps the declared name with the basis.
    static constexpr std::array cif{"_iso_magneticmode_ID", "_iso_magneticmode_label"};
};
}  // namespace crysta

namespace edi {

// The space-group category: the Hermann-Mauguin designation plus the raw ITA
// coordinate-system code — `""` code = absent: the adapter takes the name-only
// resolution path; present => the exact (name, code) setting via crysta's
// resolve_space_group_by_hm_code, all fail-closed policy staying in crysta's resolver.
struct SpaceGroup {
    // e.g. "I 21 3", and e.g. "2" for F d -3 m origin choice 2. Geometry inputs: each records its
    // own writes.
    detail::WrittenText name_h_m;
    detail::WrittenText coord_system_code;
    // `_space_group.it_number` (IUCr IT number). Presence-tracked:
    // absent when the source carried no tag, written back iff present. Identity stays the
    // (name_h_m, coord_system_code) pair the adapter resolves on.
    std::optional<int> it_number;
    // Renewed by every Python write, whatever value it leaves.
    detail::Epoch epoch;
    // ADR-0018: the row of this object's non-loop categories.
    detail::CategoryRow table_row;
    // The structure this setting belongs to (edi ADR-0078: a magnetic structure's setting change
    // goes through crysta's acceptance rule).
    detail::HolderSlot holder;
};

// A crystal structure's cell: the six cell parameters.
struct Cell {
    Parameter length_a{1.0};
    Parameter length_b{1.0};
    Parameter length_c{1.0};
    Parameter angle_alpha{90.0};  // degrees
    Parameter angle_beta{90.0};
    Parameter angle_gamma{90.0};

    Cell();  // attaches the parameter specs (inline below, like AtomSite's)

    std::vector<Parameter*> parameters() {
        return {&length_a, &length_b, &length_c, &angle_alpha, &angle_beta, &angle_gamma};
    }
    std::vector<Parameter*> free_parameters();
    // Whether a collection holds the row this belongs to; that collection sets it.
    detail::RowLink row;
    // This row's identity as a calculation input.
    detail::Epoch epoch;
    // ADR-0018: the row of this object's non-loop categories.
    detail::CategoryRow table_row;
    // The structure this cell is the cell of (edi ADR-0078: a magnetic cell edit is checked
    // against the structure's operators).
    detail::HolderSlot holder;
};

// The structure's bond-generation cutoffs, in angstrom. Each is presence-tracked: an unset one
// takes crysta's default (0 and 0.25), and a structure that declares neither writes no `_geom`. edi
// stores them; crysta's bond rule reads them.
struct Geom {
    // Each records its own writes: assigning the value it holds is a write.
    detail::Written<std::optional<double>> min_bond_distance_cutoff;
    detail::Written<std::optional<double>> bond_distance_inc;
    // The bond rules by element pair; a pair without one follows the automatic rule.
    detail::Written<std::map<ElementPair, BondRule>> bond_rules;
    // ADR-0018: the row of this object's non-loop categories.
    detail::CategoryRow table_row;
};

// A view window in fractional coordinates, inclusive at both ends of each axis (crysta
// `ViewWindow`). It is view state, so edi keeps it and passes it to the read; crysta stores none.
struct ViewWindow {
    std::array<double, 3> min{0.0, 0.0, 0.0};
    std::array<double, 3> max{1.0, 1.0, 1.0};
};

// Crysta's computed structure categories, each column crysta's own immutable buffer (shared,
// never copied, never written here). edi computes none of these numbers: no expansion, no bond,
// no distance and no Cartesian coordinate. Every `id` is positional, the 1-based row.
struct SpaceGroupSymop {  // `_space_group_symop`
    ComputedColumn<std::string> operation_xyz;
    std::size_t size() const noexcept { return operation_xyz.size(); }
};
struct ExpandedAtomSites {  // `_expanded_atom_site`
    ComputedColumn<std::string> atom_site_id;
    ComputedColumn<std::string> site_symmetry;
    ComputedColumn<double> fract_x;
    ComputedColumn<double> fract_y;
    ComputedColumn<double> fract_z;
    ComputedColumn<double> cartn_x;
    ComputedColumn<double> cartn_y;
    ComputedColumn<double> cartn_z;
    ComputedColumn<double> occupancy;
    ComputedColumn<double> u_iso;
    ComputedColumn<std::int32_t> cluster_id;
    std::size_t size() const noexcept { return atom_site_id.size(); }
};
struct ExpandedAtomSiteMoments {  // `_expanded_atom_site_moment`
    ComputedColumn<std::string> atom_site_id;
    ComputedColumn<std::string> site_symmetry;
    ComputedColumn<double> crystalaxis_x;
    ComputedColumn<double> crystalaxis_y;
    ComputedColumn<double> crystalaxis_z;
    std::size_t size() const noexcept { return atom_site_id.size(); }
};
struct GeomBonds {  // `_geom_bond`
    ComputedColumn<std::int32_t> expanded_atom_site_id_1;
    ComputedColumn<std::int32_t> expanded_atom_site_id_2;
    ComputedColumn<std::string> atom_site_label_1;
    ComputedColumn<std::string> atom_site_label_2;
    ComputedColumn<std::string> site_symmetry_1;
    ComputedColumn<std::string> site_symmetry_2;
    ComputedColumn<double> distance;
    std::size_t size() const noexcept { return distance.size(); }
};
struct CartnTransform {  // `_atom_sites_cartn_transform`: r = M x, row-major
    std::array<double, 9> matrix{};
    std::string axes;
};
struct StructureGeometry {
    SpaceGroupSymop space_group_symop;
    ExpandedAtomSites expanded_atom_sites;
    ExpandedAtomSiteMoments expanded_atom_site_moments;
    GeomBonds geom_bond;
    CartnTransform atom_sites_cartn_transform;
    ViewWindow window;
};

namespace detail {
struct GeometrySource;  // what a structure's stored geometry was computed from (below)
}  // namespace detail

struct Structure : std::enable_shared_from_this<Structure> {
    // The structure's own sites and tensors know it (KeyedBase::holder), so a copy marks them
    // again. A structure is copied, never moved (its name's ItemKey cannot move).
    Structure() noexcept { hold_rows(); }
    Structure(const Structure& other);
    Structure& operator=(const Structure&) = default;
    ~Structure() = default;

    detail::EntityId entity;
    // Datablock id, e.g. "ncaf" ("" for programmatic models);: owned by Project::structures,
    // which compares its canonical key (an empty name is `structure`).
    ItemKey name;
    SpaceGroup space_group;
    Cell cell;
    ItemVec<AtomSite> atom_sites;  // Shared items, deep-copied with the structure
    // The anisotropic sites' tensors, one row per such site (ADR-0027).
    ItemVec<AtomSiteAniso> atom_site_aniso;
    // The magnetic sites' moments, one row per magnetic site, and the rest of the magnetic
    // description; both empty for a structure without magnetic order.
    ItemVec<AtomSiteMoment> atom_site_moment;
    detail::Written<MagneticDescription> magnetic;
    // The magnetic atom types' form factors, one row per type a file or an edit declares.
    ItemVec<MagneticFormFactor> magnetic_form_factors;
    // The symmetry-mode amplitudes, one row per mode of the magnetic family and of each displacive, occupancy or
    // strain family in `magnetic.kept_iso`, in mode order; empty for a structure with no family.
    ItemVec<ModeAmplitude> mode_amplitudes;
    // Element -> coherent bound neutron scattering length b_c (fm). Empty => the adapter uses crysta's
    // default table (load_neutron_scattering); a non-empty map overrides it (isotopes / custom lengths).
    // A loop category held in one cell; written whole or with `modify`.
    detail::Written<std::map<std::string, double>> scattering_lengths_fm;
    // How the Structure view shows this structure (`_structure_view`, by item name: atom_view, atom_scale, ...),
    // saved with it; empty: the view's defaults. No calculation reads it. Written whole.
    detail::Written<std::map<std::string, std::string>> view;
    // How the structure's reflection intensities are calculated (`_structure.calc_method`, edi ADR-0114): crysta's
    // token, empty for Rietveld. Le Bail and Pawley take them from the measured pattern; the atoms are kept and
    // saved under every method. Changed through select_calc_method.
    detail::WrittenText calc_method;
    // Keep the cell and site values of a Crystal report exact when saving it as native.
    bool preserve_crystal_identity = false;
    // The enabled mode families, in popup and file order.
    std::vector<std::string> mode_families;
    // The fixed target companion tags the file declared, including blank items.
    std::set<std::string> fixed_target_uncertainty_companions;
    // ADR-0018: the row of the structure's own non-loop category (`_structure`).
    detail::CategoryRow table_row;

    // The cell's parameters, then every site's, in collection order.
    std::vector<Parameter*> parameters();
    std::vector<Parameter*> free_parameters();
    // This structure's identity as a calculation input.
    detail::Epoch epoch;

    // The bond cutoffs — an input of the computed structure categories and of nothing else.
    Geom geom;
    // The computed structure categories for the unit cell, crysta's (structure_geometry below), and
    // what they were computed from. Project::calculate() fills them; a value read fills them too.
    StructureGeometry geometry;
    std::shared_ptr<const detail::GeometrySource> geometry_source;
    // Whether `geometry` describes this structure now: it was computed here, and no geometry input
    // — a cell value, the space group, the site rows, a site's id, type symbol, coordinates,
    // occupancy or ADP, `geom` — was written since. Every such input records its own writes
    // (detail::Written, detail::WrittenText, ItemKey, ItemVec::generation), so the answer holds
    // for every route, native ones and equal-value writes included. A write to anything else — the
    // structure's name, its scattering lengths, a Wyckoff letter, an experiment — leaves it
    // current. A UI reads through it and never computes; a copy is never current.
    bool geometry_current() const;
    // The value read: computes `geometry` through crysta when it is not current, then returns it.
    // Throws what crysta throws; nothing earlier stays readable.
    const StructureGeometry& current_geometry();

   private:
    void hold_rows() noexcept {
        cell.holder.structure = this;
        space_group.holder.structure = this;
        atom_sites.holder_ = this;
        atom_site_aniso.holder_ = this;
        atom_site_moment.holder_ = this;
        magnetic_form_factors.holder_ = this;
        mode_amplitudes.holder_ = this;
    }
};

inline Structure::Structure(const Structure& other)
    : std::enable_shared_from_this<Structure>(other),
      entity(other.entity),
      name(other.name),
      space_group(other.space_group),
      cell(other.cell),
      atom_sites(other.atom_sites),
      atom_site_aniso(other.atom_site_aniso),
      atom_site_moment(other.atom_site_moment),
      magnetic(other.magnetic),
      magnetic_form_factors(other.magnetic_form_factors),
      mode_amplitudes(other.mode_amplitudes),
      scattering_lengths_fm(other.scattering_lengths_fm),
      view(other.view),
      calc_method(other.calc_method),
      preserve_crystal_identity(other.preserve_crystal_identity),
      mode_families(other.mode_families),
      fixed_target_uncertainty_companions(other.fixed_target_uncertainty_companions),
      epoch(other.epoch),
      geom(other.geom),
      geometry(other.geometry),
      geometry_source(other.geometry_source) {
    hold_rows();
}

namespace detail {

// Set while a site rename carries its tensor row along, the one rename a held row admits.
inline thread_local bool following_site = false;

// The structure's kept symmetry-mode rows (`magnetic.kept_iso`) with the site `from` named `to`.
// Throws when a row names the site in a way that cannot be rewritten.
std::vector<crysta::KeptDeclaration> mode_rows_with_renamed_site(const Structure& structure,
                                                                 const std::string& from,
                                                                 const std::string& to);

inline void follow_site_rename(Structure* structure, const std::string& from, const std::string& to) {
    if (structure == nullptr || from == to) {
        return;
    }
    // Refused before anything is written.
    std::vector<crysta::KeptDeclaration> mode_rows;
    if (!structure->magnetic->kept_iso.empty()) {
        mode_rows = mode_rows_with_renamed_site(*structure, from, to);
    }
    // The site's tensor and moment rows take the new id, or neither does.
    ItemKey* tensor = nullptr;
    ItemKey* moment = nullptr;
    for (const auto& row : structure->atom_site_aniso) {
        if (row->id.value() == from) {
            tensor = &row->id;
        }
    }
    for (const auto& row : structure->atom_site_moment) {
        if (row->id.value() == from) {
            moment = &row->id;
        }
    }
    following_site = true;
    try {
        if (tensor != nullptr) {
            *tensor = to;
        }
        try {
            if (moment != nullptr) {
                *moment = to;
            }
        } catch (...) {
            if (tensor != nullptr) {
                *tensor = from;
            }
            throw;
        }
    } catch (...) {
        following_site = false;
        throw;
    }
    following_site = false;
    if (mode_rows != structure->magnetic->kept_iso) {
        structure->magnetic.modify(
            [&](MagneticDescription& magnetic) { magnetic.kept_iso = std::move(mode_rows); });
    }
}

inline void follow_tensor_rename(Structure* structure, const std::string& from, const std::string& to) {
    if (structure == nullptr || from == to || following_site) {
        return;
    }
    for (const auto& site : structure->atom_sites) {
        if (site->id.value() == from) {
            throw std::invalid_argument("the row of site '" + detail::printable_id(from) +
                                        "' cannot be renamed to '" + detail::printable_id(to) +
                                        "' on its own: it follows its site; rename the site");
        }
    }
}

}  // namespace detail

// The ONE geometry read. crysta computes the four categories for `window` from the structure as
// it is now; edi shares the buffers. Pure: it stores nothing. Throws crysta's
// std::invalid_argument on a window or a `geom` value it refuses.
StructureGeometry structure_geometry(const Structure& structure, const ViewWindow& window = {});

// A geometry computed for a view window, with what it was computed from, so its holder can ask
// whether it still describes the structure (window_geometry_current).
struct WindowGeometry {
    StructureGeometry geometry;
    std::shared_ptr<const detail::GeometrySource> source;
};
WindowGeometry window_geometry(const Structure& structure, const ViewWindow& window);
bool window_geometry_current(const Structure& structure, const WindowGeometry& result);

// crysta's defaults for the two `geom` values (0 and 0.25 angstrom), which an unset one takes.
double default_min_bond_distance_cutoff();
double default_bond_distance_inc();
// The pair of `a` and `b`, in text order.
ElementPair element_pair(std::string a, std::string b);
// The element a type symbol bonds as (D and 2H bond as H), as crysta looks up its radius and rules.
std::string bond_element(const std::string& type_symbol);
// Why `rule` cannot be the rule of `pair`, or empty when it can (crysta's checks).
std::string bond_rule_refusal(const ElementPair& pair, const BondRule& rule);
// The automatic bond range of a pair under the structure's `geom`: [cutoff, r_a + r_b + margin].
std::pair<double, double> automatic_bond_range(const Geom& geom, const ElementPair& pair);
// The element pairs of the structure's atom sites, each once and in text order, sorted.
std::vector<ElementPair> structure_element_pairs(const Structure& structure);
// One row per element pair of the structure's atom sites, in pair order, then any declared rule for a
// pair the structure no longer holds (kept and saved, bonding nothing).
std::vector<BondPairRow> bond_pair_rows(const Structure& structure);

// The structure's calculation method as crysta reads it (edi ADR-0114): `rietveld`, `le_bail` or `pawley`, Rietveld
// when it states none. Throws crysta's refusal for a token crysta does not know.
std::string calc_method_token(const Structure& structure);
// Le Bail or Pawley: the structure takes its intensities from the measured pattern.
bool extracts_intensities(const Structure& structure);
// The extracted intensity rows of Pawley structures and of Le Bail ones, in `experiment`'s rows or, when it is empty,
// every experiment's (edi ADR-0114 §5). A structure whose method crysta cannot read counts in neither.
struct IntensityCounts {
    int pawley = 0;
    int le_bail = 0;
};
IntensityCounts extracted_intensity_counts(const Project& project, const std::string& experiment = {});
// The key of the Laue orbit each h k l of the structure belongs to, as `_extracted_intensity` names its rows (crysta's
// extracted_intensity_key), in order. Throws when the structure's symmetry does not resolve.
std::vector<std::array<int, 3>> extracted_intensity_keys(const Structure& structure,
                                                         const std::vector<std::array<int, 3>>& hkls);
// Marks every parameter with crysta's fit rule (fittability.hpp); Project::free_parameters reads the idle marks.
void refresh_fittability(Project& project);
// Whether crysta can take the project's intensities from the data with nothing free, by its rule (fits_intensities): a
// Le Bail or a Pawley structure linked to powder data, a Pawley row without a free mark counting as free. An
// independent fit asks it of an experiment beside others with free parameters (edi ADR-0114 §5). False for a project
// whose structures are all Rietveld, which crosses nothing.
bool fits_intensities(Project& project);

// ADR-0016: a structure name is a datablock, compared by its canonical key.
template <>
struct KeyTraits<Structure> {
    static ItemKey& key(Structure& structure) { return structure.name; }
    static const ItemKey& key(const Structure& structure) { return structure.name; }
    static std::string canonical(const std::string& name) { return datablock_key(name, "structure"); }
    static const char* category() { return "structure"; }
};

// A structure is a row of the project's `structures`; its cell is its parameter category (its
// sites are rows of their own collection).
template <>
struct RowTraits<Structure> {
    static void link(Structure& structure, const std::shared_ptr<detail::Membership>& record) noexcept {
        structure.cell.row.link(record);
    }
    static void unlink(Structure& structure) noexcept { structure.cell.row.unlink(); }
    static const detail::RowLink* primary(const Structure& structure) noexcept {
        return &structure.cell.row;
    }
};

}  // namespace edi

// ADR-0018: the structure collection is a table of datablock rows. Its one column is the id; a
// datablock's own fields live in its own categories.
namespace crysta {
template <>
struct RowSchema<edi::Structure> {
    static constexpr const char* name = "structure";
    static constexpr auto fields = std::tuple{&edi::Structure::name};
    static constexpr std::array items{"data_"};
};
}  // namespace crysta

namespace edi {

// One line-segment background anchor: fixed position (TOF), refinable intensity.
struct LineSegment : std::enable_shared_from_this<LineSegment> {
    ItemKey id;
    detail::Written<double> position{0.0};
    Parameter intensity{0.0};

    LineSegment() { intensity.spec = &spec::background_intensity; }

    std::vector<Parameter*> parameters() { return {&intensity}; }
    std::vector<Parameter*> free_parameters();
    // Whether a collection holds the row this belongs to; that collection sets it.
    detail::RowLink row;
    // This row's identity as a calculation input.
    detail::Epoch epoch;
};

template <>
struct KeyTraits<LineSegment> {
    static constexpr bool ordinal_defaults = true;
    static ItemKey& key(LineSegment& point) { return point.id; }
    static const ItemKey& key(const LineSegment& point) { return point.id; }
    static std::string canonical(const std::string& id) {
        if (id.empty()) throw std::invalid_argument("background id must not be empty");
        return id;
    }
    static const char* category() { return "background point"; }
};

/// An exclusion interval with a collection-owned stored identifier (ADR-0029). A powder's interval is on its
/// pattern's axis (`axis` empty); a single crystal's names its axis, `d_spacing` or `sin_theta_over_lambda`.
struct ExcludedRegion : std::enable_shared_from_this<ExcludedRegion> {
    ItemKey id;
    detail::Written<double> first{0.0};
    detail::Written<double> second{0.0};
    detail::WrittenText axis;
    detail::RowLink row;
    detail::Epoch epoch;
    ExcludedRegion(double start = 0.0, double end = 0.0) : first(start), second(end) {}
};
template <>
struct KeyTraits<ExcludedRegion> {
    static constexpr bool ordinal_defaults = true;
    static ItemKey& key(ExcludedRegion& region) { return region.id; }
    static const ItemKey& key(const ExcludedRegion& region) { return region.id; }
    static std::string canonical(const std::string& id) {
        if (id.empty()) throw std::invalid_argument("excluded-region id must not be empty");
        return id;
    }
    static const char* category() { return "excluded region"; }
};
template <>
struct RowTraits<ExcludedRegion> {
    static void link(ExcludedRegion& region, const std::shared_ptr<detail::Membership>& record) noexcept { region.row.link(record); }
    static void unlink(ExcludedRegion& region) noexcept { region.row.unlink(); }
    static const detail::RowLink* primary(const ExcludedRegion& region) noexcept { return &region.row; }
};

// ADR-0129: a knot of the instrument resolution table (`_instrument_profile_table`), ascending in position. A CW row uses
// two_theta and the two FWHMs, a TOF row d_spacing, the Gaussian variance, the Lorentzian FWHM, the rise and
// decay rates and the centre shift; crysta checks which columns the experiment's family needs.
struct PeakTableRow : std::enable_shared_from_this<PeakTableRow> {
    ItemKey id;
    detail::Written<double> two_theta{0.0};
    detail::Written<double> d_spacing{0.0};
    detail::Written<double> broad_gauss_fwhm{0.0};
    detail::Written<double> broad_gauss_variance{0.0};
    detail::Written<double> broad_lorentz_fwhm{0.0};
    detail::Written<double> rise_alpha{0.0};
    detail::Written<double> decay_beta{0.0};
    detail::Written<double> centre_shift{0.0};
    detail::RowLink row;
    detail::Epoch epoch;
};
template <>
struct KeyTraits<PeakTableRow> {
    static constexpr bool ordinal_defaults = true;
    static ItemKey& key(PeakTableRow& row) { return row.id; }
    static const ItemKey& key(const PeakTableRow& row) { return row.id; }
    static std::string canonical(const std::string& id) {
        if (id.empty()) throw std::invalid_argument("resolution-table id must not be empty");
        return id;
    }
    static const char* category() { return "resolution table"; }
};
template <>
struct RowTraits<PeakTableRow> {
    static void link(PeakTableRow& row, const std::shared_ptr<detail::Membership>& record) noexcept { row.row.link(record); }
    static void unlink(PeakTableRow& row) noexcept { row.row.unlink(); }
    static const detail::RowLink* primary(const PeakTableRow& row) noexcept { return &row.row; }
};

// ADR-0129: an item an instrument file supplied (`_instrument_file_item`), its tag and the value the file gave.
struct InstrumentFileItem : std::enable_shared_from_this<InstrumentFileItem> {
    ItemKey id;
    detail::WrittenText tag;
    detail::WrittenText value;
    detail::RowLink row;
    detail::Epoch epoch;
};
template <>
struct KeyTraits<InstrumentFileItem> {
    static constexpr bool ordinal_defaults = true;
    static ItemKey& key(InstrumentFileItem& row) { return row.id; }
    static const ItemKey& key(const InstrumentFileItem& row) { return row.id; }
    static std::string canonical(const std::string& id) {
        if (id.empty()) throw std::invalid_argument("instrument-file item id must not be empty");
        return id;
    }
    static const char* category() { return "instrument file item"; }
};
template <>
struct RowTraits<InstrumentFileItem> {
    static void link(InstrumentFileItem& row, const std::shared_ptr<detail::Membership>& record) noexcept { row.row.link(record); }
    static void unlink(InstrumentFileItem& row) noexcept { row.row.unlink(); }
    static const detail::RowLink* primary(const InstrumentFileItem& row) noexcept { return &row.row; }
};

/// A single crystal's reflection left out of the fit by its indices (`_excluded_reflection`). The indices are
/// reduced under the experiment's merge mode, so a merged mode leaves out the reflection's equivalents too.
struct ExcludedReflection : std::enable_shared_from_this<ExcludedReflection> {
    ItemKey id;
    detail::Written<int> index_h{0};
    detail::Written<int> index_k{0};
    detail::Written<int> index_l{0};
    detail::RowLink row;
    detail::Epoch epoch;
    ExcludedReflection(int h = 0, int k = 0, int l = 0) : index_h(h), index_k(k), index_l(l) {}
};
template <>
struct KeyTraits<ExcludedReflection> {
    static constexpr bool ordinal_defaults = true;
    static ItemKey& key(ExcludedReflection& row) { return row.id; }
    static const ItemKey& key(const ExcludedReflection& row) { return row.id; }
    static std::string canonical(const std::string& id) {
        if (id.empty()) throw std::invalid_argument("excluded-reflection id must not be empty");
        return id;
    }
    static const char* category() { return "excluded reflection"; }
};
template <>
struct RowTraits<ExcludedReflection> {
    static void link(ExcludedReflection& row, const std::shared_ptr<detail::Membership>& record) noexcept { row.row.link(record); }
    static void unlink(ExcludedReflection& row) noexcept { row.row.unlink(); }
    static const detail::RowLink* primary(const ExcludedReflection& row) noexcept { return &row.row; }
};

/// One row of a powder experiment's `_extracted_intensity` loop (edi ADR-0114): the |F|² a Le Bail
/// or Pawley fit holds for one Laue orbit of one structure, in the units of F² calc. The row is named by its
/// structure and the orbit's indices; its id is its place in the loop and is never written. Only a Pawley
/// structure's values are fitted.
struct ExtractedIntensity : std::enable_shared_from_this<ExtractedIntensity> {
    ItemKey id;
    detail::WrittenText structure_id;
    detail::Written<int> index_h{0};
    detail::Written<int> index_k{0};
    detail::Written<int> index_l{0};
    Parameter f_squared{1.0};

    ExtractedIntensity() { f_squared.spec = &spec::extracted_intensity_f_squared; }

    std::vector<Parameter*> parameters() { return {&f_squared}; }
    detail::RowLink row;
    detail::Epoch epoch;
};
template <>
struct KeyTraits<ExtractedIntensity> {
    static constexpr bool ordinal_defaults = true;
    static ItemKey& key(ExtractedIntensity& row) { return row.id; }
    static const ItemKey& key(const ExtractedIntensity& row) { return row.id; }
    static std::string canonical(const std::string& id) {
        if (id.empty()) throw std::invalid_argument("extracted-intensity id must not be empty");
        return id;
    }
    static const char* category() { return "extracted intensity"; }
};
template <>
struct RowTraits<ExtractedIntensity> {
    static void link(ExtractedIntensity& row, const std::shared_ptr<detail::Membership>& record) noexcept { row.row.link(record); }
    static void unlink(ExtractedIntensity& row) noexcept { row.row.unlink(); }
    static const detail::RowLink* primary(const ExtractedIntensity& row) noexcept { return &row.row; }
};

/// One row of a time-of-flight powder experiment's `_special_reflection` loop, FullProf's special
/// reflection: for one Laue orbit of one structure it adds to the Gaussian variance, the Lorentzian width
/// and the position. Named by its structure and the orbit's indices; its id is its place in the loop.
struct SpecialReflection : std::enable_shared_from_this<SpecialReflection> {
    ItemKey id;
    detail::WrittenText structure_id;
    detail::Written<int> index_h{0};
    detail::Written<int> index_k{0};
    detail::Written<int> index_l{0};
    Parameter broad_gauss_sigma_0{0.0};
    Parameter broad_lorentz_gamma_0{0.0};
    Parameter calib_d_to_tof_offset{0.0};

    SpecialReflection() {
        broad_gauss_sigma_0.spec = &spec::special_reflection_broad_gauss_sigma_0;
        broad_lorentz_gamma_0.spec = &spec::special_reflection_broad_lorentz_gamma_0;
        calib_d_to_tof_offset.spec = &spec::special_reflection_calib_d_to_tof_offset;
    }

    std::vector<Parameter*> parameters() { return {&broad_gauss_sigma_0, &broad_lorentz_gamma_0, &calib_d_to_tof_offset}; }
    detail::RowLink row;
    detail::Epoch epoch;
};
template <>
struct KeyTraits<SpecialReflection> {
    static constexpr bool ordinal_defaults = true;
    static ItemKey& key(SpecialReflection& row) { return row.id; }
    static const ItemKey& key(const SpecialReflection& row) { return row.id; }
    static std::string canonical(const std::string& id) {
        if (id.empty()) throw std::invalid_argument("special-reflection id must not be empty");
        return id;
    }
    static const char* category() { return "special reflection"; }
};
template <>
struct RowTraits<SpecialReflection> {
    static void link(SpecialReflection& row, const std::shared_ptr<detail::Membership>& record) noexcept { row.row.link(record); }
    static void unlink(SpecialReflection& row) noexcept { row.row.unlink(); }
    static const detail::RowLink* primary(const SpecialReflection& row) noexcept { return &row.row; }
};

// A background point is a row of its experiment's `background`.
template <>
struct RowTraits<LineSegment> {
    static void link(LineSegment& point, const std::shared_ptr<detail::Membership>& record) noexcept {
        point.row.link(record);
    }
    static void unlink(LineSegment& point) noexcept { point.row.unlink(); }
    static const detail::RowLink* primary(const LineSegment& point) noexcept { return &point.row; }
};

}  // namespace edi

// ADR-0018: the columns of the `_background` table.
namespace crysta {
template <>
struct RowSchema<edi::LineSegment> {
    static constexpr const char* name = "_background";
    static constexpr auto fields = std::tuple{&edi::LineSegment::id, &edi::LineSegment::position, &edi::LineSegment::intensity};
    static constexpr std::array items{"id", "position", "intensity"};
    static constexpr std::array legacy{"_pd_background", "_easydiffraction_background"};
    static constexpr std::array cif{"_pd_background_line_segment_intensity"};
    // The `_background.type` this table serves.
    static constexpr std::array variants{"line-segment"};
};
}  // namespace crysta

namespace crysta {
template <>
struct RowSchema<edi::ExcludedRegion> {
    static constexpr const char* name = "_excluded_region";
    static constexpr auto fields = std::tuple{&edi::ExcludedRegion::id, &edi::ExcludedRegion::first, &edi::ExcludedRegion::second,
                                              &edi::ExcludedRegion::axis};
    static constexpr std::array items{"id", "start", "end", "axis"};
    static constexpr std::array legacy{"_easydiffraction_excluded_region"};
};
template <>
struct RowSchema<edi::PeakTableRow> {
    static constexpr const char* name = "_instrument_profile_table";
    static constexpr auto fields = std::tuple{&edi::PeakTableRow::id, &edi::PeakTableRow::two_theta, &edi::PeakTableRow::d_spacing,
                                              &edi::PeakTableRow::broad_gauss_fwhm, &edi::PeakTableRow::broad_gauss_variance,
                                              &edi::PeakTableRow::broad_lorentz_fwhm, &edi::PeakTableRow::rise_alpha,
                                              &edi::PeakTableRow::decay_beta, &edi::PeakTableRow::centre_shift};
    static constexpr std::array items{"id", "two_theta", "d_spacing", "broad_gauss_fwhm", "broad_gauss_variance",
                                      "broad_lorentz_fwhm", "rise_alpha", "decay_beta", "centre_shift"};
};
template <>
struct RowSchema<edi::InstrumentFileItem> {
    static constexpr const char* name = "_instrument_file_item";
    static constexpr auto fields = std::tuple{&edi::InstrumentFileItem::id, &edi::InstrumentFileItem::tag, &edi::InstrumentFileItem::value};
    static constexpr std::array items{"id", "tag", "value"};
};
template <>
struct RowSchema<edi::ExcludedReflection> {
    static constexpr const char* name = "_excluded_reflection";
    static constexpr auto fields = std::tuple{&edi::ExcludedReflection::id, &edi::ExcludedReflection::index_h,
                                              &edi::ExcludedReflection::index_k, &edi::ExcludedReflection::index_l};
    static constexpr std::array items{"id", "index_h", "index_k", "index_l"};
};
// The id is the row's place, which no file item carries; a row is named by its structure and indices.
template <>
struct RowSchema<edi::ExtractedIntensity> {
    static constexpr const char* name = "_extracted_intensity";
    static constexpr auto fields = std::tuple{&edi::ExtractedIntensity::id, &edi::ExtractedIntensity::structure_id,
                                              &edi::ExtractedIntensity::index_h, &edi::ExtractedIntensity::index_k,
                                              &edi::ExtractedIntensity::index_l, &edi::ExtractedIntensity::f_squared};
    static constexpr std::array items{"", "structure_id", "index_h", "index_k", "index_l", "f_squared"};
    static constexpr std::array legacy{"_edi_extracted_intensity"};
};
template <>
struct RowSchema<edi::SpecialReflection> {
    static constexpr const char* name = "_special_reflection";
    static constexpr auto fields = std::tuple{&edi::SpecialReflection::id, &edi::SpecialReflection::structure_id,
                                              &edi::SpecialReflection::index_h, &edi::SpecialReflection::index_k,
                                              &edi::SpecialReflection::index_l, &edi::SpecialReflection::broad_gauss_sigma_0,
                                              &edi::SpecialReflection::broad_lorentz_gamma_0,
                                              &edi::SpecialReflection::calib_d_to_tof_offset};
    static constexpr std::array items{"", "structure_id", "index_h", "index_k", "index_l", "broad_gauss_sigma_0",
                                      "broad_lorentz_gamma_0", "calib_d_to_tof_offset"};
};
}

namespace edi {
/// Snapshot exclusion bounds for numerical consumers.
inline std::vector<std::pair<double, double>> excluded_region_ranges(const ItemVec<ExcludedRegion>& rows) {
    std::vector<std::pair<double, double>> ranges;
    ranges.reserve(rows.size());
    for (const auto& region : rows) ranges.emplace_back(region->first.get(), region->second.get());
    return ranges;
}
/// Whether `start` to `end` is a region: finite and in order. One point is a region too, with `start` equal to `end`.
inline bool is_excluded_range(double start, double end) {
    return std::isfinite(start) && std::isfinite(end) && start <= end;
}
/// Whether `x` lies in one of `ranges`, both ends included, whichever end comes first.
inline bool in_excluded_ranges(const std::vector<std::pair<double, double>>& ranges, double x) {
    return std::any_of(ranges.begin(), ranges.end(), [x](const auto& range) {
        return x >= std::min(range.first, range.second) && x <= std::max(range.first, range.second);
    });
}
/// Construct rows for the bounds-only replacement API.
inline ItemVec<ExcludedRegion> excluded_region_rows(const std::vector<std::pair<double, double>>& ranges) {
    ItemVec<ExcludedRegion> rows;
    for (const auto& [start, end] : ranges) rows.push_back(ExcludedRegion(start, end));
    return rows;
}


// One term of a polynomial or Chebyshev background (diffraction-lib
// `PolynomialTerm`): its id, which names its coefficient (`background.<id>.coef`, as every loop row is named;
// a term read without one takes its ordinal), its fixed order m and its refinable coefficient B_m.
struct PolynomialTerm : std::enable_shared_from_this<PolynomialTerm> {
    ItemKey id;
    detail::Written<int> order{0};
    Parameter coef{0.0};

    PolynomialTerm() { coef.spec = &spec::background_coef; }

    std::vector<Parameter*> parameters() { return {&coef}; }
    std::vector<Parameter*> free_parameters();
    // Whether a collection holds the row this belongs to; that collection sets it.
    detail::RowLink row;
    // This row's identity as a calculation input.
    detail::Epoch epoch;
};

template <>
struct KeyTraits<PolynomialTerm> {
    static constexpr bool ordinal_defaults = true;
    static ItemKey& key(PolynomialTerm& term) { return term.id; }
    static const ItemKey& key(const PolynomialTerm& term) { return term.id; }
    static std::string canonical(const std::string& id) {
        if (id.empty()) throw std::invalid_argument("background term id must not be empty");
        return id;
    }
    static const char* category() { return "background term"; }
};

// A background term is a row of its experiment's `background_terms`.
template <>
struct RowTraits<PolynomialTerm> {
    static void link(PolynomialTerm& term, const std::shared_ptr<detail::Membership>& record) noexcept {
        term.row.link(record);
    }
    static void unlink(PolynomialTerm& term) noexcept { term.row.unlink(); }
    static const detail::RowLink* primary(const PolynomialTerm& term) noexcept { return &term.row; }
};

}  // namespace edi

// The columns of the `_background` table when `_background.type` is
// `chebyshev` or `polynomial`. `_background` is a type-switched category: the selector and the
// model's constants are its one-row schema (BackgroundCategory), and each type's rows are the loop
// schema whose `variants` names it.
namespace crysta {
template <>
struct RowSchema<edi::PolynomialTerm> {
    static constexpr const char* name = "_background";
    static constexpr auto fields =
        std::tuple{&edi::PolynomialTerm::id, &edi::PolynomialTerm::order, &edi::PolynomialTerm::coef};
    static constexpr std::array items{"id", "order", "coef"};
    static constexpr std::array variants{"chebyshev", "polynomial"};
};
}  // namespace crysta

namespace edi {

// ---: the four experiment-type axes (upstream's classification, typed) -------------------
//
// diffraction-lib identifies an experiment by four independent typed enums and selects the item
// class from the combination; edi mirrors the axes exactly (names, values, verbatim tokens) so a
// new axis is a new field, never a new product of enum values. The old single-axis
// `ExperimentKind` and the verbatim `beam_mode` string are retired: consumers switch on
// `experiment_type` axes, and each enum's token IS the verbatim `.edi` spelling.
enum class SampleFormEnum : std::uint8_t { POWDER, SINGLE_CRYSTAL };
enum class BeamModeEnum : std::uint8_t { CONSTANT_WAVELENGTH, TIME_OF_FLIGHT };
enum class RadiationProbeEnum : std::uint8_t { NEUTRON, XRAY };
enum class ScatteringTypeEnum : std::uint8_t { BRAGG, TOTAL };

// The typed peak-profile selector (was the bare `peak_type` string). Only the profiles edi can
// compute are members; the two reserved CW rung tokens stay refused BY NAME in the loader and
// factories exactly as before (they are not representable states).
enum class PeakProfileTypeEnum : std::uint8_t {
    TOF_JORGENSEN,
    TOF_JORGENSEN_VON_DREELE,
    // The constant-wavelength family, named for what each profile is.
    CWL_TCH_PSEUDO_VOIGT,
    CWL_TCH_PSEUDO_VOIGT_FCJ,
    CWL_PSEUDO_VOIGT_BERAR_BALDINOZZI,
    TOF_PSEUDO_VOIGT,
    CWL_GAUSSIAN,
    CWL_LORENTZIAN,
    CWL_PSEUDO_VOIGT,
    TOF_IKEDA_CARPENTER,
    CWL_PSEUDO_VOIGT_FCJ,
};

// Verbatim tokens (the `.edi` spellings; the CW beam mode has a SPACE and is quoted on write).
inline const char* token(SampleFormEnum value) {
    return value == SampleFormEnum::POWDER ? "powder" : "single crystal";
}
inline const char* token(BeamModeEnum value) {
    return value == BeamModeEnum::CONSTANT_WAVELENGTH ? "constant wavelength" : "time-of-flight";
}
inline const char* token(RadiationProbeEnum value) {
    return value == RadiationProbeEnum::NEUTRON ? "neutron" : "xray";
}
inline const char* token(ScatteringTypeEnum value) {
    return value == ScatteringTypeEnum::BRAGG ? "bragg" : "total";
}
inline const char* token(PeakProfileTypeEnum value) {
    switch (value) {
        case PeakProfileTypeEnum::TOF_JORGENSEN: return "tof_jorgensen";
        case PeakProfileTypeEnum::TOF_JORGENSEN_VON_DREELE: return "tof_jorgensen_von_dreele";
        case PeakProfileTypeEnum::CWL_GAUSSIAN: return "cwl_gaussian";
        case PeakProfileTypeEnum::CWL_LORENTZIAN: return "cwl_lorentzian";
        case PeakProfileTypeEnum::CWL_PSEUDO_VOIGT: return "cwl_pseudo_voigt";
        case PeakProfileTypeEnum::CWL_PSEUDO_VOIGT_BERAR_BALDINOZZI:
            return "cwl_pseudo_voigt_berar_baldinozzi";
        case PeakProfileTypeEnum::CWL_TCH_PSEUDO_VOIGT: return "cwl_tch_pseudo_voigt";
        case PeakProfileTypeEnum::CWL_TCH_PSEUDO_VOIGT_FCJ: return "cwl_tch_pseudo_voigt_fcj";
        case PeakProfileTypeEnum::CWL_PSEUDO_VOIGT_FCJ: return "cwl_pseudo_voigt_fcj";
        case PeakProfileTypeEnum::TOF_PSEUDO_VOIGT: return "tof_pseudo_voigt";
        case PeakProfileTypeEnum::TOF_IKEDA_CARPENTER: return "tof_ikeda_carpenter";
    }
    return "tof_jorgensen";
}

// The constant-wavelength profile family: which optional `_peak` slots a CW
// profile token carries. U, V, W belong to every one. A registered extension token keeps the
// family default, the TCH pseudo-Voigt.
struct CwlProfileSlots {
    bool lorentz_xy = false;  // broad_lorentz_x/y: the TCH pair
    bool mixing_eta = false;  // mixing_eta_0/1: the two pseudo-Voigts
    bool fcj = false;         // asym_fcj_1/2
    bool beba = false;        // asym_beba_a0/b0/a1/b1 and asym_beba_limit
};
inline CwlProfileSlots cwl_profile_slots(const std::string& token) {
    CwlProfileSlots result;
    result.beba = token == "cwl_pseudo_voigt_berar_baldinozzi";
    result.mixing_eta = result.beba || token == "cwl_pseudo_voigt" || token == "cwl_pseudo_voigt_fcj";
    result.fcj = token == "cwl_tch_pseudo_voigt_fcj" || token == "cwl_pseudo_voigt_fcj";
    result.lorentz_xy = !result.mixing_eta && token != "cwl_gaussian" && token != "cwl_lorentzian";
    return result;
}

// The experiment-type category: four presence-tracked axes (std::optional — absent means the
// source declared nothing; the writer emits a tag iff present) with the declared edi defaults.
// Three defaults match upstream; `beam_mode` deliberately defaults TIME_OF_FLIGHT where upstream
// defaults CW — edi's entire pre-CW corpus is TOF and the loader derives the mode from the
// `_peak_profile.function` family when the tag is absent (argued divergence, parity document).
struct ExperimentType {
    std::optional<SampleFormEnum> sample_form;
    std::optional<BeamModeEnum> beam_mode;
    std::optional<RadiationProbeEnum> radiation_probe;
    std::optional<ScatteringTypeEnum> scattering_type;

    SampleFormEnum effective_sample_form() const { return sample_form.value_or(SampleFormEnum::POWDER); }
    BeamModeEnum effective_beam_mode() const { return beam_mode.value_or(BeamModeEnum::TIME_OF_FLIGHT); }
    RadiationProbeEnum effective_radiation_probe() const {
        return radiation_probe.value_or(RadiationProbeEnum::NEUTRON);
    }
    ScatteringTypeEnum effective_scattering_type() const {
        return scattering_type.value_or(ScatteringTypeEnum::BRAGG);
    }
    // The experiment's description (ADR-0054), each held as declared and empty until
    // declared, `?` and `.` included: the dimensionality (`1d`, the only one) and the polarisation
    // (`unpolarised` for neutron, the inapplicable `.` for X-ray).
    std::string dimensionality;
    std::string polarisation;
    std::string effective_dimensionality() const { return dimensionality.empty() ? "1d" : dimensionality; }
    std::string effective_polarisation() const {
        if (!polarisation.empty()) {
            return polarisation;
        }
        return effective_radiation_probe() == RadiationProbeEnum::XRAY ? "." : "unpolarised";
    }
    // Renewed by every Python write, whatever value it leaves.
    detail::Epoch epoch;
    // ADR-0018: the row of this object's non-loop categories.
    detail::CategoryRow table_row;
};

// One bank's measured pattern. Supplied by the caller to a joint refinement, and — from — also
// read from a project's embedded `_data.*` loop by the loader. The axis is MODE-NAMED and
// presence-tracked — exactly one of `two_theta` / `time_of_flight` is
// engaged (both-or-neither fails closed at every loader/refinement boundary, and the
// engaged axis must agree with the owning experiment's `experiment_type.beam_mode`);
// `intensity_meas` is the measured intensity and `intensity_meas_su` its standard uncertainty
// (never a derived Poisson approximation). `axis()` is the mode-agnostic accessor.
//
// ADR-0018 §6: the measured columns are columns of the `_data` table, each a recording cell that
// holds the column's values in place, in the node. The vector a read returns is therefore one
// object for as long as the node lives, as the plain vector member was: a reference to it,
// `axis()` included, stays valid and current through the first write to an empty column, through
// every later write, and through a copy, an assignment and a move of the node, whose source keeps
// its own vector objects. A disengaged axis has no vector to refer to, as an empty optional had
// none. A write is an assignment or a
// `write_column`, and each records itself; no non-const reference to the values exists.
struct PdDataBase {
    detail::Written<std::optional<std::vector<double>>> two_theta;
    detail::Written<std::optional<std::vector<double>>> time_of_flight;
    detail::Written<std::vector<double>> intensity_meas;
    detail::Written<std::vector<double>> intensity_meas_su;
    // Each axis value as the file read writes it ("10.0500"), shown and saved as it is: none for a computed axis. A value changed
    // since no longer matches its text, so a reader compares the two. Shared by the copies of the data.
    std::shared_ptr<const std::vector<std::string>> axis_text;
    // diffraction-lib's computed `_data` columns on the engaged axis: crysta's published units,
    // which Project::calculate() reads through crysta's current-result path. They land in the
    // model, never returned alongside it, and are empty until a calculation ran. An excluded row's
    // numbers are NaN, never 0; `calc_status` says
    // `incl` or `excl`.
    ComputedColumn<double> d_spacing;
    ComputedColumn<double> intensity_calc;
    ComputedColumn<double> intensity_bkg;
    ComputedColumn<std::string> calc_status;
    // crysta's structure curves (its ADR-0096): each linked structure's calculated curve above the background,
    // row-major, one value per point and structure in `component_order` (the structures' ids). Empty until a
    // calculation ran, and when no structure is linked.
    ComputedColumn<double> component_intensities_net;
    // A magnetic structure's curve in its magnetic part (the profile from |M⊥|² alone) and its
    // nuclear part (the net curve less it), in the layout of component_intensities_net. Empty unless a linked structure
    // is magnetic and seen by neutrons.
    ComputedColumn<double> component_intensities_magnetic;
    ComputedColumn<double> component_intensities_nuclear;
    ComputedColumn<std::string> component_order;
    // ADR-0021 §2: crysta's residual — measured minus calculated on the included rows, NaN on
    // the excluded ones, empty for a calculation-only experiment. Published with the columns
    // above; never saved, and not a Python member.
    ComputedColumn<double> residual;
    // A reflection of the calculated pattern has a negative surface roughness factor: the curve is no specimen's
    // pattern, and no file takes it (pattern_csv).
    bool negative_roughness = false;
    // What this calculation warned of, one entry for each warning: a save, which calculates the rounded values again,
    // says only what is new.
    std::vector<std::string> warnings;
    // This data node's identity as a calculation input, and, for a data object handed out by the
    // Python `data` getter, the experiment node it came from.
    detail::Epoch epoch;
    detail::DataSource source;
    // Review 9 F1: renewed by every write to a measured or axis column, whatever value it leaves, so
    // an equal-value write stales the categories; kept apart from `epoch`, which links a handed-out
    // object to this node.
    detail::Epoch written;

    // An axis or observation write clears derived columns. A live view writes through to its data node.
    void write_column(detail::Written<std::vector<double>> PdDataBase::* column,
                      std::vector<double> values);
    void write_axis(detail::Written<std::optional<std::vector<double>>> PdDataBase::* axis,
                    std::optional<std::vector<double>> values);
    // Whether this handed-out object's computed columns still describe its experiment — the node it
    // came from is still in place, the experiment's computed categories are current, and these are
    // still that node's columns. An object no getter handed out answers false.
    bool computed_current() const;
    // The computed columns a value read of this handed-out object returns — its experiment's
    // current ones, calculated first when they are not (ExperimentBase::ensure_computed, whose
    // errors it throws). An object no experiment node stands behind — never handed out, or its node
    // since replaced — has no computed columns.
    const PdDataBase& computed_for_read() const;

    void clear_computed() noexcept {
        d_spacing.clear();
        intensity_calc.clear();
        intensity_bkg.clear();
        calc_status.clear();
        component_intensities_net.clear();
        component_intensities_magnetic.clear();
        component_intensities_nuclear.clear();
        component_order.clear();
        residual.clear();
        negative_roughness = false;
        warnings.clear();
    }

    // The engaged axis — fails closed on none-or-both (I13), so no caller can read an
    // ambiguous pattern.
    const std::vector<double>& axis() const {
        if (two_theta.has_value() == time_of_flight.has_value()) {
            throw std::invalid_argument(
                "edi PdDataBase: exactly one of two_theta / time_of_flight must be engaged");
        }
        return two_theta ? *two_theta : *time_of_flight;
    }
};

// ---: the experiment category tree (the flat 38-field ExperimentBase is retired) -------------

// The peak-profile category. TOF names follow the `.edi`/upstream vocabulary
// (`rise_alpha_*`/`decay_beta_*` the back-to-back exponential, `broad_gauss_*`/`broad_lorentz_*`
// the broadening channels — the channel is named once, in the prefix, per upstream `55f93a10`).
// The five CW parameters keep the presence-tracking idiom: `std::nullopt` means never supplied,
// so a TOF experiment carries no CW state at all; the loader requires all five on a
// `cwl-*` experiment and the adapter fails closed on a programmatic CW model missing one.
struct PeakBase {
    // The profile selector TOKEN (seam 20 / I15, registration-live): the verbatim `_peak_profile.function`
    // string, so a class-plus-registration extension is representable without a rebuild —
    // crysta's storage shape, mirrored. Presence-tracked: absent keeps the historical TOF path
    // and the writer emits `_peak_profile.function` iff present. The three shipped kernels keep their
    // PeakProfileTypeEnum spellings on the Python surface (the view's getter maps them); the
    // two reserved CW rungs stay refused by name in the loader.
    std::optional<std::string> type;
    double cutoff_fwhm = 20.0;
    // TOF Gaussian / back-to-back exponential block.
    Parameter rise_alpha_0, rise_alpha_1, decay_beta_0, decay_beta_1;
    Parameter broad_gauss_sigma_0, broad_gauss_sigma_1, broad_gauss_sigma_2;
    // TOF Lorentzian (JvD) block; all zero for a pure Jorgensen experiment. The size and strain
    // terms are each phase's, in SampleBroadening.
    Parameter broad_lorentz_gamma_0, broad_lorentz_gamma_1, broad_lorentz_gamma_2;
    // CW block, presence-tracked and engaged only on the `_peak_profile.function` that carries each slot
    // (cwl_profile_slots): Caglioti U/V/W on every CW profile, the TCH Lorentz X/Y with the optional
    // constant Z, and the pseudo-Voigt mixing eta = eta_0 + eta_1 2theta.
    OptionalParameter broad_gauss_u, broad_gauss_v, broad_gauss_w;
    OptionalParameter broad_lorentz_x, broad_lorentz_y, broad_lorentz_z;
    OptionalParameter mixing_eta_0, mixing_eta_1;
    // The CW asymmetry coefficients, likewise — Finger-Cox-Jephcoat (S/L, D/L) on
    // `cwl_tch_pseudo_voigt_fcj` and `cwl_pseudo_voigt_fcj`, Berar-Baldinozzi on `cwl_pseudo_voigt_berar_baldinozzi`.
    OptionalParameter asym_fcj_1, asym_fcj_2;
    OptionalParameter asym_beba_a0, asym_beba_b0, asym_beba_a1, asym_beba_b1;
    OptionalParameter asym_beba_limit;  // FullProf AsyLim, deg; default 180
    // ADR-0129: the crossover law's back-to-back times, engaged under `_instrument.calib_d_to_tof_law crossover`.
    OptionalParameter rise_time_epithermal_0, decay_time_epithermal_0, rise_time_epithermal_1, decay_time_epithermal_1, rise_time_thermal_0, decay_time_thermal_0, rise_time_thermal_1, decay_time_thermal_1;
    // ADR-0129: `_peak_correction`, the project's corrections to an instrument file's peak items. The family's whole
    // list is engaged when the block declares any of them (detail::peak_resolution_slots names each one's family).
    OptionalParameter correction_rise_alpha_0, correction_rise_alpha_1, correction_decay_beta_0, correction_decay_beta_1, correction_broad_gauss_sigma_0, correction_broad_gauss_sigma_1, correction_broad_gauss_sigma_2, correction_broad_lorentz_gamma_0, correction_broad_lorentz_gamma_1, correction_broad_lorentz_gamma_2;
    OptionalParameter correction_broad_gauss_u, correction_broad_gauss_v, correction_broad_gauss_w, correction_broad_lorentz_x, correction_broad_lorentz_y;
    OptionalParameter correction_rise_time_epithermal_0, correction_decay_time_epithermal_0, correction_rise_time_epithermal_1, correction_decay_time_epithermal_1, correction_rise_time_thermal_0, correction_decay_time_thermal_0, correction_rise_time_thermal_1, correction_decay_time_thermal_1;
    // ADR-0129: the CW widths' angular laws, `tan` (Caglioti) or `two_theta`, and where the instrument widths come
    // from, `law` or `table` (the experiment's `peak_table`). Tokens are crysta's dictionary options.
    std::string gauss_law = "tan_theta";
    std::string lorentz_law = "tan_theta";
    std::string resolution_kind = "law";
    // `_peak_profile.width_model`: "combined", "separate", or empty for what the experiment implies
    // (width_model in instrument_file.hpp gives the one in effect; edi ADR-0143).
    std::string width_model;
    // The Ikeda-Carpenter storage constant kappa, engaged only on `tof_ikeda_carpenter`, which
    // carries it where the back-to-back types carry decay_beta_1.
    OptionalParameter storage_kappa;

    // FIRST peak field walk, shared by public parameters and narrow Undo.
    static constexpr std::array fixed_parameter_members{&PeakBase::rise_alpha_0,&PeakBase::rise_alpha_1,&PeakBase::decay_beta_0,&PeakBase::decay_beta_1,&PeakBase::broad_gauss_sigma_0,&PeakBase::broad_gauss_sigma_1,&PeakBase::broad_gauss_sigma_2,&PeakBase::broad_lorentz_gamma_0,&PeakBase::broad_lorentz_gamma_1,&PeakBase::broad_lorentz_gamma_2};
    static constexpr std::array optional_parameter_members{&PeakBase::broad_gauss_u,&PeakBase::broad_gauss_v,&PeakBase::broad_gauss_w,&PeakBase::broad_lorentz_x,&PeakBase::broad_lorentz_y,&PeakBase::broad_lorentz_z,&PeakBase::mixing_eta_0,&PeakBase::mixing_eta_1,&PeakBase::asym_fcj_1,&PeakBase::asym_fcj_2,&PeakBase::asym_beba_a0,&PeakBase::asym_beba_b0,&PeakBase::asym_beba_a1,&PeakBase::asym_beba_b1,&PeakBase::asym_beba_limit,&PeakBase::storage_kappa,&PeakBase::rise_time_epithermal_0,&PeakBase::decay_time_epithermal_0,&PeakBase::rise_time_epithermal_1,&PeakBase::decay_time_epithermal_1,&PeakBase::rise_time_thermal_0,&PeakBase::decay_time_thermal_0,&PeakBase::rise_time_thermal_1,&PeakBase::decay_time_thermal_1,&PeakBase::correction_rise_alpha_0,&PeakBase::correction_rise_alpha_1,&PeakBase::correction_decay_beta_0,&PeakBase::correction_decay_beta_1,&PeakBase::correction_broad_gauss_sigma_0,&PeakBase::correction_broad_gauss_sigma_1,&PeakBase::correction_broad_gauss_sigma_2,&PeakBase::correction_broad_lorentz_gamma_0,&PeakBase::correction_broad_lorentz_gamma_1,&PeakBase::correction_broad_lorentz_gamma_2,&PeakBase::correction_broad_gauss_u,&PeakBase::correction_broad_gauss_v,&PeakBase::correction_broad_gauss_w,&PeakBase::correction_broad_lorentz_x,&PeakBase::correction_broad_lorentz_y,&PeakBase::correction_rise_time_epithermal_0,&PeakBase::correction_decay_time_epithermal_0,&PeakBase::correction_rise_time_epithermal_1,&PeakBase::correction_decay_time_epithermal_1,&PeakBase::correction_rise_time_thermal_0,&PeakBase::correction_decay_time_thermal_0,&PeakBase::correction_rise_time_thermal_1,&PeakBase::correction_decay_time_thermal_1};

    PeakBase();  // attaches the parameter specs (inline below)

    // The block's parameters in field order, present optionals included (R18).
    std::vector<Parameter*> parameters();
    // Whether a collection holds the row this belongs to; that collection sets it.
    detail::RowLink row;
    // This row's identity as a calculation input.
    detail::Epoch epoch;
    // ADR-0018: the row of this object's non-loop categories.
    detail::CategoryRow table_row;
};

namespace detail {
// Narrow FIRST peak Undo transfer: no general OptionalParameter assignment policy.
// All cells, detached memberships and retired-owner vectors precede any live write.
struct PreparedPeakRestore {
    PeakBase* target;
    PeakBase image;
    struct PeakRetirement {
        OptionalParameter* slot;
        std::shared_ptr<Membership> detached;
        std::vector<std::shared_ptr<OptionalParameter::ParameterCell>> retired;
    };
    std::vector<PeakRetirement> retirements;
    PreparedPeakRestore(PeakBase& into,PeakBase before):target(&into),image(std::move(before)) {
        retirements.reserve(PeakBase::optional_parameter_members.size());
        for(auto member:PeakBase::optional_parameter_members) {
            auto& current=into.*member;auto& incoming=image.*member;
            if(current.live_ && !incoming.live_) {
                auto retired=current.retired_;retired.push_back(current.live_);
                retirements.push_back({&current,std::make_shared<Membership>(),std::move(retired)});
            }
        }
    }
    void commit() noexcept {
        static_assert(std::is_nothrow_move_assignable_v<Parameter>);
        target->type.swap(image.type);target->cutoff_fwhm=image.cutoff_fwhm;target->width_model.swap(image.width_model);
        for(auto member:PeakBase::fixed_parameter_members)target->*member=std::move(image.*member);
        for(auto member:PeakBase::optional_parameter_members) {
            auto& current=target->*member;auto& incoming=image.*member;
            if(current.live_ && incoming.live_)current.live_->parameter=std::move(incoming.live_->parameter);
            else if(!current.live_ && incoming.live_) {
                current.live_.swap(incoming.live_);
                current.live_->parameter.category.point_at(target->row);
            } else if(current.live_) {
                // The exact live owner to retire was retained during preparation.
                auto found=std::find_if(retirements.begin(),retirements.end(),[&](const auto& row){return row.slot==&current;});
                auto& link=current.live_->removed;link.link(found->detached);link.unlink();
                current.live_->parameter.category.point_at(link);
                current.retired_.swap(found->retired);current.live_.reset();
            }
        }
        target->epoch=Epoch();
    }
};
} // namespace detail

// The instrument category: the 4-term d<->TOF calibration (it is crysta's instrument[3] and
// diffraction-lib's TofPdInstrument.calib_d_to_tof_reciprocal), the bank take-off angle
// (degrees — the unit lives in the spec metadata, not the name), and the presence-tracked CW
// pair.
struct InstrumentBase {
    Parameter calib_d_to_tof_offset, calib_d_to_tof_linear, calib_d_to_tof_quadratic,
        calib_d_to_tof_reciprocal;
    Parameter setup_twotheta_bank{152.827};
    OptionalParameter setup_wavelength, calib_twotheta_offset;
    // The CW line shifts (SyCos, SySin), presence-tracked — absent is the loader's default 0 on
    // both sides, so a model that never declared them crosses exactly as before.
    OptionalParameter calib_sample_displacement, calib_sample_transparency;
    // The X-ray CW monochromator polarization (K, 2theta_m in degrees), presence-tracked. An X-ray CW
    // load engages both at upstream's default 0 (K = 0 is no correction); a neutron or TOF experiment
    // never carries them.
    OptionalParameter setup_polarization_coefficient, setup_monochromator_twotheta;
    // The X-ray CW K-alpha doublet: the second wavelength and its intensity relative to the first,
    // presence-tracked like the polarization pair (a ratio of 0 is a single wavelength).
    OptionalParameter setup_wavelength_2, setup_wavelength_2_to_1_ratio;
    // The instrument and facility that measured the experiment (ADR-0054), text held as
    // declared and empty until declared; `?` states an unknown one.
    std::string name;
    std::string facility;
    // ADR-0129: the TOF calibration law, `polynomial` or `crossover` (FullProf's thermal/epithermal law).
    std::string calib_d_to_tof_law = "polynomial";
    // ADR-0129: the crossover law's items, engaged under `calib_d_to_tof_law crossover`.
    OptionalParameter calib_d_to_tof_thermal_offset, calib_d_to_tof_thermal_linear, calib_d_to_tof_thermal_reciprocal, calib_crossover_position, calib_crossover_width;
    // ADR-0129: `_instrument_correction`, the project's corrections to an instrument file's calibration; the family's
    // whole list is engaged when the block declares any of them.
    OptionalParameter correction_calib_d_to_tof_linear, correction_calib_d_to_tof_quadratic, correction_calib_d_to_tof_thermal_offset, correction_calib_d_to_tof_thermal_linear, correction_calib_d_to_tof_thermal_reciprocal, correction_calib_crossover_position, correction_calib_crossover_width;

    InstrumentBase();  // attaches the parameter specs (inline below)

    std::vector<Parameter*> parameters();  // field order, present optionals included (R18)
    // Whether a collection holds the row this belongs to; that collection sets it.
    detail::RowLink row;
    // This row's identity as a calculation input.
    detail::Epoch epoch;
    // ADR-0018: the row of this object's non-loop categories.
    detail::CategoryRow table_row;
};

// One row of the `_linked_structure` loop: a structure (phase) the experiment's pattern sums, its
// scale, and whether it takes part. A disabled link is kept and saved but neither calculated nor
// fitted. Keyed by the structure's datablock name.
struct LinkedStructure : std::enable_shared_from_this<LinkedStructure> {
    ItemKey structure_id;  // Owned by the experiment's linked_structures (e.g. "ncaf")
    Parameter scale{1.0};
    detail::Written<bool> enabled{true};
    // A time-of-flight phase's Sabine extinction; 0 and fixed is none.
    Parameter extinction{0.0};
    detail::Written<std::string> fixed_peak_profile;
    // The lower d (Å) of this structure's magnetic reflections in this experiment: "auto" takes the d crysta derives
    // from the magnetic form factors, "manual" takes magnetic_d_min, as FullProf's DLIM does, and "full" sets no limit.
    detail::WrittenText magnetic_d_min_mode = "auto";
    detail::Written<std::optional<double>> magnetic_d_min;
    // This phase's agreement in its experiment at the project's last fit (`_fit_result_phase`, keyed by the
    // experiment and the structure; crysta's LinkedStructure carries the same): R_Bragg and R_F as fractions.
    // Absent when the project holds no fit result.
    std::optional<double> fit_bragg_r_factor;
    std::optional<double> fit_f_r_factor;
    std::optional<double> fit_magnetic_r_factor;  // a phase with magnetic scattering (edi #139)

    LinkedStructure() {
        scale.spec = &spec::linked_structure_scale;
        extinction.spec = &spec::linked_structure_extinction;
    }
    // Whether the phase declares an extinction: a nonzero or free coefficient.
    bool has_extinction() const { return extinction.value.get() != 0.0 || extinction.free.get(); }

    std::vector<Parameter*> parameters() {  // R18
        return {&scale, &extinction};
    }
    // Whether a collection holds the row this belongs to; that collection sets it.
    detail::RowLink row;
    // This row's identity as a calculation input.
    detail::Epoch epoch;
    // ADR-0018: the row of this object's non-loop categories.
    detail::CategoryRow table_row;
};

// The absorption category behind the `_absorption.*` keys: a typed family's parameters exist
// IFF `type` says so — a loaded TOF "cylinder" block always holds ABSCOR1 (a missing key
// defaults to 0), any other loaded state holds none. ABSCOR1 is the wavelength-linear muR
// coefficient (muR = ABSCOR1 * lambda).
struct AbsorptionBase {
    OptionalParameter abscor1;
    // The CW cylinder body — muR = mu * R (R the cylinder RADIUS), evaluated by the engine at
    // each reflection's Bragg theta. A typed family's parameters exist iff the type says so:
    // TOF "cylinder" carries ABSCOR1, CW "cylinder-hewat"/"cylinder-lobanov" carry mu_r,
    // "none" carries nothing.
    OptionalParameter mu_r;
    std::optional<std::string> type;  // `_absorption.type`, e.g. "cylinder" / "none"

    static constexpr std::array optional_parameter_members{&AbsorptionBase::abscor1,&AbsorptionBase::mu_r};
    std::vector<Parameter*> parameters();  // the present family body, in order (R18)
    // Whether a collection holds the row this belongs to; that collection sets it.
    detail::RowLink row;
    // This row's identity as a calculation input.
    detail::Epoch epoch;
    // ADR-0018: the row of this object's non-loop categories.
    detail::CategoryRow table_row;
};

// The surface roughness of a flat specimen measured in reflection: the declared model and the parameters of both, of
// which only the declared model's two take part. Another model's keep their values until the project is saved.
struct SurfaceRoughnessBase {
    std::optional<std::string> type;  // `_surface_roughness.type`: none, suortti or pitschke
    OptionalParameter suortti_a;
    OptionalParameter suortti_b;
    OptionalParameter pitschke_a;
    OptionalParameter pitschke_b;

    bool declared() const { return type.value_or("none") != "none"; }
    std::vector<Parameter*> parameters();  // the declared model's two, a then b
    detail::RowLink row;
    detail::Epoch epoch;
    detail::CategoryRow table_row;
};

namespace detail {
// Absorption uses the FIRST peak detached-cell transfer; all family construction
// and retirement owners exist before commit, preserving retained coefficient IDs.
struct PreparedAbsorptionRestore {
    AbsorptionBase* target;
    AbsorptionBase image;
    struct AbsorptionRetirement {
        OptionalParameter* slot;
        std::shared_ptr<Membership> detached;
        std::vector<std::shared_ptr<OptionalParameter::ParameterCell>> retired;
    };
    std::vector<AbsorptionRetirement> retirements;
    PreparedAbsorptionRestore(AbsorptionBase& into,AbsorptionBase before):target(&into),image(std::move(before)) {
        retirements.reserve(AbsorptionBase::optional_parameter_members.size());
        for(auto member:AbsorptionBase::optional_parameter_members) {
            auto& current=into.*member;auto& incoming=image.*member;
            if(current.live_ && !incoming.live_) {
                auto retired=current.retired_;retired.push_back(current.live_);
                retirements.push_back({&current,std::make_shared<Membership>(),std::move(retired)});
            }
        }
    }
    void commit() noexcept {
        static_assert(std::is_nothrow_move_assignable_v<Parameter>);
        static_assert(std::is_nothrow_swappable_v<std::optional<std::string>>);
        target->type.swap(image.type);
        for(auto member:AbsorptionBase::optional_parameter_members) {
            auto& current=target->*member;auto& incoming=image.*member;
            if(current.live_ && incoming.live_) {
                auto& held=current.live_->parameter;const auto& wanted=incoming.live_->parameter;
                // Family selection retains unchanged coefficients, including
                // their written identities; Undo restores only differing state.
                const bool equal=held.value.get()==wanted.value.get() && held.uncertainty.get()==wanted.uncertainty.get() &&
                    held.free.get()==wanted.free.get() && held.start_value.get()==wanted.start_value.get() &&
                    held.start_uncertainty.get()==wanted.start_uncertainty.get() && held.spec==wanted.spec && held.dependence==wanted.dependence && held.computed==wanted.computed && held.fit_blocker==wanted.fit_blocker && held.fit_reason==wanted.fit_reason && held.fit_idle==wanted.fit_idle && held.fit_method_idle==wanted.fit_method_idle;
                if(!equal)held=std::move(incoming.live_->parameter);
            }
            else if(!current.live_ && incoming.live_) {
                current.live_.swap(incoming.live_);
                current.live_->parameter.category.point_at(target->row);
            } else if(current.live_) {
                // The exact live owner to retire was retained during preparation.
                auto found=std::find_if(retirements.begin(),retirements.end(),[&](const auto& row){return row.slot==&current;});
                auto& link=current.live_->removed;link.link(found->detached);link.unlink();
                current.live_->parameter.category.point_at(link);
                current.retired_.swap(found->retired);current.live_.reset();
            }
        }
        target->epoch=Epoch();
    }
};
} // namespace detail

// A single crystal's isotropic Becker-Coppens extinction (edi ADR-0049): the type (`none`,
// `becker-coppens-type-1`, `-type-2` or `-mixed`) and the items of that type alone: the mosaic
// distribution (`gaussian` or `lorentzian`) and mosaic spread g for types I and mixed, the domain
// radius for types II and mixed, the crystal radius for all three. Engaged exactly on a single crystal.
struct ExtinctionBase {
    std::optional<std::string> type;
    std::optional<std::string> mosaic_distribution;
    OptionalParameter domain_radius;
    OptionalParameter mosaic_spread;
    OptionalParameter crystal_radius;
    OptionalParameter coefficient;  // Larson's (type larson-isotropic)
    // Larson's anisotropic tensor (type larson-anisotropic): x11, x22, x33, x12, x13, x23.
    OptionalParameter coefficient_11, coefficient_22, coefficient_33, coefficient_12, coefficient_13, coefficient_23;
    static constexpr std::array optional_parameter_members{
        &ExtinctionBase::domain_radius,&ExtinctionBase::mosaic_spread,&ExtinctionBase::crystal_radius,&ExtinctionBase::coefficient,
        &ExtinctionBase::coefficient_11,&ExtinctionBase::coefficient_22,&ExtinctionBase::coefficient_33,
        &ExtinctionBase::coefficient_12,&ExtinctionBase::coefficient_13,&ExtinctionBase::coefficient_23};

    std::vector<Parameter*> parameters();
    detail::RowLink row;
    detail::Epoch epoch;
    detail::CategoryRow table_row;
};

namespace detail {
struct PreparedExtinctionRestore {
    ExtinctionBase* target;
    ExtinctionBase image;
    struct ExtinctionRetirement {
        OptionalParameter* slot;
        std::shared_ptr<Membership> detached;
        std::vector<std::shared_ptr<OptionalParameter::ParameterCell>> retired;
    };
    std::vector<ExtinctionRetirement> retirements;
    PreparedExtinctionRestore(ExtinctionBase& into,ExtinctionBase before):target(&into),image(std::move(before)) {
        retirements.reserve(ExtinctionBase::optional_parameter_members.size());
        for(auto member:ExtinctionBase::optional_parameter_members) {
            auto& current=into.*member;auto& incoming=image.*member;
            if(current.live_ && !incoming.live_) {
                auto retired=current.retired_;retired.push_back(current.live_);
                retirements.push_back({&current,std::make_shared<Membership>(),std::move(retired)});
            }
        }
    }
    void commit() noexcept {
        static_assert(std::is_nothrow_move_assignable_v<Parameter>);
        static_assert(std::is_nothrow_swappable_v<std::optional<std::string>>);
        target->type.swap(image.type);
        target->mosaic_distribution.swap(image.mosaic_distribution);
        for(auto member:ExtinctionBase::optional_parameter_members) {
            auto& current=target->*member;auto& incoming=image.*member;
            if(current.live_ && incoming.live_) {
                auto& held=current.live_->parameter;const auto& wanted=incoming.live_->parameter;
                // Family selection retains unchanged coefficients, including
                // their written identities; Undo restores only differing state.
                const bool equal=held.value.get()==wanted.value.get() && held.uncertainty.get()==wanted.uncertainty.get() &&
                    held.free.get()==wanted.free.get() && held.start_value.get()==wanted.start_value.get() &&
                    held.start_uncertainty.get()==wanted.start_uncertainty.get() && held.spec==wanted.spec && held.dependence==wanted.dependence && held.computed==wanted.computed && held.fit_blocker==wanted.fit_blocker && held.fit_reason==wanted.fit_reason && held.fit_idle==wanted.fit_idle && held.fit_method_idle==wanted.fit_method_idle;
                if(!equal)held=std::move(incoming.live_->parameter);
            }
            else if(!current.live_ && incoming.live_) {
                current.live_.swap(incoming.live_);
                current.live_->parameter.category.point_at(target->row);
            } else if(current.live_) {
                // The exact live owner to retire was retained during preparation.
                auto found=std::find_if(retirements.begin(),retirements.end(),[&](const auto& row){return row.slot==&current;});
                auto& link=current.live_->removed;link.link(found->detached);link.unlink();
                current.live_->parameter.category.point_at(link);
                current.retired_.swap(found->retired);current.live_.reset();
            }
        }
        target->epoch=Epoch();
    }
};
} // namespace detail

// A single crystal's reflections (diffraction-lib `ReflnDataBase`, the `refln` category of a single
// crystal): the measured Miller indices, F² and its su, the wavelength of each reflection for time of
// flight (else empty), and crysta's calculated columns beside them, empty until a calculation.
struct ReflnDataBase {
    detail::Written<std::vector<std::int32_t>> index_h;
    detail::Written<std::vector<std::int32_t>> index_k;
    detail::Written<std::vector<std::int32_t>> index_l;
    detail::Written<std::vector<double>> intensity_meas;
    detail::Written<std::vector<double>> intensity_meas_su;
    detail::Written<std::vector<double>> wavelength;
    ComputedColumn<double> d_spacing;
    ComputedColumn<double> sin_theta_over_lambda;
    ComputedColumn<double> intensity_calc;
    // A simulated single crystal's calculated reflections: their Miller indices, one per row of
    // the calculated columns above; empty when the reflections are measured.
    ComputedColumn<std::int32_t> generated_index_h;
    ComputedColumn<std::int32_t> generated_index_k;
    ComputedColumn<std::int32_t> generated_index_l;

    std::size_t size() const noexcept { return intensity_meas.size(); }
    // Whether every measured column has one value per reflection (the wavelengths none or one each). A reader that
    // indexes the columns together asks this first; a calculation refuses columns that are not.
    bool rectangular() const noexcept {
        const std::size_t n = size();
        return index_h.size() == n && index_k.size() == n && index_l.size() == n && intensity_meas_su.size() == n &&
               (wavelength.size() == 0 || wavelength.size() == n);
    }
    void clear_computed() noexcept {
        d_spacing.clear();
        sin_theta_over_lambda.clear();
        intensity_calc.clear();
        generated_index_h.clear();
        generated_index_k.clear();
        generated_index_l.clear();
    }
};

// The largest absolute Miller index a texture axis component may take — the loader's bound, held at
// every programmatic entrance too (crysta's kPreferredOrientationAxisBound).
inline constexpr int kPreferredOrientationAxisBound = 1000;

// One row of upstream's `preferred_orientation` category — the March-Dollase correction of the
// structure `structure_id` names: fitted r and random fraction, a fixed integer
// reciprocal-lattice axis (never [0 0 0]). Constant wavelength only.
struct PrefOrient : std::enable_shared_from_this<PrefOrient> {
    ItemKey structure_id;  // Owned by the experiment's preferred_orientation
    Parameter march_r{1.0};
    Parameter march_random_fract{0.0};
    detail::Written<int> index_h{0};
    detail::Written<int> index_k{0};
    detail::Written<int> index_l{1};

    PrefOrient() {
        march_r.spec = &spec::preferred_orientation_march_r;
        march_random_fract.spec = &spec::preferred_orientation_march_random_fract;
    }

    std::vector<Parameter*> parameters() { return {&march_r, &march_random_fract}; }
    // Whether a collection holds the row this belongs to; that collection sets it.
    detail::RowLink row;
    // This row's identity as a calculation input.
    detail::Epoch epoch;
};

// A `.edi` loop kept exactly as read: its item names without the category prefix, and each row's
// cells as written.
struct CarriedLoop {
    detail::Written<std::vector<std::string>> columns;
    detail::Written<std::vector<std::vector<std::string>>> rows;
};

// A linked structure is keyed by the structure it links, compared as a datablock name.
template <>
struct KeyTraits<LinkedStructure> {
    static ItemKey& key(LinkedStructure& row) { return row.structure_id; }
    static const ItemKey& key(const LinkedStructure& row) { return row.structure_id; }
    static std::string canonical(const std::string& id) { return datablock_key(id, "structure"); }
    static const char* category() { return "linked structure"; }
};

// A linked structure is a row of its experiment's `linked_structures`.
template <>
struct RowTraits<LinkedStructure> {
    static void link(LinkedStructure& row, const std::shared_ptr<detail::Membership>& record) noexcept {
        row.row.link(record);
    }
    static void unlink(LinkedStructure& row) noexcept { row.row.unlink(); }
    static const detail::RowLink* primary(const LinkedStructure& row) noexcept { return &row.row; }
};

// ADR-0016: a texture row is keyed by the structure it corrects.
template <>
struct KeyTraits<PrefOrient> {
    static ItemKey& key(PrefOrient& row) { return row.structure_id; }
    static const ItemKey& key(const PrefOrient& row) { return row.structure_id; }
    static std::string canonical(const std::string& id) { return id; }
    static const char* category() { return "preferred orientation"; }
};

// A texture row is a row of its experiment's `preferred_orientation`.
template <>
struct RowTraits<PrefOrient> {
    static void link(PrefOrient& row, const std::shared_ptr<detail::Membership>& record) noexcept {
        row.row.link(record);
    }
    static void unlink(PrefOrient& row) noexcept { row.row.unlink(); }
    static const detail::RowLink* primary(const PrefOrient& row) noexcept { return &row.row; }
};

// The tokens of a `_microstructure` or `_microstructure_shape` token item (crysta's dictionary options), or null
// for another item.
inline const std::set<std::string>* sample_broadening_tokens(const std::string& item) {
    static const std::map<std::string, std::set<std::string>> kTokens{
        {"size_model", {"none", "isotropic", "uniaxial", "ellipsoid", "shape", "harmonic"}},
        {"strain_model", {"none", "isotropic", "stephens"}},
        {"shape", {"ellipsoid", "cylinder", "prism"}},
        {"shape_axis", {"a", "b", "c"}},
        {"size_ellipsoid_form", {"reciprocal", "inverse_direct", "quadratic_hkl"}},
        {"size_axial_form", {"platelet", "needle", "spheroid"}}};
    const auto found = kTokens.find(item);
    return found == kTokens.end() ? nullptr : &found->second;
}

struct SampleBroadening;
// FullProf's platelet or needle (a Uniaxial that is not a spheroid) reads the isotropic size beside its own term
// (Y + LorSiz f), so the two are set together.
inline bool reads_isotropic_size(const SampleBroadening& row);

// ADR-0129: the size and strain model of the structure `structure_id` names, a row of
// `_microstructure`. The tokens choose the models and their forms; the isotropic terms and the two
// Lorentzian fractions are parameters. A crystallite shape is the phase's MicrostructureShape row,
// and the models' coefficients are rows of `size_coefficients` and `strain_coefficients`.
struct SampleBroadening : std::enable_shared_from_this<SampleBroadening> {
    ItemKey structure_id;  // Owned by the experiment's sample_broadening
    detail::WrittenText size_model{"none"};
    // The frame an importer set so an Ellipsoid reproduces its source (ADR-0129); "native" unless read from
    // GSAS-II or FullProf's quadratic form, and never a model choice of its own.
    detail::WrittenText ellipsoid_basis{"reciprocal"};
    // A Uniaxial's form: platelet or needle (FullProf's) or spheroid (GSAS-II's ellipsoid of revolution).
    detail::WrittenText axial_form{"platelet"};
    detail::Written<int> axis_h{0};
    detail::Written<int> axis_k{0};
    detail::Written<int> axis_l{1};
    detail::WrittenText strain_model{"none"};
    Parameter size_mixing{1.0};
    Parameter strain_mixing{0.0};
    // The phase's isotropic size and strain terms (ADR-0129), shared across the
    // experiment's phases when an older file declared them once for the experiment.
    Parameter broad_gauss_size{0.0};
    Parameter broad_gauss_strain{0.0};
    Parameter broad_lorentz_size{0.0};
    Parameter broad_lorentz_strain{0.0};

    SampleBroadening() {
        size_mixing.spec = &spec::sample_broadening_size_mixing;
        strain_mixing.spec = &spec::sample_broadening_strain_mixing;
        broad_gauss_size.spec = &spec::sample_broadening_broad_gauss_size;
        broad_gauss_strain.spec = &spec::sample_broadening_broad_gauss_strain;
        broad_lorentz_size.spec = &spec::sample_broadening_broad_lorentz_size;
        broad_lorentz_strain.spec = &spec::sample_broadening_broad_lorentz_strain;
    }

    std::vector<Parameter*> parameters() {
        return {&size_mixing, &strain_mixing, &broad_gauss_size, &broad_gauss_strain, &broad_lorentz_size,
                &broad_lorentz_strain};
    }
    detail::RowLink row;
    detail::Epoch epoch;
};

// The isotropic size and strain terms in the order crysta names them (crysta::kIsotropicBroadening):
// Gaussian size, Gaussian strain, Lorentzian size, Lorentzian strain.
inline constexpr std::array<Parameter SampleBroadening::*, 4> kIsotropicTerms{
    &SampleBroadening::broad_gauss_size, &SampleBroadening::broad_gauss_strain, &SampleBroadening::broad_lorentz_size,
    &SampleBroadening::broad_lorentz_strain};

inline bool reads_isotropic_size(const SampleBroadening& row) {
    return row.size_model.value() == "uniaxial" && row.axial_form.value() != "spheroid";
}

// Whether a saved file has a row for this phase.
inline bool row_written(const SampleBroadening& row) {
    const bool terms_set =
        std::ranges::any_of(kIsotropicTerms, [&row](const auto term) { return in_use(row.*term); });
    return crysta::microstructure::row_written(row.size_model.value(), row.strain_model.value(), terms_set);
}

// A kind's isotropic terms set beside the model none read as its Isotropic model (ADR-0129).
inline bool reads_as_isotropic(const std::string& model, const Parameter& gauss, const Parameter& lorentz) {
    return crysta::isotropic_reading(in_use(gauss) || in_use(lorentz), model, false) ==
           crysta::IsotropicReading::Isotropic;
}

// Whether the row's models use the isotropic term: its kind's Isotropic model does, and the platelet and needle the size.
inline bool uses_isotropic_term(const SampleBroadening& row, Parameter SampleBroadening::*term) {
    const bool size = term == &SampleBroadening::broad_gauss_size || term == &SampleBroadening::broad_lorentz_size;
    const std::string& model = size ? row.size_model.value() : row.strain_model.value();
    return model == "isotropic" || (row.*term).free.get() ||
           (size ? reads_as_isotropic(model, row.broad_gauss_size, row.broad_lorentz_size) || reads_isotropic_size(row)
                 : reads_as_isotropic(model, row.broad_gauss_strain, row.broad_lorentz_strain));
}

// ADR-0129: the crystallite shape of the structure `structure_id` names, a row of
// `_microstructure_shape`, for a phase whose size model is `shape`. The lengths (nm), angles
// (degrees) and tau are parameters; the structure's Laue class ties the lengths and fixes the
// angles it has not.
struct MicrostructureShape : std::enable_shared_from_this<MicrostructureShape> {
    ItemKey structure_id;  // Owned by the experiment's microstructure_shape
    detail::WrittenText shape{"ellipsoid"};
    detail::WrittenText shape_axis{"c"};
    Parameter length_1{100.0};
    Parameter length_2{100.0};
    Parameter length_3{100.0};
    Parameter angle_1{0.0};
    Parameter angle_2{0.0};
    Parameter angle_3{0.0};
    Parameter size_tau{1.0};

    MicrostructureShape() {
        length_1.spec = &spec::sample_broadening_length_1;
        length_2.spec = &spec::sample_broadening_length_2;
        length_3.spec = &spec::sample_broadening_length_3;
        angle_1.spec = &spec::sample_broadening_angle_1;
        angle_2.spec = &spec::sample_broadening_angle_2;
        angle_3.spec = &spec::sample_broadening_angle_3;
        size_tau.spec = &spec::sample_broadening_size_tau;
    }

    std::vector<Parameter*> parameters() {
        return {&length_1, &length_2, &length_3, &angle_1, &angle_2, &angle_3, &size_tau};
    }
    detail::RowLink row;
    detail::Epoch epoch;
};

// One coefficient of a structure's size or strain model, named by its basis label (S400, Y20, b11,
// D, ...). The id is the row's ordinal and is never written: in a file a row is named by its
// structure and label. The two loops are two types so each keeps its own spec.
struct SizeCoefficient : std::enable_shared_from_this<SizeCoefficient> {
    ItemKey id;
    detail::WrittenText structure_id;
    detail::WrittenText label;
    Parameter value{0.0};

    SizeCoefficient() { value.spec = &spec::size_coefficient_value; }
    SizeCoefficient(std::string structure, std::string name, double start = 0.0)
        : structure_id(std::move(structure)), label(std::move(name)), value(start) {
        value.spec = &spec::size_coefficient_value;
    }
    std::vector<Parameter*> parameters() { return {&value}; }
    detail::RowLink row;
    detail::Epoch epoch;
};

// A strain model's coefficient, as SizeCoefficient.
struct StrainCoefficient : std::enable_shared_from_this<StrainCoefficient> {
    ItemKey id;
    detail::WrittenText structure_id;
    detail::WrittenText label;
    Parameter value{0.0};

    StrainCoefficient() { value.spec = &spec::strain_coefficient_value; }
    StrainCoefficient(std::string structure, std::string name, double start = 0.0)
        : structure_id(std::move(structure)), label(std::move(name)), value(start) {
        value.spec = &spec::strain_coefficient_value;
    }
    std::vector<Parameter*> parameters() { return {&value}; }
    detail::RowLink row;
    detail::Epoch epoch;
};

template <>
struct KeyTraits<SampleBroadening> {
    static ItemKey& key(SampleBroadening& row) { return row.structure_id; }
    static const ItemKey& key(const SampleBroadening& row) { return row.structure_id; }
    static std::string canonical(const std::string& id) { return id; }
    static const char* category() { return "microstructure"; }
};
template <>
struct RowTraits<SampleBroadening> {
    static void link(SampleBroadening& row, const std::shared_ptr<detail::Membership>& record) noexcept {
        row.row.link(record);
    }
    static void unlink(SampleBroadening& row) noexcept { row.row.unlink(); }
    static const detail::RowLink* primary(const SampleBroadening& row) noexcept { return &row.row; }
};
template <>
struct KeyTraits<MicrostructureShape> {
    static ItemKey& key(MicrostructureShape& row) { return row.structure_id; }
    static const ItemKey& key(const MicrostructureShape& row) { return row.structure_id; }
    static std::string canonical(const std::string& id) { return id; }
    static const char* category() { return "microstructure shape"; }
};
template <>
struct RowTraits<MicrostructureShape> {
    static void link(MicrostructureShape& row, const std::shared_ptr<detail::Membership>& record) noexcept {
        row.row.link(record);
    }
    static void unlink(MicrostructureShape& row) noexcept { row.row.unlink(); }
    static const detail::RowLink* primary(const MicrostructureShape& row) noexcept { return &row.row; }
};
template <>
struct KeyTraits<SizeCoefficient> {
    static constexpr bool ordinal_defaults = true;
    static ItemKey& key(SizeCoefficient& row) { return row.id; }
    static const ItemKey& key(const SizeCoefficient& row) { return row.id; }
    static std::string canonical(const std::string& id) {
        if (id.empty()) throw std::invalid_argument("broadening coefficient id must not be empty");
        return id;
    }
    static const char* category() { return "broadening coefficient"; }
};
template <>
struct RowTraits<SizeCoefficient> {
    static void link(SizeCoefficient& row, const std::shared_ptr<detail::Membership>& record) noexcept { row.row.link(record); }
    static void unlink(SizeCoefficient& row) noexcept { row.row.unlink(); }
    static const detail::RowLink* primary(const SizeCoefficient& row) noexcept { return &row.row; }
};
template <>
struct KeyTraits<StrainCoefficient> {
    static constexpr bool ordinal_defaults = true;
    static ItemKey& key(StrainCoefficient& row) { return row.id; }
    static const ItemKey& key(const StrainCoefficient& row) { return row.id; }
    static std::string canonical(const std::string& id) {
        if (id.empty()) throw std::invalid_argument("broadening coefficient id must not be empty");
        return id;
    }
    static const char* category() { return "broadening coefficient"; }
};
template <>
struct RowTraits<StrainCoefficient> {
    static void link(StrainCoefficient& row, const std::shared_ptr<detail::Membership>& record) noexcept { row.row.link(record); }
    static void unlink(StrainCoefficient& row) noexcept { row.row.unlink(); }
    static const detail::RowLink* primary(const StrainCoefficient& row) noexcept { return &row.row; }
};

}  // namespace edi

// ADR-0018: the columns of the `_linked_structure` table.
namespace crysta {
template <>
struct RowSchema<edi::LinkedStructure> {
    static constexpr const char* name = "_linked_structure";
    static constexpr auto fields = std::tuple{&edi::LinkedStructure::structure_id, &edi::LinkedStructure::scale, &edi::LinkedStructure::enabled,
                                              &edi::LinkedStructure::extinction, &edi::LinkedStructure::fixed_peak_profile,
                                              &edi::LinkedStructure::magnetic_d_min_mode, &edi::LinkedStructure::magnetic_d_min};
    static constexpr std::array items{"structure_id", "scale", "enabled", "extinction", "fixed_peak_profile",
                                      "magnetic_d_min_mode", "magnetic_d_min"};
    static constexpr std::array legacy{"_easydiffraction_sc_crystal_block", "_sc_crystal_block", "_pd_phase_block"};
};
}  // namespace crysta

// ADR-0018: the columns of the `_preferred_orientation` table.
namespace crysta {
template <>
struct RowSchema<edi::PrefOrient> {
    static constexpr const char* name = "_preferred_orientation";
    static constexpr auto fields = std::tuple{&edi::PrefOrient::structure_id, &edi::PrefOrient::march_r, &edi::PrefOrient::march_random_fract, &edi::PrefOrient::index_h, &edi::PrefOrient::index_k, &edi::PrefOrient::index_l};
    static constexpr std::array items{"structure_id", "march_r", "march_random_fract", "index_h", "index_k", "index_l"};
    static constexpr std::array legacy{"_pd_pref_orient_March_Dollase", "_pref_orient", "_easydiffraction_pref_orient"};
};
}  // namespace crysta

// ADR-0129: the columns of the `_microstructure`, `_microstructure_shape` and the two
// coefficient tables (names: crysta/microstructure_names.hpp).
namespace crysta {
template <>
struct RowSchema<edi::SampleBroadening> {
    static constexpr const char* name = "_microstructure";
    static constexpr auto fields = std::tuple{
        &edi::SampleBroadening::structure_id, &edi::SampleBroadening::size_model,
        &edi::SampleBroadening::ellipsoid_basis,
        &edi::SampleBroadening::axial_form, &edi::SampleBroadening::axis_h,
        &edi::SampleBroadening::axis_k, &edi::SampleBroadening::axis_l, &edi::SampleBroadening::size_mixing,
        &edi::SampleBroadening::strain_model, &edi::SampleBroadening::strain_mixing,
        &edi::SampleBroadening::broad_gauss_size, &edi::SampleBroadening::broad_gauss_strain,
        &edi::SampleBroadening::broad_lorentz_size, &edi::SampleBroadening::broad_lorentz_strain};
    static constexpr std::array items{"structure_id",       "size_model",         "size_ellipsoid_form",
                                      "size_axial_form",         "size_index_h",             "size_index_k",
                                      "size_index_l",             "size_mixing",        "strain_model",
                                      "strain_mixing",      "size_gauss",   "strain_gauss",
                                      "size_lorentz", "strain_lorentz"};
};
template <>
struct RowSchema<edi::MicrostructureShape> {
    static constexpr const char* name = "_microstructure_shape";
    static constexpr auto fields = std::tuple{
        &edi::MicrostructureShape::structure_id, &edi::MicrostructureShape::shape,
        &edi::MicrostructureShape::shape_axis,   &edi::MicrostructureShape::length_1,
        &edi::MicrostructureShape::length_2,     &edi::MicrostructureShape::length_3,
        &edi::MicrostructureShape::angle_1,      &edi::MicrostructureShape::angle_2,
        &edi::MicrostructureShape::angle_3,      &edi::MicrostructureShape::size_tau};
    static constexpr std::array items{"structure_id", "shape",   "shape_axis", "length_1", "length_2",
                                      "length_3",     "angle_1", "angle_2",    "angle_3",  "size_tau"};
};
template <>
struct RowSchema<edi::SizeCoefficient> {
    static constexpr const char* name = "_microstructure_size_coefficient";
    static constexpr auto fields = std::tuple{&edi::SizeCoefficient::id, &edi::SizeCoefficient::structure_id,
                                              &edi::SizeCoefficient::label, &edi::SizeCoefficient::value};
    static constexpr std::array items{"", "structure_id", "basis_label", "value"};
};
template <>
struct RowSchema<edi::StrainCoefficient> {
    static constexpr const char* name = "_microstructure_strain_coefficient";
    static constexpr auto fields = std::tuple{&edi::StrainCoefficient::id, &edi::StrainCoefficient::structure_id,
                                              &edi::StrainCoefficient::label, &edi::StrainCoefficient::value};
    static constexpr std::array items{"", "structure_id", "basis_label", "value"};
};
}  // namespace crysta

namespace edi {

// The `_refln` loop crysta computed for an experiment, one row per Laue orbit, each column
// crysta's shared buffer. `position` is the reflection's 2θ in degrees on a constant-wavelength
// experiment and its time of flight in µs on a TOF one. Empty until a calculation published it. An
// imported file's own loop stays in `carried_reflections`.
struct PowderReflnDataBase {
    ComputedColumn<std::string> structure_id;
    ComputedColumn<double> d_spacing;
    ComputedColumn<double> sin_theta_over_lambda;
    ComputedColumn<std::int32_t> index_h;
    ComputedColumn<std::int32_t> index_k;
    ComputedColumn<std::int32_t> index_l;
    ComputedColumn<double> f_calc;
    ComputedColumn<double> f_squared_calc;
    // |M⊥|² per reflection for a magnetic structure seen by neutrons (edi ADR-0078); empty otherwise.
    ComputedColumn<double> f_m_perp_squared_calc;
    // F² + |M⊥|² per reflection, as crysta computes it, on the same condition.
    ComputedColumn<double> f_squared_total_calc;
    // A Le Bail or Pawley structure's extracted F² (`f_squared_meas`, NaN on a Rietveld structure's row) and a free
    // Pawley value's s.u. (`f_squared_meas_su`, NaN otherwise), both crysta's; both empty when no row has one.
    ComputedColumn<double> f_squared_meas;
    ComputedColumn<double> f_squared_meas_su;
    ComputedColumn<double> position;
    // ADR-0129: the reflection's volume- and area-weighted apparent sizes (nm) and its apparent strain (a fraction),
    // as crysta reports them for a phase with a size or strain model (NaN for a part it does not model); empty when
    // no phase has one.
    ComputedColumn<double> size_lvol;
    ComputedColumn<double> size_larea;
    ComputedColumn<double> strain;
    // For an object the Python `refln` getter handed out, the experiment it came from;
    // unlinked on a copy (detail::DataSource).
    detail::DataSource source;
    // Whether this handed-out object's rows are still its experiment's current `refln`.
    bool computed_current() const;
    // The rows a value read of this handed-out object returns — its experiment's current `refln`,
    // calculated first when it is not (ExperimentBase::ensure_computed, whose errors it throws). An
    // object no getter handed out has no rows.
    const PowderReflnDataBase& computed_for_read() const;

    std::size_t size() const noexcept { return d_spacing.size(); }
    void clear() noexcept {
        structure_id.clear();
        d_spacing.clear();
        sin_theta_over_lambda.clear();
        index_h.clear();
        index_k.clear();
        index_l.clear();
        f_calc.clear();
        f_squared_calc.clear();
        f_m_perp_squared_calc.clear();
        f_squared_total_calc.clear();
        f_squared_meas.clear();
        f_squared_meas_su.clear();
        position.clear();
        size_lvol.clear();
        size_larea.clear();
        strain.clear();
    }
};

// The mode-named leaves (diffraction-lib `PowderCwlReflnData` / `PowderTofReflnData`): the position
// column is `two_theta` on the first and `time_of_flight` on the second.
struct PowderCwlReflnData final : PowderReflnDataBase {
    PowderCwlReflnData() = default;
    explicit PowderCwlReflnData(PowderReflnDataBase base) : PowderReflnDataBase(std::move(base)) {}
};

struct PowderTofReflnData final : PowderReflnDataBase {
    PowderTofReflnData() = default;
    explicit PowderTofReflnData(PowderReflnDataBase base) : PowderReflnDataBase(std::move(base)) {}
};

// A single-bank experiment, categorised: experiment_type / peak / instrument /
// linked_structure / absorption / background / excluded_regions / data. Parameter leaf names
// match the engine's public vocabulary through the adapter's label tables.
namespace detail {
// What an experiment's computed categories — its data node's computed columns and `refln` — were
// calculated from: the encoding of every calculation input at that calculation (calculation_inputs,
// core/src/canonical_encoding.hpp), and the membership records of the collections that held the
// experiment and the structures it was calculated against. A project's record of editor transactions.
// Every admitted edit through the editor (Project::note_edit) renews it, and a calculation records
// it, so an edit stales every bank's computed categories until the next calculation, whatever value
// it leaves and whichever field it writes. Held by the project through EditLog.
struct EditRecord {
    Epoch epoch;
};

// What a structure's stored geometry was computed from — the encoding of every geometry input
// with the identity of its last write (geometry_inputs, core/src/canonical_encoding.hpp). The
// project's editor record is NOT part of it: that record renews on every app edit, whichever
// field it writes, and most fields are no input of the geometry.
//
// The declared relations set coordinates and cell values (edi ADR-0024), so the relations it was
// computed under are recorded too: the owning project's record (null for a structure alone), its alias
// and constraint collections (null for one that has never held a row) and their encoding
// (relation_inputs). The geometry is current only while the structure has that same owner, or none,
// and the declarations are unchanged.
struct GeometrySource {
    std::string inputs;
    std::shared_ptr<const ProjectLink> owner{};
    std::shared_ptr<const Membership> aliases{};
    std::shared_ptr<const Membership> constraints{};
    std::string relations{};
};

// The project's handle on its EditRecord, which is never null: a copy starts its own record; an
// assignment is an edit of the target; a move hands the record to the destination and leaves the
// moved-from log a fresh one, so a moved-from project that is assigned or repopulated again still
// owns a record. A move allocates that fresh record before it changes anything, so a failed
// allocation leaves both logs as they were.
class EditLog {
   public:
    EditLog() : record_(std::make_shared<EditRecord>()) {}
    EditLog(const EditLog& /*other*/) : EditLog() {}
    // NOLINTNEXTLINE(performance-noexcept-move-constructor): the moved-from log gets a fresh record, which allocates
    EditLog(EditLog&& other) : record_(std::exchange(other.record_, std::make_shared<EditRecord>())) {}
    // NOLINTNEXTLINE(bugprone-unhandled-self-assignment,cert-oop54-cpp) — an assignment is an edit
    EditLog& operator=(const EditLog& /*other*/) noexcept {
        renew();
        return *this;
    }
    // NOLINTNEXTLINE(performance-noexcept-move-constructor): the moved-from log gets a fresh record, which allocates
    EditLog& operator=(EditLog&& other) {
        if (this != &other) {
            record_ = std::exchange(other.record_, std::make_shared<EditRecord>());
        }
        return *this;
    }
    ~EditLog() = default;

    void renew() noexcept { record_->epoch = Epoch(); }
    const std::shared_ptr<EditRecord>& record() const noexcept { return record_; }

   private:
    std::shared_ptr<EditRecord> record_;  // never null
};

struct ComputedSource {
    std::string inputs;
    std::shared_ptr<const Membership> experiments;
    std::shared_ptr<const Membership> structures;
    std::shared_ptr<const EditRecord> edits;  // the project's editor record, and its identity then
    std::uint64_t edits_at = 0;
    // The project's record and its alias and constraint collections and their encoding then (edi
    // ADR-0024), as GeometrySource records them: a declaration write leaves the computed categories
    // stale, an equal rewrite and a first row included.
    std::shared_ptr<const ProjectLink> owner;
    std::shared_ptr<const Membership> aliases;
    std::shared_ptr<const Membership> constraints;
    std::string relations;
};
}  // namespace detail

// The crysta calculations edi has run, counted for checks (a fit calculates its fitted model once after its last
// iteration).
std::atomic<long long>& engine_calculations();

struct ExperimentBase : std::enable_shared_from_this<ExperimentBase> {
    detail::EntityId entity;
    // Datablock id, e.g. "wish_1_10";: owned by Project::experiments, which compares its canonical
    // key (an empty name is `experiment`).
    ItemKey name;
    ExperimentType experiment_type;
    // ADR-0014: the X-ray scattering-source selectors, presence-tracked and written back as declared;
    // absent selects crysta's defaults (wk1995 / cromer-liberman).
    std::optional<std::string> xray_form_factor;
    std::optional<std::string> xray_dispersion;
    // ADR-0014: the neutron scattering-length source, same rules; absent serves crysta's default
    // table, rauch2003ext.
    std::optional<std::string> neutron_scattering_length;
    PeakBase peak;
    InstrumentBase instrument;
    // The structures (phases) this experiment's pattern sums, one row for a single phase; a new
    // experiment links one unnamed structure.
    ItemVec<LinkedStructure> linked_structures{
        std::vector<std::shared_ptr<LinkedStructure>>{std::make_shared<LinkedStructure>()}};
    // The one link: the single-phase shortcut. Throws when the experiment links none or several, so
    // a bank of several phases is never read or written as its first one.
    LinkedStructure& linked_structure();
    const LinkedStructure& linked_structure() const;
    AbsorptionBase absorption;
    SurfaceRoughnessBase surface_roughness;
    ItemVec<PrefOrient> preferred_orientation;  // One row per textured linked structure
    // ADR-0129: one row per linked structure with a size or strain model, and the models'
    // coefficients.
    ItemVec<SampleBroadening> sample_broadening;
    ItemVec<MicrostructureShape> microstructure_shape;  // One row per phase whose size model is a shape
    ItemVec<SizeCoefficient> size_coefficients;
    ItemVec<StrainCoefficient> strain_coefficients;
    ItemVec<LineSegment> background;  // Shared items, deep-copied with the experiment
    // The declared background model (`_background.type`), the one selector: `line-segment`
    // computes from `background`, `chebyshev` (FullProf Nba -5) and
    // `polynomial` (FullProf Nba 0) from `background_terms`. The polynomial declares its origin
    // (FullProf Bkpos), the Chebyshev series its normalisation domain; a model holds only its own
    // type's rows and constants (crysta refuses any other).
    std::string background_type = "line-segment";
    ItemVec<PolynomialTerm> background_terms;
    std::optional<double> background_origin;
    std::optional<double> background_x_min;
    std::optional<double> background_x_max;
    // (start, end) axis pairs. A loop category held in one cell.
    ItemVec<ExcludedRegion> excluded_regions;
    // The `_refln` loop a file carries — the reflections of the calculation that wrote it
    // (diffraction-lib writes them; crysta's writer does not). edi does not model reflections, so the
    // rows are kept as read, verbatim, shown read-only and never written back. Disengaged = the file
    // declared no `_refln` loop.
    std::optional<CarriedLoop> carried_reflections;
    // The reflections crysta computed, beside the `data` node's computed columns.
    PowderReflnDataBase refln;
    // A single crystal's measured reflections and their calculated F² (engaged exactly on a single
    // crystal, which has no `data` pattern), and its extinction.
    std::optional<ReflnDataBase> reflections;
    ExtinctionBase extinction;
    double dataset_weight = 1.0;  // joint-fit weight, from its own file or analysis.edi
    // The plain-data file the measured data was read from (`_data_source.file_name`, Load data), its own
    // name without a directory; the data itself is `data`. Empty: none.
    std::string data_file;
    // Where the measured data file lies when the project links it instead of holding the `_data` loop
    // (`_data_source.path`), relative to the project when it can be. The data is read into `data`
    // when the project is opened; a missing file leaves `data` empty. Empty: the data is the `_data` loop.
    std::string data_path;
    // The data collection's entry the measured data file comes from (`_data_source.collection_id`) and its SHA-256
    // (`_data_source.digest`): the app fetches the file when a fit needs it, checks the digest and fills `data`.
    std::string collection_id;
    std::string data_digest;
    // ADR-0130: a web address the data is fetched from instead of a collection entry (`_data_source.url`), the
    // data's total size (`bytes`), the digest of the block table that binds piecewise reads (`blocks_digest`), a
    // dataset path inside an HDF5 file (`member`) and the number of files of a source of several files
    // (`file_count`, a scan's template only). Empty or unset: not declared.
    std::string data_url;
    std::optional<std::uint64_t> data_bytes;
    std::string data_blocks_digest;
    // The block table itself (`_data_source.blocks`, ADR-0130 §5), saved with the link so a machine that never
    // downloaded the file still reads it in blocks. Used only when it hashes to `data_blocks_digest`.
    std::string data_blocks;
    std::string data_member;
    std::optional<std::uint64_t> data_file_count;
    // Whether a data file was loaded into the experiment in this session, so the app lets the user choose its
    // facility and instrument (ADR-0054). Never saved or read: a reopened file states its own description.
    bool description_chosen = false;
    // A NeXus pattern a load holds in its file's own axis ("Q" or "d") until the load's popup gives the wavelength or
    // d-to-TOF conversion that turns it into the experiment's x (ADR-0126). Never saved; empty once converted.
    std::string pending_axis;
    // The detector angle and DIFC that the bank's source declared: its data file, its block, an
    // instrument file or a typed answer. For the order of banks loaded together (ADR-0134). Never
    // saved; empty: not known.
    std::optional<double> declared_angle, declared_difc;
    // The automatic background estimate's settings (`_background_estimate`, ADR-0040), each empty until
    // declared: the mode (`manual` or `auto`; empty is manual), the method (`auto`, `arpls`, `snip` or
    // `fabc`; empty is auto), the width, smoothness and point count (empty is derived from the data), the
    // tolerance in noise units (empty is 2), the rule for points on peaks (`move` or `drop`; empty is move) and
    // what to do with the calculated peaks (`auto`, `subtract` or `ignore`; empty is auto).
    std::optional<std::string> background_estimate_mode;
    std::optional<std::string> background_estimate_method;
    std::optional<double> background_estimate_width;
    std::optional<double> background_estimate_smoothness;
    std::optional<int> background_estimate_n_points;
    std::optional<double> background_estimate_tolerance;
    std::optional<std::string> background_estimate_in_peaks;
    std::optional<std::string> background_estimate_use_model;
    std::optional<int> background_estimate_max_terms;
    // A single crystal's observed-reflection threshold (`_reflns`, edi ADR-0050): the multiple n of the su and the
    // basis (`intensity` or `amplitude`), each absent until set (absent: I > 2u(I)). It decides which reflections the
    // reported R factors and counts are taken over, never which a fit uses.
    std::optional<double> reflns_threshold_sigma;
    std::optional<std::string> reflns_threshold_basis;
    // How a single crystal's equivalent reflections are merged (`_reflns.merge`: none, point_group or laue_class)
    // and whether its systematic absences are left out of the fit (`_reflns.absences`: exclude or include), each
    // absent until declared (absent: none, include), and its reflections left out by their indices.
    std::optional<std::string> reflns_merge;
    std::optional<std::string> reflns_absences;
    ItemVec<ExcludedReflection> excluded_reflections;
    // The reflections this single crystal's last recorded fit admitted, as its solver read them: that fit's records
    // (its results, a Save in this session) count them after the cell, exclusions or cutoff change. Not saved.
    std::shared_ptr<const crysta::SingleCrystalReduction> admission;
    // ADR-0129: the instrument resolution table, used when `peak.resolution_kind` is `table`.
    ItemVec<PeakTableRow> peak_table;
    // ADR-0129: the instrument file the resolution came from, empty without one, and exactly the items it supplied.
    std::string instrument_file_name;
    std::string instrument_file_format;
    std::string instrument_file_bank;
    // What reading the file converted (a MAUD asymmetry to S/L, D/L), so a reopened project does not convert again.
    std::string instrument_file_note;
    ItemVec<InstrumentFileItem> instrument_file_items;
    // The intensities a Le Bail or Pawley fit holds for the structures of this powder experiment, one row per Laue
    // orbit (`_extracted_intensity`, edi ADR-0114). Fit state, saved only when there are rows; empty for a project
    // whose structures are all Rietveld.
    ItemVec<ExtractedIntensity> extracted_intensities;
    // The rows the last fit replaced, when it did (edi ADR-0114 §1): a Le Bail or Pawley fit after a change of the
    // cell or the structures makes new orbits, and undoing it gives these back. Held in memory only, never saved.
    std::optional<std::vector<ExtractedIntensity>> extracted_intensities_before_fit;
    // FullProf's special reflections of a time-of-flight powder experiment; empty when none.
    ItemVec<SpecialReflection> special_reflections;
    // A data-free constant-wavelength single crystal's resolution limit (`_data_range.sin_theta_over_lambda_max`,
    // inverse angstroms): it then calculates the reflections its space group allows up to it.
    std::optional<double> sin_theta_over_lambda_max;
    // In auto mode, a digest of what the points came from (the included measured pattern and the settings; 1 when
    // the next calculation estimates) and one of the points as auto was chosen, loaded or last estimated; 0 in
    // manual mode. Saved as `_background_estimate.inputs_digest` and `.points_digest` (ADR-0040).
    std::uint64_t background_estimate_inputs = 0;
    std::uint64_t background_estimate_points = 0;
    // This bank's share of the project's last fit (`_fit_result_bank`, beside the project's `_fit_result`;
    // crysta's ExperimentBase carries the same): the points it fitted, its profile, weighted-profile and
    // expected R factors, the two with the background taken out (fractions) and its raw chi-square. Absent
    // when the project holds no fit result, and each of the profile, expected and background-corrected
    // factors in a result written before them.
    std::optional<int> fit_n_data_points;
    std::optional<double> fit_prof_r_factor;
    std::optional<double> fit_prof_wr_factor;
    std::optional<double> fit_prof_wr_expected;
    std::optional<double> fit_prof_cr_factor;
    std::optional<double> fit_prof_cwr_factor;
    std::optional<double> fit_chi_square;
    // Which points the fit had (fitted_points: the measured rows it used, or a single crystal's reflections and what
    // chooses among them) and this experiment's weight in it. Saved with the share; none in a file from before they were.
    std::optional<std::uint64_t> fit_points;
    std::optional<double> fit_weight;
    // For such a file the two as it was opened, so a change made since is seen (ADR-0152). Never saved, and no proof that
    // the fit had them.
    std::optional<std::uint64_t> opened_points;
    std::optional<double> opened_weight;
    // How this experiment's own fit ended, where each experiment was fitted alone; empty after any other fit, and
    // where nothing of it was free.
    std::string fit_exit_reason;
    // Whether the last fit recorded a share for this bank: any of the above, since a factor that was not a number
    // is none.
    bool fit_share_held() const {
        return fit_n_data_points.has_value() || fit_prof_r_factor.has_value() || fit_prof_wr_factor.has_value() ||
               fit_prof_wr_expected.has_value() || fit_prof_cr_factor.has_value() || fit_prof_cwr_factor.has_value() ||
               fit_chi_square.has_value();
    }

    // The bank's embedded measured data, parsed from the `.edi` `_data.*` loop.
    // Presence-tracked: `std::nullopt` means the source file declared no `_data` loop at all.
    // Under the one-loader ruling a loaded project's experiment always carries this field —
    // either measured data (fit-ready) or the `_data_range`-generated grid (calculation-only);
    // an entity built by a factory may still legitimately carry none. The writer round-trips
    // presence: the `_data` loop is written iff this field is engaged.
    std::optional<PdDataBase> data;

    /// Replace the powder observations with project-owned data.
    void replace_powder_data(std::optional<PdDataBase> incoming);

    /// Stop reading observations from an external source, retaining its display filename.
    void detach_data_source() noexcept;

    // True iff the source declared a `_data_range.<axis>_min/_max/_step` calculation grid instead
    // of measured data (the project's own contents select calculate vs fit). `data` then holds
    // the generated axis with EMPTY intensity vectors, the fit entry points refuse, and the
    // writer refuses to persist the grid as an observation.
    bool calculation_only = false;

    // The TOF/CW dispatch axis: the declared `experiment_type.beam_mode` where the source
    // carried one, else derived from the TYPED peak profile (a typed-axis read, not a string
    // sniff — pre-epoch files legitimately omit the beam-mode tag), else the edi default. The
    // loader's four-case matrix guarantees a declared value never contradicts the profile.
    BeamModeEnum effective_beam_mode() const {
        if (experiment_type.beam_mode) {
            return *experiment_type.beam_mode;
        }
        if (peak.type && peak.type->starts_with("cwl_")) {  // Every CW rung
            return BeamModeEnum::CONSTANT_WAVELENGTH;
        }
        return BeamModeEnum::TIME_OF_FLIGHT;
    }

    // The calculation `data`'s computed columns and `refln` came from, set by Project::calculate
    // (null = never calculated here). A copy shares it, and is never current: see
    // computed_current().
    std::shared_ptr<const detail::ComputedSource> computed_source;
    // Whether the file it was loaded from held calculated results, which the loader does not keep: a save calculates
    // them again, as it does results calculated here. Cleared by a calculation.
    bool carried_calculation = false;
    // This experiment's identity as a calculation input.
    detail::Epoch epoch;
    // Whether `data`'s computed columns and `refln` describe this experiment now: it is still held
    // by the collection that held it at the calculation, the structures it was calculated against
    // still exist, and no calculation input — a parameter value, a structure, the experiment's
    // settings, background, excluded regions or data grid — has changed since. Every read of the
    // computed categories goes through it (the Python `data` and `refln` getters, the app, save), so
    // a write by any route, or a refused calculation, never leaves an old result readable.
    bool computed_current() const;
    // The value read. When the computed categories are not current it calculates them through the
    // project that holds this experiment, and throws what that calculation throws. An experiment no
    // project holds can neither prove them current nor calculate them, so it throws
    // std::invalid_argument. A UI never calls it: it reads through computed_current() and
    // recalculates on its own queue.
    void ensure_computed();

    // The bank's parameters — peak, instrument, linked structure, absorption, background — in
    // field order, engaged optionals only; and the free subset.
    std::vector<Parameter*> parameters();
    std::vector<Parameter*> free_parameters();
    // ADR-0129: the broadening row's parameters and the coefficients of one structure.
    std::vector<Parameter*> broadening_parameters(const std::string& structure_id);
    // ADR-0018: the row of this object's non-loop categories.
    detail::CategoryRow table_row;
};

// The concrete leaves of the structural adoption — value subclasses over the categorised model, so
// the loader, the factories and Python hand out the one experiment/data shape this product implements
// while the writer and adapter keep consuming the base. Upstream siblings (single-crystal, total
// scattering, Bayesian results) arrive with their physics. The abstract experiment intermediates: the
// powder base homes the pd-shared members exactly where upstream places them; the single-crystal base
// exists and refuses Python construction until its physics arrives (the C++ constructors serve the
// leaf's delegation chain — neither is bound with an init).
struct PdExperimentBase : ExperimentBase {
    PdExperimentBase() = default;
    explicit PdExperimentBase(const ExperimentBase& base) : ExperimentBase(base) {}
    // An experiment's name is an ItemKey, which has no moves, so moving an experiment COPIES it,
    // and a copy-assignment is a checked rename that can refuse. The moves are declared as
    // exactly that — potentially throwing copies — rather than left implicit (crysta's shape
    // too).
    PdExperimentBase(const PdExperimentBase&) = default;
    PdExperimentBase& operator=(const PdExperimentBase&) = default;
    PdExperimentBase(PdExperimentBase&&) noexcept(false) = default;
    PdExperimentBase& operator=(PdExperimentBase&&) noexcept(false) = default;
    ~PdExperimentBase() = default;
};

struct ScExperimentBase : ExperimentBase {
    ScExperimentBase() = default;
    explicit ScExperimentBase(const ExperimentBase& base) : ExperimentBase(base) {}
    // An experiment's name is an ItemKey, which has no moves, so moving an experiment COPIES it,
    // and a copy-assignment is a checked rename that can refuse. The moves are declared as
    // exactly that — potentially throwing copies — rather than left implicit (crysta's shape
    // too).
    ScExperimentBase(const ScExperimentBase&) = default;
    ScExperimentBase& operator=(const ScExperimentBase&) = default;
    ScExperimentBase(ScExperimentBase&&) noexcept(false) = default;
    ScExperimentBase& operator=(ScExperimentBase&&) noexcept(false) = default;
    ~ScExperimentBase() = default;
};

struct BraggPdExperiment final : PdExperimentBase {
    BraggPdExperiment() = default;
    explicit BraggPdExperiment(const ExperimentBase& base) : PdExperimentBase(base) {}
    // An experiment's name is an ItemKey, which has no moves, so moving an experiment COPIES it,
    // and a copy-assignment is a checked rename that can refuse. The moves are declared as
    // exactly that — potentially throwing copies — rather than left implicit (crysta's shape
    // too).
    BraggPdExperiment(const BraggPdExperiment&) = default;
    BraggPdExperiment& operator=(const BraggPdExperiment&) = default;
    BraggPdExperiment(BraggPdExperiment&&) noexcept(false) = default;
    BraggPdExperiment& operator=(BraggPdExperiment&&) noexcept(false) = default;
    ~BraggPdExperiment() = default;
};

// ADR-0016: an experiment name is a datablock, compared by its canonical key.
template <>
struct KeyTraits<BraggPdExperiment> {
    static ItemKey& key(BraggPdExperiment& experiment) { return experiment.name; }
    static const ItemKey& key(const BraggPdExperiment& experiment) { return experiment.name; }
    static std::string canonical(const std::string& name) {
        return datablock_key(name, "experiment");
    }
    static const char* category() { return "experiment"; }
};

// An experiment is a row of the project's `experiments`; its parameter categories are the peak, the
// instrument, the absorption and the extinction (its linked-structure, background and texture rows are
// rows of their own collections).
template <>
struct RowTraits<BraggPdExperiment> {
    static void link(BraggPdExperiment& experiment,
                     const std::shared_ptr<detail::Membership>& record) noexcept {
        experiment.peak.row.link(record);
        experiment.instrument.row.link(record);
        experiment.absorption.row.link(record);
        experiment.surface_roughness.row.link(record);
        experiment.extinction.row.link(record);
    }
    static void unlink(BraggPdExperiment& experiment) noexcept {
        experiment.peak.row.unlink();
        experiment.instrument.row.unlink();
        experiment.absorption.row.unlink();
        experiment.surface_roughness.row.unlink();
        experiment.extinction.row.unlink();
    }
    static const detail::RowLink* primary(const BraggPdExperiment& experiment) noexcept {
        return &experiment.peak.row;
    }
};

}  // namespace edi

// ADR-0018: the experiment collection is a table of datablock rows. Its one column is the id; a
// datablock's own fields live in its own categories.
namespace crysta {
template <>
struct RowSchema<edi::BraggPdExperiment> {
    static constexpr const char* name = "experiment";
    static constexpr auto fields = std::tuple{&edi::BraggPdExperiment::name};
    static constexpr std::array items{"data_"};
};
}  // namespace crysta

namespace edi {

struct PdCwlData final : PdDataBase {
    PdCwlData() = default;
    explicit PdCwlData(PdDataBase base) : PdDataBase(std::move(base)) {}
};

struct PdTofData final : PdDataBase {
    PdTofData() = default;
    explicit PdTofData(PdDataBase base) : PdDataBase(std::move(base)) {}
};

// One accepted iteration, as edi reports it. An edi-owned value type, mapped from the engine's
// progress record in the adapter: the public surface stays engine-free (ADR-0003 — the adapter is
// the ONLY crysta contact), so edi's API does not change shape when crysta's does.
// `reduced_chi_square` and `elapsed_ms` are derived once, engine-side, so no caller re-derives them.
struct IterationRecord {
    int iteration = 0;
    double rwp = 0.0;
    double reduced_chi_square = 0.0;
    double elapsed_ms = 0.0;
    // Trial probes this iteration that the engine rejected because the model was UNEVALUABLE
    // there, as opposed to evaluable-but-worse. Nonzero means the descent was feeling a domain
    // boundary in this iteration. Carried verbatim from the engine's own per-iteration count — edi
    // never recomputes it (ADR-0009).
    int unevaluable_trials = 0;
    // The step's parameter values by edi identity path — what a live surface draws the pattern of.
    // Carried on the streamed record only (a subscriber's); the history keeps none.
    std::map<std::string, double> values{};
    /// Raw objective reported by the engine; absent when unavailable.
    std::optional<double> objective_value{};
    /// The degrees of freedom `reduced_chi_square` divides by, at the state the record shows; 0 when not given.
    double degrees_of_freedom = 0.0;
    /// Sum of w·yobs² over the points used then, the denominator of `rwp`; 0 when not given.
    double observation_weight = 0.0;
};


// ADR-0116: one accepted iteration of a parametric fit, for live charts. Per point: its data file, its free
// parameters' values by unique name, and its calculated pattern on its fitted grid; for a series point, each
// experiment's name and where its slice of the grid and pattern starts.
struct ParametricIterate {
    struct IteratePoint {
        std::string name;
        std::map<std::string, double> values;
        std::vector<double> grid;
        std::vector<double> calculated;
        std::vector<std::string> experiments;
        std::vector<std::size_t> offsets;
        // A reflection of `calculated` has a negative surface roughness factor, so it is no specimen's pattern.
        bool negative_roughness = false;
    };
    int iteration = 0;
    double reduced_chi_square = 0.0;
    std::vector<IteratePoint> points;
};
// Building an iterate costs one pattern per point; with no subscriber none is built.
using ParametricIterateCallback = std::function<void(const ParametricIterate&)>;

// Optional per-iteration progress subscriber. Passing none costs nothing: with no subscriber there
// is no host crossing at all, while the history below is populated either way.
using IterationCallback = std::function<void(const IterationRecord&)>;

// The cooperative cancel predicate crysta polls between iterations (and a scan once more before
// committing a file's row). True stops the fit cleanly: a single or joint fit returns its
// partial result as CANCELLED; a scan records no row for the unfinished file, writes nothing
// back, and leaves analysis/results.csv as the resume point. Empty = never.
using CancelCallback = std::function<bool()>;

// The facts a live surface needs BEFORE iteration 1 to print the streamed table's header and pre-fit
// starting row — bank names, both point counts, the free count, and the initial-model (pre-fit)
// record. edi-owned and adapter-local: the adapter assembles it from facts it already owns once the
// residual provider is built, and delivers it to the host BEFORE it ever calls crysta.
// `pre_fit` is iteration 0 (the initial model's Rwp/reduced-chi2 at the start params), so the human
// table can open with it and iteration 1 can show its improvement over it.
struct FitPreamble {
    bool joint = false;
    std::vector<std::string> banks;  // bank names (joint); empty for a single-bank fit
    std::size_t n_points_loaded = 0;
    std::size_t n_points_fitted = 0;
    std::size_t n_free = 0;
    IterationRecord pre_fit;
    // What crysta's fit starts away from 0 because the model has no gradient there (FCJ asymmetry, magnetic moments),
    // one message each, as crysta::zero_starts reports them.
    std::vector<std::string> zero_starts;
    std::size_t n_points_unmeasured = 0;  // of the loaded ones, those that were never measured
};

// Optional one-shot preamble subscriber, fired exactly once before the LM loop. Like
// `IterationCallback`, passing none costs nothing (no host crossing). Surface-local: this seam does
// not cross into crysta — the adapter owns the facts and publishes them to edi's host.
using PreambleCallback = std::function<void(const FitPreamble&)>;

// One completed scan file, fired after crysta's driver has APPENDED that file's results.csv
// row. Every field is read back from the committed row, never computed alongside it;
// `file_name` is the scan file's own name, no directory. `converged` mirrors the row's success
// cell — the field a progress line's ok/fail split and a summary's NAMED failures both come
// from.
// One pair of the fit's free parameters and their correlation coefficient, diffraction-lib's
// `_fit_parameter_correlation` row: its id, how it was computed (`deterministic`: from the covariance), the
// two unique names (`<datablock>.<category>[.<entry>].<name>`) in the fit's column order (i before j) and the
// coefficient, in [-1, 1], as a number: text is made only when saving and read only when loading. A scan's row
// also names the file whose fit it came from (`file_path`, the results.csv key); a single or joint fit's leaves it
// empty.
struct FitParameterCorrelation {
    ItemKey id;
    detail::WrittenText source_kind;
    detail::WrittenText parameter_unique_name_i;
    detail::WrittenText parameter_unique_name_j;
    detail::Written<double> correlation{0.0};
    detail::WrittenText file_path;
};

template <>
struct KeyTraits<FitParameterCorrelation> {
    static ItemKey& key(FitParameterCorrelation& row) { return row.id; }
    static const ItemKey& key(const FitParameterCorrelation& row) { return row.id; }
    static std::string canonical(const std::string& id) { return id; }
    static const char* category() { return "fit parameter correlation"; }
};

// One parameter a fit varied, a `_fit_result_parameter` row: its unique name, and the value and uncertainty (known or
// unknown) the fit gave it.
struct FittedParameter {
    ItemKey unique_name;
    detail::Written<double> value{0.0};
    detail::Written<crysta::Uncertainty> uncertainty;
    bool operator==(const FittedParameter&) const = default;
};
inline FittedParameter fitted_parameter(const std::string& unique_name, double value,
                                        const crysta::Uncertainty& uncertainty) {
    FittedParameter row;
    row.unique_name = unique_name;
    row.value = value;
    row.uncertainty = uncertainty;
    return row;
}

template <>
struct KeyTraits<FittedParameter> {
    static ItemKey& key(FittedParameter& row) { return row.unique_name; }
    static const ItemKey& key(const FittedParameter& row) { return row.unique_name; }
    static std::string canonical(const std::string& id) { return id; }
    static const char* category() { return "fitted parameter"; }
};

// What one fit varied, with the values it gave; `recorded` false: an older file's result, which does not say.
struct FittedMembers {
    std::vector<FittedParameter> members;
    bool recorded = true;
    std::vector<std::string> rank_undetermined{};  // FitResultRecord::rank_undetermined
};

// ADR-0034: one fit's correlations as numbers, made once and never changed. `names[k]` is the unique name of the
// fit's column k; `values` holds the pairs i < j row by row (I1, I2). Both are shared: a scan's files with the same
// columns share one names object, and a rename makes new names over the same values (I5, I11).
struct CorrelationTable {
    std::shared_ptr<const std::vector<std::string>> names;
    std::shared_ptr<const std::vector<double>> values;
};

// ADR-0034: one scan file's results, made once by its fit and shared by every copy of the fit record. A file not
// fitted since the project was read holds the rows read with it instead, once the template's fit has changed: the
// saved loop then holds the template's rows only, so these keep their ids (I7) and are not saved.
struct ScanFileResult {
    std::shared_ptr<const CorrelationTable> correlations;  // none when the fit has no usable covariance
    std::vector<std::shared_ptr<const FitParameterCorrelation>> read_rows;
};

struct ScanFileRecord {
    std::string file_name;
    bool converged = false;
    double reduced_chi_square = 0.0;
    int iterations = 0;
    // The row's cells as crysta appended them (the live event; empty for a resumed row read back).
    std::vector<std::string> cells;
    // Why the file's fit stopped, as crysta's ledger (results-provenance.csv) records it beside the row; empty when
    // it was not recorded.
    std::string termination;
    // The file's own results, its correlations among them (the live event; none for a resumed row read back).
    std::shared_ptr<const ScanFileResult> result;
    // Its profile factors (fractions) from the run's quality pass: every experiment together first (`experiment`
    // empty), then each experiment's; empty for a resumed row read back.
    struct Factors {
        std::string experiment;
        double rp = 0.0;
        double rwp = 0.0;
    };
    std::vector<Factors> factors;
    // When its fit ended, on the steady clock; set by the job that fits the scan.
    std::chrono::steady_clock::time_point completed_at{};
};

// Optional per-file completion subscriber. Passing none costs nothing: with no
// subscriber the adapter never reads the CSV mid-scan at all.
using FileCompleteCallback = std::function<void(const ScanFileRecord&)>;

struct PatternSource;  // presentation.hpp
// Optional per-file pattern subscriber, fired just before a fitted file's completion event: the file's name and a
// function that returns its patterns as the fit left them, one per experiment (a series point: every bank), with
// shared columns and nothing calculated again. The function is
// valid only during the call, and a subscriber that does not want this file's pattern does not call it. A file the
// fit refused fires none (edi ADR-0029).
using FileFittedCallback =
    std::function<void(const std::string& file_name, const std::function<std::vector<PatternSource>()>& pattern)>;

// The whole-scan preamble, fired exactly once before the first file's fit — the seam a progress
// surface takes its `N` from (the count comes from HERE, never from counting iteration
// restarts). `total_files` is the declared walk's size; `completed_rows` is every row ALREADY
// recorded in analysis/results.csv when the call resumes a partial scan — empty on a fresh one
// — so a resumed scan's aggregates start truthful. Surface-local like FitPreamble: the adapter
// derives the facts (the same walk and resume rows crysta's driver reads) and publishes them to
// edi's host; nothing crosses into crysta.
//
// Review-1 F2: the prior state crosses this seam as the ROWS THEMSELVES, never as counters
// beside them. The retired shape carried `completed_files`/`ok_count`/`fail_count` and no
// per-file facts, so a consumer could only seed whole-scan COUNTERS from history while its
// names, chi-squares and elapsed time covered this invocation alone — one scan presented from
// two populations. Carrying the rows makes that split unspellable HERE rather than merely
// unspelled: there is no count to seed independently of the facts it counts, so every scan-wide
// aggregate a consumer forms is a fold over one population. The one quantity history cannot
// supply is TIME — a committed row records iterations, never duration — so elapsed-based
// quantities stay explicitly current-run and say so (report.hpp `measured_completed`).
// A Joint fit of a scan fits every pattern at the shared start before its first iteration: the patterns done so far
// and their total, on the thread that runs the fit (crysta's JointRoundScope).
using JointRoundCallback = std::function<void(std::size_t done, std::size_t total)>;
struct JointRoundHeld;
// While one lives, a Joint fit of a scan started on this thread reports its first round through `callback`.
class JointRoundScope {
   public:
    explicit JointRoundScope(JointRoundCallback callback);
    ~JointRoundScope();
    JointRoundScope(const JointRoundScope&) = delete;
    JointRoundScope& operator=(const JointRoundScope&) = delete;
    JointRoundScope(JointRoundScope&&) = delete;
    JointRoundScope& operator=(JointRoundScope&&) = delete;

   private:
    std::unique_ptr<JointRoundHeld> held_;
};

struct ScanPreamble {
    int total_files = 0;
    std::vector<ScanFileRecord> completed_rows;
    bool new_pass = false;  // the scan's own decision: it fits every file anew, replacing the rows there
    // When the scan's fits began, on the steady clock; set by the job that runs it.
    std::chrono::steady_clock::time_point started_at{};
};

// Optional whole-scan preamble subscriber. Passing none costs nothing (no host crossing); it
// fires only when the scan walk is resolvable — an unresolvable walk is crysta's refusal to
// make, and a preamble for a scan that cannot start would report a fabrication.
using ScanStartCallback = std::function<void(const ScanPreamble&)>;

// The outcome of a whole-fit refinement: edi delegates the entire Levenberg-Marquardt loop to crysta's
// public minimizer (crysta::fit_problem, ADR-0005) through the adapter and maps the result back. edi's own
// value type — no crysta type OR engine label crosses the boundary (ADR-0003 pt 5). `values`/`uncertainty`
// are keyed by **edi-owned parameter identity paths** that resolve through the public model (e.g.
// `experiment.sigma2`, `structure.atom_sites[Ca].fract_x`,
// `experiment.background[0].intensity`) — never a raw crysta label (Ca.x / offset / background[0]).
// The adapter's crysta-label -> edi-path translation is total and fail-closed; the same refined
// value + e.s.d. is also written back onto the project's own model Parameters (Project::fit). One
// bank's post-fit goodness metrics, edi's own value type over crysta::BankMetric. Every field is
// COMPUTED BY THE ENGINE and merely carried here — nothing recomputes a metric on the edi side, and
// above all not in the example, whose job is presentation only.
struct BankMetric {
    std::string name;          // the bank's datablock id, e.g. "wish_5_6"
    std::size_t n_points = 0;  // points remaining after that bank's excluded regions are applied
    double rwp = 0.0;          // that bank's weighted-profile R-factor (NOT the global one)
    double chi_square = 0.0;   // that bank's raw chi-square
    // Of an experiment fitted by itself: its own iterations, and the rule that ended it without converging.
    int iterations = 0;
    std::string unconverged{};
};

// One point of a parametric series: its own free parameters (the shared ones are the series result's), by identity
// path for the caller and by engine label for the record, with its own dropped directions and the parameters loading on
// them.
struct SeriesPointResult {
    std::string point;  // its file, or its dataset key for several banks
    std::map<std::string, double> values;
    std::map<std::string, double> uncertainty;
    std::vector<std::string> undetermined_columns;
    std::map<std::string, double> engine_values;
    std::map<std::string, double> engine_uncertainty;
    std::vector<std::string> engine_undetermined_columns;
    std::size_t rank_deficiency = 0;
    // Those whose derivative is zero at every data point.
    std::vector<std::string> zero_jacobian_columns;
    std::vector<std::string> engine_zero_jacobian_columns;
};

/// A fitted value that has no physical meaning and is kept all the same, with what to look at.
struct FitValueWarning {
    std::string kind;                ///< `negative_adp_iso`
    std::string path;                ///< the fitted parameter
    std::string structure;
    std::vector<std::string> atoms;  ///< every atom that has its value from this parameter
    std::vector<std::string> paths;  ///< the parameters of those atoms, in the same order
    double value = 0.0;
    std::optional<double> su;
    std::string message;
    std::vector<std::string> look_at;
};

struct FitResultBase : FitOutcome {
    // The values this fit left without a physical meaning; its status is not changed by them.
    std::vector<FitValueWarning> warnings;
    std::map<std::string, double> values;  // edi-owned identity path -> refined value
    std::map<std::string, double> uncertainty;     // edi-owned identity path -> refined standard uncertainty
    // Pre-fit value per identity path, captured from the engine provider BEFORE the minimizer runs
    // and translated through the same resolver as `values`, so `start` and `values` share one key
    // set. This is what lets a caller render a start-vs-value "change" column without re-reading
    // the project or re-deriving anything.
    std::map<std::string, double> start;
    // Per-bank metrics, captured from the live joint provider before it is destroyed. **Joint
    // refinement only — empty for a single-bank fit**, mirroring crysta exactly: its
    // single-file result carries no per-bank block, and its `full` per-bank line is joint-only.
    std::vector<BankMetric> banks;
    std::vector<BankMetric> pre_fit_banks;  // the same joint bank metrics before refinement
    // `independent` for experiments fitted alone (ADR-0081), a scan's declared mode (sequential, independent, joint);
    // empty for every other fit, whose mode `banks` tells.
    std::string mode;
    // The free parameters' correlations, as the project's record keeps them (FitResultRecord::correlations); empty
    // for a scan, whose files each keep their own.
    std::vector<FitParameterCorrelation> correlations;
    // A scan with "Save patterns" on (ADR-0145): the CSV files this fit wrote in analysis/patterns, and why the rest
    // could not be written.
    std::size_t patterns_saved = 0;
    std::string patterns_problem;
    double rwp = 0.0;                 // weighted-profile R-factor (global)
    /// Sum of w·yobs² over the points the fit used, the denominator of `rwp`; 0 when not given.
    double observation_weight = 0.0;
    double reduced_chi_square = 0.0;  // reduced chi-square (goodness-of-fit)
    int iterations = 0;
    // The fit a scan is judged by, whole and named in `where`: its first dataset with a negative surface roughness
    // factor, else its first other failure, else its last; those of earlier runs included. Null for any other fit. The
    // outcome and numbers above are the last dataset's. `whole()` is the one a report names.
    std::shared_ptr<const FitResultBase> scan_outcome;
    [[nodiscard]] const FitResultBase& whole() const { return scan_outcome ? *scan_outcome : *this; }
    // The probes of crysta's default descent (fast descent and the ladder from the start): how many ran and were
    // dropped, their iterations, and which one continued; zero and empty for a single descent.
    int multistart_probes_started = 0;
    int multistart_probes_pruned = 0;
    int multistart_probe_iterations = 0;
    std::string multistart_survivor;
    // Whether the descent that finished used the gain-ratio damping: true for fast descent, and for the default
    // descent when its fast-descent probe continued, as crysta's own record says.
    bool fast_descent = false;
    // . Both point counts, named — reporting only one of them under a `pts` heading is: `loaded`
    // is what the project carried, `fitted` is what entered the residual (after each bank's
    // excluded regions), and reduced chi-square is normalised by the FITTED count. On the
    // single-bank path `banks` is empty, so neither count is derivable from it; they are
    // first-class fields precisely so both paths can answer.
    std::size_t n_points_loaded = 0;
    std::size_t n_points_fitted = 0;
    std::size_t n_free = 0;  // a parametric series: every point's and the shared ones; 0: the values' count
    // Per-iteration history. ALWAYS populated, callback or not: a notebook caller cannot consume a
    // streaming callback after the fact, so the history has to be readable off the result. Collected
    // by crysta::IterationHistoryCollector, the one place rwp/reduced-chi2/elapsed are derived.
    std::vector<IterationRecord> iterations_history;
    // The fit ran but its history did not reach this outcome (the transfer after a committed scan failed); its
    // metrics are the fit's own.
    bool history_unavailable = false;
    std::string values_of;  // a parametric series: the dataset whose values are listed
    // How the fit itself ended, when the save changed that: the values it rounded make a roughness factor negative.
    std::string status_before_save;
    // Why analysis/results.csv is still an earlier fit's, where the command could not replace it; told as
    // results_problem_text() has it.
    std::string results_problem;
    // The pre-fit record (iteration 0) — the initial model's Rwp/reduced-chi2 evaluated at the
    // start params BEFORE any refinement step (crysta::pre_fit_record). ALWAYS populated, callback
    // or not, so the post-hoc human report can render the pre-fit starting row and seed iteration
    // 1's `change` from it — mirroring `iterations_history`. Not a minimizer step.
    IterationRecord pre_fit;
    // Wall time of the refinement itself, measured around the minimizer call.
    double elapsed_ms = 0.0;
    // The engine's boundary-contact diagnostic: trial probes rejected because the model was
    // unevaluable there — over the whole descent, and in the final executed iteration
    // specifically. Both are 0 on a boundary-free fit. A `converged` outcome with a nonzero
    // terminal count stopped while the descent was still feeling a domain boundary — the one
    // signal that separates boundary-limited convergence from an interior optimum. Counts, never a
    // threshold; carried verbatim from the engine.
    int unevaluable_trials = 0;
    int terminal_unevaluable_trials = 0;
    // The SAME refined values and e.s.d.s, keyed by crysta ENGINE label rather than by edi identity
    // path. Retained because the machine record is crysta's artifact and must use crysta's
    // parameter identity on every surface: at `full` the record carries two lines per parameter, so
    // a different spelling on each side would make every one of them differ and the cross-surface
    // diff would prove nothing. edi's identity paths remain the key set of
    // `values`/`uncertainty`/`start` and are what the HUMAN format shows.
    std::map<std::string, double> engine_values;
    std::map<std::string, double> engine_uncertainty;
    // The same crysta label for each edi identity path in `values`, so a report can name a value as the machine
    // record does (param.<label>) without re-deriving crysta's grammar.
    std::map<std::string, std::string> engine_labels;
    // By unique name, what Auto fit fixed after this fit had it free or set by a relation of its own: the results files
    // give it no uncertainty.
    std::vector<std::string> fixed_at_end;
    // The Pawley intensity columns the fit varied beside `engine_values`, those not held at 0, as crysta counts them
    // in the degrees of freedom; 0 for Rietveld and Le Bail.
    std::size_t intensity_columns = 0;
    // The descent-flow registry id the engine reports for this run (crysta schema 7) — carried
    // verbatim: the machine record must name its descent, and edi never re-derives an engine
    // fact (ADR-0009).
    std::string descent;
    // The engine's work counters, carried verbatim — per bank whether its reflection sum ran
    // folded, and the number of reflection structure factors the solve evaluated (crysta
    // FitResultBase). They are counts, not timings, so the same project fitted through crysta's
    // own Python package reports the same numbers.
    std::vector<bool> reflections_folded;
    std::uint64_t structure_factor_evaluations = 0;
    // The directions crysta's covariance dropped, and the free parameters loading on them, whose s.u. are
    // undetermined: by identity path for the caller, by engine label for the record. The count is unset when crysta
    // had no covariance to count from (a refused fit, a scan resumed with nothing left to fit).
    std::optional<std::size_t> rank_deficiency;
    std::vector<std::string> undetermined_columns;
    std::vector<std::string> engine_undetermined_columns;
    // The free parameters whose derivative is zero at every data point, named the same two ways.
    std::vector<std::string> zero_jacobian_columns;
    std::vector<std::string> engine_zero_jacobian_columns;
    // Where each fitted background point stood at the fit, by identity path.
    std::map<std::string, double> background_positions;
    // For each limit of the model the fit ended at, the free parameters it depends on, by identity path.
    std::vector<std::vector<std::string>> limit_columns;
    // A parametric series' points in their order; `values` and the rest are its last point's view, `n_free` the
    // series' own count.
    std::vector<SeriesPointResult> series_points;
};

// The least-squares concrete result: the leaf every fit entry point hands back — edi has one minimizer
// path; `BayesianFitResult` arrives with the Bayesian
// feature (D43), which also brings the result-kind selection seam.
struct LeastSquaresFitResult final : FitResultBase {
    LeastSquaresFitResult() = default;
    explicit LeastSquaresFitResult(FitResultBase base) : FitResultBase(std::move(base)) {}
};

// The descent-strategy registry, forwarded from the LINKED crysta engine at call time:
// `descent_ids()` is registration order — exactly crysta's `--list-descents` order — and
// `default_descent()` is the id an omitted selection runs. edi transcribes neither (the
// anti-drift contract: the set is crysta's, resolved from crysta, so the two surfaces cannot
// diverge by construction).
std::vector<std::string> descent_ids();
std::string default_descent();
// Whether a fit under this descent ran the two trials: Combined on a single or joint fit, under
// its present or a former name.
bool runs_two_trials(const std::string& descent);
// The current id for a descent id: the default's former id maps to its current one, any other
// id comes back unchanged.
std::string current_descent_id(const std::string& id);
// The absorption vocabulary and its two spellings are crysta's own table, asked through the
// adapter. edi keeps no list and no mapping of its own.
//   - the spellings a file of this beam mode may declare;
//   - the file spelling of `token`, which may already be one or may be crysta's registry token
//     (`cylinder-hewat` on time-of-flight is the file's `cylinder`); an unknown one throws
//     std::invalid_argument;
//   - crysta's registry token of a file spelling — the word edi's class registry is keyed by.
std::vector<std::string> absorption_file_tokens(BeamModeEnum mode);
// crysta's own non-fatal warnings kept for the app instead of printed: once called, each warning is held until
// take_engine_warnings, one copy of each text. A tensor with a negative eigenvalue and a derived value outside its
// range are left out: standing_warnings names those that still hold.
void collect_engine_warnings();
std::vector<std::string> take_engine_warnings();
// Of them edi's own alone and of one project, named by its Project::message_scope: what a calculation leaves out or
// cannot estimate. The app lists these at once, and the engine's at the end of a fit. `ended`: told before and no
// longer true.
std::vector<std::string> take_calculation_notes(std::uint64_t scope, std::vector<std::string>& ended);
// Another project is open now, named by its Project::message_scope: the warnings of the projects before it go, and those
// a calculation of theirs still gives are not kept.
void start_engine_warnings(std::uint64_t scope);
// While it lives, what crysta warns of on this thread is held here and not among the open project's: a project being
// read. A read that fails leaves the open project's warnings as they were.
class EngineWarningReading {
public:
    EngineWarningReading();
    ~EngineWarningReading();
    EngineWarningReading(const EngineWarningReading&) = delete;
    EngineWarningReading& operator=(const EngineWarningReading&) = delete;
    // The warnings so far; later ones on this thread go where they went before.
    std::vector<std::string> take();

private:
    std::vector<std::string> held_;
    std::vector<std::string>* outer_;
};
// The one message level for crysta's diagnostics and edi's own messages (owner record 2026-11-09):
// "error", "warning" (the default), "info" or "debug". A message shows when its severity is at or above
// the level; an error always shows. set_log_level refuses another word, and prints what crysta reports
// at that level to stderr unless collect_engine_warnings has taken them for the app.
void set_log_level(const std::string& level);
std::string log_level();
// A number no project of this process has had yet (Project::message_scope).
std::uint64_t next_message_scope();
bool log_shows(const std::string& severity);
// A single crystal's extinction types and mosaic distributions, crysta's tables in their order.
std::vector<std::string> extinction_type_tokens();
std::vector<std::string> mosaic_distribution_tokens();
// The observed threshold's bases (`intensity`, `amplitude`).
std::vector<std::string> reflns_threshold_basis_tokens();
// A single crystal's merge modes (`none`, `point_group`, `laue_class`), absences settings (`exclude`, `include`)
// and excluded-region axes (`d_spacing`, `sin_theta_over_lambda`), crysta's spellings.
std::vector<std::string> reflns_merge_tokens();
std::vector<std::string> reflns_absences_tokens();
std::vector<std::string> excluded_region_axis_tokens();
std::string absorption_file_token(BeamModeEnum mode, const std::string& token);
std::string absorption_registry_token(BeamModeEnum mode, const std::string& file_token);
// The surface roughness models, crysta's table, and crysta's reason an experiment cannot have one: it is not a
// constant-wavelength X-ray powder Bragg experiment, or its absorption is a cylinder's. Empty when it can.
std::vector<std::string> surface_roughness_tokens();
std::string surface_roughness_refusal(const ExperimentBase& experiment);
// The range in which a roughness model describes a rough surface, by the parameter's name; nothing for another name. It
// limits no value: a fit's end and a load name a value outside it.
std::optional<std::pair<double, double>> surface_roughness_range(std::string_view name);
// Whether a value is outside that range with the digits it is shown with.
bool outside_surface_roughness_range(std::string_view name, double value);
// The highest term order a background type admits, from crysta's table: 5 for `polynomial`, 23 for `chebyshev`,
// -1 for `line-segment`, which has no terms.
int background_max_order(const std::string& type);
// A peak type registered at run time (edi::register_peak_type, the Python registration seam) is
// registered with crysta's peak registry too, which is the vocabulary the crossing reads: a type
// edi alone knew would be refused there. It computes with its family's base profile, as before.
// Idempotent.
void register_engine_peak_type(const std::string& token, BeamModeEnum mode);
// The hooks a crysta-vs-edi parity check reads. `engine_model_dump` is crysta's own dump of the
// engine project a calculation of `project` builds — the model in MODEL tokens, which a saved
// file cannot show; the other two are crysta's fold resolution for that engine project and its
// structure-factor work counter.
std::string engine_model_dump(const Project& project);
bool engine_folds_reflections(const Project& project);

/// A linked structure's Hill-Howard weight fraction (J. Appl. Cryst. 20, 467 (1987)) and its
/// standard uncertainty, derived from the current model and never an input.
struct WeightFraction {
    double value = 0.0;
    /// None when no scale of the experiment carries an uncertainty.
    crysta::Uncertainty uncertainty = crysta::Uncertainty::none();
};
/// The weight fraction of `link` in the experiment that holds it, computed by crysta from the
/// project's structures, scales and last fit's stored correlations; exactly 1 with no uncertainty for
/// the only enabled structure. Otherwise absent when the link belongs to no project, takes no part,
/// or a structure's cell mass is unknown.
std::optional<WeightFraction> weight_fraction(const LinkedStructure& link);
/// The same for every link of experiment `experiment`, in link order, from one conversion of the project.
std::vector<std::optional<WeightFraction>> weight_fractions(const Project& project, std::size_t experiment);
/// Whether `link` names a structure with magnetic moments in the project that holds it.
bool links_magnetic_structure(const LinkedStructure& link);
/// The lower d (Å) of the magnetic reflections of `link`'s structure in use: the typed one when its mode is
/// manual, else the one crysta derives from the magnetic form factors. Absent when nothing is left out (always so
/// when its mode is full or the experiment is a single crystal), the link belongs to no project, or its structure
/// has no moments.
std::optional<double> magnetic_d_min_in_use(const LinkedStructure& link);
/// The d (Å) crysta derives for `link`'s structure from the magnetic form factors, whatever its mode: where Manual
/// starts. Absent as magnetic_d_min_in_use is on auto.
std::optional<double> derived_magnetic_d_min(const LinkedStructure& link);
/// Whether `link` can take a magnetic d limit: a structure with moments in a powder experiment. A single crystal
/// lists its measured reflections, so it takes none.
bool takes_magnetic_d_limit(const LinkedStructure& link);
/// Why `link` cannot take a manual or full magnetic d limit (it is a single crystal's), or nothing.
std::optional<std::string> magnetic_d_limit_refusal(const LinkedStructure& link);
/// The smallest d (Å) the calculation of `link`'s measured powder pattern generates, a little below its last point
/// for the tails reaching into it, so a manual d there changes nothing. Absent for a single crystal, without data,
/// without magnetic scattering, or when the axis does not convert.
std::optional<double> smallest_measured_d(const LinkedStructure& link);
/// The smallest d (Å) of `link`'s measured axis, as the chart's d axis converts it: Bragg's law on the raw angle (no zero
/// offset), or the TOF calibration. What Full and an Auto that derives no d show. Absent as smallest_measured_d is.
std::optional<double> measured_d_min(const LinkedStructure& link);
/// The d (Å) Manual starts from: the derived one, else the smallest measured d.
std::optional<double> manual_start_d(const LinkedStructure& link);
/// How many reflections crysta's calculated pattern of `link`'s structure paints on an included point with a magnetic
/// part, each by its own profile window: `kept` with the mode and d in use, `all` with no limit. For a Le Bail or
/// Pawley structure, whose values hold both parts and are never cut, every reflection it paints.
struct MagneticReflectionCount {
    std::size_t kept = 0;
    std::size_t all = 0;
};
/// The count for a powder experiment with data and a structure with moments; absent otherwise, or when crysta
/// refuses the experiment.
std::optional<MagneticReflectionCount> magnetic_reflection_count(const LinkedStructure& link);

/// One value of a shape model's crystallite (ADR-0129) and its s.u. from the last fit: "crystallite_volume"
/// (nm³), "crystallite_diameter" (the equivalent sphere's, nm), and "crystallite_lvol_<n>", "crystallite_larea_<n>"
/// along shape axis n (nm).
struct CrystalliteQuantity {
    std::string item;
    double value = 0.0;
    crysta::Uncertainty uncertainty = crysta::Uncertainty::none();
};
/// The crystallite of the phase `structure_id` in `experiment`; empty unless that phase takes part with a shape model.
std::vector<CrystalliteQuantity> crystallite_values(const Project& project, const ExperimentBase& experiment,
                                                    const std::string& structure_id);
/// The standard uncertainties of the reported LVol, LArea, apparent size and strain of each of `hkl` for the phase
/// `structure_id` (ADR-0129, crysta::apparent_size_uncertainties): from the held fit's covariance; NaN where
/// no broadening parameter carries one.
std::vector<std::array<double, 4>> apparent_size_uncertainties(const Project& project, const ExperimentBase& experiment,
                                                               const std::string& structure_id,
                                                               const std::vector<std::array<int, 3>>& hkl);
/// One reflection's composed peak widths as crysta's calculation builds them (crysta::reflection_widths): `gauss` is
/// H_G² (CW, deg²) or σ² (TOF, µs²), `lorentz` the Lorentzian FWHM, `fwhm` the profile's FWHM; `valid` false where the
/// calculation has no width. These are the first line's; a CW doublet's second line (`second`, where it diffracts)
/// sits `second_shift` degrees of 2θ from the first, `second_gauss` and `second_lorentz` are its H_G² and Lorentzian
/// FWHM, and `second_valid` says whether it has a width.
struct ReflectionWidth {
    double gauss = 0.0;
    double lorentz = 0.0;
    double fwhm = 0.0;
    bool valid = false;
    bool second = false;
    double second_shift = 0.0;
    double second_gauss = 0.0;
    double second_lorentz = 0.0;
    bool second_valid = true;
};
/// The widths of `hkl` (with their d-spacings) for the phase `structure_id` in `experiment` at the project's current
/// values: instrument, isotropic and directional sample terms together. Empty when no enabled link names the phase.
std::vector<ReflectionWidth> reflection_widths(const Project& project, const ExperimentBase& experiment,
                                               const std::string& structure_id,
                                               const std::vector<std::array<int, 3>>& hkl,
                                               const std::vector<double>& d_spacing);
/// A derived value and its standard uncertainty, none when nothing it follows from has one.
struct DerivedQuantity {
    double value = 0.0;
    crysta::Uncertainty uncertainty = crysta::Uncertainty::none();
};
/// A moment's spherical form, computed by crysta: the modulus in μB, the polar angle from +z and the
/// azimuth from +x about +z in degrees (Cartesian x along a, z along c*), each with its s.u. through
/// the constraints from the fit's covariance. Values only, with the components' s.u. taken as
/// uncorrelated, for a moment no project holds.
struct SphericalMoment {
    DerivedQuantity modulus;
    DerivedQuantity polar;
    DerivedQuantity azimuthal;
};
SphericalMoment spherical_moment(const AtomSiteMoment& moment);
// Each moment held in spherical form takes the components its modulus and angles give in the structure's cell (crysta's
// map), so what is shown matches what a calculation uses. Returns whether a component changed.
void check_spherical_moments(const Structure& structure);
bool follow_spherical_moments(Structure& structure);
std::uint64_t engine_structure_factor_evaluations() noexcept;
// Work counted since the process started, on every thread: symmetry answers crysta worked out, and structures
// converted for crysta.
std::uint64_t engine_symmetry_answers() noexcept;
std::uint64_t structure_conversions() noexcept;
// The chi-square tolerance a fit uses when `_minimizer.chi_square_tolerance` is not declared: the
// LINKED crysta's default, forwarded like default_descent() (the app shows the value the minimizer
// actually uses).
double default_chi_square_tolerance();
// The Shift/s.u. value a fit uses under that stop rule when `_minimizer.shift_tolerance` is not declared.
double default_shift_tolerance();
// The iteration bound a fit uses when `_minimizer.max_iterations` is not declared (the fit policy's cap),
// for the app to show the value the minimizer actually uses, as the tolerance above.
int default_max_iterations();

// Fail-closed descent-id validation at edi's boundary: an unknown non-empty id throws
// std::invalid_argument naming the registered set (the ADR-0060 shape) — edi never passes an id
// through for crysta to reject, because that error would name crysta's surface to an edi user.
// `where` prefixes the message ("edi fit", "edi descent", ...). Empty is "no selection".
void validate_descent(const std::string& descent, const std::string& where);

// Project metadata container: the plain data the upstream category carries as descriptors.
// Timestamps are STAR-format strings ('%d %b %Y %H:%M:%S', UTC — upstream
// _PROJECT_TIMESTAMP_FORMAT); `timestamp` empty = no fit recorded yet. Persisted as
// `project.edi`'s `_metadata.*` block: the delegated save writes it (crysta's engaged writer) and
// `load_project` restores it, so the round trip is identity on every written field. Mirrors
// crysta.
struct ProjectMetadata {
    ProjectMetadata();
    std::string name = "untitled_project";
    std::string title;
    std::string description;
    std::string authors;        // the project's authors, separated by "; "
    std::string path;           // kept in step with Project.path by load / save_as
    std::string created;        // construction time (UTC)
    std::string last_modified;  // construction time; update_last_modified() refreshes
    std::string timestamp;      // latest fit timestamp; empty = none
    void update_last_modified();
    // ADR-0018: the row of this object's non-loop categories.
    detail::CategoryRow table_row;
};

// One `_sequential_fit_extract` rule — a regex applied line-by-line to a scan data file's
// text; the first matching line's capture group 1 lands in the results.csv column named by
// `target` (e.g. `diffrn.ambient_temperature`). Mirrors crysta's SequentialExtractRule.
struct SequentialExtractRule {
    ItemKey id;  // Unique within SequentialFitConfig::extract
    detail::WrittenText target;
    detail::WrittenText pattern;
    detail::Written<bool> required{std::in_place, true};
};

// ADR-0016: an extract-rule id names one scan rule.
template <>
struct KeyTraits<SequentialExtractRule> {
    static ItemKey& key(SequentialExtractRule& rule) { return rule.id; }
    static const ItemKey& key(const SequentialExtractRule& rule) { return rule.id; }
    static std::string canonical(const std::string& id) { return id; }
    static const char* category() { return "sequential-fit extract rule"; }
};

// ADR-0088: one experiment of a series of joint fits and the file pattern its points' files
// match; the text the pattern's one `*` matches is the point. Mirrors crysta's row.
struct SequentialFitExperiment {
    ItemKey experiment_id;
    detail::WrittenText file_pattern;
};

template <>
struct KeyTraits<SequentialFitExperiment> {
    static ItemKey& key(SequentialFitExperiment& row) { return row.experiment_id; }
    static const ItemKey& key(const SequentialFitExperiment& row) { return row.experiment_id; }
    static std::string canonical(const std::string& id) { return datablock_key(id, "experiment"); }
    static const char* category() { return "sequential-fit experiment"; }
};

// ADR-0116: one parameter the parametric fit gives one value for every point, by its unique name.
struct ParametricSharedParameter {
    ItemKey parameter_unique_name;
};

template <>
struct KeyTraits<ParametricSharedParameter> {
    static ItemKey& key(ParametricSharedParameter& row) { return row.parameter_unique_name; }
    static const ItemKey& key(const ParametricSharedParameter& row) { return row.parameter_unique_name; }
    static std::string canonical(const std::string& name) { return name; }
    static const char* category() { return "shared parameter"; }
};

// ADR-0116 decision 13: one point's own start for one parameter of a scan fit, made by a value edit while the scan had
// results, in every scan mode: pending in the running model only, never written to the
// project files, until a fit uses it and writes the point's row (crysta's apply_point_starts, ADR-0136 decision 9). The
// point is its data file relative to the scan folder, or the text the `*` matches in a series of joint fits; a shared
// parameter's start is the whole series' one start. Its row schema is the collection's in-memory layout only.
// Each edit's own number, so a fit removes exactly the edits it used and never a later one with the same point, name and
// value (an SDK callback can make one during the fit).
inline std::uint64_t next_fit_start_serial() noexcept {
    static std::atomic<std::uint64_t> serials{0};
    return ++serials;
}

// The serial of a pending edit a fit has used but not yet removed (its removal needs memory): no fit takes it.
inline constexpr std::uint64_t kConsumedFitStart = 0;
struct ParametricFitStart {
    detail::WrittenText point;
    detail::WrittenText parameter_unique_name;
    detail::Written<double> value{0.0};
    std::uint64_t serial = next_fit_start_serial();  // not saved: an edit lives in memory only; a copy keeps it
};

// ADR-0087: an experiment set, a template experiment and its members, each an ordinary experiment.
struct ExperimentSet {
    ItemKey id;
    detail::WrittenText template_experiment_id;
};

template <>
struct KeyTraits<ExperimentSet> {
    static ItemKey& key(ExperimentSet& row) { return row.id; }
    static const ItemKey& key(const ExperimentSet& row) { return row.id; }
    static std::string canonical(const std::string& id) { return id; }
    static const char* category() { return "experiment set"; }
};

// One member of an experiment set, keyed by the experiment (it belongs to one set).
struct ExperimentSetMember {
    ItemKey experiment_id;
    detail::WrittenText set_id;
};

template <>
struct KeyTraits<ExperimentSetMember> {
    static ItemKey& key(ExperimentSetMember& row) { return row.experiment_id; }
    static const ItemKey& key(const ExperimentSetMember& row) { return row.experiment_id; }
    static std::string canonical(const std::string& id) { return datablock_key(id, "experiment"); }
    static const char* category() { return "experiment set member"; }
};

// ADR-0134: one block's membership in an experiment file, keyed by the block name.
struct ExperimentDataset {
    ItemKey dataset_id;
    detail::WrittenText experiment_id;
    // Blocks with the same nonempty name are detector banks of one dataset.
    std::string shared_dataset;
};

template <>
struct KeyTraits<ExperimentDataset> {
    static ItemKey& key(ExperimentDataset& row) { return row.dataset_id; }
    static const ItemKey& key(const ExperimentDataset& row) { return row.dataset_id; }
    static std::string canonical(const std::string& id) { return datablock_key(id, "experiment"); }
    static const char* category() { return "experiment dataset"; }
};

}  // namespace edi

// ADR-0018: the columns of the `_sequential_fit_extract` table.
namespace crysta {
template <>
struct RowSchema<edi::SequentialExtractRule> {
    static constexpr const char* name = "_sequential_fit_extract";
    static constexpr auto fields = std::tuple{&edi::SequentialExtractRule::id, &edi::SequentialExtractRule::target, &edi::SequentialExtractRule::pattern, &edi::SequentialExtractRule::required};
    static constexpr std::array items{"id", "target", "pattern", "required"};
};
template <>
struct RowSchema<edi::SequentialFitExperiment> {
    static constexpr const char* name = "_sequential_fit_experiment";
    static constexpr auto fields =
        std::tuple{&edi::SequentialFitExperiment::experiment_id, &edi::SequentialFitExperiment::file_pattern};
    static constexpr std::array items{"experiment_id", "file_pattern"};
};
template <>
struct RowSchema<edi::ParametricSharedParameter> {
    static constexpr const char* name = "_parametric_fit_shared";
    static constexpr auto fields = std::tuple{&edi::ParametricSharedParameter::parameter_unique_name};
    static constexpr std::array items{"parameter_unique_name"};
};
template <>
struct RowSchema<edi::ParametricFitStart> {
    static constexpr const char* name = "_parametric_fit_start";
    static constexpr auto fields = std::tuple{&edi::ParametricFitStart::point,
                                              &edi::ParametricFitStart::parameter_unique_name,
                                              &edi::ParametricFitStart::value};
    static constexpr std::array items{"point", "parameter_unique_name", "value"};
};
template <>
struct RowSchema<edi::ExperimentSet> {
    static constexpr const char* name = "_experiment_set";
    static constexpr auto fields = std::tuple{&edi::ExperimentSet::id, &edi::ExperimentSet::template_experiment_id};
    static constexpr std::array items{"id", "template_experiment_id"};
};
template <>
struct RowSchema<edi::ExperimentSetMember> {
    static constexpr const char* name = "_experiment_set_member";
    static constexpr auto fields = std::tuple{&edi::ExperimentSetMember::experiment_id, &edi::ExperimentSetMember::set_id};
    static constexpr std::array items{"experiment_id", "set_id"};
};
}  // namespace crysta

namespace edi {

// One `_alias` row (diffraction-lib `Alias`): the short name an expression uses, and the unique name
// (`<datablock>.<category>[.<entry>].<name>`) of the parameter it stands for.
struct ParameterAlias {
    ItemKey id;
    detail::WrittenText parameter_unique_name;
};

template <>
struct KeyTraits<ParameterAlias> {
    static ItemKey& key(ParameterAlias& alias) { return alias.id; }
    static const ItemKey& key(const ParameterAlias& alias) { return alias.id; }
    static std::string canonical(const std::string& id) { return id; }
    static const char* category() { return "alias"; }
};

// One `_constraint` row (diffraction-lib `Constraint`): `<alias> = <expression>`, kept as declared.
// crysta parses it; edi never does. A disabled constraint stays in the project and is not applied.
struct ParameterConstraint {
    ItemKey id;
    detail::WrittenText expression;
    detail::Written<bool> enabled{std::in_place, true};
};

template <>
struct KeyTraits<ParameterConstraint> {
    static ItemKey& key(ParameterConstraint& constraint) { return constraint.id; }
    static const ItemKey& key(const ParameterConstraint& constraint) { return constraint.id; }
    static std::string canonical(const std::string& id) { return id; }
    static const char* category() { return "constraint"; }
};

// One `_report_file` row of `reports/report.edi` (ADR-0036 §7), a report Save report wrote: its file's name in
// `reports/` (the row's key), its format (`html`, `pdf` or `cif`), when it was written (UTC), the project's
// last-modified time it was made from, and the digest of what was written, by which it is current or out of date.
struct ReportFile {
    ItemKey name;
    detail::WrittenText format;
    detail::WrittenText saved;
    detail::WrittenText project_last_modified;
    detail::WrittenText digest;
};

template <>
struct KeyTraits<ReportFile> {
    static ItemKey& key(ReportFile& file) { return file.name; }
    static const ItemKey& key(const ReportFile& file) { return file.name; }
    static std::string canonical(const std::string& name) { return name; }
    static const char* category() { return "report file"; }
};

}  // namespace edi

namespace crysta {
template <>
struct RowSchema<edi::FittedParameter> {
    static constexpr const char* name = "_fit_result_parameter";
    static constexpr auto fields = std::tuple{&edi::FittedParameter::unique_name, &edi::FittedParameter::value,
                                              &edi::FittedParameter::uncertainty};
    static constexpr std::array items{"id", "value", "uncertainty"};
};
template <>
struct RowSchema<edi::FitParameterCorrelation> {
    static constexpr const char* name = "_fit_parameter_correlation";
    static constexpr auto fields =
        std::tuple{&edi::FitParameterCorrelation::id, &edi::FitParameterCorrelation::source_kind,
                   &edi::FitParameterCorrelation::parameter_unique_name_i,
                   &edi::FitParameterCorrelation::parameter_unique_name_j,
                   &edi::FitParameterCorrelation::correlation, &edi::FitParameterCorrelation::file_path};
    static constexpr std::array items{"id",          "source_kind", "parameter_unique_name_i", "parameter_unique_name_j",
                                      "correlation", "file_path"};
};
template <>
struct RowSchema<edi::ParameterAlias> {
    static constexpr const char* name = "_alias";
    static constexpr auto fields = std::tuple{&edi::ParameterAlias::id, &edi::ParameterAlias::parameter_unique_name};
    static constexpr std::array items{"id", "parameter_unique_name"};
};
template <>
struct RowSchema<edi::ReportFile> {
    static constexpr const char* name = "_report_file";
    static constexpr auto fields = std::tuple{&edi::ReportFile::format, &edi::ReportFile::name, &edi::ReportFile::saved,
                                              &edi::ReportFile::project_last_modified, &edi::ReportFile::digest};
    static constexpr std::array items{"format", "name", "saved", "project_last_modified", "digest"};
};
template <>
struct RowSchema<edi::ParameterConstraint> {
    static constexpr const char* name = "_constraint";
    static constexpr auto fields = std::tuple{&edi::ParameterConstraint::id, &edi::ParameterConstraint::expression, &edi::ParameterConstraint::enabled};
    static constexpr std::array items{"id", "expression", "enabled"};
};
}  // namespace crysta

namespace edi {

// The analysis.edi `_sequential_fit.*` declaration (mirrors crysta's SequentialFitConfig): a
// directory of per-file scan data fitted one after another against the single template
// experiment, by crysta's own sequential driver — edi carries the declaration across the
// boundary and never re-implements the loop or the CSV writer (criterion 6's one writer,
// literal).
struct SequentialFitConfig {
    std::string data_dir;
    std::string file_pattern = "*";
    bool reverse = false;
    // A Sequential scan's parallel fits (crysta's SequentialFitConfig::parallel_fits): 1 is the chain; N fits the
    // files in batches of N, each batch from the previous batch's last file. Saved, since it changes the results.
    int parallel_fits = 1;
    // Whether a fit of the scan saves each fitted pattern as CSV in `analysis/patterns` (ADR-0145).
    bool save_patterns = false;
    // The template dataset: the scan file whose data the template experiment holds (set_scan_template_file).
    std::string template_file;
    ItemVec<SequentialExtractRule> extract;  // Ids unique by construction
    // ADR-0088: a series of joint fits, one file pattern per experiment; empty for a scan of one
    // experiment, which reads `file_pattern`.
    ItemVec<SequentialFitExperiment> experiments;
    // ADR-0116: the `_parametric_fit_shared` names, the parameters a parametric fit gives one value for every
    // point (each also free). Kept in every mode; only `parametric` reads them.
    ItemVec<ParametricSharedParameter> shared;
    // ADR-0116 decision 13: the pending point starts, in memory only (never saved).
    ItemVec<ParametricFitStart> starts;
    bool declared() const { return !data_dir.empty(); }
    bool joint() const { return !experiments.empty(); }
    // ADR-0018: the row of this object's non-loop categories.
    detail::CategoryRow table_row;
};

// The last fit's result, as analysis.edi persists it in diffraction-lib's `_fit_result` category
// (crysta's FitResultRecord, which a save hands it to). A fit records it (Project::fit,
// Project::fit_joint), an undo clears it, a load restores it; held while `result_kind` is set. Fields
// crysta does not compute yet (the profile R factor, the expected R, shift/s.u., the single-crystal R
// factors) are not carried; each bank's share of a joint fit is on its experiment.
// What the fit's result depended on when it ended, its points apart: the model without its values and names, and each
// value it read, in the model's order (know_fit_inputs). Never changed once made.
struct FittedInputs {
    struct Value {
        double value = 0.0;
        crysta::Uncertainty uncertainty = crysta::Uncertainty::none();
        bool given = false;  // in digits a save keeps
    };
    std::string model;
    std::vector<Value> values;
};

struct FitResultRecord {
    std::string result_kind;  // `deterministic`; empty: no fit result is held
    bool success = false;
    std::string message;
    int iterations = 0;
    double fitting_time = 0.0;  // seconds
    // The agreement factors: none for one that was not a number (a fit over no weight), which a save leaves out.
    std::optional<double> reduced_chi_square;
    std::string objective_name;
    std::optional<double> objective_value;
    int n_data_points = 0;
    int n_parameters = 0;
    int n_free_parameters = 0;
    int degrees_of_freedom = 0;
    bool covariance_available = false;
    std::string exit_reason;  // crysta's status label: done, max_iter, no_step, cancelled, not_physical
    // The starting values the fit moved off zero, each "Co2 moments from 0 to 1 μB"; not saved.
    std::vector<std::string> start_adjustments;
    // The parameters the fit varied, with the value and the uncertainty it gave each: written when the solver ends,
    // saved with the project and never derived later (edi ADR-0152). What is freed, fixed or edited since does not
    // change it, but a change of a parameter's sharing or a constraint on it ends its row. A result an older file holds
    // has no list: `members_recorded` is then false, and what its fit varied is not known.
    ItemVec<FittedParameter> members;
    bool members_recorded = true;
    // Of them, those the data could not tell apart, as the fit's rank said, by unique name; at a shown scan
    // dataset, those its stored fit gave no uncertainty. Not saved: a reopened result takes them from the list's
    // unknown uncertainties, unless the fit left no residual, where every uncertainty is unknown.
    std::vector<std::string> rank_undetermined;
    // Of them, those no used data point depended on: the fit's derivative by them was zero at every one. A background
    // point has the position it had at the fit, since it may be moved after it. Not saved, and empty for a reopened
    // result, which cannot tell.
    std::vector<std::pair<std::string, std::optional<double>>> rank_without_data;
    // How many of them must be fixed for the data to give the rest, the fit's rank deficiency; none where it is not
    // known, as at a reopened result. Not saved.
    std::optional<std::size_t> rank_deficiency;
    // The parameters the fit behind the shown values varied, by unique name, where that is not this record's fit: a
    // scan dataset's stored fit, whose record has no list, or a stage of a fit shown step by step. Not saved.
    std::vector<std::string> shown_fitted_names;
    // The model lost something this fit used: a saved row or a correlation of it names what is gone. Set on opening and on
    // Apply, ended by the next fit alone. Not saved.
    bool lost_part = false;
    // The values and the model of this fit, the fixed ones too, while the project is open (ADR-0152). Not saved: nothing is
    // said of them after opening.
    std::shared_ptr<const FittedInputs> inputs;
    const FittedParameter* member(const std::string& unique_name) const {
        for (const auto& row : members)
            if (row->unique_name == unique_name) return row.get();
        return nullptr;
    }
    FittedMembers fitted() const {
        FittedMembers out{{}, members_recorded, rank_undetermined};
        for (const auto& row : members) out.members.push_back(*row);
        return out;
    }
    void set_members(const std::vector<FittedParameter>& rows) {
        std::vector<ItemVec<FittedParameter>::Ptr> made;
        made.reserve(rows.size());
        for (const FittedParameter& row : rows) made.push_back(std::make_shared<FittedParameter>(row));
        members.assign(std::move(made));
    }
    // Ends the whole list, as where the values shown are not this fit's.
    void forget_fitted() {
        members.clear();
        members_recorded = true;
        rank_undetermined.clear();
        rank_without_data.clear();
        rank_deficiency.reset();
        shown_fitted_names.clear();
        lost_part = false;
        inputs.reset();
    }
    // Ends what the list says about the parameters `gone` names.
    template <typename Gone>
    void forget_members(const Gone& gone) {
        for (std::size_t i = members.size(); i > 0; --i)
            if (gone(members[i - 1]->unique_name.value())) members.erase_at(i - 1);
    }
    std::optional<double> prof_wr_factor;
    // The profile and expected R factors over every fitted point, and the two with the background taken out;
    // absent in a result written before them.
    std::optional<double> prof_r_factor;
    std::optional<double> prof_wr_expected;
    std::optional<double> prof_cr_factor;
    std::optional<double> prof_cwr_factor;
    std::string profile_function;     // empty: not written
    std::string background_function;  // empty: not written
    // The descent that produced the result, so a reopened result names its own minimizer rather than the
    // one selected since; empty in a record written before it.
    std::string descent;
    // What stopped the fit, its value and the last step's largest shift/s.u.; empty or none in a
    // record written before them.
    std::string stopping_rule;
    std::optional<double> stopping_value;
    std::optional<double> last_shift_su;
    // The free parameters' correlations from the fit's covariance, every pair of the upper triangle in the
    // fit's column order (diffraction-lib's `_store_correlation_projection`); empty when the fit had fewer
    // than two free parameters or no usable covariance. A scan holds no result but keeps each file's pairs,
    // each naming its file. Since ADR-0034 a scan's loop holds only what a save writes: the template file's pairs, and
    // rows read with other files until the template's fit changes (they then move to their files' bundles).
    ItemVec<FitParameterCorrelation> correlations;
    // ADR-0034: a scan's results by file, each made once by that file's fit and shared, never rebuilt or copied. Not
    // saved: a save writes the template's rows above.
    std::map<std::string, std::shared_ptr<const ScanFileResult>> scan_results;
    // What was fitted: `single`, `joint`, `independent` (each experiment alone), `scan` or `series` (a scan as one
    // fit). Saved with the record, so settings changed since do not change it. A record written before it takes its
    // scope once, when it is read; beside a scan that is `unknown`, and nothing shows it as anybody's fit.
    std::string scope;
    bool held() const { return !result_kind.empty(); }
    // Whether the record is of the values the project holds. A scan's or a series' is not: the project keeps its
    // start values.
    bool of_own_values() const {
        return held() && (scope == "single" || scope == "joint" || scope == "independent");
    }
    // ADR-0018: the row of this object's non-loop categories.
    detail::CategoryRow table_row;
};

/// Writes how a fit ended into its record: success, exit reason, stopping rule with its values, and the message.
void record_outcome(FitResultRecord& record, const FitOutcome& outcome);

/// Whether the fit whose values `experiment` holds ended not physical: the shown scan dataset's, else the recorded fit
/// when the record is of the project's values (FitResultRecord::of_own_values). A curve or a structure of such a fit goes
/// into no file that cannot say so, whatever its own sign.
bool fit_not_physical(const Project& project, const ExperimentBase& experiment);

/// After a save that recorded the project's fit as not physical because of the values it rounded: `outcome` takes that
/// ending and keeps its own in `status_before_save`. False when nothing changed.
bool take_saved_outcome(const Project& project, FitResultBase& outcome);

/// The parameters a fit freed, a Pawley fit's intensity columns and a series' points included; 0 when not known.
std::size_t free_count(const FitResultBase& outcome);

/// Whether `link`, one of `experiment`'s, names the structure `id`; a link without an id names it when it is the only
/// one.
bool links_structure(const ExperimentBase& experiment, const LinkedStructure& link, const std::string& id);

// The CLOSED declared set of `_fitting_mode.type` values, in ONE place on this side of the
// boundary. It MUST equal crysta's set (crysta/model.hpp
// `is_declared_fitting_mode`); the two copies exist because edi's core keeps engine types out of
// everything but adapter.cpp (ADR-0003, and the unit tier builds without the engine), so the
// equality is held by a gate rather than by a shared symbol. Do not add a value to one side only.
//
//   single       one experiment, one fit
//   joint        several banks, one simultaneous fit
//   sequential   scan: each file seeded from the previous fit's converged parameters
//   independent  scan: each file seeded from the SAME initial parameters
//   joint over a declared scan: every file in one fit, the shared parameters one value for all
//                (ADR-0116); the fit kind `parametric` (fit_kind) names it inside edi
// The scan modes execute SERIALLY; the distinction is the starting point, never concurrency.
inline bool is_declared_fitting_mode(const std::string& mode) {
    return mode == "single" || mode == "joint" || mode == "sequential" || mode == "independent";
}
// True for the three fit kinds (fit_kind) driven by crysta's scan driver over a declared `_sequential_fit` block.
// A site that means "a scan" asks this instead of comparing against `sequential` and forgetting
// `independent` — which is exactly how the mode contract drifted in the first place.
inline bool is_scan_fitting_mode(const std::string& mode) {
    return mode == "sequential" || mode == "independent" || mode == "parametric";
}
inline std::string declared_fitting_modes() {
    return "'single', 'joint', 'sequential', 'independent', 'parametric'";
}

// The SPELLING half of the scan-directory containment rule, mirroring crysta's
// `validate_sequential_data_dir`. edi never resolves `data_dir` against a filesystem
// itself (crysta's driver owns that, and owns the symlink check with it), so this side rejects
// the spellings that can be judged without one: empty, absolute, or carrying a `..` component.
// Refusing here means an escaping declaration never crosses the boundary at all.
inline void validate_sequential_data_dir(const std::string& data_dir, const std::string& where) {
    // ADR-0069: a scan's folder may lie anywhere, relative to the project or absolute; only an
    // empty declaration says nothing.
    if (data_dir.empty()) {
        throw std::invalid_argument("_sequential_fit.data_dir is empty" + where);
    }
}

// The top-level user object. calculate(tof_grid) runs the edi model through the crysta adapter and
// returns the calculated intensity on the supplied TOF grid (len == tof_grid.size()); the grid is
// the caller's argument (no measured data needed for a pure forward calculation).
// The s.u. rule of a project that states none: always two digits (`iucr_99`).
inline constexpr const char* kDefaultSuRule = "iucr_99";
// The rule a report and its CIF round by, whatever the project's own: IUCr recommendation 12 (`iucr_19`).
inline constexpr const char* kReportSuRule = "iucr_19";

// What a calculation does with a due background estimate (ADR-0040): run it first, as a calculation asked for does,
// or defer it, so the experiment calculates with its own points, as a save's recalculation does.
enum class DueEstimates { Run, Defer };

class Project : public detail::ProjectAnchor {
   public:
    // A default project holds ONE default structure and ONE default experiment, so the
    // programmatic single-block flow (`p.structure()...`, `calculate()`) works unchanged;
    // the loader replaces both vectors wholesale.
    Project()
        : structures(std::vector<ItemVec<Structure>::Ptr>{std::make_shared<Structure>()}),
          experiments(std::vector<ItemVec<BraggPdExperiment>::Ptr>{
              std::make_shared<BraggPdExperiment>()}) {}
    // The copying (Structure, BraggPdExperiment) constructor is RETIRED at every exposure
    // layer — native included, not just the Python
    // overload. Population goes through the collections; deleted, not removed,
    // so a reintroduction at any call site is a compile error naming this ruling.
    Project(Structure, BraggPdExperiment) = delete;

    // The reference-shaped forward calculation (diffraction-lib `Analysis.calculate`): NO
    // arguments — the model is the single source of truth. Iterates every experiment; per bank
    // the grid is the data node's engaged axis, the bank angle and window cutoff are the
    // experiment's own declared values, and the scattering lengths are the structure's
    // declared map (else the built-in table). Crysta calculates and publishes every bank at
    // once, and edi reads the published units through crysta's current-result path into each
    // experiment's computed `data` columns and `refln`, never returned alongside the model.
    // Every bank gets its results, or none does. Fails closed (std::invalid_argument -> Python
    // ValueError) on an experiment without a data node.
    void calculate(DueEstimates due = DueEstimates::Run);

    // The fit and undo POSTCONDITION: make the stored calculated pattern describe the model it
    // sits beside. Ordinarily `calculate()` at the current state. A model can legitimately have NO
    // calculable pattern (a converged fit can move the declared CW grid's corrected span out of
    // (0, 180) deg, which the forward path refuses by design), and then the stored pattern is
    // CLEARED rather than left holding a series describing a model that is gone: clearing is the
    // post-load state, so it makes no claim and every consumer already handles it, while keeping
    // the old series would be a stale pattern nothing marks stale and propagating would make a
    // CONVERGED fit raise after writing its values. Absorbs only the declared
    // std::invalid_argument "cannot be calculated" failure; anything else propagates.
    void refresh_calculated_pattern(DueEstimates due = DueEstimates::Run);

    // THE FIT-COMPLETION CONTRACT, binding on every `fit*` entry below. Completing a fit writes BOTH
    // halves of the model: the fitted values AND the stored calculated pattern beside them. Each fit
    // path refreshes `data->intensity_calc` for every experiment it fitted, through `calculate()`
    // above — the ordinary model-only forward path, run LAST so the pattern describes the model a
    // SAVE would serialise — so the stored pattern always equals a fresh calculate at the fitted
    // state and no consumer has to ask for it. The two halves always move together — nothing marks a
    // half-refreshed project stale, so a partial refresh would be worse than a stale one. A fit that
    // REFUSES (every boundary check throws before any write-back) writes neither. There is no
    // cancellation to rule on here: edi's fit entries take no cancel callback and pass none to
    // crysta, so no edi fit returns a cancelled result, and a fit stopped by an exception out of the
    // solve (a raising subscriber included) unwinds before
    // `detail::write_back` and writes neither half either. crysta owns its own rule for its own
    // callers' models, independently, and there a cancelled direct fit publishes its partial result
    // with both halves coherent; `edi.Analysis` is delegation only and owns neither.

    // Whole-fit refinement: delegate the entire LM loop to crysta's public minimizer
    // (crysta::fit_problem, ADR-0005) through the adapter, over the measured pattern (TOF
    // `grid`, `observed` intensity, `sigma`). The free set is the model's own bracket flags (each
    // Parameter.free), mirroring the crysta CLI `--free model`; the excluded regions mask the data
    // exactly as the CLI does, and the solver runs at the CLI defaults so the result is comparable
    // to the published path. The refined values + e.s.d.s are written back onto this project's model
    // Parameters and returned as a FitResultBase. Stateless: crysta objects are rebuilt per call (the
    // cached/incremental path is a later C09 slice; this method does not foreclose it). Fails closed
    // with std::invalid_argument (-> Python ValueError) on empty measured data or an unrefinable /
    // unresolvable model — never a partial or silent result (the model is written only after a
    // successful fit).
    // `on_iteration` is an OPTIONAL progress subscriber, called once per accepted
    // step. Passing none costs nothing: no subscriber means no host crossing at all (the internal
    // history collector runs either way — see FitResultBase::iterations_history).
    // `on_start` is an OPTIONAL one-shot preamble subscriber, fired exactly once after the
    // provider is built (so n_points_fitted/n_free/bank names are known) and after the pre-fit is
    // evaluated, BEFORE crysta::fit_problem — the seam a live surface prints its header + pre-fit
    // row from. This is a provider-building overload: it owns the single fire point. Passing none
    // costs nothing.
    FitResultBase fit(const std::vector<double>& grid, const std::vector<double>& observed,
                      const std::vector<double>& sigma, const IterationCallback& on_iteration = {},
                      const PreambleCallback& on_start = {},
                      const CancelCallback& should_cancel = {});

    // Joint multi-bank refinement: refine every loaded bank in ONE Levenberg-Marquardt problem,
    // delegating the whole loop to crysta's joint minimizer through the adapter. `patterns` carries
    // one measured pattern per entry of `experiments`, in that same order. The free set and its
    // column layout are crysta's own (one shared structural block followed by each bank's instrument
    // block); edi only marshals each Parameter's free flag, so the fit is comparable to the
    // published `crysta fit <project>` path.
    //
    // Results are keyed by edi-owned identity paths that name their bank —
    // `experiments[<bank>].sigma2`, `experiments[<bank>].background[3].intensity`,
    // `experiments[<bank>].abscor1` — while shared structural parameters keep their single
    // `structure....` path. Every engine label is translated BEFORE any write-back, so an unmapped
    // label leaves the model untouched; there is no bank-0 fallback anywhere. Fails closed with
    // std::invalid_argument (-> Python ValueError) on a pattern/bank count mismatch, an unusable
    // bank identity, empty or ragged data, a bank fully removed by its exclusions, or an
    // unrefinable model. Stateless: crysta objects are rebuilt per call, as Project::fit is.
    FitResultBase fit_joint(const std::vector<PdDataBase>& patterns,
                            const IterationCallback& on_iteration = {},
                            const PreambleCallback& on_start = {},
                            const CancelCallback& should_cancel = {});

    // The one-call forms: refine against the project's OWN embedded measured data, so a caller that
    // loaded a complete project performs no data assembly at all. Each is exactly the corresponding
    // overload above, sourced from `ExperimentBase::data` instead of an argument — same engine path,
    // same result. Fails closed with std::invalid_argument (-> Python ValueError) if a participating
    // bank carries no embedded data or is calculation-only — the residual guard for an entity
    // assembled by hand; a loaded fit-ready project cannot reach it by construction (the project's
    // own contents select calculate vs fit). The `on_start` overloads are pure delegators: they
    // source the embedded data and forward both callbacks to the provider-building overloads above,
    // which own the fire point.
    FitResultBase fit(const IterationCallback& on_iteration, const PreambleCallback& on_start = {},
                      const CancelCallback& should_cancel = {});
    FitResultBase fit_joint(const IterationCallback& on_iteration,
                            const PreambleCallback& on_start = {},
                            const CancelCallback& should_cancel = {});
    FitResultBase fit();
    FitResultBase fit_joint();

    // The sequential scan refinement — the ONE native entry point the `sequential` fitting mode
    // delegates to (the analysis facade routes exactly that mode here). The entire loop, the
    // carry-forward/resume state and the `analysis/results.csv` writer are crysta's
    // (`crysta::fit_project` on the converted project — criterion 6's one writer, literal); edi
    // converts the model across, hands over the declared `_sequential_fit.*` block and the
    // project directory, and translates the terminal result back. Fails closed with
    // std::invalid_argument (-> Python ValueError) when the fitting mode is not exactly
    // `sequential`, the project has no directory (never loaded or saved), or no scan block
    // is declared. The declared `_minimizer.*` conditions drive every inner fit, and crysta
    // records them per row in analysis/results-provenance.csv.
    // `on_start` is accepted for signature symmetry but never fired: the per-file preamble
    // belongs to the per-file fits inside crysta, and fabricating a whole-scan preamble would report numbers
    // no engine produced. The scan's own preamble is `on_scan_start`: a ScanPreamble carrying the walk total
    // and every already-committed resume ROW, fired once before the first file's fit; `on_file_complete`
    // fires once per file completed DURING this call, with the facts of its committed results.csv row. The
    // split is the seam's contract: prior rows arrive once, through the preamble, so a consumer that wants
    // scan-wide aggregates subscribes to it. `on_iteration` receives the scan-level renumbered records the
    // history collects — the FULL-verbosity diagnostic stream a surface suppresses by default — but ONLY
    // when this call delivered the ScanPreamble that anchors them: a caller subscribing on_iteration alone
    // gets what it always got (nothing), so review-1 F6's refusal of unanchored row streams still binds.
    FitResultBase fit_sequential(const IterationCallback& on_iteration = {},
                                    const PreambleCallback& on_start = {},
                                    const ScanStartCallback& on_scan_start = {},
                                    const FileCompleteCallback& on_file_complete = {},
                                    const CancelCallback& should_cancel = {},
                                    const FileFittedCallback& on_file_fitted = {});
    // The `independent` scan mode's native entry point, beside
    // `fit_sequential` — one named entry per declared scan mode, so a caller reaching for a
    // mode by name finds it instead of falling back to a single-bank refine. Same driver, same
    // refusals; the mode must be exactly `independent`.
    FitResultBase fit_independent(const IterationCallback& on_iteration = {},
                                     const PreambleCallback& on_start = {},
                                     const ScanStartCallback& on_scan_start = {},
                                     const FileCompleteCallback& on_file_complete = {},
                                     const CancelCallback& should_cancel = {},
                                     const FileFittedCallback& on_file_fitted = {});
    // The `parametric` scan mode's entry point (ADR-0116): the whole scan as one fit, the shared parameters one value
    // for every file. Same driver and refusals; the mode must be exactly `parametric`.
    FitResultBase fit_parametric(const IterationCallback& on_iteration = {},
                                 const PreambleCallback& on_start = {},
                                 const ScanStartCallback& on_scan_start = {},
                                 const FileCompleteCallback& on_file_complete = {},
                                 const CancelCallback& should_cancel = {},
                                 const FileFittedCallback& on_file_fitted = {},
                                 const ParametricIterateCallback& on_iterate = {});
    // The shared scan implementation both public scan entries delegate to AFTER each has
    // proved its own exact mode token. It is deliberately not bound to Python — making the
    // public entries aliases of one another is exactly what let an `independent` project
    // succeed through the explicitly sequential route.
    FitResultBase fit_scan(const IterationCallback& on_iteration = {},
                              const PreambleCallback& on_start = {},
                              const ScanStartCallback& on_scan_start = {},
                              const FileCompleteCallback& on_file_complete = {},
                              const CancelCallback& should_cancel = {},
                              const FileFittedCallback& on_file_fitted = {});
    // The header a series of joint fits of this project writes to analysis/results_experiments.csv, as crysta's
    // driver makes it from the project fit_scan hands it: the file is read against it.
    std::vector<std::string> series_experiments_header() const;

    // PLURAL storage — a collection holding one element is honest, and the in-repo
    // `experiments` precedent now has its structures half. The singular accessors below are the
    // documented first-element shortcuts: they fail closed on an empty collection, and — unlike
    // the retired bank-0 MIRROR COPY of `experiment` — they are views, so a write through the
    // singular reaches the collection.
    ItemVec<Structure> structures;      // Shared items, deep-copied with the project
    ItemVec<BraggPdExperiment> experiments;
    std::string fitting_mode;
    // `project.edi` `_su_format.rule`: how every value with a standard uncertainty is written,
    // `iucr_99` (always two digits, the default since the owner's record of 2026-10-24) or `iucr_19` (IUCr
    // recommendation 12), by crysta's rule.
    std::string su_rule = kDefaultSuRule;
    // `project.edi` `_structure_view`: how the Structure view shows every structure, one
    // set for the project, by item name; switching structures keeps it. A project saved before reads its first
    // structure's items once. Camera and zoom are per structure and never saved.
    detail::Written<std::map<std::string, std::string>> structure_view;
    // `reports/report.edi` `_report` (ADR-0036 §7): the report's settings, each absent until the file or the app
    // states it: whether Save report writes the HTML, the PDF and the CIF report, whether the HTML embeds its chart
    // libraries, and the groups the report leaves out (their keys separated by spaces; empty leaves out none). Its
    // `_report_file` rows: one per report Save report wrote.
    std::optional<bool> report_html, report_pdf, report_cif, report_html_offline;
    std::optional<std::string> report_excluded;
    ItemVec<ReportFile> report_files;
    // `analysis/analysis.edi` (ADR-0036 §7): the correlation chart's threshold (absent: the five most correlated
    // parameters) and the pattern chart's x axis (`native` or `d_spacing`; absent: native). effective_report_options
    // turns these and the settings above into a report's options.
    std::optional<double> correlation_threshold;
    std::optional<std::string> pattern_x_axis;
    // The Evolution chart's view settings (`_evolution_chart`, ADR-0017 §19), each absent until stated: whether it draws
    // the error bars (absent: drawn) and what its y range fits (`values` or `values_su`; absent: the values only).
    std::optional<bool> evolution_error_bars;
    std::optional<std::string> evolution_range;
    // A single-crystal fit's cutoff (`_refine_ls.threshold_sigma`, edi ADR-0050): only reflections with
    // F² > n su(F²) are fitted; absent, every one is.
    std::optional<double> refine_ls_threshold_sigma;
    // The directory this project was loaded from / last saved to:
    // `save()` writes here and fails closed when empty; load and save_as set it.
    std::string path;
    // Where a scan's `_sequential_fit.data_dir` resolves; empty = `path`. The CLI's --dry
    // points `path` at a scratch directory (what a fit writes) and this at the loaded project,
    // so scan data are read in place and never copied. Forwarded to crysta's
    // Project::scan_data_root; never persisted.
    std::string scan_data_root;
    // The experiment the single fitting mode fits in a project of several: the app's shown one, which is refused when it
    // has no measured data. Empty, or a name no experiment has, is the first with measured data. Never persisted.
    std::string single_fit_experiment;
    // The scan dataset whose measured pattern a single fit is about to fit, or fitted while its values stand here
    // unrounded, by file name; empty for the project's own data. The app sets it as each fit starts, and the fit's
    // record carries it. Never persisted by itself.
    std::string fitted_dataset;
    // Whether the values shown are a fitted scan dataset's, not the ones the fit record is of, and whether that fit
    // ended not physical: Edit::scan_view and series_view put both with the values, and an exported curve or structure
    // asks them. A fit of the project's own values takes them back. Never persisted.
    bool shown_dataset = false;
    bool shown_not_physical = false;
    // Which project crysta's messages are of: each opened project has a number of its own and its copies share it, so
    // a message is printed once for each project. Never persisted.
    std::uint64_t message_scope = next_message_scope();
    // ADR-0130: the verified cache folder of a linked scan's files, set by prepare_scan; the scan's crysta
    // configuration reads its data there (scan_runtime_config) while `_sequential_fit.data_dir` keeps the saved
    // folder. Empty until the scan's data has been prepared. Never persisted.
    std::string linked_scan_folder;
    // A linked scan prepared on demand (scan_demand.hpp): its checked file list and the files made local so far in
    // linked_scan_folder, shared by every copy of the project. Null when the whole folder was prepared. Never persisted.
    std::shared_ptr<ScanDemand> linked_scan_demand;
    // ADR-0130: the verified file in the data cache that an HDF5 series linked from the collection or a web address
    // reads, set once its file is fetched and checked against the link's digest. Empty for a local series and until
    // the file is here. Never persisted.
    std::string linked_series_file;
    // The registration a linked_series_file read block by block is served by (nexus::serving_id), which every read
    // of it for this project keeps to, so another project serving the same cache path never answers it. 0 for a
    // file read whole. Never persisted.
    std::uint64_t linked_series_serving = 0;
    // What keeps that registration serving while this project lives, for an interface that holds nothing else for
    // it (Python): it goes with the project, so a closed project serves nothing. Never persisted.
    std::shared_ptr<const void> linked_series_hold;
    // What keeps the views linked_scan_folder and linked_series_file name (online::VerifiedView): a copy of the
    // project carries them, so a fit or reader working on one keeps its files whatever upkeep runs meanwhile. Never
    // persisted.
    std::shared_ptr<const void> linked_scan_folder_hold;
    std::shared_ptr<const void> linked_series_file_hold;
    // The .zip a project opened from an archive works for (edi ADR-0052): Python's `save()` writes `path` (the
    // unpacked folder) and then rewrites this archive from it; empty for a project in a folder. Never persisted.
    std::string archive;
    // The constraints between displacement values of two kinds that Python has been told of, as crysta says each, so
    // that one is told once (ADR-0024). Never persisted.
    std::vector<std::string> told_mixed_displacements;
    // diffraction-lib `Project.metadata` / `Project.name`: plain data, mirrored on crysta.
    // `load_project` and the binding's `save_as` keep metadata.path in step.
    ProjectMetadata metadata;
    // The analysis block's declared `_minimizer.max_iterations`. 0 = not declared -> the
    // historical 50-iteration cap. Honored by fit()/fit_joint(); the
    int minimizer_max_iterations = 0;
    // The declared `_minimizer.chi_square_tolerance` (the LM relative chi-square stop).
    // 0 = not declared -> crysta's default. Honored by every fit path, like the bound above.
    double minimizer_chi_square_tolerance = 0.0;
    // The declared stop rule, `chi_square_change` or `shift_su` (empty = not declared -> the χ² change), and the
    // Shift/s.u. value (0 = not declared -> crysta's default, 0.1).
    std::string minimizer_stop_rules;
    double minimizer_shift_tolerance = 0.0;
    // Whether a fit tries free magnetic moments at exactly zero: `try_exact_zero` or `keep_free` (empty = not
    // declared -> keep_free).
    std::string minimizer_moments_near_zero;
    // The declared `_minimizer.type`, kept as written so a save round-trips it — an empty value
    // included (absent = not declared; a save does not add it). Only `crysta` is supported: any
    // other value warns at load and the fit runs with crysta.
    std::optional<std::string> minimizer_type;
    // The selected descent-flow registry id — MODEL STATE, like the iteration bound above,
    // never a fit-call argument (only genuine call-time options cross the fit seam, and a
    // strategy selection is a declared property of the analysis). Empty = no selection -> the
    // historical default path, byte-identical by construction. Validated fail-closed against
    // the linked crysta registry (descent_ids() below) at the surface setter, at load AND
    // before any fit work. Declared in analysis.edi as `_minimizer.descent`, loaded and saved
    // (written iff selected), and run by every fit path — single, joint and sequential.
    std::string descent;
    // The declared `_sequential_fit.*` block (see SequentialFitConfig above) — model state
    // like `fitting_mode`, consumed by fit_sequential's native delegation and round-tripped
    // by the delegated save.
    SequentialFitConfig sequential_fit;
    // The declared parameter aliases and constraints (analysis.edi `_alias`, `_constraint`).
    ItemVec<ParameterAlias> aliases;
    ItemVec<ParameterConstraint> constraints;
    // ADR-0087: the experiment sets and their members (analysis.edi `_experiment_set`,
    // `_experiment_set_member`).
    ItemVec<ExperimentSet> experiment_sets;
    ItemVec<ExperimentSetMember> experiment_set_members;
    // ADR-0134: which experiment each dataset (experiment block) belongs to: the file of several data_ blocks it was
    // read from, `experiments/<experiment>.edi`. A block no row names is an experiment of its own, one block in its file.
    ItemVec<ExperimentDataset> experiment_datasets;
    // The last fit's result (`_fit_result`; see FitResultRecord).
    FitResultRecord fit_result;
    // ADR-0018: the row of this object's non-loop categories.
    detail::CategoryRow table_row;

    Structure& structure() {
        if (structures.empty()) {
            throw std::invalid_argument("edi Project: no structure (structures is empty)");
        }
        if (structures.size() > 1) {  // several phases are never read as the first one
            throw std::invalid_argument("edi Project: the project holds " + std::to_string(structures.size()) +
                                        " structures; name one through structures");
        }
        return *structures.front();
    }
    const Structure& structure() const {
        if (structures.empty()) {
            throw std::invalid_argument("edi Project: no structure (structures is empty)");
        }
        if (structures.size() > 1) {  // several phases are never read as the first one
            throw std::invalid_argument("edi Project: the project holds " + std::to_string(structures.size()) +
                                        " structures; name one through structures");
        }
        return *structures.front();
    }
    BraggPdExperiment& experiment() {
        if (experiments.empty()) {
            throw std::invalid_argument("edi Project: no experiment (experiments is empty)");
        }
        return *experiments.front();
    }
    const BraggPdExperiment& experiment() const {
        if (experiments.empty()) {
            throw std::invalid_argument("edi Project: no experiment (experiments is empty)");
        }
        return *experiments.front();
    }

    // Every structure's parameters, then every experiment's (diffraction-lib
    // `Project.parameters` / `Project.free_parameters`).
    std::vector<Parameter*> parameters();
    std::vector<Parameter*> free_parameters();
    // Whether a fit has anything to vary: a free parameter other than an extracted intensity. Le Bail and Pawley
    // intensities follow a fit and never make one, so the rule is the same for every calculation method (edi ADR-0114).
    bool anything_to_fit();
    // A structure no enabled link reads appears nowhere but the Structures and Linked structures tables, once the
    // project has an experiment: the parameters views leave out its parameters and each disabled link's scale and
    // texture, as the fit does. One rule for every view; files keep them all.
    bool structure_hidden(const std::string& name) const;
    std::vector<const Parameter*> hidden_parameters();

    // An admitted edit through an editor transaction. The app's one write door
    // (ProjectEditor::apply) calls it after every change it runs, so every GUI edit — any field,
    // equal value or not — stales every bank's computed categories until the recalculation the
    // editor then queues. Python writes renew the written object's own identity
    // instead (per-object precision).
    void note_edit() noexcept { edits_.renew(); }

    // A held experiment's value read reaches calculate() through its collection's link to this project
    // (ExperimentBase::ensure_computed). The links hold from construction and every assignment (edi
    // ADR-0024), so this only sets them again; it stays for the callers that ask for it.
    void adopt_experiments() noexcept { link_rows(); }

   private:
    // The original editor door records its exact before/after identity in its
    // owner-local applied receipt before observable publication.
    friend class LivePreview;
    // ADR-0020 §1: the transaction reads and compares the editor record.
    friend WorkStamps work_stamps(const Project& live);
    friend WorkStamps work_stamps(const Project& live, std::size_t construction_bytes);
    friend bool unchanged_since(const Project& live, const WorkStamps& stamps);
    friend PublishOutcome publish(Project& live, CalculationResult&& result);
    // calculate()'s body: converts, calculates and publishes every bank, or throws first.
    void publish_calculation(DueEstimates due);
    detail::EditLog edits_;
    // edi ADR-0024: every collection of the project, and every collection inside its structures and
    // experiments, holds the project's record. ProjectTail calls it after a build or an assignment.
    friend class detail::ProjectTail;
    void link_rows() noexcept {
        const std::shared_ptr<const detail::ProjectLink> own = link();
        for (detail::KeyedBase* collection : std::initializer_list<detail::KeyedBase*>{
                 &structures, &experiments, &aliases, &constraints}) {
            collection->host_link_ = own;
        }
        for (const auto& structure_item : structures) {
            detail::link_nested(*structure_item, own);
        }
        for (const auto& experiment_item : experiments) {
            detail::link_nested(*experiment_item, own);
        }
    }
    detail::ProjectTail tail_;  // the last member: see detail::ProjectTail
};

namespace detail {

inline void ProjectAnchor::open() {
    link_ = std::make_shared<ProjectLink>();
    link_->project = static_cast<Project*>(this);
    outer_ = project_being_built;
    project_being_built = link_->project;
}

inline ProjectAnchor::~ProjectAnchor() {
    if (project_being_built == link_->project) {  // a build that failed before its last member
        project_being_built = outer_;
    }
    link_->project = nullptr;
}

inline void ProjectTail::close() noexcept {
    owner_ = project_being_built;
    if (owner_ != nullptr) {
        project_being_built = static_cast<ProjectAnchor*>(owner_)->outer_;
        relink();
    }
}

inline void ProjectTail::relink() const noexcept {
    if (owner_ != nullptr) {
        owner_->link_rows();
    }
}

inline void link_nested(Structure& structure, const std::shared_ptr<const ProjectLink>& link) noexcept {
    static_cast<KeyedBase&>(structure.atom_sites).host_link_ = link;
    static_cast<KeyedBase&>(structure.atom_site_aniso).host_link_ = link;
    static_cast<KeyedBase&>(structure.atom_site_moment).host_link_ = link;
    static_cast<KeyedBase&>(structure.magnetic_form_factors).host_link_ = link;
    static_cast<KeyedBase&>(structure.mode_amplitudes).host_link_ = link;
}

inline void link_nested(ExperimentBase& experiment, const std::shared_ptr<const ProjectLink>& link) noexcept {
    for (KeyedBase* collection : std::initializer_list<KeyedBase*>{
             &experiment.background, &experiment.background_terms, &experiment.preferred_orientation,
             &experiment.sample_broadening, &experiment.microstructure_shape, &experiment.size_coefficients, &experiment.strain_coefficients,
             &experiment.linked_structures}) {
        collection->host_link_ = link;
    }
}

// ADR-0034 I11: a rename gives each names object holding a renamed parameter one renamed copy, which every table that
// held the old one then holds; values and pair order stay. A file's read rows get renamed copies. `renamed` maps a
// name to its new spelling, or to nothing.
template <typename Renamed>
void rename_scan_results(FitResultRecord& record, const Renamed& renamed) {
    std::map<const std::vector<std::string>*, std::shared_ptr<const std::vector<std::string>>> copies;
    std::map<std::string, std::shared_ptr<const ScanFileResult>> next = record.scan_results;
    bool changed = false;
    for (auto& [file, result] : next) {
        if (!result) {
            continue;
        }
        std::shared_ptr<ScanFileResult> bundle;
        if (result->correlations && result->correlations->names) {
            const auto& names = result->correlations->names;
            auto [at, added] = copies.emplace(names.get(), nullptr);
            if (added) {
                std::vector<std::string> spelled = *names;
                bool any = false;
                for (std::string& name : spelled) {
                    if (std::optional<std::string> to = renamed(name)) {
                        name = std::move(*to);
                        any = true;
                    }
                }
                at->second = any ? std::make_shared<const std::vector<std::string>>(std::move(spelled)) : nullptr;
            }
            if (at->second) {
                auto table = std::make_shared<CorrelationTable>(*result->correlations);
                table->names = at->second;
                bundle = std::make_shared<ScanFileResult>(*result);
                bundle->correlations = std::move(table);
            }
        }
        // Rows read with the file follow the rename as the saved loop's rows do: a renamed copy of each row it changes.
        for (std::size_t index = 0; index < result->read_rows.size(); ++index) {
            const FitParameterCorrelation& row = *result->read_rows[index];
            std::optional<std::string> i = renamed(row.parameter_unique_name_i.value());
            std::optional<std::string> j = renamed(row.parameter_unique_name_j.value());
            if (!i && !j) {
                continue;
            }
            auto copy = std::make_shared<FitParameterCorrelation>(row);
            if (i) copy->parameter_unique_name_i = std::move(*i);
            if (j) copy->parameter_unique_name_j = std::move(*j);
            if (!bundle) {
                bundle = std::make_shared<ScanFileResult>(*result);
            }
            bundle->read_rows[index] = std::move(copy);
        }
        if (bundle) {
            result = std::move(bundle);
            changed = true;
        }
    }
    if (changed) {
        record.scan_results = std::move(next);
    }
}

// The one place that lists where the project keeps parameter names.
template <typename Renamed>
void follow_parameter_renames(Project& project, const Renamed& renamed) {
    const auto follow = [&renamed](auto& name) {
        if (std::optional<std::string> next = renamed(name.value())) name = std::move(*next);
    };
    // A name that keys its row: a row already under a new spelling is left from a parameter that
    // is gone, so it goes.
    const auto follow_keys = [&renamed, &follow]<typename Row>(ItemVec<Row>& rows) {
        std::set<std::string> taken;
        for (const auto& row : rows) {
            if (auto next = renamed(KeyTraits<Row>::key(*row).value()))
                taken.insert(std::move(*next));
        }
        if (taken.empty()) return;
        for (std::size_t i = rows.size(); i-- > 0;) {
            const std::string& name = KeyTraits<Row>::key(*rows[i]).value();
            if (taken.contains(name) && !renamed(name)) rows.erase_at(i);
        }
        for (const auto& row : rows) follow(KeyTraits<Row>::key(*row));
    };
    for (const auto& alias : project.aliases) follow(alias->parameter_unique_name);
    follow_keys(project.sequential_fit.shared);
    for (const auto& start : project.sequential_fit.starts) follow(start->parameter_unique_name);
    for (const auto& rule : project.sequential_fit.extract) follow(rule->target);
    for (const auto& pair : project.fit_result.correlations) {
        follow(pair->parameter_unique_name_i);
        follow(pair->parameter_unique_name_j);
    }
    follow_keys(project.fit_result.members);
    for (auto* names : {&project.fit_result.rank_undetermined, &project.fit_result.shown_fitted_names}) {
        for (std::string& name : *names) {
            if (std::optional<std::string> next = renamed(name)) name = std::move(*next);
        }
    }
    for (auto& [name, position] : project.fit_result.rank_without_data) {
        if (std::optional<std::string> next = renamed(name)) name = std::move(*next);
    }
    rename_scan_results(project.fit_result, renamed);
}

// A background row's parameter is named by the row's id (`<experiment>.background.<id>.intensity`,
// or `.coef` for a polynomial or Chebyshev term), so a rename of the row renames it.
inline std::string background_parameter_name(const ExperimentBase& experiment, const std::string& id, bool term = false) {
    return datablock_key(experiment.name.value(), "experiment") + ".background." + id + (term ? ".coef" : ".intensity");
}
inline void follow_background_aliases(Project& project, const ItemKey& key, const std::string& next) {
    for (const auto& experiment : project.experiments) {
        const char* field = nullptr;
        for (const auto& point : experiment->background) {
            if (&point->id == &key) field = ".intensity";
        }
        for (const auto& term : experiment->background_terms) {
            if (&term->id == &key) field = ".coef";
        }
        if (field == nullptr) continue;
        const auto from = background_parameter_name(*experiment, key.value(), std::string_view(field) == ".coef");
        const auto to = background_parameter_name(*experiment, next, std::string_view(field) == ".coef");
        if (from == to) return;
        follow_parameter_renames(project, [&](const std::string& name) {
            return name == from ? std::optional<std::string>(to) : std::nullopt;
        });
        return;
    }
}

// The magnetic structures whose parent record was made from `parent`, each with its record naming the site `from` as `to`.
std::vector<std::pair<Structure*, std::string>> parent_records_with_renamed_site(const Project& project, const Structure& parent,
                                                                                 const std::string& from, const std::string& to);

inline void follow_site_references(Project* project, Structure* structure, const std::string& from, const std::string& to) {
    std::vector<std::pair<Structure*, std::string>> parent_records;
    if (project != nullptr && structure != nullptr && from != to)
        parent_records = parent_records_with_renamed_site(*project, *structure, from, to);
    // Refused before any reference changes.
    follow_site_rename(structure, from, to);
    for (auto& [child, record] : parent_records)
        child->magnetic.modify([&](MagneticDescription& magnetic) { magnetic.parent.reference_structure = std::move(record); });
    if (project != nullptr && structure != nullptr && from != to) {
        const auto block = datablock_key(structure->name.value(), "structure") + ".";
        const auto renamed_site = [&](const std::string& name) -> std::optional<std::string> {
            for (const char* category : {"atom_site.", "atom_site_aniso.", "atom_site_moment."}) {
                std::string root = block;
                root.append(category).append(from).append(".");
                if (name.starts_with(root)) {
                    const std::string field = name.substr(root.size());
                    if (field.find('.') == std::string::npos) {
                        std::string renamed = block;
                        renamed.append(category).append(to).append(".").append(field);
                        return renamed;
                    }
                }
            }
            return std::nullopt;
        };
        follow_parameter_renames(*project, renamed_site);
    }
}

// A structure's or an experiment's parameters are named `<datablock>.<category>...` wherever the
// project names one. A rename of the datablock rewrites each name of one of its parameters, whole,
// so the project saves and reopens under the new name. A structure and an experiment may share a
// name, and a structure may be named as a category is: a prefix would take the other's parameters
// too. A correlation may name a parameter the project no longer has; it follows by its place in
// the address (ParameterRenames).
inline std::optional<std::string> ParameterRenames::operator()(const std::string& name) const {
    // A public name first: a single structure named `structure` spells a cell field's public name and its
    // `_fit_parameter.id` alike, and only the public one follows the rename.
    if (const auto found = unique.find(name); found != unique.end()) {
        return found->second;
    }
    if (current_unique.contains(name)) {
        return std::nullopt;
    }
    if (const auto found = compact.find(name); found != compact.end()) {
        return found->second;
    }
    if (current_compact.contains(name)) {
        return std::nullopt;
    }
    const auto dot = name.find('.');
    if (dot == std::string::npos || from.empty()) {
        return std::nullopt;
    }
    const std::string block = name.substr(0, dot);
    const std::string rest = name.substr(dot + 1);
    const auto end = rest.find('.');
    if (end == std::string::npos) {
        return std::nullopt;
    }
    const std::string category = rest.substr(0, end);
    static const std::set<std::string> structure_categories{"cell", "atom_site", "atom_site_aniso",
                                                            "atom_site_moment", "magnetic_form_factor"};
    static const std::set<std::string> experiment_categories{
        "peak_profile", "instrument_profile", "instrument", "absorption", "surface_roughness", "background", "linked_structure", "preferred_orientation"};
    if (block == from && (structure ? structure_categories : experiment_categories).contains(category)) {
        return to + "." + rest;
    }
    if (structure && (category == "linked_structure" || category == "preferred_orientation")) {
        const std::string named = rest.substr(end + 1);  // <structure>.<field>
        const auto field = named.find('.');
        if (field != std::string::npos && named.substr(0, field) == from &&
            named.find('.', field + 1) == std::string::npos) {
            return block + "." + category + "." + to + named.substr(field);
        }
    }
    return std::nullopt;
}

// Writes the new name of a structure or an experiment into the rows that hold the old one, or into
// none.
inline void write_new_name(const std::vector<ItemKey*>& keys,
                           const std::vector<detail::WrittenText*>& texts, const std::string& to) {
    for (ItemKey* key : keys) {  // every one is admitted before any is written
        if (key->owner() != nullptr) {
            key->owner()->admit_rename(*key, to);
        }
    }
    for (ItemKey* key : keys) {
        *key = to;
    }
    for (detail::WrittenText* text : texts) {
        *text = to;
    }
}

inline void rename_structure_links(Project& project, const std::string& from, const std::string& to) {
    const std::string named = KeyTraits<Structure>::canonical(from);
    if (named == KeyTraits<Structure>::canonical(to)) {
        return;
    }
    std::vector<ItemKey*> keys;
    for (const auto& experiment : project.experiments) {
        for (const auto& link : experiment->linked_structures) {
            if (KeyTraits<Structure>::canonical(link->structure_id.value()) == named) {
                keys.push_back(&link->structure_id);
            }
        }
        for (const auto& row : experiment->preferred_orientation) {
            if (KeyTraits<Structure>::canonical(row->structure_id.value()) == named) {
                keys.push_back(&row->structure_id);
            }
        }
        for (const auto& row : experiment->sample_broadening) {
            if (KeyTraits<Structure>::canonical(row->structure_id.value()) == named) {
                keys.push_back(&row->structure_id);
            }
        }
        for (const auto& row : experiment->microstructure_shape) {
            if (KeyTraits<Structure>::canonical(row->structure_id.value()) == named) {
                keys.push_back(&row->structure_id);
            }
        }
    }
    // The rows whose structure is a plain text, not their key.
    std::vector<detail::WrittenText*> rows;
    const auto note = [&rows, &named](auto& row) {
        if (KeyTraits<Structure>::canonical(row.structure_id.value()) == named) {
            rows.push_back(&row.structure_id);
        }
    };
    for (const auto& experiment : project.experiments) {
        for (const auto& row : experiment->size_coefficients) note(*row);
        for (const auto& row : experiment->strain_coefficients) note(*row);
        for (const auto& row : experiment->extracted_intensities) note(*row);
        for (const auto& row : experiment->special_reflections) note(*row);
        // Undoing the fit puts these back.
        if (auto& kept = experiment->extracted_intensities_before_fit) {
            for (auto& row : *kept) note(row);
        }
    }
    write_new_name(keys, rows, to);
}

// Refuses the experiment name `to` when a row left from an experiment that is gone still holds it.
// A left Shared or fitted name is replaced instead, since it only names a parameter. These rows
// say which files and which set an experiment has, and the renamed one would silently take them
// over.
inline void refuse_left_experiment_rows(const Project& project, const std::string& from,
                                        const std::string& to) {
    const std::string wanted = KeyTraits<BraggPdExperiment>::canonical(to);
    if (KeyTraits<BraggPdExperiment>::canonical(from) == wanted) return;
    const auto check = [&](const auto& rows, const char* place, const char* remedy) {
        for (const auto& row : rows) {
            using Row = std::remove_cvref_t<decltype(*row)>;
            const std::string& held = KeyTraits<Row>::key(*row).value();
            if (KeyTraits<BraggPdExperiment>::canonical(held) != wanted) continue;
            throw std::invalid_argument("experiment '" + printable_id(from) +
                                        "' cannot be renamed to '" + printable_id(to) +
                                        "': the project has no experiment of that name, but a row "
                                        "left from one is still in " +
                                        place + ". Choose another name, or " + remedy);
        }
    };
    const char* const edit = "delete that row in analysis/analysis.edi and open the project again";
    check(project.sequential_fit.experiments,
          "the list of the scan's files (_sequential_fit_experiment)", edit);
    check(project.experiment_set_members,
          "the list of the experiment sets' members (_experiment_set_member)", edit);
    check(project.experiment_datasets, "the list of datasets that share an experiment file",
          "save the project and open it again, which drops that row");
}

inline void rename_experiment_rows(Project& project, const std::string& from,
                                   const std::string& to) {
    refuse_left_experiment_rows(project, from, to);
    const std::string named = KeyTraits<BraggPdExperiment>::canonical(from);
    std::vector<ItemKey*> keys;
    std::vector<detail::WrittenText*> texts;
    const auto note = [&named](auto& name, auto& found) {
        if (KeyTraits<BraggPdExperiment>::canonical(name.value()) == named) {
            found.push_back(&name);
        }
    };
    for (const auto& row : project.sequential_fit.experiments) note(row->experiment_id, keys);
    for (const auto& member : project.experiment_set_members) note(member->experiment_id, keys);
    for (const auto& member : project.experiment_datasets) note(member->dataset_id, keys);
    for (const auto& set : project.experiment_sets) note(set->template_experiment_id, texts);
    write_new_name(keys, texts, to);
    if (project.single_fit_experiment == from) project.single_fit_experiment = to;
}

}  // namespace detail

// ADR-0018: the schema of every non-loop category. Each names the category on file, the members
// that hold its columns, in column order, and the file item of each (an empty entry is a column
// no file item carries). A non-loop category is a table of one row, whose cells stand in its
// `Owner`; `OneRow<Category>` is its table view. A parameter block is a column per parameter.
// tools/checks/category_census.py reads these declarations.

// The structure datablock.
struct CellCategory {
    using Owner = Cell;
    static constexpr const char* name = "_cell";
    static constexpr std::array legacy{"_edi_cell"};
    static constexpr auto columns = std::tuple{&Cell::length_a, &Cell::length_b, &Cell::length_c, &Cell::angle_alpha, &Cell::angle_beta, &Cell::angle_gamma};
    static constexpr std::array items{"length_a", "length_b", "length_c", "angle_alpha", "angle_beta", "angle_gamma"};
};
static_assert(detail::one_entry_per_column(CellCategory::columns, CellCategory::items));

struct SpaceGroupCategory {
    using Owner = SpaceGroup;
    static constexpr const char* name = "_space_group";
    static constexpr auto columns = std::tuple{&SpaceGroup::name_h_m, &SpaceGroup::coord_system_code, &SpaceGroup::it_number};
    static constexpr std::array items{"name_h_m", "coord_system_code", "it_number"};
};
static_assert(detail::one_entry_per_column(SpaceGroupCategory::columns, SpaceGroupCategory::items));

struct GeomCategory {
    using Owner = Geom;
    static constexpr const char* name = "_geom";
    static constexpr auto columns = std::tuple{&Geom::min_bond_distance_cutoff, &Geom::bond_distance_inc};
    static constexpr std::array items{"min_bond_distance_cutoff", "bond_distance_inc"};
};
static_assert(detail::one_entry_per_column(GeomCategory::columns, GeomCategory::items));

struct GeomBondRuleCategory {
    static constexpr const char* name = "_geom_bond_rule";
    static constexpr auto columns = std::tuple{&Geom::bond_rules};
    static constexpr std::array items{"element_1 element_2 min_distance max_distance enabled"};
};
static_assert(detail::one_entry_per_column(GeomBondRuleCategory::columns, GeomBondRuleCategory::items));

// How the structure's intensities are calculated (edi ADR-0114). Its CIF name is `_edi_structure`, which a `.edi`
// block may use too.
struct StructureCategory {
    using Owner = Structure;
    static constexpr const char* name = "_structure";
    static constexpr auto columns = std::tuple{&Structure::calc_method, &Structure::mode_families};
    static constexpr std::array items{"calc_method", "mode_families"};
    static constexpr std::array legacy{"_edi_structure"};
};
static_assert(detail::one_entry_per_column(StructureCategory::columns, StructureCategory::items));

struct CrystalIdentityCategory {
    using Owner = Structure;
    static constexpr const char* name = "_edi_crystal_identity";
    static constexpr auto columns = std::tuple{&Structure::preserve_crystal_identity};
    static constexpr std::array items{"preserve"};
};
static_assert(detail::one_entry_per_column(CrystalIdentityCategory::columns, CrystalIdentityCategory::items));

// The experiment datablock.
struct ExperimentTypeCategory {
    using Owner = ExperimentType;
    static constexpr const char* name = "_experiment_type";
    static constexpr auto columns = std::tuple{&ExperimentType::sample_form, &ExperimentType::beam_mode, &ExperimentType::radiation_probe, &ExperimentType::scattering_type, &ExperimentType::dimensionality, &ExperimentType::polarisation};
    static constexpr std::array items{"sample_form", "beam_mode", "radiation_probe", "scattering_type", "dimensionality", "polarisation"};
    static constexpr std::array legacy{"_easydiffraction_experiment_type", "_expt_type"};
};
static_assert(detail::one_entry_per_column(ExperimentTypeCategory::columns, ExperimentTypeCategory::items));

struct ScatteringSourceCategory {
    using Owner = ExperimentBase;
    static constexpr const char* name = "_scattering_source";
    static constexpr auto columns = std::tuple{&ExperimentBase::xray_form_factor, &ExperimentBase::xray_dispersion, &ExperimentBase::neutron_scattering_length};
    static constexpr std::array items{"xray_form_factor", "xray_dispersion", "neutron_scattering_length"};
};
static_assert(detail::one_entry_per_column(ScatteringSourceCategory::columns, ScatteringSourceCategory::items));

struct PeakProfileCategory {
    using Owner = PeakBase;
    static constexpr const char* name = "_peak_profile";
    static constexpr auto columns = std::tuple{&PeakBase::type,
        &PeakBase::cutoff_fwhm,
        &PeakBase::mixing_eta_0,
        &PeakBase::mixing_eta_1,
        &PeakBase::width_model};
    static constexpr std::array items{"function", "cutoff_widths", "mixing_eta_0", "mixing_eta_1", "width_model"};
};
static_assert(detail::one_entry_per_column(PeakProfileCategory::columns, PeakProfileCategory::items));

struct InstrumentProfileCategory {
    using Owner = PeakBase;
    static constexpr const char* name = "_instrument_profile";
    static constexpr auto columns = std::tuple{&PeakBase::rise_alpha_0,
        &PeakBase::rise_alpha_1,
        &PeakBase::decay_beta_0,
        &PeakBase::decay_beta_1,
        &PeakBase::storage_kappa,
        &PeakBase::broad_gauss_sigma_0,
        &PeakBase::broad_gauss_sigma_1,
        &PeakBase::broad_gauss_sigma_2,
        &PeakBase::broad_lorentz_gamma_0,
        &PeakBase::broad_lorentz_gamma_1,
        &PeakBase::broad_lorentz_gamma_2,
        &PeakBase::broad_gauss_u,
        &PeakBase::broad_gauss_v,
        &PeakBase::broad_gauss_w,
        &PeakBase::broad_lorentz_x,
        &PeakBase::broad_lorentz_y,
        &PeakBase::broad_lorentz_z,
        &PeakBase::asym_fcj_1,
        &PeakBase::asym_fcj_2,
        &PeakBase::asym_beba_a0,
        &PeakBase::asym_beba_b0,
        &PeakBase::asym_beba_a1,
        &PeakBase::asym_beba_b1,
        &PeakBase::asym_beba_limit,
        &PeakBase::resolution_kind,
        &PeakBase::gauss_law,
        &PeakBase::lorentz_law,
        &PeakBase::rise_time_epithermal_0,
        &PeakBase::decay_time_epithermal_0,
        &PeakBase::rise_time_epithermal_1,
        &PeakBase::decay_time_epithermal_1,
        &PeakBase::rise_time_thermal_0,
        &PeakBase::decay_time_thermal_0,
        &PeakBase::rise_time_thermal_1,
        &PeakBase::decay_time_thermal_1};
    static constexpr std::array items{"rise_alpha_0", "rise_alpha_1", "decay_beta_0", "decay_beta_1", "storage_kappa", "broad_gauss_sigma_0", "broad_gauss_sigma_1", "broad_gauss_sigma_2", "broad_lorentz_gamma_0", "broad_lorentz_gamma_1", "broad_lorentz_gamma_2", "broad_gauss_u", "broad_gauss_v", "broad_gauss_w", "broad_lorentz_x", "broad_lorentz_y", "broad_lorentz_z", "asym_fcj_sl", "asym_fcj_dl", "asym_bb_a0", "asym_bb_b0", "asym_bb_a1", "asym_bb_b1", "asym_bb_limit", "kind", "broad_gauss_law", "broad_lorentz_law", "rise_time_epithermal_0", "decay_time_epithermal_0", "rise_time_epithermal_1", "decay_time_epithermal_1", "rise_time_thermal_0", "decay_time_thermal_0", "rise_time_thermal_1", "decay_time_thermal_1"};
    static constexpr std::array legacy{"_easydiffraction_peak", "_peak", "_edi_instrument_profile"};
};
static_assert(detail::one_entry_per_column(InstrumentProfileCategory::columns, InstrumentProfileCategory::items));

struct InstrumentCategory {
    using Owner = InstrumentBase;
    static constexpr const char* name = "_instrument";
    static constexpr auto columns = std::tuple{&InstrumentBase::calib_d_to_tof_offset, &InstrumentBase::calib_d_to_tof_linear, &InstrumentBase::calib_d_to_tof_quadratic, &InstrumentBase::calib_d_to_tof_reciprocal, &InstrumentBase::setup_twotheta_bank, &InstrumentBase::setup_wavelength, &InstrumentBase::calib_twotheta_offset, &InstrumentBase::calib_sample_displacement, &InstrumentBase::calib_sample_transparency, &InstrumentBase::setup_polarization_coefficient, &InstrumentBase::setup_monochromator_twotheta, &InstrumentBase::setup_wavelength_2, &InstrumentBase::setup_wavelength_2_to_1_ratio, &InstrumentBase::name, &InstrumentBase::facility, &InstrumentBase::calib_d_to_tof_law, &InstrumentBase::calib_d_to_tof_thermal_offset, &InstrumentBase::calib_d_to_tof_thermal_linear, &InstrumentBase::calib_d_to_tof_thermal_reciprocal, &InstrumentBase::calib_crossover_position, &InstrumentBase::calib_crossover_width};
    static constexpr std::array items{"calib_d_to_tof_offset", "calib_d_to_tof_linear", "calib_d_to_tof_quadratic", "calib_d_to_tof_reciprocal", "setup_twotheta_bank", "setup_wavelength", "calib_twotheta_offset", "calib_sample_displacement", "calib_sample_transparency", "setup_polarization_coefficient", "setup_monochromator_twotheta", "setup_wavelength_2", "setup_wavelength_2_to_1_ratio", "name", "facility", "calib_d_to_tof_law", "calib_d_to_tof_thermal_offset", "calib_d_to_tof_thermal_linear", "calib_d_to_tof_thermal_reciprocal", "calib_crossover_position", "calib_crossover_width"};
    static constexpr std::array legacy{"_instr", "_diffrn_radiation_wavelength", "_pd_calib"};
};
static_assert(detail::one_entry_per_column(InstrumentCategory::columns, InstrumentCategory::items));

// ADR-0129: the project's corrections to an instrument file, each a column of its owner's block.
struct PeakCorrectionCategory {
    using Owner = PeakBase;
    static constexpr const char* name = "_peak_correction";
    static constexpr auto columns = std::tuple{&PeakBase::correction_rise_alpha_0, &PeakBase::correction_rise_alpha_1, &PeakBase::correction_decay_beta_0, &PeakBase::correction_decay_beta_1, &PeakBase::correction_broad_gauss_sigma_0, &PeakBase::correction_broad_gauss_sigma_1, &PeakBase::correction_broad_gauss_sigma_2, &PeakBase::correction_broad_lorentz_gamma_0, &PeakBase::correction_broad_lorentz_gamma_1, &PeakBase::correction_broad_lorentz_gamma_2, &PeakBase::correction_broad_gauss_u, &PeakBase::correction_broad_gauss_v, &PeakBase::correction_broad_gauss_w, &PeakBase::correction_broad_lorentz_x, &PeakBase::correction_broad_lorentz_y, &PeakBase::correction_rise_time_epithermal_0, &PeakBase::correction_decay_time_epithermal_0, &PeakBase::correction_rise_time_epithermal_1, &PeakBase::correction_decay_time_epithermal_1, &PeakBase::correction_rise_time_thermal_0, &PeakBase::correction_decay_time_thermal_0, &PeakBase::correction_rise_time_thermal_1, &PeakBase::correction_decay_time_thermal_1};
    static constexpr std::array items{"rise_alpha_0", "rise_alpha_1", "decay_beta_0", "decay_beta_1", "broad_gauss_sigma_0", "broad_gauss_sigma_1", "broad_gauss_sigma_2", "broad_lorentz_gamma_0", "broad_lorentz_gamma_1", "broad_lorentz_gamma_2", "broad_gauss_u", "broad_gauss_v", "broad_gauss_w", "broad_lorentz_x", "broad_lorentz_y", "rise_time_epithermal_0", "decay_time_epithermal_0", "rise_time_epithermal_1", "decay_time_epithermal_1", "rise_time_thermal_0", "decay_time_thermal_0", "rise_time_thermal_1", "decay_time_thermal_1"};
    static constexpr std::array legacy{"_edi_peak_correction"};
};
static_assert(detail::one_entry_per_column(PeakCorrectionCategory::columns, PeakCorrectionCategory::items));

struct InstrumentCorrectionCategory {
    using Owner = InstrumentBase;
    static constexpr const char* name = "_instrument_correction";
    static constexpr auto columns = std::tuple{&InstrumentBase::correction_calib_d_to_tof_linear, &InstrumentBase::correction_calib_d_to_tof_quadratic, &InstrumentBase::correction_calib_d_to_tof_thermal_offset, &InstrumentBase::correction_calib_d_to_tof_thermal_linear, &InstrumentBase::correction_calib_d_to_tof_thermal_reciprocal, &InstrumentBase::correction_calib_crossover_position, &InstrumentBase::correction_calib_crossover_width};
    static constexpr std::array items{"calib_d_to_tof_linear", "calib_d_to_tof_quadratic", "calib_d_to_tof_thermal_offset", "calib_d_to_tof_thermal_linear", "calib_d_to_tof_thermal_reciprocal", "calib_crossover_position", "calib_crossover_width"};
    static constexpr std::array legacy{"_edi_instrument_correction"};
};
static_assert(detail::one_entry_per_column(InstrumentCorrectionCategory::columns, InstrumentCorrectionCategory::items));

struct AbsorptionCategory {
    using Owner = AbsorptionBase;
    static constexpr const char* name = "_absorption";
    static constexpr auto columns = std::tuple{&AbsorptionBase::type, &AbsorptionBase::abscor1, &AbsorptionBase::mu_r};
    static constexpr std::array items{"type", "abscor1", "mu_r"};
    static constexpr std::array legacy{"_easydiffraction_absorption"};
};
static_assert(detail::one_entry_per_column(AbsorptionCategory::columns, AbsorptionCategory::items));

struct SurfaceRoughnessCategory {
    using Owner = SurfaceRoughnessBase;
    static constexpr const char* name = "_surface_roughness";
    static constexpr auto columns = std::tuple{&SurfaceRoughnessBase::type, &SurfaceRoughnessBase::suortti_a, &SurfaceRoughnessBase::suortti_b, &SurfaceRoughnessBase::pitschke_a, &SurfaceRoughnessBase::pitschke_b};
    static constexpr std::array items{"type", "suortti_a", "suortti_b", "pitschke_a", "pitschke_b"};
    static constexpr std::array legacy{"_edi_surface_roughness"};
};
static_assert(detail::one_entry_per_column(SurfaceRoughnessCategory::columns, SurfaceRoughnessCategory::items));

// A single crystal's Becker-Coppens extinction.
struct ExtinctionCategory {
    using Owner = ExtinctionBase;
    static constexpr const char* name = "_extinction";
    static constexpr auto columns =
        std::tuple{&ExtinctionBase::type, &ExtinctionBase::mosaic_distribution, &ExtinctionBase::domain_radius,
                   &ExtinctionBase::mosaic_spread, &ExtinctionBase::crystal_radius, &ExtinctionBase::coefficient,
                   &ExtinctionBase::coefficient_11, &ExtinctionBase::coefficient_22, &ExtinctionBase::coefficient_33,
                   &ExtinctionBase::coefficient_12, &ExtinctionBase::coefficient_13, &ExtinctionBase::coefficient_23};
    static constexpr std::array items{"type",           "mosaic_distribution", "domain_radius",  "mosaic_spread",
                                      "crystal_radius", "coefficient",         "coefficient_11", "coefficient_22",
                                      "coefficient_33", "coefficient_12",      "coefficient_13", "coefficient_23"};
    static constexpr std::array legacy{"_easydiffraction_extinction"};
};
static_assert(detail::one_entry_per_column(ExtinctionCategory::columns, ExtinctionCategory::items));

// The selector and constants of the type-switched `_background` category. Its rows are the loop
// schema of the selected type.
struct BackgroundCategory {
    using Owner = ExperimentBase;
    static constexpr const char* name = "_background";
    static constexpr auto columns = std::tuple{&ExperimentBase::background_type, &ExperimentBase::background_origin, &ExperimentBase::background_x_min, &ExperimentBase::background_x_max};
    static constexpr std::array items{"type", "origin", "x_min", "x_max"};
};
static_assert(detail::one_entry_per_column(BackgroundCategory::columns, BackgroundCategory::items));

// A single crystal's observed-reflection threshold.
struct ReflnsCategory {
    using Owner = ExperimentBase;
    static constexpr const char* name = "_reflns";
    static constexpr auto columns =
        std::tuple{&ExperimentBase::reflns_threshold_sigma, &ExperimentBase::reflns_threshold_basis,
                   &ExperimentBase::reflns_merge, &ExperimentBase::reflns_absences};
    static constexpr std::array items{"threshold_sigma", "threshold_basis", "merge", "absences"};
};
static_assert(detail::one_entry_per_column(ReflnsCategory::columns, ReflnsCategory::items));

// ADR-0129: the instrument file the resolution came from.
struct InstrumentFileCategory {
    using Owner = ExperimentBase;
    static constexpr const char* name = "_instrument_file";
    static constexpr auto columns = std::tuple{&ExperimentBase::instrument_file_name, &ExperimentBase::instrument_file_format,
                                               &ExperimentBase::instrument_file_bank, &ExperimentBase::instrument_file_note};
    static constexpr std::array items{"name", "format", "bank", "note"};
};
static_assert(detail::one_entry_per_column(InstrumentFileCategory::columns, InstrumentFileCategory::items));

struct DataSourceCategory {
    using Owner = ExperimentBase;
    static constexpr const char* name = "_data_source";
    static constexpr auto columns = std::tuple{
        &ExperimentBase::data_file,          &ExperimentBase::data_path,   &ExperimentBase::collection_id,
        &ExperimentBase::data_digest,        &ExperimentBase::data_url,    &ExperimentBase::data_bytes,
        &ExperimentBase::data_blocks_digest, &ExperimentBase::data_blocks, &ExperimentBase::data_member,
        &ExperimentBase::data_file_count};
    static constexpr std::array items{"file_name", "path",          "collection_id", "digest", "url",
                                      "bytes",     "blocks_digest", "blocks",        "member", "file_count"};
};
static_assert(detail::one_entry_per_column(DataSourceCategory::columns, DataSourceCategory::items));

// ADR-0040: the automatic background estimate's settings, and the two digests of what the experiment's points
// came from and were, saved in auto mode so a reload need not estimate again.
struct BackgroundEstimateCategory {
    using Owner = ExperimentBase;
    static constexpr const char* name = "_background_estimate";
    static constexpr auto columns = std::tuple{
        &ExperimentBase::background_estimate_mode,       &ExperimentBase::background_estimate_method,
        &ExperimentBase::background_estimate_width,      &ExperimentBase::background_estimate_smoothness,
        &ExperimentBase::background_estimate_n_points,   &ExperimentBase::background_estimate_tolerance,
        &ExperimentBase::background_estimate_in_peaks,   &ExperimentBase::background_estimate_use_model,
        &ExperimentBase::background_estimate_max_terms,  &ExperimentBase::background_estimate_inputs,
        &ExperimentBase::background_estimate_points};
    static constexpr std::array items{"mode",      "method",    "width",     "smoothness",    "n_points",
                                      "tolerance", "in_peaks",  "use_model", "max_terms",     "inputs_digest",
                                      "points_digest"};
};
static_assert(detail::one_entry_per_column(BackgroundEstimateCategory::columns, BackgroundEstimateCategory::items));

struct JointFitCategory {
    using Owner = ExperimentBase;
    static constexpr const char* name = "_joint_fit";
    static constexpr auto columns = std::tuple{&ExperimentBase::dataset_weight};
    static constexpr std::array items{"weight"};
};
static_assert(detail::one_entry_per_column(JointFitCategory::columns, JointFitCategory::items));

// How the pattern's axis was declared. The category's file items, `<axis>_min`, `_max` and
// `_step`, generate the axis column of `_data` at load and are not stored.
struct DataRangeCategory {
    using Owner = ExperimentBase;
    static constexpr const char* name = "_data_range";
    static constexpr auto columns =
        std::tuple{&ExperimentBase::calculation_only, &ExperimentBase::sin_theta_over_lambda_max};
    static constexpr std::array items{"", "sin_theta_over_lambda_max"};
    static constexpr std::array legacy{"_pd_meas"};
};
static_assert(detail::one_entry_per_column(DataRangeCategory::columns, DataRangeCategory::items));

// The project.
struct SuFormatCategory {
    using Owner = Project;
    static constexpr const char* name = "_su_format";
    static constexpr auto columns = std::tuple{&Project::su_rule};
    static constexpr std::array items{"rule"};
};
static_assert(detail::one_entry_per_column(SuFormatCategory::columns, SuFormatCategory::items));
// The project's Structure view settings: the `_structure_view` items of project.edi, which its reader and crysta's
// writer place there by hand. Named apart from a structure's own `_structure_view`, which a project saved before
// still carries and loads read once.
struct ProjectStructureViewCategory {
    using Owner = Project;
    static constexpr const char* name = "project_structure_view";
    static constexpr auto columns = std::tuple{&Project::structure_view};
    static constexpr std::array items{"adp_probability atom_scale atom_view atoms axes bonds cell colour_scheme labels"};
};
static_assert(detail::one_entry_per_column(ProjectStructureViewCategory::columns, ProjectStructureViewCategory::items));

struct ReportSettingsCategory {
    using Owner = Project;
    static constexpr const char* name = "_report";
    static constexpr auto columns = std::tuple{&Project::report_html, &Project::report_pdf, &Project::report_cif,
                                               &Project::report_html_offline, &Project::report_excluded};
    static constexpr std::array items{"html", "pdf", "cif", "html_offline", "excluded"};
};
static_assert(detail::one_entry_per_column(ReportSettingsCategory::columns, ReportSettingsCategory::items));

struct CorrelationChartCategory {
    using Owner = Project;
    static constexpr const char* name = "_correlation_chart";
    static constexpr auto columns = std::tuple{&Project::correlation_threshold};
    static constexpr std::array items{"threshold"};
};
static_assert(detail::one_entry_per_column(CorrelationChartCategory::columns, CorrelationChartCategory::items));

// A single-crystal fit's reflection cutoff.
struct RefineLsCategory {
    using Owner = Project;
    static constexpr const char* name = "_refine_ls";
    static constexpr auto columns = std::tuple{&Project::refine_ls_threshold_sigma};
    static constexpr std::array items{"threshold_sigma"};
};
static_assert(detail::one_entry_per_column(RefineLsCategory::columns, RefineLsCategory::items));

struct PatternChartCategory {
    using Owner = Project;
    static constexpr const char* name = "_pattern_chart";
    static constexpr auto columns = std::tuple{&Project::pattern_x_axis};
    static constexpr std::array items{"x_axis"};
};
static_assert(detail::one_entry_per_column(PatternChartCategory::columns, PatternChartCategory::items));

struct EvolutionChartCategory {
    using Owner = Project;
    static constexpr const char* name = "_evolution_chart";
    static constexpr auto columns = std::tuple{&Project::evolution_error_bars, &Project::evolution_range};
    static constexpr std::array items{"error_bars", "range"};
};
static_assert(detail::one_entry_per_column(EvolutionChartCategory::columns, EvolutionChartCategory::items));

struct FittingModeCategory {
    using Owner = Project;
    static constexpr const char* name = "_fitting_mode";
    static constexpr auto columns = std::tuple{&Project::fitting_mode};
    static constexpr std::array items{"type"};
};
static_assert(detail::one_entry_per_column(FittingModeCategory::columns, FittingModeCategory::items));

struct MinimizerCategory {
    using Owner = Project;
    static constexpr const char* name = "_minimizer";
    static constexpr auto columns = std::tuple{&Project::minimizer_type,
                                               &Project::minimizer_max_iterations,
                                               &Project::descent,
                                               &Project::minimizer_chi_square_tolerance,
                                               &Project::minimizer_stop_rules,
                                               &Project::minimizer_shift_tolerance,
                                               &Project::minimizer_moments_near_zero};
    static constexpr std::array items{"type",      "max_iterations",  "descent",          "chi_square_tolerance",
                                      "stop_rules", "shift_tolerance", "moments_near_zero"};
};
static_assert(detail::one_entry_per_column(MinimizerCategory::columns, MinimizerCategory::items));

// The last fit's result (diffraction-lib's `_fit_result`) and each bank's share of it, one row per experiment
// like `_joint_fit` (crysta's FitResultCategory and FitResultBankCategory).
struct FitResultCategory {
    using Owner = FitResultRecord;
    static constexpr const char* name = "_fit_result";
    static constexpr auto columns = std::tuple{
        &FitResultRecord::result_kind, &FitResultRecord::success, &FitResultRecord::message,
        &FitResultRecord::iterations, &FitResultRecord::fitting_time, &FitResultRecord::reduced_chi_square,
        &FitResultRecord::objective_name, &FitResultRecord::objective_value, &FitResultRecord::n_data_points,
        &FitResultRecord::n_parameters, &FitResultRecord::n_free_parameters, &FitResultRecord::degrees_of_freedom,
        &FitResultRecord::covariance_available, &FitResultRecord::exit_reason, &FitResultRecord::prof_wr_factor,
        &FitResultRecord::prof_r_factor, &FitResultRecord::prof_wr_expected, &FitResultRecord::prof_cr_factor,
        &FitResultRecord::prof_cwr_factor, &FitResultRecord::profile_function, &FitResultRecord::background_function,
        &FitResultRecord::descent, &FitResultRecord::stopping_rule, &FitResultRecord::stopping_value,
        &FitResultRecord::last_shift_su, &FitResultRecord::scope};
    static constexpr std::array items{"result_kind", "success", "message", "iterations", "fitting_time",
                                      "reduced_chi_square", "objective_name", "objective_value", "n_data_points",
                                      "n_parameters", "n_free_parameters", "degrees_of_freedom",
                                      "covariance_available", "exit_reason", "prof_wr_factor", "prof_r_factor",
                                      "prof_wr_expected", "prof_cr_factor", "prof_cwr_factor", "profile_function",
                                      "background_function", "descent", "stopping_rule", "stopping_value",
                                      "last_shift_su", "scope"};
};
static_assert(detail::one_entry_per_column(FitResultCategory::columns, FitResultCategory::items));

struct FitResultBankCategory {
    using Owner = ExperimentBase;
    static constexpr const char* name = "_fit_result_bank";
    static constexpr auto columns =
        std::tuple{&ExperimentBase::fit_n_data_points,    &ExperimentBase::fit_prof_r_factor,
                   &ExperimentBase::fit_prof_wr_factor,   &ExperimentBase::fit_prof_wr_expected,
                   &ExperimentBase::fit_prof_cr_factor,   &ExperimentBase::fit_prof_cwr_factor,
                   &ExperimentBase::fit_chi_square,       &ExperimentBase::fit_exit_reason,
                   &ExperimentBase::fit_points,           &ExperimentBase::fit_weight};
    static constexpr std::array items{"n_data_points",  "prof_r_factor",   "prof_wr_factor", "prof_wr_expected",
                                      "prof_cr_factor", "prof_cwr_factor", "chi_square",     "exit_reason",
                                      "points_digest",  "dataset_weight"};
};
static_assert(detail::one_entry_per_column(FitResultBankCategory::columns, FitResultBankCategory::items));

// One row per experiment and linked structure, keyed by both (crysta's FitResultPhaseCategory).
struct FitResultPhaseCategory {
    using Owner = LinkedStructure;
    static constexpr const char* name = "_fit_result_phase";
    static constexpr auto columns = std::tuple{&LinkedStructure::fit_bragg_r_factor, &LinkedStructure::fit_f_r_factor,
                                               &LinkedStructure::fit_magnetic_r_factor};
    static constexpr std::array items{"bragg_r_factor", "f_r_factor", "magnetic_r_factor"};
};
static_assert(detail::one_entry_per_column(FitResultPhaseCategory::columns, FitResultPhaseCategory::items));

struct SequentialFitCategory {
    using Owner = SequentialFitConfig;
    static constexpr const char* name = "_sequential_fit";
    static constexpr auto columns =
        std::tuple{&SequentialFitConfig::data_dir, &SequentialFitConfig::file_pattern, &SequentialFitConfig::reverse,
                   &SequentialFitConfig::parallel_fits, &SequentialFitConfig::save_patterns,
                   &SequentialFitConfig::template_file};
    static constexpr std::array items{"data_dir", "file_pattern", "reverse", "parallel_fits", "save_patterns", "template_file"};
};
static_assert(detail::one_entry_per_column(SequentialFitCategory::columns, SequentialFitCategory::items));

struct MetadataCategory {
    using Owner = ProjectMetadata;
    static constexpr const char* name = "_metadata";
    static constexpr auto columns = std::tuple{&ProjectMetadata::name, &ProjectMetadata::title, &ProjectMetadata::description, &ProjectMetadata::authors, &ProjectMetadata::path, &ProjectMetadata::created, &ProjectMetadata::last_modified, &ProjectMetadata::timestamp};
    static constexpr std::array items{"name", "title", "description", "authors", "path", "created", "last_modified", "timestamp"};
};
static_assert(detail::one_entry_per_column(MetadataCategory::columns, MetadataCategory::items));

// Engine bookkeeping, never on file.
struct ProjectStateCategory {
    using Owner = Project;
    static constexpr const char* name = "project";
    static constexpr auto columns =
        std::tuple{&Project::path, &Project::scan_data_root, &Project::linked_scan_folder,
                   &Project::linked_series_file, &Project::archive, &Project::single_fit_experiment};
    static constexpr std::array items{"", "", "", "", "", ""};
};
static_assert(detail::one_entry_per_column(ProjectStateCategory::columns, ProjectStateCategory::items));

// The loop categories that one cell holds: a table behind the cell, written whole.
struct ScatteringLengthCategory {
    static constexpr const char* name = "_scattering_length";
    static constexpr auto columns = std::tuple{&Structure::scattering_lengths_fm};
    static constexpr std::array items{"type_symbol length_fm"};
};
static_assert(detail::one_entry_per_column(ScatteringLengthCategory::columns, ScatteringLengthCategory::items));

// How the Structure view shows a structure: its `_structure_view` items by name, in one cell.
struct StructureViewCategory {
    static constexpr const char* name = "_structure_view";
    static constexpr auto columns = std::tuple{&Structure::view};
    static constexpr std::array items{"adp_probability atom_scale atom_view atoms axes bonds cell colour_scheme labels"};
};
static_assert(detail::one_entry_per_column(StructureViewCategory::columns, StructureViewCategory::items));

// An imported file's own `_refln` loop, kept as read: the item names, and each row's cells as
// written. It is written back until a calculation publishes the computed `_refln` (ReflnCategory).
struct CarriedReflnCategory {
    static constexpr const char* name = "carried_refln";
    static constexpr auto columns = std::tuple{&CarriedLoop::columns, &CarriedLoop::rows};
    static constexpr std::array items{"", "*"};
};
static_assert(detail::one_entry_per_column(CarriedReflnCategory::columns, CarriedReflnCategory::items));

// The measured and the computed columns of the optional data node. The measured columns are the node's own;
// the computed ones are crysta's published buffers, shared. The residual is crysta's too: derived, and never
// saved.
struct DataCategory {
    static constexpr const char* name = "_data";
    static constexpr auto columns = std::tuple{&PdDataBase::two_theta, &PdDataBase::time_of_flight, &PdDataBase::intensity_meas, &PdDataBase::intensity_meas_su, &PdDataBase::d_spacing, &PdDataBase::intensity_calc, &PdDataBase::intensity_bkg, &PdDataBase::calc_status, &PdDataBase::residual};
    static constexpr std::array items{"two_theta", "time_of_flight", "intensity_meas", "intensity_meas_su", "d_spacing", "intensity_calc", "intensity_bkg", "calc_status", "residual"};
    static constexpr std::array legacy{"_pd_data", "_pd_meas", "_pd_proc"};
};
static_assert(detail::one_entry_per_column(DataCategory::columns, DataCategory::items));

// Each structure's curve: the per-point lists in the `_data` loop and the block's list of the structures they follow,
// crysta's computed buffers, shared like the other computed columns.
struct PdCalcCategory {
    static constexpr const char* name = "_pd_calc";
    static constexpr auto columns = std::tuple{&PdDataBase::component_intensities_net,
                                               &PdDataBase::component_intensities_magnetic,
                                               &PdDataBase::component_intensities_nuclear};
    static constexpr std::array items{"component_intensities_net", "component_intensities_magnetic",
                                      "component_intensities_nuclear"};
};
static_assert(detail::one_entry_per_column(PdCalcCategory::columns, PdCalcCategory::items));
struct PdCalcOverallCategory {
    static constexpr const char* name = "_pd_calc_overall";
    static constexpr auto columns = std::tuple{&PdDataBase::component_order};
    static constexpr std::array items{"component_presentation_order"};
};
static_assert(detail::one_entry_per_column(PdCalcOverallCategory::columns, PdCalcOverallCategory::items));

// Categories on file that the model does not store.
struct FitParameterCategory {
    static constexpr const char* name = "_fit_parameter";
    static constexpr const char* derived =
        "composed at save from the parameters' fit-start cells; read back into them at load";
};
struct FitStartStateCategory {
    static constexpr const char* name = "_fit_start_state";
    static constexpr const char* derived =
        "composed at save from the fit-start cells whose uncertainty is none; read back into them at load";
};
struct EdiCategory {
    static constexpr const char* name = "_edi";
    static constexpr const char* derived =
        "the file's schema version: the writer's constant, checked by the loader";
};
// ADR-0150: the project record lists the experiments in the project's order.
struct ProjectExperimentCategory {
    static constexpr const char* name = "_project_experiment";
    static constexpr const char* derived =
        "the project record's order of the experiments: the collection's own order, read back at load";
};
// Two engine choices a file may declare and edi does not make. The loader warns on a value it does
// not use and keeps none.
struct CalculatorCategory {
    static constexpr const char* name = "_calculator";
    static constexpr const char* derived =
        "the calculator a file declares: crysta is the only one, so the loader checks it and keeps nothing";
};
struct RenderingPlotCategory {
    static constexpr const char* name = "_rendering_plot";
    static constexpr const char* derived =
        "the plot renderer a file declares: each host draws with its own, so the loader checks it and keeps nothing";
};
// A structure's magnetic description besides its moments, held as written in Structure::magnetic: crysta reads,
// checks and writes it (ADR-0078).
struct SpaceGroupMagnCategory {
    static constexpr const char* name = "_space_group_magn";
    static constexpr const char* derived = "held as written in the structure's magnetic description; crysta checks it";
};
struct ParentSpaceGroupCategory {
    static constexpr const char* name = "_parent_space_group";
    static constexpr const char* derived = "held as written in the structure's magnetic description; crysta checks it";
};
struct SpaceGroupSymopMagnOperationCategory {
    static constexpr const char* name = "_space_group_symop_magn_operation";
    static constexpr const char* derived = "held as written in the structure's magnetic description; crysta checks it";
};
struct SpaceGroupSymopMagnCenteringCategory {
    static constexpr const char* name = "_space_group_symop_magn_centering";
    static constexpr const char* derived = "held as written in the structure's magnetic description; crysta checks it";
};
struct ParentPropagationVectorCategory {
    static constexpr const char* name = "_parent_propagation_vector";
    static constexpr const char* derived = "held as written in the structure's magnetic description; crysta checks it";
};
struct ParentIdentityCategory {
    static constexpr const char* name = "_edi_parent_identity";
    static constexpr const char* derived =
        "the Crystal parent as it was when the magnetic child was derived";
};
struct KSelectionCategory {
    static constexpr const char* name = "_edi_k_selection";
    static constexpr const char* derived =
        "held as written in the structure's magnetic description; crysta checks it";
};
struct IrrepCategory {
    static constexpr const char* name = "_irrep";
    static constexpr const char* derived =
        "held as written in the structure's magnetic description; crysta checks it";
    static constexpr std::array cif{
        "_irrep_id",     "_irrep_dimension",    "_irrep_small_dimension", "_irrep_direction_type",
        "_irrep_action", "_irrep_modes_number", "_irrep_presence",        "_irrep_direction"};
};
struct AtomTypeScatCategory {
    static constexpr const char* name = "_atom_type_scat";
    static constexpr const char* derived = "held as written in the structure's magnetic description; crysta checks it";
};
struct SpaceGroupMagnTransformsCategory {
    static constexpr const char* name = "_space_group_magn_transforms";
    static constexpr const char* derived = "held as written in the structure's magnetic description; crysta checks it";
};
struct IsoRotationalModeCategory {
    static constexpr const char* name = "_iso_rotationalmode";
    static constexpr const char* derived = "held as CIF declarations in the structure's magnetic description";
    static constexpr std::array cif{"_iso_rotationalmode_ID", "_iso_rotationalmode_"};
};
struct IsoDeltaMomentCategory {
    static constexpr const char* name = "_iso_deltamoment";
    static constexpr const char* derived = "held as CIF declarations in the structure's magnetic description";
    static constexpr std::array cif{"_iso_deltamoment"};
};
struct IsoMomentCategory {
    static constexpr const char* name = "_iso_moment";
    static constexpr const char* derived = "held as CIF declarations in the structure's magnetic description";
    static constexpr std::array cif{"_iso_moment"};
};

// The computed categories: columns crysta published, shared and read-only here, with ordinal ids.
struct SpaceGroupSymopCategory {
    static constexpr const char* name = "_space_group_symop";
    static constexpr auto columns = std::tuple{&SpaceGroupSymop::operation_xyz};
    static constexpr std::array items{"operation_xyz"};
};
static_assert(detail::one_entry_per_column(SpaceGroupSymopCategory::columns, SpaceGroupSymopCategory::items));

struct ExpandedAtomSiteCategory {
    static constexpr const char* name = "_expanded_atom_site";
    static constexpr auto columns = std::tuple{&ExpandedAtomSites::atom_site_id, &ExpandedAtomSites::site_symmetry, &ExpandedAtomSites::fract_x, &ExpandedAtomSites::fract_y, &ExpandedAtomSites::fract_z, &ExpandedAtomSites::cartn_x, &ExpandedAtomSites::cartn_y, &ExpandedAtomSites::cartn_z, &ExpandedAtomSites::occupancy, &ExpandedAtomSites::u_iso, &ExpandedAtomSites::cluster_id};
    static constexpr std::array items{"atom_site_id", "site_symmetry", "fract_x", "fract_y", "fract_z", "cartn_x", "cartn_y", "cartn_z", "occupancy", "u_iso", "cluster_id"};
};
static_assert(detail::one_entry_per_column(ExpandedAtomSiteCategory::columns, ExpandedAtomSiteCategory::items));

struct ExpandedAtomSiteMomentCategory {
    static constexpr const char* name = "_expanded_atom_site_moment";
    static constexpr auto columns = std::tuple{&ExpandedAtomSiteMoments::atom_site_id, &ExpandedAtomSiteMoments::site_symmetry,
                                               &ExpandedAtomSiteMoments::crystalaxis_x, &ExpandedAtomSiteMoments::crystalaxis_y,
                                               &ExpandedAtomSiteMoments::crystalaxis_z};
    static constexpr std::array items{"atom_site_id", "site_symmetry", "crystalaxis_x", "crystalaxis_y", "crystalaxis_z"};
};
static_assert(detail::one_entry_per_column(ExpandedAtomSiteMomentCategory::columns,
                                           ExpandedAtomSiteMomentCategory::items));

struct GeomBondCategory {
    static constexpr const char* name = "_geom_bond";
    static constexpr auto columns = std::tuple{&GeomBonds::expanded_atom_site_id_1, &GeomBonds::expanded_atom_site_id_2, &GeomBonds::atom_site_label_1, &GeomBonds::atom_site_label_2, &GeomBonds::site_symmetry_1, &GeomBonds::site_symmetry_2, &GeomBonds::distance};
    static constexpr std::array items{"expanded_atom_site_id_1", "expanded_atom_site_id_2", "atom_site_label_1", "atom_site_label_2", "site_symmetry_1", "site_symmetry_2", "distance"};
};
static_assert(detail::one_entry_per_column(GeomBondCategory::columns, GeomBondCategory::items));

// A computed value of one row, published whole with the structure's geometry.
struct CartnTransformCategory {
    static constexpr const char* name = "_atom_sites_cartn_transform";
    static constexpr auto columns = std::tuple{&CartnTransform::matrix, &CartnTransform::axes};
    static constexpr std::array items{"mat_11 mat_12 mat_13 mat_21 mat_22 mat_23 mat_31 mat_32 mat_33", "axes"};
};
static_assert(detail::one_entry_per_column(CartnTransformCategory::columns, CartnTransformCategory::items));

struct ReflnCategory {
    static constexpr const char* name = "_refln";
    static constexpr auto columns = std::tuple{&PowderReflnDataBase::structure_id, &PowderReflnDataBase::d_spacing, &PowderReflnDataBase::sin_theta_over_lambda, &PowderReflnDataBase::index_h, &PowderReflnDataBase::index_k, &PowderReflnDataBase::index_l, &PowderReflnDataBase::f_calc, &PowderReflnDataBase::f_squared_calc, &PowderReflnDataBase::f_m_perp_squared_calc, &PowderReflnDataBase::f_squared_total_calc, &PowderReflnDataBase::f_squared_meas, &PowderReflnDataBase::f_squared_meas_su, &PowderReflnDataBase::position, &PowderReflnDataBase::size_lvol, &PowderReflnDataBase::size_larea, &PowderReflnDataBase::strain, &ReflnDataBase::index_h, &ReflnDataBase::index_k, &ReflnDataBase::index_l, &ReflnDataBase::intensity_meas, &ReflnDataBase::intensity_meas_su, &ReflnDataBase::wavelength, &ReflnDataBase::d_spacing, &ReflnDataBase::sin_theta_over_lambda, &ReflnDataBase::intensity_calc, &ReflnDataBase::generated_index_h, &ReflnDataBase::generated_index_k, &ReflnDataBase::generated_index_l};
    // A powder's computed reflections and a single crystal's measured ones with their calculated
    // columns: one category on file, as in diffraction-lib, held by two classes. A simulated single
    // crystal's generated indices are its calculated rows' index columns.
    static constexpr std::array items{"structure_id", "d_spacing", "sin_theta_over_lambda", "index_h", "index_k", "index_l", "f_calc", "f_squared_calc", "f_m_perp_squared_calc", "f_squared_total_calc", "f_squared_meas", "f_squared_meas_su", "two_theta time_of_flight", "size_lvol", "size_larea", "strain", "index_h", "index_k", "index_l", "intensity_meas", "intensity_meas_su", "wavelength", "d_spacing", "sin_theta_over_lambda", "intensity_calc", "index_h", "index_k", "index_l"};
};
static_assert(detail::one_entry_per_column(ReflnCategory::columns, ReflnCategory::items));

// Spec attachment. Inline so the hidden C++ probes' fixed TU lists link without a new
// source file; the spec storage itself lives in parameter_spec.cpp.
inline Cell::Cell() {
    length_a.spec = &spec::cell_length_a;
    length_b.spec = &spec::cell_length_b;
    length_c.spec = &spec::cell_length_c;
    angle_alpha.spec = &spec::cell_angle_alpha;
    angle_beta.spec = &spec::cell_angle_beta;
    angle_gamma.spec = &spec::cell_angle_gamma;
}

inline AtomSite::AtomSite() {
    fract_x.spec = &spec::atom_site_fract_x;
    fract_y.spec = &spec::atom_site_fract_y;
    fract_z.spec = &spec::atom_site_fract_z;
    occupancy.spec = &spec::atom_site_occupancy;
    adp_iso.spec = &spec::atom_site_adp_iso;
}

inline AtomSiteMoment::AtomSiteMoment() {
    crystalaxis_x.spec = &spec::atom_site_moment_crystalaxis_x;
    crystalaxis_y.spec = &spec::atom_site_moment_crystalaxis_y;
    crystalaxis_z.spec = &spec::atom_site_moment_crystalaxis_z;
    spherical_modulus.spec = &spec::atom_site_moment_spherical_modulus;
    spherical_polar.spec = &spec::atom_site_moment_spherical_polar;
    spherical_azimuthal.spec = &spec::atom_site_moment_spherical_azimuthal;
}

inline MagneticFormFactor::MagneticFormFactor() {
    j2_coefficient.spec = &spec::magnetic_form_factor_j2_coefficient;
    j4_coefficient.spec = &spec::magnetic_form_factor_j4_coefficient;
    j6_coefficient.spec = &spec::magnetic_form_factor_j6_coefficient;
}

inline ModeAmplitude::ModeAmplitude() { value.spec = &spec::iso_displacivemode_value; }

inline AtomSiteAniso::AtomSiteAniso() {
    adp_11.spec = &spec::atom_site_aniso_adp_11;
    adp_22.spec = &spec::atom_site_aniso_adp_22;
    adp_33.spec = &spec::atom_site_aniso_adp_33;
    adp_12.spec = &spec::atom_site_aniso_adp_12;
    adp_13.spec = &spec::atom_site_aniso_adp_13;
    adp_23.spec = &spec::atom_site_aniso_adp_23;
}

inline PeakBase::PeakBase() {
    rise_alpha_0.spec = &spec::peak_rise_alpha_0;
    rise_alpha_1.spec = &spec::peak_rise_alpha_1;
    decay_beta_0.spec = &spec::peak_decay_beta_0;
    decay_beta_1.spec = &spec::peak_decay_beta_1;
    broad_gauss_sigma_0.spec = &spec::peak_broad_gauss_sigma_0;
    broad_gauss_sigma_1.spec = &spec::peak_broad_gauss_sigma_1;
    broad_gauss_sigma_2.spec = &spec::peak_broad_gauss_sigma_2;
    broad_lorentz_gamma_0.spec = &spec::peak_broad_lorentz_gamma_0;
    broad_lorentz_gamma_1.spec = &spec::peak_broad_lorentz_gamma_1;
    broad_lorentz_gamma_2.spec = &spec::peak_broad_lorentz_gamma_2;
}

inline InstrumentBase::InstrumentBase() {
    calib_d_to_tof_offset.spec = &spec::instrument_d_to_tof_offset;
    calib_d_to_tof_linear.spec = &spec::instrument_d_to_tof_linear;
    calib_d_to_tof_quadratic.spec = &spec::instrument_d_to_tof_quadratic;
    calib_d_to_tof_reciprocal.spec = &spec::instrument_d_to_tof_reciprocal;
    setup_twotheta_bank.spec = &spec::instrument_twotheta_bank;
}

// The parameter walks. Inline for the same TU-list reason as the spec attachments.
namespace detail {
inline std::vector<Parameter*> free_of(const std::vector<Parameter*>& all) {
    std::vector<Parameter*> free;
    for (Parameter* parameter : all) {
        if (parameter->free) {
            free.push_back(parameter);
        }
    }
    return free;
}
inline void push_optional(std::vector<Parameter*>& out, OptionalParameter& field) {
    if (field) {
        out.push_back(&*field);
    }
}
}  // namespace detail

inline std::vector<Parameter*> Cell::free_parameters() { return detail::free_of(parameters()); }
inline std::vector<Parameter*> AtomSite::free_parameters() { return detail::free_of(parameters()); }
inline std::vector<Parameter*> AtomSiteAniso::free_parameters() {
    return detail::free_of(parameters());
}
inline std::vector<Parameter*> AtomSiteMoment::free_parameters() {
    std::vector<Parameter*> out = detail::free_of(parameters());
    if (spherical_form.get()) {
        for (Parameter* parameter : detail::free_of(spherical_parameters())) out.push_back(parameter);
    }
    return out;
}
inline std::vector<Parameter*> MagneticFormFactor::free_parameters() {
    return detail::free_of(parameters());
}
inline std::vector<Parameter*> ModeAmplitude::free_parameters() { return detail::free_of(parameters()); }
inline std::vector<Parameter*> LineSegment::free_parameters() {
    return detail::free_of(parameters());
}
inline std::vector<Parameter*> PolynomialTerm::free_parameters() {
    return detail::free_of(parameters());
}
inline std::vector<Parameter*> Structure::parameters() {
    std::vector<Parameter*> out = cell.parameters();
    for (const std::shared_ptr<AtomSite>& site : atom_sites) {
        for (Parameter* parameter : site->parameters()) {
            out.push_back(parameter);
        }
    }
    for (const std::shared_ptr<AtomSiteAniso>& tensor : atom_site_aniso) {
        for (Parameter* parameter : tensor->parameters()) {
            out.push_back(parameter);
        }
    }
    for (const std::shared_ptr<AtomSiteMoment>& moment : atom_site_moment) {
        for (Parameter* parameter : moment->parameters()) {
            out.push_back(parameter);
        }
        if (moment->spherical_form.get()) {
            for (Parameter* parameter : moment->spherical_parameters()) out.push_back(parameter);
        }
    }
    for (const std::shared_ptr<MagneticFormFactor>& row : magnetic_form_factors) {
        for (Parameter* parameter : row->parameters()) {
            out.push_back(parameter);
        }
    }
    for (const std::shared_ptr<ModeAmplitude>& row : mode_amplitudes) {
        out.push_back(&row->value);
    }
    return out;
}
inline std::vector<Parameter*> Structure::free_parameters() { return detail::free_of(parameters()); }
inline std::vector<Parameter*> PeakBase::parameters() {
    std::vector<Parameter*> out;
    out.reserve(fixed_parameter_members.size()+static_cast<std::size_t>(std::count_if(optional_parameter_members.begin(),optional_parameter_members.end(),[this](auto member){return bool(this->*member);})));
    // Ikeda-Carpenter carries kappa where the other time-of-flight profiles carry beta_1, so its beta_1 is no
    // parameter: listed, it could be freed while the engine reads kappa in that slot.
    const bool ikeda_carpenter=type&&*type=="tof_ikeda_carpenter";
    for(auto member:fixed_parameter_members){
        if(ikeda_carpenter&&member==&PeakBase::decay_beta_1)continue;
        out.push_back(&(this->*member));
    }
    for(auto member:optional_parameter_members)detail::push_optional(out,this->*member);
    return out;
}

inline std::vector<Parameter*> InstrumentBase::parameters() {
    std::vector<Parameter*> out = {&calib_d_to_tof_offset, &calib_d_to_tof_linear,
                                   &calib_d_to_tof_quadratic, &calib_d_to_tof_reciprocal,
                                   &setup_twotheta_bank};
    detail::push_optional(out, setup_wavelength);
    detail::push_optional(out, calib_twotheta_offset);
    detail::push_optional(out, calib_sample_displacement);
    detail::push_optional(out, calib_sample_transparency);
    detail::push_optional(out, setup_polarization_coefficient);  // , X-ray only
    detail::push_optional(out, setup_monochromator_twotheta);
    detail::push_optional(out, setup_wavelength_2);  // , X-ray only
    detail::push_optional(out, setup_wavelength_2_to_1_ratio);
    detail::push_optional(out, calib_d_to_tof_thermal_offset);
    detail::push_optional(out, calib_d_to_tof_thermal_linear);
    detail::push_optional(out, calib_d_to_tof_thermal_reciprocal);
    detail::push_optional(out, calib_crossover_position);
    detail::push_optional(out, calib_crossover_width);
    detail::push_optional(out, correction_calib_d_to_tof_linear);
    detail::push_optional(out, correction_calib_d_to_tof_quadratic);
    detail::push_optional(out, correction_calib_d_to_tof_thermal_offset);
    detail::push_optional(out, correction_calib_d_to_tof_thermal_linear);
    detail::push_optional(out, correction_calib_d_to_tof_thermal_reciprocal);
    detail::push_optional(out, correction_calib_crossover_position);
    detail::push_optional(out, correction_calib_crossover_width);
    return out;
}
inline std::vector<Parameter*> ExtinctionBase::parameters() {
    std::vector<Parameter*> out;
    detail::push_optional(out, domain_radius);
    detail::push_optional(out, mosaic_spread);
    detail::push_optional(out, crystal_radius);
    detail::push_optional(out, coefficient);
    for (OptionalParameter* term :
         {&coefficient_11, &coefficient_22, &coefficient_33, &coefficient_12, &coefficient_13, &coefficient_23}) {
        detail::push_optional(out, *term);
    }
    return out;
}
inline std::vector<Parameter*> ExperimentBase::broadening_parameters(const std::string& structure_id) {
    const std::string key = datablock_key(structure_id, "structure");
    std::vector<Parameter*> out;
    for (const std::shared_ptr<MicrostructureShape>& row : microstructure_shape) {
        if (datablock_key(row->structure_id, "structure") == key) {
            for (Parameter* parameter : row->parameters()) out.push_back(parameter);
        }
    }
    for (const std::shared_ptr<SampleBroadening>& row : sample_broadening) {
        if (datablock_key(row->structure_id, "structure") == key) {
            for (Parameter* parameter : row->parameters()) out.push_back(parameter);
        }
    }
    for (const std::shared_ptr<SizeCoefficient>& row : size_coefficients) {
        if (datablock_key(row->structure_id.value(), "structure") == key) out.push_back(&row->value);
    }
    for (const std::shared_ptr<StrainCoefficient>& row : strain_coefficients) {
        if (datablock_key(row->structure_id.value(), "structure") == key) out.push_back(&row->value);
    }
    return out;
}
inline std::vector<Parameter*> AbsorptionBase::parameters() {
    std::vector<Parameter*> out;
    // Same FIRST field order, also used by the narrow prepared family transfer.
    for(auto member:optional_parameter_members)detail::push_optional(out,this->*member);
    return out;
}
inline std::vector<Parameter*> SurfaceRoughnessBase::parameters() {
    std::vector<Parameter*> out;
    if (!declared()) return out;
    const bool suortti = type == "suortti";
    detail::push_optional(out, suortti ? suortti_a : pitschke_a);
    detail::push_optional(out, suortti ? suortti_b : pitschke_b);
    return out;
}
// The blocks in category order (peak, instrument, linked_structure, absorption), then the
// background points — the same elements in the same order as before the blocks carried their own.
// A zero offset: it belongs to each measurement (ADR-0129, I7).
inline bool is_zero_offset_tag(std::string_view tag) {
    return tag == "_instrument.calib_twotheta_offset" || tag == "_instrument.calib_d_to_tof_offset" ||
           tag == "_instrument.calib_d_to_tof_thermal_offset";
}

inline bool has_instrument_calibration(const ExperimentBase& experiment) {
    return !experiment.instrument_file_name.empty() || !experiment.instrument_file_items.empty() || experiment.peak.resolution_kind == "table";
}

// A profile change can drop or reinterpret instrument slots, so Python, which has no Undo, keeps the profile of an
// instrument file or table. The app allows it and names what the new profile does not use (ADR-0129).
inline std::string profile_change_refusal(const ExperimentBase& experiment) {
    if (!has_instrument_calibration(experiment)) return {};
    return "experiment '" + experiment.name + "': choose a new experiment to change the calibrated peak profile";
}

inline std::vector<Parameter*> ExperimentBase::parameters() {
    std::vector<Parameter*> out = peak.parameters();
    for (Parameter* parameter : instrument.parameters()) {
        out.push_back(parameter);
    }
    for (const std::shared_ptr<LinkedStructure>& link : linked_structures) {
        out.push_back(&link->scale);
        if (link->has_extinction()) out.push_back(&link->extinction);
    }
    for (Parameter* parameter : absorption.parameters()) {
        out.push_back(parameter);
    }
    for (Parameter* parameter : surface_roughness.parameters()) {
        out.push_back(parameter);
    }
    for (Parameter* parameter : extinction.parameters()) {
        out.push_back(parameter);
    }
    for (const std::shared_ptr<PrefOrient>& row : preferred_orientation) {
        for (Parameter* parameter : row->parameters()) {
            out.push_back(parameter);
        }
    }
    for (const std::shared_ptr<MicrostructureShape>& row : microstructure_shape) {
        for (Parameter* parameter : row->parameters()) {
            out.push_back(parameter);
        }
    }
    for (const std::shared_ptr<SampleBroadening>& row : sample_broadening) {
        for (Parameter* parameter : row->parameters()) {
            out.push_back(parameter);
        }
    }
    for (const std::shared_ptr<SizeCoefficient>& row : size_coefficients) {
        out.push_back(&row->value);
    }
    for (const std::shared_ptr<StrainCoefficient>& row : strain_coefficients) {
        out.push_back(&row->value);
    }
    for (const std::shared_ptr<LineSegment>& point : background) {
        out.push_back(&point->intensity);
    }
    for (const std::shared_ptr<PolynomialTerm>& term : background_terms) {
        out.push_back(&term->coef);
    }
    for (const std::shared_ptr<ExtractedIntensity>& row : extracted_intensities) {
        out.push_back(&row->f_squared);
    }
    for (const std::shared_ptr<SpecialReflection>& row : special_reflections) {
        for (Parameter* parameter : row->parameters()) out.push_back(parameter);
    }
    return out;
}
inline LinkedStructure& ExperimentBase::linked_structure() {
    if (linked_structures.empty()) {
        throw std::out_of_range("experiment '" + name.value() + "' links no structure");
    }
    if (linked_structures.size() > 1) {
        throw std::invalid_argument("experiment '" + name.value() + "' links " +
                                    std::to_string(linked_structures.size()) +
                                    " structures; name one through linked_structures");
    }
    return *linked_structures.front();
}
inline const LinkedStructure& ExperimentBase::linked_structure() const {
    if (linked_structures.empty()) {
        throw std::out_of_range("experiment '" + name.value() + "' links no structure");
    }
    if (linked_structures.size() > 1) {
        throw std::invalid_argument("experiment '" + name.value() + "' links " +
                                    std::to_string(linked_structures.size()) +
                                    " structures; name one through linked_structures");
    }
    return *linked_structures.front();
}
// The constant-wavelength token/slot rule: an experiment holds exactly the peak slots
// its declared profile carries. Empty when it does, else what is wrong. The conversion for
// calculation, fitting and saving and the free walks refuse a block that does not, so no slot is
// dropped or read as another profile's.
// The profile an experiment's peak declares: its type, or the beam mode's default when it names none
// (the TCH pseudo-Voigt for constant wavelength, Jorgensen for time of flight).
inline std::string_view effective_peak_type_view(const ExperimentBase& experiment) {
    if(experiment.peak.type)return *experiment.peak.type;
    return experiment.effective_beam_mode()==BeamModeEnum::CONSTANT_WAVELENGTH?"cwl_tch_pseudo_voigt":"tof_jorgensen";
}
inline std::string effective_peak_type(const ExperimentBase& experiment) {
    return std::string(effective_peak_type_view(experiment));
}

// Whether a time-of-flight experiment's fourth peak slot is Ikeda-Carpenter's storage constant kappa rather than
// beta_1. The declared profile decides; a kappa missing on Ikeda-Carpenter, or engaged on another profile, refuses,
// since the slot would otherwise be read, fitted or saved as the other quantity.
inline bool ikeda_carpenter_slot(const ExperimentBase& experiment) {
    const bool declared = effective_peak_type_view(experiment) == "tof_ikeda_carpenter";
    if (declared != experiment.peak.storage_kappa.has_value()) {
        throw std::invalid_argument("experiment '" + experiment.name + "': " +
                                    (declared ? "peak type tof_ikeda_carpenter has no storage_kappa"
                                              : "storage_kappa is set but the peak type is " +
                                                    effective_peak_type(experiment)));
    }
    return declared;
}

namespace detail {
// The constant-wavelength peak slots: each field, the metadata its parameter carries, and its tag.
struct CwlPeakSlot {
    OptionalParameter PeakBase::* field;
    const ParameterSpec* spec;
    const char* tag;
};
// ADR-0129: the instrument resolution items edi adds, each with its metadata, tag and family. A family is engaged
// whole: the crossover items under the crossover law, a correction category's list when the block declares one of
// its items (CW: the U V W X Y list; TOF: the rates and widths, plus the crossover items' under that law).
enum class ResolutionFamily : std::uint8_t { Crossover, CorrectionTof, CorrectionCwl, CorrectionCrossover };
template <class Owner>
struct ResolutionSlot {
    OptionalParameter Owner::* field;
    const ParameterSpec* spec;
    const char* tag;
    ResolutionFamily family;
};
inline const std::array<ResolutionSlot<PeakBase>, 31>& peak_resolution_slots() {
    static const std::array<ResolutionSlot<PeakBase>, 31> slots_table{{
        {&PeakBase::rise_time_epithermal_0, &spec::peak_rise_time_epithermal_0, "_instrument_profile.rise_time_epithermal_0", ResolutionFamily::Crossover},
        {&PeakBase::decay_time_epithermal_0, &spec::peak_decay_time_epithermal_0, "_instrument_profile.decay_time_epithermal_0", ResolutionFamily::Crossover},
        {&PeakBase::rise_time_epithermal_1, &spec::peak_rise_time_epithermal_1, "_instrument_profile.rise_time_epithermal_1", ResolutionFamily::Crossover},
        {&PeakBase::decay_time_epithermal_1, &spec::peak_decay_time_epithermal_1, "_instrument_profile.decay_time_epithermal_1", ResolutionFamily::Crossover},
        {&PeakBase::rise_time_thermal_0, &spec::peak_rise_time_thermal_0, "_instrument_profile.rise_time_thermal_0", ResolutionFamily::Crossover},
        {&PeakBase::decay_time_thermal_0, &spec::peak_decay_time_thermal_0, "_instrument_profile.decay_time_thermal_0", ResolutionFamily::Crossover},
        {&PeakBase::rise_time_thermal_1, &spec::peak_rise_time_thermal_1, "_instrument_profile.rise_time_thermal_1", ResolutionFamily::Crossover},
        {&PeakBase::decay_time_thermal_1, &spec::peak_decay_time_thermal_1, "_instrument_profile.decay_time_thermal_1", ResolutionFamily::Crossover},
        {&PeakBase::correction_rise_alpha_0, &spec::peak_correction_rise_alpha_0, "_peak_correction.rise_alpha_0", ResolutionFamily::CorrectionTof},
        {&PeakBase::correction_rise_alpha_1, &spec::peak_correction_rise_alpha_1, "_peak_correction.rise_alpha_1", ResolutionFamily::CorrectionTof},
        {&PeakBase::correction_decay_beta_0, &spec::peak_correction_decay_beta_0, "_peak_correction.decay_beta_0", ResolutionFamily::CorrectionTof},
        {&PeakBase::correction_decay_beta_1, &spec::peak_correction_decay_beta_1, "_peak_correction.decay_beta_1", ResolutionFamily::CorrectionTof},
        {&PeakBase::correction_broad_gauss_sigma_0, &spec::peak_correction_broad_gauss_sigma_0, "_peak_correction.broad_gauss_sigma_0", ResolutionFamily::CorrectionTof},
        {&PeakBase::correction_broad_gauss_sigma_1, &spec::peak_correction_broad_gauss_sigma_1, "_peak_correction.broad_gauss_sigma_1", ResolutionFamily::CorrectionTof},
        {&PeakBase::correction_broad_gauss_sigma_2, &spec::peak_correction_broad_gauss_sigma_2, "_peak_correction.broad_gauss_sigma_2", ResolutionFamily::CorrectionTof},
        {&PeakBase::correction_broad_lorentz_gamma_0, &spec::peak_correction_broad_lorentz_gamma_0, "_peak_correction.broad_lorentz_gamma_0", ResolutionFamily::CorrectionTof},
        {&PeakBase::correction_broad_lorentz_gamma_1, &spec::peak_correction_broad_lorentz_gamma_1, "_peak_correction.broad_lorentz_gamma_1", ResolutionFamily::CorrectionTof},
        {&PeakBase::correction_broad_lorentz_gamma_2, &spec::peak_correction_broad_lorentz_gamma_2, "_peak_correction.broad_lorentz_gamma_2", ResolutionFamily::CorrectionTof},
        {&PeakBase::correction_broad_gauss_u, &spec::peak_correction_broad_gauss_u, "_peak_correction.broad_gauss_u", ResolutionFamily::CorrectionCwl},
        {&PeakBase::correction_broad_gauss_v, &spec::peak_correction_broad_gauss_v, "_peak_correction.broad_gauss_v", ResolutionFamily::CorrectionCwl},
        {&PeakBase::correction_broad_gauss_w, &spec::peak_correction_broad_gauss_w, "_peak_correction.broad_gauss_w", ResolutionFamily::CorrectionCwl},
        {&PeakBase::correction_broad_lorentz_x, &spec::peak_correction_broad_lorentz_x, "_peak_correction.broad_lorentz_x", ResolutionFamily::CorrectionCwl},
        {&PeakBase::correction_broad_lorentz_y, &spec::peak_correction_broad_lorentz_y, "_peak_correction.broad_lorentz_y", ResolutionFamily::CorrectionCwl},
        {&PeakBase::correction_rise_time_epithermal_0, &spec::peak_correction_rise_time_epithermal_0, "_peak_correction.rise_time_epithermal_0", ResolutionFamily::CorrectionCrossover},
        {&PeakBase::correction_decay_time_epithermal_0, &spec::peak_correction_decay_time_epithermal_0, "_peak_correction.decay_time_epithermal_0", ResolutionFamily::CorrectionCrossover},
        {&PeakBase::correction_rise_time_epithermal_1, &spec::peak_correction_rise_time_epithermal_1, "_peak_correction.rise_time_epithermal_1", ResolutionFamily::CorrectionCrossover},
        {&PeakBase::correction_decay_time_epithermal_1, &spec::peak_correction_decay_time_epithermal_1, "_peak_correction.decay_time_epithermal_1", ResolutionFamily::CorrectionCrossover},
        {&PeakBase::correction_rise_time_thermal_0, &spec::peak_correction_rise_time_thermal_0, "_peak_correction.rise_time_thermal_0", ResolutionFamily::CorrectionCrossover},
        {&PeakBase::correction_decay_time_thermal_0, &spec::peak_correction_decay_time_thermal_0, "_peak_correction.decay_time_thermal_0", ResolutionFamily::CorrectionCrossover},
        {&PeakBase::correction_rise_time_thermal_1, &spec::peak_correction_rise_time_thermal_1, "_peak_correction.rise_time_thermal_1", ResolutionFamily::CorrectionCrossover},
        {&PeakBase::correction_decay_time_thermal_1, &spec::peak_correction_decay_time_thermal_1, "_peak_correction.decay_time_thermal_1", ResolutionFamily::CorrectionCrossover},
    }};
    return slots_table;
}
inline const std::array<ResolutionSlot<InstrumentBase>, 12>& instrument_resolution_slots() {
    static const std::array<ResolutionSlot<InstrumentBase>, 12> slots_table{{
        {&InstrumentBase::calib_d_to_tof_thermal_offset, &spec::instrument_calib_d_to_tof_thermal_offset, "_instrument.calib_d_to_tof_thermal_offset", ResolutionFamily::Crossover},
        {&InstrumentBase::calib_d_to_tof_thermal_linear, &spec::instrument_calib_d_to_tof_thermal_linear, "_instrument.calib_d_to_tof_thermal_linear", ResolutionFamily::Crossover},
        {&InstrumentBase::calib_d_to_tof_thermal_reciprocal, &spec::instrument_calib_d_to_tof_thermal_reciprocal, "_instrument.calib_d_to_tof_thermal_reciprocal", ResolutionFamily::Crossover},
        {&InstrumentBase::calib_crossover_position, &spec::instrument_calib_crossover_position, "_instrument.calib_crossover_position", ResolutionFamily::Crossover},
        {&InstrumentBase::calib_crossover_width, &spec::instrument_calib_crossover_width, "_instrument.calib_crossover_width", ResolutionFamily::Crossover},
        {&InstrumentBase::correction_calib_d_to_tof_linear, &spec::instrument_correction_calib_d_to_tof_linear, "_instrument_correction.calib_d_to_tof_linear", ResolutionFamily::CorrectionTof},
        {&InstrumentBase::correction_calib_d_to_tof_quadratic, &spec::instrument_correction_calib_d_to_tof_quadratic, "_instrument_correction.calib_d_to_tof_quadratic", ResolutionFamily::CorrectionTof},
        {&InstrumentBase::correction_calib_d_to_tof_thermal_offset, &spec::instrument_correction_calib_d_to_tof_thermal_offset, "_instrument_correction.calib_d_to_tof_thermal_offset", ResolutionFamily::CorrectionCrossover},
        {&InstrumentBase::correction_calib_d_to_tof_thermal_linear, &spec::instrument_correction_calib_d_to_tof_thermal_linear, "_instrument_correction.calib_d_to_tof_thermal_linear", ResolutionFamily::CorrectionCrossover},
        {&InstrumentBase::correction_calib_d_to_tof_thermal_reciprocal, &spec::instrument_correction_calib_d_to_tof_thermal_reciprocal, "_instrument_correction.calib_d_to_tof_thermal_reciprocal", ResolutionFamily::CorrectionCrossover},
        {&InstrumentBase::correction_calib_crossover_position, &spec::instrument_correction_calib_crossover_position, "_instrument_correction.calib_crossover_position", ResolutionFamily::CorrectionCrossover},
        {&InstrumentBase::correction_calib_crossover_width, &spec::instrument_correction_calib_crossover_width, "_instrument_correction.calib_crossover_width", ResolutionFamily::CorrectionCrossover},
    }};
    return slots_table;
}
inline const std::array<CwlPeakSlot, 15>& cwl_peak_slots() {
    static const std::array<CwlPeakSlot, 15> slots_table{{
        {&PeakBase::broad_gauss_u, &spec::peak_broad_gauss_u, "_instrument_profile.broad_gauss_u"},
        {&PeakBase::broad_gauss_v, &spec::peak_broad_gauss_v, "_instrument_profile.broad_gauss_v"},
        {&PeakBase::broad_gauss_w, &spec::peak_broad_gauss_w, "_instrument_profile.broad_gauss_w"},
        {&PeakBase::broad_lorentz_x, &spec::peak_broad_lorentz_x, "_instrument_profile.broad_lorentz_x"},
        {&PeakBase::broad_lorentz_y, &spec::peak_broad_lorentz_y, "_instrument_profile.broad_lorentz_y"},
        {&PeakBase::broad_lorentz_z, &spec::peak_broad_lorentz_z, "_instrument_profile.broad_lorentz_z"},
        {&PeakBase::mixing_eta_0, &spec::peak_mixing_eta_0, "_peak_profile.mixing_eta_0"},
        {&PeakBase::mixing_eta_1, &spec::peak_mixing_eta_1, "_peak_profile.mixing_eta_1"},
        {&PeakBase::asym_fcj_1, &spec::peak_asym_fcj_1, "_instrument_profile.asym_fcj_sl"},
        {&PeakBase::asym_fcj_2, &spec::peak_asym_fcj_2, "_instrument_profile.asym_fcj_dl"},
        {&PeakBase::asym_beba_a0, &spec::peak_asym_beba_a0, "_instrument_profile.asym_bb_a0"},
        {&PeakBase::asym_beba_b0, &spec::peak_asym_beba_b0, "_instrument_profile.asym_bb_b0"},
        {&PeakBase::asym_beba_a1, &spec::peak_asym_beba_a1, "_instrument_profile.asym_bb_a1"},
        {&PeakBase::asym_beba_b1, &spec::peak_asym_beba_b1, "_instrument_profile.asym_bb_b1"},
        {&PeakBase::asym_beba_limit, &spec::peak_asym_beba_limit, "_instrument_profile.asym_bb_limit"},
    }};
    return slots_table;
}
}  // namespace detail

// A peak slot's metadata is the slot's own: a parameter without any takes it, so every handle to the
// slot classes it as the slot is (the limit angle fixed, a coefficient refinable). One carrying
// another slot's metadata is refused by peak_slots_mismatch.
inline void canonicalize_peak_specs(PeakBase& peak) {
    // A TCH profile always holds Z, 0 unless the source set it.
    if (peak.broad_lorentz_x && !peak.broad_lorentz_z) {
        peak.broad_lorentz_z = Parameter{};
    }
    for (const detail::CwlPeakSlot& slot : detail::cwl_peak_slots()) {
        OptionalParameter& field = peak.*slot.field;
        if (field.has_value() && field->spec == nullptr) {
            field->spec = slot.spec;
        }
    }
}

// The constant-wavelength token/slot rule: an experiment holds no peak slot its declared profile
// does not carry, and every one the profile requires (U, V, W, and X, Y on the TCH pair). A carried
// optional slot (the mixing and the asymmetry) may be absent and reads as its default. A slot's
// parameter carries no other slot's metadata. Empty when the block fits, else what is wrong. The
// conversion for calculation, fitting and saving and the free walks refuse a block that does not, so
// no slot is dropped, read as another profile's, or classed by another slot's metadata.
inline std::string peak_slots_mismatch(const ExperimentBase& experiment) {
    // A single crystal has no peak profile.
    if (experiment.effective_beam_mode() != BeamModeEnum::CONSTANT_WAVELENGTH || experiment.reflections) {
        return {};
    }
    const std::string declared = effective_peak_type(experiment);
    const CwlProfileSlots profile = cwl_profile_slots(declared);
    const std::string where = "experiment '" + experiment.name.value() + "': ";
    for (const detail::CwlPeakSlot& slot : detail::cwl_peak_slots()) {
        const OptionalParameter& field = experiment.peak.*slot.field;
        const std::string tag = slot.tag;
        const bool lorentz = tag == "_instrument_profile.broad_lorentz_x" || tag == "_instrument_profile.broad_lorentz_y" ||
                             tag == "_instrument_profile.broad_lorentz_z";
        const bool carried = tag.rfind("_instrument_profile.broad_gauss_", 0) == 0 ? true
                             : lorentz                                  ? profile.lorentz_xy
                             : tag.rfind("_peak_profile.mixing_eta_", 0) == 0   ? profile.mixing_eta
                             : tag.rfind("_instrument_profile.asym_fcj_", 0) == 0     ? profile.fcj
                                                                        : profile.beba;
        // Z is optional, 0 when absent.
        const bool required = tag.rfind("_instrument_profile.broad_gauss_", 0) == 0 ||
                              (lorentz && profile.lorentz_xy && tag != "_instrument_profile.broad_lorentz_z");
        if (field.has_value() && !carried) {
            std::string message = where;
            message.append(tag).append(" is not a parameter of _peak_profile.function '").append(declared);
            message.append("': each profile carries only its own parameters");
            return message;
        }
        if (!field.has_value() && required) {
            std::string message = where;
            message.append("_peak_profile.function '").append(declared).append("' requires ").append(tag);
            return message;
        }
        if (field.has_value() && field->spec != nullptr && field->spec != slot.spec) {
            std::string message = where;
            message.append("the peak profile parameter ").append(tag).append(" carries the metadata of '");
            message.append(field->spec->name).append("', another parameter");
            return message;
        }
    }
    return {};
}
inline void require_peak_slots_fit_type(const ExperimentBase& experiment) {
    if (const std::string mismatch = peak_slots_mismatch(experiment); !mismatch.empty()) {
        throw std::invalid_argument(mismatch);
    }
}
inline std::vector<Parameter*> ExperimentBase::free_parameters() {
    canonicalize_peak_specs(peak);
    require_peak_slots_fit_type(*this);
    std::vector<Parameter*> out = detail::free_of(parameters());
    // The limit angle is a descriptor (ADR-0053), known by its slot whatever it carries.
    if (peak.asym_beba_limit) {
        std::erase(out, &*peak.asym_beba_limit);
    }
    return out;
}
inline std::vector<Parameter*> Project::parameters() {
    std::vector<Parameter*> out;
    for (const std::shared_ptr<Structure>& structure : structures) {
        for (Parameter* parameter : structure->parameters()) {
            out.push_back(parameter);
        }
    }
    for (const std::shared_ptr<BraggPdExperiment>& experiment : experiments) {
        for (Parameter* parameter : experiment->parameters()) {
            out.push_back(parameter);
        }
    }
    return out;
}
inline bool Project::structure_hidden(const std::string& name) const {
    // With no experiment every structure is shown; with one, only what an enabled link reads, as the fit counts it.
    if (experiments.empty()) return false;
    const bool lone = structures.size() == 1 && structures.front()->name.value() == name;
    for (const std::shared_ptr<BraggPdExperiment>& experiment : experiments) {
        for (const std::shared_ptr<LinkedStructure>& link : experiment->linked_structures) {
            const std::string& linked = link->structure_id.value();
            // A lone link reads as the lone structure, as crysta resolves it.
            const bool names =
                linked == name || (lone && (linked.empty() || experiment->linked_structures.size() == 1));
            if (names && link->enabled.get()) return false;
        }
    }
    return true;
}
inline std::vector<const Parameter*> Project::hidden_parameters() {
    std::vector<const Parameter*> hidden;
    for (const std::shared_ptr<BraggPdExperiment>& experiment : experiments) {
        for (const std::shared_ptr<LinkedStructure>& link : experiment->linked_structures) {
            if (link->enabled.get()) continue;
            hidden.push_back(&link->scale);
            if (link->has_extinction()) hidden.push_back(&link->extinction);
            for (const std::shared_ptr<PrefOrient>& row : experiment->preferred_orientation) {
                if (row->structure_id.value() == link->structure_id.value()) {
                    hidden.push_back(&row->march_r);
                    hidden.push_back(&row->march_random_fract);
                }
            }
            for (Parameter* parameter : experiment->broadening_parameters(link->structure_id.value())) {
                hidden.push_back(parameter);
            }
        }
    }
    for (const std::shared_ptr<Structure>& structure : structures) {
        if (!structure_hidden(structure->name.value())) continue;
        for (Parameter* parameter : structure->parameters()) hidden.push_back(parameter);
    }
    return hidden;
}
// The free parameters a fit refines: what no enabled phase reads is left out — a disabled link's
// scale and texture, and every parameter of a structure no enabled link names (crysta's rule), unless a constraint
// carries it into the calculation.
inline std::vector<Parameter*> Project::free_parameters() {
    for (const std::shared_ptr<BraggPdExperiment>& experiment : experiments) {
        canonicalize_peak_specs(experiment->peak);
        require_peak_slots_fit_type(*experiment);
    }
    std::vector<const Parameter*> idle;
    std::vector<std::string> used;
    for (const std::shared_ptr<BraggPdExperiment>& experiment : experiments) {
        for (const std::shared_ptr<LinkedStructure>& link : experiment->linked_structures) {
            const std::string key = datablock_key(link->structure_id, "structure");
            if (link->enabled.get()) {
                used.push_back(structures.size() == 1 && experiment->linked_structures.size() == 1
                                   ? datablock_key(structures.front()->name, "structure")
                                   : key);
                continue;
            }
            idle.push_back(&link->scale);
            if (link->has_extinction()) idle.push_back(&link->extinction);
            for (const std::shared_ptr<PrefOrient>& row : experiment->preferred_orientation) {
                if (datablock_key(row->structure_id, "structure") == key) {
                    idle.push_back(&row->march_r);
                    idle.push_back(&row->march_random_fract);
                }
            }
            for (Parameter* parameter : experiment->broadening_parameters(link->structure_id.value())) {
                idle.push_back(parameter);
            }
        }
    }
    for (const std::shared_ptr<BraggPdExperiment>& experiment : experiments) {
        if (experiment->peak.asym_beba_limit) {  // a fixed setting, known by its slot
            idle.push_back(&*experiment->peak.asym_beba_limit);
        }
    }
    if (!experiments.empty()) {
        for (const std::shared_ptr<Structure>& structure : structures) {
            if (std::find(used.begin(), used.end(), datablock_key(structure->name, "structure")) == used.end()) {
                for (Parameter* parameter : structure->parameters()) {
                    idle.push_back(parameter);
                }
            }
        }
    }
    // What crysta's fit leaves out of a free set under Le Bail or Pawley is crysta's to say (edi ADR-0114): the
    // parameters it marks idle, such as such a structure's atoms and its links' scales, keep their flags but are not
    // fitted. A project whose structures are all Rietveld keeps the rule above alone.
    const bool extracting = std::any_of(structures.begin(), structures.end(), [](const auto& structure) {
        try {
            return extracts_intensities(*structure);
        } catch (const std::exception&) {  // an unknown token: the fit refuses it by name
            return false;
        }
    });
    // A constraint can set a parameter the fit reads from one of a disabled phase, which crysta then fits: its marks
    // say which.
    const bool related = std::any_of(constraints.begin(), constraints.end(),
                                     [](const auto& constraint) { return constraint->enabled.get(); }) &&
                         std::any_of(idle.begin(), idle.end(),
                                     [](const Parameter* parameter) { return parameter->free.get(); });
    if (extracting || related) {
        refresh_fittability(*this);
    }
    std::vector<Parameter*> out;
    for (Parameter* parameter : detail::free_of(parameters())) {
        if (extracting && parameter->fit_idle) continue;
        if (std::find(idle.begin(), idle.end(), parameter) != idle.end() &&
            !(related && parameter->fit_blocker == FitBlocker::None)) {
            continue;
        }
        out.push_back(parameter);
    }
    return out;
}
inline bool Project::anything_to_fit() {
    const std::vector<Parameter*> free = free_parameters();
    return std::any_of(free.begin(), free.end(),
                       [](const Parameter* parameter) { return parameter->spec != &spec::extracted_intensity_f_squared; });
}

// Point every parameter a node holds at its category's row link, so its Python handle answers
// `is_attached` and refuses writes once the row is removed. Each Python path that hands out a
// parameter calls this, or points the one it returns, first: a parameter engaged after its row was
// linked (a presence-created optional) is then covered too.
namespace detail {
template <typename Category>
inline void point_at_row(Category& category) {
    for (Parameter* parameter : category.parameters()) {
        parameter->category.point_at(category.row);
    }
}
inline void point_parameters(Cell& cell) {
    point_at_row(cell);
    // Every handle to a cell parameter, from a named field or any parameter walk, knows its cell,
    // so an edit is checked against the structure's operators the same way (edi ADR-0078).
    for (Parameter* parameter : cell.parameters()) {
        parameter->category.held_by(cell);
    }
}
inline void point_parameters(AtomSite& site) {
    point_at_row(site);
    for (Parameter* parameter : site.parameters()) {
        parameter->category.held_by(site);
    }
}
inline void point_parameters(AtomSiteAniso& tensor) { point_at_row(tensor); }
inline void point_parameters(AtomSiteMoment& moment) { point_at_row(moment); }
inline void point_parameters(MagneticFormFactor& row) { point_at_row(row); }
inline void point_parameters(ModeAmplitude& row) { point_at_row(row); }
inline void point_parameters(LineSegment& point) { point_at_row(point); }
inline void point_parameters(PolynomialTerm& term) { point_at_row(term); }
inline void point_parameters(PrefOrient& row) { point_at_row(row); }
inline void point_parameters(SampleBroadening& row) { point_at_row(row); }
inline void point_parameters(MicrostructureShape& row) { point_at_row(row); }
inline void point_parameters(SizeCoefficient& row) { point_at_row(row); }
inline void point_parameters(StrainCoefficient& row) { point_at_row(row); }
inline void point_parameters(LinkedStructure& link) { point_at_row(link); }
inline void point_parameters(ExtractedIntensity& row) { point_at_row(row); }
inline void point_parameters(SpecialReflection& row) { point_at_row(row); }
inline void point_parameters(PeakBase& peak) { point_at_row(peak); }
inline void point_parameters(InstrumentBase& instrument) { point_at_row(instrument); }
inline void point_parameters(AbsorptionBase& absorption) { point_at_row(absorption); }
inline void point_parameters(SurfaceRoughnessBase& roughness) { point_at_row(roughness); }
inline void point_parameters(ExtinctionBase& extinction) { point_at_row(extinction); }
inline void point_parameters(Structure& structure) {
    point_parameters(structure.cell);
    for (const std::shared_ptr<AtomSite>& site : structure.atom_sites) {
        point_parameters(*site);
    }
    for (const std::shared_ptr<AtomSiteAniso>& tensor : structure.atom_site_aniso) {
        point_parameters(*tensor);
    }
    for (const std::shared_ptr<AtomSiteMoment>& moment : structure.atom_site_moment) {
        point_parameters(*moment);
    }
    for (const std::shared_ptr<MagneticFormFactor>& row : structure.magnetic_form_factors) {
        point_parameters(*row);
    }
    for (const std::shared_ptr<ModeAmplitude>& row : structure.mode_amplitudes) {
        point_parameters(*row);
    }
}
inline void point_parameters(ExperimentBase& experiment) {
    point_parameters(experiment.peak);
    point_parameters(experiment.instrument);
    for (Parameter* parameter : experiment.instrument.parameters()) {
        parameter->category.held_by(experiment);
    }
    for (const std::shared_ptr<LinkedStructure>& link : experiment.linked_structures) {
        point_parameters(*link);
    }
    point_parameters(experiment.absorption);
    point_parameters(experiment.surface_roughness);
    point_parameters(experiment.extinction);
    for (const std::shared_ptr<PrefOrient>& row : experiment.preferred_orientation) {
        point_parameters(*row);
    }
    for (const std::shared_ptr<MicrostructureShape>& row : experiment.microstructure_shape) {
        point_parameters(*row);
    }
    for (const std::shared_ptr<SampleBroadening>& row : experiment.sample_broadening) {
        point_parameters(*row);
    }
    for (const std::shared_ptr<SizeCoefficient>& row : experiment.size_coefficients) {
        point_parameters(*row);
    }
    for (const std::shared_ptr<StrainCoefficient>& row : experiment.strain_coefficients) {
        point_parameters(*row);
    }
    for (const std::shared_ptr<LineSegment>& point : experiment.background) {
        point_parameters(*point);
    }
    for (const std::shared_ptr<PolynomialTerm>& term : experiment.background_terms) {
        point_parameters(*term);
    }
    for (const std::shared_ptr<ExtractedIntensity>& row : experiment.extracted_intensities) {
        point_parameters(*row);
    }
    for (const std::shared_ptr<SpecialReflection>& row : experiment.special_reflections) {
        point_parameters(*row);
    }
}
inline void point_parameters(Project& project) {
    for (const std::shared_ptr<Structure>& structure : project.structures) {
        point_parameters(*structure);
    }
    for (const std::shared_ptr<BraggPdExperiment>& experiment : project.experiments) {
        point_parameters(*experiment);
    }
}
}  // namespace detail

// Presence-created parameters (the CW scalars, the absorption pair) attach their spec at their
// creation boundary: io.cpp's require_spec_parameter/find_spec_parameter on `.edi` load, and
// the bindings' def_optional_parameter_field setter on Python assignment. An engaged optional
// is therefore never spec-less.

}  // namespace edi

#endif  // EDI_MODEL_HPP
