#include "engine/core/math/constants.h"
#include "engine/ui/editor_widgets/duct_number_field.h"
#include "tests/shared/ui_draw_test_support.h"
#include "tests/unit/dgui/dgui_test_frame.h"

#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <limits>
#include <optional>
#include <string_view>

namespace {
using namespace duct;

class NumberFieldTest : public ::testing::Test {
  protected:
    void SetUp() override {
        ASSERT_TRUE(support.Initialize().IsOk());
        ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    }
    void Draw() {
        dgui::test::ImGuiWindowScope window{"number fields", 400, 220};
        auto frameResult = dgui::test::BeginFrame(runtime, support.ui);
        ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
        auto frame = std::move(frameResult).Unwrap();
        auto canvasResult = dgui::Canvas::Create(frame);
        ASSERT_TRUE(canvasResult.IsOk());
        auto canvas = std::move(canvasResult).Unwrap();
        constexpr std::array ids{"number.x", "number.y", "number.z", "number.next"};
        for (std::size_t index = 0; index < values.size(); ++index) {
            auto field = desc;
            field.id = {.value = ids[index]};
            const float y = 30 + static_cast<float>(index) * 24;
            field.rect = {{20, y}, {150, y + 20}};
            field.value = values[index];
            auto result = editor_widgets::NumberField(frame.Context(), canvas, field);
            ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
            edits[index] = result.Unwrap();
            if (edits[index].interaction.edited || edits[index].cancelled)
                values[index] = edits[index].value;
        }
        ASSERT_TRUE(frame.End().IsOk());
    }
    void Move(float x, float y = 40) {
        dgui::test::QueueMousePosition(x, y);
        Draw();
    }
    void Press() {
        dgui::test::QueuePrimaryMouseButton(true);
        Draw();
    }
    void Release() {
        dgui::test::QueuePrimaryMouseButton(false);
        Draw();
    }
    void Key(ImGuiKey key, bool down) {
        dgui::test::QueueKey(key, down);
        Draw();
    }
    void Type(std::string_view text) {
        dgui::test::QueueText(text);
        Draw();
    }
    void Edit(std::string_view text) {
        Draw();
        Move(50);
        Press();
        Release();
        ASSERT_TRUE(edits[0].textEditing);
        Type(text);
        Key(ImGuiKey_Enter, true);
        Key(ImGuiKey_Enter, false);
    }
    dgui::test::ImGuiContextGuard native{400, 240};
    tests::ui_draw::Context support;
    dgui::Runtime runtime;
    editor_widgets::NumberFieldDesc desc{};
    std::array<double, 4> values{1, 2, 3, 4};
    std::array<dgui::NumberEditResult, 4> edits{};
};

TEST_F(NumberFieldTest, ClickAndExactlyThreePixelsEnterNativeTextWithSelectAll) {
    Draw();
    Move(50);
    Press();
    Move(53);
    Release();
    ASSERT_TRUE(edits[0].textEditing);
    EXPECT_EQ(ImGui::GetMouseCursor(), ImGuiMouseCursor_TextInput);
    Type("42");
    EXPECT_DOUBLE_EQ(values[0], 42);
}

TEST_F(NumberFieldTest, DragStartsOnlyAboveThreeLogicalPixelsAndContinuesOutsideField) {
    Draw();
    Move(50);
    Press();
    Move(53);
    EXPECT_DOUBLE_EQ(values[0], 1);
    Move(54);
    EXPECT_NEAR(values[0], 1.04, 1e-7);
    Move(250);
    EXPECT_NEAR(values[0], 3.0, 1e-7);
    EXPECT_EQ(ImGui::GetMouseCursor(), ImGuiMouseCursor_ResizeEW);
    Release();
    EXPECT_TRUE(edits[0].committed);
    EXPECT_FALSE(edits[0].textEditing);
}

TEST_F(NumberFieldTest, ShiftChangesOnlySubsequentMotionAtOneTenthSpeed) {
    Draw();
    Move(50);
    Press();
    Move(60);
    const double beforeShift = values[0];
    Key(ImGuiMod_Shift, true);
    EXPECT_DOUBLE_EQ(values[0], beforeShift);
    Move(70);
    EXPECT_NEAR(values[0], 1.11, 1e-7);
    Key(ImGuiMod_Shift, false);
    EXPECT_NEAR(values[0], 1.11, 1e-7);
    Move(80);
    EXPECT_NEAR(values[0], 1.21, 1e-7);
}

TEST_F(NumberFieldTest, ControlSnapsPresentationAndReleaseRestoresRawWithoutAccumulatedError) {
    values[0] = 1.033;
    Draw();
    Move(50);
    Press();
    Move(58);
    const double raw = values[0];
    EXPECT_NEAR(raw, 1.113, 1e-7);
    for (int index = 0; index < 10; ++index) {
        Key(ImGuiMod_Ctrl, true);
        EXPECT_FLOAT_EQ(static_cast<float>(values[0]), 1.1F);
        Key(ImGuiMod_Ctrl, false);
        EXPECT_DOUBLE_EQ(values[0], raw);
    }
    Key(ImGuiMod_Shift, true);
    Key(ImGuiMod_Ctrl, true);
    Move(98);
    EXPECT_NEAR(values[0], 1.2, 1e-7);
    Key(ImGuiMod_Ctrl, false);
    EXPECT_NEAR(values[0], 1.153, 1e-7);
}

TEST_F(NumberFieldTest, MeterDragUsesRangeAndShiftPrecision) {
    desc.showMeter = true;
    desc.minimum = 0;
    desc.maximum = 16;
    values[0] = 0;
    Draw();
    Move(50);
    Press();
    Move(180);
    EXPECT_NEAR(values[0], 8., 1e-7);
    Key(ImGuiMod_Shift, true);
    Move(310);
    EXPECT_FLOAT_EQ(static_cast<float>(values[0]), 8.8F);
    Release();
    EXPECT_TRUE(edits[0].committed);
}

TEST_F(NumberFieldTest, MeterDrawsOnlyAThinTrackInsideTheNumberField) {
    desc.showMeter = true;
    desc.minimum = 0;
    desc.maximum = 4;
    Draw();
    const auto count = dgui::test::WindowDrawListVertexCount("number fields");
    ASSERT_TRUE(count);
    bool track = false;
    bool quarterFill = false;
    for (std::size_t i = 0; i + 4 <= *count; ++i) {
        const auto q = dgui::test::WindowDrawListQuadAt("number fields", i);
        if (q->topLeft.x == 22 && q->topLeft.y == 47 && q->bottomLeft.y == 49) {
            track |= q->topRight.x == 148;
            quarterFill |= q->topRight.x == 53.5F;
        }
    }
    EXPECT_TRUE(track);
    EXPECT_TRUE(quarterFill);
}

TEST_F(NumberFieldTest, MetresAndDegreesUseTheirContractualRatesAndSnapSteps) {
    desc.unit = editor_widgets::NumberUnit::Degrees;
    Draw();
    Move(50);
    Press();
    Move(70);
    EXPECT_NEAR(values[0], 5, 1e-7);
    Move(74);
    Key(ImGuiMod_Ctrl, true);
    EXPECT_DOUBLE_EQ(values[0], 5);
    Release();
    Key(ImGuiMod_Ctrl, false);
    desc.unit = editor_widgets::NumberUnit::Metres;
    Move(50, 64);
    Press();
    Move(70, 64);
    EXPECT_NEAR(values[1], 2.2, 1e-7);
}

TEST_F(NumberFieldTest, IntegersAccumulateFractionalMotionBeforeRoundingAndClamp) {
    desc.integer = true;
    desc.minimum = 0;
    desc.maximum = 2;
    Draw();
    Move(50);
    Press();
    for (float x = 51; x <= 60; ++x)
        Move(x);
    EXPECT_DOUBLE_EQ(values[0], 2);
    Move(150);
    EXPECT_DOUBLE_EQ(values[0], 2);
}

TEST_F(NumberFieldTest, RadianPropertiesUseDegreeTextAndRetainTheirSourceUnits) {
    desc.unit = editor_widgets::NumberUnit::Radians;
    values[0] = static_cast<double>(math::kPi / 4);
    Edit("90°");
    EXPECT_FLOAT_EQ(static_cast<float>(values[0]), math::kPi / 2);
}

TEST_F(NumberFieldTest, IntegerLimitsStayExactBeyondFloatPrecision) {
    desc.integer = true;
    Edit("2147483648");
    EXPECT_DOUBLE_EQ(values[0], 2147483647.0);
    Edit("-2147483649");
    EXPECT_DOUBLE_EQ(values[0], -2147483648.0);
}

class NumberCancelTest : public NumberFieldTest, public ::testing::WithParamInterface<bool> {};
TEST_P(NumberCancelTest, DragCancelRestoresPressTimeValueWithoutCommit) {
    Draw();
    Move(50);
    Press();
    Move(100);
    ASSERT_GT(values[0], 1);
    if (GetParam())
        Key(ImGuiKey_Escape, true);
    else {
        ImGui::GetIO().AddMouseButtonEvent(1, true);
        Draw();
    }
    EXPECT_TRUE(edits[0].cancelled);
    EXPECT_FALSE(edits[0].committed);
    EXPECT_DOUBLE_EQ(values[0], 1);
    Release();
    EXPECT_FALSE(edits[0].committed);
    EXPECT_FALSE(edits[0].textEditing);
}
INSTANTIATE_TEST_SUITE_P(EscapeAndRightButton, NumberCancelTest, ::testing::Bool());

TEST_F(NumberFieldTest, TabCommitsAndTraversesForwardAndBackwardInSubmissionOrder) {
    Draw();
    Move(50);
    Press();
    Release();
    Type("10");
    Key(ImGuiKey_Tab, true);
    Key(ImGuiKey_Tab, false);
    EXPECT_DOUBLE_EQ(values[0], 10);
    EXPECT_TRUE(edits[1].textEditing);
    Key(ImGuiKey_Tab, true);
    Key(ImGuiKey_Tab, false);
    EXPECT_TRUE(edits[2].textEditing);
    Key(ImGuiKey_Tab, true);
    Key(ImGuiKey_Tab, false);
    EXPECT_TRUE(edits[3].textEditing);
    Key(ImGuiMod_Shift, true);
    Key(ImGuiKey_Tab, true);
    Key(ImGuiKey_Tab, false);
    EXPECT_TRUE(edits[2].textEditing);
}

TEST_F(NumberFieldTest, TextEscapeRestoresOriginalAndOutsideClickCommits) {
    Draw();
    Move(50);
    Press();
    Release();
    Type("42");
    Key(ImGuiKey_Escape, true);
    EXPECT_TRUE(edits[0].cancelled);
    EXPECT_DOUBLE_EQ(values[0], 1);
    Key(ImGuiKey_Escape, false);
    Move(50);
    Press();
    Release();
    Type("21");
    Move(200, 180);
    Press();
    EXPECT_DOUBLE_EQ(values[0], 21);
    EXPECT_TRUE(edits[0].committed);
}

TEST_F(NumberFieldTest, TextClampsAtBothHintBoundsAndRoundsInteger) {
    desc.minimum = -2;
    desc.maximum = 5;
    desc.integer = true;
    Edit("8.3");
    EXPECT_DOUBLE_EQ(values[0], 5);
    Edit("-8.3");
    EXPECT_DOUBLE_EQ(values[0], -2);
    Edit("2.6");
    EXPECT_DOUBLE_EQ(values[0], 3);
}

TEST_F(NumberFieldTest, StrictTextBoundsRejectRatherThanClampAndRestoreTheEdit) {
    desc.minimum = 0;
    desc.maximum = 4;
    desc.rejectOutOfRangeText = true;
    Draw();
    Move(50);
    Press();
    Release();
    ASSERT_TRUE(edits[0].textEditing);
    Type("3");
    EXPECT_DOUBLE_EQ(values[0], 3);
    Key(ImGuiKey_LeftCtrl, true);
    Key(ImGuiKey_A, true);
    Key(ImGuiKey_A, false);
    Key(ImGuiKey_LeftCtrl, false);
    Type("4.1");
    Key(ImGuiKey_Enter, true);
    EXPECT_TRUE(edits[0].cancelled);
    EXPECT_DOUBLE_EQ(values[0], 1);
    Key(ImGuiKey_Enter, false);
    Edit("-0.1");
    EXPECT_DOUBLE_EQ(values[0], 1);
    Edit("4");
    EXPECT_DOUBLE_EQ(values[0], 4);
}

TEST_F(NumberFieldTest, DisabledAndWheelNeverActivateOrChangeTheNumber) {
    desc.disabled = true;
    Draw();
    Move(50);
    Press();
    Move(100);
    Release();
    EXPECT_FALSE(edits[0].interaction.hovered);
    EXPECT_FALSE(edits[0].textEditing);
    EXPECT_DOUBLE_EQ(values[0], 1);
    desc.disabled = false;
    ImGui::GetIO().AddMouseWheelEvent(0, 2);
    Draw();
    EXPECT_DOUBLE_EQ(values[0], 1);
}

struct ParseCase {
    std::string_view text;
    editor_widgets::NumberUnit unit;
    double expected;
};
class NumberParseTest : public NumberFieldTest, public ::testing::WithParamInterface<ParseCase> {};
TEST_P(NumberParseTest, ParsesOnlyDecimalNumbersAndTheFieldsOwnUnit) {
    desc.unit = GetParam().unit;
    Edit(GetParam().text);
    EXPECT_DOUBLE_EQ(values[0], GetParam().expected);
}
INSTANTIATE_TEST_SUITE_P(
    DecimalGrammar, NumberParseTest,
    ::testing::Values(ParseCase{"  +2.5e1 m  ", editor_widgets::NumberUnit::Metres, 25},
                      ParseCase{"-45°", editor_widgets::NumberUnit::Degrees, -45},
                      ParseCase{".25", editor_widgets::NumberUnit::None, 0.25},
                      ParseCase{"2.", editor_widgets::NumberUnit::None, 2},
                      ParseCase{"1 + 2", editor_widgets::NumberUnit::None, 1},
                      ParseCase{"0x2", editor_widgets::NumberUnit::None, 1},
                      ParseCase{"NaN", editor_widgets::NumberUnit::None, 1},
                      ParseCase{"inf", editor_widgets::NumberUnit::None, 1},
                      ParseCase{"1e500", editor_widgets::NumberUnit::None, 1},
                      ParseCase{"2°", editor_widgets::NumberUnit::Metres, 1},
                      ParseCase{"2m", editor_widgets::NumberUnit::None, 1},
                      ParseCase{" ", editor_widgets::NumberUnit::None, 1},
                      ParseCase{"1e", editor_widgets::NumberUnit::None, 1}));
class NonfiniteNumberTest : public NumberFieldTest, public ::testing::WithParamInterface<double> {};

TEST_P(NonfiniteNumberTest, IgnoresDragAndWheelButClickCanReplaceTheWholeValue) {
    values[0] = GetParam();
    desc.unit = editor_widgets::NumberUnit::Metres;
    Draw();
    const auto font =
        support.theme.Current()->fonts[static_cast<std::size_t>(ui_theme::FontRole::Body)];
    const auto label = std::isnan(GetParam()) ? "NaN" : GetParam() > 0 ? "Inf" : "-Inf";
    const auto records =
        dgui::test::RecordWindowLabelDrawCommands(label, font.sizePx, "number fields");
    ASSERT_EQ(records.size(), 1U);
    const auto warning = dgui::PackColor(
        support.theme.Current()->colors[static_cast<std::size_t>(ui_theme::ColorRole::Warning)]);
    EXPECT_EQ(records.front().textColor, warning);

    Move(50);
    EXPECT_NE(ImGui::GetMouseCursor(), ImGuiMouseCursor_ResizeEW);
    Press();
    EXPECT_FALSE(edits[0].interaction.pressed);
    Move(90);
    EXPECT_FALSE(edits[0].interaction.edited);
    Release();
    EXPECT_FALSE(edits[0].committed);
    EXPECT_FALSE(edits[0].cancelled);
    EXPECT_FALSE(edits[0].textEditing);
    ImGui::GetIO().AddMouseWheelEvent(0, 1);
    Draw();
    EXPECT_FALSE(edits[0].interaction.edited);
    Edit("2.5 m");
    EXPECT_DOUBLE_EQ(values[0], 2.5);
}

TEST_P(NonfiniteNumberTest, InvalidTextOrEscapeRestoresTheNonfiniteOriginal) {
    for (const bool escape : {false, true}) {
        values[0] = GetParam();
        Draw();
        Move(50);
        Press();
        Release();
        ASSERT_TRUE(edits[0].textEditing);
        Type(escape ? "42" : "garbage");
        Key(escape ? ImGuiKey_Escape : ImGuiKey_Enter, true);
        EXPECT_TRUE(edits[0].cancelled);
        EXPECT_FALSE(edits[0].committed);
        if (std::isnan(GetParam()))
            EXPECT_TRUE(std::isnan(values[0]));
        else
            EXPECT_DOUBLE_EQ(values[0], GetParam());
        Key(escape ? ImGuiKey_Escape : ImGuiKey_Enter, false);
    }
}
INSTANTIATE_TEST_SUITE_P(DisplayValues, NonfiniteNumberTest,
                         ::testing::Values(std::numeric_limits<double>::quiet_NaN(),
                                           std::numeric_limits<double>::infinity(),
                                           -std::numeric_limits<double>::infinity()));
} // namespace
