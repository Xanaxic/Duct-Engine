#include "editor_scene_workspace_layout_defaults.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>

namespace duct::editor {

namespace {

template <typename Value>
[[nodiscard]] auto InvalidDefaultLayout(std::string message) -> Result<Value> {
    return Result<Value>::Err(ErrorCode::InvalidData, std::move(message), ErrorSubsystem::Editor);
}

[[nodiscard]] auto ExtentIsFiniteAndPositive(const EditorPaneLogicalExtent& extent) noexcept
    -> bool {
    return std::isfinite(extent.width) && std::isfinite(extent.height) && extent.width > 0.0F &&
           extent.height > 0.0F;
}

[[nodiscard]] auto MaximumWidth(const EditorPaneLogicalExtent& first,
                                const EditorPaneLogicalExtent& second) noexcept -> float {
    return std::max(first.width, second.width);
}

[[nodiscard]] auto MaximumHeight(const EditorPaneLogicalExtent& first,
                                 const EditorPaneLogicalExtent& second,
                                 const EditorPaneLogicalExtent& third) noexcept -> float {
    return std::max({first.height, second.height, third.height});
}

[[nodiscard]] auto MaximumWidth(const EditorPaneLogicalExtent& first,
                                const EditorPaneLogicalExtent& second,
                                const EditorPaneLogicalExtent& third) noexcept -> float {
    return std::max({first.width, second.width, third.width});
}

} // namespace

auto BuildDefaultSceneWorkspaceLayout(const FrozenEditorPaneRegistry& paneRegistry,
                                      const SceneWorkspacePaneKeys& paneKeys,
                                      const EditorSceneWorkspaceLayoutMetrics& metrics)
    -> Result<EditorSceneWorkspaceDefaultLayout> {
    if (!ExtentIsFiniteAndPositive(metrics.workspaceExtent) ||
        !ExtentIsFiniteAndPositive(metrics.viewportUsableMinimum) ||
        !ExtentIsFiniteAndPositive(metrics.toolStationUsableMinimum) ||
        !std::isfinite(metrics.splitterThickness) || metrics.splitterThickness < 0.0F) {
        return InvalidDefaultLayout<EditorSceneWorkspaceDefaultLayout>(
            "Scene workspace default layout requires finite positive extents and a non-negative "
            "splitter thickness");
    }

    DUCT_TRY_ASSIGN(auto hierarchyDescriptor, paneRegistry.Find(paneKeys.hierarchy));
    DUCT_TRY_ASSIGN(auto inspectorDescriptor, paneRegistry.Find(paneKeys.inspector));
    DUCT_TRY_ASSIGN(auto assetBrowserDescriptor, paneRegistry.Find(paneKeys.assetBrowser));
    DUCT_TRY_ASSIGN(auto consoleDescriptor, paneRegistry.Find(paneKeys.console));
    DUCT_TRY_ASSIGN(auto outputDescriptor, paneRegistry.Find(paneKeys.output));

    const auto& hierarchySize = hierarchyDescriptor.get().sizeContract;
    const auto& inspectorSize = inspectorDescriptor.get().sizeContract;
    const auto& assetBrowserSize = assetBrowserDescriptor.get().sizeContract;
    const auto& consoleSize = consoleDescriptor.get().sizeContract;
    const auto& outputSize = outputDescriptor.get().sizeContract;

    const float availableWidth = metrics.workspaceExtent.width - metrics.splitterThickness;
    const float mainWorkAreaUsableWidth =
        std::max(metrics.toolStationUsableMinimum.width + metrics.viewportUsableMinimum.width,
                 MaximumWidth(assetBrowserSize.usableMinimum, consoleSize.usableMinimum,
                              outputSize.usableMinimum));
    const float panelColumnUsableWidth =
        MaximumWidth(hierarchySize.usableMinimum, inspectorSize.usableMinimum);
    if (availableWidth < mainWorkAreaUsableWidth + panelColumnUsableWidth) {
        return InvalidDefaultLayout<EditorSceneWorkspaceDefaultLayout>(
            "Scene workspace width cannot satisfy the default layout usable minimums");
    }
    const float panelColumnIdealWidth = MaximumWidth(hierarchySize.ideal, inspectorSize.ideal);
    const float panelColumnWidth = std::clamp(panelColumnIdealWidth, panelColumnUsableWidth,
                                              availableWidth - mainWorkAreaUsableWidth);
    const float rootRatio = (availableWidth - panelColumnWidth) / availableWidth;

    const float availableHeight = metrics.workspaceExtent.height - metrics.splitterThickness;
    const float mainWorkAreaTopUsableHeight =
        std::max(metrics.viewportUsableMinimum.height, metrics.toolStationUsableMinimum.height);
    const float bottomStripUsableHeight = MaximumHeight(
        assetBrowserSize.usableMinimum, consoleSize.usableMinimum, outputSize.usableMinimum);
    if (availableHeight < mainWorkAreaTopUsableHeight + bottomStripUsableHeight) {
        return InvalidDefaultLayout<EditorSceneWorkspaceDefaultLayout>(
            "Scene workspace height cannot satisfy the main work area usable minimums");
    }
    const float bottomStripIdealHeight =
        MaximumHeight(assetBrowserSize.ideal, consoleSize.ideal, outputSize.ideal);
    const float bottomStripHeight = std::clamp(bottomStripIdealHeight, bottomStripUsableHeight,
                                               availableHeight - mainWorkAreaTopUsableHeight);
    const float mainWorkAreaRatio = (availableHeight - bottomStripHeight) / availableHeight;

    const float panelColumnUsableHeight =
        hierarchySize.usableMinimum.height + inspectorSize.usableMinimum.height;
    if (availableHeight < panelColumnUsableHeight) {
        return InvalidDefaultLayout<EditorSceneWorkspaceDefaultLayout>(
            "Scene workspace height cannot satisfy the panel column usable minimums");
    }
    const float panelIdealHeight = hierarchySize.ideal.height + inspectorSize.ideal.height;
    const float preferredHierarchyHeight =
        availableHeight * hierarchySize.ideal.height / panelIdealHeight;
    const float hierarchyHeight =
        std::clamp(preferredHierarchyHeight, hierarchySize.usableMinimum.height,
                   availableHeight - inspectorSize.usableMinimum.height);
    const float panelColumnRatio = hierarchyHeight / availableHeight;

    EditorWorkspaceNodeArena nodes;
    DUCT_TRY_ASSIGN(const auto viewport, nodes.AddNode(EditorWorkspaceViewportLeaf{}));
    DUCT_TRY_ASSIGN(const auto utilityGroup,
                    nodes.AddNode(EditorWorkspacePaneGroup{
                        .tabs = {paneKeys.assetBrowser, paneKeys.console, paneKeys.output},
                        .activePane = paneKeys.assetBrowser,
                    }));
    DUCT_TRY_ASSIGN(const auto mainWorkArea, nodes.AddNode(EditorWorkspaceBinarySplit{
                                                 .axis = EditorWorkspaceSplitAxis::TopBottom,
                                                 .first = viewport,
                                                 .second = utilityGroup,
                                                 .ratio = mainWorkAreaRatio,
                                             }));
    DUCT_TRY_ASSIGN(const auto hierarchyGroup, nodes.AddNode(EditorWorkspacePaneGroup{
                                                   .tabs = {paneKeys.hierarchy},
                                                   .activePane = paneKeys.hierarchy,
                                               }));
    DUCT_TRY_ASSIGN(const auto inspectorGroup, nodes.AddNode(EditorWorkspacePaneGroup{
                                                   .tabs = {paneKeys.inspector},
                                                   .activePane = paneKeys.inspector,
                                               }));
    DUCT_TRY_ASSIGN(const auto panelColumn, nodes.AddNode(EditorWorkspaceBinarySplit{
                                                .axis = EditorWorkspaceSplitAxis::TopBottom,
                                                .first = hierarchyGroup,
                                                .second = inspectorGroup,
                                                .ratio = panelColumnRatio,
                                            }));
    DUCT_TRY_ASSIGN(const auto root, nodes.AddNode(EditorWorkspaceBinarySplit{
                                         .axis = EditorWorkspaceSplitAxis::LeftRight,
                                         .first = mainWorkArea,
                                         .second = panelColumn,
                                         .ratio = rootRatio,
                                     }));

    EditorSceneWorkspaceDefaultLayout result{
        .layout = {.primaryRoot = root, .nodes = std::move(nodes)},
        .anchors = {.viewportLeaf = viewport,
                    .mainWorkAreaRoot = mainWorkArea,
                    .bottomStripRoot = utilityGroup},
    };
    DUCT_TRY(ValidateEditorWorkspaceLayout(result.layout, paneRegistry));
    return Result<EditorSceneWorkspaceDefaultLayout>::Ok(std::move(result));
}

} // namespace duct::editor
