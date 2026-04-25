#pragma once

namespace duct {
namespace config {

class CVarRegistry {
public:
    [[nodiscard]] static CVarRegistry& Instance() {
        static CVarRegistry registry;
        return registry;
    }

    [[nodiscard]] const char* Name() const noexcept { return "CVarRegistry"; }
};

} // namespace config
} // namespace duct
