#include "engine/rendering/d3d12/d3d12_debug.h"

#include <string>

namespace duct::rhi::d3d12 {

namespace {

[[nodiscard]] auto ToWideDebugName(const char* name) -> std::wstring {
    std::wstring wide;
    for (const char* cursor = name; cursor != nullptr && *cursor != '\0'; ++cursor) {
        const unsigned char value = static_cast<unsigned char>(*cursor);
        wide.push_back(value < 0x80 ? static_cast<wchar_t>(value) : L'?');
    }
    return wide;
}

} // namespace

void SetObjectName(ID3D12Object& object, const char* name, bool enableDebugLabels) noexcept {
    if (!enableDebugLabels || name == nullptr || name[0] == '\0') {
        return;
    }

    const std::wstring wideName = ToWideDebugName(name);
    (void)object.SetName(wideName.c_str());
}

} // namespace duct::rhi::d3d12
