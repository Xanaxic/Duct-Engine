#include "engine/resource/load_plan.h"

#include <format>
#include <functional>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace {

[[nodiscard]] auto AssetIdToHexString(duct::core::AssetId id) -> std::string {
    return std::format("{:016x}{:016x}", id.hi, id.lo);
}

struct EdgeKey {
    std::size_t from = 0;
    std::size_t to = 0;

    [[nodiscard]] friend auto operator==(const EdgeKey& lhs, const EdgeKey& rhs) noexcept -> bool {
        return lhs.from == rhs.from && lhs.to == rhs.to;
    }
};

struct EdgeKeyHash {
    [[nodiscard]] auto operator()(const EdgeKey& key) const noexcept -> std::size_t {
        const auto fromHash = std::hash<std::size_t>{}(key.from);
        const auto toHash = std::hash<std::size_t>{}(key.to);
        return fromHash ^ (toHash + 0x9e3779b97f4a7c15ULL + (fromHash << 6U) + (fromHash >> 2U));
    }
};

} // namespace

namespace duct::resource {

auto BuildLoadPlan(const ManifestMountResult& mountResult) -> Result<LoadPlan> {
    LoadPlan plan;
    plan.rootMeshAssetId = mountResult.rootMeshAssetId;

    const auto n = mountResult.assets.size();
    if (n == 0) {
        if (!mountResult.dependencies.empty()) {
            return Result<LoadPlan>::Err(ErrorCode::InvalidData,
                                         "Dependencies present but no assets in mount result",
                                         duct::ErrorSubsystem::Resource);
        }
        return Result<LoadPlan>::Ok(std::move(plan));
    }

    std::unordered_map<duct::core::AssetId, std::size_t, duct::core::AssetIdHash> idToIndex;
    idToIndex.reserve(n);
    for (std::size_t i = 0; i < n; ++i) {
        auto [it, inserted] = idToIndex.emplace(mountResult.assets[i].assetId, i);
        if (!inserted) {
            return Result<LoadPlan>::Err(ErrorCode::InvalidData,
                                         "Duplicate mounted AssetId in manifest result: " +
                                             AssetIdToHexString(mountResult.assets[i].assetId),
                                         duct::ErrorSubsystem::Resource);
        }
    }

    plan.nodes.reserve(n);
    for (const auto& asset : mountResult.assets) {
        LoadNode node;
        node.request = ResourceLoadRequest::FromMountedAsset(asset);
        node.kind = asset.kind;
        node.slot = asset.slot;
        node.vfsPath = asset.vfsPath;
        plan.nodes.push_back(std::move(node));
    }

    std::unordered_set<EdgeKey, EdgeKeyHash> seenEdges;
    seenEdges.reserve(mountResult.dependencies.size());

    for (const auto& dep : mountResult.dependencies) {
        if (dep.fromAssetId == dep.toAssetId) {
            return Result<LoadPlan>::Err(ErrorCode::InvalidData,
                                         "Self-loop dependency detected: " +
                                             AssetIdToHexString(dep.fromAssetId),
                                         duct::ErrorSubsystem::Resource);
        }

        auto fromIt = idToIndex.find(dep.fromAssetId);
        if (fromIt == idToIndex.end()) {
            return Result<LoadPlan>::Err(ErrorCode::InvalidData,
                                         "Dependency fromAssetId not found in mounted assets: " +
                                             AssetIdToHexString(dep.fromAssetId),
                                         duct::ErrorSubsystem::Resource);
        }

        auto toIt = idToIndex.find(dep.toAssetId);
        if (toIt == idToIndex.end()) {
            return Result<LoadPlan>::Err(ErrorCode::InvalidData,
                                         "Dependency toAssetId not found in mounted assets: " +
                                             AssetIdToHexString(dep.toAssetId),
                                         duct::ErrorSubsystem::Resource);
        }

        const auto fromIdx = fromIt->second;
        const auto toIdx = toIt->second;

        const EdgeKey edgeKey{fromIdx, toIdx};
        if (!seenEdges.insert(edgeKey).second) {
            return Result<LoadPlan>::Err(ErrorCode::InvalidData,
                                         "Duplicate dependency edge in manifest result",
                                         duct::ErrorSubsystem::Resource);
        }

        plan.nodes[fromIdx].dependsOn.push_back(toIdx);
        plan.nodes[toIdx].dependedBy.push_back(fromIdx);
    }

    std::vector<std::size_t> remainingDeps(n, 0);
    for (std::size_t i = 0; i < n; ++i) {
        remainingDeps[i] = plan.nodes[i].dependsOn.size();
    }

    std::size_t processed = 0;
    std::vector<std::size_t> currentBatch;

    for (std::size_t i = 0; i < n; ++i) {
        if (remainingDeps[i] == 0) {
            currentBatch.push_back(i);
        }
    }

    while (!currentBatch.empty()) {
        LoadBatch batch;
        batch.nodeIndices = std::move(currentBatch);
        currentBatch.clear();

        for (auto nodeIdx : batch.nodeIndices) {
            ++processed;
            for (auto depIdx : plan.nodes[nodeIdx].dependedBy) {
                remainingDeps[depIdx] -= 1;
                if (remainingDeps[depIdx] == 0) {
                    currentBatch.push_back(depIdx);
                }
            }
        }

        plan.batches.push_back(std::move(batch));
    }

    if (processed != n) {
        return Result<LoadPlan>::Err(ErrorCode::InvalidData, "Cycle detected in dependency graph",
                                     duct::ErrorSubsystem::Resource);
    }

    return Result<LoadPlan>::Ok(std::move(plan));
}

} // namespace duct::resource
