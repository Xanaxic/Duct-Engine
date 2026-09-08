#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/editor_surfaces/editor_surface_availability.h"

namespace duct::editor {

struct PaneAvailabilityContext;
struct PaneDrawContext;

class IPaneProvider {
  public:
    virtual ~IPaneProvider() = default;

    [[nodiscard]] virtual auto
    EvaluateAvailability(const PaneAvailabilityContext& context) const
        -> Result<SurfaceAvailability> = 0;
    [[nodiscard]] virtual auto Draw(const PaneDrawContext& context) const -> Result<void> = 0;
};

} // namespace duct::editor
