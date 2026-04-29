#include "engine/core/config/cvar.h"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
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

[[noreturn]] void FailCheck(const char* expression, const char* file, int line) {
    std::fprintf(stderr, "Check failed: %s (%s:%d)\n", expression, file, line);
    std::abort();
}

void Check(bool condition, const char* expression, const char* file, int line) {
    if (!condition) {
        FailCheck(expression, file, line);
    }
}

} // namespace

#define DUCT_TEST_CHECK(expression) Check((expression), #expression, __FILE__, __LINE__)
#undef assert
#define assert(expression) DUCT_TEST_CHECK(expression)

int main() {
    {
        CVar<int> cv_int("test.int", 42, "Integer test", CVarFlags::None);
        assert(cv_int.Get() == 42);
        assert(cv_int.Set(100).IsOk());
        assert(cv_int.Get() == 100);
    }

    {
        CVar<float> cv_float("test.float", 3.14f, "Float test");
        assert(cv_float.Get() == 3.14f);
        assert(cv_float.Set(2.71f).IsOk());
        assert(cv_float.Get() == 2.71f);
    }

    {
        CVar<bool> cv_bool("test.bool", true, "Bool test");
        assert(cv_bool.Get() == true);
        assert(cv_bool.Set(false).IsOk());
        assert(cv_bool.Get() == false);
    }

    {
        CVar<std::string> cv_str("test.string", "hello", "String test");
        assert(cv_str.Get() == "hello");
        assert(cv_str.Set("world").IsOk());
        assert(cv_str.Get() == "world");
    }

    {
        CVar<float4> cv_vec4("test.vec4", float4{0.1f, 0.2f, 0.3f, 0.4f}, "Vec4 test");
        auto val = cv_vec4.Get();
        assert(val.x == 0.1f);
        assert(val.y == 0.2f);
        assert(val.z == 0.3f);
        assert(val.w == 0.4f);
    }

    {
        CVar<int> cv("test.meta", 10, "Meta test", CVarFlags::Archive);
        assert(std::string(cv.GetName()) == "test.meta");
        assert(std::string(cv.GetDescription()) == "Meta test");
        assert((cv.GetFlags() & CVarFlags::Archive) == CVarFlags::Archive);
    }

    {
        auto& registry = CVarRegistry::Instance();
        size_t initial_count = registry.Count();
        {
            CVar<int> cv1("registry.test1", 1, "Test 1");
            assert(registry.Count() == initial_count + 1U);
            assert(registry.Get("registry.test1").IsOk());
        }
        assert(registry.Count() == initial_count);
        assert(registry.Get("registry.test1").IsErr());
    }

    {
        CVar<int> cv("registry.get_test", 42, "Get test");
        auto base = CVarRegistry::Instance().Get("registry.get_test");
        assert(base.IsOk());
        assert(std::string(base.Unwrap().get().GetName()) == "registry.get_test");
    }

    {
        CVar<int> cv("registry.typed_test", 99, "Typed test");
        auto typed = CVarRegistry::Instance().GetAs<int>("registry.typed_test");
        assert(typed.IsOk());
        assert(typed.Unwrap().get().Get() == 99);
    }

    {
        CVar<int> cv("string.int", 0, "String int");
        assert(cv.SetFromString("123").IsOk());
        assert(cv.Get() == 123);
        assert(cv.SetFromString("123abc").IsErr());
        assert(cv.Get() == 123);
    }

    {
        CVar<float> cv("string.float", 0.0f, "String float");
        assert(cv.SetFromString("3.14").IsOk());
        assert(cv.Get() > 3.13f && cv.Get() < 3.15f);
        assert(cv.SetFromString("3.14x").IsErr());
    }

    {
        CVar<bool> cv("string.bool", false, "String bool");
        assert(cv.SetFromString("true").IsOk());
        assert(cv.Get() == true);
        assert(cv.SetFromString("false").IsOk());
        assert(cv.Get() == false);
        assert(cv.SetFromString("maybe").IsErr());
    }

    {
        CVar<std::string> cv("string.str", "", "String str");
        assert(cv.SetFromString("hello").IsOk());
        assert(cv.Get() == "hello");
        assert(cv.SetFromString("\"hello # not comment\"").IsOk());
        assert(cv.Get() == "hello # not comment");
    }

    {
        CVar<float4> cv("string.vec4", float4{}, "String vec4");
        assert(cv.SetFromString("[1.0, 2.0, 3.0, 4.0]").IsOk());
        auto val = cv.Get();
        assert(val.x == 1.0f);
        assert(val.y == 2.0f);
        assert(val.z == 3.0f);
        assert(val.w == 4.0f);
        assert(cv.SetFromString("[1.0, 2.0, 3.0]").IsErr());
    }

    {
        CVar<int> cv("string.int_out", 42, "Int string");
        assert(cv.GetAsString() == "42");
    }

    {
        CVar<bool> cv_true("string.bool_true", true, "Bool true");
        assert(cv_true.GetAsString() == "true");
        CVar<bool> cv_false("string.bool_false", false, "Bool false");
        assert(cv_false.GetAsString() == "false");
    }

    {
        CVar<std::string> cv("string.str_out", "test", "Str string");
        assert(cv.GetAsString() == "test");
    }

    {
        CVar<int> cv("readonly.test", 42, "Readonly test", CVarFlags::ReadOnly);
        assert(cv.Get() == 42);
        assert(cv.Set(100).IsErr());
        assert(cv.Get() == 42);
    }

    {
        CVar<int> cv_archive("archive.test", 10, "Archive test", CVarFlags::Archive);
        assert((cv_archive.GetFlags() & CVarFlags::Archive) == CVarFlags::Archive);
    }

    {
        auto flags = CVarFlags::Archive | CVarFlags::RequiresRestart;
        CVar<int> cv("multi_flag.test", 50, "Multi flag", flags);
        assert((cv.GetFlags() & CVarFlags::Archive) == CVarFlags::Archive);
        assert((cv.GetFlags() & CVarFlags::RequiresRestart) == CVarFlags::RequiresRestart);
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
        assert(LoadConfigFromTOML(pathString.c_str()).IsOk());
        assert(vsync.Get() == 2);
        assert(AlmostEqual(clearColor.Get().x, 0.1F));
        assert(AlmostEqual(clearColor.Get().y, 0.2F));
        assert(AlmostEqual(clearColor.Get().z, 0.3F));
        assert(AlmostEqual(clearColor.Get().w, 1.0F));
        assert(title.Get() == "Duct # Engine");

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
        assert(LoadConfigFromTOML(pathString.c_str()).IsErr());
        assert(vsync.Get() == 0);

        std::filesystem::remove(path);
    }

    {
        const auto path = MakeTempPath("duct_cvar_save.toml");
        {
            CVar<std::string> title(
                "app.window_title", "Duct Engine", "Window title", CVarFlags::Archive);
            CVar<int> vsync("r.vsync", 2, "VSync", CVarFlags::Archive);
            const std::string pathString = path.string();
            assert(SaveConfigToTOML(pathString.c_str()).IsOk());
        }

        std::ifstream stream(path);
        const std::string content(
            (std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
        assert(content.find("[app]") != std::string::npos);
        assert(content.find("window_title = \"Duct Engine\"") != std::string::npos);
        assert(content.find("[r]") != std::string::npos);
        assert(content.find("vsync = 2") != std::string::npos);

        stream.close();
        std::filesystem::remove(path);
    }

    return 0;
}
