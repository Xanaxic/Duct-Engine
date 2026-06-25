#pragma once

#include "engine/core/error/result.h"
#include "engine/core/math/vec4.h"

#include <cstddef>
#include <string>
#include <string_view>

namespace duct::config::parse {

[[nodiscard]] auto Trim(std::string_view value) -> std::string_view;
[[nodiscard]] auto StripComment(std::string_view value) -> std::string_view;
[[nodiscard]] auto MakeParseError(std::size_t lineNumber, std::string_view key,
                                  std::string_view value) -> std::string;
[[nodiscard]] auto ToLowerAscii(std::string value) -> std::string;
[[nodiscard]] auto ParseQuotedString(std::string_view value) -> Result<std::string>;
[[nodiscard]] auto ParsePositiveInt(std::string_view value) -> Result<int>;
[[nodiscard]] auto ParseBool(std::string_view value) -> Result<bool>;
[[nodiscard]] auto ParseFloat(std::string_view value) -> Result<float>;
[[nodiscard]] auto ParseFloat4(std::string_view value) -> Result<duct::math::float4>;

} // namespace duct::config::parse
