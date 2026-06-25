#include "engine/ui/ui_runtime/ui_texture_policy.h"

#include "engine/core/error/error_code.h"

#include <array>

namespace duct::ui_runtime {

namespace {

[[nodiscard]] auto IsRoleInRange(UiTextureRole role) noexcept -> bool {
    const auto index = static_cast<std::size_t>(role);
    return index < kUiTextureRoleCount;
}

[[nodiscard]] auto RoleIndex(UiTextureRole role) noexcept -> std::size_t {
    return static_cast<std::size_t>(role);
}

[[nodiscard]] auto IsEffectTextureRole(UiTextureRole role) noexcept -> bool {
    return role == UiTextureRole::NoiseAtlas || role == UiTextureRole::ShadowAtlas;
}

[[nodiscard]] auto DefaultRolePolicies()
    -> std::array<UiTextureRolePolicyDesc, kUiTextureRoleCount> {
    return std::array<UiTextureRolePolicyDesc, kUiTextureRoleCount>{
        UiTextureRolePolicyDesc{
            .role = UiTextureRole::IconAtlas,
            .textureClass = UiTextureClass::Permanent,
            .reservedSlots = 1,
            .required = true,
        },
        UiTextureRolePolicyDesc{
            .role = UiTextureRole::NoiseAtlas,
            .textureClass = UiTextureClass::Permanent,
            .reservedSlots = 1,
            .required = false,
        },
        UiTextureRolePolicyDesc{
            .role = UiTextureRole::ShadowAtlas,
            .textureClass = UiTextureClass::Permanent,
            .reservedSlots = 1,
            .required = false,
        },
        UiTextureRolePolicyDesc{
            .role = UiTextureRole::ThumbnailCache,
            .textureClass = UiTextureClass::Session,
            .reservedSlots = 0,
            .required = false,
        },
        UiTextureRolePolicyDesc{
            .role = UiTextureRole::BlurTransient,
            .textureClass = UiTextureClass::Transient,
            .reservedSlots = 0,
            .required = false,
        },
    };
}

[[nodiscard]] auto ValidateRolePolicyDesc(const UiTextureRolePolicyDesc& role) -> Result<void> {
    if (!IsRoleInRange(role.role)) {
        return Result<void>::Err(ErrorCode::InvalidData, "UiTexturePolicy role is out of range");
    }
    if (role.required && role.reservedSlots == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "UiTexturePolicy required role must reserve at least one slot");
    }
    return Result<void>::Ok();
}

} // namespace

auto UiTexturePolicy::Initialize(const UiTexturePolicyDesc& desc) -> Result<void> {
    if (desc.maxTextures == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "UiTexturePolicy maxTextures must be greater than zero");
    }
    if (desc.roles == nullptr && desc.roleCount != 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "UiTexturePolicy roleCount requires role descriptors");
    }
    if (desc.availability == nullptr && desc.availabilityCount != 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "UiTexturePolicy availabilityCount requires descriptors");
    }

    const auto defaultRoles = DefaultRolePolicies();
    const UiTextureRolePolicyDesc* roles = desc.roles;
    std::size_t roleCount = desc.roleCount;
    if (roles == nullptr && roleCount == 0) {
        roles = defaultRoles.data();
        roleCount = defaultRoles.size();
    }

    std::array<UiTextureRolePolicyView, kUiTextureRoleCount> nextRoles{};
    std::array<bool, kUiTextureRoleCount> configuredRoles{};
    std::uint32_t reservedSlots = 0;

    for (std::size_t i = 0; i < roleCount; ++i) {
        const UiTextureRolePolicyDesc& role = roles[i];
        auto valid = ValidateRolePolicyDesc(role);
        if (valid.IsErr()) {
            return valid;
        }

        const std::size_t index = RoleIndex(role.role);
        if (configuredRoles[index]) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "UiTexturePolicy contains duplicate role");
        }

        if (role.reservedSlots > desc.maxTextures - reservedSlots) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "UiTexturePolicy reserved slots exceed maxTextures");
        }
        reservedSlots += role.reservedSlots;

        nextRoles[index] = UiTextureRolePolicyView{
            .role = role.role,
            .textureClass = role.textureClass,
            .reservedSlots = role.reservedSlots,
            .availableSlots = 0,
            .required = role.required,
            .configured = true,
        };
        configuredRoles[index] = true;
    }

    std::array<bool, kUiTextureRoleCount> availabilityRoles{};
    for (std::size_t i = 0; i < desc.availabilityCount; ++i) {
        const UiTextureRoleAvailabilityDesc& availability = desc.availability[i];
        if (!IsRoleInRange(availability.role)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "UiTexturePolicy availability role is out of range");
        }

        const std::size_t index = RoleIndex(availability.role);
        if (availabilityRoles[index]) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "UiTexturePolicy contains duplicate availability");
        }
        if (!configuredRoles[index]) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "UiTexturePolicy availability role is not configured");
        }

        nextRoles[index].availableSlots = availability.availableSlots;
        availabilityRoles[index] = true;
    }

    for (std::size_t i = 0; i < nextRoles.size(); ++i) {
        const UiTextureRolePolicyView& role = nextRoles[i];
        if (role.configured && role.required && role.availableSlots < role.reservedSlots) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "UiTexturePolicy required role availability is below reserved slots");
        }
    }

    maxTextures_ = desc.maxTextures;
    reservedSlots_ = reservedSlots;
    roleCount_ = roleCount;
    roles_ = nextRoles;
    return Result<void>::Ok();
}

auto UiTexturePolicy::MaxTextures() const noexcept -> std::uint32_t {
    return maxTextures_;
}

auto UiTexturePolicy::ReservedSlots() const noexcept -> std::uint32_t {
    return reservedSlots_;
}

auto UiTexturePolicy::RoleCount() const noexcept -> std::size_t {
    return roleCount_;
}

auto UiTexturePolicy::Role(UiTextureRole role) const -> Result<UiTextureRolePolicyView> {
    if (!IsRoleInRange(role)) {
        return Result<UiTextureRolePolicyView>::Err(ErrorCode::InvalidData,
                                                    "UiTexturePolicy role is out of range");
    }

    const UiTextureRolePolicyView view = roles_[RoleIndex(role)];
    if (!view.configured) {
        return Result<UiTextureRolePolicyView>::Err(ErrorCode::InvalidData,
                                                    "UiTexturePolicy role is not configured");
    }

    return Result<UiTextureRolePolicyView>::Ok(view);
}

auto UiEffectTextureCatalog::Initialize(const UiEffectTextureDesc* textures,
                                        std::size_t textureCount) -> Result<void> {
    if (textures == nullptr && textureCount != 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "UiEffectTextureCatalog textureCount requires descriptors");
    }

    std::array<UiEffectTextureView, kUiTextureRoleCount> nextTextures{};
    std::array<bool, kUiTextureRoleCount> nextAvailable{};
    for (std::size_t i = 0; i < textureCount; ++i) {
        const UiEffectTextureDesc& texture = textures[i];
        if (!IsRoleInRange(texture.role)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "UiEffectTextureCatalog role is out of range");
        }
        if (!IsEffectTextureRole(texture.role)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "UiEffectTextureCatalog role is not an effect texture");
        }
        if (texture.textureId == 0) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "UiEffectTextureCatalog textureId must be non-zero");
        }
        if (texture.width == 0 || texture.height == 0) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "UiEffectTextureCatalog texture size must be non-zero");
        }

        const std::size_t index = RoleIndex(texture.role);
        if (nextAvailable[index]) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "UiEffectTextureCatalog contains duplicate role");
        }

        nextTextures[index] = UiEffectTextureView{
            .role = texture.role,
            .textureId = texture.textureId,
            .width = texture.width,
            .height = texture.height,
        };
        nextAvailable[index] = true;
    }

    textures_ = nextTextures;
    available_ = nextAvailable;
    textureCount_ = textureCount;
    return Result<void>::Ok();
}

auto UiEffectTextureCatalog::Texture(UiTextureRole role) const -> Result<UiEffectTextureView> {
    if (!IsRoleInRange(role)) {
        return Result<UiEffectTextureView>::Err(ErrorCode::InvalidData,
                                                "UiEffectTextureCatalog role is out of range");
    }
    if (!IsEffectTextureRole(role)) {
        return Result<UiEffectTextureView>::Err(
            ErrorCode::InvalidData, "UiEffectTextureCatalog role is not an effect texture");
    }
    if (!available_[RoleIndex(role)]) {
        return Result<UiEffectTextureView>::Err(ErrorCode::InvalidData,
                                                "UiEffectTextureCatalog texture is unavailable");
    }

    return Result<UiEffectTextureView>::Ok(textures_[RoleIndex(role)]);
}

auto UiEffectTextureCatalog::HasTexture(UiTextureRole role) const noexcept -> bool {
    return IsRoleInRange(role) && IsEffectTextureRole(role) && available_[RoleIndex(role)];
}

} // namespace duct::ui_runtime
