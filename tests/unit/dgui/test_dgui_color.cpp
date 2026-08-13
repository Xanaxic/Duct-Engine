#include "engine/ui/dgui/dgui_color.h"

#include <gtest/gtest.h>

TEST(DguiColor, WithAlphaReplacesAlphaByteAndKeepsRgb) {
    constexpr duct::dgui::DguiColor kPacked = 0x11223344U;
    EXPECT_EQ(duct::dgui::WithAlpha(kPacked, 0), 0x00223344U);
    EXPECT_EQ(duct::dgui::WithAlpha(kPacked, 255), 0xFF223344U);
    EXPECT_EQ(duct::dgui::WithAlpha(kPacked, 96), 0x60223344U);
}
