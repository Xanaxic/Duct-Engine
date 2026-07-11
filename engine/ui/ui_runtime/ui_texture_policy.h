#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/ui_runtime/ui_resource_handles.h"

#include <array>
#include <cstddef>
#include <cstdint>

namespace duct::ui_runtime {

enum class UiTextureRole : std::uint8_t {
    IconAtlas,
    ThumbnailCache,
    BlurTransient,
};

inline constexpr std::size_t kUiTextureRoleCount = 3;

enum class UiTextureClass : std::uint8_t {
    Permanent,
    Session,
    Transient,
};

struct UiTextureRolePolicyDesc {
    UiTextureRole role = UiTextureRole::IconAtlas;
    UiTextureClass textureClass = UiTextureClass::Permanent;
    std::uint32_t reservedSlots = 0;
    bool required = false;
};

struct UiTextureRoleAvailabilityDesc {
    UiTextureRole role = UiTextureRole::IconAtlas;
    std::uint32_t availableSlots = 0;
};

struct UiTexturePolicyDesc {
    std::uint32_t maxTextures = 3;
    const UiTextureRolePolicyDesc* roles = nullptr;
    std::size_t roleCount = 0;
    const UiTextureRoleAvailabilityDesc* availability = nullptr;
    std::size_t availabilityCount = 0;
};

struct UiTextureRolePolicyView {
    UiTextureRole role = UiTextureRole::IconAtlas;
    UiTextureClass textureClass = UiTextureClass::Permanent;
    std::uint32_t reservedSlots = 0;
    std::uint32_t availableSlots = 0;
    bool required = false;
    bool configured = false;
};

class UiTexturePolicy {
  public:
    UiTexturePolicy() = default;

    [[nodiscard]] auto Initialize(const UiTexturePolicyDesc& desc) -> Result<void>;
    [[nodiscard]] auto MaxTextures() const noexcept -> std::uint32_t;
    [[nodiscard]] auto ReservedSlots() const noexcept -> std::uint32_t;
    [[nodiscard]] auto RoleCount() const noexcept -> std::size_t;
    [[nodiscard]] auto Role(UiTextureRole role) const -> Result<UiTextureRolePolicyView>;

  private:
    std::uint32_t maxTextures_ = 0;
    std::uint32_t reservedSlots_ = 0;
    std::size_t roleCount_ = 0;
    std::array<UiTextureRolePolicyView, kUiTextureRoleCount> roles_{};
};

} // namespace duct::ui_runtime
