#include "engine/platform/sdl3/display_snapshot_sdl3_internal.h"

#include <SDL3/SDL.h>

#include <cmath>
#include <memory>
#include <new>
#include <string>
#include <utility>

namespace duct::platform::detail {

namespace {

struct SdlDisplayListDeleter {
    void operator()(SDL_DisplayID* displays) const noexcept { SDL_free(displays); }
};

[[nodiscard]] auto MakeSdlDisplayError(std::string operation)
    -> Result<std::vector<DisplaySnapshot>> {
    operation += " failed: ";
    const char* diagnostic = SDL_GetError();
    operation +=
        diagnostic != nullptr && diagnostic[0] != '\0' ? diagnostic : "SDL supplied no diagnostic";
    return Result<std::vector<DisplaySnapshot>>::Err(
        ErrorCode::PlatformFailure, std::move(operation), duct::ErrorSubsystem::Platform);
}

[[nodiscard]] auto InvalidDisplayInput(std::string message)
    -> Result<std::vector<DisplaySnapshot>> {
    return Result<std::vector<DisplaySnapshot>>::Err(ErrorCode::InvalidData, std::move(message),
                                                     duct::ErrorSubsystem::Platform);
}

} // namespace

auto BuildSdlDisplaySnapshots(std::span<const SdlDisplaySnapshotInput> inputs,
                              std::uint32_t primaryDisplayId)
    -> Result<std::vector<DisplaySnapshot>> {
    if (inputs.empty()) {
        return InvalidDisplayInput("Display topology must contain at least one display");
    }
    if (primaryDisplayId == 0) {
        return InvalidDisplayInput("Primary display identity must be valid");
    }

    try {
        std::vector<DisplaySnapshot> snapshots;
        snapshots.reserve(inputs.size());
        bool foundPrimary = false;

        for (const SdlDisplaySnapshotInput& input : inputs) {
            if (input.id == 0) {
                return InvalidDisplayInput("Display topology contains an invalid identity");
            }
            for (const DisplaySnapshot& snapshot : snapshots) {
                if (snapshot.id.value == input.id) {
                    return InvalidDisplayInput("Display topology contains a duplicate identity");
                }
            }
            if (input.boundsWidth <= 0 || input.boundsHeight <= 0) {
                return InvalidDisplayInput("Display bounds must have positive extents");
            }
            if (input.usableWidth <= 0 || input.usableHeight <= 0) {
                return InvalidDisplayInput("Display usable bounds must have positive extents");
            }
            if (!std::isfinite(input.dpiScale) || input.dpiScale <= 0.0F) {
                return InvalidDisplayInput("Display DPI scale must be finite and positive");
            }

            const bool primary = input.id == primaryDisplayId;
            foundPrimary = foundPrimary || primary;
            snapshots.push_back(DisplaySnapshot{
                .id = DisplayId{.value = input.id},
                .bounds =
                    DesktopLogicalRect{
                        .x = input.boundsX,
                        .y = input.boundsY,
                        .width = static_cast<std::uint32_t>(input.boundsWidth),
                        .height = static_cast<std::uint32_t>(input.boundsHeight),
                    },
                .usableBounds =
                    DesktopLogicalRect{
                        .x = input.usableX,
                        .y = input.usableY,
                        .width = static_cast<std::uint32_t>(input.usableWidth),
                        .height = static_cast<std::uint32_t>(input.usableHeight),
                    },
                .dpiScale = input.dpiScale,
                .primary = primary,
            });
        }

        if (!foundPrimary) {
            return InvalidDisplayInput(
                "Primary display is absent from the captured display topology");
        }
        return Result<std::vector<DisplaySnapshot>>::Ok(std::move(snapshots));
    } catch (const std::bad_alloc&) {
        return Result<std::vector<DisplaySnapshot>>::Err(ErrorCode::PoolExhausted,
                                                         "Display snapshot allocation failed",
                                                         duct::ErrorSubsystem::Platform);
    }
}

auto QuerySdlDisplaySnapshots() -> Result<std::vector<DisplaySnapshot>> {
    int count = 0;
    std::unique_ptr<SDL_DisplayID, SdlDisplayListDeleter> displayIds{SDL_GetDisplays(&count)};
    if (!displayIds || count <= 0) {
        return MakeSdlDisplayError("SDL_GetDisplays");
    }

    const SDL_DisplayID primaryDisplayId = SDL_GetPrimaryDisplay();
    if (primaryDisplayId == 0) {
        return MakeSdlDisplayError("SDL_GetPrimaryDisplay");
    }

    try {
        std::vector<SdlDisplaySnapshotInput> inputs;
        inputs.reserve(static_cast<std::size_t>(count));
        for (int index = 0; index < count; ++index) {
            const SDL_DisplayID displayId = displayIds.get()[index];
            SDL_Rect bounds{};
            if (!SDL_GetDisplayBounds(displayId, &bounds)) {
                return MakeSdlDisplayError("SDL_GetDisplayBounds");
            }
            SDL_Rect usableBounds{};
            if (!SDL_GetDisplayUsableBounds(displayId, &usableBounds)) {
                return MakeSdlDisplayError("SDL_GetDisplayUsableBounds");
            }
            SDL_ClearError();
            const float dpiScale = SDL_GetDisplayContentScale(displayId);
            if (!std::isfinite(dpiScale) || dpiScale <= 0.0F) {
                std::string operation = "SDL_GetDisplayContentScale for display ";
                operation += std::to_string(static_cast<std::uint32_t>(displayId));
                return MakeSdlDisplayError(std::move(operation));
            }
            inputs.push_back(SdlDisplaySnapshotInput{
                .id = static_cast<std::uint32_t>(displayId),
                .boundsX = bounds.x,
                .boundsY = bounds.y,
                .boundsWidth = bounds.w,
                .boundsHeight = bounds.h,
                .usableX = usableBounds.x,
                .usableY = usableBounds.y,
                .usableWidth = usableBounds.w,
                .usableHeight = usableBounds.h,
                .dpiScale = dpiScale,
            });
        }
        return BuildSdlDisplaySnapshots(inputs, static_cast<std::uint32_t>(primaryDisplayId));
    } catch (const std::bad_alloc&) {
        return Result<std::vector<DisplaySnapshot>>::Err(ErrorCode::PoolExhausted,
                                                         "SDL display query allocation failed",
                                                         duct::ErrorSubsystem::Platform);
    }
}

} // namespace duct::platform::detail
