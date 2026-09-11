#pragma once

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

[[nodiscard]] auto IsValidLogicalExtent(const LogicalExtent& extent) noexcept -> bool;

[[nodiscard]] auto IsValidSizeContract(const SizeContract& contract) noexcept -> bool;

} // namespace duct::editor::workspace
