// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <QString>

#include <memory>

namespace edi {
struct ProjectFiles;
}

namespace edi_app {

// One Save project as, or Save a copy, from the system's dialog to its end (ADR-0052). The next one, a Cancel or another
// project ends it.
struct SaveAsRequest {
    int id = 0;
    double generation = 0;  // the project it is for (Session::projectGeneration)
    bool copy = false;
    QString data;     // setNextSaveData's answer
    QString place;    // the answer of the dialog, with its ending
    bool zip = false;
    bool own = false;  // `place` is the project's own
    // The archive at `place` when the dialog answered, the only one that may be replaced; null for a name nothing had.
    std::shared_ptr<const edi::ProjectFiles> seen;
    QString refusal;  // why that archive could not be read
};

}  // namespace edi_app
