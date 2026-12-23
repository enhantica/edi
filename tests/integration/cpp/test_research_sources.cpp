// SPDX-License-Identifier: BSD-3-Clause
#include <doctest/doctest.h>

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

#include "edi/research.hpp"
#include "edi/version.hpp"

namespace {
using namespace edi::research;

const std::string page_url = "https://docs.example.org/guide/page";

Catalogue three_sources() {
    Source guide;
    guide.id = "guide";
    guide.url = "https://docs.example.org/guide/";
    guide.access = "bundled";
    guide.text = "# Guide\n\nIntro\n\n## Width\n\nWide\n\n### Detail\n\nFine\n\n## Shape\n\nRound\n";
    Source paper;
    paper.id = "paper";
    paper.url = "https://journal.example.org/paper";
    paper.access = "metadata";
    paper.doi = "10.1000/example";
    paper.summary = "Summary of the paper";
    Source page;
    page.id = "page";
    page.url = page_url;
    page.access = "full";
    page.summary = "Summary of the page";
    return {"test", {guide, paper, page}};
}

Response answer(int status, std::string type, std::string body) {
    Response response;
    response.status = status;
    response.content_type = std::move(type);
    response.body = std::move(body);
    return response;
}

Fetched fetch_page(const Response& response, const Limits& limits = {}) {
    return fetch(three_sources(), "page", [&](const std::string&, const Limits&) { return response; }, {}, 1, limits);
}

Fetched fetch_offline(const std::string& target, const std::string& section = {}, std::size_t part = 1) {
    const Get no_network = [](const std::string& url, const Limits&) {
        FAIL_CHECK("Nothing may be read from the network: " << url);
        return Response{};
    };
    return fetch(three_sources(), target, no_network, section, part);
}
}  // namespace

// The ranges are those of the special-purpose address registries for IPv4 and IPv6 (RFC 6890), with the IPv6 text
// forms of RFC 4291, the NAT64 prefix of RFC 6052 and the 6to4 prefix of RFC 3056.
TEST_CASE("Addresses inside the special ranges are private, their public neighbours are not") {
    for (const std::string address :
         {"0.0.0.0", "10.255.255.255", "100.127.255.255", "172.31.255.255", "192.0.0.1", "198.18.0.1",
          "198.19.255.255", "198.51.100.7", "203.0.113.7", "255.255.255.255"}) {
        CAPTURE(address);
        CHECK_MESSAGE(private_address(address), "A special IPv4 range is private up to its last address");
    }
    for (const std::string address :
         {"9.255.255.255", "11.0.0.0", "100.63.255.255", "100.128.0.0", "169.253.0.1", "172.15.255.255", "172.32.0.0",
          "192.0.1.1", "192.167.0.1", "198.17.0.1", "198.20.0.0", "198.51.101.1", "203.0.114.1", "223.255.255.255"}) {
        CAPTURE(address);
        CHECK_MESSAGE(!private_address(address), "The IPv4 address next to a special range is public");
    }
    for (const std::string address :
         {"::", "[::1]", "0:0:0:0:0:0:0:1", "[fe80::1%eth0]", "febf::1", "fdff::1", "::ffff:7f00:1", "::ffff:10.0.0.1",
          "::10.0.0.1", "64:ff9b::808:808", "64:ff9b::8.8.8.8", "2002:808:808::1"}) {
        CAPTURE(address);
        CHECK_MESSAGE(private_address(address), "A special IPv6 range is private in every spelling");
    }
    for (const std::string address :
         {"[2606:4700::1111]", "2606:4700:0:0:0:0:0:1111", "2001:4860:4860::8888", "2001:db9::1", "::ffff:8.8.8.8",
          "::ffff:808:808", "2606:4700::8.8.8.8"}) {
        CAPTURE(address);
        CHECK_MESSAGE(!private_address(address), "A public IPv6 address is public in every spelling");
    }
}

TEST_CASE("Text that is not an address counts as private") {
    for (const std::string text :
         {"", "localhost", "8.8.8", "8.8.8.8.8", "8..8.8", "256.8.8.8", "8.8.8.8x", "2606:4700:0:0:0:0:1111",
          "2606:4700:0:0:0:0:0:0:1111", "2606:4700::1111::1", "26060::1", "2606:g::1", "2606:4700::8.8.8",
          "2606:4700:0:0:0:0:0:8.8.8.8"}) {
        CAPTURE(text);
        CHECK_MESSAGE(private_address(text), "Malformed text must not pass as a public address");
    }
}

TEST_CASE("A source is found by its id or DOI, and everything else is refused without a request") {
    for (const std::string target :
         {"paper", "10.1000/example", "doi:10.1000/EXAMPLE", "https://doi.org/10.1000/Example"}) {
        CAPTURE(target);
        const auto found = fetch_offline(target);
        CHECK_MESSAGE((found.id == "paper" && found.status == Status::metadata_only),
                      "Each spelling of a DOI names the same cited paper");
        CHECK_MESSAGE(found.text == "Summary of the paper", "A cited paper answers with its summary");
    }
    for (const std::string target : {"10.1000/other", "no-such-source"}) {
        CAPTURE(target);
        const auto missing = fetch_offline(target);
        CHECK_MESSAGE((missing.status == Status::not_found && missing.id.empty() && !missing.reason.empty()),
                      "An unknown id or DOI is not found, with a reason");
    }
    for (const std::string target : {"/etc/hosts", "~/notes.md", "./notes.md", "../notes.md", "C:/notes.md",
                                     "folder\\notes.md", "FILE:notes.md", "https://docs.example.org/other"}) {
        CAPTURE(target);
        const auto denied = fetch_offline(target);
        CHECK_MESSAGE((denied.status == Status::source_denied && denied.url == target && denied.text.empty()),
                      "A local file or an address outside the catalogue is denied");
    }
}

TEST_CASE("A bundled page is served whole, by section and by part") {
    const auto whole = fetch_offline("guide");
    CHECK_MESSAGE((whole.status == Status::ok && whole.text == three_sources().sources[0].text),
                  "Without a section the page is served as it is");
    CHECK_MESSAGE(whole.revision == edi::build_commit(), "A bundled page names the build it comes from");

    const auto width = fetch_offline("guide", "width");
    CHECK_MESSAGE((width.status == Status::ok && width.section == "Width"), "A section is found in any letter case");
    CHECK_MESSAGE(width.text == "## Width\n\nWide\n\n### Detail\n\nFine\n\n",
                  "A section ends at the next heading of its own level");

    const auto missing = fetch_offline("guide", "colour");
    CHECK_MESSAGE((missing.status == Status::not_found && missing.text.empty()), "An unknown section has no text");
    CHECK_MESSAGE(missing.reason.ends_with("Width; Detail; Shape"), "The reason lists the sections of the page");

    CHECK_MESSAGE(fetch_offline("guide", {}, 2).status == Status::not_found, "A short page has one part only");
}

TEST_CASE("The answer of a web page decides what a fetch returns") {
    SUBCASE("HTML is read as text") {
        const auto page = fetch_page(answer(200, "Text/HTML", "<p>One &amp; two</p><script>three</script>"));
        CHECK_MESSAGE((page.status == Status::ok && page.text == "One & two" && page.url == page_url),
                      "Markup and scripts are left out of the text");
    }
    SUBCASE("a page over the byte limit is cut there") {
        Limits limits;
        limits.body_bytes = 4;
        const auto page = fetch_page(answer(200, "text/plain", "abcdef"), limits);
        CHECK_MESSAGE((page.status == Status::truncated && page.text == "abcd" && !page.reason.empty()),
                      "The text stops at the limit and the answer says so");
    }
    SUBCASE("a page that is not served as text gives its summary") {
        for (const auto& response : {answer(401, "text/plain", "body"), answer(402, "text/plain", "body"),
                                     answer(200, "", "body"), answer(200, "image/png", "body")}) {
            CAPTURE(response.status);
            CAPTURE(response.content_type);
            const auto page = fetch_page(response);
            CHECK_MESSAGE((page.status == Status::metadata_only && page.text == "Summary of the page"),
                          "The catalogue's summary stands in for the page");
        }
    }
    SUBCASE("a redirect without an address is not followed") {
        const auto page = fetch_page(answer(302, "text/plain", "body"));
        CHECK_MESSAGE((page.status == Status::not_found && page.redirects.empty() && page.text.empty()),
                      "There is no page to read");
    }
    SUBCASE("a failed connection gives its own reason") {
        auto failed = answer(200, "text/plain", "body");
        failed.error = "No route to the host";
        const auto page = fetch_page(failed);
        CHECK_MESSAGE((page.status == Status::not_found && page.reason == failed.error && page.text.empty()),
                      "The body of a failed answer is not used");
    }
    SUBCASE("no time left means no request") {
        Limits limits;
        limits.timeout_ms = 0;
        int requests = 0;
        const Get count = [&](const std::string&, const Limits&) {
            ++requests;
            return answer(200, "text/plain", "body");
        };
        const auto page = fetch(three_sources(), "page", count, {}, 1, limits);
        CHECK_MESSAGE((page.status == Status::timeout && requests == 0), "The deadline is checked before the request");
    }
}
