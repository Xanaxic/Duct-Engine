#include "lightmap_atlas_plan.h"

#include "engine/core/error/result_macros.h"
#include "engine/resource/resource_types/lightmap_codec.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <limits>
#include <numeric>
#include <tuple>
#include <vector>

namespace duct::editor {
namespace {

struct Shelf {
    std::uint32_t y, height, x;
};
struct Page {
    std::uint32_t index, height;
    std::vector<Shelf> shelves;
};

} // namespace

auto LightmapReceiverEdge(double worldArea, double uvArea, float density) -> Result<std::uint32_t> {
    const auto edge =
        std::ceil(density * std::sqrt(worldArea / uvArea)) + (2 * kLightmapChartGuard + 1);
    if (!std::isfinite(edge) || edge <= (2 * kLightmapChartGuard + 1) ||
        edge > std::numeric_limits<std::uint32_t>::max())
        return Result<std::uint32_t>::Err(ErrorCode::InvalidData,
                                          "World-area/UV1 density yields an invalid receiver edge",
                                          ErrorSubsystem::Rendering);
    return Result<std::uint32_t>::Ok(static_cast<std::uint32_t>(edge));
}

auto PlanLightmapAtlas(std::span<PackedLightmapReceiver> receivers,
                       scene::LightmapBakeSettings settings, LightmapAtlasLimits limits)
    -> Result<std::uint32_t> {
    DUCT_TRY(scene::ValidateLightmapBakeSettings(settings));
    const auto edge = settings.preferredPageEdge;
    const auto maxPages = limits.layers / 2;
    std::vector<std::size_t> order(receivers.size());
    std::iota(order.begin(), order.end(), 0ULL);
    std::ranges::sort(order, {}, [&](auto i) {
        const auto& receiver = receivers[i];
        return std::tuple{std::numeric_limits<std::uint32_t>::max() - receiver.size,
                          receiver.entity.hi, receiver.entity.lo};
    });
    std::vector<Page> shared;
    std::uint64_t pages = 0;
    const auto admit = [&](const PackedLightmapReceiver& receiver,
                           std::uint64_t extra) -> Result<void> {
        if (edge <= limits.dimension && pages <= maxPages && extra <= maxPages - pages)
            return Result<void>::Ok();
        const auto count = pages + extra;
        const auto pixels =
            count <= std::numeric_limits<std::uint32_t>::max()
                ? resource::LightmapPixelBytes(edge, edge, static_cast<std::uint32_t>(count))
                : Result<std::uint64_t>::Err(ErrorCode::InvalidData, "Page count overflow",
                                             ErrorSubsystem::Rendering);
        return Result<void>::Err(
            ErrorCode::OutOfGPUMemory,
            std::format("Lightmap receiver {} ({} texels) requires {} pages / {} layers "
                        "of {}x{} ({} bytes); device limit {} texels and {} layers",
                        core::FormatGuid(receiver.entity.ToGuid()), receiver.size, count,
                        count <= std::numeric_limits<std::uint64_t>::max() / 2
                            ? std::to_string(2 * count)
                            : "overflow",
                        edge, edge, pixels.IsOk() ? std::to_string(pixels.Unwrap()) : "overflow",
                        limits.dimension, limits.layers),
            ErrorSubsystem::Rendering);
    };
    for (auto i : order) {
        auto& r = receivers[i];
        const auto side = r.size - (2 * kLightmapChartGuard + 1);
        auto& surface = r.surface;
        surface.surfaceSlot = static_cast<std::uint32_t>(i);
        if (r.size > edge) {
            const auto inner = edge - 2 * kLightmapPageHalo;
            const auto along = 1U + (r.size - 1U) / inner;
            const auto count = std::uint64_t{along} * along;
            DUCT_TRY(admit(r, count));
            surface.pageIndex = static_cast<std::uint32_t>(pages);
            surface.tilesX = surface.tilesY = along;
            const auto extent = static_cast<float>(std::uint64_t{along} * inner);
            surface.uvScaleBias = {side / extent, side / extent,
                                   (kLightmapChartGuard + .5F) / extent,
                                   (kLightmapChartGuard + .5F) / extent};
            pages += count;
            continue;
        }
        const auto fit = [&](Page& page) {
            for (auto& shelf : page.shelves) {
                if (r.size <= shelf.height && r.size <= edge - shelf.x) {
                    r.x = shelf.x;
                    r.y = shelf.y;
                    shelf.x += r.size;
                    return true;
                }
            }
            if (r.size > edge - page.height)
                return false;
            r.x = 0;
            r.y = page.height;
            page.shelves.push_back({.y = r.y, .height = r.size, .x = r.size});
            page.height += r.size;
            return true;
        };
        auto chosen = shared.begin();
        for (; chosen != shared.end(); ++chosen)
            if (fit(*chosen))
                break;
        if (chosen == shared.end()) {
            DUCT_TRY(admit(r, 1));
            shared.push_back({.index = static_cast<std::uint32_t>(pages++),
                              .height = r.size,
                              .shelves = {{0, r.size, r.size}}});
            chosen = std::prev(shared.end());
            r.x = r.y = 0;
        }
        surface.pageIndex = chosen->index;
        surface.tilesX = surface.tilesY = 1;
        const auto extent = static_cast<float>(edge);
        surface.uvScaleBias = {side / extent, side / extent,
                               (r.x + kLightmapChartGuard + .5F) / extent,
                               (r.y + kLightmapChartGuard + .5F) / extent};
    }
    return Result<std::uint32_t>::Ok(static_cast<std::uint32_t>(pages));
}

} // namespace duct::editor
