#pragma once
#include "engine/core/identity/asset_id.h"
#include "engine/core/identity/project_id.h"
#include <cstdint>
#include <string_view>
#include <type_traits>
namespace duct::editor {
inline constexpr std::string_view kAssetDragPayloadType = "DUCT_PROJECT_ASSET";
inline constexpr std::string_view kEnvironmentDragPayloadType = "DUCT_ENVIRONMENT_ASSET";
enum class AssetDragKind { Mesh, Environment };
struct AssetDragPayload {
    core::ProjectId projectId;
    std::uint64_t sessionEpoch = 0;
    core::AssetId assetId;
    AssetDragKind kind = AssetDragKind::Mesh;
};
static_assert(std::is_trivially_copyable_v<AssetDragPayload>);
} // namespace duct::editor
