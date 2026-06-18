#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/rhi/rhi_adapter.h"

#include <vector>

namespace duct::rhi::d3d12 {

[[nodiscard]] auto EnumerateAdapterInfos() -> Result<std::vector<AdapterInfo>>;
[[nodiscard]] auto AdapterSupportsPresentation(const AdapterInfo& adapter) -> Result<bool>;
[[nodiscard]] auto ValidateSelectedAdapter(const AdapterInfo& adapter) -> Result<void>;

} // namespace duct::rhi::d3d12
