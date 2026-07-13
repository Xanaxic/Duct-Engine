#include "engine/core/config/cvar.h"
#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <string>

using namespace duct::config;
using duct::math::float4;

namespace {

std::filesystem::path MakeTempPath(const char* name) {
    return std::filesystem::temp_directory_path() / name;
}

bool AlmostEqual(float lhs, float rhs, float epsilon = 1.0e-5F) {
    return lhs > rhs - epsilon && lhs < rhs + epsilon;
}

} // namespace

TEST(CVar, MigratedCases) {
    {
        CVar<int> cv_int("test.int", 42, "Integer test", CVarFlags::None);
        EXPECT_TRUE(cv_int.Get() == 42);
        EXPECT_TRUE(cv_int.Set(100).IsOk());
        EXPECT_TRUE(cv_int.Get() == 100);
    }

    {
        CVar<float> cv_float("test.float", 3.14f, "Float test");
        EXPECT_TRUE(cv_float.Get() == 3.14f);
        EXPECT_TRUE(cv_float.Set(2.71f).IsOk());
        EXPECT_TRUE(cv_float.Get() == 2.71f);
    }

    {
        CVar<bool> cv_bool("test.bool", true, "Bool test");
        EXPECT_TRUE(cv_bool.Get() == true);
        EXPECT_TRUE(cv_bool.Set(false).IsOk());
        EXPECT_TRUE(cv_bool.Get() == false);
    }

    {
        CVar<std::string> cv_str("test.string", "hello", "String test");
        EXPECT_TRUE(cv_str.Get() == "hello");
        EXPECT_TRUE(cv_str.Set("world").IsOk());
        EXPECT_TRUE(cv_str.Get() == "world");
    }

    {
        CVar<float4> cv_vec4("test.vec4", float4{0.1f, 0.2f, 0.3f, 0.4f}, "Vec4 test");
        auto val = cv_vec4.Get();
        EXPECT_TRUE(val.x == 0.1f);
        EXPECT_TRUE(val.y == 0.2f);
        EXPECT_TRUE(val.z == 0.3f);
        EXPECT_TRUE(val.w == 0.4f);
    }

    {
        CVar<int> cv("test.meta", 10, "Meta test", CVarFlags::Archive);
        EXPECT_TRUE(std::string(cv.GetName()) == "test.meta");
        EXPECT_TRUE(std::string(cv.GetDescription()) == "Meta test");
        EXPECT_TRUE((cv.GetFlags() & CVarFlags::Archive) == CVarFlags::Archive);
    }

    {
        auto& registry = CVarRegistry::Instance();
        size_t initial_count = registry.Count();
        {
            CVar<int> cv1("registry.test1", 1, "Test 1");
            EXPECT_TRUE(registry.Count() == initial_count + 1U);
            EXPECT_TRUE(registry.Get("registry.test1").IsOk());
        }
        EXPECT_TRUE(registry.Count() == initial_count);
        EXPECT_TRUE(registry.Get("registry.test1").IsErr());
    }

    {
        auto& registry = CVarRegistry::Instance();
        const auto initialCount = registry.Count();
        std::string name = "registry.local_name";
        std::string description = "Local description";

        {
            CVar<int> cv(name, 7, description);
            name = "registry.mutated";
            description = "Mutated description";

            auto base = registry.Get("registry.local_name");
            ASSERT_TRUE(base.IsOk()) << base.GetError().Message();
            EXPECT_EQ(std::string(base.Unwrap().get().GetName()), "registry.local_name");
            EXPECT_EQ(std::string(base.Unwrap().get().GetDescription()), "Local description");
        }

        EXPECT_EQ(registry.Count(), initialCount);
        EXPECT_TRUE(registry.Get("registry.local_name").IsErr());
    }

    {
        CVar<int> cv("registry.get_test", 42, "Get test");
        auto base = CVarRegistry::Instance().Get("registry.get_test");
        ASSERT_TRUE(base.IsOk());
        EXPECT_TRUE(std::string(base.Unwrap().get().GetName()) == "registry.get_test");
    }

    {
        CVar<int> cv("registry.typed_test", 99, "Typed test");
        auto typed = CVarRegistry::Instance().GetAs<int>("registry.typed_test");
        ASSERT_TRUE(typed.IsOk());
        EXPECT_TRUE(typed.Unwrap().get().Get() == 99);
    }

    {
        CVar<int> cv("string.int", 0, "String int");
        EXPECT_TRUE(cv.SetFromString("123").IsOk());
        EXPECT_TRUE(cv.Get() == 123);
        EXPECT_TRUE(cv.SetFromString("123abc").IsErr());
        EXPECT_TRUE(cv.Get() == 123);
    }

    {
        CVar<float> cv("string.float", 0.0f, "String float");
        EXPECT_TRUE(cv.SetFromString("3.14").IsOk());
        EXPECT_TRUE(cv.Get() > 3.13f && cv.Get() < 3.15f);
        EXPECT_TRUE(cv.SetFromString("3.14x").IsErr());
    }

    {
        CVar<bool> cv("string.bool", false, "String bool");
        EXPECT_TRUE(cv.SetFromString("true").IsOk());
        EXPECT_TRUE(cv.Get() == true);
        EXPECT_TRUE(cv.SetFromString("false").IsOk());
        EXPECT_TRUE(cv.Get() == false);
        EXPECT_TRUE(cv.SetFromString("maybe").IsErr());
    }

    {
        CVar<std::string> cv("string.str", "", "String str");
        EXPECT_TRUE(cv.SetFromString("hello").IsOk());
        EXPECT_TRUE(cv.Get() == "hello");
        EXPECT_TRUE(cv.SetFromString("\"hello # not comment\"").IsOk());
        EXPECT_TRUE(cv.Get() == "hello # not comment");
    }

    {
        CVar<float4> cv("string.vec4", float4{}, "String vec4");
        EXPECT_TRUE(cv.SetFromString("[1.0, 2.0, 3.0, 4.0]").IsOk());
        auto val = cv.Get();
        EXPECT_TRUE(val.x == 1.0f);
        EXPECT_TRUE(val.y == 2.0f);
        EXPECT_TRUE(val.z == 3.0f);
        EXPECT_TRUE(val.w == 4.0f);
        EXPECT_TRUE(cv.SetFromString("[1.0, 2.0, 3.0]").IsErr());
    }

    {
        CVar<int> cv("string.int_out", 42, "Int string");
        EXPECT_TRUE(cv.GetAsString() == "42");
    }

    {
        CVar<bool> cv_true("string.bool_true", true, "Bool true");
        EXPECT_TRUE(cv_true.GetAsString() == "true");
        CVar<bool> cv_false("string.bool_false", false, "Bool false");
        EXPECT_TRUE(cv_false.GetAsString() == "false");
    }

    {
        CVar<std::string> cv("string.str_out", "test", "Str string");
        EXPECT_TRUE(cv.GetAsString() == "test");
    }

    {
        CVar<int> cv("readonly.test", 42, "Readonly test", CVarFlags::ReadOnly);
        EXPECT_TRUE(cv.Get() == 42);
        EXPECT_TRUE(cv.Set(100).IsErr());
        EXPECT_TRUE(cv.Get() == 42);
    }

    {
        CVar<int> cv_archive("archive.test", 10, "Archive test", CVarFlags::Archive);
        EXPECT_TRUE((cv_archive.GetFlags() & CVarFlags::Archive) == CVarFlags::Archive);
    }

    {
        auto flags = CVarFlags::Archive | CVarFlags::RequiresRestart;
        CVar<int> cv("multi_flag.test", 50, "Multi flag", flags);
        EXPECT_TRUE((cv.GetFlags() & CVarFlags::Archive) == CVarFlags::Archive);
        EXPECT_TRUE((cv.GetFlags() & CVarFlags::RequiresRestart) == CVarFlags::RequiresRestart);
    }

    {
        const auto path = MakeTempPath("duct_cvar_test.toml");
        {
            std::ofstream stream(path);
            stream << "\n[r]\n";
            stream << "vsync = 2 # mailbox\n";
            stream << "clear_color = [0.1, 0.2, 0.3, 1.0]\n";
            stream << "[app]\nwindow_title = \"Duct # Engine\"\n";
        }

        CVar<int> vsync("r.vsync", 0, "VSync");
        CVar<float4> clearColor("r.clear_color", float4{}, "Clear color");
        CVar<std::string> title("app.window_title", "", "Window title");

        const std::string pathString = path.string();
        EXPECT_TRUE(LoadConfigFromTOML(pathString.c_str()).IsOk());
        EXPECT_TRUE(vsync.Get() == 2);
        EXPECT_TRUE(AlmostEqual(clearColor.Get().x, 0.1F));
        EXPECT_TRUE(AlmostEqual(clearColor.Get().y, 0.2F));
        EXPECT_TRUE(AlmostEqual(clearColor.Get().z, 0.3F));
        EXPECT_TRUE(AlmostEqual(clearColor.Get().w, 1.0F));
        EXPECT_TRUE(title.Get() == "Duct # Engine");
        std::filesystem::remove(path);
    }

    {
        const auto path = MakeTempPath("duct_cvar_invalid.toml");
        {
            std::ofstream stream(path);
            stream << "[r]\nvsync = nope\n";
        }

        CVar<int> vsync("r.vsync", 0, "VSync");
        const std::string pathString = path.string();
        EXPECT_TRUE(LoadConfigFromTOML(pathString.c_str()).IsErr());
        EXPECT_TRUE(vsync.Get() == 0);
        std::filesystem::remove(path);
    }

    {
        const auto path = MakeTempPath("duct_cvar_save.toml");
        {
            CVar<std::string> title("app.window_title", "Duct Engine", "Window title",
                                    CVarFlags::Archive);
            CVar<int> vsync("r.vsync", 2, "VSync", CVarFlags::Archive);
            const std::string pathString = path.string();
            EXPECT_TRUE(SaveConfigToTOML(pathString.c_str()).IsOk());
        }

        std::ifstream stream(path);
        const std::string content((std::istreambuf_iterator<char>(stream)),
                                  std::istreambuf_iterator<char>());
        EXPECT_TRUE(content.find("[app]") != std::string::npos);
        EXPECT_TRUE(content.find("window_title = \"Duct Engine\"") != std::string::npos);
        EXPECT_TRUE(content.find("[r]") != std::string::npos);
        EXPECT_TRUE(content.find("vsync = 2") != std::string::npos);
        stream.close();
        std::filesystem::remove(path);
    }
}
