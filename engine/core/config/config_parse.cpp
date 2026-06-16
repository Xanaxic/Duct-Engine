#include "engine/core/config/config_parse.h"

#include "engine/core/error/error_code.h"

#include <algorithm>
#include <charconv>
#include <cctype>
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

auto ParsePositiveInt(std::string_view value) -> Result<int> {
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

auto ParseBool(std::string_view value) -> Result<bool> {
    if (value == "true") {
        return Result<bool>::Ok(true);
    }
    if (value == "false") {
        return Result<bool>::Ok(false);
    }
    return Result<bool>::Err(ErrorCode::FileCorrupted,
                             "Expected boolean: " + std::string(value));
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
    if (stream >> open >> x >> c1 >> y >> c2 >> z >> c3 >> w >> close && open == '[' &&
        c1 == ',' && c2 == ',' && c3 == ',' && close == ']') {
        stream >> std::ws;
        if (stream.eof()) {
            return Result<duct::math::float4>::Ok({x, y, z, w});
        }
    }
    return Result<duct::math::float4>::Err(ErrorCode::FileCorrupted,
                                           "Expected float4 array: " + std::string(value));
}

} // namespace duct::config::parse
