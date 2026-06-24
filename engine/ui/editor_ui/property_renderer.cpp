#include "engine/ui/editor_ui/property_renderer.h"

#include "engine/core/error/error_code.h"
#include "engine/core/math/vec3.h"
#include "engine/core/reflection/type_registry.h"

#include <imgui.h>

#include <cstdint>
#include <iomanip>
#include <limits>
#include <sstream>
#include <string>
#include <vector>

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
        duct::math::float3 v{};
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

auto ReadEnumRawValue(const core::PropertyInfo& prop, const void* instance,
                      std::uint64_t& outRawValue) -> bool {
    switch (prop.size) {
    case 1: {
        std::uint8_t raw = 0;
        if (!ReadValue(prop, instance, raw)) {
            return false;
        }
        outRawValue = core::CanonicalizeEnumRawValue(raw, prop.size);
        return true;
    }
    case 2: {
        std::uint16_t raw = 0;
        if (!ReadValue(prop, instance, raw)) {
            return false;
        }
        outRawValue = core::CanonicalizeEnumRawValue(raw, prop.size);
        return true;
    }
    case 4: {
        std::uint32_t raw = 0;
        if (!ReadValue(prop, instance, raw)) {
            return false;
        }
        outRawValue = core::CanonicalizeEnumRawValue(raw, prop.size);
        return true;
    }
    case 8: {
        std::uint64_t raw = 0;
        if (!ReadValue(prop, instance, raw)) {
            return false;
        }
        outRawValue = raw;
        return true;
    }
    default:
        return false;
    }
}

auto FormatHexRawValue(std::uint64_t rawValue, std::size_t underlyingSize) -> std::string {
    std::ostringstream stream;
    stream << "0x" << std::hex << std::nouppercase << std::setfill('0')
           << std::setw(static_cast<int>(underlyingSize * 2U)) << rawValue;
    return stream.str();
}

auto FormatSignedRawValue(std::uint64_t rawValue, std::size_t underlyingSize) -> std::string {
    const std::uint64_t mask = core::EnumRawValueMask(underlyingSize);
    const std::uint64_t value = rawValue & mask;
    const auto bitCount = static_cast<unsigned>(underlyingSize * 8U);
    const std::uint64_t signBit = std::uint64_t{1} << (bitCount - 1U);
    if ((value & signBit) == 0) {
        return std::to_string(value);
    }

    const std::uint64_t magnitude = ((~value & mask) + 1U) & mask;
    if (magnitude == (std::uint64_t{1} << 63U)) {
        return std::to_string(std::numeric_limits<std::int64_t>::min());
    }
    return "-" + std::to_string(magnitude);
}

auto FormatUnknownEnumValue(std::uint64_t rawValue, const core::EnumTypeDesc& metadata)
    -> std::string {
    const std::string hexValue = FormatHexRawValue(rawValue, metadata.underlyingSize);
    if (!metadata.underlyingIsSigned) {
        return hexValue;
    }
    return FormatSignedRawValue(rawValue, metadata.underlyingSize) + " / " + hexValue;
}

// Draw an enum property: resolve the stored raw underlying bits to a name via
// the property's enumHash. Shows the raw value if the name is unavailable.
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

    std::uint64_t rawValue = 0;
    const bool read = ReadEnumRawValue(prop, instance, rawValue);
    std::string display = "<unreadable>";
    if (read) {
        display = FormatUnknownEnumValue(rawValue, metadata);
        if (auto name = metadata.GetName(rawValue); name.IsOk()) {
            display = std::string(name.Unwrap());
        } else {
            display = "<unknown: " + display + ">";
        }
    }
    ImGui::BeginDisabled();
    ImGui::LabelText(prop.name.c_str(), "%s", display.c_str());
    ImGui::EndDisabled();
}

// Editable scalar/vector path. Returns Ok(false) for unsupported or unreadable
// properties so the caller can render the same explicit fallback as read-only.
auto DrawScalarWriteable(const core::PropertyInfo& prop, void* instance,
                         const PropertyWriteCallback& onWrite) -> Result<bool> {
    using PT = core::PropertyType;
    const char* label = prop.name.c_str();
    switch (prop.type) {
    case PT::Bool: {
        bool v = false;
        if (!ReadValue(prop, instance, v)) {
            return Result<bool>::Ok(false);
        }
        if (ImGui::Checkbox(label, &v)) {
            if (auto r = onWrite(prop, &v); r.IsErr()) {
                return Result<bool>::Err(r.GetError(), std::string(r.GetMessage()));
            }
        }
        return Result<bool>::Ok(true);
    }
    case PT::Int32: {
        std::int32_t v = 0;
        if (!ReadValue(prop, instance, v)) {
            return Result<bool>::Ok(false);
        }
        if (ImGui::InputInt(label, &v)) {
            if (auto r = onWrite(prop, &v); r.IsErr()) {
                return Result<bool>::Err(r.GetError(), std::string(r.GetMessage()));
            }
        }
        return Result<bool>::Ok(true);
    }
    case PT::Float32: {
        float v = 0.0F;
        if (!ReadValue(prop, instance, v)) {
            return Result<bool>::Ok(false);
        }
        if (ImGui::InputFloat(label, &v)) {
            if (auto r = onWrite(prop, &v); r.IsErr()) {
                return Result<bool>::Err(r.GetError(), std::string(r.GetMessage()));
            }
        }
        return Result<bool>::Ok(true);
    }
    case PT::Float3: {
        duct::math::float3 v{};
        if (!ReadValue(prop, instance, v)) {
            return Result<bool>::Ok(false);
        }
        float values[3]{v.x, v.y, v.z};
        if (ImGui::InputFloat3(label, values)) {
            const duct::math::float3 newValue{values[0], values[1], values[2]};
            if (auto r = onWrite(prop, &newValue); r.IsErr()) {
                return Result<bool>::Err(r.GetError(), std::string(r.GetMessage()));
            }
        }
        return Result<bool>::Ok(true);
    }
    default:
        return Result<bool>::Ok(false);
    }
}

auto DrawEnumWriteable(const core::PropertyInfo& prop, void* instance,
                       const core::TypeRegistry& typeRegistry, const PropertyWriteCallback& onWrite)
    -> Result<void> {
    auto enumDesc = typeRegistry.GetEnumType(prop.enumHash);
    if (enumDesc.IsErr()) {
        ImGui::BeginDisabled();
        ImGui::LabelText(prop.name.c_str(), "%s", "<enum metadata missing>");
        ImGui::EndDisabled();
        return Result<void>::Ok();
    }

    const auto& metadata = enumDesc.Unwrap().get();
    if (metadata.underlyingSize != prop.size) {
        ImGui::BeginDisabled();
        ImGui::LabelText(prop.name.c_str(), "%s", "<enum width mismatch>");
        ImGui::EndDisabled();
        return Result<void>::Ok();
    }
    if (metadata.values.empty()) {
        ImGui::BeginDisabled();
        ImGui::LabelText(prop.name.c_str(), "%s", "<enum values missing>");
        ImGui::EndDisabled();
        return Result<void>::Ok();
    }

    std::uint64_t raw = 0;
    if (!ReadEnumRawValue(prop, instance, raw)) {
        ImGui::BeginDisabled();
        ImGui::LabelText(prop.name.c_str(), "%s", "<unreadable>");
        ImGui::EndDisabled();
        return Result<void>::Ok();
    }

    std::vector<const char*> names;
    names.reserve(metadata.values.size());
    int current = -1;
    for (int i = 0; const auto& value : metadata.values) {
        names.push_back(value.name.c_str());
        if (value.rawValue == raw) {
            current = i;
        }
        ++i;
    }

    if (current < 0) {
        const std::string display = "<unknown: " + FormatUnknownEnumValue(raw, metadata) + ">";
        ImGui::BeginDisabled();
        ImGui::LabelText(prop.name.c_str(), "%s", display.c_str());
        ImGui::EndDisabled();
        return Result<void>::Ok();
    }

    int selected = current;
    if (ImGui::Combo(prop.name.c_str(), &selected, names.data(), static_cast<int>(names.size())) &&
        selected != current) {
        const std::uint64_t newRaw = metadata.values[static_cast<std::size_t>(selected)].rawValue;
        // SetRawValue copies prop.size bytes. On the project's little-endian
        // platforms, the low bytes of this scratch match the enum read path.
        std::uint64_t scratch = newRaw;
        if (auto r = onWrite(prop, &scratch); r.IsErr()) {
            return Result<void>::Err(r.GetError(), std::string(r.GetMessage()));
        }
    }

    return Result<void>::Ok();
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

auto PropertyRenderer::DrawComponent(const core::ComponentTypeDesc& desc, void* instance,
                                     const core::TypeRegistry& typeRegistry,
                                     const PropertyWriteCallback& onWrite) -> Result<void> {
    if (instance == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "PropertyRenderer::DrawComponent: instance is null");
    }
    if (!onWrite) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "PropertyRenderer::DrawComponent: onWrite is empty");
    }

    for (const auto& prop : desc.properties) {
        if (!prop.IsVisible()) {
            continue;
        }
        if (!prop.CanWrite()) {
            if (prop.type == core::PropertyType::Enum) {
                DrawEnum(prop, instance, typeRegistry);
                continue;
            }
            if (!DrawScalar(prop, instance)) {
                ImGui::BeginDisabled();
                ImGui::LabelText(prop.name.c_str(), "(unsupported type)");
                ImGui::EndDisabled();
            }
            continue;
        }
        if (prop.type == core::PropertyType::Enum) {
            if (auto r = DrawEnumWriteable(prop, instance, typeRegistry, onWrite); r.IsErr()) {
                return r;
            }
            continue;
        }

        auto handled = DrawScalarWriteable(prop, instance, onWrite);
        if (handled.IsErr()) {
            return Result<void>::Err(handled.GetError(), std::string(handled.GetMessage()));
        }
        if (!handled.Unwrap()) {
            ImGui::BeginDisabled();
            ImGui::LabelText(prop.name.c_str(), "(unsupported type)");
            ImGui::EndDisabled();
        }
    }

    return Result<void>::Ok();
}

} // namespace duct::editor_ui
