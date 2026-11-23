#pragma once

#include "engine/core/error/result.h"
#include "engine/core/identity/entity_handle.h"

#include <compare>
#include <cstdint>
#include <string>
#include <string_view>

namespace duct::render {

struct PipelineId {
    std::string value;
};

struct OutputId {
    std::string value;
};

struct SurfaceId {
    std::string value;
};

struct ViewportId {
    std::string value;
};

struct RegistryEntryId {
    std::string value;
};

struct FrameSerial {
    std::uint64_t value = 0;
};

struct FrameSlot {
    std::uint32_t value = 0;
};

// Attachment identity scoped to one RenderSceneSource, never reused during its lifetime.
struct WorldId {
    std::uint64_t value = 0;
    auto operator<=>(const WorldId&) const = default;
};

enum class ExposureCameraKind : std::uint8_t { External, Ecs, Editor, Spectator };

struct ExposureHistoryKey {
    WorldId world{};
    std::uint64_t documentGeneration = 0;
    // Actual generational ECS handle; meaningful only within the attached render world.
    ecs::EntityHandle ecsCamera{};
    ExposureCameraKind camera = ExposureCameraKind::External;
    auto operator==(const ExposureHistoryKey&) const -> bool = default;
};

struct ExposureHistoryContext {
    ExposureHistoryKey key{};
    bool cameraCut = false;
};

struct FrameResourceIdentity {
    FrameSerial serial{};
    FrameSlot slot{};
    OutputId outputId;
};

[[nodiscard]] inline auto IsValid(PipelineId id) noexcept -> bool {
    return !id.value.empty();
}

[[nodiscard]] inline auto IsValid(const OutputId& id) noexcept -> bool {
    return !id.value.empty();
}

[[nodiscard]] inline auto IsValid(const SurfaceId& id) noexcept -> bool {
    return !id.value.empty();
}

[[nodiscard]] inline auto IsValid(const ViewportId& id) noexcept -> bool {
    return !id.value.empty();
}

[[nodiscard]] inline auto IsValid(const RegistryEntryId& id) noexcept -> bool {
    return !id.value.empty();
}

[[nodiscard]] inline auto operator==(const PipelineId& lhs, const PipelineId& rhs) noexcept
    -> bool {
    return lhs.value == rhs.value;
}

[[nodiscard]] inline auto operator==(const OutputId& lhs, const OutputId& rhs) noexcept -> bool {
    return lhs.value == rhs.value;
}

[[nodiscard]] inline auto operator==(const RegistryEntryId& lhs,
                                     const RegistryEntryId& rhs) noexcept -> bool {
    return lhs.value == rhs.value;
}

[[nodiscard]] inline auto operator==(const FrameSerial& lhs, const FrameSerial& rhs) noexcept
    -> bool {
    return lhs.value == rhs.value;
}

[[nodiscard]] inline auto operator!=(const FrameSerial& lhs, const FrameSerial& rhs) noexcept
    -> bool {
    return lhs.value != rhs.value;
}

} // namespace duct::render
