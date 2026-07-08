#include "engine/core/identity/asset_id.h"
#include "engine/tools/ui_authoring/ui_authoring_document.h"

#include <algorithm>
#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

namespace {

using duct::ui_authoring::CreateDefaultButtonComponentDocument;
using duct::ui_authoring::ParseDuctWidget;
using duct::ui_authoring::UiButtonState;
using duct::ui_authoring::UiButtonVariant;
using duct::ui_authoring::UiValidationSeverity;
using duct::ui_authoring::ValidateUiAuthoringDocument;
using duct::ui_authoring::WriteDuctWidget;

[[nodiscard]] auto Bytes(std::string_view text) -> std::vector<std::byte> {
    std::vector<std::byte> bytes(text.size());
    std::transform(text.begin(), text.end(), bytes.begin(),
                   [](char c) { return static_cast<std::byte>(c); });
    return bytes;
}

[[nodiscard]] auto HasIssue(const duct::ui_authoring::UiValidationReport& report,
                            UiValidationSeverity severity, std::string_view messageFragment)
    -> bool {
    return std::any_of(report.issues.begin(), report.issues.end(), [&](const auto& issue) {
        return issue.severity == severity &&
               issue.message.find(messageFragment) != std::string::npos;
    });
}

} // namespace

TEST(UiAuthoringDocument, DefaultButtonDocumentIsValidDraftComponent) {
    auto result = CreateDefaultButtonComponentDocument("Primary Action");

    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    const auto& document = result.Unwrap();
    EXPECT_FALSE(document.assetId.IsNull());
    EXPECT_EQ(document.name, "Primary Action");
    EXPECT_EQ(document.component.button.label, "Primary Action");
    EXPECT_EQ(document.component.button.variant, UiButtonVariant::Secondary);

    auto report = ValidateUiAuthoringDocument(document);
    EXPECT_FALSE(report.HasErrors());
    EXPECT_TRUE(report.issues.empty());
}

TEST(UiAuthoringDocument, RoundTripPreservesButtonFields) {
    auto document = CreateDefaultButtonComponentDocument("Save Changes").Unwrap();
    document.component.button.variant = UiButtonVariant::Ghost;
    document.component.button.label = "Save";

    auto bytes = WriteDuctWidget(document);
    ASSERT_TRUE(bytes.IsOk()) << bytes.GetMessage();

    auto parsed = ParseDuctWidget(bytes.Unwrap());
    ASSERT_TRUE(parsed.IsOk()) << parsed.GetMessage();

    EXPECT_EQ(parsed.Unwrap().assetId, document.assetId);
    EXPECT_EQ(parsed.Unwrap().name, "Save Changes");
    EXPECT_EQ(parsed.Unwrap().component.button.variant, UiButtonVariant::Ghost);
    EXPECT_EQ(parsed.Unwrap().component.button.label, "Save");
    EXPECT_EQ(parsed.Unwrap().component.button.states.size(),
              document.component.button.states.size());
}

TEST(UiAuthoringDocument, ParseRejectsUnsupportedSchemaVersion) {
    const auto bytes = Bytes(R"json({
  "schemaVersion": 2,
  "documentKind": "Component",
  "assetId": "8f657739-57db-4fc8-b0a8-46fd018ae5e8",
  "name": "Button",
  "publishState": "Draft",
  "component": {
    "type": "Button",
    "variant": "Primary",
    "label": "Button",
    "states": ["Idle", "Disabled"]
  }
})json");

    auto parsed = ParseDuctWidget(bytes);

    EXPECT_TRUE(parsed.IsErr());
}

TEST(UiAuthoringDocument, ParseRejectsNullAssetId) {
    const auto bytes = Bytes(R"json({
  "schemaVersion": 1,
  "documentKind": "Component",
  "assetId": "00000000-0000-0000-0000-000000000000",
  "name": "Button",
  "publishState": "Draft",
  "component": {
    "type": "Button",
    "variant": "Primary",
    "label": "Button",
    "states": ["Idle", "Disabled"]
  }
})json");

    auto parsed = ParseDuctWidget(bytes);

    EXPECT_TRUE(parsed.IsErr());
}

TEST(UiAuthoringDocument, ValidationReportsDuplicateButtonState) {
    auto document = CreateDefaultButtonComponentDocument("Button").Unwrap();
    document.component.button.states.push_back(UiButtonState::Idle);

    auto report = ValidateUiAuthoringDocument(document);

    EXPECT_TRUE(report.HasErrors());
    EXPECT_TRUE(HasIssue(report, UiValidationSeverity::Error, "duplicated"));
}

TEST(UiAuthoringDocument, ValidationRequiresIdleAndDisabledStates) {
    auto document = CreateDefaultButtonComponentDocument("Button").Unwrap();
    document.component.button.states = {UiButtonState::Hovered, UiButtonState::Pressed};

    auto report = ValidateUiAuthoringDocument(document);

    EXPECT_TRUE(report.HasErrors());
    EXPECT_TRUE(HasIssue(report, UiValidationSeverity::Error, "Idle"));
    EXPECT_TRUE(HasIssue(report, UiValidationSeverity::Error, "Disabled"));
}

TEST(UiAuthoringDocument, ParseRejectsUnknownButtonState) {
    const auto bytes = Bytes(R"json({
  "schemaVersion": 1,
  "documentKind": "Component",
  "assetId": "8f657739-57db-4fc8-b0a8-46fd018ae5e8",
  "name": "Button",
  "publishState": "Draft",
  "component": {
    "type": "Button",
    "variant": "Primary",
    "label": "Button",
    "states": ["Idle", "Disabled", "Mystery"]
  }
})json");

    auto parsed = ParseDuctWidget(bytes);

    EXPECT_TRUE(parsed.IsErr());
}
