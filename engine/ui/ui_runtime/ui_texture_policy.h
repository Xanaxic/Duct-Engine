#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/ui_runtime/ui_resource_handles.h"

#include <array>
#include <cstddef>
#include <cstdint>

namespace duct::ui_runtime {

enum class TextureRole : std::uint8_t {
    IconAtlas,
    ThumbnailCache,
    BlurTransient,
};

inline constexpr std::size_t kTextureRoleCount = 3;

enum class TextureClass : std::uint8_t {
    Permanent,
    Session,
    Transient,
};

struct TextureRolePolicyDesc {
    TextureRole role = TextureRole::IconAtlas;
    TextureClass textureClass = TextureClass::Permanent;
    std::uint32_t reservedSlots = 0;
    bool required = false;
};

struct TextureRoleAvailabilityDesc {
    TextureRole role = TextureRole::IconAtlas;
    std::uint32_t availableSlots = 0;
};

struct TexturePolicyDesc {
    std::uint32_t maxTextures = 3;
    const TextureRolePolicyDesc* roles = nullptr;
    std::size_t roleCount = 0;
    const TextureRoleAvailabilityDesc* availability = nullptr;
    std::size_t availabilityCount = 0;
};

struct TextureRolePolicyView {
    TextureRole role = TextureRole::IconAtlas;
    TextureClass textureClass = TextureClass::Permanent;
    std::uint32_t reservedSlots = 0;
    std::uint32_t availableSlots = 0;
    bool required = false;
    bool configured = false;
};

class TexturePolicy {
  public:
    TexturePolicy() = default;

    [[nodiscard]] auto Initialize(const TexturePolicyDesc& desc) -> Result<void>;
    [[nodiscard]] auto MaxTextures() const noexcept -> std::uint32_t;
    [[nodiscard]] auto ReservedSlots() const noexcept -> std::uint32_t;
    [[nodiscard]] auto RoleCount() const noexcept -> std::size_t;
    [[nodiscard]] auto Role(TextureRole role) const -> Result<TextureRolePolicyView>;

  private:
    std::uint32_t maxTextures_ = 0;
    std::uint32_t reservedSlots_ = 0;
    std::size_t roleCount_ = 0;
    std::array<TextureRolePolicyView, kTextureRoleCount> roles_{};
};

} // namespace duct::ui_runtime
