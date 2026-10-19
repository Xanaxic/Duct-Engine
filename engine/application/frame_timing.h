#pragma once

#include <array>
#include <cstdint>
#include <optional>

namespace duct::app {

struct CpuWaitSpan {
    std::uint64_t offsetNs = 0;
    std::uint64_t durationNs = 0;
};

struct FrameTiming {
    // RHI frame serial, shared with GpuFrameTiming; not the render lifecycle serial.
    std::uint64_t frameSerial = 0;
    std::uint64_t startNs = 0;
    std::uint64_t intervalNs = 0;
    // BeginPresentationBatch, then SubmitAndPresent. Includes their rebuild/retirement work.
    std::optional<std::array<CpuWaitSpan, 2>> waits{};

    [[nodiscard]] auto WaitNs() const noexcept -> std::optional<std::uint64_t> {
        if (!waits)
            return std::nullopt;
        return (*waits)[0].durationNs + (*waits)[1].durationNs;
    }
    [[nodiscard]] auto WorkNs() const noexcept -> std::optional<std::uint64_t> {
        const auto wait = WaitNs();
        return wait ? std::optional{intervalNs - *wait} : std::nullopt;
    }
};

} // namespace duct::app
