#include <doctest/doctest.h>

#include <array>
#include <regex>
#include <string>
#include <string_view>
#include <utility>

#include "../../fixtures/dictionary_display/metadata_reference.hpp"
#include "edi/fittability.hpp"

#if __has_include("edi/display.hpp")
#include "edi/display.hpp"
#define HAS_EDI_DICTIONARY_DISPLAY 1
#endif

namespace {
std::string indexed_dictionary_label(std::string label) {
    for (const auto& [plain, subscript] : std::array{
             std::pair{"j0", "j₀"}, std::pair{"j2", "j₂"},
             std::pair{"j4", "j₄"}, std::pair{"j6", "j₆"}}) {
        label = std::regex_replace(label, std::regex(std::string("\\b") + plain + "\\b"), subscript);
    }
    return label;
}
}  // namespace

TEST_CASE("The core metadata bridge retains every dictionary label unit and file tooltip") {
#ifdef HAS_EDI_DICTIONARY_DISPLAY
    for (const auto& row : kMetadataCases) {
        CAPTURE(row.uid);
        REQUIRE_MESSAGE(edi::has_item(row.uid),
                        "Every source item is available through the product bridge");
        CHECK_MESSAGE(
            (edi::label(row.uid) == indexed_dictionary_label(row.label) && edi::units_label(row.uid) == row.units),
            "Core labels retain the independent dictionary names with displayed indices below the line");
        CHECK_MESSAGE(edi::edi_name(row.uid) == row.tag,
                      "Every core item identifies the current spelling written to file");
        CHECK_MESSAGE(edi::tooltip(row.uid).find(row.tag) != std::string::npos,
                      "Every core field tooltip names its actual file item");
        CHECK_MESSAGE(!edi::description(row.uid).empty(),
                      "Every core item has a dictionary description");
    }
    edi::Project project;
    project.experiment().experiment_type.beam_mode = edi::BeamModeEnum::TIME_OF_FLIGHT;
    project.experiment().peak.type = std::string("tof_jorgensen");
    project.experiment().instrument.setup_twotheta_bank.value = 91.25;
    edi::refresh_fittability(project);
    const auto& angle = project.experiment().instrument.setup_twotheta_bank;
    CHECK_MESSAGE(
        edi::is_descriptor("instrument.setup_twotheta_bank"),
        "The dictionary bridge classifies numerical item-backed bank angles as descriptors");
    CHECK_MESSAGE(angle.fit_blocker == edi::FitBlocker::Descriptor,
                  "The core marks item-backed descriptors even without a runtime fit slot");
    CHECK_MESSAGE(angle.fit_reason == "a descriptor, never fitted",
                  "The core descriptor mark carries the one shared refusal reason");
    for (const auto& row : kCategoryCases) {
        CHECK_MESSAGE(edi::category_label(row.id) == (row.loop ? row.loop_title : row.title),
                      "Every group title uses its dictionary singular or loop title");
        CHECK_MESSAGE(edi::category_icon(row.id) == row.icon,
                      "Every group icon is owned by the dictionary");
    }
    for (const auto& row : kOptionCases) {
        std::string expected = indexed_dictionary_label(row.label);
        if (std::string_view(row.uid) == "magnetic_form_factor.approximation") {
            const std::string_view token(row.token);
            if (token == "j0") expected = "Spin only: ⟨j₀⟩";
            if (token == "dipole") expected = "Dipole: ⟨j₀⟩ + C₂⟨j₂⟩";
            if (token == "beyond_dipole") expected = "Extended: ⟨j₀⟩ + C₂⟨j₂⟩ + C₄⟨j₄⟩ + C₆⟨j₆⟩";
        }
        CHECK_MESSAGE(edi::option_label(row.uid, row.token) == expected,
                      "Selector labels retain their dictionary name or the approved indexed form-factor sum");
        CHECK_MESSAGE(edi::option_tooltip(row.uid, row.token).find(row.token) != std::string::npos,
                      "Every selector tooltip retains the stored token");
    }
#else
    FAIL_CHECK("The product core exposes dictionary-owned labels options categories and tooltips");
#endif
}
