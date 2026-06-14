#include "engine/ui/editor_ui/property_renderer.h"

#include "engine/core/error/error_code.h"
#include "engine/core/math/vec3.h"
#include "engine/core/reflection/type_registry.h"

#include <imgui.h>

#include <cstdint>
#include <string>

namespace duct::editor_ui {

namespace {

// Read a trivially-copyable value of type T from the property. Returns false if
// the property size doesn't match or the copy fails (caller renders a fallback).
template <typename T>
auto ReadValue(const core::PropertyInfo& prop, const void* instance, T& out) -> bool {
    if (prop.size != sizeof(T)) {
        return false;
    }
    return prop.CopyValue(instance, &out).IsOk();
}

// Draw a single disabled scalar/vector widget for the given property. Returns
// false when the PropertyType is not handled here (caller shows "unsupported").
auto DrawScalar(const core::PropertyInfo& prop, const void* instance) -> bool {
    using PT = core::PropertyType;
    const char* label = prop.name.c_str();
    switch (prop.type) {
    case PT::Bool: {
        bool v = false;
        if (!ReadValue(prop, instance, v)) {
            return false;
        }
        ImGui::BeginDisabled();
        ImGui::Checkbox(label, &v);
        ImGui::EndDisabled();
        return true;
    }
    case PT::Int32: {
        std::int32_t v = 0;
        if (!ReadValue(prop, instance, v)) {
            return false;
        }
        ImGui::BeginDisabled();
        ImGui::InputInt(label, &v, 0, 0, ImGuiInputTextFlags_ReadOnly);
        ImGui::EndDisabled();
        return true;
    }
    case PT::Float32: {
        float v = 0.0F;
        if (!ReadValue(prop, instance, v)) {
            return false;
        }
        ImGui::BeginDisabled();
        ImGui::InputFloat(label, &v, 0.0F, 0.0F, "%.3f", ImGuiInputTextFlags_ReadOnly);
        ImGui::EndDisabled();
        return true;
    }
    case PT::Float3: {
        math::float3 v{};
        if (!ReadValue(prop, instance, v)) {
            return false;
        }
        float values[3]{v.x, v.y, v.z};
        ImGui::BeginDisabled();
        ImGui::InputFloat3(label, values, "%.3f", ImGuiInputTextFlags_ReadOnly);
        ImGui::EndDisabled();
        return true;
    }
    default:
        return false;
    }
}

// Draw an enum property: resolve the stored integer to its name via the
// property's enumHash. Shows the raw integer if the name is unavailable.
void DrawEnum(const core::PropertyInfo& prop, const void* instance,
              const core::TypeRegistry& typeRegistry) {
    auto enumDesc = typeRegistry.GetEnumType(prop.enumHash);
    if (enumDesc.IsErr()) {
        ImGui::BeginDisabled();
        ImGui::LabelText(prop.name.c_str(), "%s", "<enum metadata missing>");
        ImGui::EndDisabled();
        return;
    }

    const auto& metadata = enumDesc.Unwrap().get();
    if (metadata.underlyingSize != prop.size) {
        ImGui::BeginDisabled();
        ImGui::LabelText(prop.name.c_str(), "%s", "<enum width mismatch>");
        ImGui::EndDisabled();
        return;
    }

    // Enum storage is the underlying integer; widen to int64 from its real size.
    std::int64_t value = 0;
    bool read = false;
    if (prop.size == 1) {
        if (metadata.underlyingIsSigned) {
            std::int8_t raw = 0;
            read = ReadValue(prop, instance, raw);
            value = raw;
        } else {
            std::uint8_t raw = 0;
            read = ReadValue(prop, instance, raw);
            value = raw;
        }
    } else if (prop.size == 2) {
        if (metadata.underlyingIsSigned) {
            std::int16_t raw = 0;
            read = ReadValue(prop, instance, raw);
            value = raw;
        } else {
            std::uint16_t raw = 0;
            read = ReadValue(prop, instance, raw);
            value = raw;
        }
    } else if (prop.size == 4) {
        if (metadata.underlyingIsSigned) {
            std::int32_t raw = 0;
            read = ReadValue(prop, instance, raw);
            value = raw;
        } else {
            std::uint32_t raw = 0;
            read = ReadValue(prop, instance, raw);
            value = raw;
        }
    } else if (prop.size == 8) {
        if (metadata.underlyingIsSigned) {
            read = ReadValue(prop, instance, value);
        } else {
            std::uint64_t raw = 0;
            read = ReadValue(prop, instance, raw);
            value = static_cast<std::int64_t>(raw);
        }
    }

    std::string display = "<unreadable>";
    if (read) {
        display = std::to_string(value);
        if (auto name = metadata.GetName(value); name.IsOk()) {
            display = std::string(name.Unwrap());
        } else {
            display = "<unknown: " + display + ">";
        }
    }
    ImGui::BeginDisabled();
    ImGui::LabelText(prop.name.c_str(), "%s", display.c_str());
    ImGui::EndDisabled();
}

} // namespace

auto PropertyRenderer::DrawComponent(const core::ComponentTypeDesc& desc, const void* instance,
                                     const core::TypeRegistry& typeRegistry) -> Result<void> {
    if (instance == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "PropertyRenderer::DrawComponent: instance is null");
    }

    for (const auto& prop : desc.properties) {
        if (!prop.IsVisible()) {
            continue;
        }
        if (prop.type == core::PropertyType::Enum) {
            DrawEnum(prop, instance, typeRegistry);
            continue;
        }
        if (!DrawScalar(prop, instance)) {
            // Explicit, visible marker — never silently drop a property.
            ImGui::BeginDisabled();
            ImGui::LabelText(prop.name.c_str(), "(unsupported type)");
            ImGui::EndDisabled();
        }
    }

    return Result<void>::Ok();
}

} // namespace duct::editor_ui
