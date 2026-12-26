#include "edi/research.hpp"

#if __has_include("../../../../app/src/neutral_formats.hpp")
#include "../../../../app/src/neutral_formats.hpp"
#endif
#include <doctest/doctest.h>

#include <QCoreApplication>
#include <array>
#include <chrono>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "research_transport.hpp"

namespace {
using namespace edi::research;

const std::string first = "https://research.example.org/guides/first";
const std::string second = "https://research.example.org/guides/second";
const std::string third = "https://other.example.org/guides/third";

Catalogue sources() {
    Catalogue catalogue{"offline-research", {}};
    for (const auto& [id, url] : std::array{
             std::pair{"first", first}, std::pair{"second", second}, std::pair{"third", third},
             std::pair{"loopback", std::string("https://127.0.0.1/")},
             std::pair{"internal", std::string("https://docs.internal/")}}) {
        Source source;
        source.id = id;
        source.url = url;
        source.access = "full";
        source.summary = "Catalogue citation summary";
        catalogue.sources.push_back(std::move(source));
    }
    return catalogue;
}

struct Script {
    std::vector<Response> replies;
    std::vector<std::string> requests;
    std::vector<Limits> bounds;
    Get get() {
        return [this](const std::string& url, const Limits& limits) {
            requests.push_back(url);
            bounds.push_back(limits);
            const auto index = requests.size() - 1;
            REQUIRE_MESSAGE(index < replies.size(),
                            "The HTTPS policy must never request an unplanned hop");
            return replies[index];
        };
    }
};

Response text(std::string body) {
    Response response;
    response.status = 200;
    response.content_type = "text/plain";
    response.body = std::move(body);
    return response;
}

Response redirect(std::string location) {
    Response response;
    response.status = 302;
    response.location = std::move(location);
    return response;
}
}  // namespace

TEST_CASE("Assistant research follows only admitted HTTPS redirects within the hop limit") {
    const auto catalogue = sources();
    SUBCASE("two catalogued hops succeed") {
        Script peer{{redirect("second"), redirect(third), text("Measured source\n")}, {}, {}};
        const auto page = fetch(catalogue, first, peer.get());
        CHECK_MESSAGE((peer.requests == std::vector{first, second, third}),
                      "Both permitted redirects must reach the injected HTTPS GET");
        CHECK_MESSAGE((page.redirects == std::vector{second, third} && page.url == third),
                      "The fetched source must identify the complete admitted hop history");
        CHECK_MESSAGE((page.status == Status::ok && page.text == "Measured source\n"),
                      "Allowed HTTPS retrieval must deliver text from the terminal response");
    }
    SUBCASE("a third hop is over the limit") {
        Script peer{{redirect(second), redirect(third), redirect(first)}, {}, {}};
        const auto page = fetch(catalogue, first, peer.get());
        CHECK_MESSAGE((peer.requests == std::vector{first, second, third}),
                      "The third redirect must be refused before issuing another GET");
        CHECK_MESSAGE((page.status == Status::source_denied && page.text.empty()),
                      "Exceeding the redirect ceiling must return a typed refusal and no text");
    }
    SUBCASE("every redirect destination is checked before a second GET") {
        for (const auto* location :
             {"https://foreign.example.org/guides/second", "/guides/unlisted",
              "/guides/second?other=1", "http://research.example.org/guides/second",
              "https://reader@research.example.org/guides/second",
              "https://research.example.org:444/guides/second", "https://docs.internal/",
              "https://127.0.0.1/"}) {
            CAPTURE(std::string(location));
            Script peer{{redirect(location)}, {}, {}};
            const auto page = fetch(catalogue, first, peer.get());
            CHECK_MESSAGE((peer.requests == std::vector{first} &&
                           page.status == Status::source_denied && page.text.empty()),
                          "A refused redirect destination must receive no request");
        }
    }
}

TEST_CASE("Assistant research refuses ineligible HTTPS inputs before calling its transport") {
    const auto catalogue = sources();
    for (const auto* target : {"https://foreign.example.org/guides/first",
                               "https://research.example.org/guides/unlisted",
                               "https://research.example.org/guides/first?other=1",
                               "http://research.example.org/guides/first",
                               "https://reader@research.example.org/guides/first",
                               "https://research.example.org:444/guides/first",
                               "https://127.0.0.1/", "https://docs.internal/"}) {
        CAPTURE(std::string(target));
        Script peer{{text("Unadmitted transport bytes")}, {}, {}};
        const auto page = fetch(catalogue, target, peer.get());
        CHECK_MESSAGE(peer.requests.empty(), "The initial URL must pass admission before any GET");
        CHECK_MESSAGE((page.status == Status::source_denied && page.text.empty()),
                      "A refused URL must return a typed refusal and no text");
    }
}

TEST_CASE("Assistant research enforces byte ceilings and propagates transport outcomes") {
    const auto catalogue = sources();
    constexpr std::size_t body_limit = 1024 * 1024;
    constexpr std::size_t text_limit = 8 * 1024;
    SUBCASE("the returned text is sliced at the configured ceiling") {
        const auto body = std::string(text_limit, 'x') + "terminal page";
        Script peer{{text(body), text(body)}, {}, {}};
        const auto head = fetch(catalogue, first, peer.get());
        const auto tail = fetch(catalogue, first, peer.get(), {}, 2);
        REQUIRE_MESSAGE(peer.bounds.size() == 2, "Both text slices must reach the GET boundary");
        for (const auto& limits : peer.bounds) {
            CHECK_MESSAGE((limits.body_bytes == body_limit && limits.text_bytes == text_limit &&
                           limits.timeout_ms > 0 && limits.timeout_ms <= 10000),
                          "Each GET must receive the approved byte and time limits");
        }
        CHECK_MESSAGE((head.status == Status::truncated && head.parts == 2 && head.part == 1 &&
                       head.text == body.substr(0, text_limit)),
                      "The first part must stop at exactly the text ceiling");
        CHECK_MESSAGE(
            (tail.status == Status::truncated && tail.part == 2 && tail.text == "terminal page"),
            "The next part must return just the remaining text");
    }
    SUBCASE("an extra transport byte is not available even in the final part") {
        const auto body = std::string(body_limit - 1, 'a') + "ZS";
        Script peer{{text(body)}, {}, {}};
        const auto page = fetch(catalogue, first, peer.get(), {}, body_limit / text_limit);
        CHECK_MESSAGE((peer.requests == std::vector{first} && page.status == Status::truncated &&
                       page.parts == body_limit / text_limit && page.text.size() == text_limit &&
                       page.text.ends_with('Z')),
                      "Only the first MiB may contribute to the last visible part");
    }
    SUBCASE("a newline just beyond the byte ceiling cannot extend a page") {
        const auto body = std::string(text_limit, 'x') + "\nSecond line";
        Script peer{{text(body), text(body)}, {}, {}};
        const auto head = fetch(catalogue, first, peer.get());
        const auto tail = fetch(catalogue, first, peer.get(), {}, 2);
        CHECK_MESSAGE(
            (head.text.size() <= text_limit && head.text + tail.text == body),
            "Line-aware pagination must preserve text without exceeding the byte ceiling");
    }
    SUBCASE("a timeout is final") {
        auto expired = text("late transport bytes");
        expired.timed_out = true;
        Script peer{{redirect(second), expired}, {}, {}};
        const auto page = fetch(catalogue, first, peer.get());
        CHECK_MESSAGE((peer.requests == std::vector{first, second} &&
                       page.status == Status::timeout && page.text.empty()),
                      "The timed-out GET must terminate the fetch and discard late bytes");
    }
    SUBCASE("status and content type are enforced before publisher bytes are used") {
        auto paywall = text("Publisher private bytes");
        paywall.status = 403;
        auto binary = text("Publisher binary bytes");
        binary.content_type = "application/pdf";
        auto missing = text("Publisher not found bytes");
        missing.status = 404;
        Script peer{{paywall, binary, missing}, {}, {}};
        for (int attempt = 0; attempt < 2; ++attempt) {
            const auto page = fetch(catalogue, first, peer.get());
            CHECK_MESSAGE(
                (page.status == Status::metadata_only &&
                 page.text == "Catalogue citation summary"),
                "A paywall or unsupported content type must yield only catalogue metadata");
        }
        const auto absent = fetch(catalogue, first, peer.get());
        CHECK_MESSAGE((peer.requests == std::vector{first, first, first} &&
                       absent.status == Status::not_found && absent.text.empty()),
                      "An unsuccessful HTTPS response must not supply publisher bytes");
    }
}

TEST_CASE("Assistant research classifies public and private resolved destinations") {
    for (const auto* address : {"127.0.0.1", "10.1.2.3", "100.64.0.1", "169.254.1.2", "172.16.0.1",
                                "192.168.0.1", "224.0.0.1", "192.0.2.1", "::1", "fc00::1",
                                "fe80::1%lo", "::ffff:192.168.0.1", "ff02::1", "2001:db8::1"}) {
        CAPTURE(address);
        CHECK_MESSAGE(private_address(address), "A special-use DNS answer must be refused");
    }
    for (const auto* address : {"93.184.216.34", "2606:4700::1111"}) {
        CAPTURE(address);
        CHECK_MESSAGE(!private_address(address),
                      "A public DNS answer must be distinguished from private space");
    }
}

TEST_CASE("Assistant research shares the deadline across HTTPS redirect hops") {
    const auto catalogue = sources();
    int calls = 0;
    std::vector<int> budgets;
    Limits limits;
    limits.timeout_ms = 2000;
    const auto page = fetch(
        catalogue, first,
        [&](const std::string& url, const Limits& hop) {
            budgets.push_back(hop.timeout_ms);
            ++calls;
            if (url == first) {
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
                return redirect(second);
            }
            REQUIRE_MESSAGE((url == second && calls == 2),
                            "The second call must be the admitted redirect");
            return text("Redirect text");
        },
        {}, 1, limits);
    REQUIRE_MESSAGE((page.status == Status::ok && budgets.size() == 2),
                    "The two-hop positive control must finish within the total time budget");
    CHECK_MESSAGE((budgets[0] <= 2000 && budgets[1] > 0 && budgets[1] < budgets[0]),
                  "The second hop must inherit only the remaining fetch budget");
}

TEST_CASE("Desktop research refuses a locally resolved destination before HTTPS connection") {
    int argc = 1;
    char name[] = "assistant_research_probe";
    char* argv[] = {name, nullptr};
    QCoreApplication app(argc, argv);
#if __has_include("../../../../app/src/neutral_formats.hpp")
    edi_app::use_neutral_formats();
#endif
    const auto answer = edi_app::research_get("https://localhost/research-policy", {});
    CHECK_MESSAGE((answer.status == 0 && answer.body.empty() && !answer.timed_out),
                  "A locally resolved name must be refused before HTTP or a socket timeout");
    CHECK_MESSAGE(answer.error.find("private or internal") != std::string::npos,
                  "The desktop transport must reach its resolved destination guard");
}
