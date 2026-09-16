#pragma once

#include "native_dialog.h"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace duct::platform::detail {

struct NativeDialogFilterView {
    const char* name = nullptr;
    const char* pattern = nullptr;
};

class NativeDialogFilterStorage {
  public:
    NativeDialogFilterStorage() = default;
    explicit NativeDialogFilterStorage(std::vector<NativeDialogFilter> filters);

    NativeDialogFilterStorage(const NativeDialogFilterStorage&) = delete;
    auto operator=(const NativeDialogFilterStorage&) -> NativeDialogFilterStorage& = delete;
    NativeDialogFilterStorage(NativeDialogFilterStorage&&) = delete;
    auto operator=(NativeDialogFilterStorage&&) -> NativeDialogFilterStorage& = delete;

    [[nodiscard]] auto Views() const noexcept -> const std::vector<NativeDialogFilterView>&;

  private:
    std::vector<NativeDialogFilter> filters_;
    std::vector<NativeDialogFilterView> views_;
};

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
    [[nodiscard]] static auto CreatePendingState() -> std::shared_ptr<NativeDialogOperation::State>;
    [[nodiscard]] static auto CompleteOperation(const NativeDialogOperation& operation,
                                                NativeDialogBackendResult result) -> Result<void>;

    // Models an SDL callback that fires after the operation object is gone: only the callback-held
    // State is alive, and completion is published through it.
    [[nodiscard]] static auto CompleteState(std::shared_ptr<NativeDialogOperation::State> state,
                                            NativeDialogBackendResult result) -> Result<void>;
};

[[nodiscard]] auto NormalizeNativeDialogBackendResult(const NativeDialogBackendResult& backend)
    -> Result<std::optional<std::filesystem::path>>;

} // namespace duct::platform::detail
