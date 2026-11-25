#pragma once

#include <gtest/gtest.h>

#include <cstdlib>
#include <optional>
#include <string>

namespace duct::tests {

class ScopedEnvVar {
  public:
    explicit ScopedEnvVar(const char* name) : name_(name), previous_(GetEnv(name)) {}
    ~ScopedEnvVar() { SetEnv(name_.c_str(), previous_); }

    ScopedEnvVar(const ScopedEnvVar&) = delete;
    auto operator=(const ScopedEnvVar&) -> ScopedEnvVar& = delete;

    void Set(const std::string& value) { SetEnv(name_.c_str(), value); }
    void Clear() { SetEnv(name_.c_str(), std::nullopt); }

  private:
    static void SetEnv(const char* name, const std::optional<std::string>& value) {
#if defined(_WIN32)
        ASSERT_EQ(_putenv_s(name, value.has_value() ? value->c_str() : ""), 0);
#else
        const int result = value.has_value() ? setenv(name, value->c_str(), 1) : unsetenv(name);
        ASSERT_EQ(result, 0);
#endif
    }

  public:
    [[nodiscard]] static auto GetEnv(const char* name) -> std::optional<std::string> {
#if defined(_MSC_VER) && defined(_WIN32)
        char* buffer = nullptr;
        std::size_t size = 0;
        if (_dupenv_s(&buffer, &size, name) != 0 || buffer == nullptr) {
            return std::nullopt;
        }
        std::optional<std::string> result;
        if (buffer[0] != '\0') {
            result = std::string{buffer};
        }
        std::free(buffer);
        return result;
#else
        const char* value = std::getenv(name);
        if (value == nullptr || value[0] == '\0') {
            return std::nullopt;
        }
        return std::string{value};
#endif
    }

  private:
    std::string name_;
    std::optional<std::string> previous_;
};

} // namespace duct::tests
