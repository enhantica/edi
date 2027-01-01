// SPDX-License-Identifier: BSD-3-Clause
// project.edi writes `.` or `?` for no title, description or authors: an unchanged project keeps the one it has.
#include <doctest/doctest.h>

#include <string>

#include "edi/io.hpp"
#include "example_copy.hpp"

namespace {

using edi_tests::ExampleCopy;

// The record with `value` for `field`, written as another version of the program would.
void state(const ExampleCopy& copy, const std::string& field, const std::string& value) {
    const std::string tag = "_metadata." + field;
    std::string text = copy.read("project.edi");
    const auto at = text.find("\n" + tag);
    if (at != std::string::npos) text.erase(at, text.find('\n', at + 1) - at);
    const auto after = text.find('\n', text.find("\n_metadata.name") + 1);
    text.insert(after, "\n" + tag + " " + value);
    copy.write("project.edi", text);
}

std::string saved(const ExampleCopy& copy, const std::string& field) {
    const std::string tag = "_metadata." + field;
    const std::string text = copy.read("project.edi");
    const auto at = text.find("\n" + tag);
    if (at == std::string::npos) return "no line";
    const auto from = text.find_first_not_of(' ', at + 1 + tag.size());
    return text.substr(from, text.find('\n', from) - from);
}

}  // namespace

TEST_CASE("a text that is not given stays not given through a save") {
    for (const std::string field : {"title", "description", "authors"}) {
        CAPTURE(field);
        for (const std::string value : {".", "?"}) {
            CAPTURE(value);
            const ExampleCopy copy("pd-neut-cwl_lbco-hrpt");
            state(copy, field, value);
            const edi::Project project = edi::load_project(copy.root());
            const std::string& text = field == "title"         ? project.metadata.title
                                      : field == "description" ? project.metadata.description
                                                               : project.metadata.authors;
            CHECK(text.empty());
            edi::save_project(project, copy.root());
            CHECK(saved(copy, field) == value);
        }
    }
}

TEST_CASE("a project saved unchanged keeps every other byte of its record") {
    const ExampleCopy copy("pd-neut-cwl_lbco-hrpt");
    state(copy, "authors", ".");
    edi::save_project(edi::load_project(copy.root()), copy.root());
    const std::string first = copy.read("project.edi");
    edi::save_project(edi::load_project(copy.root()), copy.root());
    CHECK(copy.read("project.edi") == first);
    CHECK(saved(copy, "authors") == ".");
}

TEST_CASE("a text given in place of a mark is written") {
    const ExampleCopy copy("pd-neut-cwl_lbco-hrpt");
    state(copy, "authors", ".");
    edi::Project project = edi::load_project(copy.root());
    project.metadata.authors = "A. Author";
    edi::save_project(project, copy.root());
    CHECK(saved(copy, "authors") == "\"A. Author\"");
    project.metadata.authors.clear();
    edi::save_project(project, copy.root());
    CHECK(saved(copy, "authors") == "?");
}

TEST_CASE("a quoted point is a text") {
    const ExampleCopy copy("pd-neut-cwl_lbco-hrpt");
    state(copy, "title", "\".\"");
    const edi::Project project = edi::load_project(copy.root());
    CHECK(project.metadata.title == ".");
    edi::save_project(project, copy.root());
    CHECK(saved(copy, "title") == "\".\"");
}
