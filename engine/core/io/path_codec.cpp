#include "engine/core/io/path_codec.h"

#include "engine/core/error/error_code.h"

#include <algorithm>
#include <cstdint>
#include <stdexcept>
#include <utility>

namespace duct::io {
namespace {

[[nodiscard]] auto IsValidUtf8(std::string_view text) noexcept -> bool {
    std::size_t offset = 0;
    while (offset < text.size()) {
        const auto first = static_cast<std::uint8_t>(text[offset]);
        if (first <= 0x7FU) {
            ++offset;
            continue;
        }

        std::size_t continuationCount = 0;
        std::uint32_t codePoint = 0;
        std::uint32_t minimumCodePoint = 0;
        if ((first & 0xE0U) == 0xC0U) {
            continuationCount = 1;
            codePoint = first & 0x1FU;
            minimumCodePoint = 0x80U;
        } else if ((first & 0xF0U) == 0xE0U) {
            continuationCount = 2;
            codePoint = first & 0x0FU;
            minimumCodePoint = 0x800U;
        } else if ((first & 0xF8U) == 0xF0U) {
            continuationCount = 3;
            codePoint = first & 0x07U;
            minimumCodePoint = 0x10000U;
        } else {
            return false;
        }

        if (offset + continuationCount >= text.size()) {
            return false;
        }
        for (std::size_t index = 1; index <= continuationCount; ++index) {
            const auto continuation = static_cast<std::uint8_t>(text[offset + index]);
            if ((continuation & 0xC0U) != 0x80U) {
                return false;
            }
            codePoint = (codePoint << 6U) | (continuation & 0x3FU);
        }

        if (codePoint < minimumCodePoint || codePoint > 0x10FFFFU ||
            (codePoint >= 0xD800U && codePoint <= 0xDFFFU)) {
            return false;
        }
        offset += continuationCount + 1;
    }
    return true;
}

[[nodiscard]] auto ToByteString(const std::u8string& text) -> std::string {
    std::string bytes;
    bytes.reserve(text.size());
    for (const char8_t value : text) {
        bytes.push_back(static_cast<char>(value));
    }
    return bytes;
}

[[nodiscard]] auto PathToUtf8Impl(const std::filesystem::path& path, bool generic)
    -> Result<std::string> {
    try {
        const std::u8string encoded = generic ? path.generic_u8string() : path.u8string();
        auto bytes = ToByteString(encoded);
        if (!IsValidUtf8(bytes)) {
            return Result<std::string>::Err(ErrorCode::InvalidPath,
                                            "Native filesystem path is not valid UTF-8",
                                            ErrorSubsystem::IO);
        }
        return Result<std::string>::Ok(std::move(bytes));
    } catch (const std::filesystem::filesystem_error& error) {
        return Result<std::string>::Err(ErrorCode::InvalidPath,
                                        "Failed to encode native filesystem path as UTF-8: " +
                                            std::string(error.what()),
                                        ErrorSubsystem::IO);
    } catch (const std::range_error& error) {
        return Result<std::string>::Err(ErrorCode::InvalidPath,
                                        "Failed to encode native filesystem path as UTF-8: " +
                                            std::string(error.what()),
                                        ErrorSubsystem::IO);
    }
}

} // namespace

auto IsPathContained(const std::filesystem::path& root, const std::filesystem::path& path) -> bool {
    const auto relative = path.lexically_relative(root);
    return !relative.empty() && !relative.is_absolute() &&
           std::ranges::none_of(relative, [](const auto& part) { return part == ".."; });
}

auto IsPathStrictlyContained(const std::filesystem::path& root, const std::filesystem::path& path)
    -> bool {
    const auto relative = path.lexically_relative(root);
    return !relative.empty() && !relative.is_absolute() &&
           std::ranges::none_of(relative,
                                [](const auto& part) { return part == ".." || part == "."; });
}

auto ContainsParentTraversal(const std::filesystem::path& path) -> bool {
    return std::ranges::any_of(path, [](const auto& part) { return part == ".."; });
}

auto PathFromUtf8(std::string_view utf8Path) -> Result<std::filesystem::path> {
    if (!IsValidUtf8(utf8Path)) {
        return Result<std::filesystem::path>::Err(
            ErrorCode::InvalidPath, "Filesystem path text is not valid UTF-8", ErrorSubsystem::IO);
    }

    std::u8string encoded;
    encoded.reserve(utf8Path.size());
    for (const unsigned char value : utf8Path) {
        encoded.push_back(static_cast<char8_t>(value));
    }

    try {
        return Result<std::filesystem::path>::Ok(std::filesystem::path{std::move(encoded)});
    } catch (const std::filesystem::filesystem_error& error) {
        return Result<std::filesystem::path>::Err(ErrorCode::InvalidPath,
                                                  "Failed to decode UTF-8 filesystem path: " +
                                                      std::string(error.what()),
                                                  ErrorSubsystem::IO);
    } catch (const std::range_error& error) {
        return Result<std::filesystem::path>::Err(ErrorCode::InvalidPath,
                                                  "Failed to decode UTF-8 filesystem path: " +
                                                      std::string(error.what()),
                                                  ErrorSubsystem::IO);
    }
}

auto PathToUtf8(const std::filesystem::path& path) -> Result<std::string> {
    return PathToUtf8Impl(path, false);
}

auto PathToGenericUtf8(const std::filesystem::path& path) -> Result<std::string> {
    return PathToUtf8Impl(path, true);
}

} // namespace duct::io
