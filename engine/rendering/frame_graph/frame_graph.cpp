#include "frame_graph.h"

#include "engine/core/log/log.h"
#include "engine/rendering/rhi/rhi_device.h"

#include <string>
#include <unordered_set>
#include <utility>

namespace duct {
namespace frame_graph {

auto FrameGraph::AddPass(PassDesc desc) -> PassHandle {
    const PassHandle handle = static_cast<PassHandle>(passes_.size());
    passes_.push_back(std::move(desc));
    compiled_ = false;
    return handle;
}

auto FrameGraph::Compile() -> Result<void> {
    if (passes_.empty()) {
        DUCT_LOG_DEBUG(duct::log::Category{"FrameGraph"}, "Compile: no passes to compile");
        compiled_ = true;
        return Result<void>::Ok();
    }

    std::unordered_set<std::string> nameSet;
    for (std::size_t i = 0; i < passes_.size(); ++i) {
        const auto& pass = passes_[i];

        // Validate pass name
        if (pass.name.empty()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "FrameGraph::Compile: pass[" + std::to_string(i) +
                                     "] has empty name");
        }

        // Validate no duplicate names
        if (nameSet.contains(pass.name)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "FrameGraph::Compile: duplicate pass name '" +
                                     pass.name + "'");
        }
        nameSet.insert(pass.name);

        // Validate callback is not null
        if (!pass.execute) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "FrameGraph::Compile: pass '" + pass.name +
                                     "' has null callback");
        }
    }

    compiled_ = true;
    DUCT_LOG_INFO(duct::log::Category{"FrameGraph"},
                  "Compiled %zu passes", passes_.size());
    return Result<void>::Ok();
}

auto FrameGraph::Execute(rhi::RHIDevice& device) -> Result<void> {
    if (!compiled_) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraph::Execute: graph must be compiled before execution");
    }

    for (const auto& pass : passes_) {
        DUCT_LOG_DEBUG(duct::log::Category{"FrameGraph"},
                       "Executing pass: %s", pass.name.c_str());

        auto result = pass.execute(device);
        if (result.IsErr()) {
            DUCT_LOG_ERROR(duct::log::Category{"FrameGraph"},
                           "Pass '%s' failed: %.*s",
                           pass.name.c_str(),
                           static_cast<int>(result.GetMessage().size()),
                           result.GetMessage().data());
            return Result<void>::Err(result.GetError(),
                                     "FrameGraph: pass '" + pass.name + "' failed: " +
                                     std::string(result.GetMessage()));
        }
    }

    return Result<void>::Ok();
}

void FrameGraph::Reset() {
    passes_.clear();
    compiled_ = false;
}

} // namespace frame_graph
} // namespace duct
