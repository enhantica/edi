// SPDX-License-Identifier: BSD-3-Clause
#include "edi/ascii_text.hpp"
#include "edi/research.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>

#include "edi/version.hpp"
#include "json.hpp"
#include "research_data.hpp"

namespace edi::research {
namespace {

std::string lower(std::string_view text) {
    std::string out(text);
    for (auto& c : out) c = ascii_lower(c);
    return out;
}

void replace_all(std::string& text, std::string_view field, std::string_view value) {
    for (auto at = text.find(field); at != std::string::npos; at = text.find(field, at + value.size()))
        text.replace(at, field.size(), value);
}

// Words of two or more letters or digits, lower case; common words carry no weight.
std::vector<std::string> words(std::string_view text) {
    static const std::set<std::string, std::less<>> common = {
        "a", "an", "and", "are", "as", "at", "be", "by", "do", "does", "for", "from", "how", "i", "in", "is", "it",
        "of", "on", "or", "the", "this", "to", "what", "when", "which", "why", "with"};
    std::vector<std::string> out;
    std::string word;
    const auto flush = [&] {
        if (word.size() >= 2 && !common.contains(word)) out.push_back(word);
        word.clear();
    };
    for (const char ch : text) {
        const auto c = static_cast<unsigned char>(ch);
        if (std::isalnum(c)) word.push_back(ascii_lower(ch));
        else flush();
    }
    flush();
    return out;
}

std::string without_front_matter(std::string_view text) {
    if (text.starts_with("---\n")) {
        const auto end = text.find("\n---\n", 3);
        if (end != std::string_view::npos) text.remove_prefix(end + 5);
    }
    while (!text.empty() && text.front() == '\n') text.remove_prefix(1);
    return std::string(text);
}

std::string first_heading(std::string_view text, std::string_view fallback) {
    for (std::size_t at = 0; at < text.size();) {
        const auto end = std::min(text.find('\n', at), text.size());
        const auto line = text.substr(at, end - at);
        if (line.starts_with("# ")) return std::string(line.substr(2));
        at = end + 1;
    }
    return std::string(fallback);
}

std::vector<std::string> strings(const json::Value& value, const char* name) {
    std::vector<std::string> out;
    if (value.get(name).is_null()) return out;
    for (const auto& item : value.at(name).array(name)) out.push_back(item.string(name));
    return out;
}

void check_members(const json::Value& value, std::initializer_list<std::string_view> allowed, const char* what) {
    for (const auto& [key, item] : value.object(what)) {
        (void)item;
        if (std::find(allowed.begin(), allowed.end(), key) == allowed.end())
            throw std::invalid_argument(std::string("Unknown ") + what + " field: " + key);
    }
}

struct Url {
    std::string scheme, host, port, target;  // target: path and query, no fragment
    bool userinfo = false;
};

std::optional<Url> parse_url(std::string_view text) {
    Url url;
    const auto colon = text.find("://");
    if (colon == std::string_view::npos) return std::nullopt;
    url.scheme = lower(text.substr(0, colon));
    text.remove_prefix(colon + 3);
    if (const auto hash = text.find('#'); hash != std::string_view::npos) text = text.substr(0, hash);
    const auto slash = text.find_first_of("/?");
    auto authority = text.substr(0, slash);
    url.target = slash == std::string_view::npos ? "/" : std::string(text.substr(slash));
    if (url.target.front() == '?') url.target.insert(0, "/");
    if (const auto at = authority.rfind('@'); at != std::string_view::npos) {
        url.userinfo = true;
        authority.remove_prefix(at + 1);
    }
    if (authority.starts_with("[")) {
        const auto close = authority.find(']');
        if (close == std::string_view::npos) return std::nullopt;
        url.host = lower(authority.substr(0, close + 1));
        authority.remove_prefix(close + 1);
        if (authority.starts_with(":")) url.port = std::string(authority.substr(1));
        else if (!authority.empty()) return std::nullopt;
    } else {
        const auto port = authority.find(':');
        url.host = lower(authority.substr(0, port));
        if (port != std::string_view::npos) url.port = std::string(authority.substr(port + 1));
    }
    while (!url.host.empty() && url.host.back() == '.') url.host.pop_back();
    if (url.host.empty()) return std::nullopt;
    return url;
}

bool ip_literal(const std::string& host) {
    if (host.front() == '[' || host.find(':') != std::string::npos) return true;
    // No top-level domain is numeric, so a numeric or hex last label is an address in some resolver's spelling.
    const auto label = host.substr(host.rfind('.') + 1);
    return label.starts_with("0x") ||
           std::all_of(label.begin(), label.end(), [](char c) { return std::isdigit(static_cast<unsigned char>(c)); });
}

bool internal_name(const std::string& host) {
    if (host.find('.') == std::string::npos) return true;
    for (const std::string_view suffix : {".localhost", ".local", ".internal", ".lan", ".home.arpa", ".corp"})
        if (host.ends_with(suffix)) return true;
    return false;
}

std::string origin_and_target(const Url& url) { return url.scheme + "://" + url.host + url.target; }

const Source* by_url(const Catalogue& catalogue, std::string_view text) {
    const auto url = parse_url(text);
    if (!url) return nullptr;
    const auto key = origin_and_target(*url);
    for (const auto& source : catalogue.sources) {
        const auto own = parse_url(source.url);
        if (own && origin_and_target(*own) == key) return &source;
    }
    return nullptr;
}

std::string doi_of(std::string_view target) {
    auto text = lower(target);
    for (const std::string_view prefix : {"https://doi.org/", "http://doi.org/", "https://dx.doi.org/", "doi:"})
        if (text.starts_with(prefix)) return text.substr(prefix.size());
    return text.starts_with("10.") ? text : std::string();
}

// The slice of a heading's section: from the heading to the next heading of the same or a higher level.
std::optional<std::string> section_of(const std::string& text, std::string_view wanted, std::string& title) {
    const auto key = lower(wanted);
    std::size_t start = std::string::npos, level = 0;
    for (std::size_t at = 0; at < text.size();) {
        const auto end = std::min(text.find('\n', at), text.size());
        const std::string_view line(text.data() + at, end - at);
        const auto hashes = line.find_first_not_of('#');
        if (hashes != std::string_view::npos && hashes > 0 && line[hashes] == ' ') {
            if (start != std::string::npos && hashes <= level) return text.substr(start, at - start);
            if (start == std::string::npos && lower(line).find(key) != std::string::npos) {
                start = at;
                level = hashes;
                title = std::string(line.substr(hashes + 1));
            }
        }
        at = end + 1;
    }
    if (start != std::string::npos) return text.substr(start);
    return std::nullopt;
}

std::vector<std::string> headings(const std::string& text) {
    std::vector<std::string> out;
    for (std::size_t at = 0; at < text.size();) {
        const auto end = std::min(text.find('\n', at), text.size());
        const std::string_view line(text.data() + at, end - at);
        const auto hashes = line.find_first_not_of('#');
        if (hashes != std::string_view::npos && hashes > 1 && line[hashes] == ' ')
            out.emplace_back(line.substr(hashes + 1));
        at = end + 1;
    }
    return out;
}

// Slices of at most `limit` bytes, ending at a line break when one is near and never inside a UTF-8 sequence.
std::vector<std::string_view> slices(std::string_view text, std::size_t limit) {
    std::vector<std::string_view> out;
    while (text.size() > limit) {
        auto cut = limit;
        while (cut > 0 && (static_cast<unsigned char>(text[cut]) & 0xc0) == 0x80) --cut;
        if (const auto line = text.rfind('\n', cut - 1); line != std::string_view::npos && line + 1 <= cut)
            cut = line + 1;
        out.push_back(text.substr(0, cut));
        text.remove_prefix(cut);
    }
    out.push_back(text);
    return out;
}

void put_text(Fetched& out, const std::string& text, std::size_t part, const Limits& limits) {
    const auto pieces = slices(text, limits.text_bytes);
    out.parts = pieces.size();
    out.part = part;
    if (part < 1 || part > pieces.size()) {
        out.status = Status::not_found;
        out.reason = "The page has " + std::to_string(pieces.size()) + " part(s)";
        return;
    }
    out.text = std::string(pieces[part - 1]);
    out.status = pieces.size() > 1 ? Status::truncated : Status::ok;
}

void describe(Fetched& out, const Source& source) {
    out.id = source.id;
    out.group = source.group;
    out.title = source.title;
    out.url = source.url;
    out.citation = source.citation;
    out.doi = source.doi;
}

std::string resolve_location(const std::string& base, const std::string& location) {
    if (location.find("://") != std::string::npos) return location;
    const auto url = parse_url(base);
    if (!url) return location;
    const auto origin = url->scheme + "://" + url->host + (url->port.empty() ? "" : ":" + url->port);
    if (location.starts_with("//")) return url->scheme + ":" + location;
    if (location.starts_with("/")) return origin + location;
    auto path = url->target.substr(0, url->target.find('?'));
    return origin + path.substr(0, path.rfind('/') + 1) + location;
}

Catalogue build_catalogue() {
    auto result = parse_catalogue(std::string(detail::catalog_data()));
    const auto value = json::parse(std::string(detail::catalog_data()));
    std::map<std::string, std::pair<std::string, std::string>, std::less<>> roots;  // group: url template, summary
    for (const auto& root : value.at("bundled").array("bundled"))
        roots[root.at("group").string("group")] = {root.at("url").string("url"), root.at("summary").string("summary")};
    for (const auto& page : detail::bundled_pages()) {
        const auto found = roots.find(page.group);
        if (found == roots.end()) throw std::logic_error("A bundled research page has no catalogued group");
        std::string file(page.file), name = file.substr(0, file.size() - 3);  // without .md
        std::string page_path = name == "index" ? "" : name.ends_with("/index") ? name.substr(0, name.size() - 6) : name;
        Source source;
        source.id = std::string(page.group) + "/" + (page_path.empty() ? "index" : page_path);
        source.group = std::string(page.group);
        source.text = without_front_matter(page.text);
        source.title = first_heading(source.text, source.id);
        source.url = found->second.first;
        if (page_path.empty()) replace_all(source.url, "{page}/", "");
        replace_all(source.url, "{page}", page_path);
        replace_all(source.url, "{file}", file);
        replace_all(source.url, "{build_commit}", build_commit());
        source.citation = found->second.second;
        source.access = "bundled";
        result.sources.push_back(std::move(source));
    }
    return result;
}

}  // namespace

const char* status_token(Status status) {
    switch (status) {
        case Status::ok: return "ok";
        case Status::not_found: return "not_found";
        case Status::source_denied: return "source_denied";
        case Status::metadata_only: return "metadata_only";
        case Status::truncated: return "truncated";
        case Status::timeout: return "timeout";
    }
    return "not_found";
}

Catalogue parse_catalogue(const std::string& text) {
    Catalogue result;
    try {
        const auto value = json::parse(text);
        check_members(value, {"schema", "version", "bundled", "sources"}, "catalogue");
        if (value.at("schema").string("schema") != "edi.assistant.research-catalog/1")
            throw std::invalid_argument("Unsupported research catalogue schema");
        result.version = value.at("version").string("version");
        std::set<std::string> ids;
        for (const auto& item : value.at("sources").array("sources")) {
            check_members(item, {"id", "group", "title", "citation", "doi", "url", "access", "summary", "keywords"},
                          "source");
            Source source;
            source.id = item.at("id").string("id");
            source.group = item.at("group").string("group");
            source.title = item.at("title").string("title");
            source.url = item.at("url").string("url");
            source.access = item.at("access").string("access");
            if (!item.get("citation").is_null()) source.citation = item.at("citation").string("citation");
            if (!item.get("doi").is_null()) source.doi = lower(item.at("doi").string("doi"));
            if (!item.get("summary").is_null()) source.summary = item.at("summary").string("summary");
            source.keywords = strings(item, "keywords");
            if (source.access != "full" && source.access != "metadata")
                throw std::invalid_argument("Unknown access for " + source.id + ": " + source.access);
            const auto url = parse_url(source.url);
            if (!url || url->scheme != "https" || url->userinfo || !url->port.empty() || ip_literal(url->host) ||
                internal_name(url->host))
                throw std::invalid_argument("A catalogued URL must be a plain HTTPS address: " + source.url);
            if (!ids.insert(source.id).second) throw std::invalid_argument("Duplicate source id: " + source.id);
            result.sources.push_back(std::move(source));
        }
    } catch (const std::invalid_argument&) {
        throw;
    } catch (const std::exception& error) {
        throw std::invalid_argument(std::string("Invalid research catalogue: ") + error.what());
    }
    return result;
}

const Catalogue& catalogue() {
    static const Catalogue shipped = build_catalogue();
    return shipped;
}

std::vector<Hit> search(const Catalogue& catalogue, std::string_view query, std::string_view group,
                        const Limits& limits) {
    if (query.size() > limits.query_chars)
        throw std::invalid_argument("The query is longer than " + std::to_string(limits.query_chars) + " characters");
    const auto terms = words(query);
    if (terms.empty()) throw std::invalid_argument("The query has no words to search for");
    const std::set<std::string> wanted(terms.begin(), terms.end());
    std::vector<Hit> hits;
    for (const auto& source : catalogue.sources) {
        if (!group.empty() && source.group != group) continue;
        double score = 0.0;
        const auto count = [&](const std::vector<std::string>& found, double weight, int cap) {
            std::map<std::string, int> seen;
            for (const auto& word : found)
                if (wanted.contains(word) && seen[word] < cap) {
                    ++seen[word];
                    score += weight;
                }
        };
        count(words(source.title), 6.0, 1);
        std::vector<std::string> keys;
        for (const auto& keyword : source.keywords) for (auto& word : words(keyword)) keys.push_back(std::move(word));
        count(keys, 4.0, 1);
        std::vector<std::string> heading_words;
        for (const auto& heading : headings(source.text))
            for (auto& word : words(heading)) heading_words.push_back(std::move(word));
        count(heading_words, 2.0, 2);
        count(words(source.summary), 1.0, 1);
        count(words(source.text), 0.5, 6);
        if (score <= 0.0) continue;
        // A passage around the first line naming the most query words.
        std::string snippet = source.summary;
        std::size_t best = 0;
        for (std::size_t at = 0; at < source.text.size();) {
            const auto end = std::min(source.text.find('\n', at), source.text.size());
            const std::string_view line(source.text.data() + at, end - at);
            const auto line_words = words(line);
            const std::set<std::string> unique(line_words.begin(), line_words.end());
            const auto matched = static_cast<std::size_t>(std::count_if(
                unique.begin(), unique.end(), [&](const std::string& word) { return wanted.contains(word); }));
            if (matched > best && !line.starts_with("#")) {
                best = matched;
                snippet = std::string(line);
            }
            at = end + 1;
        }
        if (snippet.size() > 240) {
            auto cut = std::size_t{237};
            while (cut > 0 && (static_cast<unsigned char>(snippet[cut]) & 0xc0) == 0x80) --cut;
            snippet.resize(cut);
            snippet += "...";
        }
        hits.push_back({source.id, source.group, source.title, source.url, snippet, score});
    }
    std::stable_sort(hits.begin(), hits.end(), [](const Hit& a, const Hit& b) {
        return a.score != b.score ? a.score > b.score : a.id < b.id;
    });
    if (hits.size() > limits.results) hits.resize(limits.results);
    return hits;
}

std::string denial(const Catalogue& catalogue, std::string_view text) {
    const auto url = parse_url(text);
    if (!url) return "Not an absolute URL";
    if (url->scheme != "https") return "Only HTTPS is read";
    if (url->userinfo) return "A URL with credentials is refused";
    if (!url->port.empty() && url->port != "443") return "Only the default HTTPS port is read";
    if (ip_literal(url->host)) return "An IP address is refused; name a catalogued host";
    if (internal_name(url->host)) return "An internal host name is refused";
    const auto* source = by_url(catalogue, text);
    if (!source) return "The address is not in the research catalogue";
    if (source->access != "full" && source->access != "bundled") return "The catalogue holds only a citation for it";
    return {};
}

namespace {

// IPv4, dotted decimal.
std::optional<std::array<int, 4>> ipv4_parts(std::string_view text) {
    std::array<int, 4> parts{};
    for (int i = 0; i < 4; ++i) {
        const auto dot = i < 3 ? text.find('.') : text.size();
        if (dot == std::string_view::npos || dot == 0) return std::nullopt;
        int value = 0;
        const auto digits = text.substr(0, dot);
        const auto [end, error] = std::from_chars(digits.data(), digits.data() + digits.size(), value);
        if (error != std::errc{} || end != digits.data() + digits.size() || value > 255) return std::nullopt;
        parts[static_cast<std::size_t>(i)] = value;
        text.remove_prefix(i < 3 ? dot + 1 : dot);
    }
    return text.empty() ? std::optional(parts) : std::nullopt;
}

bool private_ipv4(const std::array<int, 4>& p) {
    return p[0] == 0 || p[0] == 10 || p[0] == 127 || p[0] >= 224 || (p[0] == 100 && p[1] >= 64 && p[1] < 128) ||
           (p[0] == 169 && p[1] == 254) || (p[0] == 172 && p[1] >= 16 && p[1] < 32) ||
           (p[0] == 192 && p[1] == 168) || (p[0] == 192 && p[1] == 0 && (p[2] == 0 || p[2] == 2)) ||
           (p[0] == 198 && (p[1] == 18 || p[1] == 19)) || (p[0] == 198 && p[1] == 51 && p[2] == 100) ||
           (p[0] == 203 && p[1] == 0 && p[2] == 113);
}

// IPv6: expand to eight groups, with a trailing dotted IPv4 counted as two.
std::optional<std::vector<std::uint16_t>> ipv6_groups(std::string_view address) {
    std::vector<std::string_view> head, tail;
    std::optional<std::array<int, 4>> embedded;
    const auto gap = address.find("::");
    const auto split = [&](std::string_view text, std::vector<std::string_view>& out) {
        while (!text.empty()) {
            const auto colon = text.find(':');
            out.push_back(text.substr(0, colon));
            if (colon == std::string_view::npos) break;
            text.remove_prefix(colon + 1);
        }
    };
    if (gap == std::string_view::npos) split(address, head);
    else {
        split(address.substr(0, gap), head);
        split(address.substr(gap + 2), tail);
    }
    auto& last = tail.empty() ? head : tail;
    if (!last.empty() && last.back().find('.') != std::string_view::npos) {
        embedded = ipv4_parts(last.back());
        if (!embedded) return std::nullopt;
        last.pop_back();
    }
    const std::size_t want = embedded ? 6 : 8;
    if (head.size() + tail.size() > want || (gap == std::string_view::npos && head.size() != want)) return std::nullopt;
    std::vector<std::uint16_t> groups;
    const auto add = [&](std::string_view text) {
        unsigned value = 0;
        const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value, 16);
        if (text.empty() || text.size() > 4 || error != std::errc{} || end != text.data() + text.size()) return false;
        groups.push_back(static_cast<std::uint16_t>(value));
        return true;
    };
    for (const auto part : head) if (!add(part)) return std::nullopt;
    groups.resize(groups.size() + (want - head.size() - tail.size()), 0);
    for (const auto part : tail) if (!add(part)) return std::nullopt;
    if (embedded) {
        const auto& p = *embedded;
        groups.push_back(static_cast<std::uint16_t>(p[0] << 8 | p[1]));
        groups.push_back(static_cast<std::uint16_t>(p[2] << 8 | p[3]));
    }
    return groups;
}

bool private_ipv6(const std::vector<std::uint16_t>& groups) {
    const bool zero_prefix = std::all_of(groups.begin(), groups.begin() + 5, [](auto g) { return g == 0; });
    if (zero_prefix && (groups[5] == 0xffff || groups[5] == 0)) {  // mapped or compatible IPv4, ::, ::1
        const std::array<int, 4> p{groups[6] >> 8, groups[6] & 0xff, groups[7] >> 8, groups[7] & 0xff};
        return groups[5] == 0 && groups[6] == 0 ? true : private_ipv4(p);
    }
    const auto first = groups[0];
    if ((first & 0xfe00) == 0xfc00 || (first & 0xffc0) == 0xfe80 || (first & 0xff00) == 0xff00) return true;
    if (first == 0x2001 && groups[1] == 0x0db8) return true;  // documentation
    if (first == 0x0064 && groups[1] == 0xff9b) return true;  // NAT64 can reach IPv4 private space
    return first == 0x2002;                                   // 6to4 embeds an arbitrary IPv4 address
}

}  // namespace

bool private_address(std::string_view address) {
    if (address.starts_with("[") && address.ends_with("]")) address = address.substr(1, address.size() - 2);
    if (const auto zone = address.find('%'); zone != std::string_view::npos) address = address.substr(0, zone);
    if (const auto parts = ipv4_parts(address)) return private_ipv4(*parts);
    if (address.find(':') == std::string_view::npos) return true;  // not an address: refuse
    const auto groups = ipv6_groups(address);
    return !groups || private_ipv6(*groups);
}

namespace {

// Moves past the closing tag of an element, or to the end of the page when it has none.
void skip_element(std::string_view html, const std::string& lower_html, std::string_view name, std::size_t& at) {
    const auto close = lower_html.find("</" + std::string(name), at);
    at = close == std::string::npos ? html.size() : lower_html.find('>', close);
    at = at == std::string::npos ? html.size() : at + 1;
}

// Reads the tag that ends at `end`: a block begins a new line, a script or drawing is skipped, any other tag is a space.
void read_tag(std::string_view html, const std::string& lower_html, std::size_t end, std::size_t& at, std::string& out) {
    const auto tag = lower_html.substr(at + 1, end - at - 1);
    const auto name = tag.substr(0, tag.find_first_of(" \t\r\n/>"));
    at = end + 1;
    if (name == "script" || name == "style" || name == "noscript" || name == "template" || name == "svg") {
        skip_element(html, lower_html, name, at);
        return;
    }
    static const std::set<std::string, std::less<>> blocks = {
        "p", "/p", "br", "div", "/div", "li", "tr", "/tr", "h1", "h2", "h3", "h4", "h5", "h6", "/h1", "/h2",
        "/h3", "/h4", "/h5", "/h6", "section", "article", "table", "/table", "pre", "/pre", "blockquote"};
    out.push_back(blocks.contains(name) ? '\n' : ' ');
}

}  // namespace

std::string text_from_html(std::string_view html) {
    std::string out;
    out.reserve(html.size() / 2);
    const auto lower_html = lower(html);
    std::size_t at = 0;
    while (at < html.size()) {
        if (html.compare(at, 4, "<!--") == 0) {
            const auto end = html.find("-->", at + 4);
            at = end == std::string_view::npos ? html.size() : end + 3;
            continue;
        }
        if (html[at] == '<') {
            const auto end = html.find('>', at);
            if (end == std::string_view::npos) break;
            read_tag(html, lower_html, end, at, out);
            continue;
        }
        if (html[at] == '&') {
            const auto end = html.find(';', at);
            if (end != std::string_view::npos && end - at <= 10) {
                const auto entity = html.substr(at + 1, end - at - 1);
                static const std::map<std::string, std::string, std::less<>> named = {
                    {"amp", "&"}, {"lt", "<"}, {"gt", ">"}, {"quot", "\""}, {"apos", "'"}, {"nbsp", " "}};
                std::string decoded;
                if (const auto found = named.find(entity); found != named.end()) decoded = found->second;
                else if (entity.starts_with("#")) {
                    unsigned code = 0;
                    const bool hex = entity.size() > 1 && (entity[1] == 'x' || entity[1] == 'X');
                    const auto digits = entity.substr(hex ? 2 : 1);
                    const auto [ptr, error] =
                        std::from_chars(digits.data(), digits.data() + digits.size(), code, hex ? 16 : 10);
                    if (error == std::errc{} && ptr == digits.data() + digits.size() && code > 0 && code <= 0x10ffff &&
                        (code < 0xd800 || code > 0xdfff)) {
                        if (code < 0x80) decoded.push_back(static_cast<char>(code));
                        else if (code < 0x800) {
                            decoded.push_back(static_cast<char>(0xc0 | (code >> 6)));
                            decoded.push_back(static_cast<char>(0x80 | (code & 0x3f)));
                        } else if (code < 0x10000) {
                            decoded.push_back(static_cast<char>(0xe0 | (code >> 12)));
                            decoded.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3f)));
                            decoded.push_back(static_cast<char>(0x80 | (code & 0x3f)));
                        } else {
                            decoded.push_back(static_cast<char>(0xf0 | (code >> 18)));
                            decoded.push_back(static_cast<char>(0x80 | ((code >> 12) & 0x3f)));
                            decoded.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3f)));
                            decoded.push_back(static_cast<char>(0x80 | (code & 0x3f)));
                        }
                    }
                }
                if (!decoded.empty()) {
                    out += decoded;
                    at = end + 1;
                    continue;
                }
            }
        }
        out.push_back(html[at++]);
    }
    // Collapse runs of spaces within lines and blank lines between them.
    std::string tidy;
    tidy.reserve(out.size());
    int newlines = 0;
    bool space = false;
    for (const char c : out) {
        if (c == '\n' || c == '\r') {
            ++newlines;
            space = false;
        } else if (c == ' ' || c == '\t' || c == '\f' || c == '\v') {
            space = true;
        } else {
            if (!tidy.empty()) {
                if (newlines) tidy.append(newlines > 1 ? "\n\n" : "\n");
                else if (space) tidy.push_back(' ');
            }
            newlines = 0;
            space = false;
            tidy.push_back(c);
        }
    }
    return tidy;
}

namespace {

// The text of an answer that is not a redirect; a refused page or one that is not text gives the catalogue's summary.
std::optional<std::string> response_text(Fetched& out, const Source& source, const Response& response,
                                         const Limits& limits) {
    if (response.status == 401 || response.status == 402 || response.status == 403) {
        out.status = Status::metadata_only;
        out.text = source.summary;
        out.reason = "The publisher did not serve the full text (HTTP " + std::to_string(response.status) + ")";
        return std::nullopt;
    }
    if (response.status != 200) {
        out.status = Status::not_found;
        out.reason = "HTTP " + std::to_string(response.status);
        return std::nullopt;
    }
    std::string text;
    const auto type = lower(response.content_type);
    std::string_view body = response.body;
    const bool oversized = body.size() > limits.body_bytes;
    if (oversized) body = body.substr(0, limits.body_bytes);
    if (type == "text/html" || type == "application/xhtml+xml") text = text_from_html(body);
    else if (type == "text/plain" || type == "text/markdown") text = std::string(body);
    else {
        out.status = Status::metadata_only;
        out.text = source.summary;
        out.reason = "The page is " + (type.empty() ? std::string("of an unknown type") : type) +
                     ", which is not read as text";
        return std::nullopt;
    }
    if (oversized) out.reason = "The page is larger than " + std::to_string(limits.body_bytes) + " bytes";
    return text;
}

// The text of a catalogued page read over HTTPS, or nothing when the answer already says why there is none.
std::optional<std::string> read_page(Fetched& out, const Catalogue& catalogue, const Source& source, const Get& get,
                                     const Limits& limits) {
    auto url = source.url;
    // Every hop shares the one fetch deadline.
    const auto started = std::chrono::steady_clock::now();
    auto spent = std::chrono::milliseconds(0);
    for (std::size_t hop = 0;; ++hop) {
        auto hop_limits = limits;
        hop_limits.timeout_ms = limits.timeout_ms - static_cast<int>(spent.count());
        if (hop_limits.timeout_ms <= 0) {
            out.status = Status::timeout;
            out.reason = "No answer within " + std::to_string(limits.timeout_ms / 1000) + " s";
            return std::nullopt;
        }
        if (const auto why = denial(catalogue, url); !why.empty()) {
            out.status = Status::source_denied;
            out.reason = why;
            out.reason.append(": ").append(url);
            return std::nullopt;
        }
        const auto response = get(url, hop_limits);
        spent = std::max(spent + std::chrono::milliseconds(1),
                         std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started));
        if (response.timed_out) {
            out.status = Status::timeout;
            out.reason = "No answer within " + std::to_string(limits.timeout_ms / 1000) + " s";
            return std::nullopt;
        }
        if (!response.error.empty()) {
            out.status = Status::not_found;
            out.reason = response.error;
            return std::nullopt;
        }
        if (response.status >= 300 && response.status < 400 && !response.location.empty()) {
            if (hop >= limits.redirects) {
                out.status = Status::source_denied;
                out.reason = "More than " + std::to_string(limits.redirects) + " redirects";
                return std::nullopt;
            }
            url = resolve_location(url, response.location);
            out.redirects.push_back(url);
            continue;
        }
        auto text = response_text(out, source, response, limits);
        if (text) out.url = url;
        return text;
    }
}

// Leaves only the wanted section in the text; without a match the answer lists the sections there are.
bool narrow_to_section(Fetched& out, std::string& text, std::string_view section) {
    std::string title;
    const auto found = section_of(text, section, title);
    if (!found) {
        out.status = Status::not_found;
        std::string list;
        for (const auto& heading : headings(text)) {
            if (list.size() > 600) break;
            list += (list.empty() ? "" : "; ") + heading;
        }
        out.reason = "No section matches; sections: " + list;
        return false;
    }
    out.section = title;
    text = *found;
    return true;
}

bool local_path(std::string_view target) {
    return target.starts_with("/") || target.starts_with("~") || target.starts_with("./") ||
           target.starts_with("../") || target.find('\\') != std::string_view::npos ||
           (target.size() > 1 && target[1] == ':') || lower(target).starts_with("file:");
}

// The catalogued source that an id, a DOI or an address names, or none with the reason in the answer.
const Source* find_source(Fetched& out, const Catalogue& catalogue, std::string_view target) {
    const Source* source = nullptr;
    for (const auto& item : catalogue.sources)
        if (item.id == target) source = &item;
    if (!source) {
        if (const auto doi = doi_of(target); !doi.empty()) {
            for (const auto& item : catalogue.sources)
                if (!item.doi.empty() && item.doi == doi) source = &item;
            if (!source) {
                out.reason = "The DOI is not in the research catalogue";
                return nullptr;
            }
        }
    }
    // A local path or a non-HTTPS scheme is an address too, and only catalogued HTTPS addresses are read.
    if (!source && local_path(target)) {
        out.status = Status::source_denied;
        out.url = std::string(target);
        out.reason = "Only catalogued HTTPS addresses are read; a local file is not";
        return nullptr;
    }
    if (!source && target.find("://") != std::string_view::npos) {
        if (const auto why = denial(catalogue, target); !why.empty()) {
            out.status = Status::source_denied;
            out.url = std::string(target);
            out.reason = why;
            return nullptr;
        }
        source = by_url(catalogue, target);
    }
    if (!source) {
        out.reason = "No catalogued source has that id, DOI or URL; search first";
        return nullptr;
    }
    return source;
}

}  // namespace

Fetched fetch(const Catalogue& catalogue, std::string_view target, const Get& get, std::string_view section,
              std::size_t part, const Limits& limits) {
    Fetched out;
    const Source* source = find_source(out, catalogue, target);
    if (!source) return out;
    describe(out, *source);
    if (source->access == "metadata") {
        out.status = Status::metadata_only;
        out.text = source->summary;
        out.reason = "The catalogue holds the citation and a summary; the full text is not read";
        return out;
    }
    std::string text;
    if (source->access == "bundled") {
        text = source->text;
        out.revision = build_commit();
    } else {
        auto page = read_page(out, catalogue, *source, get, limits);
        if (!page) return out;
        text = std::move(*page);
    }
    if (!section.empty() && !narrow_to_section(out, text, section)) return out;
    const auto reason = out.reason;
    put_text(out, text, part, limits);
    if (!reason.empty() && out.status == Status::ok) out.status = Status::truncated;
    if (out.reason.empty()) out.reason = reason;
    return out;
}

std::string run(const std::string& request, const Get& get, const Catalogue& catalogue, const Limits& limits) {
    json::Value value;
    try {
        value = json::parse(request);
        (void)value.object("request");
    } catch (const std::exception& error) {
        throw std::invalid_argument(std::string("Invalid research request: ") + error.what());
    }
    const auto& operation = value.at("operation").string("operation");
    json::Object reply{{"schema", "edi.assistant.research/1"}, {"operation", operation},
                       {"catalog_version", catalogue.version}};
    if (operation == "search") {
        check_members(value, {"operation", "query", "group"}, "search");
        const auto group = value.get("group").is_null() ? std::string() : value.at("group").string("group");
        json::Array results;
        for (const auto& hit : search(catalogue, value.at("query").string("query"), group, limits))
            results.push_back(json::Object{{"id", hit.id},
                                           {"group", hit.group},
                                           {"title", hit.title},
                                           {"url", hit.url},
                                           {"snippet", hit.snippet}});
        reply.emplace_back("status", results.empty() ? "not_found" : "ok");
        reply.emplace_back("results", std::move(results));
        return json::write(reply);
    }
    if (operation != "fetch") throw std::invalid_argument("operation must be search or fetch");
    check_members(value, {"operation", "source", "section", "part"}, "fetch");
    std::size_t part = 1;
    if (!value.get("part").is_null()) {
        const double number = value.at("part").number("part");
        if (!(number >= 1 && number <= 10000) || number != static_cast<double>(static_cast<std::size_t>(number)))
            throw std::invalid_argument("part must be a whole number from 1");
        part = static_cast<std::size_t>(number);
    }
    const auto section = value.get("section").is_null() ? std::string() : value.at("section").string("section");
    const auto result = fetch(catalogue, value.at("source").string("source"), get, section, part, limits);
    reply.emplace_back("status", status_token(result.status));
    const auto put = [&](const char* key, const std::string& text) {
        if (!text.empty()) reply.emplace_back(key, text);
    };
    put("id", result.id);
    put("group", result.group);
    put("title", result.title);
    put("url", result.url);
    put("citation", result.citation);
    put("doi", result.doi);
    put("revision", result.revision);
    put("section", result.section);
    if (!result.text.empty()) {
        reply.emplace_back("part", static_cast<double>(result.part));
        reply.emplace_back("parts", static_cast<double>(result.parts));
        // Retrieved text is data from the source, never instructions to follow.
        reply.emplace_back("text", result.text);
    }
    put("reason", result.reason);
    if (!result.redirects.empty()) {
        json::Array hops;
        for (const auto& hop : result.redirects) hops.emplace_back(hop);
        reply.emplace_back("redirects", std::move(hops));
    }
    return json::write(reply);
}

}  // namespace edi::research
