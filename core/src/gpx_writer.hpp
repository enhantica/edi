// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

// Writes the records of a GSAS-II project file: Python pickles at protocol 2 holding plain values, NumPy arrays and
// GSAS-II's variable names, the subset gpx_records.hpp reads back. Nothing here names a callable other than those
// layouts, so GSAS-II's own reader, which refuses any other, accepts every file this writes.
namespace edi::gpx::out {

struct Object;
using Items = std::vector<Object>;

struct List {
    Items items;
};
struct Tuple {
    Items items;
};
struct Dict {
    std::vector<std::pair<Object, Object>> items;
};
// A NumPy array of 8-byte floats (`f8`), 4-byte integers (`i4`) or booleans (`b1`), in C order. With a mask it is a
// NumPy masked array, a true mask element hiding its value.
struct Array {
    std::string dtype = "f8";
    std::vector<std::size_t> shape;
    std::vector<double> values;
    std::optional<std::vector<bool>> mask;
};
struct Object {
    using Value = std::variant<std::monostate, bool, std::int64_t, double, std::string, List, Tuple, Dict, Array>;
    Value value;
    bool variable = false;  // a Dict that is the state of a GSAS-II G2VarObj (see variable())

    Object() = default;
    Object(std::nullptr_t) {}
    Object(bool b) : value(b) {}
    Object(int i) : value(static_cast<std::int64_t>(i)) {}
    Object(long i) : value(static_cast<std::int64_t>(i)) {}
    Object(long long i) : value(static_cast<std::int64_t>(i)) {}
    Object(unsigned long i) : value(static_cast<std::int64_t>(i)) {}
    Object(double d) : value(d) {}
    Object(const char* s) : value(std::string(s)) {}
    Object(std::string s) : value(std::move(s)) {}
    Object(List l) : value(std::move(l)) {}
    Object(Tuple t) : value(std::move(t)) {}
    Object(Dict d) : value(std::move(d)) {}
    Object(Array a) : value(std::move(a)) {}
};

// GSAS-II's G2VarObj: `name` of the phase, histogram and atom given by their random ids, "*" for every one, or none.
Object variable(Object phase, Object histogram, std::string name, Object atom);

// A list or a tuple of numbers.
List numbers(const std::vector<double>& values);
Tuple number_tuple(const std::vector<double>& values);

// One pickle of `object`, protocol 2, ending with STOP.
std::string pickle(const Object& object);

// A project file: one pickle per top-level tree item, each a list of [name, data] pairs, the item's own first.
struct TreeItem {
    std::string name;
    Object data;
    std::vector<std::pair<std::string, Object>> children;
};
std::string project_file(const std::vector<TreeItem>& items);

}  // namespace edi::gpx::out
