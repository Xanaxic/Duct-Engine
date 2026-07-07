// Project Manager shared surface data model translation unit.
//
// The model header is pure-data (structs and enums only); this .cpp exists to
// provide a translation unit for future model helpers (e.g. conversions between
// model types and controller types) and to keep the surface .cpp focused on
// visual implementation.

#include "engine/ui/editor_surfaces/project_manager_surface_model.h"

namespace duct::editor::ui {

// Model helpers (conversions, validation, etc.) will be added here as the
// surface gains shared logic that belongs with the data model rather than the
// visual implementation.

} // namespace duct::editor::ui
