#pragma once
#include "engine/core/identity/asset_id.h"
#include "engine/core/identity/project_id.h"
#include <cstdint>
#include <string_view>
#include <type_traits>
namespace duct::editor {
inline constexpr std::string_view kEditorAssetDragPayloadType = "DUCT_PROJECT_ASSET";
struct EditorAssetDragPayload {
    core::ProjectId projectId;
    std::uint64_t sessionEpoch = 0;
    core::AssetId assetId;
};
static_assert(std::is_trivially_copyable_v<EditorAssetDragPayload>);
} // namespace duct::editor
