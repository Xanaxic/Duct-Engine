#include "editor_settings.h"

#include "engine/core/config/config_parse.h"
#include "engine/core/error/error_code.h"
#include "engine/core/io/atomic_file.h"
#include "engine/core/log/log.h"

#include <charconv>
#include <fstream>
#include <limits>
#include <sstream>
#include <string>
#include <string_view>

namespace duct::editor_framework {

namespace {
constexpr log::Category kLogCategory{"EditorSettings"};

// ---------------------------------------------------------------------------
// TOML keys (schema v3). Keys use snake_case to match .ductproj / engine.toml
// conventions (content_root, default_scene, ...).
// ---------------------------------------------------------------------------
constexpr std::string_view kSectionViewportCamera = "viewport_camera";
constexpr std::string_view kSectionWindow = "window";
constexpr std::string_view kSectionUi = "ui";
constexpr std::string_view kKeyVersion = "version";
constexpr std::string_view kKeyUiScale = "scale";
constexpr std::string_view kKeyMoveSpeed = "move_speed";
constexpr std::string_view kKeyBoostMultiplier = "boost_multiplier";
constexpr std::string_view kKeyMouseSensitivity = "mouse_sensitivity";
constexpr std::string_view kKeyMinMoveSpeed = "min_move_speed";
constexpr std::string_view kKeyMaxMoveSpeed = "max_move_speed";
constexpr std::string_view kKeySpeedAdjustFactor = "speed_adjust_factor";
constexpr std::string_view kKeyChromeMode = "chrome_mode";
constexpr std::string_view kKeyWindowX = "x";
constexpr std::string_view kKeyWindowY = "y";
constexpr std::string_view kKeyWindowWidth = "width";
constexpr std::string_view kKeyWindowHeight = "height";
constexpr std::string_view kKeyWindowMaximized = "maximized";
constexpr std::string_view kChromeNativeDecorated = "native_decorated";
constexpr std::string_view kChromeBorderless = "borderless";
constexpr std::string_view kChromeCustomEditor = "custom_editor_chrome";
constexpr std::string_view kUiScale100 = "100_percent";
constexpr std::string_view kUiScale125 = "125_percent";
constexpr std::string_view kUiScale150 = "150_percent";

// Format a float with enough precision to round-trip exactly.
[[nodiscard]] auto FormatFloat(float value) -> std::string {
    std::ostringstream out;
    out.precision(std::numeric_limits<float>::max_digits10);
    out << value;
    return out.str();
}

[[nodiscard]] auto FormatChromeMode(platform::WindowChromeMode mode) -> std::string_view {
    switch (mode) {
    case platform::WindowChromeMode::NativeDecorated:
        return kChromeNativeDecorated;
    case platform::WindowChromeMode::Borderless:
        return kChromeBorderless;
    case platform::WindowChromeMode::CustomEditorChrome:
        return kChromeCustomEditor;
    }
    return kChromeNativeDecorated;
}

[[nodiscard]] auto ParseChromeMode(std::string_view value) -> Result<platform::WindowChromeMode> {
    auto parsed = config::parse::ParseQuotedString(value);
    if (parsed.IsErr()) {
        return Result<platform::WindowChromeMode>::Err(std::move(parsed).TakeError());
    }
    const std::string mode = parsed.Unwrap();
    if (mode == kChromeNativeDecorated) {
        return Result<platform::WindowChromeMode>::Ok(platform::WindowChromeMode::NativeDecorated);
    }
    if (mode == kChromeBorderless) {
        return Result<platform::WindowChromeMode>::Ok(platform::WindowChromeMode::Borderless);
    }
    if (mode == kChromeCustomEditor) {
        return Result<platform::WindowChromeMode>::Ok(
            platform::WindowChromeMode::CustomEditorChrome);
    }
    return Result<platform::WindowChromeMode>::Err(
        ErrorCode::InvalidData, "editor_settings.toml: invalid window chrome_mode '" + mode + "'",
        duct::ErrorSubsystem::Editor);
}

[[nodiscard]] auto FormatUiScale(ui_runtime::UiUserScale scale) -> Result<std::string_view> {
    switch (scale) {
    case ui_runtime::UiUserScale::Percent100:
        return Result<std::string_view>::Ok(kUiScale100);
    case ui_runtime::UiUserScale::Percent125:
        return Result<std::string_view>::Ok(kUiScale125);
    case ui_runtime::UiUserScale::Percent150:
        return Result<std::string_view>::Ok(kUiScale150);
    }
    return Result<std::string_view>::Err(
        ErrorCode::InvalidData, "editor_settings.toml: invalid UI scale", ErrorSubsystem::Editor);
}

[[nodiscard]] auto ParseUiScale(std::string_view value) -> Result<ui_runtime::UiUserScale> {
    auto parsed = config::parse::ParseQuotedString(value);
    if (parsed.IsErr()) {
        return Result<ui_runtime::UiUserScale>::Err(std::move(parsed).TakeError());
    }
    const auto& scale = parsed.Unwrap();
    if (scale == kUiScale100) {
        return Result<ui_runtime::UiUserScale>::Ok(ui_runtime::UiUserScale::Percent100);
    }
    if (scale == kUiScale125) {
        return Result<ui_runtime::UiUserScale>::Ok(ui_runtime::UiUserScale::Percent125);
    }
    if (scale == kUiScale150) {
        return Result<ui_runtime::UiUserScale>::Ok(ui_runtime::UiUserScale::Percent150);
    }
    return Result<ui_runtime::UiUserScale>::Err(
        ErrorCode::InvalidData, "editor_settings.toml: invalid UI scale '" + scale + "'",
        ErrorSubsystem::Editor);
}

[[nodiscard]] auto ParseSignedInt(std::string_view value, std::string_view key) -> Result<int> {
    int parsed = 0;
    const char* begin = value.data();
    const char* end = value.data() + value.size();
    const auto [ptr, ec] = std::from_chars(begin, end, parsed);
    if (ec != std::errc{} || ptr != end) {
        return Result<int>::Err(ErrorCode::InvalidData,
                                "editor_settings.toml: invalid integer for " + std::string(key),
                                duct::ErrorSubsystem::Editor);
    }
    return Result<int>::Ok(parsed);
}

} // namespace

auto LoadEditorSettings(const std::filesystem::path& path) -> Result<EditorSettings> {
    EditorSettings defaults{};

    if (!std::filesystem::exists(path)) {
        // Missing file is Ok — use defaults.
        DUCT_LOG_INFO(kLogCategory, "editor_settings.toml not found — using defaults (%s)",
                      path.generic_string().c_str());
        return Result<EditorSettings>::Ok(defaults);
    }

    std::ifstream file(path);
    if (!file.is_open()) {
        return Result<EditorSettings>::Err(
            ErrorCode::FileNotFound, "editor_settings.toml: cannot open " + path.generic_string(),
            duct::ErrorSubsystem::Editor);
    }

    EditorSettings s{};
    // Start from defaults so missing fields stay at their struct defaults.
    s.viewportCamera = defaults.viewportCamera;
    s.window = defaults.window;
    s.uiScale = defaults.uiScale;
    bool sawVersion = false;
    bool sawWindowPlacementField = false;
    bool sawWindowX = false;
    bool sawWindowY = false;
    bool sawWindowWidth = false;
    bool sawWindowHeight = false;
    bool sawWindowMaximized = false;
    platform::WindowPlacement loadedPlacement{};

    std::string currentSection;
    std::string line;
    std::size_t lineNumber = 0;

    while (std::getline(file, line)) {
        ++lineNumber;
        const auto trimmed = config::parse::Trim(config::parse::StripComment(line));
        if (trimmed.empty()) {
            continue;
        }

        // Section header.
        if (trimmed.front() == '[') {
            if (trimmed.back() != ']' || trimmed.size() <= 2) {
                DUCT_LOG_ERROR(kLogCategory,
                               "editor_settings.toml: invalid section header at line %zu",
                               lineNumber);
                return Result<EditorSettings>::Err(
                    ErrorCode::InvalidData,
                    "editor_settings.toml: invalid section header at line " +
                        std::to_string(lineNumber),
                    duct::ErrorSubsystem::Editor);
            }
            currentSection =
                std::string(config::parse::Trim(trimmed.substr(1, trimmed.size() - 2)));
            continue;
        }

        // key = value.
        const auto eqPos = trimmed.find('=');
        if (eqPos == std::string_view::npos) {
            DUCT_LOG_ERROR(kLogCategory, "editor_settings.toml: expected key=value at line %zu",
                           lineNumber);
            return Result<EditorSettings>::Err(ErrorCode::InvalidData,
                                               "editor_settings.toml: expected key=value at line " +
                                                   std::to_string(lineNumber),
                                               duct::ErrorSubsystem::Editor);
        }
        const auto key = config::parse::Trim(trimmed.substr(0, eqPos));
        const auto value = config::parse::Trim(trimmed.substr(eqPos + 1));
        if (key.empty() || value.empty()) {
            return Result<EditorSettings>::Err(ErrorCode::InvalidData,
                                               "editor_settings.toml: empty key or value at line " +
                                                   std::to_string(lineNumber),
                                               duct::ErrorSubsystem::Editor);
        }

        // Top-level (no section): version.
        if (currentSection.empty()) {
            if (key == kKeyVersion) {
                auto parsed = config::parse::ParsePositiveInt(value);
                if (parsed.IsErr()) {
                    return Result<EditorSettings>::Err(std::move(parsed).TakeError());
                }
                s.version = parsed.Unwrap();
                sawVersion = true;
            }
            // Unknown top-level keys are ignored (forward-compatible).
            continue;
        }

        // [viewport_camera] floats.
        if (currentSection == kSectionViewportCamera) {
            float* target = nullptr;
            if (key == kKeyMoveSpeed) {
                target = &s.viewportCamera.moveSpeed;
            } else if (key == kKeyBoostMultiplier) {
                target = &s.viewportCamera.boostMultiplier;
            } else if (key == kKeyMouseSensitivity) {
                target = &s.viewportCamera.mouseSensitivity;
            } else if (key == kKeyMinMoveSpeed) {
                target = &s.viewportCamera.minMoveSpeed;
            } else if (key == kKeyMaxMoveSpeed) {
                target = &s.viewportCamera.maxMoveSpeed;
            } else if (key == kKeySpeedAdjustFactor) {
                target = &s.viewportCamera.speedAdjustFactor;
            }

            if (target != nullptr) {
                auto parsed = config::parse::ParseFloat(value);
                if (parsed.IsErr()) {
                    return Result<EditorSettings>::Err(std::move(parsed).TakeError());
                }
                *target = parsed.Unwrap();
            }
            // Unknown keys in this section are ignored (forward-compatible).
            continue;
        }

        if (currentSection == kSectionUi) {
            if (key == kKeyUiScale) {
                auto parsed = ParseUiScale(value);
                if (parsed.IsErr()) {
                    return Result<EditorSettings>::Err(std::move(parsed).TakeError());
                }
                s.uiScale = parsed.Unwrap();
            }
            continue;
        }

        // [window].
        if (currentSection == kSectionWindow) {
            if (key == kKeyChromeMode) {
                auto parsed = ParseChromeMode(value);
                if (parsed.IsErr()) {
                    return Result<EditorSettings>::Err(std::move(parsed).TakeError());
                }
                s.window.chromeMode = parsed.Unwrap();
            } else if (key == kKeyWindowX) {
                auto parsed = ParseSignedInt(value, key);
                if (parsed.IsErr()) {
                    return Result<EditorSettings>::Err(std::move(parsed).TakeError());
                }
                loadedPlacement.x = parsed.Unwrap();
                sawWindowX = true;
                sawWindowPlacementField = true;
            } else if (key == kKeyWindowY) {
                auto parsed = ParseSignedInt(value, key);
                if (parsed.IsErr()) {
                    return Result<EditorSettings>::Err(std::move(parsed).TakeError());
                }
                loadedPlacement.y = parsed.Unwrap();
                sawWindowY = true;
                sawWindowPlacementField = true;
            } else if (key == kKeyWindowWidth) {
                auto parsed = config::parse::ParsePositiveInt(value);
                if (parsed.IsErr()) {
                    return Result<EditorSettings>::Err(std::move(parsed).TakeError());
                }
                loadedPlacement.width = static_cast<std::uint32_t>(parsed.Unwrap());
                sawWindowWidth = true;
                sawWindowPlacementField = true;
            } else if (key == kKeyWindowHeight) {
                auto parsed = config::parse::ParsePositiveInt(value);
                if (parsed.IsErr()) {
                    return Result<EditorSettings>::Err(std::move(parsed).TakeError());
                }
                loadedPlacement.height = static_cast<std::uint32_t>(parsed.Unwrap());
                sawWindowHeight = true;
                sawWindowPlacementField = true;
            } else if (key == kKeyWindowMaximized) {
                auto parsed = config::parse::ParseBool(value);
                if (parsed.IsErr()) {
                    return Result<EditorSettings>::Err(std::move(parsed).TakeError());
                }
                loadedPlacement.maximized = parsed.Unwrap();
                sawWindowMaximized = true;
                sawWindowPlacementField = true;
            }
            // Unknown keys in this section are ignored (forward-compatible).
            continue;
        }

        // Unknown sections are ignored (forward-compatible).
    }

    // Version handling: default absent versions to current and upgrade older
    // files after missing fields have already been filled from struct defaults.
    if (!sawVersion) {
        s.version = EditorSettings::kCurrentVersion;
    } else if (s.version < EditorSettings::kCurrentVersion) {
        DUCT_LOG_INFO(kLogCategory, "editor_settings.toml: version %d < current %d, migrating",
                      s.version, EditorSettings::kCurrentVersion);
        s.version = EditorSettings::kCurrentVersion;
    }

    // Clamp to legal domains after reading.
    editor::ClampCameraTuning(s.viewportCamera);
    if (sawWindowPlacementField) {
        if (!sawWindowX || !sawWindowY || !sawWindowWidth || !sawWindowHeight ||
            !sawWindowMaximized) {
            return Result<EditorSettings>::Err(
                ErrorCode::InvalidData,
                "editor_settings.toml: incomplete [window] placement; x, y, width, height, "
                "and maximized are required together",
                duct::ErrorSubsystem::Editor);
        }
        s.window.placement = loadedPlacement;
    }
    return Result<EditorSettings>::Ok(std::move(s));
}

auto SaveEditorSettingsAtomic(const EditorSettings& settings, const std::filesystem::path& path)
    -> Result<void> {
    auto formattedUiScale = FormatUiScale(settings.uiScale);
    if (formattedUiScale.IsErr()) {
        return Result<void>::Err(std::move(formattedUiScale).TakeError());
    }
    std::ostringstream out;
    out << kKeyVersion << " = " << EditorSettings::kCurrentVersion << "\n";
    out << "\n";
    out << "[" << kSectionUi << "]\n";
    out << kKeyUiScale << " = \"" << formattedUiScale.Unwrap() << "\"\n";
    out << "\n";
    out << "[" << kSectionViewportCamera << "]\n";
    out << kKeyMoveSpeed << " = " << FormatFloat(settings.viewportCamera.moveSpeed) << "\n";
    out << kKeyBoostMultiplier << " = " << FormatFloat(settings.viewportCamera.boostMultiplier)
        << "\n";
    out << kKeyMouseSensitivity << " = " << FormatFloat(settings.viewportCamera.mouseSensitivity)
        << "\n";
    out << kKeyMinMoveSpeed << " = " << FormatFloat(settings.viewportCamera.minMoveSpeed) << "\n";
    out << kKeyMaxMoveSpeed << " = " << FormatFloat(settings.viewportCamera.maxMoveSpeed) << "\n";
    out << kKeySpeedAdjustFactor << " = " << FormatFloat(settings.viewportCamera.speedAdjustFactor)
        << "\n";
    out << "\n";
    out << "[" << kSectionWindow << "]\n";
    out << kKeyChromeMode << " = \"" << FormatChromeMode(settings.window.chromeMode) << "\"\n";
    if (settings.window.placement.has_value()) {
        const auto& placement = *settings.window.placement;
        out << kKeyWindowX << " = " << placement.x << "\n";
        out << kKeyWindowY << " = " << placement.y << "\n";
        out << kKeyWindowWidth << " = " << placement.width << "\n";
        out << kKeyWindowHeight << " = " << placement.height << "\n";
        out << kKeyWindowMaximized << " = " << (placement.maximized ? "true" : "false") << "\n";
    }

    const bool isNewFile = !std::filesystem::exists(path);

    const auto content = out.str();
    auto write = io::WriteTextFileAtomic(path, content, "SaveEditorSettingsAtomic");
    if (write.IsErr()) {
        return duct::PropagateError(std::move(write).TakeError(), "editor_settings");
    }

    if (isNewFile) {
        DUCT_LOG_INFO(kLogCategory, "Generated default editor_settings.toml at %s",
                      path.generic_string().c_str());
    }

    return Result<void>::Ok();
}

} // namespace duct::editor_framework
