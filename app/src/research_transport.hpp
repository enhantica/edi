// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "edi/research.hpp"

namespace edi_app {

/// The research tool's HTTPS GET (edi ADR-0124 §2), for a worker thread. It connects to a checked DNS address
/// and verifies TLS against the original host. The lookup shares the transfer deadline.
edi::research::Response research_get(const std::string& url, const edi::research::Limits& limits);

}  // namespace edi_app
