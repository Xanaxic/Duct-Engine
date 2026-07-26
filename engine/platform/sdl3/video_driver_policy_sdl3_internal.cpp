#include "engine/platform/sdl3/video_driver_policy_sdl3_internal.h"

#include "engine/core/error/error_code.h"

namespace duct::platform::detail {

auto ResolveSdlVideoDriverHint(WindowSystemPreference preference)
    -> Result<std::optional<std::string_view>> {
    switch (preference) {
    case WindowSystemPreference::Automatic:
        return Result<std::optional<std::string_view>>::Ok(std::nullopt);
    case WindowSystemPreference::PreferWayland:
        return Result<std::optional<std::string_view>>::Ok(std::string_view{"wayland,x11"});
    }
    return Result<std::optional<std::string_view>>::Err(
        ErrorCode::InvalidData, "Unknown window-system preference", duct::ErrorSubsystem::Platform);
}

auto SdlVideoDriverSupportsAbsoluteWindowPosition(std::string_view driver) noexcept -> bool {
    return driver == "windows" || driver == "x11";
}

} // namespace duct::platform::detail
