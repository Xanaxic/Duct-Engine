#include "product_render_frame_driver.h"

#include "engine/application/internal/application_internal.h"
#include "engine/application/internal/render_frame_transaction.h"
#include "engine/application/product_render_frame_driver_detail.h"

#include "engine/core/error/error_code.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"

#include <utility>

namespace duct::app::product_render_runtime {

auto detail::RunProductRenderFrame(rhi::RHIDevice& device,
                                   RenderPathRuntimeContract& renderPathRuntime,
                                   EngineContext& context) -> Result<RenderFrameCompletion> {
    if (context.gpuRuntime != nullptr && !device.IsDeviceLost()) {
        context.gpuRuntime->CollectRetired();
    }
    auto transaction = RenderFrameTransaction::Begin(device, renderPathRuntime, context);
    if (transaction.IsErr()) {
        return Result<RenderFrameCompletion>::Err(std::move(transaction).TakeError());
    }
    auto completion = std::move(transaction).Unwrap().Run();
    if (completion.IsErr()) {
        return completion;
    }

    if (auto* supplemental = renderPathRuntime.SupplementalPresentation();
        supplemental != nullptr) {
        auto retirement =
            supplemental->ServiceSupplementalPresentationRetirementsAtSafePoint(context);
        if (retirement.IsErr()) {
            return Result<RenderFrameCompletion>::Err(
                std::move(retirement)
                    .TakeError()
                    .WithContext("Supplemental presentation runtime retirement safe point failed"));
        }
    }
    return completion;
}

auto RenderOneFrame(Application& app) -> Result<RenderFrameCompletion> {
    auto& impl = *app.impl_;
    if (!impl.rhiDevice_) {
        return Result<RenderFrameCompletion>::Ok(RenderFrameNoRenderDevice{});
    }
    if (!impl.renderPathRuntime_) {
        return Result<RenderFrameCompletion>::Err(
            ErrorCode::InvalidData, "Product render frame requires an explicit render path",
            ErrorSubsystem::Application);
    }
    auto context = impl.BuildEngineContext();
    return detail::RunProductRenderFrame(*impl.rhiDevice_, *impl.renderPathRuntime_, context);
}

} // namespace duct::app::product_render_runtime
