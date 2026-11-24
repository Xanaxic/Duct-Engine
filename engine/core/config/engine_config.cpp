#include "engine/core/config/engine_config.h"

#include "engine/core/config/config_parse.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/io/atomic_file.h"
#include "engine/core/io/path_codec.h"
#include "engine/core/log/log.h"

#include <array>
#include <cmath>
#include <fstream>
#include <limits>
#include <locale>
#include <sstream>
#include <string_view>

namespace duct::config {

namespace {

static const log::Category kLogCat{"EngineConfig", log::Level::Info};

auto AntiAliasingName(AntiAliasingMode mode) -> std::string_view {
    switch (mode) {
    case AntiAliasingMode::Off:
        return "off";
    case AntiAliasingMode::TAA:
        return "taa";
    }
    return {};
}

auto ParseAntiAliasing(std::string_view value) -> Result<AntiAliasingMode> {
    DUCT_TRY_ASSIGN(auto name, parse::ParseQuotedString(value));
    name = parse::ToLowerAscii(std::move(name));
    for (const auto mode : {AntiAliasingMode::Off, AntiAliasingMode::TAA}) {
        if (name == AntiAliasingName(mode))
            return Result<AntiAliasingMode>::Ok(mode);
    }
    return Result<AntiAliasingMode>::Err(
        ErrorCode::FileCorrupted, "Unsupported anti_aliasing mode: " + name, ErrorSubsystem::Core);
}

// Unknown arrays and multiline strings may span physical lines. Their contents cannot
// introduce a section or a managed key, even if they look like configuration.
struct ConfigLines {
    char multilineQuote = '\0';
    unsigned arrays = 0;

    auto Read(std::string_view line) -> std::string_view {
        const bool continuation = multilineQuote != '\0' || arrays != 0;
        char quote = multilineQuote;
        const bool assignment = continuation || line.find('=') != std::string_view::npos;
        for (std::size_t i = 0; i < line.size(); ++i) {
            const char c = line[i];
            if (quote == '"' && c == '\\') {
                ++i;
            } else if (quote != '\0') {
                if (c != quote)
                    continue;
                if (multilineQuote != '\0') {
                    if (i + 2 >= line.size() || line[i + 1] != c || line[i + 2] != c)
                        continue;
                    i += 2;
                    while (i + 1 < line.size() && line[i + 1] == c)
                        ++i;
                    multilineQuote = '\0';
                }
                quote = '\0';
            } else if (c == '#') {
                return continuation ? std::string_view{} : parse::Trim(line.substr(0, i));
            } else if (c == '"' || c == '\'') {
                quote = c;
                if (i + 2 < line.size() && line[i + 1] == c && line[i + 2] == c) {
                    multilineQuote = c;
                    i += 2;
                }
            } else if (assignment && c == '[') {
                ++arrays;
            } else if (assignment && c == ']' && arrays != 0) {
                --arrays;
            }
        }
        return continuation ? std::string_view{} : parse::Trim(line);
    }
};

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

auto ValidateTemporalAntiAliasing(TemporalAntiAliasingConfig config) -> Result<void> {
    const char* error = nullptr;
    if (AntiAliasingName(config.antiAliasing).empty())
        error = "rendering.anti_aliasing must be off or taa";
    else if (!std::isfinite(config.taaSharpness) || config.taaSharpness < 0.F ||
             config.taaSharpness > 1.F)
        error = "rendering.taa_sharpness must be finite and in [0, 1]";
    else if (!std::isfinite(config.textureMipBias) || config.textureMipBias < -1.F ||
             config.textureMipBias > 0.F)
        error = "rendering.texture_mip_bias must be finite and in [-1, 0]";
    if (error != nullptr)
        return Result<void>::Err(ErrorCode::InvalidData, error, ErrorSubsystem::Core);
    return Result<void>::Ok();
}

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
    ConfigLines lines;

    while (std::getline(file, line)) {
        ++lineNumber;
        std::string_view raw = line;
        if (lineNumber == 1 && raw.starts_with("\xef\xbb\xbf"))
            raw.remove_prefix(3);
        line = std::string(lines.Read(raw));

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
            } else if (key == "anti_aliasing" || key == "taa_sharpness" ||
                       key == "texture_mip_bias") {
                const auto context = parse::MakeParseError(lineNumber, key, value);
                if (key == "anti_aliasing") {
                    DUCT_TRY_ASSIGN(config.rendering.antiAliasing, ParseAntiAliasing(value),
                                    context);
                } else {
                    auto& target = key == "taa_sharpness" ? config.rendering.taaSharpness
                                                          : config.rendering.textureMipBias;
                    DUCT_TRY_ASSIGN(target, parse::ParseFloat(value), context);
                }
                auto validation =
                    ValidateTemporalAntiAliasing(config.rendering.TemporalAntiAliasing());
                if (validation.IsErr())
                    return Result<EngineConfig>::Err(ErrorCode::FileCorrupted, context,
                                                     ErrorSubsystem::Core);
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

auto UpdateEngineConfigRenderingAtomic(const std::filesystem::path& filePath,
                                       const RenderingConfig& rendering) -> Result<void> {
    DUCT_TRY(ValidateTemporalAntiAliasing(rendering.TemporalAntiAliasing()));
    if (filePath.empty()) {
        return Result<void>::Err(ErrorCode::InvalidPath, "Config path must not be empty",
                                 ErrorSubsystem::Core);
    }
    std::string_view backend;
    switch (rendering.backend) {
    case RenderingBackend::Vulkan:
        backend = "vulkan";
        break;
    case RenderingBackend::D3D12:
        backend = "d3d12";
        break;
    default:
        return Result<void>::Err(ErrorCode::InvalidData, "Unsupported rendering backend",
                                 ErrorSubsystem::Core);
    }
    const auto vsync = parse::ToLowerAscii(rendering.vsync);
    if (vsync != "off" && vsync != "on" && vsync != "mailbox" && vsync != "adaptive") {
        return Result<void>::Err(ErrorCode::InvalidData, "Unsupported vsync mode",
                                 ErrorSubsystem::Core);
    }
    const auto quoted = [](std::string_view value) { return "\"" + std::string(value) + "\""; };
    const auto decimal = [](float value) {
        std::ostringstream stream;
        stream.imbue(std::locale::classic());
        stream.precision(std::numeric_limits<float>::max_digits10);
        stream << value;
        return std::move(stream).str();
    };
    struct Entry {
        std::string_view key;
        std::string value;
        bool found = false;
    };
    std::array entries{Entry{"backend", quoted(backend)}, Entry{"vsync", quoted(vsync)},
                       Entry{"anti_aliasing", quoted(AntiAliasingName(rendering.antiAliasing))},
                       Entry{"taa_sharpness", decimal(rendering.taaSharpness)},
                       Entry{"texture_mip_bias", decimal(rendering.textureMipBias)}};

    std::error_code filesystemError;
    const bool exists = std::filesystem::exists(filePath, filesystemError);
    if (filesystemError)
        return Result<void>::Err(ErrorCode::PlatformFailure, "Cannot inspect engine config",
                                 ErrorSubsystem::Core);
    std::string source;
    if (exists) {
        std::ifstream file(filePath, std::ios::binary);
        if (!file.is_open())
            return Result<void>::Err(ErrorCode::PlatformFailure,
                                     "Cannot open engine config for update", ErrorSubsystem::Core);
        // Read through the stream so that an I/O error cannot be mistaken for EOF.
        for (std::array<char, 4096> chunk;
             file.read(chunk.data(), chunk.size()) || file.gcount();) {
            source.append(chunk.data(), static_cast<std::size_t>(file.gcount()));
        }
        if (file.bad() || !file.eof())
            return Result<void>::Err(ErrorCode::PlatformFailure,
                                     "Cannot read engine config for update", ErrorSubsystem::Core);
    }
    const auto eol = source.find("\r\n") != std::string::npos ? "\r\n" : "\n";
    std::string updated;
    updated.reserve(source.size() + 128);
    bool inRendering = false;
    bool sawRendering = false;
    const auto appendEntries = [&] {
        for (auto& entry : entries) {
            if (entry.found)
                continue;
            if (!updated.empty() && updated.back() != '\n')
                updated += eol;
            updated += entry.key;
            updated += " = ";
            updated += entry.value;
            updated += eol;
            entry.found = true;
        }
    };
    ConfigLines lines;
    std::string_view body = source;
    for (; !body.empty();) {
        const auto next = body.find('\n');
        const auto size = next == std::string_view::npos ? body.size() : next + 1;
        auto raw = body.substr(0, size);
        body.remove_prefix(size);
        if (updated.empty() && raw.starts_with("\xef\xbb\xbf")) {
            updated.append(raw.substr(0, 3));
            raw.remove_prefix(3);
        }
        const auto line = lines.Read(raw);
        if (line.starts_with('[') && line.ends_with(']')) {
            if (inRendering)
                appendEntries();
            inRendering = parse::Trim(line.substr(1, line.size() - 2)) == "rendering";
            sawRendering |= inRendering;
        } else if (inRendering && !line.empty()) {
            const auto equal = line.find('=');
            if (equal != std::string_view::npos) {
                const auto key = parse::Trim(line.substr(0, equal));
                for (auto& entry : entries) {
                    if (key != entry.key)
                        continue;
                    const auto value = parse::Trim(line.substr(equal + 1));
                    if (lines.multilineQuote != '\0' || lines.arrays != 0)
                        return Result<void>::Err(ErrorCode::FileCorrupted,
                                                 "Managed rendering key spans multiple lines",
                                                 ErrorSubsystem::Core);
                    const auto first = value.empty() ? line.data() + equal + 1 : value.data();
                    const auto offset = static_cast<std::size_t>(first - raw.data());
                    updated.append(raw.substr(0, offset));
                    updated += entry.value;
                    raw.remove_prefix(offset + value.size());
                    entry.found = true;
                    break;
                }
            }
        }
        updated.append(raw);
    }
    if (!sawRendering) {
        if (!updated.empty() && updated.back() != '\n')
            updated += eol;
        updated += "[rendering]";
        updated += eol;
    }
    if (inRendering || !sawRendering)
        appendEntries();
    return io::WriteTextFileAtomic(filePath, updated, "UpdateEngineConfigRenderingAtomic");
}

} // namespace duct::config
