#include "engine/ui/editor_panels/property_writeback.h"

#include "engine/core/error/error_code.h"
#include "engine/core/reflection/type_registry.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/scene_world.h"

#include <fstream>
#include <string>
#include <system_error>

namespace duct::editor {

auto WriteReflectedProperty(const core::PropertyInfo& prop, void* instance, const void* newValue,
                            scene::SceneWorld& sceneWorld, ecs::EntityHandle entity,
                            std::uint64_t componentTypeHash) -> Result<void> {
    if (auto result = prop.SetRawValue(instance, newValue); result.IsErr()) {
        return result;
    }

    // Dirty side effect is semantic, not caller-selected: only Transform edits
    // re-enter the render-domain dirty protocol.
    if (componentTypeHash == scene::Transform::StaticTypeHash()) {
        if (auto result = sceneWorld.MarkTransformDirty(entity); result.IsErr()) {
            return result;
        }
    }

    return Result<void>::Ok();
}

auto WriteBinaryFile(const std::filesystem::path& path, std::span<const std::byte> bytes)
    -> Result<void> {
    if (auto parent = path.parent_path(); !parent.empty()) {
        std::error_code ec;
        std::filesystem::create_directories(parent, ec);
        // create_directories returns false when the directory already exists;
        // only error_code indicates a real failure.
        if (ec) {
            return Result<void>::Err(ErrorCode::InvalidPath,
                                     "WriteBinaryFile mkdir: " + parent.string() + ": " +
                                         ec.message());
        }
    }

    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) {
        return Result<void>::Err(ErrorCode::InvalidPath, "WriteBinaryFile open: " + path.string());
    }

    out.write(reinterpret_cast<const char*>(bytes.data()),
              static_cast<std::streamsize>(bytes.size()));
    out.flush();
    if (!out.good()) {
        return Result<void>::Err(ErrorCode::Unknown, "WriteBinaryFile write: " + path.string());
    }

    out.close();
    if (!out.good()) {
        return Result<void>::Err(ErrorCode::Unknown, "WriteBinaryFile close: " + path.string());
    }

    return Result<void>::Ok();
}

} // namespace duct::editor
