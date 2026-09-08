#include "engine/ui/editor_surfaces/editor_status_bar_surface.h"

#include <gtest/gtest.h>

#include <array>

namespace {

using namespace duct::editor;

TEST(EditorStatusBarContract, AcceptsStableSegmentsAndReadiness) {
    constexpr std::array left{
        StatusBarSegmentModel{"selection", "1 Object Selected",
                                    StatusBarTextTone::Secondary},
        StatusBarSegmentModel{"tool", "Select", StatusBarTextTone::Muted},
    };
    constexpr std::array right{
        StatusBarSegmentModel{"renderer", "Vulkan 1.3", StatusBarTextTone::Subdued},
    };

    EXPECT_TRUE(ValidateStatusBarModel({.leftSegments = left,
                                              .rightSegments = right,
                                              .readinessLabel = "Editor Ready",
                                              .readinessTone = StatusBarReadinessTone::Ready})
                    .IsOk());
}

TEST(EditorStatusBarContract, RejectsIncompleteAndDuplicateSegments) {
    constexpr std::array incomplete{
        StatusBarSegmentModel{"", "Select", StatusBarTextTone::Muted},
    };
    EXPECT_TRUE(
        ValidateStatusBarModel({.leftSegments = incomplete, .readinessLabel = "Editor Ready"})
            .IsErr());

    constexpr std::array left{
        StatusBarSegmentModel{"shared", "Select", StatusBarTextTone::Muted},
    };
    constexpr std::array right{
        StatusBarSegmentModel{"shared", "144 FPS", StatusBarTextTone::Standard},
    };
    EXPECT_TRUE(
        ValidateStatusBarModel(
            {.leftSegments = left, .rightSegments = right, .readinessLabel = "Editor Ready"})
            .IsErr());
    EXPECT_TRUE(ValidateStatusBarModel({}).IsErr());
}

TEST(EditorStatusBarContract, RejectsUnknownToneValues) {
    constexpr std::array segments{
        StatusBarSegmentModel{"status", "Status", static_cast<StatusBarTextTone>(255)},
    };
    EXPECT_TRUE(
        ValidateStatusBarModel({.leftSegments = segments, .readinessLabel = "Editor Ready"})
            .IsErr());
    EXPECT_TRUE(ValidateStatusBarModel(
                    {.readinessLabel = "Editor Ready",
                     .readinessTone = static_cast<StatusBarReadinessTone>(255)})
                    .IsErr());
}

} // namespace
