#pragma once

#include "native_dialog.h"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>

namespace duct::platform::detail {

enum class NativeDialogBackendState : std::uint8_t {
    Selected,
    Cancelled,
    Error,
};

struct NativeDialogBackendResult {
    NativeDialogBackendState state = NativeDialogBackendState::Cancelled;
    std::filesystem::path path;
    std::string message;
};

class NativeDialogBackendAccess {
  public:
    [[nodiscard]] static auto CreateOperation(std::shared_ptr<NativeDialogOperation::State> state)
        -> NativeDialogOperation;
    [[nodiscard]] static auto CreatePendingOperation() -> NativeDialogOperation;
    [[nodiscard]] static auto CompleteOperation(const NativeDialogOperation& operation,
                                                NativeDialogBackendResult result) -> Result<void>;
};

[[nodiscard]] auto NormalizeNativeDialogBackendResult(const NativeDialogBackendResult& backend)
    -> Result<std::optional<std::filesystem::path>>;

} // namespace duct::platform::detail
