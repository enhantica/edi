#include <doctest/doctest.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "edi/assistant.hpp"
#include "edi/worker.hpp"
#include "json.hpp"

// The expected values follow from the rules of a collection of selected files: 32 files, 16 MiB a
// file, 64 MiB together, six files that no message has sent yet, unique identities and names, and a
// generation that grows by one with every change.

namespace {
using edi::assistant::SelectedFile;
using Ids = std::vector<std::string>;

struct Files {
    edi::work::Worker worker{[](edi::work::Delivery delivery) { delivery(); }};
    edi::assistant::Controller controller{worker, edi::assistant::Hooks{}};

    edi::assistant::Reply update(std::uint64_t generation, std::vector<SelectedFile> added,
                                 const Ids& removed = {}) {
        return controller.update_selected_files("set", generation, std::move(added), removed);
    }
    std::string text() const { return controller.selected_file_context(); }
    std::string generation() const {
        return edi::json::parse(text()).at("generation").string("generation");
    }
    Ids listed(const char* name) const {
        Ids values;
        const auto selection = edi::json::parse(text());
        for (const auto& file : selection.at("files").array("files"))
            values.push_back(file.at(name).string(name));
        return values;
    }
};

SelectedFile file(const std::string& id, const std::string& name, std::size_t bytes = 1) {
    return {id, name, std::vector<std::uint8_t>(bytes, std::uint8_t{'x'})};
}
Ids numbered_ids(int first, int count) {
    Ids ids;
    for (int i = first; i < first + count; ++i) ids.push_back("file-" + std::to_string(i));
    return ids;
}
std::vector<SelectedFile> numbered(int first, int count) {
    std::vector<SelectedFile> files;
    for (const auto& id : numbered_ids(first, count)) files.push_back(file(id, id + ".cif"));
    return files;
}

// The code a refusal gives to the caller.
std::string code(const std::string& reason) { return "edi.assistant." + reason; }

struct Refused {
    std::string reason;
    std::string code;
    std::uint64_t generation = 1;
    std::vector<SelectedFile> added;
    Ids removed;
};
}  // namespace

TEST_CASE("Changed selected files keep their order and new files follow them") {
    Files files;
    REQUIRE_MESSAGE(files.update(0, {file("a", "one.cif"), file("b", "two.cif", 2),
                                     file("c", "three.cif", 3)})
                        .ok,
                    "Three different files can be selected");
    CHECK_MESSAGE(files.generation() == "1", "The first selection is generation one");

    const auto reply = files.update(1, {file("d", "two.cif", 4)}, {"b"});
    REQUIRE_MESSAGE(reply.ok, "A new file can take the name of a file removed with it");
    CHECK_MESSAGE(reply.value == files.text(), "The reply is the new selection");
    CHECK_MESSAGE(files.generation() == "2", "One change is one generation");
    CHECK_MESSAGE((files.listed("id") == Ids{"a", "c", "d"}), "Kept files come before new ones");
    CHECK_MESSAGE((files.listed("name") == Ids{"one.cif", "three.cif", "two.cif"}),
                  "Every file keeps its own name");
    const auto rows = edi::json::parse(files.text());
    const auto& sizes = rows.at("files").array("files");
    REQUIRE_MESSAGE(sizes.size() == 3, "One of three files was replaced");
    CHECK_MESSAGE(sizes.at(0).at("bytes").number("bytes") == 1.0, "Size of the first file");
    CHECK_MESSAGE(sizes.at(1).at("bytes").number("bytes") == 3.0, "Size of the second file");
    CHECK_MESSAGE(sizes.at(2).at("bytes").number("bytes") == 4.0, "Size of the new file");

    const auto before = files.text();
    const auto unchanged = files.update(2, {});
    CHECK_MESSAGE(unchanged.ok, "An empty change is accepted");
    CHECK_MESSAGE(unchanged.value == before, "An empty change answers with the present selection");
    CHECK_MESSAGE(files.text() == before, "An empty change starts no new generation");
}

TEST_CASE("A refused change of the selected files leaves the selection as it was") {
    Files files;
    CHECK_MESSAGE(files.update(1, {file("a", "one.cif")}).code == code("stale_revision"),
                  "The first selection starts from generation zero");
    REQUIRE_MESSAGE(files.update(0, {file("a", "one.cif"), file("b", "two.cif")}).ok,
                    "Two different files can be selected");
    const auto before = files.text();

    const std::vector<Refused> examples{
        {"an older generation", "stale_revision", 0, {file("c", "three.cif")}, {}},
        {"a file that is not selected", "invalid_argument", 1, {}, {"c"}},
        {"a file removed twice", "invalid_argument", 1, {}, {"a", "a"}},
        {"an identity in use", "invalid_argument", 1, {file("a", "three.cif")}, {}},
        {"the identity of a removed file", "invalid_argument", 1, {file("a", "one.cif")}, {"a"}},
        {"one identity twice",
         "invalid_argument",
         1,
         {file("c", "three.cif"), file("c", "four.cif")},
         {}},
        {"a name in use", "invalid_argument", 1, {file("c", "one.cif")}, {}},
        {"one name twice",
         "invalid_argument",
         1,
         {file("c", "three.cif"), file("d", "three.cif")},
         {}},
        {"a name outside the collection", "invalid_argument", 1, {file("c", "../c.cif")}, {}},
        {"an empty identity", "invalid_argument", 1, {file("", "three.cif")}, {}},
        {"33 new files", "resource_exhausted", 1, numbered(0, 33), {}},
        {"33 removed files", "resource_exhausted", 1, {}, numbered_ids(0, 33)},
        {"seven files not sent yet", "invalid_argument", 1, numbered(0, 5), {}},
    };
    for (const auto& example : examples) {
        const auto reply = files.update(example.generation, example.added, example.removed);
        CHECK_MESSAGE(!reply.ok, example.reason);
        CHECK_MESSAGE(reply.code == code(example.code), example.reason);
        CHECK_MESSAGE(files.text() == before, example.reason << ": the selection is unchanged");
    }
    const auto other = files.controller.update_selected_files("other", 1, {}, {"a"});
    CHECK_MESSAGE(other.code == code("stale_revision"), "Another collection is not the selected one");
    CHECK_MESSAGE(files.text() == before, "Another collection changes nothing");
}

TEST_CASE("Selected files are limited in size alone and together") {
    constexpr std::size_t mebibyte = std::size_t{1024} * 1024;
    Files files;
    CHECK_MESSAGE(
        files.update(0, {file("a", "a.dat", 16 * mebibyte + 1)}).code == code("resource_exhausted"),
        "One byte more than 16 MiB is too much for a file");
    std::vector<SelectedFile> full;
    for (const char* id : {"a", "b", "c", "d"})
        full.push_back(file(id, std::string(id) + ".dat", 16 * mebibyte));
    full.push_back(file("e", "e.dat"));
    CHECK_MESSAGE(files.update(0, std::move(full)).code == code("resource_exhausted"),
                  "One byte more than 64 MiB is too much for a collection");
    CHECK_MESSAGE(files.listed("id").empty(), "Nothing was selected");
}

TEST_CASE("Selected files that were sent no longer count as waiting") {
    Files files;
    std::uint64_t generation = 0;
    // Five full messages and one of two files fill the collection: 5 * 6 + 2 = 32.
    for (int first = 0; first < 32; first += 6) {
        const int count = first < 30 ? 6 : 2;
        REQUIRE_MESSAGE(files.update(generation, numbered(first, count)).ok,
                        "Files sent before leave room for the next message");
        ++generation;
        REQUIRE_MESSAGE(files.controller
                            .consume_selected_files("set", generation, numbered_ids(first, count))
                            .ok,
                        "The files of this message are sent");
    }
    CHECK_MESSAGE(files.update(generation, numbered(32, 1)).code == code("resource_exhausted"),
                  "The collection holds 32 files");
    REQUIRE_MESSAGE(files.update(generation, numbered(32, 6), numbered_ids(0, 6)).ok,
                    "Six new files can replace six that were sent");
    CHECK_MESSAGE(files.listed("id") == numbered_ids(6, 32), "Files 6 to 37 are selected");
    CHECK_MESSAGE(files.update(generation + 1, numbered(38, 1), {"file-6"}).code ==
                      code("invalid_argument"),
                  "A seventh file waits for the next message");
}

TEST_CASE("Selected files cannot change while a message is answered") {
    Files files;
    REQUIRE_MESSAGE(files.update(0, {file("a", "one.cif")}).ok, "One file can be selected");
    REQUIRE_MESSAGE(files.controller
                        .provider_event(
                            R"({"schema":"edi.assistant/1","type":"connection",)"
                            R"("connection_id":"connection-1","status":"ready","capabilities":[)"
                            R"({"id":"gpt-6.1-sol","display_name":"Model","efforts":["high"],)"
                            R"("attachment_types":[]}]})")
                        .ok,
                    "The provider connects");
    REQUIRE_MESSAGE(files.controller
                        .user_command(
                            R"({"schema":"edi.assistant/1","type":"message","text":"Read it",)"
                            R"("connection_id":"connection-1","model":"gpt-6.1-sol",)"
                            R"("effort":"high"})")
                        .ok,
                    "The message is sent");
    const auto before = files.text();
    CHECK_MESSAGE(files.update(1, {}, {"a"}).code == code("busy"), "The answer is still open");
    CHECK_MESSAGE(files.text() == before, "The selection is unchanged");
}
