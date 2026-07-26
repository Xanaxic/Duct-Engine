#pragma once

#include "probe_common.h"

namespace duct::multi_window_probe {

[[nodiscard]] auto CreateD3D12MultiWindowProbe(std::span<ProbeWindow> windows,
                                               bool enableValidation)
    -> Result<std::unique_ptr<ProbePresentationBackend>>;

} // namespace duct::multi_window_probe
