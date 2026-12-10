// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <QString>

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
WrongPlace wrong_place(const QString& file, LoadPlace place, FileAt at);
// The same for a file on this computer whose load was refused with `refusal`, which stays when it says more.
QString refusal_in_place(const QString& refusal, const QString& file, LoadPlace place);

}  // namespace edi_app
