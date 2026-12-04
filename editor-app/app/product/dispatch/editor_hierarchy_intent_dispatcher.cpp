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

auto GroupName(const scene::World& world, const HierarchyGroupId& group)
    -> std::optional<std::string_view> {
    if (const auto* id = std::get_if<scene::SceneLayerId>(&group)) {
        if (const auto* layer = world.FindLayer(*id))
            return layer->name;
    } else if (const auto* setId = std::get_if<scene::SelectionSetId>(&group)) {
        if (const auto* set = world.FindSelectionSet(*setId))
            return set->name;
    }
    return std::nullopt;
}

void BeginGroupRename(HierarchyUiState& state, const scene::World& world, HierarchyGroupId group,
                      std::uint64_t generation) {
    if (group == HierarchyGroupId{scene::kDefaultSceneLayerId})
        return;
    if (const auto name = GroupName(world, group)) {
        state.groupFocus = HierarchyAddress{.kind = HierarchyAddressKind::Group, .group = group};
        state.nameEdit = HierarchyNameEdit{.group = group,
                                           .draft = std::string(*name),
                                           .focusRequested = true,
                                           .documentGeneration = generation};
    }
}

auto Members(const HierarchyProjection& projection, UiKey group)
    -> std::vector<core::SceneEntityId> {
    std::vector<core::SceneEntityId> ids;
    for (const auto& row : projection.Model().rows) {
        if (row.groupKey == group)
            ids.push_back(row.entity);
    }
    return ids;
}

auto ChangeMembership(SceneEditCoordinator& edit, const scene::World& world,
                      const HierarchyGroupId& group,
                      std::span<const core::SceneEntityId> candidates, bool add) -> Result<void> {
    std::vector<core::SceneEntityId> ids;
    if (const auto* layer = std::get_if<scene::SceneLayerId>(&group)) {
        if (!add && layer->IsNull())
            return Result<void>::Ok();
        for (auto id : candidates) {
            if ((world.GetEntityLayer(id) != *layer) == add)
                ids.push_back(id);
        }
        return ids.empty()
                   ? Result<void>::Ok()
                   : edit.AssignEntitiesLayer(ids, add ? *layer : scene::kDefaultSceneLayerId);
    }
    if (const auto* setId = std::get_if<scene::SelectionSetId>(&group)) {
        if (const auto* set = world.FindSelectionSet(*setId)) {
            for (auto id : candidates) {
                const bool present = std::ranges::find(set->members, id) != set->members.end();
                if (present != add)
                    ids.push_back(id);
            }
            if (!ids.empty())
                return add ? edit.AddSelectionSetMembers(*setId, ids)
                           : edit.RemoveSelectionSetMembers(*setId, ids);
        }
    }
    return Result<void>::Ok();
}

void RevealSceneEntity(HierarchyUiState& state, const scene::World& world, core::SceneEntityId id) {
    SelectHierarchyTab(state, hierarchy::Tab::Scene);
    state.filter.clear();
    state.filterMode = hierarchy::FilterMode::All;
    state.collapsedFilterRows.clear();
    state.sceneRootExpanded = true;
    for (auto child = world.FindBySceneId(id); child; child = world.GetParent(*child)) {
        if (auto ancestor = world.GetSceneId(*child); ancestor && *ancestor != id)
            state.collapsedEntities.erase(*ancestor);
    }
    state.revealEntity = id;
}

auto ApplyGroupAction(HierarchyUiState& state, const HierarchyProjection& projection,
                      const hierarchy::GroupActionIntent& intent, SceneEditCoordinator& edit,
                      const scene::World& world) -> Result<void> {
    DUCT_TRY_ASSIGN(const auto address, projection.Resolve(intent.key));
    using Action = hierarchy::GroupAction;
    if (std::holds_alternative<std::monostate>(address.group))
        return Result<void>::Ok();
    if (address.kind == HierarchyAddressKind::Entity) {
        if (intent.action == Action::Reveal) {
            RevealSceneEntity(state, world, address.entity);
        } else if (intent.action == Action::RemoveMember || intent.action == Action::Delete) {
            DUCT_TRY(
                ChangeMembership(edit, world, address.group, std::span{&address.entity, 1}, false));
            state.groupFocus =
                HierarchyAddress{.kind = HierarchyAddressKind::Group, .group = address.group};
        }
        return Result<void>::Ok();
    }
    switch (intent.action) {
    case Action::SelectMembers: {
        auto members = Members(projection, intent.key);
        if (!members.empty())
            return edit.RequestSelection(
                {.source = SelectionSource::Hierarchy, .targets = std::move(members)});
        break;
    }
    case Action::AddSelected:
    case Action::RemoveSelected:
        return ChangeMembership(edit, world, address.group, edit.SelectedSceneIds(),
                                intent.action == Action::AddSelected);
    case Action::Delete:
        if (const auto* layer = std::get_if<scene::SceneLayerId>(&address.group)) {
            if (layer->IsNull())
                break;
            DUCT_TRY(edit.DeleteLayer(*layer));
            state.collapsedLayers.erase(*layer);
        } else {
            const auto set = std::get<scene::SelectionSetId>(address.group);
            DUCT_TRY(edit.DeleteSelectionSet(set));
            state.collapsedSets.erase(set);
        }
        state.groupFocus.reset();
        break;
    default:
        break;
    }
    return Result<void>::Ok();
}
} // namespace

void ReconcileHierarchyRename(HierarchyUiState& state, const scene::World& world,
                              std::uint64_t documentGeneration) {
    if (state.nameEdit &&
        (state.nameEdit->documentGeneration != documentGeneration ||
         (state.nameEdit->entity.IsNull() ? !GroupName(world, state.nameEdit->group)
                                          : !world.FindBySceneId(state.nameEdit->entity)))) {
        state.nameEdit.reset();
    }
}

auto DispatchHierarchyIntents(HierarchyUiState& state, const HierarchyProjection& projection,
                              std::span<const hierarchy::Intent> intents,
                              SceneEditCoordinator& sceneEdit, const scene::World& world,
                              HierarchyCapabilities capabilities) -> Result<void> {
    ReconcileHierarchyRename(state, world, sceneEdit.DocumentGeneration());
    HierarchyUiState next = state;

    for (const hierarchy::Intent& intent : intents) {
        if (const auto* begin = std::get_if<hierarchy::BeginRenameIntent>(&intent)) {
            DUCT_TRY_ASSIGN(auto address, projection.Resolve(begin->key));
            if (address.kind == HierarchyAddressKind::Group) {
                BeginGroupRename(next, world, address.group, sceneEdit.DocumentGeneration());
                continue;
            }
            if (address.kind != HierarchyAddressKind::Entity)
                continue;
            const auto entity = world.FindBySceneId(address.entity);
            if (!entity) {
                continue;
            }
            if (sceneEdit.FindLockSource(address.entity)) {
                sceneEdit.PulseLockSource(address.entity);
                continue;
            }
            next.nameEdit = HierarchyNameEdit{.entity = address.entity,
                                              .group = address.group,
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
                const auto& edit = *next.nameEdit;
                auto renamed = [&]() -> Result<void> {
                    if (!edit.entity.IsNull())
                        return sceneEdit.RenameEntity(edit.entity, edit.draft);
                    if (const auto* layer = std::get_if<scene::SceneLayerId>(&edit.group))
                        return sceneEdit.RenameLayer(*layer, edit.draft);
                    return sceneEdit.RenameSelectionSet(std::get<scene::SelectionSetId>(edit.group),
                                                        edit.draft);
                }();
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
            const bool supported = tab->tab == hierarchy::Tab::Scene ||
                                   (tab->tab == hierarchy::Tab::Layers && capabilities.layers) ||
                                   (tab->tab == hierarchy::Tab::Sets && capabilities.selectionSets);
            if (!supported) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "Hierarchy intent selected an unsupported tab",
                                         ErrorSubsystem::Editor);
            }
            SelectHierarchyTab(next, tab->tab);
            continue;
        }
        if (const auto* focus = std::get_if<hierarchy::FocusRowIntent>(&intent)) {
            DUCT_TRY_ASSIGN(auto address, projection.Resolve(focus->key));
            next.groupFocus = address;
            continue;
        }
        if (std::holds_alternative<hierarchy::NewGroupIntent>(intent)) {
            HierarchyGroupId group;
            if (next.activeTab == hierarchy::Tab::Layers) {
                DUCT_TRY_ASSIGN(auto layer, sceneEdit.CreateLayer());
                group = layer;
            } else if (next.activeTab == hierarchy::Tab::Sets) {
                DUCT_TRY_ASSIGN(auto set, sceneEdit.CreateSelectionSetFromSelection());
                group = set;
            } else {
                continue;
            }
            next.filter.clear();
            next.collapsedFilterRows.clear();
            BeginGroupRename(next, world, group, sceneEdit.DocumentGeneration());
            continue;
        }
        if (const auto* action = std::get_if<hierarchy::GroupActionIntent>(&intent)) {
            DUCT_TRY(ApplyGroupAction(next, projection, *action, sceneEdit, world));
            continue;
        }
        if (const auto* color = std::get_if<hierarchy::SetLayerColorIntent>(&intent)) {
            DUCT_TRY_ASSIGN(auto address, projection.Resolve(color->key));
            if (const auto* layer = std::get_if<scene::SceneLayerId>(&address.group);
                layer && !layer->IsNull() &&
                color->paletteIndex < scene::kDefaultLayerPaletteSrgb.size()) {
                DUCT_TRY(sceneEdit.SetLayerColor(
                    *layer, scene::kDefaultLayerPaletteSrgb[color->paletteIndex]));
            }
            continue;
        }
        if (const auto* order = std::get_if<hierarchy::ReorderGroupIntent>(&intent)) {
            DUCT_TRY_ASSIGN(auto address, projection.Resolve(order->key));
            if (const auto* layer = std::get_if<scene::SceneLayerId>(&address.group);
                address.kind == HierarchyAddressKind::Group &&
                next.activeTab == hierarchy::Tab::Layers && layer && !layer->IsNull()) {
                DUCT_TRY(sceneEdit.MoveGroup(*layer, order->index));
            } else if (const auto* set = std::get_if<scene::SelectionSetId>(&address.group);
                       address.kind == HierarchyAddressKind::Group &&
                       next.activeTab == hierarchy::Tab::Sets && set) {
                DUCT_TRY(sceneEdit.MoveGroup(*set, order->index));
            }
            continue;
        }
        if (const auto* drop = std::get_if<hierarchy::DropGroupMembersIntent>(&intent)) {
            DUCT_TRY_ASSIGN(auto group, projection.Resolve(drop->group));
            std::vector<core::SceneEntityId> sources;
            for (auto key : drop->sources) {
                DUCT_TRY_ASSIGN(auto address, projection.Resolve(key));
                if (address.kind == HierarchyAddressKind::Entity)
                    sources.push_back(address.entity);
            }
            DUCT_TRY(ChangeMembership(sceneEdit, world, group.group, sources, true));
            next.groupFocus = group;
            continue;
        }
        if (const auto* filter = std::get_if<hierarchy::SetFilterIntent>(&intent)) {
            if (next.filter != filter->filter)
                next.collapsedFilterRows.clear();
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
            if (next.filterMode != mode->mode)
                next.collapsedFilterRows.clear();
            next.filterMode = mode->mode;
            next.scrollOffset = 0.0F;
            continue;
        }
        if (const auto* flags = std::get_if<hierarchy::ClearFlagsIntent>(&intent)) {
            if (next.activeTab == hierarchy::Tab::Layers) {
                if (flags->visibility) {
                    DUCT_TRY(sceneEdit.UnhideAllLayers());
                } else {
                    DUCT_TRY(sceneEdit.UnlockAllLayers());
                }
                continue;
            }
            if (flags->visibility) {
                DUCT_TRY(sceneEdit.UnhideAll());
            } else {
                sceneEdit.UnlockAll();
            }
            continue;
        }
        if (const auto* expand = std::get_if<hierarchy::ExpandAllIntent>(&intent)) {
            if (!next.filter.empty() || next.filterMode != hierarchy::FilterMode::All) {
                next.collapsedFilterRows.clear();
                if (!expand->expanded) {
                    for (const auto& row : projection.Model().rows) {
                        if (row.expandable && row.kind != hierarchy::RowKind::SceneRoot) {
                            if (row.group) {
                                DUCT_TRY_ASSIGN(auto address, projection.Resolve(row.key));
                                next.collapsedFilterRows.insert(address);
                            } else {
                                next.collapsedFilterRows.insert(
                                    {.kind = HierarchyAddressKind::Entity, .entity = row.entity});
                            }
                        }
                    }
                }
                continue;
            }
            if (next.activeTab == hierarchy::Tab::Layers) {
                next.collapsedLayers.clear();
                if (!expand->expanded)
                    for (const auto& layer : world.GetLayers())
                        next.collapsedLayers.insert(layer.id);
                continue;
            }
            if (next.activeTab == hierarchy::Tab::Sets) {
                next.collapsedSets.clear();
                if (!expand->expanded)
                    for (const auto& set : world.GetSelectionSets())
                        next.collapsedSets.insert(set.id);
                continue;
            }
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
            if (next.activeTab != hierarchy::Tab::Scene)
                next.groupFocus = address;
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
                        primary == rowAddress.entity && rowAddress.group == address.group) {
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
                        if (rowAddress.group == address.group &&
                            std::ranges::find(request.targets, rowAddress.entity) ==
                                request.targets.end())
                            request.targets.push_back(rowAddress.entity);
                    }
                }
            }
            request.targets.push_back(address.entity);
            DUCT_TRY(sceneEdit.RequestSelection(request));
            continue;
        }
        if (const auto* expanded = std::get_if<hierarchy::SetRowExpandedIntent>(&intent)) {
            const bool filtering =
                !next.filter.empty() || next.filterMode != hierarchy::FilterMode::All;
            const auto update = [&](auto& collapsed, auto id) {
                if (expanded->expanded)
                    collapsed.erase(id);
                else
                    collapsed.insert(id);
            };
            const auto applyExpansion = [&](const HierarchyAddress& target) {
                if (filtering) {
                    update(next.collapsedFilterRows, target);
                    return;
                }
                switch (target.kind) {
                case HierarchyAddressKind::SceneRoot:
                    next.sceneRootExpanded = expanded->expanded;
                    break;
                case HierarchyAddressKind::Entity:
                    update(next.collapsedEntities, target.entity);
                    break;
                case HierarchyAddressKind::Group:
                    if (const auto* layer = std::get_if<scene::SceneLayerId>(&target.group))
                        update(next.collapsedLayers, *layer);
                    else
                        update(next.collapsedSets, std::get<scene::SelectionSetId>(target.group));
                    break;
                }
            };
            applyExpansion(address);
            if (expanded->recursive && address.kind != HierarchyAddressKind::Group) {
                const auto rows = projection.Model().rows;
                const auto base = std::ranges::find(rows, key, &hierarchy::RowModel::key);
                for (auto row = base + 1; row != rows.end() && row->depth > base->depth; ++row) {
                    if (row->expandable)
                        applyExpansion(
                            {.kind = HierarchyAddressKind::Entity, .entity = row->entity});
                }
            }
            continue;
        }
        if (address.kind == HierarchyAddressKind::Group) {
            const auto* visible = std::get_if<hierarchy::SetRowVisibleIntent>(&intent);
            const auto* locked = std::get_if<hierarchy::SetRowLockedIntent>(&intent);
            if (const auto* layerId = std::get_if<scene::SceneLayerId>(&address.group)) {
                if (const auto* layer = world.FindLayer(*layerId))
                    DUCT_TRY(sceneEdit.SetLayerFlags(*layerId,
                                                     visible ? !visible->visible : layer->hidden,
                                                     locked ? locked->locked : layer->locked));
            } else {
                std::vector<core::SceneEntityId> targets;
                for (const auto& row : projection.Model().rows) {
                    if (row.groupKey != key)
                        continue;
                    if ((visible && (visible->visible ? row.locallyHidden : row.visible)) ||
                        (locked &&
                         (locked->locked ? !row.locked : row.locked && !row.inheritedLocked)))
                        targets.push_back(row.entity);
                }
                if (!targets.empty()) {
                    if (visible)
                        DUCT_TRY(sceneEdit.SetEntitiesVisible(targets, visible->visible));
                    else if (locked)
                        DUCT_TRY(sceneEdit.SetEntitiesLocked(targets, locked->locked));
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
