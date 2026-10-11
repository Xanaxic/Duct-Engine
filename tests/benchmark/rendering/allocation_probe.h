#pragma once
#include <cstdint>
namespace duct::tests::allocation_probe {
struct Sample {
    std::uint64_t allocations = 0;
    std::uint64_t bytes = 0;
    std::uint64_t peakLiveBytes = 0;
    std::uint64_t liveBytes = 0;
};
[[nodiscard]] auto IsAvailable() noexcept -> bool;
void Begin() noexcept;
[[nodiscard]] auto Read() noexcept -> Sample;
[[nodiscard]] auto End() noexcept -> Sample;
} // namespace duct::tests::allocation_probe
