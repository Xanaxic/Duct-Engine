#pragma once

#include "engine/core/error/result.h"
#include "engine/core/identity/asset_id.h"

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace duct::ui_authoring {

inline constexpr std::uint32_t kDuctWidgetSchemaVersion = 1;

enum class UiDocumentKind : std::uint8_t {
    Component,
};

enum class UiPublishState : std::uint8_t {
    Draft,
    Approved,
    Deprecated,
};

enum class UiComponentType : std::uint8_t {
    Button,
};

enum class UiButtonVariant : std::uint8_t {
    Primary,
    Secondary,
    Danger,
    Ghost,
};

enum class UiButtonState : std::uint8_t {
    Idle,
    Hovered,
    Pressed,
    Disabled,
    Selected,
    Focused,
};

enum class UiValidationSeverity : std::uint8_t {
    Info,
    Warning,
    Error,
};

struct UiButtonComponent {
    UiButtonVariant variant = UiButtonVariant::Secondary;
    std::string label;
    std::vector<UiButtonState> states;
};

struct UiComponentDocument {
    UiComponentType type = UiComponentType::Button;
    UiButtonComponent button;
};

struct UiAuthoringDocument {
    std::uint32_t schemaVersion = kDuctWidgetSchemaVersion;
    UiDocumentKind documentKind = UiDocumentKind::Component;
    core::AssetId assetId{};
    std::string name;
    UiPublishState publishState = UiPublishState::Draft;
    UiComponentDocument component;
};

struct UiValidationIssue {
    UiValidationSeverity severity = UiValidationSeverity::Error;
    std::string path;
    std::string message;
};

struct UiValidationReport {
    std::vector<UiValidationIssue> issues;

    [[nodiscard]] auto HasErrors() const noexcept -> bool;
};

[[nodiscard]] auto ToString(UiPublishState value) noexcept -> std::string_view;
[[nodiscard]] auto ToString(UiButtonVariant value) noexcept -> std::string_view;
[[nodiscard]] auto ToString(UiButtonState value) noexcept -> std::string_view;
[[nodiscard]] auto ToString(UiValidationSeverity value) noexcept -> std::string_view;

[[nodiscard]] auto ParseUiPublishState(std::string_view text) -> Result<UiPublishState>;
[[nodiscard]] auto ParseUiButtonVariant(std::string_view text) -> Result<UiButtonVariant>;
[[nodiscard]] auto ParseUiButtonState(std::string_view text) -> Result<UiButtonState>;

[[nodiscard]] auto CreateDefaultButtonComponentDocument(std::string_view name)
    -> Result<UiAuthoringDocument>;
[[nodiscard]] auto ValidateUiAuthoringDocument(const UiAuthoringDocument& document)
    -> UiValidationReport;
[[nodiscard]] auto ParseDuctWidget(std::span<const std::byte> bytes) -> Result<UiAuthoringDocument>;
[[nodiscard]] auto WriteDuctWidget(const UiAuthoringDocument& document)
    -> Result<std::vector<std::byte>>;

} // namespace duct::ui_authoring
