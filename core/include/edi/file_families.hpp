// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <string>
#include <vector>

#include "edi/model.hpp"

namespace edi {

/// The files one line of a load menu offers (ADR-0017 §4): those of one program or one kind. A family only narrows what
/// the file chooser shows. Which reader opens a file is settled by the file, as for one named on the command line.
struct FileFamily {
    std::string key;   ///< stable, in the line's object name: "gsas", "fullprof-irf"
    std::string name;  ///< as the line shows it: "GSAS / GSAS-II"
    std::vector<std::string> extensions;  ///< lower case, with their dots
    bool available = true;                ///< false when this build has no reader for it
};

/// The families of measured data for a sample form, in the order a menu lists them. Within one list an extension is in one
/// family only.
const std::vector<FileFamily>& measured_file_families(SampleFormEnum sample);
/// One family per instrument file format (instrument_formats), in its order, with GSAS and GSAS-II in one.
const std::vector<FileFamily>& instrument_file_families();
/// The family of `families` that lists the file's extension, in either case, or null.
const FileFamily* file_family_of(const std::vector<FileFamily>& families, const std::string& name);
/// Whether the text is edi's own instrument file, which holds an instrument and nothing else of an experiment.
bool is_instrument_file_text(const std::string& text);

}  // namespace edi
