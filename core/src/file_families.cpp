// SPDX-License-Identifier: BSD-3-Clause
#include "edi/file_families.hpp"

#include <algorithm>
#include <filesystem>

#include "edi/ascii_text.hpp"
#include "edi/display.hpp"
#include "edi/instrument_file.hpp"
#include "edi/nexus.hpp"

namespace edi {

const std::vector<FileFamily>& measured_file_families(SampleFormEnum sample) {
    // tools/checks/load_menus.py reads the extensions from these two lists.
    static const std::vector<FileFamily> powder{
        {"text", "Text columns", {".xye", ".xy", ".dat", ".txt", ".csv"}},
        {"gsas", "GSAS", {".gss", ".gsa", ".gda", ".gsas", ".fxye"}},
        // GSAS records are also saved under these two names.
        {"raw", "Instrument raw", {".raw", ".xra"}},
        // Diffractometer files; a Bruker or STOE .raw is told from a GSAS one by what it holds.
        {"bruker", "Bruker", {".brml"}},
        {"panalytical", "PANalytical", {".xrdml"}},
        {"rigaku", "Rigaku", {".ras", ".rasx"}},
        {"nexus", "NeXus / HDF5", {".nxs", ".nx5", ".h5", ".hdf5", ".hdf"}, nexus::available()},
    };
    static const std::vector<FileFamily> single_crystal{
        {"reflections", category_label("refln"), {".int", ".hkl", ".dat", ".txt"}},
    };
    return sample == SampleFormEnum::SINGLE_CRYSTAL ? single_crystal : powder;
}

const std::vector<FileFamily>& instrument_file_families() {
    static const std::vector<FileFamily> families = [] {
        std::vector<FileFamily> listed;
        for (const InstrumentFormat& format : instrument_formats()) listed.push_back({format.key, format.program, format.suffixes});
        return listed;
    }();
    return families;
}

const FileFamily* file_family_of(const std::vector<FileFamily>& families, const std::string& name) {
    const std::string extension = ascii_lower(std::filesystem::path(name).extension().string());
    const auto found = std::ranges::find_if(families, [&extension](const FileFamily& family) {
        return std::ranges::find(family.extensions, extension) != family.extensions.end();
    });
    return found == families.end() ? nullptr : &*found;
}

}  // namespace edi
