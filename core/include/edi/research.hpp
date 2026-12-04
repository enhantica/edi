// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_RESEARCH_HPP
#define EDI_RESEARCH_HPP

// The assistant's research tool (edi ADR-0124 §2): search and fetch over a versioned catalogue of trusted sources.
// Pages the build bundles (edi's guides, the physics reference) are served from memory; any other catalogued page is
// read by an HTTPS GET to its exact origin and path through a transport the interface supplies, and every redirect is
// checked again. A paper the catalogue only cites answers with its citation.

#include <cstddef>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace edi::research {

struct Limits {
    std::size_t query_chars = 256;
    std::size_t results = 5;
    std::size_t redirects = 2;
    std::size_t body_bytes = std::size_t{1024} * 1024;
    std::size_t text_bytes = std::size_t{8} * 1024;
    int timeout_ms = 10000;
};

/// One catalogued source. `access` is bundled (served from this build), full (read over HTTPS) or metadata (cited
/// only).
struct Source {
    std::string id, group, title, url, citation, doi, summary, access;
    std::vector<std::string> keywords;
    std::string text;  ///< a bundled page's text, without its front matter
};

struct Catalogue {
    std::string version;
    std::vector<Source> sources;
};

/// The catalogue this build ships, bundled pages included.
const Catalogue& catalogue();

/// A catalogue from its JSON text alone, without bundled pages. Throws std::invalid_argument for a malformed one.
Catalogue parse_catalogue(const std::string& text);

struct Hit {
    std::string id, group, title, url, snippet;
    double score = 0.0;
};

/// The best matches for a public query, at most `limits.results`, optionally within one group. Throws
/// std::invalid_argument for an empty query or one longer than `limits.query_chars`.
std::vector<Hit> search(const Catalogue& catalogue, std::string_view query, std::string_view group = {},
                        const Limits& limits = {});

enum class Status { ok, not_found, source_denied, metadata_only, truncated, timeout };
const char* status_token(Status status);

/// What a transport answers for one GET. It follows no redirect itself, reads at most `limits.body_bytes + 1` bytes,
/// gives up after `limits.timeout_ms`, sends no cookie or credential, and refuses to connect to an address for which
/// `private_address` is true.
struct Response {
    int status = 0;
    std::string location;      ///< the Location header of a redirect
    std::string content_type;  ///< without parameters
    std::string body;
    bool timed_out = false;
    std::string error;  ///< a transport failure, empty otherwise
};
using Get = std::function<Response(const std::string& url, const Limits& limits)>;

/// Why `url` may not be read, or empty when it may: HTTPS only, no credentials, the default port, no IP literal or
/// internal name, and an origin and path that a catalogued source names exactly.
std::string denial(const Catalogue& catalogue, std::string_view url);

/// Whether an address a host name resolved to is loopback, private, link-local, shared, multicast or reserved. A
/// transport checks it at connect time.
bool private_address(std::string_view address);

struct Fetched {
    Status status = Status::not_found;
    std::string id, group, title, url, citation, doi, revision, section, text, reason;
    std::size_t part = 1, parts = 1;
    std::vector<std::string> redirects;
};

/// A source by id, catalogued DOI or exact catalogued URL. `section` narrows a page to one heading; `part` picks the
/// next `limits.text_bytes` slice of a long one.
Fetched fetch(const Catalogue& catalogue, std::string_view target, const Get& get, std::string_view section = {},
              std::size_t part = 1, const Limits& limits = {});

/// The readable text of an HTML page: scripts, styles and markup removed, entities decoded, blank runs collapsed.
std::string text_from_html(std::string_view html);

/// The tool's one entry for every interface: a request {"operation": "search", "query", "group"?} or
/// {"operation": "fetch", "source", "section"?, "part"?} answered as JSON. Throws std::invalid_argument for a
/// malformed request.
std::string run(const std::string& request, const Get& get, const Catalogue& catalogue = research::catalogue(),
                const Limits& limits = {});

}  // namespace edi::research

#endif  // EDI_RESEARCH_HPP
