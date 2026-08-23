#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/editor_surfaces/editor_surface_availability.h"

namespace duct::editor {

struct EditorPaneAvailabilityContext;
struct EditorPaneDrawContext;

class IEditorPaneProvider {
  public:
    virtual ~IEditorPaneProvider() = default;

    [[nodiscard]] virtual auto
    EvaluateAvailability(const EditorPaneAvailabilityContext& context) const
        -> Result<EditorSurfaceAvailability> = 0;
    [[nodiscard]] virtual auto Draw(const EditorPaneDrawContext& context) const -> Result<void> = 0;
};

} // namespace duct::editor
