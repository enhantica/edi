// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include <string>
#include <vector>

#include "edi/online_fetch.hpp"

namespace edi {
class Project;
}

/// Reading a project's linked measured data before a fit, once for every interface (ADR-0129): the app, the command
/// line and Python each supply only their transport.
namespace edi::online {

/// Fill each experiment that links a collection file (`_data_source.collection_id` and `digest`) and holds no data
/// yet: from the shared cache when it holds the file, else read from the collection at `sources` through
/// `transport`, checked against the digest, cached, and read into the experiment. Nothing is read for a project
/// without such links. Throws Unreachable naming the files no location could serve, std::invalid_argument for a
/// file that does not match its link.
void fill_linked_data(Project& project, const std::vector<std::string>& sources, const Transport& transport);

}  // namespace edi::online
