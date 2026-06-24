// ImGuizmo v1.89 — vendored stub (Duct Engine PR 9)
//
// This is a minimal stub that provides the API surface used by
// engine/ui/editor_widgets/editor_gizmo.cpp and
// engine/ui/editor_widgets/editor_view_gizmo.cpp.
//
// REPLACE with the real ImGuizmo source before building:
//   https://github.com/CedricGuillemet/ImGuizmo
//   commit: pin at integration time per docs/engineering/ui-vendor-matrix.md
//
// Pin the commit here once fetched:
//   PINNED_COMMIT: <fill at integration time>

#pragma once

struct ImDrawList;
struct ImGuiContext;

namespace ImGuizmo {

enum OPERATION {
    TRANSLATE   = (1u << 0),
    ROTATE      = (1u << 1),
    SCALE       = (1u << 2),
    SCALEU      = (1u << 3),
    UNIVERSAL   = TRANSLATE | ROTATE | SCALEU,
};

enum MODE {
    LOCAL = 0,
    WORLD,
};

struct Style {
    float TranslationLineThickness   = 3.0f;
    float TranslationLineArrowSize   = 6.0f;
    float RotationLineThickness      = 2.0f;
    float RotationOuterLineThickness = 3.0f;
    float ScaleLineThickness         = 3.0f;
    float ScaleLineCircleSize        = 6.0f;
    float HatchedAxisLineThickness   = 0.0f;
    float CenterCircleSize           = 6.0f;

    bool  AntialiasedLines           = true;

    // Colors — in RGBA float order matching ImVec4
    float Colors[7][4] = {};
};

// gizmo color indices
static constexpr int DIRECTION_X   = 0;
static constexpr int DIRECTION_Y   = 1;
static constexpr int DIRECTION_Z   = 2;
static constexpr int PLANE_X       = 3;
static constexpr int PLANE_Y       = 4;
static constexpr int PLANE_Z       = 5;
static constexpr int SELECTION     = 6;

// ---- Lifecycle ----
void SetImGuiContext(ImGuiContext* ctx);
void BeginFrame();

// ---- Viewport setup (must call once per frame before Manipulate/DrawCubes) ----
void SetDrawlist(ImDrawList* drawlist = nullptr);
void SetRect(float x, float y, float width, float height);

// ---- Gizmo query ----
bool IsOver();
bool IsUsing();

// ---- Core manipulate ----
// view, proj, matrix are column-major 4x4 (float[16]).
// Returns true if matrix was changed.
bool Manipulate(const float* view, const float* projection, OPERATION operation, MODE mode,
                float* matrix, float* deltaMatrix = nullptr,
                const float* snap = nullptr, const float* localBounds = nullptr,
                const float* boundsSnap = nullptr);

// ---- View gizmo ----
// view is column-major 4x4.  size is the widget size in pixels.
// Returns true if the view changed (clicked).
bool ViewManipulate(float* view, float length, float pos_x, float pos_y,
                    float size_x, float size_y, unsigned int backgroundColor);

// ---- Style access ----
Style& GetStyle();

} // namespace ImGuizmo
