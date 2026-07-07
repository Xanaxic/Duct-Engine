#pragma once

// UI Lab Project Manager fixture harness.
//
// Builds a ProjectManagerSurfaceViewModel from UiLabWorkspaceState mock data
// and applies the actions returned by the shared DrawProjectManagerSurface()
// back onto the mock state + action recorder. This lets the UI Lab Project
// Manager page render through the same shared surface as the product path,
// while the Lab only owns fixture data and the action log.
//
// The fixture never touches ProjectManagerController, native dialogs, file I/O,
// or RequestQuit — those are product-only concerns.

#include "engine/core/error/result.h"
#include "engine/ui/editor_surfaces/project_manager_surface_model.h"

namespace duct::ui_lab {

struct UiLabWorkspaceState;
struct UiLabWorkspaceSurfaceContext;

// Build a view model from the Lab mock state. The returned model references
// buffers owned by UiLabProjectManagerMockState (search/modal text inputs) and
// row/banner storage owned by the fixture call frame; the caller must keep
// both alive across the DrawProjectManagerSurface() call.
[[nodiscard]] auto BuildProjectManagerLabViewModel(UiLabWorkspaceState& state)
    -> editor::ui::ProjectManagerSurfaceViewModel;

// Apply a single action returned by the shared surface to the Lab mock state
// and record it into the action recorder.
void ApplyProjectManagerLabAction(UiLabWorkspaceState& state,
                                  const editor::ui::ProjectManagerAction& action);

// Render the Project Manager fixture surface: build the view model, call the
// shared DrawProjectManagerSurface(), drain returned actions into the fixture.
[[nodiscard]] auto DrawProjectManagerFixtureSurface(UiLabWorkspaceSurfaceContext& context)
    -> Result<void>;

} // namespace duct::ui_lab
