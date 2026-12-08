// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include <cstdint>
#include <string>

#include "edi/online_fetch.hpp"

namespace edi_cli {

/// Read one URL for the core's downloads: http(s) through the operating system's HTTPS (WinHTTP on Windows, the
/// system libcurl elsewhere), anything else from disk. A transport or server failure is an outage, a refusal such as a
/// 404 is an answer (edi ADR-0068).
edi::online::Reply fetch(const std::string& url);

/// The body at `url` written to `path` as it arrives, at most `limit` bytes (edi::online::FileTransport).
edi::online::FileReply fetch_to_file(const std::string& url, const std::string& path, std::uint64_t limit);

/// Bytes `first` to `last` of a web file, with the answer's status and `Content-Range`, for the core's block reads.
edi::online::RangeReply fetch_range(const std::string& url, std::uint64_t first, std::uint64_t last);

/// Whether http(s) can be read on this system; when not, `why` says what is missing.
bool web_available(std::string& why);

}  // namespace edi_cli
