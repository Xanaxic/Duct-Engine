#include "engine/ui/editor_framework/editor_viewport_camera_tuning.h"

int main() {
    duct::editor::EditorViewportCameraTuning tuning{};
    duct::editor::ClampCameraTuning(tuning);
    return 0;
}
