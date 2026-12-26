// SPDX-License-Identifier: BSD-3-Clause
#include "edi/ascii_text.hpp"
#include "edi/online_location.hpp"

#include <algorithm>
#include <cctype>
#include <set>
#include <stdexcept>
#include <utility>

#include "edi/safe_names.hpp"
#include "json.hpp"

namespace edi::online {
namespace {

std::string trimmed(const std::string& text) {
    const auto first = text.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return {};
    const auto last = text.find_last_not_of(" \t\r\n");
    return text.substr(first, last - first + 1);
}

std::vector<std::string> segments(const std::string& path) {
    std::vector<std::string> out;
    std::size_t start = 0;
    while (start <= path.size()) {
        const auto slash = path.find('/', start);
        const std::string part = path.substr(start, slash == std::string::npos ? std::string::npos : slash - start);
        if (!part.empty()) out.push_back(part);
        if (slash == std::string::npos) break;
        start = slash + 1;
    }
    return out;
}

std::string joined(const std::vector<std::string>& parts, std::size_t from) {
    std::string out;
    for (std::size_t i = from; i < parts.size(); ++i) out += (out.empty() ? "" : "/") + parts[i];
    return out;
}

std::string without_query(const std::string& address) {
    return address.substr(0, address.find_first_of("?#"));
}

int hex_value(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

std::string percent_decoded(const std::string& text) {
    std::string out;
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '%' && i + 2 < text.size() && hex_value(text[i + 1]) >= 0 && hex_value(text[i + 2]) >= 0) {
            out += static_cast<char>(hex_value(text[i + 1]) * 16 + hex_value(text[i + 2]));
            i += 2;
        } else {
            out += text[i];
        }
    }
    return out;
}

std::string folder_base(const std::string& address) {
    std::string base = without_query(address);
    if (base.empty() || base.back() != '/') base += '/';
    return base;
}

std::string raw_url(const GitHubAddress& at, const std::string& commit, const std::string& path) {
    return "https://raw.githubusercontent.com/" + at.owner + '/' + at.repo + '/' + commit + '/' + path;
}

// The last segment names a file when it has an extension; a folder address ends in '/' or has none.
bool names_file(const std::string& address) {
    const std::string path = without_query(address);
    if (path.empty() || path.back() == '/') return false;
    const auto scheme = path.find("://");
    const auto host_end = path.find('/', scheme == std::string::npos ? 0 : scheme + 3);
    if (host_end == std::string::npos) return false;
    const std::string last = path.substr(path.rfind('/') + 1);
    const auto dot = last.rfind('.');
    return dot != std::string::npos && dot > 0 && dot + 1 < last.size();
}

}  // namespace

bool is_commit(const std::string& ref) {
    return ref.size() == 40 && std::all_of(ref.begin(), ref.end(), [](char c) {
               return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
           });
}

std::optional<GitHubAddress> parse_github(const std::string& text) {
    std::string address = without_query(trimmed(text));
    for (const char* scheme : {"https://", "http://"})
        if (address.rfind(scheme, 0) == 0) address = address.substr(std::string(scheme).size());
    const std::vector<std::string> parts = segments(address);
    if (parts.empty()) return std::nullopt;
    GitHubAddress at;
    if (parts[0] == "github.com" || parts[0] == "www.github.com") {
        if (parts.size() < 3) return std::nullopt;
        at.owner = parts[1];
        at.repo = parts[2];
        if (parts.size() >= 5 && (parts[3] == "blob" || parts[3] == "tree")) {
            at.kind = parts[3];
            at.ref = parts[4];
            at.path = joined(parts, 5);
        } else if (parts.size() > 3) {
            return std::nullopt;
        }
        return at;
    }
    if (parts[0] == "raw.githubusercontent.com") {
        if (parts.size() < 5) return std::nullopt;
        at.owner = parts[1];
        at.repo = parts[2];
        at.kind = "raw";
        at.ref = parts[3];
        at.path = joined(parts, 4);
        return at;
    }
    return std::nullopt;
}

std::vector<LocatedFile> listing_files(const std::string& base_address, const std::string& html,
                                       std::vector<std::string>* left_out) {
    const std::string base = folder_base(base_address);
    std::set<std::string> names, unsaved;
    std::string lowered = html;
    lowered = ascii_lower(std::move(lowered));
    for (std::size_t at = lowered.find("href"); at != std::string::npos; at = lowered.find("href", at + 4)) {
        std::size_t i = at + 4;
        while (i < html.size() && std::isspace(static_cast<unsigned char>(html[i]))) ++i;
        if (i >= html.size() || html[i] != '=') continue;
        ++i;
        while (i < html.size() && std::isspace(static_cast<unsigned char>(html[i]))) ++i;
        if (i >= html.size()) break;
        const char quote = html[i];
        std::string target;
        if (quote == '"' || quote == '\'') {
            const auto end = html.find(quote, i + 1);
            if (end == std::string::npos) break;
            target = html.substr(i + 1, end - i - 1);
        } else {
            const auto end = html.find_first_of(" \t\r\n>", i);
            target = html.substr(i, end == std::string::npos ? std::string::npos : end - i);
        }
        if (target.rfind(base, 0) == 0) target = target.substr(base.size());
        if (target.rfind("./", 0) == 0) target = target.substr(2);
        if (target.empty() || target.find_first_of("?#:/\\") != std::string::npos) continue;
        const std::string name = percent_decoded(target);
        if (name == "." || name == ".." || name.find('/') != std::string::npos) continue;
        if (admitted_name(name))
            names.insert(name);
        else
            unsaved.insert(shown_name(name));
    }
    if (left_out != nullptr) left_out->assign(unsaved.begin(), unsaved.end());
    std::vector<LocatedFile> files;
    files.reserve(names.size());
    for (const auto& name : names) files.push_back({name, base + name, {}, -1});
    return files;
}

std::string left_out_names_text(const std::vector<std::string>& left_out) {
    const std::string files = left_out.size() == 1 ? "1 file is left out because of its name, "
                                                   : std::to_string(left_out.size()) +
                                                         " files are left out because of their names, such as ";
    return files + left_out.at(0) + ": a name may hold letters without accents, digits, '.', '_' and '-'";
}

Resolve::Resolve(const std::string& address) : address_(trimmed(address)) {
    if (address_.empty()) {
        finish("give a web address");
        return;
    }
    github_ = parse_github(address_);
    if (github_) {
        start_github(*github_);
        return;
    }
    if (address_.rfind("https://", 0) != 0 && address_.rfind("http://", 0) != 0) {
        finish("give a web address starting with https://");
        return;
    }
    if (names_file(address_)) {
        const std::string path = without_query(address_);
        const std::string name = percent_decoded(path.substr(path.rfind('/') + 1));
        if (!admitted_name(name)) {
            finish("the file name " + shown_name(name) + " is not one edi saves");
            return;
        }
        location_.link_url = address_;
        location_.files.push_back({name, address_, {}, -1});
        finish({});
        return;
    }
    step_ = Step::index;
    url_ = location_url(without_query(address_), "index.json");
}

void Resolve::finish(std::string error, bool unreachable) {
    error_ = std::move(error);
    unreachable_ = unreachable;
    done_ = true;
    url_.clear();
}

void Resolve::start_github(const GitHubAddress& at) {
    if (at.kind.empty()) {
        finish("name a file (blob) or folder (tree) in the repository, not the repository itself");
        return;
    }
    if (at.path.empty() && at.kind != "tree") {
        finish("the address names no file");
        return;
    }
    if (is_commit(at.ref)) {
        after_commit(at);
        return;
    }
    step_ = Step::commit;
    url_ = "https://api.github.com/repos/" + at.owner + '/' + at.repo + "/commits/" + at.ref;
}

void Resolve::after_commit(const GitHubAddress& at) {
    if (at.kind == "tree") {
        location_.folder = true;
        location_.link_url = "https://github.com/" + at.owner + '/' + at.repo + "/tree/" + at.ref +
                             (at.path.empty() ? "" : "/" + at.path);
        step_ = Step::contents;
        url_ = "https://api.github.com/repos/" + at.owner + '/' + at.repo + "/contents" +
               (at.path.empty() ? "" : "/" + at.path) + "?ref=" + at.ref;
        return;
    }
    const std::string name = at.path.substr(at.path.rfind('/') + 1);
    if (!admitted_name(name)) {
        finish("the file name " + shown_name(name) + " is not one edi saves");
        return;
    }
    location_.link_url = raw_url(at, at.ref, at.path);
    location_.files.push_back({name, location_.link_url, {}, -1});
    finish({});
}

void Resolve::answered(const std::string& bytes) {
    if (done_) return;
    try {
        switch (step_) {
            case Step::commit: {
                if (!github_) throw std::logic_error("a commit was asked only for a GitHub address");
                GitHubAddress& at = *github_;
                const json::Value answer = json::parse(bytes);
                const std::string sha = answer.at("sha").string("sha");
                if (!is_commit(sha)) throw std::invalid_argument("GitHub answered no commit for " + at.ref);
                at.ref = sha;
                after_commit(at);
                return;
            }
            case Step::contents: {
                if (!github_) throw std::logic_error("a folder's contents were asked only for a GitHub address");
                const GitHubAddress& at = *github_;
                const json::Value answer = json::parse(bytes);
                if (!std::holds_alternative<json::Array>(answer.data))
                    throw std::invalid_argument("the address names a file; use its blob address");
                std::vector<LocatedFile> files;
                std::vector<std::string> left_out;
                for (const json::Value& item : answer.array("contents")) {
                    if (item.get("type").is_null() || item.at("type").string("type") != "file") continue;
                    const std::string name = item.at("name").string("name");
                    if (!admitted_name(name)) {
                        left_out.push_back(shown_name(name));
                        continue;
                    }
                    const json::Value& size = item.get("size");
                    const std::string path = at.path.empty() ? name : at.path + '/' + name;
                    files.push_back({name, raw_url(at, at.ref, path), {},
                                     size.is_null() ? -1 : static_cast<long long>(size.number("size"))});
                }
                std::sort(files.begin(), files.end(),
                          [](const LocatedFile& a, const LocatedFile& b) { return a.name < b.name; });
                std::sort(left_out.begin(), left_out.end());
                if (files.empty())
                    throw std::invalid_argument(left_out.empty() ? "the folder holds no files"
                                                                 : left_out_names_text(left_out));
                location_.files = std::move(files);
                location_.left_out = std::move(left_out);
                finish({});
                return;
            }
            case Step::index: {
                Index index = parse_index(bytes);
                location_.folder = true;
                location_.link_url = without_query(address_);
                location_.index_base = location_.link_url;
                location_.index = std::move(index);
                finish({});
                return;
            }
            case Step::listing: {
                std::vector<std::string> left_out;
                std::vector<LocatedFile> files = listing_files(address_, bytes, &left_out);
                if (files.empty())
                    throw std::invalid_argument(left_out.empty()
                                                    ? "the address serves neither an index.json nor a listing of files"
                                                    : left_out_names_text(left_out));
                location_.folder = true;
                location_.link_url = folder_base(address_);
                location_.files = std::move(files);
                location_.left_out = std::move(left_out);
                finish({});
                return;
            }
        }
    } catch (const std::exception& error) {
        if (step_ == Step::index) {
            // Not an index: read the address as a directory listing.
            step_ = Step::listing;
            url_ = folder_base(address_);
            return;
        }
        finish(error.what());
    }
}

void Resolve::failed(const std::string& message, bool outage) {
    if (done_) return;
    // A folder without an index.json is read from its listing, whatever the index request answered: a reader that
    // cannot tell a 404 from an outage still finds the folder, and an outage fails the listing too.
    if (step_ == Step::index) {
        step_ = Step::listing;
        url_ = folder_base(address_);
        return;
    }
    finish(message, outage);
}

Location resolve_location(const std::string& address, const Transport& transport) {
    Resolve resolve(address);
    while (!resolve.done()) {
        const Reply reply = transport(resolve.url(), kMetadataBytes);  // a listing or a probe, never the data
        if (reply.ok)
            resolve.answered(reply.bytes);
        else
            resolve.failed(reply.error, reply.outage);
    }
    if (resolve.unreachable()) throw Unreachable(resolve.error());
    if (!resolve.ok()) throw std::invalid_argument(resolve.error());
    return resolve.location();
}

}  // namespace edi::online
