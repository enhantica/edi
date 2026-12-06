// SPDX-License-Identifier: BSD-3-Clause
// A project saved as one HDF5 file (ADR-0130): the project folder's files byte for byte, each a uint8 dataset in the
// NXcollection /entry/edi_project, so opening it unpacks the same folder a .zip gives.
#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>

#include "edi/nexus.hpp"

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

std::string file_bytes(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::invalid_argument("cannot read " + path.string());
    // Through rdbuf rather than istreambuf_iterator, which GCC 14 reports as a null dereference once inlined.
    std::ostringstream bytes;
    bytes << in.rdbuf();
    if (in.bad()) throw std::invalid_argument("cannot read " + path.string());
    return std::move(bytes).str();
}

void collect(const HighFive::Group& group, const std::string& prefix,
             std::vector<std::pair<std::string, std::string>>& members) {
    for (const std::string& name : group.listObjectNames()) {
        std::string relative = prefix;
        if (!relative.empty()) relative += '/';
        relative += name;
        const HighFive::ObjectType type = group.getObjectType(name);
        if (type == HighFive::ObjectType::Group) {
            collect(group.getGroup(name), relative, members);
        } else if (type == HighFive::ObjectType::Dataset) {
            const HighFive::DataSet set = group.getDataSet(name);
            const std::vector<std::size_t> dims = set.getDimensions();
            if (dims.size() != 1 || set.getDataType() != HighFive::create_datatype<std::uint8_t>())
                throw std::invalid_argument(std::string(kCollection) + "/" + relative +
                                            " is not a project file (a one-dimensional uint8 dataset)");
            std::string bytes(dims[0], '\0');
            if (!bytes.empty()) set.read_raw(reinterpret_cast<std::uint8_t*>(bytes.data()));
            members.emplace_back(relative, std::move(bytes));
        }
    }
}

}  // namespace

void write_project_h5(const std::string& directory, const std::vector<std::string>& members, const std::string& path) {
    Worker::instance().run([&] {
        try {
            HighFive::File file(path, HighFive::File::Truncate);
            file.createAttribute("default", std::string("entry"));
            HighFive::Group entry = file.createGroup("entry");
            entry.createAttribute("NX_class", std::string("NXentry"));
            HighFive::Group collection = entry.createGroup("edi_project");
            collection.createAttribute("NX_class", std::string("NXcollection"));
            for (const std::string& name : members) {
                const std::string bytes = file_bytes(std::filesystem::path(directory) / name);
                const HighFive::DataSpace space(std::vector<std::size_t>{bytes.size()});
                HighFive::DataSetCreateProps props;
                if (!bytes.empty()) {
                    props.add(HighFive::Chunking(std::vector<hsize_t>{std::min(bytes.size(), kChunkBytes)}));
                    props.add(HighFive::Deflate(4));
                }
                HighFive::DataSet set =
                    collection.createDataSet(name, space, HighFive::create_datatype<std::uint8_t>(), props);
                if (!bytes.empty()) set.write_raw(reinterpret_cast<const std::uint8_t*>(bytes.data()));
            }
            file.flush();
        } catch (const HighFive::Exception& error) {
            throw std::invalid_argument("cannot write " + path + ": " + error.what());
        }
    });
}

std::vector<std::pair<std::string, std::string>> read_project_h5(const std::string& path) {
    return Worker::instance().run([&] {
        try {
            const HighFive::File file(path, HighFive::File::ReadOnly);
            if (!file.exist(kCollection) || file.getObjectType(kCollection) != HighFive::ObjectType::Group)
                throw std::invalid_argument(path + " is not an edi project: it holds no " + std::string(kCollection));
            std::vector<std::pair<std::string, std::string>> members;
            collect(file.getGroup(kCollection), "", members);
            std::sort(members.begin(), members.end());
            return members;
        } catch (const HighFive::Exception& error) {
            throw std::invalid_argument(path + " could not be read as HDF5: " + error.what());
        }
    });
}

#else

void write_project_h5(const std::string&, const std::vector<std::string>&, const std::string& path) {
    throw std::invalid_argument(path + ": this build of edi does not write HDF5 files");
}

std::vector<std::pair<std::string, std::string>> read_project_h5(const std::string& path) {
    throw std::invalid_argument(path + " is an HDF5 file, which this build of edi does not read");
}

#endif

}  // namespace edi::nexus
