#include "editor-app/app/product/dispatch/editor_hierarchy_intent_dispatcher.h"

#include "editor-app/app/product/interaction/editor_scene_edit_coordinator.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/log/log.h"
#include "engine/scene/scene_world.h"

#include <algorithm>
#include <cmath>
#include <optional>

namespace duct::editor {

namespace {
constexpr log::Category kLogCategory{"HierarchyRename"};
} // namespace

void ReconcileHierarchyRename(HierarchyUiState& state, const scene::World& world,
                              std::uint64_t documentGeneration) {
    if (state.nameEdit && (state.nameEdit->documentGeneration != documentGeneration ||
                           !world.FindBySceneId(state.nameEdit->entity))) {
        state.nameEdit.reset();
    }
}

auto DispatchHierarchyIntents(HierarchyUiState& state, const HierarchyProjection& projection,
                              std::span<const hierarchy::Intent> intents,
                              SceneEditCoordinator& sceneEdit, const scene::World& world,
                              HierarchyCapabilities capabilities) -> Result<void> {
    ReconcileHierarchyRename(state, world, sceneEdit.DocumentGeneration());
    HierarchyUiState next = state;
    if (capabilities.layers || capabilities.selectionSets) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Hierarchy dispatcher received an unimplemented product capability",
            ErrorSubsystem::Editor);
    }

    for (const hierarchy::Intent& intent : intents) {
        if (const auto* begin = std::get_if<hierarchy::BeginRenameIntent>(&intent)) {
            DUCT_TRY_ASSIGN(auto address, projection.Resolve(begin->key));
            if (address.kind != HierarchyAddressKind::Entity) {
                continue;
            }
            const auto entity = world.FindBySceneId(address.entity);
            if (!entity) {
                continue;
            }
            if (sceneEdit.FindLockSource(address.entity)) {
                sceneEdit.PulseLockSource(address.entity);
                continue;
            }
            next.nameEdit = HierarchyNameEdit{.entity = address.entity,
                                              .draft = world.GetName(*entity),
                                              .focusRequested = true,
                                              .documentGeneration = sceneEdit.DocumentGeneration()};
            next.sceneRootExpanded = true;
            for (auto parent = world.GetParent(*entity); parent;
                 parent = world.GetParent(*parent)) {
                if (const auto id = world.GetSceneId(*parent)) {
                    next.collapsedEntities.erase(*id);
                }
            }
            continue;
        }
        if (const auto* draft = std::get_if<hierarchy::SetRenameDraftIntent>(&intent)) {
            if (next.nameEdit) {
                next.nameEdit->draft = draft->name;
            }
            continue;
        }
        if (std::holds_alternative<hierarchy::CancelRenameIntent>(intent)) {
            next.nameEdit.reset();
            continue;
        }
        if (std::holds_alternative<hierarchy::CommitRenameIntent>(intent)) {
            if (next.nameEdit) {
                auto renamed = sceneEdit.RenameEntity(next.nameEdit->entity, next.nameEdit->draft);
                if (renamed.IsErr()) {
                    DUCT_LOG_ERROR_OBJECT(kLogCategory, renamed.GetError());
                    next.nameEdit->focusRequested = true;
                } else {
                    next.nameEdit.reset();
                }
            }
            continue;
        }
        if (const auto* context = std::get_if<hierarchy::OpenRowContextMenuIntent>(&intent)) {
            DUCT_TRY_ASSIGN(auto address, projection.Resolve(context->key));
            if (address.kind != HierarchyAddressKind::Entity) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "Hierarchy scene root has no object context menu",
                                         ErrorSubsystem::Editor);
            }
            DUCT_TRY(sceneEdit.RequestSelection(
                {.source = SelectionSource::Hierarchy,
                 .mode = std::ranges::any_of(projection.Model().rows,
                                             [&](const auto& row) {
                                                 return row.key == context->key && row.selected;
                                             })
                             ? SelectionMode::Extend
                             : SelectionMode::Replace,
                 .targets = {address.entity}}));
            continue;
        }
        if (std::holds_alternative<hierarchy::OpenEmptyContextMenuIntent>(intent)) {
            continue;
        }
        if (const auto* tab = std::get_if<hierarchy::SelectTabIntent>(&intent)) {
            const bool supported = tab->tab == hierarchy::Tab::Scene;
            if (!supported) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "Hierarchy intent selected an unsupported tab",
                                         ErrorSubsystem::Editor);
            }
            next.activeTab = tab->tab;
            continue;
        }
        if (const auto* filter = std::get_if<hierarchy::SetFilterIntent>(&intent)) {
            next.filter = filter->filter;
            continue;
        }
        if (const auto* scroll = std::get_if<hierarchy::SetScrollIntent>(&intent)) {
            if (!std::isfinite(scroll->offset) || scroll->offset < 0.0F) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "Hierarchy scroll intent is invalid",
                                         ErrorSubsystem::Editor);
            }
            next.scrollOffset = scroll->offset;
            continue;
        }

        if (const auto* sort = std::get_if<hierarchy::SetSortIntent>(&intent)) {
            next.sort = sort->sort;
            continue;
        }
        if (const auto* mode = std::get_if<hierarchy::SetFilterModeIntent>(&intent)) {
            next.filterMode = mode->mode;
            next.scrollOffset = 0.0F;
            continue;
        }
        if (const auto* flags = std::get_if<hierarchy::ClearFlagsIntent>(&intent)) {
            if (flags->visibility) {
                DUCT_TRY(sceneEdit.UnhideAll());
            } else {
                sceneEdit.UnlockAll();
            }
            continue;
        }
        if (const auto* expand = std::get_if<hierarchy::ExpandAllIntent>(&intent)) {
            next.sceneRootExpanded = true;
            next.collapsedEntities.clear();
            if (!expand->expanded) {
                for (const auto& row : projection.Model().rows) {
                    if (row.expandable && !row.entity.IsNull())
                        next.collapsedEntities.insert(row.entity);
                }
            }
            continue;
        }
        if (std::holds_alternative<hierarchy::DeselectAllIntent>(intent)) {
            DUCT_TRY(sceneEdit.DeselectAll());
            continue;
        }
        if (std::holds_alternative<hierarchy::FrameRowIntent>(intent)) {
            continue; // The product commit invokes the existing view command after selection.
        }
        if (const auto* pulse = std::get_if<hierarchy::PulseLockSourceIntent>(&intent)) {
            DUCT_TRY_ASSIGN(auto address, projection.Resolve(pulse->key));
            sceneEdit.PulseLockSource(address.entity);
            continue;
        }
        if (const auto* move = std::get_if<hierarchy::MoveRowsIntent>(&intent)) {
            std::vector<core::SceneEntityId> ids;
            ids.reserve(move->sources.size());
            for (auto key : move->sources) {
                DUCT_TRY_ASSIGN(auto address, projection.Resolve(key));
                ids.push_back(address.entity);
            }
            DUCT_TRY_ASSIGN(auto parent, projection.Resolve(move->parent));
            DUCT_TRY(sceneEdit.MoveHierarchyEntities(ids,
                                                     parent.kind == HierarchyAddressKind::Entity
                                                         ? std::optional{parent.entity}
                                                         : std::nullopt,
                                                     move->index));
            continue;
        }

        UiKey key{};
        if (const auto* selected = std::get_if<hierarchy::SelectRowIntent>(&intent)) {
            key = selected->key;
        } else if (const auto* expanded = std::get_if<hierarchy::SetRowExpandedIntent>(&intent)) {
            key = expanded->key;
        } else if (const auto* visible = std::get_if<hierarchy::SetRowVisibleIntent>(&intent)) {
            if (!capabilities.visibility) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "Hierarchy visibility has no product backend",
                                         ErrorSubsystem::Editor);
            }
            key = visible->key;
        } else if (const auto* locked = std::get_if<hierarchy::SetRowLockedIntent>(&intent)) {
            if (!capabilities.locking) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "Hierarchy locking has no product backend",
                                         ErrorSubsystem::Editor);
            }
            key = locked->key;
        }

        DUCT_TRY_ASSIGN(const HierarchyAddress address, projection.Resolve(key));
        if (const auto* selected = std::get_if<hierarchy::SelectRowIntent>(&intent)) {
            if (address.kind != HierarchyAddressKind::Entity) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "Hierarchy scene root is not selectable",
                                         ErrorSubsystem::Editor);
            }
            SelectionRequest request{
                .source = SelectionSource::Hierarchy,
                .mode = SelectionModeFromModifiers(selected->ctrl, selected->shift),
            };
            if (request.mode == SelectionMode::Extend) {
                DUCT_TRY_ASSIGN(auto visible, hierarchy::ProjectRows(projection.Model()));
                const auto primary = sceneEdit.PrimarySceneEntity();
                std::optional<std::size_t> anchor;
                std::optional<std::size_t> clicked;
                for (std::size_t position = 0; position < visible.size(); ++position) {
                    const auto& row = projection.Model().rows[visible[position]];
                    DUCT_TRY_ASSIGN(auto rowAddress, projection.Resolve(row.key));
                    if (rowAddress.kind == HierarchyAddressKind::Entity &&
                        primary == rowAddress.entity) {
                        anchor = position;
                    }
                    if (row.key == selected->key) {
                        clicked = position;
                    }
                }
                if (anchor.has_value() && clicked.has_value()) {
                    for (std::size_t position = std::min(*anchor, *clicked);
                         position <= std::max(*anchor, *clicked); ++position) {
                        const auto& row = projection.Model().rows[visible[position]];
                        if (!row.selectable || row.key == selected->key) {
                            continue;
                        }
                        DUCT_TRY_ASSIGN(auto rowAddress, projection.Resolve(row.key));
                        request.targets.push_back(rowAddress.entity);
                    }
                }
            }
            request.targets.push_back(address.entity);
            DUCT_TRY(sceneEdit.RequestSelection(request));
            continue;
        }
        if (const auto* expanded = std::get_if<hierarchy::SetRowExpandedIntent>(&intent)) {
            if (address.kind == HierarchyAddressKind::SceneRoot) {
                next.sceneRootExpanded = expanded->expanded;
            } else if (expanded->expanded) {
                next.collapsedEntities.erase(address.entity);
            } else {
                next.collapsedEntities.insert(address.entity);
            }
            if (expanded->recursive) {
                const auto rows = projection.Model().rows;
                const auto base = std::ranges::find(rows, key, &hierarchy::RowModel::key);
                for (auto row = base + 1; row != rows.end() && row->depth > base->depth; ++row) {
                    if (!row->expandable)
                        continue;
                    if (expanded->expanded)
                        next.collapsedEntities.erase(row->entity);
                    else
                        next.collapsedEntities.insert(row->entity);
                }
            }
            continue;
        }
        if (address.kind != HierarchyAddressKind::Entity) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Hierarchy scene root has no visibility or lock action",
                                     ErrorSubsystem::Editor);
        }
        if (const auto* visible = std::get_if<hierarchy::SetRowVisibleIntent>(&intent)) {
            if (visible->recursive) {
                std::vector<core::SceneEntityId> ids{address.entity};
                const auto rows = projection.Model().rows;
                const auto base = std::ranges::find(rows, key, &hierarchy::RowModel::key);
                for (auto row = base + 1; row != rows.end() && row->depth > base->depth; ++row) {
                    ids.push_back(row->entity);
                }
                DUCT_TRY(sceneEdit.SetEntitiesVisible(ids, visible->visible));
            } else {
                DUCT_TRY(sceneEdit.SetEntityVisible(address.entity, visible->visible));
            }
        } else if (const auto* locked = std::get_if<hierarchy::SetRowLockedIntent>(&intent)) {
            const auto source = sceneEdit.FindLockSource(address.entity);
            if (!source || *source == SceneLockSource{address.entity}) {
                DUCT_TRY(sceneEdit.SetEntityLocked(address.entity, locked->locked));
            }
        }
    }

    DUCT_TRY(ValidateHierarchyUiState(next));
    state = std::move(next);
    return Result<void>::Ok();
}

} // namespace duct::editor
