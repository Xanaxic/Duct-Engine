#include "engine/core/config/config_parse.h"

#include "engine/core/error/error_code.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <sstream>

namespace duct::config::parse {

auto Trim(std::string_view value) -> std::string_view {
    const auto begin = value.find_first_not_of(" \t\r\n");
    if (begin == std::string_view::npos) {
        return {};
    }
    const auto end = value.find_last_not_of(" \t\r\n");
    return value.substr(begin, end - begin + 1);
}

auto StripComment(std::string_view value) -> std::string_view {
    bool inQuote = false;
    for (std::size_t i = 0; i < value.size(); ++i) {
        const char ch = value[i];
        if (inQuote && ch == '\\') {
            ++i;
            continue;
        }
        if (ch == '"') {
            inQuote = !inQuote;
        } else if (ch == '#' && !inQuote) {
            return value.substr(0, i);
        }
    }
    return value;
}

auto MakeParseError(std::size_t lineNumber, std::string_view key, std::string_view value)
    -> std::string {
    return "Invalid value for '" + std::string(key) + "' at line " + std::to_string(lineNumber) +
           ": " + std::string(value);
}

auto ToLowerAscii(std::string value) -> std::string {
    std::transform(value.begin(), value.end(), value.begin(),
                   [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    return value;
}

auto ParseQuotedString(std::string_view value) -> Result<std::string> {
    if (value.size() < 2 || value.front() != '"' || value.back() != '"') {
        return Result<std::string>::Err(ErrorCode::FileCorrupted,
                                        "Expected quoted string: " + std::string(value),
                                        duct::ErrorSubsystem::Core);
    }

    const auto hexValue = [](char ch) -> int {
        if (ch >= '0' && ch <= '9') {
            return ch - '0';
        }
        if (ch >= 'a' && ch <= 'f') {
            return 10 + (ch - 'a');
        }
        if (ch >= 'A' && ch <= 'F') {
            return 10 + (ch - 'A');
        }
        return -1;
    };

    std::string parsed;
    parsed.reserve(value.size() - 2);
    const std::size_t end = value.size() - 1;
    for (std::size_t i = 1; i < end; ++i) {
        const char ch = value[i];
        if (ch == '"') {
            return Result<std::string>::Err(ErrorCode::FileCorrupted,
                                            "Unexpected quote inside quoted string: " +
                                                std::string(value),
                                            duct::ErrorSubsystem::Core);
        }
        if (ch != '\\') {
            if (static_cast<unsigned char>(ch) < 0x20U) {
                return Result<std::string>::Err(ErrorCode::FileCorrupted,
                                                "Unescaped control character in quoted string",
                                                duct::ErrorSubsystem::Core);
            }
            parsed.push_back(ch);
            continue;
        }

        if (++i >= end) {
            return Result<std::string>::Err(
                ErrorCode::FileCorrupted, "Trailing escape in quoted string: " + std::string(value),
                duct::ErrorSubsystem::Core);
        }
        const char escaped = value[i];
        switch (escaped) {
        case '"':
            parsed.push_back('"');
            break;
        case '\\':
            parsed.push_back('\\');
            break;
        case 'n':
            parsed.push_back('\n');
            break;
        case 'r':
            parsed.push_back('\r');
            break;
        case 't':
            parsed.push_back('\t');
            break;
        case 'u': {
            if (i + 4 >= end || value[i + 1] != '0' || value[i + 2] != '0') {
                return Result<std::string>::Err(ErrorCode::FileCorrupted,
                                                "Expected \\u00XX escape in quoted string: " +
                                                    std::string(value),
                                                duct::ErrorSubsystem::Core);
            }
            const int hi = hexValue(value[i + 3]);
            const int lo = hexValue(value[i + 4]);
            if (hi < 0 || lo < 0) {
                return Result<std::string>::Err(ErrorCode::FileCorrupted,
                                                "Invalid hex escape in quoted string: " +
                                                    std::string(value),
                                                duct::ErrorSubsystem::Core);
            }
            parsed.push_back(static_cast<char>(static_cast<std::uint8_t>((hi << 4) | lo)));
            i += 4;
            break;
        }
        default:
            return Result<std::string>::Err(ErrorCode::FileCorrupted,
                                            "Unknown escape in quoted string: \\" +
                                                std::string(1, escaped),
                                            duct::ErrorSubsystem::Core);
        }
    }
    return Result<std::string>::Ok(std::move(parsed));
}

auto ParsePositiveInt(std::string_view value) -> Result<int> {
    int parsed = 0;
    const char* begin = value.data();
    const char* end = value.data() + value.size();
    const auto [ptr, ec] = std::from_chars(begin, end, parsed);
    if (ec != std::errc{} || ptr != end || parsed <= 0) {
        return Result<int>::Err(ErrorCode::FileCorrupted,
                                "Expected positive integer: " + std::string(value),
                                duct::ErrorSubsystem::Core);
    }
    return Result<int>::Ok(parsed);
}

auto ParseBool(std::string_view value) -> Result<bool> {
    if (value == "true") {
        return Result<bool>::Ok(true);
    }
    if (value == "false") {
        return Result<bool>::Ok(false);
    }
    return Result<bool>::Err(ErrorCode::FileCorrupted, "Expected boolean: " + std::string(value),
                             duct::ErrorSubsystem::Core);
}

auto ParseFloat(std::string_view value) -> Result<float> {
    // Use stringstream rather than std::from_chars<float>: float charconv is not
    // available on all toolchains this project targets (same reason ParseFloat4
    // below uses stringstream). Reject trailing garbage and non-finite values.
    std::stringstream stream{std::string(value)};
    float parsed = 0.0F;
    stream >> parsed;
    if (stream.fail()) {
        return Result<float>::Err(ErrorCode::FileCorrupted, "Expected float: " + std::string(value),
                                  duct::ErrorSubsystem::Core);
    }
    stream >> std::ws;
    if (!stream.eof()) {
        return Result<float>::Err(ErrorCode::FileCorrupted,
                                  "Unexpected trailing characters in float: " + std::string(value),
                                  duct::ErrorSubsystem::Core);
    }
    if (!std::isfinite(parsed)) {
        return Result<float>::Err(ErrorCode::FileCorrupted,
                                  "Float must be finite: " + std::string(value),
                                  duct::ErrorSubsystem::Core);
    }
    return Result<float>::Ok(parsed);
}

auto ParseFloat4(std::string_view value) -> Result<duct::math::float4> {
    std::stringstream stream{std::string(value)};
    float x = 0.0F;
    float y = 0.0F;
    float z = 0.0F;
    float w = 0.0F;
    char open = 0;
    char c1 = 0;
    char c2 = 0;
    char c3 = 0;
    char close = 0;
    if (stream >> open >> x >> c1 >> y >> c2 >> z >> c3 >> w >> close && open == '[' && c1 == ',' &&
        c2 == ',' && c3 == ',' && close == ']') {
        stream >> std::ws;
        if (stream.eof()) {
            return Result<duct::math::float4>::Ok({x, y, z, w});
        }
    }
    return Result<duct::math::float4>::Err(ErrorCode::FileCorrupted,
                                           "Expected float4 array: " + std::string(value),
                                           duct::ErrorSubsystem::Core);
}

} // namespace duct::config::parse
