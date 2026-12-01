#pragma once

#include "engine/application/render_path.h"
#include "engine/application/supplemental_presentation_path.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result.h"

#include <concepts>
#include <functional>
#include <memory>
#include <utility>
#include <variant>

namespace duct::rhi {
struct QueuePoint;
}

namespace duct::frame_graph {
struct CompilePlan;
}

namespace duct::app {

// Deliberately restricted to isolated labs and tests. Product render paths must select one of the
// managed profiles so lifecycle ownership is explicit at creation time.
struct LabTestFrameServices {};

struct ManagedImportedFrameServices {
    std::reference_wrapper<IFrameLifecyclePath> lifecycle;
};

struct ManagedPhysicalizedFrameServices {
    std::reference_wrapper<IFrameLifecyclePath> lifecycle;
    std::reference_wrapper<IFramePhysicalizationPath> physicalization;
};

using FrameServices = std::variant<LabTestFrameServices, ManagedImportedFrameServices,
                                   ManagedPhysicalizedFrameServices>;

// Move-only creation contract for one application render path and its closed frame-service
// profile. The owned path keeps every borrowed service reference stable for the contract lifetime.
class RenderPathRuntimeContract final {
  public:
    template <typename T>
        requires std::derived_from<T, IRenderPath>
    [[nodiscard]] static auto CreateLabOrTest(std::unique_ptr<T> path)
        -> Result<RenderPathRuntimeContract> {
        if (path == nullptr) {
            return Result<RenderPathRuntimeContract>::Err(
                ErrorCode::InvalidData, "Lab/test render path contract requires a valid path",
                ErrorSubsystem::Application);
        }
        ISupplementalPresentationPath* supplemental = nullptr;
        if constexpr (std::derived_from<T, ISupplementalPresentationPath>) {
            supplemental = static_cast<ISupplementalPresentationPath*>(path.get());
        }
        return Result<RenderPathRuntimeContract>::Ok(RenderPathRuntimeContract(
            std::unique_ptr<IRenderPath>(std::move(path)), LabTestFrameServices{}, supplemental));
    }

    template <typename T>
        requires std::derived_from<T, IRenderPath> && std::derived_from<T, IFrameLifecyclePath>
    [[nodiscard]] static auto CreateManagedImported(std::unique_ptr<T> path)
        -> Result<RenderPathRuntimeContract> {
        if (path == nullptr) {
            return Result<RenderPathRuntimeContract>::Err(
                ErrorCode::InvalidData,
                "Managed imported render path contract requires a valid path",
                ErrorSubsystem::Application);
        }
        auto& lifecycle = static_cast<IFrameLifecyclePath&>(*path);
        ISupplementalPresentationPath* supplemental = nullptr;
        if constexpr (std::derived_from<T, ISupplementalPresentationPath>) {
            supplemental = static_cast<ISupplementalPresentationPath*>(path.get());
        }
        return Result<RenderPathRuntimeContract>::Ok(RenderPathRuntimeContract(
            std::unique_ptr<IRenderPath>(std::move(path)),
            ManagedImportedFrameServices{.lifecycle = std::ref(lifecycle)}, supplemental));
    }

    template <typename T>
        requires std::derived_from<T, IRenderPath> && std::derived_from<T, IFrameLifecyclePath> &&
                 std::derived_from<T, IFramePhysicalizationPath>
    [[nodiscard]] static auto CreateManagedPhysicalized(std::unique_ptr<T> path)
        -> Result<RenderPathRuntimeContract> {
        if (path == nullptr) {
            return Result<RenderPathRuntimeContract>::Err(
                ErrorCode::InvalidData,
                "Managed physicalized render path contract requires a valid path",
                ErrorSubsystem::Application);
        }
        auto& lifecycle = static_cast<IFrameLifecyclePath&>(*path);
        auto& physicalization = static_cast<IFramePhysicalizationPath&>(*path);
        ISupplementalPresentationPath* supplemental = nullptr;
        if constexpr (std::derived_from<T, ISupplementalPresentationPath>) {
            supplemental = static_cast<ISupplementalPresentationPath*>(path.get());
        }
        return Result<RenderPathRuntimeContract>::Ok(RenderPathRuntimeContract(
            std::unique_ptr<IRenderPath>(std::move(path)),
            ManagedPhysicalizedFrameServices{.lifecycle = std::ref(lifecycle),
                                             .physicalization = std::ref(physicalization)},
            supplemental));
    }

    RenderPathRuntimeContract(RenderPathRuntimeContract&&) noexcept = default;
    auto operator=(RenderPathRuntimeContract&&) noexcept -> RenderPathRuntimeContract& = default;

    RenderPathRuntimeContract(const RenderPathRuntimeContract&) = delete;
    auto operator=(const RenderPathRuntimeContract&) -> RenderPathRuntimeContract& = delete;

    [[nodiscard]] auto Path() noexcept -> IRenderPath&;
    [[nodiscard]] auto Path() const noexcept -> const IRenderPath&;
    [[nodiscard]] auto Services() noexcept -> FrameServices&;
    [[nodiscard]] auto Services() const noexcept -> const FrameServices&;
    [[nodiscard]] auto SupplementalPresentation() noexcept -> ISupplementalPresentationPath*;
    [[nodiscard]] auto SupplementalPresentation() const noexcept
        -> const ISupplementalPresentationPath*;
    // Optional fault injection for the boundary between tracked auxiliary work and presentation.
    std::function<Result<void>(const rhi::QueuePoint&, const frame_graph::CompilePlan&)>
        beforePresentationAfterAuxiliary;

  private:
    RenderPathRuntimeContract(std::unique_ptr<IRenderPath> path, FrameServices services,
                              ISupplementalPresentationPath* supplementalPresentation);

    std::unique_ptr<IRenderPath> path_;
    FrameServices services_;
    ISupplementalPresentationPath* supplementalPresentation_ = nullptr;
};

} // namespace duct::app
