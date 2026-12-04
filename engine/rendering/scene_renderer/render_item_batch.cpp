#include "render_item_batch.h"

namespace duct::scene_renderer {

void RenderItemBatch::Clear() noexcept {
    frameSerial_ = 0;
    items_.clear();
    staticMeshItems_.clear();
    shadowCasterItems_.clear();
    oceanContactItems_.clear();
    shadowCasterBounds_.clear();
    skinnedMeshItems_.clear();
    particleItems_.clear();
    terrainPatchItems_.clear();
    proceduralItems_.clear();
    visibilitySet_.Clear();
    diagnostics_ = {};
}

void RenderItemBatch::SetFrameSerial(std::uint64_t frameSerial) noexcept {
    frameSerial_ = frameSerial;
}

auto RenderItemBatch::GetFrameSerial() const noexcept -> std::uint64_t {
    return frameSerial_;
}

void RenderItemBatch::AddStaticMeshItem(RenderItem item) {
    item.kind = RenderItemKind::StaticMesh;
    staticMeshItems_.push_back(item);
    items_.push_back(item);
    ++diagnostics_.generatedRenderItemCount;
}

auto RenderItemBatch::GetItems() const noexcept -> std::span<const RenderItem> {
    return items_;
}

void RenderItemBatch::AddShadowCasterItem(RenderItem item, math::AABB worldBounds) {
    item.kind = RenderItemKind::StaticMesh;
    item.queue = RenderQueue::ShadowCaster;
    shadowCasterItems_.push_back(item);
    shadowCasterBounds_.push_back(worldBounds);
}

auto RenderItemBatch::GetShadowCasterBounds() const noexcept -> std::span<const math::AABB> {
    return shadowCasterBounds_;
}

auto RenderItemBatch::GetShadowCasterItems() const noexcept -> std::span<const RenderItem> {
    return shadowCasterItems_;
}

auto RenderItemBatch::GetStaticMeshItems() const noexcept -> std::span<const RenderItem> {
    return staticMeshItems_;
}

auto RenderItemBatch::GetSkinnedMeshItems() const noexcept -> std::span<const RenderItem> {
    return skinnedMeshItems_;
}

auto RenderItemBatch::GetParticleItems() const noexcept -> std::span<const RenderItem> {
    return particleItems_;
}

auto RenderItemBatch::GetTerrainPatchItems() const noexcept -> std::span<const RenderItem> {
    return terrainPatchItems_;
}

auto RenderItemBatch::GetProceduralItems() const noexcept -> std::span<const RenderItem> {
    return proceduralItems_;
}

auto RenderItemBatch::GetVisibilitySet() const noexcept -> const VisibilitySet& {
    return visibilitySet_;
}

auto RenderItemBatch::GetVisibilitySet() noexcept -> VisibilitySet& {
    return visibilitySet_;
}

auto RenderItemBatch::GetDiagnostics() const noexcept -> const RenderItemBatchDiagnostics& {
    return diagnostics_;
}

auto RenderItemBatch::GetDiagnostics() noexcept -> RenderItemBatchDiagnostics& {
    return diagnostics_;
}

} // namespace duct::scene_renderer
