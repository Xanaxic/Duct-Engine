#include "engine/ui/editor_surfaces/editor_status_bar_surface.h"

#include <gtest/gtest.h>

#include <array>

namespace {

using namespace duct::editor;

TEST(EditorStatusBarContract, AcceptsStableSegmentsAndReadiness) {
    constexpr std::array left{
        EditorStatusBarSegmentModel{"selection", "1 Object Selected",
                                    EditorStatusBarTextTone::Secondary},
        EditorStatusBarSegmentModel{"tool", "Select", EditorStatusBarTextTone::Muted},
    };
    constexpr std::array right{
        EditorStatusBarSegmentModel{"renderer", "Vulkan 1.3", EditorStatusBarTextTone::Subdued},
    };

    EXPECT_TRUE(ValidateEditorStatusBarModel({.leftSegments = left,
                                              .rightSegments = right,
                                              .readinessLabel = "Editor Ready",
                                              .readinessTone = EditorStatusBarReadinessTone::Ready})
                    .IsOk());
}

TEST(EditorStatusBarContract, RejectsIncompleteAndDuplicateSegments) {
    constexpr std::array incomplete{
        EditorStatusBarSegmentModel{"", "Select", EditorStatusBarTextTone::Muted},
    };
    EXPECT_TRUE(
        ValidateEditorStatusBarModel({.leftSegments = incomplete, .readinessLabel = "Editor Ready"})
            .IsErr());

    constexpr std::array left{
        EditorStatusBarSegmentModel{"shared", "Select", EditorStatusBarTextTone::Muted},
    };
    constexpr std::array right{
        EditorStatusBarSegmentModel{"shared", "144 FPS", EditorStatusBarTextTone::Standard},
    };
    EXPECT_TRUE(
        ValidateEditorStatusBarModel(
            {.leftSegments = left, .rightSegments = right, .readinessLabel = "Editor Ready"})
            .IsErr());
    EXPECT_TRUE(ValidateEditorStatusBarModel({}).IsErr());
}

TEST(EditorStatusBarContract, RejectsUnknownToneValues) {
    constexpr std::array segments{
        EditorStatusBarSegmentModel{"status", "Status", static_cast<EditorStatusBarTextTone>(255)},
    };
    EXPECT_TRUE(
        ValidateEditorStatusBarModel({.leftSegments = segments, .readinessLabel = "Editor Ready"})
            .IsErr());
    EXPECT_TRUE(ValidateEditorStatusBarModel(
                    {.readinessLabel = "Editor Ready",
                     .readinessTone = static_cast<EditorStatusBarReadinessTone>(255)})
                    .IsErr());
}

} // namespace
