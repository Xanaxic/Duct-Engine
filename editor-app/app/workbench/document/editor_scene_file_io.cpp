#include "editor_scene_file_io.h"

#include "engine/core/io/atomic_file.h"

#include "engine/core/error/error_code.h"

#include <cstdint>
#include <fstream>
#include <limits>
#include <string>
#include <vector>

namespace duct::editor {

auto WriteBinaryFileAtomic(const std::filesystem::path& path, std::span<const std::byte> bytes)
    -> Result<void> {
    return io::WriteBinaryFileAtomic(path, bytes, "WriteBinaryFileAtomic");
}

auto ReadBinaryFile(const std::filesystem::path& path, std::size_t maxBytes)
    -> Result<std::vector<std::byte>> {
    if (path.empty()) {
        return Result<std::vector<std::byte>>::Err(ErrorCode::InvalidPath,
                                                   "ReadBinaryFile requires a non-empty path",
                                                   duct::ErrorSubsystem::Editor);
    }

    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) {
        return Result<std::vector<std::byte>>::Err(ErrorCode::PermissionDenied,
                                                   "ReadBinaryFile open failed: " + path.string(),
                                                   duct::ErrorSubsystem::Editor);
    }

    const auto end = file.tellg();
    if (end < std::ifstream::pos_type{0}) {
        return Result<std::vector<std::byte>>::Err(ErrorCode::PlatformFailure,
                                                   "ReadBinaryFile size failed: " + path.string(),
                                                   duct::ErrorSubsystem::Editor);
    }
    if (end > std::ifstream::pos_type{std::numeric_limits<std::streamsize>::max()}) {
        return Result<std::vector<std::byte>>::Err(
            ErrorCode::InvalidData, "ReadBinaryFile file is too large: " + path.string(),
            duct::ErrorSubsystem::Editor);
    }

    if (static_cast<std::uintmax_t>(end) > maxBytes) {
        return Result<std::vector<std::byte>>::Err(
            ErrorCode::InvalidData,
            "ReadBinaryFile exceeds byte limit: " + path.string() + ", limit " +
                std::to_string(maxBytes) + ", actual " +
                std::to_string(static_cast<std::uintmax_t>(end)),
            duct::ErrorSubsystem::Editor);
    }
    std::vector<std::byte> bytes(static_cast<std::size_t>(end));
    file.seekg(0, std::ios::beg);
    if (!bytes.empty()) {
        file.read(reinterpret_cast<char*>(bytes.data()),
                  static_cast<std::streamsize>(bytes.size()));
    }
    if (!file) {
        return Result<std::vector<std::byte>>::Err(ErrorCode::PlatformFailure,
                                                   "ReadBinaryFile read failed: " + path.string(),
                                                   duct::ErrorSubsystem::Editor);
    }

    return Result<std::vector<std::byte>>::Ok(std::move(bytes));
}

} // namespace duct::editor
