#include "engine/ui/ui_runtime/ui_texture_policy.h"

#include "engine/core/error/error_code.h"

#include <array>

namespace duct::ui_runtime {

namespace {

[[nodiscard]] auto IsRoleInRange(TextureRole role) noexcept -> bool {
    return static_cast<std::size_t>(role) < kTextureRoleCount;
}

[[nodiscard]] auto RoleIndex(TextureRole role) noexcept -> std::size_t {
    return static_cast<std::size_t>(role);
}

[[nodiscard]] auto DefaultRolePolicies()
    -> std::array<TextureRolePolicyDesc, kTextureRoleCount> {
    return std::array<TextureRolePolicyDesc, kTextureRoleCount>{
        TextureRolePolicyDesc{.role = TextureRole::IconAtlas,
                                .textureClass = TextureClass::Permanent,
                                .reservedSlots = 1,
                                .required = true},
        TextureRolePolicyDesc{.role = TextureRole::ThumbnailCache,
                                .textureClass = TextureClass::Session,
                                .reservedSlots = 0,
                                .required = false},
        TextureRolePolicyDesc{.role = TextureRole::BlurTransient,
                                .textureClass = TextureClass::Transient,
                                .reservedSlots = 0,
                                .required = false},
    };
}

[[nodiscard]] auto ValidateRolePolicyDesc(const TextureRolePolicyDesc& role) -> Result<void> {
    if (!IsRoleInRange(role.role)) {
        return Result<void>::Err(ErrorCode::InvalidData, "UiTexturePolicy role is out of range",
                                 duct::ErrorSubsystem::Editor);
    }
    if (role.required && role.reservedSlots == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "UiTexturePolicy required role must reserve at least one slot",
                                 duct::ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

} // namespace

auto TexturePolicy::Initialize(const TexturePolicyDesc& desc) -> Result<void> {
    if (desc.maxTextures == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "UiTexturePolicy maxTextures must be greater than zero",
                                 duct::ErrorSubsystem::Editor);
    }
    if (desc.roles == nullptr && desc.roleCount != 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "UiTexturePolicy roleCount requires role descriptors",
                                 duct::ErrorSubsystem::Editor);
    }
    if (desc.availability == nullptr && desc.availabilityCount != 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "UiTexturePolicy availabilityCount requires descriptors",
                                 duct::ErrorSubsystem::Editor);
    }

    const auto defaultRoles = DefaultRolePolicies();
    const TextureRolePolicyDesc* roles = desc.roles;
    std::size_t roleCount = desc.roleCount;
    if (roles == nullptr && roleCount == 0) {
        roles = defaultRoles.data();
        roleCount = defaultRoles.size();
    }

    std::array<TextureRolePolicyView, kTextureRoleCount> nextRoles{};
    std::array<bool, kTextureRoleCount> configuredRoles{};
    std::uint32_t reservedSlots = 0;

    for (std::size_t i = 0; i < roleCount; ++i) {
        const TextureRolePolicyDesc& role = roles[i];
        auto valid = ValidateRolePolicyDesc(role);
        if (valid.IsErr()) {
            return valid;
        }

        const std::size_t index = RoleIndex(role.role);
        if (configuredRoles[index]) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "UiTexturePolicy contains duplicate role",
                                     duct::ErrorSubsystem::Editor);
        }
        if (role.reservedSlots > desc.maxTextures - reservedSlots) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "UiTexturePolicy reserved slots exceed maxTextures",
                                     duct::ErrorSubsystem::Editor);
        }
        reservedSlots += role.reservedSlots;
        nextRoles[index] = TextureRolePolicyView{.role = role.role,
                                                   .textureClass = role.textureClass,
                                                   .reservedSlots = role.reservedSlots,
                                                   .availableSlots = 0,
                                                   .required = role.required,
                                                   .configured = true};
        configuredRoles[index] = true;
    }

    std::array<bool, kTextureRoleCount> availabilityRoles{};
    for (std::size_t i = 0; i < desc.availabilityCount; ++i) {
        const TextureRoleAvailabilityDesc& availability = desc.availability[i];
        if (!IsRoleInRange(availability.role)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "UiTexturePolicy availability role is out of range",
                                     duct::ErrorSubsystem::Editor);
        }
        const std::size_t index = RoleIndex(availability.role);
        if (availabilityRoles[index]) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "UiTexturePolicy contains duplicate availability",
                                     duct::ErrorSubsystem::Editor);
        }
        if (!configuredRoles[index]) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "UiTexturePolicy availability role is not configured",
                                     duct::ErrorSubsystem::Editor);
        }
        nextRoles[index].availableSlots = availability.availableSlots;
        availabilityRoles[index] = true;
    }

    for (const TextureRolePolicyView& role : nextRoles) {
        if (role.configured && role.required && role.availableSlots < role.reservedSlots) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "UiTexturePolicy required role availability is below reserved slots",
                duct::ErrorSubsystem::Editor);
        }
    }

    maxTextures_ = desc.maxTextures;
    reservedSlots_ = reservedSlots;
    roleCount_ = roleCount;
    roles_ = nextRoles;
    return Result<void>::Ok();
}

auto TexturePolicy::MaxTextures() const noexcept -> std::uint32_t {
    return maxTextures_;
}

auto TexturePolicy::ReservedSlots() const noexcept -> std::uint32_t {
    return reservedSlots_;
}

auto TexturePolicy::RoleCount() const noexcept -> std::size_t {
    return roleCount_;
}

auto TexturePolicy::Role(TextureRole role) const -> Result<TextureRolePolicyView> {
    if (!IsRoleInRange(role)) {
        return Result<TextureRolePolicyView>::Err(ErrorCode::InvalidData,
                                                    "UiTexturePolicy role is out of range",
                                                    duct::ErrorSubsystem::Editor);
    }
    const TextureRolePolicyView view = roles_[RoleIndex(role)];
    if (!view.configured) {
        return Result<TextureRolePolicyView>::Err(ErrorCode::InvalidData,
                                                    "UiTexturePolicy role is not configured",
                                                    duct::ErrorSubsystem::Editor);
    }
    return Result<TextureRolePolicyView>::Ok(view);
}

} // namespace duct::ui_runtime
