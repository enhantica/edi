// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include <optional>
#include <string>
#include <vector>

#include "edi/online_fetch.hpp"
#include "edi/online_index.hpp"

/// What a web address the user types names (ADR-0130): one file, or the files of one folder. GitHub addresses are
/// pinned to a commit, so a saved link never follows a moving branch. The core decides which URLs to read and in what
/// order; an interface supplies the transport.
namespace edi::online {

/// One file a web address names.
struct LocatedFile {
    std::string name;    ///< the file's name, one admitted segment
    std::string url;     ///< where its bytes are read
    std::string sha256;  ///< when an index records it
    long long bytes = -1;
};

/// A resolved web address.
struct Location {
    bool folder = false;
    /// What a link saves: a file's URL (for GitHub, raw at the commit), or the folder's address pinned to its commit.
    std::string link_url;
    /// The file, or the folder's files in bytewise name order; subfolders are not listed.
    std::vector<LocatedFile> files;
    /// The folder's files that are left out because edi does not save their names (ADR-0075), by name, fit to show.
    std::vector<std::string> left_out;
    /// A folder serving an edi `index.json`, read as a collection (ADR-0068): its location and index.
    std::optional<Index> index;
    std::string index_base;
};

/// A GitHub address split into its parts; `kind` is "blob", "tree", "raw" or empty for a repository root.
struct GitHubAddress {
    std::string owner, repo, kind, ref, path;
};
/// The parts of a github.com or raw.githubusercontent.com address, or nothing for any other address.
std::optional<GitHubAddress> parse_github(const std::string& address);

/// Whether `ref` is a full commit id: 40 hex digits.
bool is_commit(const std::string& ref);

/// The file links an HTTP directory listing at `base` names in that folder: relative links of one segment, not
/// queries, fragments, parents or subfolders; each resolved against `base`, by bytewise name, each once. Files whose
/// names edi does not save go to `left_out` instead, as in Location.
std::vector<LocatedFile> listing_files(const std::string& base, const std::string& html,
                                       std::vector<std::string>* left_out = nullptr);

/// The sentence that says `left_out` (not empty) are left out and why, with the first as the example.
std::string left_out_names_text(const std::vector<std::string>& left_out);

/// Resolving one address. Drive it until `done()`: read `url()`, then report `answered(bytes)` or
/// `failed(message, outage)`; a refusal such as a 404 is `failed(..., false)`.
class Resolve {
   public:
    explicit Resolve(const std::string& address);
    bool done() const noexcept { return done_; }
    const std::string& url() const noexcept { return url_; }
    void answered(const std::string& bytes);
    void failed(const std::string& message, bool outage);
    bool ok() const noexcept { return done_ && error_.empty(); }
    const std::string& error() const noexcept { return error_; }
    bool unreachable() const noexcept { return unreachable_; }
    /// After a successful resolve.
    const Location& location() const noexcept { return location_; }

   private:
    enum class Step { commit, contents, index, listing };
    void finish(std::string error, bool unreachable = false);
    void start_github(const GitHubAddress& at);
    void after_commit(const GitHubAddress& at);
    std::string address_;
    std::optional<GitHubAddress> github_;
    Step step_ = Step::index;
    std::string url_, error_;
    bool done_ = false, unreachable_ = false;
    Location location_;
};

/// Drive a Resolve through a blocking transport. Throws Unreachable when the host could not be reached,
/// std::invalid_argument for a refusal.
Location resolve_location(const std::string& address, const Transport& transport);

}  // namespace edi::online
