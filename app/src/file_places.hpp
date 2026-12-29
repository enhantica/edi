// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <QString>

#include <cstdint>
#include <optional>

namespace edi {
enum class EdiTextKind : std::uint8_t;
}

namespace edi_app {

// Where a file was given: Load structure, Load experiment, the measured data of an experiment, or opening a project.
enum class LoadPlace { Structures, Experiments, Datasets, Project };
// A file at a web address is known by its name only; one on this computer can be read.
enum class FileAt { Web, Disk };

struct WrongPlace {
    QString text;           // what the file holds and where it loads; empty when it may belong here or its type is unknown
    bool any_text = false;  // only a name that any text file can have (.txt, .dat, .csv) speaks for measured data
};

// The one wording for a file given in the wrong place. Asked once the file was refused there: a CIF can hold a structure,
// an experiment or both, so its name alone refuses nothing.
// `known`: what an .edi file on this computer holds, when it was found already, so the file is not opened again.
WrongPlace wrong_place(const QString& file, LoadPlace place, FileAt at, std::optional<edi::EdiTextKind> known = std::nullopt);
// The same for a file on this computer whose load was refused with `refusal`, which stays when it says more.
QString refusal_in_place(const QString& refusal, const QString& file, LoadPlace place,
                         std::optional<edi::EdiTextKind> known = std::nullopt);
// What the .edi file at `file` holds, read now; Other when it cannot be read.
edi::EdiTextKind edi_file_kind(const QString& file);

// Copies the file `from` to `to`, which is not there yet, both by the names given: macOS keeps an accented name in the
// spelling it is made with, and Qt would make it in its own. Elsewhere Qt's copy, which on Windows takes long paths.
bool copy_file_by_name(const std::string& from, const std::string& to);

}  // namespace edi_app
