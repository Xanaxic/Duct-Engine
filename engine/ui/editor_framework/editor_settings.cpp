#include "editor_settings.h"

#include "engine/core/config/config_parse.h"
#include "engine/core/error/error_code.h"
#include "engine/core/io/atomic_file.h"
#include "engine/core/log/log.h"

#include <fstream>
#include <ios>
#include <limits>
#include <sstream>
#include <string>
#include <string_view>

namespace duct::editor_framework {

namespace {
constexpr log::Category kLogCategory{"EditorSettings"};

// ---------------------------------------------------------------------------
// TOML keys (schema v1). Keys use snake_case to match .ductproj / engine.toml
// conventions (content_root, default_scene, ...).
// ---------------------------------------------------------------------------
constexpr std::string_view kSectionViewportCamera = "viewport_camera";
constexpr std::string_view kKeyVersion = "version";
constexpr std::string_view kKeyMoveSpeed = "move_speed";
constexpr std::string_view kKeyBoostMultiplier = "boost_multiplier";
constexpr std::string_view kKeyMouseSensitivity = "mouse_sensitivity";
constexpr std::string_view kKeyMinMoveSpeed = "min_move_speed";
constexpr std::string_view kKeyMaxMoveSpeed = "max_move_speed";
constexpr std::string_view kKeySpeedAdjustFactor = "speed_adjust_factor";

// Format a float with enough precision to round-trip exactly.
[[nodiscard]] auto FormatFloat(float value) -> std::string {
    std::ostringstream out;
    out.precision(std::numeric_limits<float>::max_digits10);
    out << value;
    return out.str();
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
            ErrorCode::FileNotFound, "editor_settings.toml: cannot open " + path.generic_string());
    }

    EditorSettings s{};
    // Start from defaults so missing fields stay at their struct defaults.
    s.viewportCamera = defaults.viewportCamera;
    bool sawVersion = false;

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
                        std::to_string(lineNumber));
            }
            currentSection = std::string(config::parse::Trim(trimmed.substr(1, trimmed.size() - 2)));
            continue;
        }

        // key = value.
        const auto eqPos = trimmed.find('=');
        if (eqPos == std::string_view::npos) {
            DUCT_LOG_ERROR(kLogCategory, "editor_settings.toml: expected key=value at line %zu",
                           lineNumber);
            return Result<EditorSettings>::Err(ErrorCode::InvalidData,
                                               "editor_settings.toml: expected key=value at line " +
                                                   std::to_string(lineNumber));
        }
        const auto key = config::parse::Trim(trimmed.substr(0, eqPos));
        const auto value = config::parse::Trim(trimmed.substr(eqPos + 1));
        if (key.empty() || value.empty()) {
            return Result<EditorSettings>::Err(
                ErrorCode::InvalidData,
                "editor_settings.toml: empty key or value at line " + std::to_string(lineNumber));
        }

        // Top-level (no section): version.
        if (currentSection.empty()) {
            if (key == kKeyVersion) {
                auto parsed = config::parse::ParsePositiveInt(value);
                if (parsed.IsErr()) {
                    return Result<EditorSettings>::Err(parsed.GetError(),
                                                       std::string(parsed.GetMessage()));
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
                    return Result<EditorSettings>::Err(parsed.GetError(),
                                                       std::string(parsed.GetMessage()));
                }
                *target = parsed.Unwrap();
            }
            // Unknown keys in this section are ignored (forward-compatible).
            continue;
        }

        // Unknown sections are ignored (forward-compatible).
    }

    // Version handling: default to current if absent; migrate older versions by
    // filling missing fields with defaults (already done — we started from
    // defaults). Normalise after migration.
    if (!sawVersion) {
        s.version = EditorSettings::kCurrentVersion;
    } else if (s.version < EditorSettings::kCurrentVersion) {
        DUCT_LOG_INFO(kLogCategory, "editor_settings.toml: version %d < current %d, migrating",
                      s.version, EditorSettings::kCurrentVersion);
        s.version = EditorSettings::kCurrentVersion;
    }

    // Clamp to legal domains after reading.
    editor::ClampCameraTuning(s.viewportCamera);
    return Result<EditorSettings>::Ok(std::move(s));
}

auto SaveEditorSettingsAtomic(const EditorSettings& settings, const std::filesystem::path& path)
    -> Result<void> {
    std::ostringstream out;
    out << kKeyVersion << " = " << EditorSettings::kCurrentVersion << "\n";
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

    const bool isNewFile = !std::filesystem::exists(path);

    const auto content = out.str();
    auto write = io::WriteTextFileAtomic(path, content, "SaveEditorSettingsAtomic");
    if (write.IsErr()) {
        return Result<void>::Err(write.GetError(),
                                 "editor_settings: " + std::string(write.GetMessage()));
    }

    if (isNewFile) {
        DUCT_LOG_INFO(kLogCategory, "Generated default editor_settings.toml at %s",
                      path.generic_string().c_str());
    }

    return Result<void>::Ok();
}

} // namespace duct::editor_framework
