// SPDX-License-Identifier: BSD-3-Clause
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <condition_variable>
#include <deque>
#include <exception>
#include <initializer_list>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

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
    std::transform(text.begin(), text.end(), text.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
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
    const std::string unit = lower(units);
    if (unit == "deg" || unit == "degree" || unit == "degrees") return Axis::TwoTheta;
    if (unit == "us" || unit == "microsecond" || unit == "microseconds")
        return Axis::TimeOfFlight;
    if (unit == "angstrom" || unit == "a" || unit == "å") return Axis::DSpacing;
    if (unit == "1/angstrom" || unit == "angstrom^-1" || unit == "1/a" || unit == "å^-1")
        return Axis::Q;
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
            const HighFive::Group entry_group = root.getGroup(child_of_class(root, "NXentry", "the file"));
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

static Layout read_layout(const std::string& path, const std::string& wanted = {}) {
    return Worker::instance().run([&path, &wanted] {
        try {
            const HighFive::SilenceHDF5 quiet(block_driver_for(path) >= 0);
            const HighFive::File file = open_read(path);
            const HighFive::Group root = file.getGroup("/");
            const std::string entry = child_of_class(root, "NXentry", "the file");
            const HighFive::Group entry_group = root.getGroup(entry);
            const std::string data = wanted.empty() ? child_of_class(entry_group, "NXdata", "/" + entry) : wanted;
            const HighFive::Group data_group = entry_group.getGroup(data);
            const std::string base = "/" + entry + "/" + data;
            const std::string signal = group_attribute(data_group, "signal");
            if (signal.empty() || !data_group.exist(signal))
                throw std::invalid_argument(base +
                                            " names no signal dataset (its `signal` attribute)");
            Layout found;
            found.signal = base + "/" + signal;
            found.shape = dimensions(data_group.getDataSet(signal));
            if (found.shape.empty() || found.shape.size() > 2)
                throw std::invalid_argument(
                    found.signal + " has " + std::to_string(found.shape.size()) +
                    " dimensions; edi reads a pattern (1) or a series of patterns (2)");
            // `axes` names one dataset per signal dimension, "." for none; the pattern's x is the
            // last.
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
            if (axis.empty() || axis == "." || !data_group.exist(axis))
                throw std::invalid_argument(
                    base + " names no x axis for its signal (its `axes` attribute)");
            found.axis = base + "/" + axis;
            const HighFive::DataSet axis_set = data_group.getDataSet(axis);
            const std::vector<std::size_t> axis_shape = dimensions(axis_set);
            const std::size_t row = found.shape.back();
            if (axis_shape.size() != 1 || (axis_shape[0] != row && axis_shape[0] != row + 1))
                throw std::invalid_argument(found.axis + " does not match the length of " +
                                            found.signal);
            found.edges = axis_shape[0] == row + 1;
            found.units = text_attribute(axis_set, "units");
            if (found.units.empty())
                throw std::invalid_argument(found.axis +
                                            " has no `units` attribute; edi assumes no unit");
            found.kind = axis_of_units(found.units);
            for (const std::string& name : {std::string("errors"), signal + "_errors"})
                if (data_group.exist(name) &&
                    data_group.getObjectType(name) == HighFive::ObjectType::Dataset) {
                    std::string where = base;
                    where += '/';
                    where += name;
                    if (dimensions(data_group.getDataSet(name)) != found.shape)
                        throw std::invalid_argument(where + " does not match the shape of " +
                                                    found.signal);
                    found.errors = std::move(where);
                    break;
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
    const std::string unit = lower(units);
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
    // The entry and the NXdata come from the signal's path: /<entry>/<data>/<signal>.
    const std::size_t second = layout.signal.find('/', 1);
    const std::size_t third = second == std::string::npos ? second : layout.signal.find('/', second + 1);
    if (third == std::string::npos) throw std::invalid_argument(layout.signal + " is not /<entry>/<data>/<signal>");
    const std::string entry = layout.signal.substr(0, second);
    const std::string data = layout.signal.substr(second + 1, third - second - 1);
    return Worker::instance().run([&] {
        try {
            const HighFive::SilenceHDF5 quiet(block_driver_for(path) >= 0);
            const HighFive::File file = open_read(path);
            Metadata found;
            const std::string mono = entry + "/instrument/monochromator";
            if (file.exist(mono) && file.getObjectType(mono) == HighFive::ObjectType::Group)
                found.wavelength = scalar_field(file.getGroup(mono), "wavelength", mono,
                                                {{"angstrom", 1.0}, {"a", 1.0}, {"å", 1.0}, {"Å", 1.0}, {"nm", 10.0}},
                                                "wavelength");
            constexpr std::string_view prefix = "data_bank";
            if (data.compare(0, prefix.size(), prefix) == 0 && data.size() > prefix.size()) {
                const std::string bank = entry + "/instrument/bank" + data.substr(prefix.size());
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
            }
            return found;
        } catch (const HighFive::Exception& error) {
            throw std::invalid_argument(path + " could not be read as HDF5: " + error.what());
        }
    });
}

static Rows read_point(const std::string& path, const Layout& layout, std::size_t point) {
    if (point >= layout.points())
        throw std::invalid_argument("point " + std::to_string(point) + " is past the last of " +
                                    std::to_string(layout.points()) + " points");
    return Worker::instance().run([&] {
        try {
            const HighFive::SilenceHDF5 quiet(block_driver_for(path) >= 0);
            const HighFive::File file = open_read(path);
            const auto row_of = [&](const std::string& name) {
                const HighFive::DataSet set = file.getDataSet(name);
                std::vector<double> values;
                if (layout.shape.size() == 1) {
                    set.read(values);
                } else {
                    std::vector<std::vector<double>> one;
                    set.select({point, 0}, {1, layout.shape[1]}).read(one);
                    values = std::move(one.front());
                }
                return values;
            };
            Rows rows;
            rows.y = row_of(layout.signal);
            std::vector<double> axis;
            file.getDataSet(layout.axis).read(axis);
            if (layout.edges) {
                rows.x.reserve(rows.y.size());
                for (std::size_t i = 0; i + 1 < axis.size(); ++i)
                    rows.x.push_back(0.5 * (axis[i] + axis[i + 1]));
            } else {
                rows.x = std::move(axis);
            }
            if (!layout.errors.empty()) rows.sigma = row_of(layout.errors);
            return rows;
        } catch (const HighFive::Exception& error) {
            throw std::invalid_argument(path + " could not be read as HDF5: " + error.what());
        }
    });
}

namespace {

// A read of a file served block by block runs again after fetching each block it needed and did not hold, also when
// libhdf5 answered anyway (a probe turning a failed read into "absent"), so a missing block never reads as missing
// metadata. A failed fetch is thrown as it is.
template <class Read>
auto with_blocks(const std::string& path, Read&& read) {
    // Asked without libhdf5, which registers its driver on the HDF5 worker only.
    if (!is_served(path)) {
        // A sparse copy holds only the blocks fetched so far, the rest zeros: it is read only while served.
        const std::string leaf = path.substr(path.find_last_of("/\\") + 1);
        if (leaf.rfind(".blocks-", 0) == 0)
            throw std::invalid_argument(path + " is a series read in blocks that is no longer served: prepare its data again");
        return read();
    }
    for (;;) {
        begin_block_read(path);
        std::optional<decltype(read())> out;
        std::exception_ptr refused;
        try {
            out.emplace(read());
        } catch (...) {
            refused = std::current_exception();
        }
        const std::optional<std::uint64_t> missing = missing_block(path);
        if (!missing) {
            if (refused) std::rethrow_exception(refused);
            return std::move(*out);
        }
        fetch_block(path, *missing);
    }
}

}  // namespace

Layout layout(const std::string& path) {
    return with_blocks(path, [&] { return read_layout(path); });
}

std::vector<Layout> bank_layouts(const std::string& path) {
    const std::vector<std::string> names = with_blocks(path, [&] { return read_bank_names(path); });
    // A file of several banks holds two or more time-of-flight NXdata groups: each is a bank. Anything else (one
    // pattern, a monitor or a detector image beside it) is read as the entry's one pattern.
    std::vector<Layout> layouts;
    if (names.size() >= 2) {
        for (const std::string& name : names) {
            try {
                Layout bank = with_blocks(path, [&] { return read_layout(path, name); });
                if (bank.kind == Axis::TimeOfFlight && bank.points() == 1) layouts.push_back(std::move(bank));
            } catch (const std::invalid_argument&) {  // NOLINT(bugprone-empty-catch): not a pattern, so not a bank
            }
        }
    }
    if (layouts.size() < 2) return {layout(path)};
    return layouts;
}

Metadata metadata(const std::string& path, const Layout& layout) {
    return with_blocks(path, [&] { return read_metadata(path, layout); });
}

Rows read_rows(const std::string& path, const Layout& layout, std::size_t point) {
    return with_blocks(path, [&] { return read_point(path, layout, point); });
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
