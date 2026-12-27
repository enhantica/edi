// SPDX-License-Identifier: BSD-3-Clause
#include "gpx_writer.hpp"

#include <bit>
#include <cstring>
#include <stdexcept>

namespace edi::gpx::out {
namespace {

// The opcodes of pickle protocol 2 that these records use (Python's Lib/pickle.py names them).
constexpr char kProto = '\x80';
constexpr char kStop = '.';
constexpr char kMark = '(';
constexpr char kNone = 'N';
constexpr char kTrue = '\x88';
constexpr char kFalse = '\x89';
constexpr char kByte = 'K';
constexpr char kShort = 'M';
constexpr char kInt = 'J';
constexpr char kLong = '\x8a';
constexpr char kFloat = 'G';
constexpr char kUnicode = 'X';
constexpr char kEmptyList = ']';
constexpr char kAppends = 'e';
constexpr char kEmptyTuple = ')';
constexpr char kTuple = 't';
constexpr char kTuple1 = '\x85';
constexpr char kTuple2 = '\x86';
constexpr char kTuple3 = '\x87';
constexpr char kEmptyDict = '}';
constexpr char kSetItems = 'u';
constexpr char kGlobal = 'c';
constexpr char kReduce = 'R';
constexpr char kBuild = 'b';
constexpr char kNewObj = '\x81';

class Pickler {
   public:
    std::string out;

    void object(const Object& item) {
        if (item.variable) return variable(std::get<Dict>(item.value));
        std::visit([this](const auto& value) { this->value(value); }, item.value);
    }

   private:
    void little(std::uint64_t value, int bytes) {
        for (int i = 0; i < bytes; ++i) out.push_back(static_cast<char>((value >> (8 * i)) & 0xff));
    }

    void value(std::monostate) { out.push_back(kNone); }
    void value(bool b) { out.push_back(b ? kTrue : kFalse); }
    void value(std::int64_t n) {
        if (n >= 0 && n < 0x100) {
            out.push_back(kByte);
            little(static_cast<std::uint64_t>(n), 1);
        } else if (n >= 0 && n < 0x10000) {
            out.push_back(kShort);
            little(static_cast<std::uint64_t>(n), 2);
        } else if (n >= INT32_MIN && n <= INT32_MAX) {
            out.push_back(kInt);
            little(static_cast<std::uint32_t>(static_cast<std::int32_t>(n)), 4);
        } else {
            // The fewest little-endian two's-complement bytes that keep the sign, as Python writes a long.
            int bytes = 8;
            while (bytes > 1) {
                // cppcheck-suppress shiftNegativeLHS ; a right shift keeps the sign, by the standard since C++20
                const std::int64_t shifted = n >> (8 * (bytes - 1) - 1);
                if (shifted != 0 && shifted != -1) break;
                --bytes;
            }
            out.push_back(kLong);
            out.push_back(static_cast<char>(bytes));
            little(static_cast<std::uint64_t>(n), bytes);
        }
    }
    void value(double d) {
        out.push_back(kFloat);
        const auto bits = std::bit_cast<std::uint64_t>(d);
        for (int i = 7; i >= 0; --i) out.push_back(static_cast<char>((bits >> (8 * i)) & 0xff));
    }
    void value(const std::string& text) {
        out.push_back(kUnicode);
        little(text.size(), 4);
        out += text;
    }
    void value(const List& list) {
        out.push_back(kEmptyList);
        if (list.items.empty()) return;
        out.push_back(kMark);
        for (const auto& item : list.items) object(item);
        out.push_back(kAppends);
    }
    void value(const Tuple& tuple) {
        const auto& items = tuple.items;
        if (items.empty()) {
            out.push_back(kEmptyTuple);
            return;
        }
        if (items.size() > 3) out.push_back(kMark);
        for (const auto& item : items) object(item);
        if (items.size() == 1) out.push_back(kTuple1);
        else if (items.size() == 2) out.push_back(kTuple2);
        else if (items.size() == 3) out.push_back(kTuple3);
        else out.push_back(kTuple);
    }
    void value(const Dict& dict) {
        out.push_back(kEmptyDict);
        if (dict.items.empty()) return;
        out.push_back(kMark);
        for (const auto& [key, item] : dict.items) {
            object(key);
            object(item);
        }
        out.push_back(kSetItems);
    }

    void global(std::string_view module, std::string_view name) {
        out.push_back(kGlobal);
        out.append(module);
        out.push_back('\n');
        out.append(name);
        out.push_back('\n');
    }
    // Python 3 bytes at protocol 2: `_codecs.encode(text, "latin1")`, the text holding one character per byte.
    void bytes(std::string_view raw) {
        if (raw.empty()) {
            global("__builtin__", "bytes");
            out.push_back(kEmptyTuple);
            out.push_back(kReduce);
            return;
        }
        std::string text;
        text.reserve(raw.size() * 2);
        for (const char ch : raw) {
            const auto c = static_cast<unsigned char>(ch);
            if (c < 0x80) {
                text.push_back(static_cast<char>(c));
            } else {
                text.push_back(static_cast<char>(0xc0 | (c >> 6)));
                text.push_back(static_cast<char>(0x80 | (c & 0x3f)));
            }
        }
        global("_codecs", "encode");
        value(text);
        value(std::string("latin1"));
        out.push_back(kTuple2);
        out.push_back(kReduce);
    }
    void dtype(const std::string& name) {
        global("numpy", "dtype");
        value(name);
        value(false);
        value(true);
        out.push_back(kTuple3);
        out.push_back(kReduce);
        // NumPy's dtype state: version 3, byte order, then no subarray, names, fields, sizes or flags.
        out.push_back(kMark);
        value(std::int64_t{3});
        value(std::string(name == "b1" ? "|" : "<"));
        value(std::monostate{});
        value(std::monostate{});
        value(std::monostate{});
        value(std::int64_t{-1});
        value(std::int64_t{-1});
        value(std::int64_t{0});
        out.push_back(kTuple);
        out.push_back(kBuild);
    }
    static std::string raw(const Array& array) {
        std::string data;
        if (array.dtype == "f8") {
            for (const double v : array.values) {
                const auto bits = std::bit_cast<std::uint64_t>(v);
                for (int i = 0; i < 8; ++i) data.push_back(static_cast<char>((bits >> (8 * i)) & 0xff));
            }
        } else if (array.dtype == "i4") {
            for (const double v : array.values) {
                const auto bits = static_cast<std::uint32_t>(static_cast<std::int32_t>(v));
                for (int i = 0; i < 4; ++i) data.push_back(static_cast<char>((bits >> (8 * i)) & 0xff));
            }
        } else if (array.dtype == "b1") {
            for (const double v : array.values) data.push_back(v != 0 ? '\x01' : '\x00');
        } else {
            throw std::invalid_argument("GPX writer: no array of type " + array.dtype);
        }
        return data;
    }
    void shape(const Array& array) {
        Tuple dims;
        for (const auto axis : array.shape) dims.items.emplace_back(static_cast<std::int64_t>(axis));
        value(dims);
    }
    void value(const Array& array) {
        std::size_t count = 1;
        for (const auto axis : array.shape) count *= axis;
        if (count != array.values.size() || (array.mask && array.mask->size() != count))
            throw std::invalid_argument("GPX writer: an array's shape does not match its values");
        if (array.mask) {
            // numpy.ma.core._mareconstruct(MaskedArray, ndarray, (0,), b"b"), then its state: version, shape,
            // dtype, Fortran order, data, mask and fill value.
            global("numpy.ma.core", "_mareconstruct");
            out.push_back(kMark);
            global("numpy.ma.core", "MaskedArray");
            global("numpy", "ndarray");
            value(Tuple{{Object(0)}});
            bytes("b");
            out.push_back(kTuple);
            out.push_back(kReduce);
            out.push_back(kMark);
            value(std::int64_t{1});
            shape(array);
            dtype(array.dtype);
            value(false);
            bytes(raw(array));
            std::string mask;
            for (const bool hidden : *array.mask) mask.push_back(hidden ? '\x01' : '\x00');
            bytes(mask);
            // The fill value NumPy gives a float array, as a NumPy scalar.
            global("numpy.core.multiarray", "scalar");
            dtype(array.dtype);
            bytes(raw(Array{array.dtype, {1}, {array.dtype == "f8" ? 1e20 : array.dtype == "i4" ? 999999. : 1.}, {}}));
            out.push_back(kTuple2);
            out.push_back(kReduce);
            out.push_back(kTuple);
            out.push_back(kBuild);
            return;
        }
        // numpy.core.multiarray._reconstruct(ndarray, (0,), b"b"), then its state: version, shape, dtype, Fortran
        // order, data.
        global("numpy.core.multiarray", "_reconstruct");
        global("numpy", "ndarray");
        value(Tuple{{Object(0)}});
        bytes("b");
        out.push_back(kTuple3);
        out.push_back(kReduce);
        out.push_back(kMark);
        value(std::int64_t{1});
        shape(array);
        dtype(array.dtype);
        value(false);
        bytes(raw(array));
        out.push_back(kTuple);
        out.push_back(kBuild);
    }
    // A G2VarObj as Python pickles a plain object: the class, no arguments, then its attributes as its state.
    void variable(const Dict& state) {
        global("GSASII.GSASIIobj", "G2VarObj");
        out.push_back(kEmptyTuple);
        out.push_back(kNewObj);
        value(state);
        out.push_back(kBuild);
    }
};

}  // namespace

Object variable(Object phase, Object histogram, std::string name, Object atom) {
    Object result(Dict{{{"phase", std::move(phase)},
                        {"histogram", std::move(histogram)},
                        {"name", std::move(name)},
                        {"atom", std::move(atom)}}});
    result.variable = true;
    return result;
}

List numbers(const std::vector<double>& values) {
    List list;
    for (const double v : values) list.items.emplace_back(v);
    return list;
}

Tuple number_tuple(const std::vector<double>& values) {
    Tuple tuple;
    for (const double v : values) tuple.items.emplace_back(v);
    return tuple;
}

std::string pickle(const Object& object) {
    Pickler pickler;
    pickler.out.push_back(kProto);
    pickler.out.push_back('\x02');
    pickler.object(object);
    pickler.out.push_back(kStop);
    return pickler.out;
}

std::string project_file(const std::vector<TreeItem>& items) {
    std::string file;
    for (const auto& item : items) {
        List record;
        record.items.emplace_back(List{{Object(item.name), item.data}});
        for (const auto& [name, data] : item.children) record.items.emplace_back(List{{Object(name), data}});
        file += pickle(record);
    }
    return file;
}

}  // namespace edi::gpx::out
