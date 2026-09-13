#pragma once

#include "editor_workspace_state.h"

#include <cstdint>

namespace duct::editor::workspace {

struct LogicalExtent {
    float width = 0.0F;
    float height = 0.0F;
};

struct SizeContract {
    LogicalExtent ideal;
    LogicalExtent usableMinimum;
    LogicalExtent emergencyMinimum;
};

enum class SizeTier : std::uint8_t {
    UsableMinimum,
    EmergencyMinimum,
};

[[nodiscard]] constexpr auto IsSizeTier(SizeTier tier) noexcept -> bool {
    return tier == SizeTier::UsableMinimum || tier == SizeTier::EmergencyMinimum;
}

[[nodiscard]] auto IsValidLogicalExtent(const LogicalExtent& extent) noexcept -> bool;

[[nodiscard]] auto IsValidSizeContract(const SizeContract& contract) noexcept -> bool;

[[nodiscard]] auto AxisMinimum(const SizeContract& contract, SplitAxis axis, SizeTier tier) noexcept
    -> float;

[[nodiscard]] auto AxisCrossMinimum(const SizeContract& contract, SplitAxis axis,
                                    SizeTier tier) noexcept -> float;

[[nodiscard]] auto AxisLength(const LogicalRect& rect, SplitAxis axis) noexcept -> float;

[[nodiscard]] auto AxisCrossLength(const LogicalRect& rect, SplitAxis axis) noexcept -> float;

} // namespace duct::editor::workspace
