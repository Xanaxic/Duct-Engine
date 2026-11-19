#include "engine/core/config/engine_config.h"

#include "engine/core/config/config_parse.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/io/path_codec.h"
#include "engine/core/log/log.h"

#include <fstream>
#include <string_view>

namespace duct::config {

namespace {

static const log::Category kLogCat{"EngineConfig", log::Level::Info};

auto ParseVsync(std::string_view value) -> Result<std::string> {
    auto stringResult = parse::ParseQuotedString(value);
    if (stringResult.IsErr()) {
        return stringResult;
    }

    std::string normalized = parse::ToLowerAscii(std::move(stringResult).Unwrap());
    if (normalized == "off" || normalized == "on" || normalized == "mailbox" ||
        normalized == "adaptive") {
        return Result<std::string>::Ok(std::move(normalized));
    }

    return Result<std::string>::Err(ErrorCode::FileCorrupted,
                                    "Unsupported vsync mode: " + normalized,
                                    duct::ErrorSubsystem::Core);
}

auto ParseRenderingBackend(std::string_view value) -> Result<RenderingBackend> {
    auto stringResult = parse::ParseQuotedString(value);
    if (stringResult.IsErr()) {
        return Result<RenderingBackend>::Err(std::move(stringResult).TakeError());
    }

    const std::string normalized = parse::ToLowerAscii(std::move(stringResult).Unwrap());
    if (normalized == "vulkan") {
        return Result<RenderingBackend>::Ok(RenderingBackend::Vulkan);
    }
    if (normalized == "d3d12") {
        return Result<RenderingBackend>::Ok(RenderingBackend::D3D12);
    }
    return Result<RenderingBackend>::Err(ErrorCode::FileCorrupted,
                                         "Unsupported rendering backend: " + normalized,
                                         duct::ErrorSubsystem::Core);
}

auto ParseRenderingValidationPolicy(std::string_view value) -> Result<RenderingValidationPolicy> {
    // Preserve the unversioned legacy boolean form while making the canonical persisted contract
    // explicit. true historically requested best-effort validation; false disabled it.
    if (value == "true") {
        return Result<RenderingValidationPolicy>::Ok(RenderingValidationPolicy::Optional);
    }
    if (value == "false") {
        return Result<RenderingValidationPolicy>::Ok(RenderingValidationPolicy::Disabled);
    }

    auto stringResult = parse::ParseQuotedString(value);
    if (stringResult.IsErr()) {
        return Result<RenderingValidationPolicy>::Err(std::move(stringResult).TakeError());
    }

    const std::string normalized = parse::ToLowerAscii(std::move(stringResult).Unwrap());
    if (normalized == "disabled") {
        return Result<RenderingValidationPolicy>::Ok(RenderingValidationPolicy::Disabled);
    }
    if (normalized == "optional") {
        return Result<RenderingValidationPolicy>::Ok(RenderingValidationPolicy::Optional);
    }
    if (normalized == "required") {
        return Result<RenderingValidationPolicy>::Ok(RenderingValidationPolicy::Required);
    }
    return Result<RenderingValidationPolicy>::Err(
        ErrorCode::FileCorrupted, "Unsupported rendering validation policy: " + normalized,
        duct::ErrorSubsystem::Core);
}

auto ReadRuntimeSetting(RuntimeProjectConfig& config, std::string_view key, std::string_view value,
                        std::size_t line) -> Result<void> {
    const auto context =
        parse::MakeParseError(line, std::string("runtime.") + std::string(key), value);
    if (key == "startup_camera") {
        DUCT_TRY_ASSIGN(auto text, parse::ParseQuotedString(value), context);
        DUCT_TRY_ASSIGN(auto id, core::ParseGuid(text), context);
        config.startupCamera = core::SceneEntityId{id};
    } else if (key == "asset_manifest") {
        DUCT_TRY_ASSIGN(config.assetManifest, parse::ParseQuotedString(value), context);
    } else if (key == "fov_y_degrees" || key == "near_plane" || key == "far_plane") {
        DUCT_TRY_ASSIGN(const auto number, parse::ParseFloat(value), context);
        if (key == "fov_y_degrees")
            config.fovYDegrees = number;
        else if (key == "near_plane")
            config.nearPlane = number;
        else
            config.farPlane = number;
    } else {
        DUCT_LOG_DEBUG(kLogCat, "Unknown runtime config key: %.*s", static_cast<int>(key.size()),
                       key.data());
    }
    return Result<void>::Ok();
}

} // anonymous namespace

auto LoadEngineConfig(const std::filesystem::path& filePath) -> Result<EngineConfig> {
    if (filePath.empty()) {
        return Result<EngineConfig>::Err(ErrorCode::InvalidPath, "Config path must not be empty",
                                         duct::ErrorSubsystem::Core);
    }

    auto filePathText = io::PathToUtf8(filePath);
    if (filePathText.IsErr()) {
        return Result<EngineConfig>::Err(std::move(filePathText).TakeError());
    }

    std::ifstream file(filePath);
    if (!file.is_open()) {
        DUCT_LOG_WARN(kLogCat, "Failed to open config file: %s - using defaults",
                      filePathText.Unwrap().c_str());
        return Result<EngineConfig>::Ok(EngineConfig{});
    }

    EngineConfig config;
    std::string line;
    std::string currentSection;
    std::size_t lineNumber = 0;

    while (std::getline(file, line)) {
        ++lineNumber;
        line = std::string(parse::Trim(parse::StripComment(line)));

        if (line.empty())
            continue;

        // Section header: [window] or [rendering]
        if (line.front() == '[') {
            if (line.back() != ']' || line.size() <= 2) {
                return Result<EngineConfig>::Err(ErrorCode::FileCorrupted,
                                                 "Invalid section header at line " +
                                                     std::to_string(lineNumber) + ": " + line,
                                                 duct::ErrorSubsystem::Core);
            }
            currentSection = std::string(parse::Trim(line.substr(1, line.size() - 2)));
            continue;
        }

        // Key = value
        auto eqPos = line.find('=');
        if (eqPos == std::string::npos) {
            return Result<EngineConfig>::Err(ErrorCode::FileCorrupted,
                                             "Expected key=value at line " +
                                                 std::to_string(lineNumber) + ": " + line,
                                             duct::ErrorSubsystem::Core);
        }

        auto key = std::string(parse::Trim(std::string_view(line).substr(0, eqPos)));
        auto value = std::string(parse::Trim(std::string_view(line).substr(eqPos + 1)));

        if (key.empty() || value.empty())
            continue; // skip empty key/value

        // Dispatch by section
        if (currentSection == "window") {
            if (key == "title") {
                auto parsed = parse::ParseQuotedString(value);
                if (parsed.IsErr()) {
                    return Result<EngineConfig>::Err(std::move(parsed).TakeError().Code(),
                                                     parse::MakeParseError(lineNumber, key, value),
                                                     duct::ErrorSubsystem::Core);
                }
                config.window.title = std::move(parsed).Unwrap();
            } else if (key == "width") {
                auto parsed = parse::ParsePositiveInt(value);
                if (parsed.IsErr()) {
                    return Result<EngineConfig>::Err(std::move(parsed).TakeError().Code(),
                                                     parse::MakeParseError(lineNumber, key, value),
                                                     duct::ErrorSubsystem::Core);
                }
                config.window.width = parsed.Unwrap();
            } else if (key == "height") {
                auto parsed = parse::ParsePositiveInt(value);
                if (parsed.IsErr()) {
                    return Result<EngineConfig>::Err(std::move(parsed).TakeError().Code(),
                                                     parse::MakeParseError(lineNumber, key, value),
                                                     duct::ErrorSubsystem::Core);
                }
                config.window.height = parsed.Unwrap();
            } else if (key == "resizable") {
                auto parsed = parse::ParseBool(value);
                if (parsed.IsErr()) {
                    return Result<EngineConfig>::Err(std::move(parsed).TakeError().Code(),
                                                     parse::MakeParseError(lineNumber, key, value),
                                                     duct::ErrorSubsystem::Core);
                }
                config.window.resizable = parsed.Unwrap();
            } else if (key == "high_dpi") {
                auto parsed = parse::ParseBool(value);
                if (parsed.IsErr()) {
                    return Result<EngineConfig>::Err(std::move(parsed).TakeError().Code(),
                                                     parse::MakeParseError(lineNumber, key, value),
                                                     duct::ErrorSubsystem::Core);
                }
                config.window.highDpi = parsed.Unwrap();
            } else {
                DUCT_LOG_DEBUG(kLogCat, "Unknown window config key: %s", key.c_str());
            }
        } else if (currentSection == "rendering") {
            if (key == "backend") {
                auto parsed = ParseRenderingBackend(value);
                if (parsed.IsErr()) {
                    return Result<EngineConfig>::Err(std::move(parsed).TakeError().Code(),
                                                     parse::MakeParseError(lineNumber, key, value),
                                                     duct::ErrorSubsystem::Core);
                }
                config.rendering.backend = parsed.Unwrap();
            } else if (key == "clear_color") {
                auto parsed = parse::ParseFloat4(value);
                if (parsed.IsErr()) {
                    return Result<EngineConfig>::Err(std::move(parsed).TakeError().Code(),
                                                     parse::MakeParseError(lineNumber, key, value),
                                                     duct::ErrorSubsystem::Core);
                }
                config.rendering.clearColor = parsed.Unwrap();
            } else if (key == "validation") {
                auto parsed = ParseRenderingValidationPolicy(value);
                if (parsed.IsErr()) {
                    return Result<EngineConfig>::Err(std::move(parsed).TakeError().Code(),
                                                     parse::MakeParseError(lineNumber, key, value),
                                                     duct::ErrorSubsystem::Core);
                }
                config.rendering.validationPolicy = parsed.Unwrap();
            } else if (key == "gpu_based_validation") {
                auto parsed = parse::ParseBool(value);
                if (parsed.IsErr()) {
                    return Result<EngineConfig>::Err(std::move(parsed).TakeError().Code(),
                                                     parse::MakeParseError(lineNumber, key, value),
                                                     duct::ErrorSubsystem::Core);
                }
                config.rendering.gpuBasedValidation = parsed.Unwrap();
            } else if (key == "vsync") {
                auto parsed = ParseVsync(value);
                if (parsed.IsErr()) {
                    return Result<EngineConfig>::Err(std::move(parsed).TakeError().Code(),
                                                     parse::MakeParseError(lineNumber, key, value),
                                                     duct::ErrorSubsystem::Core);
                }
                config.rendering.vsync = std::move(parsed).Unwrap();
            } else if (key == "mode") {
                auto parsed = parse::ParseQuotedString(value);
                if (parsed.IsErr()) {
                    return Result<EngineConfig>::Err(std::move(parsed).TakeError().Code(),
                                                     parse::MakeParseError(lineNumber, key, value),
                                                     duct::ErrorSubsystem::Core);
                }
                std::string mode = parse::ToLowerAscii(std::move(parsed).Unwrap());
                // Keep this whitelist aligned with application render-path factory modes.
                if (mode != "scene") {
                    return Result<EngineConfig>::Err(ErrorCode::FileCorrupted,
                                                     "Invalid rendering mode: " + mode +
                                                         " (expected 'scene')",
                                                     duct::ErrorSubsystem::Core);
                }
                config.rendering.mode = std::move(mode);
            } else if (key == "shader_dir") {
                auto parsed = parse::ParseQuotedString(value);
                if (parsed.IsErr()) {
                    return Result<EngineConfig>::Err(std::move(parsed).TakeError().Code(),
                                                     parse::MakeParseError(lineNumber, key, value),
                                                     duct::ErrorSubsystem::Core);
                }
                std::string dir = std::move(parsed).Unwrap();
                if (dir.empty()) {
                    return Result<EngineConfig>::Err(ErrorCode::FileCorrupted,
                                                     "shader_dir must not be empty",
                                                     duct::ErrorSubsystem::Core);
                }
                config.rendering.shaderDir = std::move(dir);
            } else {
                DUCT_LOG_DEBUG(kLogCat, "Unknown rendering config key: %s", key.c_str());
            }
        } else if (currentSection == "simulation") {
            if (key == "tick_rate") {
                auto parsed = parse::ParsePositiveInt(value);
                if (parsed.IsErr()) {
                    return Result<EngineConfig>::Err(std::move(parsed).TakeError().Code(),
                                                     parse::MakeParseError(lineNumber, key, value),
                                                     duct::ErrorSubsystem::Core);
                }
                const int tickRate = parsed.Unwrap();
                if (tickRate < kMinSimulationTickRate || tickRate > kMaxSimulationTickRate) {
                    return Result<EngineConfig>::Err(ErrorCode::FileCorrupted,
                                                     "simulation.tick_rate must be between " +
                                                         std::to_string(kMinSimulationTickRate) +
                                                         " and " +
                                                         std::to_string(kMaxSimulationTickRate),
                                                     duct::ErrorSubsystem::Core);
                }
                config.simulation.tickRate = tickRate;
            } else {
                DUCT_LOG_DEBUG(kLogCat, "Unknown simulation config key: %s", key.c_str());
            }
        } else if (currentSection == "resources") {
            if (key == "engine_resource_dir") {
                auto parsed = parse::ParseQuotedString(value);
                if (parsed.IsErr()) {
                    return Result<EngineConfig>::Err(std::move(parsed).TakeError().Code(),
                                                     parse::MakeParseError(lineNumber, key, value),
                                                     duct::ErrorSubsystem::Core);
                }
                std::string dir = std::move(parsed).Unwrap();
                if (dir.empty()) {
                    return Result<EngineConfig>::Err(
                        ErrorCode::FileCorrupted, "resources.engine_resource_dir must not be empty",
                        duct::ErrorSubsystem::Core);
                }
                config.resources.engineResourceDir = std::move(dir);
            } else {
                DUCT_LOG_DEBUG(kLogCat, "Unknown resources config key: %s", key.c_str());
            }
        } else if (currentSection == "runtime") {
            DUCT_TRY(ReadRuntimeSetting(config.runtime, key, value, lineNumber));
        } else {
            DUCT_LOG_DEBUG(kLogCat, "Unknown config section: [%s]", currentSection.c_str());
        }
    }

    return Result<EngineConfig>::Ok(std::move(config));
}

} // namespace duct::config
