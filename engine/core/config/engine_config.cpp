#include "engine/core/config/engine_config.h"
#include "engine/core/log/log.h"

#include <algorithm>
#include <charconv>
#include <cctype>
#include <fstream>
#include <sstream>
#include <string_view>

namespace duct::config {

namespace {

static const log::Category kLogCat{"EngineConfig", log::Level::Info};

/// Strip leading/trailing whitespace.
auto Trim(std::string_view sv) -> std::string_view {
    auto begin = sv.find_first_not_of(" \t\r\n");
    if (begin == std::string_view::npos) return {};
    auto end = sv.find_last_not_of(" \t\r\n");
    return sv.substr(begin, end - begin + 1);
}

/// Strip inline comment (everything after first '#' outside quotes).
auto StripComment(std::string_view sv) -> std::string_view {
    // Phase 0: simple strip - # starts a comment unless inside quotes.
    // This works for the engine config format which has no quoted # characters.
    auto pos = sv.find('#');
    if (pos != std::string_view::npos) return sv.substr(0, pos);
    return sv;
}

auto MakeParseError(std::size_t lineNumber, std::string_view key, std::string_view value)
    -> std::string {
    return "Invalid value for '" + std::string(key) + "' at line " +
           std::to_string(lineNumber) + ": " + std::string(value);
}

auto ToLowerAscii(std::string value) -> std::string {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    return value;
}

auto ParseQuotedString(std::string_view value) -> Result<std::string> {
    if (value.size() < 2 || value.front() != '"' || value.back() != '"') {
        return Result<std::string>::Err(ErrorCode::FileCorrupted,
            "Expected quoted string: " + std::string(value));
    }
    return Result<std::string>::Ok(std::string(value.substr(1, value.size() - 2)));
}

auto ParseInt(std::string_view value) -> Result<int> {
    int parsed = 0;
    const char* begin = value.data();
    const char* end = value.data() + value.size();
    const auto [ptr, ec] = std::from_chars(begin, end, parsed);
    if (ec != std::errc{} || ptr != end || parsed <= 0) {
        return Result<int>::Err(ErrorCode::FileCorrupted,
            "Expected positive integer: " + std::string(value));
    }
    return Result<int>::Ok(parsed);
}

auto ParseFloat4(std::string_view value) -> Result<duct::math::float4> {
    std::stringstream stream{std::string(value)};
    float x = 0, y = 0, z = 0, w = 0;
    char open = 0, c1 = 0, c2 = 0, c3 = 0, close = 0;
    if (stream >> open >> x >> c1 >> y >> c2 >> z >> c3 >> w >> close
        && open == '[' && c1 == ',' && c2 == ',' && c3 == ',' && close == ']') {
        stream >> std::ws;
        if (stream.eof()) {
            return Result<duct::math::float4>::Ok({x, y, z, w});
        }
    }
    return Result<duct::math::float4>::Err(ErrorCode::FileCorrupted,
        "Expected float4 array: " + std::string(value));
}

auto ParseBool(std::string_view value) -> Result<bool> {
    if (value == "true") return Result<bool>::Ok(true);
    if (value == "false") return Result<bool>::Ok(false);
    return Result<bool>::Err(ErrorCode::FileCorrupted,
        "Expected boolean: " + std::string(value));
}

auto ParseVsync(std::string_view value) -> Result<std::string> {
    auto stringResult = ParseQuotedString(value);
    if (stringResult.IsErr()) {
        return stringResult;
    }

    std::string normalized = ToLowerAscii(std::move(stringResult).Unwrap());
    if (normalized == "off" || normalized == "on" || normalized == "mailbox" ||
        normalized == "adaptive") {
        return Result<std::string>::Ok(std::move(normalized));
    }

    return Result<std::string>::Err(ErrorCode::FileCorrupted,
        "Unsupported vsync mode: " + normalized);
}

} // anonymous namespace

auto LoadEngineConfig(const char* filePath) -> Result<EngineConfig> {
    if (filePath == nullptr || std::string_view(filePath).empty()) {
        return Result<EngineConfig>::Err(ErrorCode::InvalidPath,
            "Config path must not be empty");
    }

    std::ifstream file(filePath);
    if (!file.is_open()) {
        DUCT_LOG_WARN(kLogCat, "Failed to open config file: %s - using defaults", filePath);
        return Result<EngineConfig>::Ok(EngineConfig{});
    }

    EngineConfig config;
    std::string line;
    std::string currentSection;
    std::size_t lineNumber = 0;

    while (std::getline(file, line)) {
        ++lineNumber;
        line = std::string(Trim(StripComment(line)));

        if (line.empty()) continue;

        // Section header: [window] or [rendering]
        if (line.front() == '[') {
            if (line.back() != ']' || line.size() <= 2) {
                return Result<EngineConfig>::Err(ErrorCode::FileCorrupted,
                    "Invalid section header at line " + std::to_string(lineNumber) + ": " + line);
            }
            currentSection = std::string(Trim(line.substr(1, line.size() - 2)));
            continue;
        }

        // Key = value
        auto eqPos = line.find('=');
        if (eqPos == std::string::npos) {
            return Result<EngineConfig>::Err(ErrorCode::FileCorrupted,
                "Expected key=value at line " + std::to_string(lineNumber) + ": " + line);
        }

        auto key = std::string(Trim(std::string_view(line).substr(0, eqPos)));
        auto value = std::string(Trim(std::string_view(line).substr(eqPos + 1)));

        if (key.empty() || value.empty()) continue; // skip empty key/value

        // Dispatch by section
        if (currentSection == "window") {
            if (key == "title") {
                auto parsed = ParseQuotedString(value);
                if (parsed.IsErr()) {
                    return Result<EngineConfig>::Err(parsed.GetError(),
                        MakeParseError(lineNumber, key, value));
                }
                config.window.title = std::move(parsed).Unwrap();
            } else if (key == "width") {
                auto parsed = ParseInt(value);
                if (parsed.IsErr()) {
                    return Result<EngineConfig>::Err(parsed.GetError(),
                        MakeParseError(lineNumber, key, value));
                }
                config.window.width = parsed.Unwrap();
            } else if (key == "height") {
                auto parsed = ParseInt(value);
                if (parsed.IsErr()) {
                    return Result<EngineConfig>::Err(parsed.GetError(),
                        MakeParseError(lineNumber, key, value));
                }
                config.window.height = parsed.Unwrap();
            } else if (key == "resizable") {
                auto parsed = ParseBool(value);
                if (parsed.IsErr()) {
                    return Result<EngineConfig>::Err(parsed.GetError(),
                        MakeParseError(lineNumber, key, value));
                }
                config.window.resizable = parsed.Unwrap();
            } else if (key == "high_dpi") {
                auto parsed = ParseBool(value);
                if (parsed.IsErr()) {
                    return Result<EngineConfig>::Err(parsed.GetError(),
                        MakeParseError(lineNumber, key, value));
                }
                config.window.highDpi = parsed.Unwrap();
            } else {
                DUCT_LOG_DEBUG(kLogCat, "Unknown window config key: %s", key.c_str());
            }
        } else if (currentSection == "rendering") {
            if (key == "clear_color") {
                auto parsed = ParseFloat4(value);
                if (parsed.IsErr()) {
                    return Result<EngineConfig>::Err(parsed.GetError(),
                        MakeParseError(lineNumber, key, value));
                }
                config.rendering.clearColor = parsed.Unwrap();
            } else if (key == "validation") {
                auto parsed = ParseBool(value);
                if (parsed.IsErr()) {
                    return Result<EngineConfig>::Err(parsed.GetError(),
                        MakeParseError(lineNumber, key, value));
                }
                config.rendering.validation = parsed.Unwrap();
            } else if (key == "vsync") {
                auto parsed = ParseVsync(value);
                if (parsed.IsErr()) {
                    return Result<EngineConfig>::Err(parsed.GetError(),
                        MakeParseError(lineNumber, key, value));
                }
                config.rendering.vsync = std::move(parsed).Unwrap();
            } else if (key == "mode") {
                auto parsed = ParseQuotedString(value);
                if (parsed.IsErr()) {
                    return Result<EngineConfig>::Err(parsed.GetError(),
                        MakeParseError(lineNumber, key, value));
                }
                std::string mode = ToLowerAscii(std::move(parsed).Unwrap());
                // Keep this whitelist aligned with application render-path factory modes.
                if (mode != "clear" && mode != "triangle" && mode != "textured_quad" &&
                    mode != "scene") {
                    return Result<EngineConfig>::Err(ErrorCode::FileCorrupted,
                        "Invalid rendering mode: " + mode +
                            " (expected 'clear', 'triangle', 'textured_quad', or 'scene')");
                }
                config.rendering.mode = std::move(mode);
            } else if (key == "shader_dir") {
                auto parsed = ParseQuotedString(value);
                if (parsed.IsErr()) {
                    return Result<EngineConfig>::Err(parsed.GetError(),
                        MakeParseError(lineNumber, key, value));
                }
                std::string dir = std::move(parsed).Unwrap();
                if (dir.empty()) {
                    return Result<EngineConfig>::Err(ErrorCode::FileCorrupted,
                        "shader_dir must not be empty");
                }
                config.rendering.shaderDir = std::move(dir);
            } else {
                DUCT_LOG_DEBUG(kLogCat, "Unknown rendering config key: %s", key.c_str());
            }
        } else if (currentSection == "simulation") {
            if (key == "tick_rate") {
                auto parsed = ParseInt(value);
                if (parsed.IsErr()) {
                    return Result<EngineConfig>::Err(parsed.GetError(),
                        MakeParseError(lineNumber, key, value));
                }
                const int tickRate = parsed.Unwrap();
                if (tickRate < kMinSimulationTickRate || tickRate > kMaxSimulationTickRate) {
                    return Result<EngineConfig>::Err(
                        ErrorCode::FileCorrupted,
                        "simulation.tick_rate must be between " +
                            std::to_string(kMinSimulationTickRate) + " and " +
                            std::to_string(kMaxSimulationTickRate));
                }
                config.simulation.tickRate = tickRate;
            } else {
                DUCT_LOG_DEBUG(kLogCat, "Unknown simulation config key: %s", key.c_str());
            }
        } else {
            DUCT_LOG_DEBUG(kLogCat, "Unknown config section: [%s]", currentSection.c_str());
        }
    }

    return Result<EngineConfig>::Ok(std::move(config));
}

} // namespace duct::config
