// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <map>
#include <string>
#include <vector>

#include "edi/online_link.hpp"

namespace edi_app {

// The files of a collection entry of several files, as downloaded for a linked scan (ADR-0130): the entry's list and
// each file's bytes by name. edi::prepare_scan checks them against the list and the list against the link's digest.
struct ScanFiles {
    std::vector<edi::online::ListedFile> members;
    std::map<std::string, std::string> bytes;
};

}  // namespace edi_app
