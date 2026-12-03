#include "editor_command_menus.h"

#include "engine/core/error/result_macros.h"
#include "engine/ui/editor_framework/editor_builtin_actions.h"

#include <utility>

namespace duct::editor {
namespace {

using Description = CommandMenuDescription;

constexpr Description kSeparator{};
constexpr Description kFileItems[]{
    {"New Scene", "duct.command.file.new_scene", true},
    {"Open Scene…", "duct.command.file.open_scene"},
    {"Open Recent", {}, true},
    kSeparator,
    {"Save", "duct.command.file.save"},
    {"Save As…", "duct.command.file.save_as"},
    {"Save All", "duct.command.file.save_all", true},
    kSeparator,
    {.label = "Import Asset…", .slot = CommandMenuSlot::ImportAsset},
    {"Export Selection…", "duct.command.file.export_selection", true},
    kSeparator,
    {.label = "Project Settings…", .slot = CommandMenuSlot::ProjectSettings},
    {"Close Project", "duct.command.file.close_project", true},
    {"Exit", "duct.command.file.exit", true},
};
constexpr Description kSelectionTypes[]{
    {"Mesh", "duct.command.edit.select_type.mesh", true},
    {"Light", "duct.command.edit.select_type.light", true},
    {"Camera", "duct.command.edit.select_type.camera", true},
    {"Empty", "duct.command.edit.select_type.empty", true},
};
constexpr Description kSelectionRelations[]{
    {"Same Mesh", "duct.command.edit.select_related.mesh", true},
    {"Same Material", "duct.command.edit.select_related.material", true},
    {"Children", "duct.command.edit.select_related.children", true},
    {"Parent", "duct.command.edit.select_related.parent", true},
};
constexpr Description kCut{"Cut", "duct.command.edit.cut"};
constexpr Description kCopy{"Copy", "duct.command.edit.copy"};
constexpr Description kPaste{"Paste", "duct.command.edit.paste"};
constexpr Description kViewportPaste{.label = "Paste", .slot = CommandMenuSlot::Paste};
constexpr Description kDuplicate{"Duplicate", "duct.command.edit.duplicate"};
constexpr Description kDelete{"Delete", "duct.command.edit.delete"};
constexpr Description kRename{.label = "Rename", .slot = CommandMenuSlot::RenameEntity};
constexpr Description kSelectAll{"Select All", "duct.command.edit.select_all"};
constexpr Description kEditItems[]{
    {"Undo", "duct.command.edit.undo"},
    {"Redo", "duct.command.edit.redo"},
    {"Undo History…", "duct.command.edit.undo_history", true},
    kSeparator,
    kCut,
    kCopy,
    kPaste,
    kDuplicate,
    kDelete,
    kRename,
    kSeparator,
    kSelectAll,
    {"Deselect All", "duct.command.edit.deselect_all"},
    {"Invert Selection", "duct.command.edit.invert_selection"},
    {"Select All of Type", {}, true, kSelectionTypes},
    {"Select Related", {}, true, kSelectionRelations},
    kSeparator,
    {"Find…", "duct.command.edit.find", true},
    {"Command Palette…", "duct.command.edit.command_palette", true},
    kSeparator,
    {.label = "Preferences…", .slot = CommandMenuSlot::Preferences},
    {"Keyboard Shortcuts…", "duct.command.edit.keyboard_shortcuts", true},
};
constexpr Description kMeshes[]{
    {"Box", "duct.command.create.mesh.box"},
    {"Sphere", "duct.command.create.mesh.sphere", true},
    {"Cylinder", "duct.command.create.mesh.cylinder", true},
    {"Plane", "duct.command.create.mesh.plane", true},
    {"Capsule", "duct.command.create.mesh.capsule", true},
};
constexpr Description kLights[]{
    {"Directional", "duct.command.create.light.directional"},
    {.label = "Point",
     .stableName = "duct.command.create.light.point",
     .viewportSlot = CommandMenuSlot::PlacePointLight},
    {.label = "Spot",
     .stableName = "duct.command.create.light.spot",
     .viewportSlot = CommandMenuSlot::PlaceSpotLight},
    {.label = "Rectangle",
     .stableName = "duct.command.create.light.rectangle",
     .viewportSlot = CommandMenuSlot::PlaceRectangleLight},
};
constexpr Description kEnvironment[]{
    {"Environment", "duct.command.create.environment.environment"},
    {"Ocean", "duct.command.create.environment.ocean"},
    {"Reflection Probe", "duct.command.create.environment.reflection_probe"},
    {"Irradiance Volume", "duct.command.create.environment.irradiance_volume"},
};
constexpr Description kCreateItems[]{
    {"Empty Entity", "duct.command.create.empty"},
    {"Empty Child", "duct.command.create.empty_child"},
    kSeparator,
    {"Mesh", {}, false, kMeshes},
    {"Light", {}, false, kLights},
    {"Camera", "duct.command.create.camera", true},
    kSeparator,
    {"Environment", {}, false, kEnvironment},
    {"Audio Source", "duct.command.create.audio_source", true},
    {"Prefab Instance…", "duct.command.create.prefab_instance", true},
};
constexpr Description kTransformItems[]{
    {"Reset Position", "duct.command.object.reset_position"},
    {"Reset Rotation", "duct.command.object.reset_rotation"},
    {"Reset Scale", "duct.command.object.reset_scale"},
    {"To Floor", "duct.command.object.to_floor", true},
    {"Flip X", "duct.command.object.flip_x", true},
    {"Flip Y", "duct.command.object.flip_y", true},
    {"Flip Z", "duct.command.object.flip_z", true},
};
constexpr Description kAlignMin[]{
    {"X", "duct.command.object.align_min.x", true},
    {"Y", "duct.command.object.align_min.y", true},
    {"Z", "duct.command.object.align_min.z", true},
};
constexpr Description kAlignCenter[]{
    {"X", "duct.command.object.align_center.x", true},
    {"Y", "duct.command.object.align_center.y", true},
    {"Z", "duct.command.object.align_center.z", true},
};
constexpr Description kAlignMax[]{
    {"X", "duct.command.object.align_max.x", true},
    {"Y", "duct.command.object.align_max.y", true},
    {"Z", "duct.command.object.align_max.z", true},
};
constexpr Description kDistribute[]{
    {"X", "duct.command.object.distribute.x", true},
    {"Y", "duct.command.object.distribute.y", true},
    {"Z", "duct.command.object.distribute.z", true},
};
constexpr Description kAlignItems[]{
    {"Align Min", {}, true, kAlignMin},
    {"Align Center", {}, true, kAlignCenter},
    {"Align Max", {}, true, kAlignMax},
    {"Distribute", {}, true, kDistribute},
};
constexpr Description kParentItems[]{
    {"Set Parent", "duct.command.object.set_parent"},
    {"Clear Parent", "duct.command.object.clear_parent"},
};
constexpr Description kPivotItems[]{
    {"Edit Pivot", "duct.command.object.edit_pivot", true},
    {"To Center", "duct.command.object.pivot_to_center", true},
    {"To Bottom", "duct.command.object.pivot_to_bottom", true},
};
constexpr Description kTransformGroup{"Transform", {}, false, kTransformItems};
constexpr Description kAlignGroup{"Align", {}, true, kAlignItems};
constexpr Description kParentGroup{"Parent", {}, false, kParentItems};
constexpr Description kPivotGroup{"Pivot", {}, true, kPivotItems};
constexpr Description kCreateGroup{"Create", {}, false, kCreateItems};
constexpr Description kCreateChildItems[]{{"Empty", "duct.command.create.empty_child"}};
constexpr Description kCreateChildGroup{"Create", {}, false, kCreateChildItems};
constexpr Description kHide{"Hide", "duct.command.object.hide"};
constexpr Description kUnhideAll{"Unhide All", "duct.command.object.unhide_all"};
constexpr Description kIsolate{"Isolate", "duct.command.object.isolate"};
constexpr Description kLock{"Lock", "duct.command.object.lock"};
constexpr Description kFrameSelected{"Frame Selected", "duct.command.view.frame_selected"};
constexpr Description kFrameAll{"Frame All", "duct.command.view.frame_all"};
constexpr Description kObjectItems[]{
    kTransformGroup,
    kAlignGroup,
    kSeparator,
    kParentGroup,
    {"Group", "duct.command.object.group", true},
    kSeparator,
    kPivotGroup,
    kSeparator,
    kHide,
    kUnhideAll,
    kIsolate,
    kLock,
    kSeparator,
    {"Add Component", {}, true},
    {"Convert to Prefab", "duct.command.object.convert_to_prefab", true},
};
constexpr Description kToolItems[]{
    {"Select", "duct.command.tool.select"},
    {"Move", "duct.command.tool.translate"},
    {"Rotate", "duct.command.tool.rotate"},
    {"Scale", "duct.command.tool.scale"},
    {"Transform", "duct.command.tool.transform", true},
    {"Create", "duct.command.tool.create"},
};
constexpr Description kSpaceItems[]{
    {"World", "duct.command.view.space.world", true},
    {"Local", "duct.command.view.space.local", true},
};
constexpr Description kPivotPointItems[]{
    {"Median", "duct.command.view.pivot.median", true},
    {"Active", "duct.command.view.pivot.active", true},
    {"Individual", "duct.command.view.pivot.individual", true},
};
constexpr Description kCameraItems[]{
    {"Perspective", "duct.command.view.camera.perspective", true},
    {"Top", "duct.command.view.camera.top", true},
    {"Front", "duct.command.view.camera.front", true},
    {"Right", "duct.command.view.camera.right", true},
    {"Align View to Selection", "duct.command.view.camera.align_selection", true},
};
constexpr Description kShadingItems[]{
    {"Lit", "duct.command.view.shading.lit", true},
    {"Unlit", "duct.command.view.shading.unlit", true},
    {"Wireframe", "duct.command.view.shading.wireframe", true},
};
constexpr Description kShowItems[]{
    {"Grid", "duct.command.view.show.grid"},
    {"Icons", "duct.command.view.show.icons", false},
    {"Reflection Probes", "duct.command.view.show.reflection_probes", false},
    {"Irradiance Volumes", "duct.command.view.show.irradiance_volumes", false},
    {"Volume Bounds", "duct.command.view.show.volume_bounds"},
    {"Bounds", "duct.command.view.show.bounds"},
};
constexpr Description kToolGroup{"Tool", {}, false, kToolItems};
constexpr Description kViewMenuEntries[]{
    kFrameSelected,
    kFrameAll,
    kSeparator,
    kToolGroup,
    kSeparator,
    {"Space", {}, true, kSpaceItems},
    {"Pivot Point", {}, true, kPivotPointItems},
    {"Snap", "duct.command.view.snap", true},
    kSeparator,
    {"Camera", {}, true, kCameraItems},
    {"Shading", {}, true, kShadingItems},
    {"Show", {}, false, kShowItems},
    kSeparator,
    {"Fullscreen Viewport", "duct.command.view.fullscreen", true},
};
constexpr Description kLightingItems[]{
    {"Bake", "duct.command.scene.lighting.bake"},
    {"Bake Lightmaps Only", "duct.command.scene.lighting.bake_lightmaps"},
    {"Rebuild All", "duct.command.scene.lighting.rebuild_all"},
    kSeparator,
    {"Preview", "duct.command.scene.lighting.preview"},
    {"Auto Preview", "duct.command.scene.lighting.auto"},
    kSeparator,
    {"Cancel Bake", "duct.command.scene.lighting.cancel"},
    {"Clear Baked", "duct.command.scene.lighting.clear"},
};
constexpr Description kSceneItems[]{
    {"Scene Settings…", "duct.command.scene.settings", true},
    {"Environment…", "duct.command.scene.environment"},
    {"Lighting", {}, false, kLightingItems},
    kSeparator,
    {"Add Scene…", "duct.command.scene.add", true},
    {"Reload Scene", "duct.command.scene.reload", true},
};
constexpr Description kBuildItems[]{
    {"Build Game", "duct.command.build.game", true},
    {"Build and Run", "duct.command.build.run", true},
    {"Build Settings…", "duct.command.build.settings", true},
    kSeparator,
    {"Cook Content", "duct.command.build.cook", true},
    {"Compile Shaders", "duct.command.build.compile_shaders", true},
    {"Clean Build Cache", "duct.command.build.clean_cache", true},
};
constexpr Description kDebugItems[]{
    {"Play", "duct.command.debug.play", true},
    {"Pause", "duct.command.debug.pause", true},
    {"Step Frame", "duct.command.debug.step_frame", true},
    kSeparator,
    {.label = "Stats Overlay", .slot = CommandMenuSlot::StatsOverlay},
    {.label = "Profiler", .slot = CommandMenuSlot::Profiler},
    {"GPU Capture", "duct.command.debug.gpu_capture", true},
    kSeparator,
    {"Reload Shaders", "duct.command.debug.reload_shaders", true},
    {"Validation Layers", "duct.command.debug.validation", true},
};
constexpr Description kToolsItems[]{
    {"Reimport All Assets", "duct.command.tools.reimport_all", true},
    {"Modeling Studio", "duct.command.tools.modeling_studio", true},
    {"Terrain", "duct.command.tools.terrain", true},
    kSeparator,
    {"Icon Generator", "duct.command.tools.icon_generator", true},
    {"Environment Map Generator", "duct.command.tools.environment_map_generator", true},
};
constexpr Description kWindowItems[]{
    {.label = "Panels", .slot = CommandMenuSlot::Panels},
    {.label = "Utilities", .slot = CommandMenuSlot::Utilities},
    kSeparator,
    {.label = "Reset Workspace Layout", .slot = CommandMenuSlot::ResetWorkspace},
    {"Save Layout…", "duct.command.window.save_layout", true},
    {"Load Layout", {}, true},
};
constexpr Description kHelpItems[]{
    {"Documentation", "duct.command.help.documentation", true},
    {"Keyboard Shortcuts", "duct.command.help.keyboard_shortcuts", true},
    kSeparator,
    {"Open Log Folder", "duct.command.help.open_log_folder", true},
    {"Report Issue…", "duct.command.help.report_issue", true},
    {"About Duct", "duct.command.help.about", true},
};
constexpr Description kMainMenuDescriptions[]{
    {"File", {}, false, kFileItems},
    {"Edit", {}, false, kEditItems},
    kCreateGroup,
    {"Object", {}, false, kObjectItems},
    {"View", {}, false, kViewMenuEntries},
    {"Scene", {}, false, kSceneItems},
    {"Build", {}, false, kBuildItems},
    {"Debug", {}, false, kDebugItems},
    {"Tools", {}, false, kToolsItems},
    {"Window", {}, false, kWindowItems},
    {"Help", {}, false, kHelpItems},
};
constexpr Description kViewportEmpty[]{
    kCreateGroup, kSeparator, kViewportPaste, kSelectAll, kUnhideAll, kSeparator, kFrameAll,
};
constexpr Description kViewportSelected[]{
    kCreateGroup, kSeparator,      kCut,        kCopy,        kViewportPaste, kDuplicate, kRename,
    kSeparator,   kTransformGroup, kAlignGroup, kParentGroup, kPivotGroup,    kSeparator, kHide,
    kIsolate,     kFrameSelected,  kSeparator,  kDelete,
};
constexpr Description kNewSetFromSelection{"New Set from Selection",
                                           "duct.command.hierarchy.new_set"};
constexpr Description kHierarchyRow[]{
    kCreateChildGroup, kSeparator, kCut,       kCopy,          kPaste,
    kDuplicate,        kRename,    kSeparator, kParentGroup,   kNewSetFromSelection,
    kSeparator,        kHide,      kLock,      kFrameSelected, kSeparator,
    kDelete,
};
constexpr Description kHierarchyEmpty[]{kCreateGroup, kPaste, kSelectAll};
constexpr Description kViewportEmptyDescription{"Viewport Empty", {}, false, kViewportEmpty};
constexpr Description kViewportSelectedDescription{
    "Viewport Selected", {}, false, kViewportSelected};
constexpr Description kHierarchyRowDescription{"Hierarchy Row", {}, false, kHierarchyRow};
constexpr Description kHierarchyEmptyDescription{"Hierarchy Empty", {}, false, kHierarchyEmpty};
constexpr const Description* kContextMenus[]{
    &kViewportEmptyDescription,
    &kViewportSelectedDescription,
    &kHierarchyRowDescription,
    &kHierarchyEmptyDescription,
};

auto SetMenuShortcut(editor_widgets::CommandMenuItem& item, CommandMenuTree& tree,
                     const editor_framework::BindingRegistry& bindings, std::string_view action)
    -> Result<void> {
    DUCT_TRY_ASSIGN(auto chord, bindings.FindChord(action),
                    "finding menu binding " + std::string(action));
    if (chord) {
        DUCT_TRY_ASSIGN(auto shortcut, editor_framework::FormatChord(*chord),
                        "formatting menu binding " + std::string(action));
        tree.text.push_back(std::move(shortcut));
        item.shortcut = tree.text.back();
    }
    return Result<void>::Ok();
}

auto AppendMenuEntries(std::span<const Description> source,
                       std::vector<editor_widgets::CommandMenuItem>& destination,
                       CommandMenuTree& tree, const editor_framework::CommandRegistry& commands,
                       const editor_framework::BindingRegistry& bindings,
                       const editor_framework::CommandInvokeContext& context, bool viewport)
    -> Result<void> {
    destination.reserve(source.size());
    for (const auto& entry : source) {
        const auto slot = entry.Slot(viewport);
        editor_widgets::CommandMenuItem item{
            .id = entry.stableName.empty() ? entry.label : entry.stableName,
            .label = entry.label,
        };
        if (slot != CommandMenuSlot::None) {
            item.id = CommandMenuSlotId(slot);
            if (item.id.empty())
                return Result<void>::Err(ErrorCode::InvalidData, "Unknown command menu slot",
                                         ErrorSubsystem::Editor);
        }
        if (entry.label.empty()) {
            item.kind = editor_widgets::CommandMenuItemKind::Separator;
        } else if (slot != CommandMenuSlot::None) {
            item.kind = slot == CommandMenuSlot::Panels || slot == CommandMenuSlot::Utilities
                            ? editor_widgets::CommandMenuItemKind::Group
                            : editor_widgets::CommandMenuItemKind::Command;
        } else if (entry.stableName.empty()) {
            item.kind = editor_widgets::CommandMenuItemKind::Group;
            item.disabled = entry.children.empty();
        }
        if (slot != CommandMenuSlot::None) {
            // The product surface fills availability and children for its slots.
            item.disabled =
                slot != CommandMenuSlot::ProjectSettings && slot != CommandMenuSlot::Preferences;
            if (slot == CommandMenuSlot::Preferences) {
                DUCT_TRY(SetMenuShortcut(item, tree, bindings, kOpenPreferencesAction));
            } else if (slot == CommandMenuSlot::ImportAsset) {
                item.disabledReason = "Open a Content folder in the Asset Browser";
                DUCT_TRY(
                    SetMenuShortcut(item, tree, bindings, editor_framework::kImportAssetAction));
            } else if (slot == CommandMenuSlot::RenameEntity) {
                item.disabledReason = "Select one object";
                DUCT_TRY(SetMenuShortcut(item, tree, bindings, editor_framework::kRenameAction));
            }
        } else if (entry.reserved) {
            item.disabled = true;
            item.disabledReason = "Not available yet";
        } else if (!entry.stableName.empty()) {
            DUCT_TRY_ASSIGN(auto id, commands.Find(entry.stableName),
                            "building menu entry " + std::string(entry.stableName));
            DUCT_TRY_ASSIGN(auto availability, commands.CanExecute(id, context),
                            "querying menu entry " + std::string(entry.stableName));
            item.disabled = !availability.executable;
            if (!availability.reason.empty()) {
                tree.text.push_back(std::move(availability.reason));
                item.disabledReason = tree.text.back();
            }
            const auto& command = *commands.Get(id);
            if (!command.defaultActionName.empty()) {
                DUCT_TRY(SetMenuShortcut(item, tree, bindings, command.defaultActionName));
            }
        }
        if (!entry.children.empty()) {
            tree.childLevels.emplace_back();
            auto& children = tree.childLevels.back();
            DUCT_TRY(AppendMenuEntries(entry.children, children, tree, commands, bindings, context,
                                       viewport));
            item.children = children;
        }
        destination.push_back(item);
    }
    return Result<void>::Ok();
}

} // namespace

const std::span<const Description> kMainCommandMenus = kMainMenuDescriptions;
const std::span<const Description* const> kContextCommandMenus = kContextMenus;
const Description& kViewportEmptyMenu = kViewportEmptyDescription;
const Description& kViewportSelectedMenu = kViewportSelectedDescription;
const Description& kHierarchyRowMenu = kHierarchyRowDescription;
const Description& kHierarchyEmptyMenu = kHierarchyEmptyDescription;

auto BuildCommandMenu(std::span<const CommandMenuDescription> descriptions,
                      const editor_framework::CommandRegistry& commands,
                      const editor_framework::BindingRegistry& bindings,
                      const editor_framework::CommandInvokeContext& context, bool viewport)
    -> Result<CommandMenuTree> {
    CommandMenuTree tree;
    DUCT_TRY(
        AppendMenuEntries(descriptions, tree.items, tree, commands, bindings, context, viewport));
    return Result<CommandMenuTree>::Ok(std::move(tree));
}

} // namespace duct::editor
