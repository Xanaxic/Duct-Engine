#include "labs/ui/authoring_tool_reference_shell/ui_authoring_reference_app_state.h"

#include "engine/core/error/error_code.h"

#include <algorithm>
#include <cstddef>
#include <fstream>
#include <iterator>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace duct::ui_authoring_reference_shell {

namespace {

[[nodiscard]] auto StateIndex(ui_authoring::UiButtonState state) noexcept -> std::size_t {
    return static_cast<std::size_t>(state);
}

void CopyToBuffer(std::string_view value, std::span<char> buffer) {
    if (buffer.empty()) {
        return;
    }
    const std::size_t count = std::min(value.size(), buffer.size() - 1U);
    std::fill(buffer.begin(), buffer.end(), '\0');
    std::copy_n(value.begin(), count, buffer.begin());
}

[[nodiscard]] auto BufferString(std::span<const char> buffer) -> std::string {
    const auto end = std::find(buffer.begin(), buffer.end(), '\0');
    return std::string(buffer.begin(), end);
}

[[nodiscard]] auto ReadFileBytes(const std::filesystem::path& path)
    -> Result<std::vector<std::byte>> {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return Result<std::vector<std::byte>>::Err(ErrorCode::FileNotFound,
                                                   "Failed to open " + path.string());
    }
    std::vector<char> chars((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    std::vector<std::byte> bytes(chars.size());
    std::transform(chars.begin(), chars.end(), bytes.begin(),
                   [](char c) { return static_cast<std::byte>(c); });
    return Result<std::vector<std::byte>>::Ok(std::move(bytes));
}

[[nodiscard]] auto WriteFileBytes(const std::filesystem::path& path,
                                  std::span<const std::byte> bytes) -> Result<void> {
    if (path.empty()) {
        return Result<void>::Err(ErrorCode::InvalidPath, "Save path is required");
    }
    if (path.has_parent_path()) {
        std::error_code ec;
        std::filesystem::create_directories(path.parent_path(), ec);
        if (ec) {
            return Result<void>::Err(ErrorCode::InvalidPath,
                                     "Failed to create parent directory: " + ec.message());
        }
    }
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) {
        return Result<void>::Err(ErrorCode::PermissionDenied,
                                 "Failed to open " + path.string() + " for writing");
    }
    for (const std::byte byte : bytes) {
        out.put(static_cast<char>(byte));
    }
    if (!out) {
        return Result<void>::Err(ErrorCode::DiskFull, "Failed while writing " + path.string());
    }
    return Result<void>::Ok();
}

} // namespace

void CreateNewButtonDocument(UiAuthoringReferenceAppState& state) {
    auto created = ui_authoring::CreateDefaultButtonComponentDocument("Button Component");
    if (created.IsErr()) {
        state.diagnostics.document = std::string(created.GetMessage());
        return;
    }
    state.document = std::move(created).Unwrap();
    state.hasDocument = true;
    state.currentPath = "button.ductwidget";
    state.hasUnsavedChanges = true;
    state.selection = UiAuthoringReferenceSelectionKind::DocumentRoot;
    state.diagnostics = {};
    SyncEditorFieldsFromDocument(state);
}

auto OpenCurrentDuctWidget(UiAuthoringReferenceAppState& state) -> Result<void> {
    const std::filesystem::path path = BufferString(state.pathBuffer);
    auto bytes = ReadFileBytes(path);
    if (bytes.IsErr()) {
        state.diagnostics.io = std::string(bytes.GetMessage());
        return Result<void>::Err(bytes.GetError(), std::string(bytes.GetMessage()));
    }
    auto parsed = ui_authoring::ParseDuctWidget(bytes.Unwrap());
    if (parsed.IsErr()) {
        state.diagnostics.io = "Open failed: " + std::string(parsed.GetMessage());
        return Result<void>::Err(parsed.GetError(), std::string(parsed.GetMessage()));
    }

    state.document = std::move(parsed).Unwrap();
    state.hasDocument = true;
    state.hasUnsavedChanges = false;
    state.currentPath = path;
    state.selection = UiAuthoringReferenceSelectionKind::DocumentRoot;
    state.diagnostics = {};
    SyncEditorFieldsFromDocument(state);
    ValidateCurrentDocument(state);
    return Result<void>::Ok();
}

auto SaveCurrentDuctWidget(UiAuthoringReferenceAppState& state) -> Result<void> {
    if (!state.hasDocument) {
        return Result<void>::Err(ErrorCode::InvalidData, "No active .ductwidget document");
    }
    ApplyEditorFieldsToDocument(state);
    auto bytes = ui_authoring::WriteDuctWidget(state.document);
    if (bytes.IsErr()) {
        state.diagnostics.io = "Save failed: " + std::string(bytes.GetMessage());
        return Result<void>::Err(bytes.GetError(), std::string(bytes.GetMessage()));
    }

    const std::filesystem::path path = BufferString(state.pathBuffer);
    auto written = WriteFileBytes(path, bytes.Unwrap());
    if (written.IsErr()) {
        state.diagnostics.io = std::string(written.GetMessage());
        return written;
    }
    state.currentPath = path;
    state.hasUnsavedChanges = false;
    state.diagnostics.io = "Saved " + path.string();
    ValidateCurrentDocument(state);
    return Result<void>::Ok();
}

void ApplyEditorFieldsToDocument(UiAuthoringReferenceAppState& state) {
    if (!state.hasDocument) {
        return;
    }
    state.document.name = BufferString(state.nameBuffer);
    state.document.publishState = state.publishState;
    state.document.component.button.variant = state.variant;
    state.document.component.button.label = BufferString(state.labelBuffer);
    state.document.component.button.states.clear();
    for (std::size_t i = 0; i < state.stateCoverage.size(); ++i) {
        if (state.stateCoverage[i]) {
            state.document.component.button.states.push_back(
                static_cast<ui_authoring::UiButtonState>(i));
        }
    }
}

void SyncEditorFieldsFromDocument(UiAuthoringReferenceAppState& state) {
    if (!state.hasDocument) {
        return;
    }
    CopyToBuffer(state.currentPath.string(), state.pathBuffer);
    CopyToBuffer(state.document.name, state.nameBuffer);
    CopyToBuffer(state.document.component.button.label, state.labelBuffer);
    state.publishState = state.document.publishState;
    state.variant = state.document.component.button.variant;
    state.stateCoverage.fill(false);
    for (const auto buttonState : state.document.component.button.states) {
        const std::size_t index = StateIndex(buttonState);
        if (index < state.stateCoverage.size()) {
            state.stateCoverage[index] = true;
        }
    }
}

void ValidateCurrentDocument(UiAuthoringReferenceAppState& state) {
    if (!state.hasDocument) {
        state.diagnostics.validation = {};
        state.diagnostics.document = "No active .ductwidget document";
        return;
    }
    ApplyEditorFieldsToDocument(state);
    state.diagnostics.validation = ui_authoring::ValidateUiAuthoringDocument(state.document);
    state.diagnostics.document.clear();
}

} // namespace duct::ui_authoring_reference_shell
