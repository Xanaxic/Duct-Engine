// Unit tests for editor_ui::PropertyRenderer.
//
// The Float3 path is intentionally covered with a callback accessor: reflected
// non-arithmetic fields such as duct::math::float3 must be read as their true C++ type
// before being converted to ImGui's float[3] widget buffer.

#include "engine/ui/editor_ui/property_renderer.h"

#include "engine/core/hash/stable_type_hash.h"
#include "engine/core/math/vec3.h"
#include "engine/core/reflection/type_registry.h"

#include <imgui.h>

#include <cstddef>
#include <cstdint>
#include <gtest/gtest.h>

namespace {

struct Float3Sample {
    duct::math::float3 position{1.0F, 2.0F, 3.0F};
};

enum class SignedShortMode : std::int16_t {
    Negative = -2,
    Positive = 7,
};

struct Enum16Sample {
    SignedShortMode mode = SignedShortMode::Negative;
};

enum class HighBitFlags : std::uint64_t {
    Low = 1,
    High = std::uint64_t{1} << 63U,
};

struct Enum64Sample {
    HighBitFlags flags = HighBitFlags::High;
};

class ImGuiFrameFixture {
  public:
    ImGuiFrameFixture() {
        context_ = ImGui::CreateContext();
        ImGui::SetCurrentContext(context_);

        ImGuiIO& io = ImGui::GetIO();
        io.DisplaySize = ImVec2(320.0F, 240.0F);
        io.DeltaTime = 1.0F / 60.0F;
        io.Fonts->AddFontDefault();

        unsigned char* pixels = nullptr;
        int width = 0;
        int height = 0;
        io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);

        ImGui::NewFrame();
        frameOpen_ = true;
    }

    ImGuiFrameFixture(const ImGuiFrameFixture&) = delete;
    auto operator=(const ImGuiFrameFixture&) -> ImGuiFrameFixture& = delete;

    ~ImGuiFrameFixture() {
        ImGui::SetCurrentContext(context_);
        if (frameOpen_) {
            ImGui::EndFrame();
        }
        ImGui::DestroyContext(context_);
    }

  private:
    ImGuiContext* context_ = nullptr;
    bool frameOpen_ = false;
};

[[nodiscard]] auto MakeFloat3ComponentDesc() -> duct::core::ComponentTypeDesc {
    duct::core::ComponentTypeDesc desc;
    desc.typeName = "Float3Sample";
    desc.typeHash = 0xF103;
    desc.size = sizeof(Float3Sample);
    desc.alignment = alignof(Float3Sample);
    desc.properties.push_back(duct::core::PropertyInfo{
        .name = "position",
        .offset = offsetof(Float3Sample, position),
        .size = sizeof(Float3Sample::position),
        .type = duct::core::PropertyType::Float3,
        .access = duct::core::MakePropertyAccessor<Float3Sample, duct::math::float3,
                                                   &Float3Sample::position>(),
    });
    return desc;
}

[[nodiscard]] auto MakeEnum16ComponentDesc(std::uint64_t enumHash)
    -> duct::core::ComponentTypeDesc {
    duct::core::ComponentTypeDesc desc;
    desc.typeName = "Enum16Sample";
    desc.typeHash = 0xE016;
    desc.size = sizeof(Enum16Sample);
    desc.alignment = alignof(Enum16Sample);
    desc.properties.push_back(duct::core::PropertyInfo{
        .name = "mode",
        .offset = offsetof(Enum16Sample, mode),
        .size = sizeof(Enum16Sample::mode),
        .type = duct::core::PropertyType::Enum,
        .access =
            duct::core::PropertyAccessor{
                .kind = duct::core::PropertyAccessKind::OffsetTrivialCopy,
            },
        .enumHash = enumHash,
    });
    return desc;
}

[[nodiscard]] auto MakeEnum64ComponentDesc(std::uint64_t enumHash)
    -> duct::core::ComponentTypeDesc {
    duct::core::ComponentTypeDesc desc;
    desc.typeName = "Enum64Sample";
    desc.typeHash = 0xE064;
    desc.size = sizeof(Enum64Sample);
    desc.alignment = alignof(Enum64Sample);
    desc.properties.push_back(duct::core::PropertyInfo{
        .name = "flags",
        .offset = offsetof(Enum64Sample, flags),
        .size = sizeof(Enum64Sample::flags),
        .type = duct::core::PropertyType::Enum,
        .access =
            duct::core::PropertyAccessor{
                .kind = duct::core::PropertyAccessKind::OffsetTrivialCopy,
            },
        .enumHash = enumHash,
    });
    return desc;
}

[[nodiscard]] auto MakeSignedShortModeEnumDesc(std::uint64_t enumHash) -> duct::core::EnumTypeDesc {
    duct::core::EnumTypeDesc desc;
    desc.enumHash = enumHash;
    desc.enumName = "tests::SignedShortMode";
    desc.underlyingSize = sizeof(SignedShortMode);
    desc.underlyingIsSigned = true;
    desc.values = {
        duct::core::EnumValueInfo{.name = "Negative", .rawValue = 0xFFFE},
        duct::core::EnumValueInfo{.name = "Positive", .rawValue = 7},
    };
    return desc;
}

[[nodiscard]] auto MakeHighBitFlagsEnumDesc(std::uint64_t enumHash) -> duct::core::EnumTypeDesc {
    duct::core::EnumTypeDesc desc;
    desc.enumHash = enumHash;
    desc.enumName = "tests::HighBitFlags";
    desc.isFlags = true;
    desc.underlyingSize = sizeof(HighBitFlags);
    desc.underlyingIsSigned = false;
    desc.values = {
        duct::core::EnumValueInfo{.name = "Low", .rawValue = 1},
        duct::core::EnumValueInfo{.name = "High", .rawValue = std::uint64_t{1} << 63U},
    };
    return desc;
}

TEST(PropertyRenderer, DrawsCallbackFloat3Property) {
    const auto desc = MakeFloat3ComponentDesc();
    ASSERT_EQ(desc.properties[0].access.kind, duct::core::PropertyAccessKind::Callback);

    ImGuiFrameFixture imgui;
    (void)imgui;
    Float3Sample sample;
    duct::core::TypeRegistry typeRegistry;
    duct::editor_ui::PropertyRenderer renderer;

    auto result = renderer.DrawComponent(desc, &sample, typeRegistry);
    ASSERT_TRUE(result.IsOk()) << result.GetMessage();

    auto reflected = desc.properties[0].GetValue<duct::math::float3>(&sample);
    ASSERT_TRUE(reflected.IsOk()) << reflected.GetMessage();
    EXPECT_FLOAT_EQ(reflected.Unwrap().x, 1.0F);
    EXPECT_FLOAT_EQ(reflected.Unwrap().y, 2.0F);
    EXPECT_FLOAT_EQ(reflected.Unwrap().z, 3.0F);
}

TEST(PropertyRenderer, DrawsSignedInt16EnumProperty) {
    const auto enumHash = duct::core::StableTypeHash("tests::SignedShortMode");
    duct::core::TypeRegistry typeRegistry;
    ASSERT_TRUE(typeRegistry.RegisterEnum(MakeSignedShortModeEnumDesc(enumHash)).IsOk());
    const auto desc = MakeEnum16ComponentDesc(enumHash);

    ImGuiFrameFixture imgui;
    (void)imgui;
    Enum16Sample sample;
    duct::editor_ui::PropertyRenderer renderer;

    auto result = renderer.DrawComponent(desc, &sample, typeRegistry);
    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
}

TEST(PropertyRenderer, DrawsUnsignedUint64HighBitEnumProperty) {
    const auto enumHash = duct::core::StableTypeHash("tests::HighBitFlags");
    duct::core::TypeRegistry typeRegistry;
    ASSERT_TRUE(typeRegistry.RegisterEnum(MakeHighBitFlagsEnumDesc(enumHash)).IsOk());
    const auto desc = MakeEnum64ComponentDesc(enumHash);

    ImGuiFrameFixture imgui;
    (void)imgui;
    Enum64Sample sample;
    duct::editor_ui::PropertyRenderer renderer;

    auto result = renderer.DrawComponent(desc, &sample, typeRegistry);
    ASSERT_TRUE(result.IsOk()) << result.GetMessage();

    auto metadata = typeRegistry.GetEnumType(enumHash);
    ASSERT_TRUE(metadata.IsOk());
    auto name = metadata.Unwrap().get().GetName(std::uint64_t{1} << 63U);
    ASSERT_TRUE(name.IsOk());
    EXPECT_EQ(name.Unwrap(), "High");
}

// Writeable DrawComponent overload: asserts the mutable contract where the
// returned pointer allows callers to modify the live component.

TEST(PropertyRendererWriteable, Float3NoInputDoesNotInvokeCallback) {
    ImGuiFrameFixture frame;
    (void)frame;

    Float3Sample sample;
    const auto desc = MakeFloat3ComponentDesc();
    duct::core::TypeRegistry typeRegistry;

    duct::editor_ui::PropertyRenderer renderer;
    int callbackCount = 0;
    auto callback = [&callbackCount](const duct::core::PropertyInfo&,
                                     const void*) -> duct::Result<void> {
        ++callbackCount;
        return duct::Result<void>::Ok();
    };

    auto result = renderer.DrawComponent(desc, &sample, typeRegistry, callback);
    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    EXPECT_EQ(callbackCount, 0);
}

TEST(PropertyRendererWriteable, NullInstanceIsInvalidData) {
    ImGuiFrameFixture frame;
    (void)frame;

    const auto desc = MakeFloat3ComponentDesc();
    duct::core::TypeRegistry typeRegistry;
    duct::editor_ui::PropertyRenderer renderer;
    auto callback = [](const duct::core::PropertyInfo&, const void*) -> duct::Result<void> {
        return duct::Result<void>::Ok();
    };

    auto result = renderer.DrawComponent(desc, nullptr, typeRegistry, callback);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
}

TEST(PropertyRendererWriteable, ReadOnlyPropertyDoesNotInvokeWriteCallback) {
    ImGuiFrameFixture frame;
    (void)frame;

    Float3Sample sample;
    auto desc = MakeFloat3ComponentDesc();
    desc.properties[0].hints = duct::core::PropertyHints::ReadOnly;
    ASSERT_FALSE(desc.properties[0].CanWrite());

    duct::core::TypeRegistry typeRegistry;
    duct::editor_ui::PropertyRenderer renderer;
    int callbackCount = 0;
    auto callback = [&callbackCount](const duct::core::PropertyInfo&,
                                     const void*) -> duct::Result<void> {
        ++callbackCount;
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "read-only property should not write");
    };

    auto result = renderer.DrawComponent(desc, &sample, typeRegistry, callback);
    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    EXPECT_EQ(callbackCount, 0);
}

TEST(PropertyRendererWriteable, EnumComboNoInputDoesNotInvokeCallback) {
    ImGuiFrameFixture frame;
    (void)frame;

    const auto enumHash = duct::core::StableTypeHash("tests::SignedShortMode");
    duct::core::TypeRegistry typeRegistry;
    ASSERT_TRUE(typeRegistry.RegisterEnum(MakeSignedShortModeEnumDesc(enumHash)).IsOk());
    const auto desc = MakeEnum16ComponentDesc(enumHash);

    Enum16Sample sample;
    duct::editor_ui::PropertyRenderer renderer;
    int callbackCount = 0;
    auto callback = [&callbackCount](const duct::core::PropertyInfo&,
                                     const void*) -> duct::Result<void> {
        ++callbackCount;
        return duct::Result<void>::Ok();
    };

    auto result = renderer.DrawComponent(desc, &sample, typeRegistry, callback);
    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    EXPECT_EQ(callbackCount, 0);
}

} // namespace
