#pragma once

#include "engine/core/identity/typed_guid.h"

namespace duct::core {

struct AssetIdTag;
using AssetId = TypedGuid<AssetIdTag>;
using AssetIdHash = TypedGuidHash<AssetIdTag>;

[[nodiscard]] inline auto GenerateAssetIdV4() -> AssetId {
    return AssetId(GenerateGuidV4());
}

[[nodiscard]] inline auto ParseAssetId(std::string_view text) -> Result<AssetId> {
    auto guidResult = ParseGuid(text);
    if (guidResult.IsErr()) {
        return Result<AssetId>::Err(guidResult.GetError(), std::string(guidResult.GetMessage()));
    }
    return Result<AssetId>::Ok(AssetId(std::move(guidResult).Unwrap()));
}

} // namespace duct::core