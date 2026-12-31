// SPDX-License-Identifier: BSD-3-Clause
// A folder at a web address: the files whose names edi does not save are left out and named, and
// the others load. The expected names are the file names each page below was written for; the
// pages have the form that Python's http.server and Apache give a folder, and GitHub's answer for
// one.
#include <doctest/doctest.h>

#include <cstdint>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "edi/linked_data.hpp"
#include "edi/model.hpp"
#include "edi/online_location.hpp"

namespace {

using Names = std::vector<std::string>;

const std::string kFolder = "https://data.example.org/scans/";

// Python: names percent coded; a subfolder ends in '/'.
const std::string kPythonPage = R"(<ul>
<li><a href="Probe_%C3%A4_070K.xye">Probe_ä_070K.xye</a></li>
<li><a href="raw/">raw/</a></li>
<li><a href="scan%20030K.xye">scan 030K.xye</a></li>
<li><a href="scan_010K.xye">scan_010K.xye</a></li>
<li><a href="scan_020K.xye">scan_020K.xye</a></li>
<li><a href="scan_040K%20%28repeat%29.xye">scan_040K (repeat).xye</a></li>
<li><a href="scan_050K%2Bfield.xye">scan_050K+field.xye</a></li>
</ul>)";

// Apache: sort links and the parent folder first; '(', ')' and '+' stand as they are.
const std::string kApachePage = R"(<a href="?C=N;O=D">Name</a> <a href="?C=M;O=A">Last modified</a>
<a href="/">Parent Directory</a> <a href="../">Up</a> <a href="%2e%2e">Up</a> <a href="..%2Fother.xye">other</a>
<a href="scan_010K.xye">scan_010K.xye</a> <a href="scan_040K%20(repeat).xye">scan_040K (repeat).xye</a>
<a href="scan_050K+field.xye">scan_050K+field.xye</a> <a href="mailto:me@example.org">Contact</a>)";

const std::string kCommit(40, 'a');
const std::string kGitHub = "https://github.com/someone/scans/tree/" + kCommit + "/run";

std::string github_answer(const Names& names) {
    std::string text;
    for (const std::string& name : names)
        text += (text.empty() ? "" : ",") + std::string(R"({"type":"file","size":3,"name":")") +
                name + "\"}";
    return "[" + text + R"(,{"type":"dir","size":0,"name":"old runs"}])";
}

// Answers the addresses of `pages` and refuses any other, as a server without an index.json does.
edi::online::Transport serving(std::map<std::string, std::string> pages) {
    return [pages = std::move(pages)](const std::string& url, std::uint64_t) {
        edi::online::Reply reply;
        const auto page = pages.find(url);
        reply.ok = page != pages.end();
        if (reply.ok)
            reply.bytes = page->second;
        else
            reply.error = "HTTP 404";
        return reply;
    };
}

edi::online::Transport github(const Names& names) {
    return serving({{"https://api.github.com/repos/someone/scans/contents/run?ref=" + kCommit,
                     github_answer(names)}});
}

Names loaded(const edi::online::Location& location) {
    Names names;
    for (const auto& file : location.files) names.push_back(file.name);
    return names;
}

Names left_out(const edi::online::Location& location) { return location.left_out; }

std::string refusal(const std::string& address, const edi::online::Transport& transport) {
    try {
        (void)edi::online::resolve_location(address, transport);
    } catch (const std::invalid_argument& error) {
        return error.what();
    }
    return {};
}

bool has(const std::string& text, const std::string& part) {
    return text.find(part) != std::string::npos;
}

}  // namespace

TEST_CASE("a listed folder loads the names edi saves and names the others") {
    const auto python = edi::online::resolve_location(kFolder, serving({{kFolder, kPythonPage}}));
    CHECK_MESSAGE(loaded(python) == (Names{"scan_010K.xye", "scan_020K.xye"}),
                  "The names edi can save load from Python's listing");
    CHECK_MESSAGE(left_out(python) == (Names{"Probe_ä_070K.xye", "scan 030K.xye",
                                             "scan_040K (repeat).xye", "scan_050K+field.xye"}),
                  "Every other file of Python's listing is named, not dropped in silence");

    const auto apache = edi::online::resolve_location(kFolder, serving({{kFolder, kApachePage}}));
    CHECK_MESSAGE(loaded(apache) == Names{"scan_010K.xye"},
                  "The names edi can save load from Apache's listing");
    CHECK_MESSAGE(
        left_out(apache) == (Names{"scan_040K (repeat).xye", "scan_050K+field.xye"}),
        "Every other file of Apache's listing is named, and links that are no file are not");
}

TEST_CASE("a GitHub folder loads the names edi saves and names the others") {
    edi::online::Location folder;
    REQUIRE_NOTHROW_MESSAGE(folder = edi::online::resolve_location(
                                kGitHub, github({"scan_020K.xye", "scan_050K+field.xye",
                                                 "scan 030K.xye", "scan_010K.xye"})),
                            "A GitHub folder with some other names is not refused");
    CHECK_MESSAGE(loaded(folder) == (Names{"scan_010K.xye", "scan_020K.xye"}),
                  "The names edi can save load from the GitHub folder");
    CHECK_MESSAGE(left_out(folder) == (Names{"scan 030K.xye", "scan_050K+field.xye"}),
                  "Every other file of the GitHub folder is named, and its subfolder is not");
}

TEST_CASE("a folder of which no name can be saved is refused with a name and the reason") {
    const std::string page = R"(<a href="scan%20010K.xye">a</a><a href="scan%20020K.xye">b</a>)";
    for (const std::string& why : {refusal(kFolder, serving({{kFolder, page}})),
                                   refusal(kGitHub, github({"scan 010K.xye", "scan 020K.xye"}))}) {
        CAPTURE(why);
        CHECK_MESSAGE(has(why, "2 files are left out"),
                      "The refusal says how many files were left out");
        CHECK_MESSAGE(has(why, "scan 010K.xye"), "The refusal names one of the files left out");
        CHECK_MESSAGE(has(why, "a name may hold"), "The refusal says what a file name may hold");
    }
    // A page that links no file is no folder, as before.
    CHECK_MESSAGE(has(refusal(kFolder, serving({{kFolder, R"(<a href="/about">About</a>)"}})),
                      "serves neither an index.json"),
                  "A page that links no file is refused as no folder");
}

TEST_CASE("names that could leave the folder stay refused") {
    const auto files = edi::online::resolve_location(
        kFolder,
        serving({{kFolder,
                  R"(<a href="..%5Cup.xye">1</a><a href="con.xye">2</a><a href="a%2Fb.xye">3</a>
                                       <a href="ok.xye">4</a><a href=".hidden.xye">5</a><a href="a%0Ab.xye">6</a>)"}}));
    CHECK_MESSAGE(loaded(files) == Names{"ok.xye"},
                  "A path, a hidden file and a device name are not loaded");
    // A control character is shown by its number, never sent to a message as it is.
    CHECK_MESSAGE(
        left_out(files) == (Names{"..\\up.xye", ".hidden.xye", "a\\x0Ab.xye", "con.xye"}),
        "Each name left out is shown, a control character by its number");
}

TEST_CASE("a linked scan names the file that was renamed on the server") {
    edi::Project project;
    auto scan = std::make_shared<edi::BraggPdExperiment>();
    scan->name = "scan";
    scan->data_url = kFolder;
    project.sequential_fit.data_dir = "scans/scan";
    scan->data_file_count = 3;
    scan->data_digest = std::string(64, '0');  // the list no longer matches, whatever it was
    project.experiments.push_back(scan);
    std::string why;
    try {
        (void)edi::online::prepare_linked_data(project, {},
                                               serving({{kFolder, R"(<a href="scan_010K.xye">1</a>
            <a href="scan_020K.xye">2</a><a href="scan%20030K.xye">3</a><a href="read%20me.pdf">4</a>)"}}));
    } catch (const std::invalid_argument& error) {
        why = error.what();
    }
    CAPTURE(why);
    CHECK_MESSAGE(has(why, "2 files edi reads, not the 3 the link records"),
                  "The refusal gives the count now and the count in the link");
    CHECK_MESSAGE(has(why, "scan 030K.xye"), "The refusal names the measurement that was renamed");
    CHECK_FALSE_MESSAGE(has(why, "read me.pdf"),
                        "The refusal does not name a file that is no measurement");
}
