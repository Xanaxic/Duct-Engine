#include "prepared_render_frame_cleanup.h"

#include "engine/rendering/render_core/render_frame_lifecycle.h"

#include <cstddef>
#include <string>
#include <utility>

namespace duct::app::detail {

namespace {

void AppendFailure(std::vector<Error>& failures, Result<void> result, std::string context) {
    if (result.IsErr()) {
        failures.push_back(std::move(result).TakeError().WithContext(std::move(context)));
    }
}

[[nodiscard]] auto AggregateFailures(std::vector<Error> failures) -> Result<void> {
    if (failures.empty()) {
        return Result<void>::Ok();
    }
    auto root = std::move(failures.front());
    for (std::size_t index = 1; index < failures.size(); ++index) {
        root = std::move(root).WithRelated(std::move(failures[index]));
    }
    return Result<void>::Err(std::move(root));
}

} // namespace

auto CompletePreparedRenderFrameAbort(render::RenderFrameLifecycle& lifecycle,
                                      render::RenderFrameSerial serial,
                                      std::vector<Error> subordinateFailures,
                                      std::string_view ownerName) -> Result<void> {
    auto retired = lifecycle.RetireFrame(serial);
    const bool retirementSucceeded = retired.IsOk();
    AppendFailure(subordinateFailures, std::move(retired),
                  std::string(ownerName) + " lifecycle retirement failed");

    if (retirementSucceeded && subordinateFailures.empty()) {
        auto canceled = lifecycle.CancelUnsubmittedFrame(serial);
        AppendFailure(subordinateFailures, std::move(canceled),
                      std::string(ownerName) + " unsubmitted-frame cancellation failed");
    }

    if (!subordinateFailures.empty()) {
        auto terminal = lifecycle.NotifyDeviceLost(
            std::string(ownerName) + " prepared-frame cleanup could not prove safe reuse");
        AppendFailure(subordinateFailures, std::move(terminal),
                      std::string(ownerName) + " terminal lifecycle transition failed");
    }

    return AggregateFailures(std::move(subordinateFailures));
}

} // namespace duct::app::detail
