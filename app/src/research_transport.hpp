// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "edi/research.hpp"

namespace edi_app {

/// The research tool's HTTPS GET (edi ADR-0118 §2), for a worker thread: it resolves the host and refuses a private
/// address, follows no redirect, sends no cookie or stored credential, and stops at the byte and time limits.
edi::research::Response research_get(const std::string& url, const edi::research::Limits& limits);

}  // namespace edi_app
