#include "editor_scene_file_io.h"

#include "engine/core/io/atomic_file.h"

namespace duct::editor {

auto WriteBinaryFileAtomic(const std::filesystem::path& path, std::span<const std::byte> bytes)
    -> Result<void> {
    return io::WriteBinaryFileAtomic(path, bytes, "WriteBinaryFileAtomic");
}

} // namespace duct::editor
