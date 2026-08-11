#pragma once

#include <cstdint>

namespace duct::editor {

enum class EditorDockRegion : std::uint8_t {
    Documents,
    Panels,
    Utilities,
};

[[nodiscard]] constexpr auto IsValidEditorDockRegion(EditorDockRegion region) noexcept -> bool {
    return region >= EditorDockRegion::Documents && region <= EditorDockRegion::Utilities;
}

} // namespace duct::editor
