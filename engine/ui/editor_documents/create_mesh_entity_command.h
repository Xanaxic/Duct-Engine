#pragma once

#include "engine/core/error/result.h"
#include "engine/core/identity/asset_id.h"
#include "engine/core/identity/scene_entity_id.h"
#include "engine/scene/components/transform.h"
#include "engine/ui/editor_framework/editor_command.h"

#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace duct::editor_documents {

struct CreateMeshEntityDesc {
    core::SceneEntityId entityId{};
    std::string name;
    scene::Transform transform{};
    std::optional<core::SceneEntityId> parentId{};
    core::AssetId meshAssetId{};
    std::vector<core::AssetId> materialAssetIds;
};

class CreateMeshEntityCommand final : public editor_framework::ICommand {
  public:
    [[nodiscard]] static auto Create(CreateMeshEntityDesc desc)
        -> Result<std::unique_ptr<CreateMeshEntityCommand>>;

    auto Apply(editor_framework::ICommandContext& ctx) -> Result<void> override;
    auto Revert(editor_framework::ICommandContext& ctx) -> Result<void> override;
    [[nodiscard]] auto Label() const -> std::string_view override;

    [[nodiscard]] auto EntityId() const noexcept -> core::SceneEntityId { return entityId_; }
    [[nodiscard]] auto MeshAssetId() const noexcept -> core::AssetId { return meshAssetId_; }
    [[nodiscard]] auto MaterialAssetIds() const noexcept -> const std::vector<core::AssetId>& {
        return materialAssetIds_;
    }

  private:
    explicit CreateMeshEntityCommand(CreateMeshEntityDesc desc);

    core::SceneEntityId entityId_{};
    std::string name_{};
    std::string label_{};
    scene::Transform transform_{};
    std::optional<core::SceneEntityId> parentId_{};
    core::AssetId meshAssetId_{};
    std::vector<core::AssetId> materialAssetIds_;
};

} // namespace duct::editor_documents
