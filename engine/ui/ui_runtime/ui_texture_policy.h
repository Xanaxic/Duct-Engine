#pragma once

#include "engine/core/error/result.h"

#include <array>
#include <cstddef>
#include <cstdint>

namespace duct::ui_runtime {

enum class UiTextureRole : std::uint8_t {
    IconAtlas,
    NoiseAtlas,
    ShadowAtlas,
    ThumbnailCache,
    BlurTransient,
};

inline constexpr std::size_t kUiTextureRoleCount = 5;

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

struct UiEffectTextureDesc {
    UiTextureRole role = UiTextureRole::NoiseAtlas;
    std::uint64_t textureId = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
};

struct UiEffectTextureView {
    UiTextureRole role = UiTextureRole::NoiseAtlas;
    std::uint64_t textureId = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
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

class UiEffectTextureCatalog {
  public:
    UiEffectTextureCatalog() = default;

    [[nodiscard]] auto Initialize(const UiEffectTextureDesc* textures, std::size_t textureCount)
        -> Result<void>;
    [[nodiscard]] auto Texture(UiTextureRole role) const -> Result<UiEffectTextureView>;
    [[nodiscard]] auto HasTexture(UiTextureRole role) const noexcept -> bool;
    [[nodiscard]] auto TextureCount() const noexcept -> std::size_t { return textureCount_; }

  private:
    std::size_t textureCount_ = 0;
    std::array<UiEffectTextureView, kUiTextureRoleCount> textures_{};
    std::array<bool, kUiTextureRoleCount> available_{};
};

} // namespace duct::ui_runtime
