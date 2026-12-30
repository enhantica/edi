// SPDX-License-Identifier: BSD-3-Clause
// A project saved as one HDF5 file (ADR-0130): the project folder's files byte for byte, each a uint8 dataset in the
// NXcollection /entry/edi_project, so opening it unpacks the same folder a .zip gives. Beside it, a thin NeXus layer
// other programs plot: one NXdata per experiment with its measured and calculated patterns. It is derived from the
// project and never read back.
#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>

#include "edi/io.hpp"
#include "edi/model.hpp"
#include "edi/nexus.hpp"
#include "edi/scan.hpp"

#ifdef EDI_HAS_HDF5
// HighFive uses std::back_inserter without including <iterator>; libc++ does not bring it in through other headers.
#include <iterator>

#include <highfive/highfive.hpp>
#endif

namespace edi::nexus {

#ifdef EDI_HAS_HDF5

namespace {

constexpr const char* kCollection = "/entry/edi_project";

// Chunks of at most 1 MiB, so a reader takes a large member piece by piece.
constexpr std::size_t kChunkBytes = std::size_t{1} << 20;

// One experiment's patterns, as the NeXus layer writes them.
struct Pattern {
    std::string name;
    bool tof = false;
    std::vector<double> x, measured, errors, calculated;
};

// The patterns of the project in `directory`: each experiment with measured powder data. A project that cannot be
// read gives none, and the file still holds the whole project in its collection.
std::vector<Pattern> patterns_of(const std::string& directory) {
    std::vector<Pattern> found;
    Project project;
    try {
        project = load_project(directory);
    } catch (const std::exception&) {
        return found;
    }
    // A scan or an HDF5 series reads its template's data only when asked: read here, so its pattern is plotted too.
    if (project.experiments.size() == 1 && !project.experiment().data.has_value()) {
        try {
            const std::string file = effective_scan_template_file(project);
            if (!file.empty()) set_scan_template_file(project, file);
        } catch (const std::exception&) {  // not a scan, or its data are not there: nothing to plot
        }
    }
    // The calculated pattern is not saved with the project's files' every form, so it is computed again here.
    try {
        project.calculate();
    } catch (const std::exception&) {  // a project that does not calculate still has its measured data plotted
    }
    // A group takes its experiment's name when that is a valid one, else data_<n> not taken by any other group.
    const auto reserved = [](const std::string& name) {
        return name.empty() || name.find('/') != std::string::npos || name == "edi_project" || name == "sample" ||
               name == "instrument";
    };
    std::set<std::string> taken;
    for (const auto& held : project.experiments)
        if (!reserved(held->name)) taken.insert(held->name);
    for (const auto& held : project.experiments) {
        const BraggPdExperiment& experiment = *held;
        if (!experiment.data.has_value()) continue;
        const PdDataBase& data = *experiment.data;
        const std::optional<std::vector<double>>& tth = data.two_theta;
        const std::optional<std::vector<double>>& tof = data.time_of_flight;
        const std::vector<double>& measured = data.intensity_meas;
        Pattern one;
        one.tof = !tth.has_value() || tth->empty();
        one.x = one.tof ? tof.value_or(std::vector<double>{}) : *tth;
        if (one.x.empty() || measured.size() != one.x.size()) continue;
        one.name = experiment.name;
        if (reserved(one.name)) {
            for (std::size_t n = found.size() + 1;; ++n) {
                one.name = "data_" + std::to_string(n);
                if (taken.insert(one.name).second) break;
            }
        }
        one.measured = measured;
        const std::vector<double>& errors = data.intensity_meas_su;
        if (errors.size() == one.x.size()) one.errors = errors;
        // A NeXus reader has no word for a curve that is not physical, so such a curve is left out.
        if (data.intensity_calc.size() == one.x.size() && !data.negative_roughness) one.calculated = data.intensity_calc.values();
        found.push_back(std::move(one));
    }
    return found;
}

void write_values(HighFive::Group& group, const std::string& name, const std::vector<double>& values,
                  const std::string& units = {}) {
    HighFive::DataSet set = group.createDataSet(name, values);
    if (!units.empty()) set.createAttribute("units", units);
}

// The NeXus layer: an NXdata per experiment (signal intensity_meas with its errors, intensity_calc as an auxiliary
// signal, the axis in deg or us), the first the entry's default, and a basic NXsample and NXinstrument.
void write_nexus_layer(HighFive::Group& entry, const std::vector<Pattern>& patterns) {
    HighFive::Group sample = entry.createGroup("sample");
    sample.createAttribute("NX_class", std::string("NXsample"));
    HighFive::Group instrument = entry.createGroup("instrument");
    instrument.createAttribute("NX_class", std::string("NXinstrument"));
    if (patterns.empty()) return;
    entry.createAttribute("default", patterns.front().name);
    for (const Pattern& one : patterns) {
        HighFive::Group group = entry.createGroup(one.name);
        group.createAttribute("NX_class", std::string("NXdata"));
        group.createAttribute("signal", std::string("intensity_meas"));
        const std::string axis = one.tof ? "time_of_flight" : "two_theta";
        group.createAttribute("axes", axis);
        write_values(group, axis, one.x, one.tof ? "us" : "deg");
        write_values(group, "intensity_meas", one.measured, "counts");
        if (!one.errors.empty()) write_values(group, "intensity_meas_errors", one.errors, "counts");
        if (!one.calculated.empty()) {
            write_values(group, "intensity_calc", one.calculated, "counts");
            group.createAttribute("auxiliary_signals", std::vector<std::string>{"intensity_calc"});
        }
    }
}

// A bound on what a project collection may hold, checked before any data are read.
constexpr std::size_t kMaxMembers = 100000;
constexpr std::size_t kMaxDepth = 64;

// The collection's members as (name, size), every object checked before any data are read: only hard links, each
// object reached once (so no cycle and no shared group), groups and one-dimensional uint8 datasets only, within the
// bounds above.
void list_members(const HighFive::Group& group, const std::string& prefix, std::size_t depth,
                  std::vector<ProjectH5Member>& members) {
    if (depth > kMaxDepth) throw std::invalid_argument(std::string(kCollection) + " nests deeper than allowed");
    for (const std::string& name : group.listObjectNames()) {
        std::string relative = prefix;
        if (!relative.empty()) relative += '/';
        relative += name;
        std::string shown(kCollection);
        shown += '/';
        shown += relative;
        if (group.getLinkType(name) != HighFive::LinkType::Hard)
            throw std::invalid_argument(shown + " is a link, not a project file");
        const HighFive::ObjectType type = group.getObjectType(name);
        if (type == HighFive::ObjectType::Group) {
            const HighFive::Group child = group.getGroup(name);
            if (child.getInfo().getRefCount() != 1) throw std::invalid_argument(shown + " is reached more than once");
            list_members(child, relative, depth + 1, members);
        } else if (type == HighFive::ObjectType::Dataset) {
            const HighFive::DataSet set = group.getDataSet(name);
            if (set.getInfo().getRefCount() != 1) throw std::invalid_argument(shown + " is reached more than once");
            // Its bytes must be in this file: external raw storage or a virtual dataset would read other files.
            {
                const hid_t create = H5Dget_create_plist(set.getId());
                const int external = create < 0 ? -1 : H5Pget_external_count(create);
                const H5D_layout_t layout = create < 0 ? H5D_LAYOUT_ERROR : H5Pget_layout(create);
                if (create >= 0) H5Pclose(create);
                if (external != 0 || layout == H5D_VIRTUAL || layout == H5D_LAYOUT_ERROR)
                    throw std::invalid_argument(shown + " keeps its bytes outside the file");
            }
            const std::vector<std::size_t> dims = set.getDimensions();
            if (dims.size() != 1 || set.getDataType() != HighFive::create_datatype<std::uint8_t>())
                throw std::invalid_argument(shown + " is not a project file (a one-dimensional uint8 dataset)");
            members.push_back({relative, dims[0]});
            if (members.size() > kMaxMembers) throw std::invalid_argument(std::string(kCollection) + " holds too many files");
        } else {
            throw std::invalid_argument(shown + " is not a project file");
        }
    }
}

HighFive::DataSet member_set(const HighFive::File& file, const std::string& name) {
    return file.getGroup(kCollection).getDataSet(name);
}

}  // namespace

void write_project_h5(const std::string& directory, const std::vector<std::string>& members, const std::string& path) {
    write_project_h5(directory, members, path, {});
}

void write_project_h5(const std::string& directory, const std::vector<std::string>& members, const std::string& path,
                      const std::map<std::string, std::string>& replaced) {
    const std::vector<Pattern> patterns = patterns_of(directory);
    Worker::instance().run([&] {
        // The refusal is reported as one message; HDF5's own error stack is not printed.
        const HighFive::SilenceHDF5 quiet;
        try {
            HighFive::File file(path, HighFive::File::Truncate);
            file.createAttribute("default", std::string("entry"));
            HighFive::Group entry = file.createGroup("entry");
            entry.createAttribute("NX_class", std::string("NXentry"));
            HighFive::Group collection = entry.createGroup("edi_project");
            collection.createAttribute("NX_class", std::string("NXcollection"));
            collection.createAttribute("edi_links", std::string("archive"));  // links read from the file's place
            // Each file is copied a chunk at a time, so a large member is never held whole.
            std::vector<char> chunk(kChunkBytes);
            for (const std::string& name : members) {
                const std::filesystem::path source = std::filesystem::path(directory) / name;
                const auto found = replaced.find(name);
                const bool held = found != replaced.end();
                std::ifstream file_in;
                std::istringstream text_in(held ? found->second : std::string());
                if (!held) file_in.open(source, std::ios::binary);
                std::istream& in = held ? static_cast<std::istream&>(text_in) : file_in;
                std::error_code error;
                const std::uintmax_t size = held ? found->second.size() : std::filesystem::file_size(source, error);
                if (!in || error) throw std::invalid_argument("cannot read " + source.string());
                const auto bytes = static_cast<std::size_t>(size);
                const HighFive::DataSpace space(std::vector<std::size_t>{bytes});
                HighFive::DataSetCreateProps props;
                if (bytes != 0) {
                    props.add(HighFive::Chunking(std::vector<hsize_t>{std::min(bytes, kChunkBytes)}));
                    props.add(HighFive::Deflate(4));
                }
                HighFive::DataSet set =
                    collection.createDataSet(name, space, HighFive::create_datatype<std::uint8_t>(), props);
                for (std::size_t offset = 0; offset < bytes;) {
                    const std::size_t count = std::min(kChunkBytes, bytes - offset);
                    if (!in.read(chunk.data(), static_cast<std::streamsize>(count)))
                        throw std::invalid_argument("cannot read " + source.string());
                    set.select({offset}, {count}).write_raw(reinterpret_cast<const std::uint8_t*>(chunk.data()));
                    offset += count;
                }
                // A file that grew while it was copied is not the file that was listed.
                if (in.peek() != std::char_traits<char>::eof())
                    throw std::invalid_argument(source.string() + " changed while it was saved");
            }
            write_nexus_layer(entry, patterns);
            file.flush();
        } catch (const HighFive::Exception& error) {
            throw std::invalid_argument("cannot write " + path + ": " + error.what());
        }
    });
}

bool project_h5_links_marked(const std::string& path) {
    bool marked = false;
    Worker::instance().run([&] {
        const HighFive::SilenceHDF5 quiet;
        try {
            const HighFive::File file(path, HighFive::File::ReadOnly);
            const HighFive::Group collection = file.getGroup(kCollection);
            if (collection.hasAttribute("edi_links")) {
                std::string value;
                collection.getAttribute("edi_links").read(value);
                marked = value == "archive";
            }
        } catch (const HighFive::Exception&) {  // unreadable: read as unmarked, and the unpack reports the file
        }
    });
    return marked;
}

void read_project_h5(const std::string& path, const std::function<void(const std::vector<ProjectH5Member>&)>& check,
                     const std::function<void(const std::string&, std::string_view, bool)>& write) {
    Worker::instance().run([&] {
        const HighFive::SilenceHDF5 quiet;
        try {
            const HighFive::File file(path, HighFive::File::ReadOnly);
            // The collection itself is this file's: each step of its path is looked at as a link before anything
            // goes through it, so a soft or external link is refused without opening what it names.
            {
                const std::string_view whole(kCollection);
                HighFive::Group at = file.getGroup("/");
                std::size_t from = whole.find_first_not_of('/');
                while (from != std::string_view::npos) {
                    const std::size_t end = whole.find('/', from);
                    const std::string step(whole.substr(from, end == std::string_view::npos ? std::string_view::npos : end - from));
                    if (!at.exist(step))  // throws when the file cannot be read
                        throw std::invalid_argument(path + " is not an edi project: it holds no " + std::string(kCollection));
                    if (at.getLinkType(step) != HighFive::LinkType::Hard)
                        throw std::invalid_argument(path + " is not an edi project: " + std::string(kCollection) +
                                                    " is a link, not part of the file");
                    if (at.getObjectType(step) != HighFive::ObjectType::Group)
                        throw std::invalid_argument(path + " is not an edi project: it holds no " + std::string(kCollection));
                    at = at.getGroup(step);
                    from = end == std::string_view::npos ? end : whole.find_first_not_of('/', end);
                }
            }
            std::vector<ProjectH5Member> members;
            list_members(file.getGroup(kCollection), "", 0, members);
            std::sort(members.begin(), members.end(),
                      [](const ProjectH5Member& a, const ProjectH5Member& b) { return a.name < b.name; });
            check(members);
            std::vector<char> chunk(kChunkBytes);
            for (const ProjectH5Member& member : members) {
                const HighFive::DataSet set = member_set(file, member.name);
                if (member.size == 0) write(member.name, {}, true);
                for (std::size_t offset = 0; offset < member.size;) {
                    const std::size_t count = std::min(kChunkBytes, static_cast<std::size_t>(member.size) - offset);
                    set.select({offset}, {count}).read_raw(reinterpret_cast<std::uint8_t*>(chunk.data()));
                    offset += count;
                    write(member.name, std::string_view(chunk.data(), count), offset == member.size);
                }
            }
        } catch (const HighFive::Exception& error) {
            throw std::invalid_argument(path + " could not be read as HDF5: " + error.what());
        }
    });
}

#else

void write_project_h5(const std::string&, const std::vector<std::string>&, const std::string& path) {
    throw std::invalid_argument(path + ": this build of edi does not write HDF5 files");
}

void write_project_h5(const std::string&, const std::vector<std::string>&, const std::string& path,
                      const std::map<std::string, std::string>&) {
    throw std::invalid_argument(path + ": this build of edi does not write HDF5 files");
}

bool project_h5_links_marked(const std::string&) { return false; }

void read_project_h5(const std::string& path, const std::function<void(const std::vector<ProjectH5Member>&)>&,
                     const std::function<void(const std::string&, std::string_view, bool)>&) {
    throw std::invalid_argument(path + " is an HDF5 file, which this build of edi does not read");
}

#endif

}  // namespace edi::nexus
