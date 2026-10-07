#include "engine/ui/editor_documents/instantiate_subtree_command.h"

#include "engine/core/error/result_macros.h"
#include "engine/ecs/world.h"
#include "engine/scene/components/name_tag.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/systems/compute_world_transforms.h"
#include "engine/scene/transform_utils.h"
#include "engine/ui/editor_documents/scene_command_support_internal.h"
#include "engine/ui/editor_documents/scene_entity_selection.h"
#include "engine/ui/editor_framework/editor_composite_command.h"

#include <algorithm>
#include <unordered_set>
#include <utility>

namespace duct::editor_documents {
namespace {

using UsedNames = std::unordered_set<std::string>;

auto CollectNames(const scene::World& world) -> UsedNames {
    UsedNames names;
    world.GetWorld().ForEachEntityWith<const scene::Name>(
        [&](ecs::EntityHandle, const scene::Name& name) { names.insert(name.value); });
    return names;
}

auto CopyRootName(std::string name, UsedNames& names) -> std::string {
    if (name.empty() || names.insert(name).second) {
        return name;
    }
    constexpr std::size_t kSuffixLength = 4;
    if (name.size() >= kSuffixLength && name[name.size() - kSuffixLength] == '.' &&
        std::ranges::all_of(name.substr(name.size() - 3),
                            [](char c) { return c >= '0' && c <= '9'; })) {
        name.resize(name.size() - kSuffixLength);
    }
    for (std::size_t number = 1;; ++number) {
        auto digits = std::to_string(number);
        constexpr std::size_t kMinimumDigits = 3;
        if (digits.size() < kMinimumDigits) {
            digits.insert(0, kMinimumDigits - digits.size(), '0');
        }
        auto candidate = name + '.' + digits;
        if (names.insert(candidate).second) {
            return candidate;
        }
    }
}

auto CreateIdentities(const scene::World& world,
                      std::span<const scene::SubtreeEntityMetadata> metadata,
                      std::unordered_set<std::string>& assignedTags) -> scene::SubtreeIdentityMap {
    scene::SubtreeIdentityMap ids;
    for (const auto& entity : metadata) {
        const bool retain = entity.tag && !entity.tag->empty() && !world.FindByTag(*entity.tag) &&
                            assignedTags.insert(*entity.tag).second;
        ids.emplace(entity.id,
                    scene::SubtreeEntityIdentity{core::GenerateSceneEntityIdV4(), retain});
    }
    return ids;
}

auto PackCommands(std::string label,
                  std::vector<std::unique_ptr<editor_framework::ICommand>> commands)
    -> Result<std::unique_ptr<editor_framework::ICommand>> {
    if (commands.size() == 1) {
        return Result<std::unique_ptr<editor_framework::ICommand>>::Ok(std::move(commands.front()));
    }
    DUCT_TRY_ASSIGN(auto composite, editor_framework::CompositeCommand::Create(
                                        std::move(label), std::move(commands)));
    return Result<std::unique_ptr<editor_framework::ICommand>>::Ok(std::move(composite));
}

} // namespace

InstantiateSubtreeCommand::InstantiateSubtreeCommand(
    std::shared_ptr<const scene::SubtreeSnapshot> snapshot, scene::SubtreePlacement placement,
    scene::SubtreeIdentityMap ids)
    : snapshot_(std::move(snapshot)), ids_(std::move(ids)), placement_(std::move(placement)) {}

auto InstantiateSubtreeCommand::Ids() const noexcept -> const scene::SubtreeIdentityMap& {
    return ids_;
}

auto InstantiateSubtreeCommand::Apply(editor_framework::ICommandContext& ctx) -> Result<void> {
    DUCT_TRY_ASSIGN(auto* world, detail::ResolveSceneWorld(ctx, "InstantiateSubtreeCommand"));
    return world->RestoreSubtreeWithIds(*snapshot_, ids_, placement_);
}

auto InstantiateSubtreeCommand::Revert(editor_framework::ICommandContext& ctx) -> Result<void> {
    DUCT_TRY_ASSIGN(auto* world, detail::ResolveSceneWorld(ctx, "InstantiateSubtreeCommand"));
    const auto root = world->FindBySceneId(ids_.at(snapshot_->RootId()).id);
    if (!root) {
        return Result<void>::Err(ErrorCode::EntityNotFound, "Instantiated root no longer exists",
                                 ErrorSubsystem::Editor);
    }
    return world->DestroyEntity(*root);
}

auto InstantiateSubtreeCommand::Label() const -> std::string_view {
    return "Instantiate Subtree";
}

auto CaptureSceneClipboard(scene::World& world, std::span<const core::SceneEntityId> selected)
    -> Result<std::vector<ClipboardSubtree>> {
    DUCT_TRY_ASSIGN(auto roots, FilterSelectedRoots(world, selected));
    scene::ComputeWorldTransforms(world.GetWorld()).OnUpdate();
    std::vector<ClipboardSubtree> clipboard;
    for (const auto root : roots) {
        const auto entity = *world.FindBySceneId(root);
        const auto* transform = world.GetWorld().TryGetComponent<scene::LocalToWorld>(entity);
        if (transform == nullptr) {
            return Result<std::vector<ClipboardSubtree>>::Err(ErrorCode::ComponentRequired,
                                                              "Copy requires a world transform",
                                                              ErrorSubsystem::Editor);
        }
        DUCT_TRY_ASSIGN(auto snapshot, world.CaptureSubtree(entity));
        clipboard.push_back({std::make_shared<const scene::SubtreeSnapshot>(std::move(snapshot)),
                             transform->matrix});
    }
    return Result<std::vector<ClipboardSubtree>>::Ok(std::move(clipboard));
}

auto CreateDuplicateEntitiesCommand(scene::World& world,
                                    std::span<const core::SceneEntityId> selected,
                                    std::optional<core::SceneEntityId> primary)
    -> Result<InstantiatedEntities> {
    DUCT_TRY_ASSIGN(auto roots, FilterSelectedRoots(world, selected));
    std::vector<std::unique_ptr<editor_framework::ICommand>> commands;
    auto names = CollectNames(world);
    std::unordered_set<std::string> assignedTags;
    std::vector<core::SceneEntityId> copies(selected.size());
    std::optional<core::SceneEntityId> primaryCopy;
    for (const auto root : roots) {
        const auto entity = *world.FindBySceneId(root);
        DUCT_TRY_ASSIGN(auto snapshot, world.CaptureSubtree(entity));
        scene::SubtreePlacement placement;
        if (const auto parent = world.GetParent(entity)) {
            placement.parentId = world.GetSceneId(*parent);
        }
        const auto metadata = snapshot.EntityMetadata();
        const auto rootMetadata =
            std::ranges::find(metadata, root, &scene::SubtreeEntityMetadata::id);
        placement.rootName = CopyRootName(rootMetadata->name.value_or(""), names);
        auto ids = CreateIdentities(world, metadata, assignedTags);
        auto command = std::make_unique<InstantiateSubtreeCommand>(
            std::make_shared<const scene::SubtreeSnapshot>(std::move(snapshot)),
            std::move(placement), std::move(ids));
        for (std::size_t index = 0; index < selected.size(); ++index) {
            if (const auto mapped = command->Ids().find(selected[index]);
                mapped != command->Ids().end()) {
                copies[index] = mapped->second.id;
                if (primary == selected[index]) {
                    primaryCopy = mapped->second.id;
                }
            }
        }
        commands.push_back(std::move(command));
    }
    if (primaryCopy) {
        std::erase(copies, *primaryCopy);
        copies.push_back(*primaryCopy);
    }
    DUCT_TRY_ASSIGN(auto command, PackCommands("Duplicate Entities", std::move(commands)));
    return Result<InstantiatedEntities>::Ok({std::move(command), std::move(copies)});
}

auto CreatePasteEntitiesCommand(scene::World& world, std::span<const ClipboardSubtree> clipboard,
                                std::optional<math::float3> worldTranslation)
    -> Result<InstantiatedEntities> {
    std::vector<std::unique_ptr<editor_framework::ICommand>> commands;
    auto names = CollectNames(world);
    std::unordered_set<std::string> assignedTags;
    std::vector<core::SceneEntityId> roots;
    for (const auto& subtree : clipboard) {
        auto worldTransform = subtree.worldTransform;
        if (worldTranslation) {
            worldTransform =
                math::float4x4::TRS(*worldTranslation, math::Quat::Identity(), {1, 1, 1}) *
                worldTransform;
        }
        DUCT_TRY_ASSIGN(auto local, scene::DecomposeWorldMatrixToLocal(worldTransform,
                                                                       math::float4x4::Identity()));
        scene::SubtreePlacement placement;
        placement.rootTransform = local;
        const auto metadata = subtree.snapshot->EntityMetadata();
        const auto rootMetadata = std::ranges::find(metadata, subtree.snapshot->RootId(),
                                                    &scene::SubtreeEntityMetadata::id);
        placement.rootName = CopyRootName(rootMetadata->name.value_or(""), names);
        auto command = std::make_unique<InstantiateSubtreeCommand>(
            subtree.snapshot, std::move(placement),
            CreateIdentities(world, metadata, assignedTags));
        roots.push_back(command->Ids().at(subtree.snapshot->RootId()).id);
        commands.push_back(std::move(command));
    }
    DUCT_TRY_ASSIGN(auto command, PackCommands("Paste Entities", std::move(commands)));
    return Result<InstantiatedEntities>::Ok({std::move(command), std::move(roots)});
}

} // namespace duct::editor_documents
