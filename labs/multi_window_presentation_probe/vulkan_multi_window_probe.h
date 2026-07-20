#pragma once

#include "probe_common.h"

namespace duct::multi_window_probe {

[[nodiscard]] auto CreateVulkanMultiWindowProbe(std::span<ProbeWindow> windows,
                                                bool enableValidation)
    -> Result<std::unique_ptr<ProbePresentationBackend>>;

} // namespace duct::multi_window_probe
