// SPDX-License-Identifier: BSD-3-Clause
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <condition_variable>
#include <deque>
#include <exception>
#include <filesystem>
#include <initializer_list>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "edi/ascii_text.hpp"
#include "edi/hdf5_blocks.hpp"
#include "edi/nexus.hpp"

#ifdef EDI_HAS_HDF5
// HighFive uses std::back_inserter without including <iterator>; libc++ does not bring it in through other headers.
#include <iterator>

#include <highfive/highfive.hpp>
#endif

namespace edi::nexus {

namespace {

std::string lower(std::string text) {
    return ascii_lower(std::move(text));
}

// A unit in small ASCII letters: Å, its own sign U+212B and å become angstrom, either µ becomes u and ° becomes
// deg.
std::string plain_unit(const std::string& units) {
    static constexpr std::array<std::pair<std::string_view, std::string_view>, 6> signs{{{"\u00C5", "angstrom"},
                                                                                         {"\u212B", "angstrom"},
                                                                                         {"\u00E5", "angstrom"},
                                                                                         {"\u00B5", "u"},
                                                                                         {"\u03BC", "u"},
                                                                                         {"\u00B0", "deg"}}};
    std::string unit = lower(units);
    for (const auto& [sign, name] : signs) {
        for (auto at = unit.find(sign); at != std::string::npos; at = unit.find(sign, at)) {
            unit.replace(at, sign.size(), name);
        }
    }
    return unit;
}

// The worker's queue and thread. Never destroyed: a job may still be queued while the process
// exits.
struct Queue {
    std::mutex mutex;
    std::condition_variable ready;
    std::deque<std::function<void()>> jobs;
    std::thread::id id;
};

Queue& queue() {
    static Queue* const held = [] {
        auto* made =
            new Queue;  // NOLINT(cppcoreguidelines-owning-memory): lives as long as the process
        std::thread thread([made] {
            for (;;) {
                std::function<void()> job;
                {
                    std::unique_lock lock(made->mutex);
                    made->ready.wait(lock, [made] { return !made->jobs.empty(); });
                    job = std::move(made->jobs.front());
                    made->jobs.pop_front();
                }
                job();
            }
        });
        made->id = thread.get_id();
        thread.detach();
        return made;
    }();
    return *held;
}

}  // namespace

Worker& Worker::instance() {
    static Worker worker;
    return worker;
}

bool Worker::on_worker() { return std::this_thread::get_id() == queue().id; }

void Worker::post(std::function<void()> job) {
    Queue& held = queue();
    {
        const std::lock_guard lock(held.mutex);
        held.jobs.push_back(std::move(job));
    }
    held.ready.notify_one();
}

bool has_hdf5_extension(std::string_view path) {
    const auto dot = path.rfind('.');
    if (dot == std::string_view::npos) return false;
    const std::string extension = lower(std::string(path.substr(dot)));
    return extension == ".nxs" || extension == ".nx5" || extension == ".h5" ||
           extension == ".hdf5" || extension == ".hdf";
}

Axis axis_of_units(const std::string& units) {
    const std::string unit = plain_unit(units);
    if (unit == "deg" || unit == "degree" || unit == "degrees") return Axis::TwoTheta;
    if (unit == "us" || unit == "microsecond" || unit == "microseconds")
        return Axis::TimeOfFlight;
    if (unit == "angstrom" || unit == "a") return Axis::DSpacing;
    if (unit == "1/angstrom" || unit == "angstrom^-1" || unit == "1/a") return Axis::Q;
    throw std::invalid_argument("the axis unit '" + units +
                                "' is not one edi reads (deg, us, Angstrom, 1/Angstrom)");
}

std::string point_key(std::size_t index, std::size_t count) {
    const std::size_t width = std::to_string(count > 0 ? count - 1 : 0).size();
    std::string key = std::to_string(index);
    return std::string(width > key.size() ? width - key.size() : 0, '0') + key;
}

std::size_t point_index(const std::string& key, std::size_t count) {
    const std::size_t width = std::to_string(count > 0 ? count - 1 : 0).size();
    if (key.size() != width ||
        !std::all_of(key.begin(), key.end(), [](unsigned char c) { return std::isdigit(c) != 0; }))
        throw std::invalid_argument("'" + key + "' is not a point key of " +
                                    std::to_string(width) + " digits");
    const std::size_t index = std::stoul(key);
    if (index >= count)
        throw std::invalid_argument("point '" + key + "' is past the last of " +
                                    std::to_string(count) + " points");
    return index;
}

std::string point_key(const Layout& layout, std::size_t index) {
    if (layout.key_prefix.empty()) return point_key(index, layout.points());
    return layout.key_prefix + std::to_string(index);
}

// What a key of another file's series differs in, for its refusal; empty when it names no other file.
static std::string other_file_named(const Layout& layout, const std::string& key) {
    const std::size_t cut = key.find_last_of('_');
    if (cut == std::string::npos || cut == 0 || key.compare(0, cut + 1, layout.key_prefix) == 0) return {};
    return ": it names a point of the file '" + key.substr(0, cut) + "', and the points here are of '" +
           layout.key_prefix.substr(0, layout.key_prefix.size() - 1) + "'";
}

std::size_t point_index(const Layout& layout, const std::string& key) {
    if (layout.key_prefix.empty()) return point_index(key, layout.points());
    const std::string_view number = std::string_view(key).substr(std::min(layout.key_prefix.size(), key.size()));
    const bool digits = !number.empty() && std::all_of(number.begin(), number.end(), [](unsigned char c) {
        return std::isdigit(c) != 0;
    });
    // One spelling per point: no leading zeros, so `44k_7` and `44k_07` are never both a point.
    if (key.compare(0, layout.key_prefix.size(), layout.key_prefix) != 0 || !digits ||
        (number.size() > 1 && number.front() == '0') || number.size() > 18)
        throw std::invalid_argument("'" + key + "' is not a point of " + layout.signal + " (" + layout.key_prefix +
                                    "<index>)" + other_file_named(layout, key));
    const std::size_t index = std::stoul(std::string(number));
    if (index >= layout.points())
        throw std::invalid_argument("point '" + key + "' is past the last of " + std::to_string(layout.points()) +
                                    " points");
    return index;
}

SignalPlace signal_place(const std::string& signal) {
    // /<entry>[/<subentry>]/<data>/<signal>: the signal's group, and every group above it.
    const std::size_t last = signal.rfind('/');
    const std::size_t parent = last == std::string::npos || last == 0 ? std::string::npos : signal.rfind('/', last - 1);
    if (parent == std::string::npos || parent == 0)
        throw std::invalid_argument(signal + " is not /<entry>/<data>/<signal>");
    return {signal.substr(0, parent), signal.substr(parent + 1, last - parent - 1)};
}

#ifdef EDI_HAS_HDF5

bool available() { return true; }

namespace {

// A file served block by block (hdf5_blocks.hpp) is read through its driver, any other directly. Its reads fail
// whenever a block is still missing, so libhdf5 does not print them.
struct BlockDriver {
    hid_t id;
    void apply(hid_t list) const {
        if (H5Pset_driver(list, id, nullptr) < 0) throw HighFive::PropertyException("cannot set the block driver");
    }
};

HighFive::File open_read(const std::string& path) {
    const std::int64_t id = block_driver_for(path);
    if (id < 0) return HighFive::File(path, HighFive::File::ReadOnly);
    HighFive::FileAccessProps access;
    access.add(BlockDriver{static_cast<hid_t>(id)});
    return HighFive::File(path, HighFive::File::ReadOnly, access);
}

// A string attribute, or a list's first entry; empty when absent.
std::string text_attribute(const HighFive::Object& object, const std::string& name) {
    const auto read = [&](const auto& holder) -> std::string {
        if (!holder.hasAttribute(name)) return {};
        const HighFive::Attribute attribute = holder.getAttribute(name);
        if (attribute.getSpace().getElementCount() == 1) {
            std::string value;
            try {
                value = attribute.template read<std::string>();
            } catch (const HighFive::Exception&) {
                value = attribute.template read<std::vector<std::string>>().front();
            }
            return value;
        }
        auto values = attribute.template read<std::vector<std::string>>();
        return values.empty() ? std::string() : values.back();
    };
    switch (object.getType()) {
        case HighFive::ObjectType::File:
        case HighFive::ObjectType::Group:
            return read(static_cast<const HighFive::Group&>(object));
        case HighFive::ObjectType::Dataset:
            return read(static_cast<const HighFive::DataSet&>(object));
        default:
            return {};
    }
}

std::string group_attribute(const HighFive::Group& group, const std::string& name) {
    return text_attribute(group, name);
}

// The child group of `group` whose NX_class is `nx_class`: the one `group`'s `default` names, else
// the only one.
std::string child_of_class(const HighFive::Group& group, const std::string& nx_class,
                           const std::string& where) {
    std::string named = group_attribute(group, "default");
    if (!named.empty() && group.exist(named) &&
        group.getObjectType(named) == HighFive::ObjectType::Group &&
        group_attribute(group.getGroup(named), "NX_class") == nx_class)
        return named;
    std::vector<std::string> found;
    for (const std::string& name : group.listObjectNames())
        if (group.getObjectType(name) == HighFive::ObjectType::Group &&
            group_attribute(group.getGroup(name), "NX_class") == nx_class)
            found.push_back(name);
    if (found.size() == 1) return found.front();
    throw std::invalid_argument(where + (found.empty() ? " holds no " : " holds several ") +
                                nx_class +
                                (found.empty() ? "" : " and names none as its default"));
}

// An entry's `definition` field, lowercase; empty when it has none.
std::string definition_of(const HighFive::Group& entry) {
    if (!entry.exist("definition") || entry.getObjectType("definition") != HighFive::ObjectType::Dataset) return {};
    try {
        return lower(entry.getDataSet("definition").read<std::string>());
    } catch (const HighFive::Exception&) {
        return {};
    }
}

// The entry a pattern is read from: the one whose definition is NXazint1d (azint's integrated patterns, the entry
// plaid-xrd reads), else the root's default or only NXentry. DanMAX's older files have a group `entry` without a
// NeXus class, read where plaid-xrd reads it.
std::string entry_of(const HighFive::Group& root) {
    bool any = false;
    std::vector<std::string> entries;
    for (const std::string& name : root.listObjectNames()) {
        if (root.getObjectType(name) != HighFive::ObjectType::Group) continue;
        const HighFive::Group group = root.getGroup(name);
        if (group_attribute(group, "NX_class") != "NXentry") continue;
        any = true;
        if (definition_of(group) == "nxazint1d") return name;
        entries.push_back(name);
    }
    // A multichannel file declares its NXazint1d in an NXsubentry of its entry: the path to it, entry/subentry.
    for (const std::string& name : entries) {
        const HighFive::Group group = root.getGroup(name);
        for (const std::string& sub : group.listObjectNames()) {
            if (group.getObjectType(sub) != HighFive::ObjectType::Group) continue;
            const HighFive::Group subentry = group.getGroup(sub);
            if (group_attribute(subentry, "NX_class") == "NXsubentry" && definition_of(subentry) == "nxazint1d")
                return std::string(name).append("/").append(sub);
        }
    }
    if (!any && root.exist("entry") && root.getObjectType("entry") == HighFive::ObjectType::Group) {
        const HighFive::Group entry = root.getGroup("entry");
        for (const char* group : {"data1d", "dataxrd1d"})
            if (entry.exist(group) && entry.getObjectType(group) == HighFive::ObjectType::Group) return "entry";
    }
    return child_of_class(root, "NXentry", "the file");
}

// plaid-xrd exports a DanMAX series as `<file name without extension>_<index>`; a copy read in blocks is named after
// the file it copies.
std::string plaid_prefix(const std::string& path) {
    std::string leaf = path.substr(path.find_last_of("/\\") + 1);
    constexpr std::string_view sparse = ".blocks-";
    if (leaf.compare(0, sparse.size(), sparse) == 0) leaf.erase(0, sparse.size());
    const std::size_t dot = leaf.find_last_of('.');
    if (dot != std::string::npos && dot > 0) leaf.erase(dot);
    return leaf + "_";
}

std::vector<std::size_t> dimensions(const HighFive::DataSet& dataset) {
    const auto dims = dataset.getDimensions();
    return {dims.begin(), dims.end()};
}

}  // namespace

// Every NXdata group of the entry, in natural order (data_bank2 before data_bank10), the default one included: the
// candidates for its banks. A facility file names its banks its own way (crysta's reduced layout data_bank<k>, others
// bank<k> or a detector name), so which of them are banks is decided by what they hold (bank_layouts).
static std::vector<std::string> read_bank_names(const std::string& path) {
    return Worker::instance().run([&path] {
        try {
            const HighFive::SilenceHDF5 quiet(block_driver_for(path) >= 0);
            const HighFive::File file = open_read(path);
            const HighFive::Group root = file.getGroup("/");
            const HighFive::Group entry_group = root.getGroup(entry_of(root));
            std::vector<std::string> names;
            for (const std::string& name : entry_group.listObjectNames()) {
                if (entry_group.getObjectType(name) != HighFive::ObjectType::Group ||
                    group_attribute(entry_group.getGroup(name), "NX_class") != "NXdata")
                    continue;
                names.push_back(name);
            }
            // Natural order: runs of digits compare by value.
            const auto natural = [](const std::string& a, const std::string& b) {
                std::size_t i = 0;
                std::size_t j = 0;
                while (i < a.size() && j < b.size()) {
                    const bool da = a[i] >= '0' && a[i] <= '9';
                    const bool db = b[j] >= '0' && b[j] <= '9';
                    if (da && db) {
                        const std::size_t ei = a.find_first_not_of("0123456789", i);
                        const std::size_t ej = b.find_first_not_of("0123456789", j);
                        std::string na = a.substr(i, ei == std::string::npos ? std::string::npos : ei - i);
                        std::string nb = b.substr(j, ej == std::string::npos ? std::string::npos : ej - j);
                        na.erase(0, std::min(na.find_first_not_of('0'), na.size()));
                        nb.erase(0, std::min(nb.find_first_not_of('0'), nb.size()));
                        if (na.size() != nb.size()) return na.size() < nb.size();
                        if (na != nb) return na < nb;
                        i = ei == std::string::npos ? a.size() : ei;
                        j = ej == std::string::npos ? b.size() : ej;
                        continue;
                    }
                    if (a[i] != b[j]) return a[i] < b[j];
                    ++i;
                    ++j;
                }
                return a.size() - i < b.size() - j;
            };
            std::sort(names.begin(), names.end(), natural);
            return names;
        } catch (const HighFive::Exception& error) {
            throw std::invalid_argument(path + " could not be read as HDF5: " + error.what());
        }
    });
}

// The rank of the signal the entry's NXdata group `name` names, 0 when it names none.
static std::size_t signal_rank(const std::string& path, const std::string& name) {
    return Worker::instance().run([&path, &name] {
        try {
            const HighFive::SilenceHDF5 quiet(block_driver_for(path) >= 0);
            const HighFive::File file = open_read(path);
            const HighFive::Group root = file.getGroup("/");
            const HighFive::Group group = root.getGroup(entry_of(root)).getGroup(name);
            const std::string signal = group_attribute(group, "signal");
            // An NXdata group names its signal: one that does not is not left out quietly, since it may be a bank.
            if (signal.empty() || !group.exist(signal) || group.getObjectType(signal) != HighFive::ObjectType::Dataset)
                throw std::invalid_argument(path + ": the NXdata group " + name +
                                            " names no signal dataset it holds, so its pattern cannot be read");
            return group.getDataSet(signal).getDimensions().size();
        } catch (const HighFive::Exception& error) {
            throw std::invalid_argument(path + " could not be read as HDF5: " + error.what());
        }
    });
}

namespace {

// The pattern `group` (at `base`) holds: `signal`, its x axis `axis`, in `implied` units when the axis has no `units`
// attribute (empty: edi assumes none), and the first of `errors` there.
Layout pattern_in(const HighFive::Group& group, const std::string& base, const std::string& signal,
                  const std::string& axis, const std::string& implied, const std::vector<std::string>& errors) {
    Layout found;
    found.signal = base + "/" + signal;
    found.shape = dimensions(group.getDataSet(signal));
    if (found.shape.empty() || found.shape.size() > 2)
        throw std::invalid_argument(found.signal + " has " + std::to_string(found.shape.size()) +
                                    " dimensions; edi reads a pattern (1) or a series of patterns (2)");
    found.axis = base + "/" + axis;
    const HighFive::DataSet axis_set = group.getDataSet(axis);
    const std::vector<std::size_t> axis_shape = dimensions(axis_set);
    const std::size_t row = found.shape.back();
    if (axis_shape.size() != 1 || (axis_shape[0] != row && axis_shape[0] != row + 1))
        throw std::invalid_argument(found.axis + " does not match the length of " + found.signal);
    found.edges = axis_shape[0] == row + 1;
    found.units = text_attribute(axis_set, "units");
    if (found.units.empty()) found.units = implied;
    if (found.units.empty())
        throw std::invalid_argument(found.axis + " has no `units` attribute; edi assumes no unit");
    found.kind = axis_of_units(found.units);
    for (const std::string& name : errors)
        if (group.exist(name) && group.getObjectType(name) == HighFive::ObjectType::Dataset) {
            std::string where = base;
            where += '/';
            where += name;
            if (dimensions(group.getDataSet(name)) != found.shape)
                throw std::invalid_argument(where + " does not match the shape of " + found.signal);
            found.errors = std::move(where);
            break;
        }
    return found;
}

bool has_dataset(const HighFive::Group& group, const std::string& name) {
    return group.exist(name) && group.getObjectType(name) == HighFive::ObjectType::Dataset;
}

// A DanMAX file from before NXazint1d: `signal` over 2θ (`two_theta`, degrees) or q, with its errors `error`.
Layout danmax_pattern(const HighFive::Group& group, const std::string& base, const std::string& signal,
                      const std::string& two_theta, const std::string& error) {
    if (!has_dataset(group, signal)) throw std::invalid_argument(base + " holds no " + signal + " dataset");
    const bool degrees = has_dataset(group, two_theta);
    if (!degrees && !has_dataset(group, "q"))
        throw std::invalid_argument(base + " holds neither " + two_theta + " nor q for its x axis");
    return pattern_in(group, base, signal, degrees ? two_theta : "q", degrees ? "deg" : "", {error});
}

// DanMAX's files from before NXazint1d, where plaid-xrd reads them; none when the entry holds neither signal.
std::optional<Layout> older_danmax_layout(const HighFive::Group& entry_group, const std::string& entry,
                                          const std::string& path) {
    for (const auto& [group, signal, two_theta] :
         {std::array<const char*, 3>{"data1d", "I", "2th"}, std::array<const char*, 3>{"dataxrd1d", "xrd", "tth"}}) {
        if (!entry_group.exist(group) || entry_group.getObjectType(group) != HighFive::ObjectType::Group ||
            !entry_group.getGroup(group).exist(signal))
            continue;
        Layout found = danmax_pattern(entry_group.getGroup(group), "/" + entry + "/" + group, signal,
                                      two_theta, std::string(signal) + "_error");
        found.key_prefix = plaid_prefix(path);
        return found;
    }
    return std::nullopt;
}

// `axes` names one dataset per signal dimension, "." for none; the pattern's x is the last. Empty when the group has
// no such attribute.
std::string x_axis_name(const HighFive::Group& data_group) {
    std::string axis;
    if (data_group.hasAttribute("axes")) {
        const HighFive::Attribute attribute = data_group.getAttribute("axes");
        std::vector<std::string> names;
        if (attribute.getSpace().getElementCount() == 1) {
            std::string one;
            try {
                one = attribute.read<std::string>();
            } catch (const HighFive::Exception&) {
                one = attribute.read<std::vector<std::string>>().front();
            }
            // An old-style "a:b" or "a,b" list.
            std::size_t start = 0;
            for (std::size_t at = 0; at <= one.size(); ++at)
                if (at == one.size() || one[at] == ':' || one[at] == ',') {
                    names.push_back(one.substr(start, at - start));
                    start = at + 1;
                }
        } else {
            names = attribute.read<std::vector<std::string>>();
        }
        if (!names.empty()) axis = names.back();
    }
    return axis;
}

// azint divides each bin by the pixels it collected (`norm`); a bin no pixel reached holds nothing. The path
// of that dataset, empty when the group has none.
std::string norm_dataset(const HighFive::Group& data_group, const std::string& base, const Layout& found) {
    if (!has_dataset(data_group, "norm")) return {};
    const std::vector<std::size_t> norm = dimensions(data_group.getDataSet("norm"));
    if (norm != std::vector<std::size_t>{found.shape.back()} && norm != found.shape)
        throw std::invalid_argument(base + "/norm does not match the length of " + found.signal);
    return base + "/norm";
}

}  // namespace

static Layout read_layout(const std::string& path, const std::string& wanted = {}) {
    return Worker::instance().run([&path, &wanted] {
        try {
            const HighFive::SilenceHDF5 quiet(block_driver_for(path) >= 0);
            const HighFive::File file = open_read(path);
            const HighFive::Group root = file.getGroup("/");
            const std::string entry = entry_of(root);
            const HighFive::Group entry_group = root.getGroup(entry);
            const bool azint = definition_of(entry_group) == "nxazint1d";
            if (wanted.empty() && !azint) {
                if (std::optional<Layout> older = older_danmax_layout(entry_group, entry, path))
                    return *std::move(older);
            }
            const std::string data = wanted.empty() ? child_of_class(entry_group, "NXdata", "/" + entry) : wanted;
            const HighFive::Group data_group = entry_group.getGroup(data);
            const std::string base = "/" + entry + "/" + data;
            const std::string signal = group_attribute(data_group, "signal");
            if (signal.empty() || !data_group.exist(signal))
                throw std::invalid_argument(base +
                                            " names no signal dataset (its `signal` attribute)");
            const std::string axis = x_axis_name(data_group);
            if (axis.empty() || axis == "." || !data_group.exist(axis))
                throw std::invalid_argument(
                    base + " names no x axis for its signal (its `axes` attribute)");
            // NXazint1d names the signal's own errors <signal>_errors; a generic group may hold `errors`.
            Layout found = pattern_in(data_group, base, signal, axis, "",
                                      azint ? std::vector<std::string>{signal + "_errors", "errors"}
                                            : std::vector<std::string>{"errors", signal + "_errors"});
            if (azint) {
                found.key_prefix = plaid_prefix(path);
                // Whether I was divided by `norm` (NXazint1d's required normalization_applied); a file that does not
                // say is read as normalized, as azint writes by default.
                if (has_dataset(entry_group, "normalization_applied")) {
                    // h5py writes a boolean as HDF5's FALSE/TRUE enum, which HighFive reads as bool; others an
                    // integer.
                    const HighFive::DataSet flag = entry_group.getDataSet("normalization_applied");
                    try {
                        found.normalized = flag.read<bool>();
                    } catch (const HighFive::Exception&) {
                        try {
                            found.normalized = flag.read<int>() != 0;
                        } catch (const HighFive::Exception&) {
                            throw std::invalid_argument("/" + entry + "/normalization_applied is not a boolean");
                        }
                    }
                }
                found.norm = norm_dataset(data_group, base, found);
            }
            return found;
        } catch (const HighFive::Exception& error) {
            throw std::invalid_argument(path + " could not be read as HDF5: " + error.what());
        }
    });
}

namespace {

// The factor that takes a value in `units` to edi's unit, from the units edi knows for it; none when unknown.
std::optional<double> unit_factor(const std::string& units,
                                  std::initializer_list<std::pair<const char*, double>> known) {
    const std::string unit = plain_unit(units);
    for (const auto& [name, factor] : known)
        if (unit == name) return factor;
    return std::nullopt;
}

// A scalar field's value in edi's unit, or none when `group` has no field `name`.
std::optional<double> scalar_field(const HighFive::Group& group, const std::string& name, const std::string& where,
                                   std::initializer_list<std::pair<const char*, double>> known,
                                   const std::string& what) {
    if (!group.exist(name) || group.getObjectType(name) != HighFive::ObjectType::Dataset) return std::nullopt;
    const HighFive::DataSet set = group.getDataSet(name);
    std::string field = where;
    field += '/';
    field += name;
    if (set.getSpace().getElementCount() != 1)
        throw std::invalid_argument(field + " holds " + std::to_string(set.getSpace().getElementCount()) +
                                    " values; the " + what + " is one");
    const std::string units = text_attribute(set, "units");
    if (units.empty())
        throw std::invalid_argument(field + " has no `units` attribute; edi assumes no unit for the " + what);
    const std::optional<double> factor = unit_factor(units, known);
    if (!factor)
        throw std::invalid_argument(field + " is in " + units + ", a unit edi does not read for the " + what);
    // A NeXus scalar is a dataset of rank 0, or of one element.
    double value = 0.0;
    if (set.getDimensions().empty()) {
        set.read(value);
    } else {
        std::vector<double> values;
        set.read(values);
        value = values.front();
    }
    return value * *factor;
}

}  // namespace

static Metadata read_metadata(const std::string& path, const Layout& layout) {
    // The entry and the NXdata come from the signal's path; an NXsubentry's instrument is its own, else its entry's.
    const SignalPlace place = signal_place(layout.signal);
    const std::string& data = place.data;
    std::vector<std::string> entries{place.entry};
    for (std::size_t at = place.entry.rfind('/'); at != std::string::npos && at > 0; at = place.entry.rfind('/', at - 1))
        entries.push_back(place.entry.substr(0, at));
    return Worker::instance().run([&] {
        try {
            const HighFive::SilenceHDF5 quiet(block_driver_for(path) >= 0);
            const HighFive::File file = open_read(path);
            Metadata found;
            const auto group_at = [&file](const std::string& at) {
                return file.exist(at) && file.getObjectType(at) == HighFive::ObjectType::Group;
            };
            std::string entry = entries.front();
            for (const std::string& each : entries)
                if (group_at(each + "/instrument")) {
                    entry = each;
                    break;
                }
            const std::string mono = entry + "/instrument/monochromator";
            if (file.exist(mono) && file.getObjectType(mono) == HighFive::ObjectType::Group) {
                const HighFive::Group group = file.getGroup(mono);
                found.wavelength = scalar_field(group, "wavelength", mono,
                                                {{"angstrom", 1.0}, {"a", 1.0}, {"nm", 10.0}}, "wavelength");
                if (!found.wavelength) {
                    // λ = hc / E, hc = 12.398419843 keV·Å (CODATA 2018).
                    const std::optional<double> energy =
                        scalar_field(group, "energy", mono, {{"kev", 1.0}, {"ev", 1e-3}}, "beam energy");
                    if (energy && !(*energy > 0.0))
                        throw std::invalid_argument(mono + "/energy is not a positive beam energy");
                    if (energy) found.wavelength = 12.398419843320026 / *energy;
                }
            }
            // A bank's calibration sits under instrument/ by its NXdata group's name, or for crysta's reduced layout
            // (data_bank<k>) under instrument/bank<k>.
            std::string bank = entry + "/instrument/" + data;
            constexpr std::string_view prefix = "data_bank";
            if (!file.exist(bank) && data.compare(0, prefix.size(), prefix) == 0 && data.size() > prefix.size())
                bank = entry + "/instrument/bank" + data.substr(prefix.size());
            if (file.exist(bank) && file.getObjectType(bank) == HighFive::ObjectType::Group) {
                const HighFive::Group group = file.getGroup(bank);
                found.difc = scalar_field(group, "difc", bank, {{"us/angstrom", 1.0}, {"us/nm", 0.1}},
                                          "d-to-TOF linear calibration");
                found.difa = scalar_field(group, "difa", bank, {{"us/angstrom^2", 1.0}, {"us/nm^2", 0.01}},
                                          "d-to-TOF quadratic calibration");
                found.tzero = scalar_field(group, "tzero", bank, {{"us", 1.0}, {"microsecond", 1.0},
                                                                  {"microseconds", 1.0}},
                                           "d-to-TOF offset");
                found.polar_angle = scalar_field(group, "polar_angle", bank,
                                                 {{"deg", 1.0}, {"degree", 1.0}, {"degrees", 1.0}},
                                                 "bank's 2θ");
            }
            return found;
        } catch (const HighFive::Exception& error) {
            throw std::invalid_argument(path + " could not be read as HDF5: " + error.what());
        }
    });
}

namespace {

// Rows [first, first + count) of a series as one read gives them, row after row: its signal, errors and norm (a norm
// of one row serves every pattern), with the x of every column.
struct RowBlock {
    std::size_t first = 0;
    std::size_t count = 0;
    std::size_t width = 0;
    std::vector<double> x, signal, errors, norm;
};

}  // namespace

static RowBlock read_block(const std::string& path, const Layout& layout, std::size_t point) {
    return Worker::instance().run([&] {
        try {
            const HighFive::SilenceHDF5 quiet(block_driver_for(path) >= 0);
            const HighFive::File file = open_read(path);
            const HighFive::DataSet signal = file.getDataSet(layout.signal);
            RowBlock block;
            block.width = layout.shape.back();
            block.count = 1;
            if (layout.shape.size() == 2) {
                // The whole chunk holding the point, as plaid-xrd reads a series: a chunk is read and decompressed
                // as one, and a row outside it is never fetched for this point.
                hsize_t chunk[2] = {1, 1};
                const HighFive::DataSetCreateProps props = signal.getCreatePropertyList();
                if (H5Pget_layout(props.getId()) != H5D_CHUNKED || H5Pget_chunk(props.getId(), 2, chunk) != 2 ||
                    chunk[0] == 0)
                    chunk[0] = 1;
                const auto rows = static_cast<std::size_t>(chunk[0]);
                block.first = point / rows * rows;
                block.count = std::min(rows, layout.points() - block.first);
            }
            const auto rows_of = [&](const std::string& name) {
                const HighFive::DataSet set = file.getDataSet(name);
                std::vector<double> values;
                if (dimensions(set).size() == 1) {
                    set.read(values);
                    return values;
                }
                std::vector<std::vector<double>> rows;
                set.select({block.first, 0}, {block.count, block.width}).read(rows);
                values.reserve(block.count * block.width);
                for (const std::vector<double>& row : rows) values.insert(values.end(), row.begin(), row.end());
                return values;
            };
            block.signal = rows_of(layout.signal);
            if (!layout.errors.empty()) block.errors = rows_of(layout.errors);
            if (!layout.norm.empty()) block.norm = rows_of(layout.norm);
            std::vector<double> axis;
            file.getDataSet(layout.axis).read(axis);
            if (layout.edges) {
                block.x.reserve(block.width);
                for (std::size_t i = 0; i + 1 < axis.size(); ++i) block.x.push_back(0.5 * (axis[i] + axis[i + 1]));
            } else {
                block.x = std::move(axis);
            }
            return block;
        } catch (const HighFive::Exception& error) {
            throw std::invalid_argument(path + " could not be read as HDF5: " + error.what());
        }
    });
}

namespace {

// A sparse copy holds only the blocks fetched so far, the rest zeros: it is read only while served, rows kept from
// an earlier read included.
// A sparse copy is read only through the registration its read pinned; without one (none pinned, or one that has
// gone) its unfetched blocks would read as zeros.
void refuse_unserved_sparse(const std::string& path, std::uint64_t serving) {
    const std::string leaf = path.substr(path.find_last_of("/\\") + 1);
    if (leaf.rfind(".blocks-", 0) == 0 && (serving == 0 || !is_serving(path, serving)))
        throw std::invalid_argument(path + " is a series read in blocks that is no longer served: prepare its data again");
}

// A read of a file served block by block runs again after fetching each block it needed and did not hold, also when
// libhdf5 answered anyway (a probe turning a failed read into "absent"), so a missing block never reads as missing
// metadata. A failed fetch is thrown as it is.
//
// The read, its missing block and its retries all keep to the registration that served the path when it began
// (`serving`), so another project serving the same path meanwhile neither answers it nor resets its state.
template <class Read>
auto with_blocks(const std::string& path, std::uint64_t serving, Read&& read) {
    // Asked without libhdf5, which registers its driver on the HDF5 worker only.
    if (serving == 0) {
        refuse_unserved_sparse(path, serving);
        return read();
    }
    const ServingScope pin(path, serving);  // with this read's own missing-block record
    for (;;) {
        if (!is_serving(path, serving))
            throw std::invalid_argument(path + " is no longer served by the project that read it");
        begin_block_read(path, serving);
        std::optional<decltype(read())> out;
        std::exception_ptr refused;
        try {
            out.emplace(read());
        } catch (...) {
            refused = std::current_exception();
        }
        const std::optional<std::uint64_t> missing = missing_block(path, serving);
        if (!missing) {
            if (refused) std::rethrow_exception(refused);
            return std::move(*out);
        }
        fetch_block(path, serving, *missing);
    }
}

template <class Read>
auto with_blocks(const std::string& path, Read&& read) {
    return with_blocks(path, serving_for_read(path), std::forward<Read>(read));
}

}  // namespace

Layout layout(const std::string& path) {
    return with_blocks(path, [&] { return read_layout(path); });
}

std::vector<Layout> bank_layouts(const std::string& path) {
    const std::vector<std::string> names = with_blocks(path, [&] { return read_bank_names(path); });
    // A file of several banks holds two or more NXdata groups of one pattern each on a time-of-flight, d or Q axis:
    // each is a bank. A file whose own pattern is on 2θ is a constant-wavelength file and reads that one pattern. A
    // series or a detector image beside the banks is not a bank, and a group that names no signal, or whose signal
    // is one pattern but cannot be read as one, refuses the file rather than being left out.
    if (names.size() < 2) return {layout(path)};
    try {
        if (layout(path).kind == Axis::TwoTheta) return {layout(path)};
    } catch (const std::invalid_argument&) {
        // The entry names no default pattern of its own: its groups decide.
    }
    std::vector<Layout> patterns;
    for (const std::string& name : names) {
        if (with_blocks(path, [&] { return signal_rank(path, name); }) != 1) continue;
        patterns.push_back(with_blocks(path, [&] { return read_layout(path, name); }));
    }
    // Every one is converted with its own calibration, after which group is a bank has been decided here.
    std::vector<Layout> layouts;
    for (Layout& pattern : patterns)
        if (pattern.kind != Axis::TwoTheta) layouts.push_back(std::move(pattern));
    if (layouts.size() < 2) return {layout(path)};
    return layouts;
}

Metadata metadata(const std::string& path, const Layout& layout) {
    return with_blocks(path, [&] { return read_metadata(path, layout); });
}

namespace {

// The blocks read last, so the next points of a series come from memory; a block is used only while its file is
// unchanged and served by the registration it was read under (none for a file read whole), and kept only when the
// file did not change while it was read.
struct KeptBlock {
    std::string path, signal, errors, norm, axis;
    std::uint64_t serving = 0;
    std::optional<std::pair<std::uintmax_t, std::filesystem::file_time_type>> stamp;
    std::shared_ptr<const RowBlock> block;
};
std::mutex kept_lock;
std::deque<KeptBlock> kept_blocks;
constexpr std::size_t kKeptBlocks = 4;

std::optional<std::pair<std::uintmax_t, std::filesystem::file_time_type>> stamp_of(const std::string& path) {
    std::error_code ec;
    const std::uintmax_t size = std::filesystem::file_size(path, ec);
    if (ec) return std::nullopt;
    const std::filesystem::file_time_type written = std::filesystem::last_write_time(path, ec);
    if (ec) return std::nullopt;
    return std::pair{size, written};
}

bool same_series(const KeptBlock& kept, const std::string& path, const Layout& layout, std::uint64_t serving) {
    return kept.path == path && kept.serving == serving && kept.signal == layout.signal && kept.errors == layout.errors &&
           kept.norm == layout.norm && kept.axis == layout.axis;
}

}  // namespace

Rows read_rows(const std::string& path, const Layout& layout, std::size_t point) {
    if (point >= layout.points())
        throw std::invalid_argument("point " + std::to_string(point) + " is past the last of " +
                                    std::to_string(layout.points()) + " points");
    const std::uint64_t serving = serving_for_read(path);
    refuse_unserved_sparse(path, serving);
    const auto stamp = stamp_of(path);
    std::shared_ptr<const RowBlock> block;
    if (stamp) {
        const std::lock_guard lock(kept_lock);
        for (const KeptBlock& kept : kept_blocks)
            if (same_series(kept, path, layout, serving) && kept.stamp == stamp && point >= kept.block->first &&
                point < kept.block->first + kept.block->count)
                block = kept.block;
    }
    if (!block) {
        block = std::make_shared<const RowBlock>(with_blocks(path, serving, [&] { return read_block(path, layout, point); }));
        if (stamp && stamp_of(path) == stamp && is_serving(path, serving)) {
            const std::lock_guard lock(kept_lock);
            kept_blocks.push_front({path, layout.signal, layout.errors, layout.norm, layout.axis, serving, stamp, block});
            if (kept_blocks.size() > kKeptBlocks) kept_blocks.pop_back();
        }
    }
    const std::size_t at = (point - block->first) * block->width;
    const bool one_norm = block->norm.size() == block->width;
    Rows rows;
    rows.x.reserve(block->width);
    rows.y.reserve(block->width);
    for (std::size_t i = 0; i < block->width && i < block->x.size(); ++i) {
        const double y = block->signal[at + i];
        double sigma = 0.0;
        if (!block->norm.empty()) {
            const double norm = block->norm[one_norm ? i : at + i];
            if (!(norm > 0.0)) continue;  // no pixel reached this bin
            sigma = std::sqrt(layout.normalized ? std::max(y, 0.0) / norm : std::max(y, 0.0));
            // A bin without counts was measured, so it has the uncertainty of one count. Only the file's own uncertainty
            // of 0 says that a point was not.
            if (!(y > 0.0)) sigma = layout.normalized ? 1.0 / norm : 1.0;
        }
        rows.x.push_back(block->x[i]);
        rows.y.push_back(y);
        if (!block->errors.empty())
            rows.sigma.push_back(block->errors[at + i]);
        else if (!block->norm.empty())
            rows.sigma.push_back(sigma);
    }
    return rows;
}

#else

bool available() { return false; }

Layout layout(const std::string& path) {
    throw std::invalid_argument(path + " is an HDF5 file, which this build of edi does not read");
}

std::vector<Layout> bank_layouts(const std::string& path) { return {layout(path)}; }

Rows read_rows(const std::string& path, const Layout&, std::size_t) {
    throw std::invalid_argument(path + " is an HDF5 file, which this build of edi does not read");
}

Metadata metadata(const std::string& path, const Layout&) {
    throw std::invalid_argument(path + " is an HDF5 file, which this build of edi does not read");
}

#endif

}  // namespace edi::nexus
