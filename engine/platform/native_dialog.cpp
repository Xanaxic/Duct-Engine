#include "native_dialog.h"

#include "window.h"

#include "engine/core/error/error_code.h"
#include "engine/core/io/path_codec.h"
#include "engine/platform/native_dialog_backend_internal.h"

#include <SDL3/SDL_dialog.h>
#include <SDL3/SDL_error.h>
#include <SDL3/SDL_events.h>
#include <SDL3/SDL_properties.h>
#include <SDL3/SDL_video.h>

#include <chrono>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace duct::platform {

struct NativeDialogOperation::State {
    State() = default;

    explicit State(std::vector<NativeDialogFilter> filters) : filterStorage(std::move(filters)) {
        const auto& filterViews = filterStorage.Views();
        sdlFilters.reserve(filterViews.size());
        for (const auto& filter : filterViews) {
            sdlFilters.push_back(SDL_DialogFileFilter{
                .name = filter.name,
                .pattern = filter.pattern,
            });
        }
    }

    std::mutex mutex;
    bool done = false;
    detail::NativeDialogBackendResult result;
    SDL_PropertiesID properties = 0;
    detail::NativeDialogFilterStorage filterStorage;
    std::vector<SDL_DialogFileFilter> sdlFilters;

    ~State() {
        if (properties != 0) {
            SDL_DestroyProperties(properties);
            properties = 0;
        }
    }
};

detail::NativeDialogFilterStorage::NativeDialogFilterStorage(
    std::vector<NativeDialogFilter> filters)
    : filters_(std::move(filters)) {
    views_.reserve(filters_.size());
    for (const auto& filter : filters_) {
        views_.push_back(detail::NativeDialogFilterView{
            .name = filter.name.c_str(),
            .pattern = filter.pattern.c_str(),
        });
    }
}

auto detail::NativeDialogFilterStorage::Views() const noexcept
    -> const std::vector<detail::NativeDialogFilterView>& {
    return views_;
}

namespace {

struct NativeDialogCallbackState {
    std::shared_ptr<NativeDialogOperation::State> operationState;
};

[[nodiscard]] auto SdlErrorMessage(std::string prefix) -> std::string {
    const char* sdlError = SDL_GetError();
    if (sdlError == nullptr || sdlError[0] == '\0') {
        return prefix;
    }
    return prefix + ": " + sdlError;
}

void SDLCALL DialogCallback(void* userdata, const char* const* filelist, int /*filter*/) {
    std::unique_ptr<NativeDialogCallbackState> callbackState(
        static_cast<NativeDialogCallbackState*>(userdata));
    if (!callbackState || !callbackState->operationState) {
        return;
    }

    auto& state = *callbackState->operationState;
    detail::NativeDialogBackendResult result;
    if (filelist == nullptr) {
        result.state = detail::NativeDialogBackendState::Error;
        result.message = SdlErrorMessage("SDL native file dialog failed");
    } else if (filelist[0] == nullptr) {
        result.state = detail::NativeDialogBackendState::Cancelled;
    } else {
        auto selectedPath = io::PathFromUtf8(filelist[0]);
        if (selectedPath.IsErr()) {
            result.state = detail::NativeDialogBackendState::Error;
            result.message = std::string(selectedPath.GetError().Message());
        } else {
            result.state = detail::NativeDialogBackendState::Selected;
            result.path = std::move(selectedPath).Unwrap();
        }
    }

    {
        std::lock_guard lock(state.mutex);
        state.result = std::move(result);
        state.done = true;
    }
}

[[nodiscard]] auto ValidateFilters(const std::vector<NativeDialogFilter>& filters) -> Result<void> {
    for (const auto& filter : filters) {
        if (filter.name.empty()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Native dialog filter name must not be empty",
                                     duct::ErrorSubsystem::Platform);
        }
        if (filter.pattern.empty()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Native dialog filter pattern must not be empty",
                                     duct::ErrorSubsystem::Platform);
        }
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto BuildInitialLocation(const NativeFileDialogDesc& desc) -> Result<std::string> {
    if (desc.initialDirectory.empty()) {
        if (desc.defaultFileName.empty()) {
            return Result<std::string>::Ok({});
        }
        auto defaultFileName = io::PathFromUtf8(desc.defaultFileName);
        if (defaultFileName.IsErr()) {
            return Result<std::string>::Err(std::move(defaultFileName).TakeError());
        }
        return io::PathToUtf8(defaultFileName.Unwrap());
    }
    if (desc.defaultFileName.empty()) {
        return io::PathToUtf8(desc.initialDirectory);
    }
    auto defaultFileName = io::PathFromUtf8(desc.defaultFileName);
    if (defaultFileName.IsErr()) {
        return Result<std::string>::Err(std::move(defaultFileName).TakeError());
    }
    return io::PathToUtf8(desc.initialDirectory / defaultFileName.Unwrap());
}

[[nodiscard]] auto BuildInitialLocation(const NativeFolderDialogDesc& desc) -> Result<std::string> {
    return io::PathToUtf8(desc.initialDirectory);
}

[[nodiscard]] auto SetStringPropertyIfPresent(SDL_PropertiesID props, const char* name,
                                              const std::string& value) -> Result<void> {
    if (value.empty()) {
        return Result<void>::Ok();
    }
    if (!SDL_SetStringProperty(props, name, value.c_str())) {
        return Result<void>::Err(ErrorCode::PlatformFailure,
                                 SdlErrorMessage("SDL_SetStringProperty failed"),
                                 duct::ErrorSubsystem::Platform);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto SetPointerProperty(SDL_PropertiesID props, const char* name, void* value)
    -> Result<void> {
    if (!SDL_SetPointerProperty(props, name, value)) {
        return Result<void>::Err(ErrorCode::PlatformFailure,
                                 SdlErrorMessage("SDL_SetPointerProperty failed"),
                                 duct::ErrorSubsystem::Platform);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto SetNumberProperty(SDL_PropertiesID props, const char* name, std::int64_t value)
    -> Result<void> {
    if (!SDL_SetNumberProperty(props, name, value)) {
        return Result<void>::Err(ErrorCode::PlatformFailure,
                                 SdlErrorMessage("SDL_SetNumberProperty failed"),
                                 duct::ErrorSubsystem::Platform);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto SetBooleanProperty(SDL_PropertiesID props, const char* name, bool value)
    -> Result<void> {
    if (!SDL_SetBooleanProperty(props, name, value)) {
        return Result<void>::Err(ErrorCode::PlatformFailure,
                                 SdlErrorMessage("SDL_SetBooleanProperty failed"),
                                 duct::ErrorSubsystem::Platform);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ShowFileDialog(SDL_FileDialogType type, const NativeFileDialogDesc& desc)
    -> Result<NativeDialogOperation> {
    if (desc.owner == nullptr) {
        return Result<NativeDialogOperation>::Err(ErrorCode::InvalidData,
                                                  "Native file dialog requires an owner window",
                                                  duct::ErrorSubsystem::Platform);
    }
    auto filtersValid = ValidateFilters(desc.filters);
    if (filtersValid.IsErr()) {
        return Result<NativeDialogOperation>::Err(std::move(filtersValid).TakeError());
    }
    auto nativeHandle = desc.owner->GetNativeHandle();
    if (nativeHandle.IsErr()) {
        return Result<NativeDialogOperation>::Err(std::move(nativeHandle).TakeError());
    }

    auto state = std::make_shared<NativeDialogOperation::State>(desc.filters);

    auto initialLocation = BuildInitialLocation(desc);
    if (initialLocation.IsErr()) {
        return Result<NativeDialogOperation>::Err(std::move(initialLocation).TakeError());
    }
    state->properties = SDL_CreateProperties();
    if (state->properties == 0) {
        return Result<NativeDialogOperation>::Err(ErrorCode::PlatformFailure,
                                                  SdlErrorMessage("SDL_CreateProperties failed"),
                                                  duct::ErrorSubsystem::Platform);
    }

    if (auto set = SetPointerProperty(state->properties, SDL_PROP_FILE_DIALOG_WINDOW_POINTER,
                                      static_cast<SDL_Window*>(nativeHandle.Unwrap()));
        set.IsErr()) {
        return Result<NativeDialogOperation>::Err(std::move(set).TakeError());
    }
    if (!state->sdlFilters.empty()) {
        if (auto set = SetPointerProperty(state->properties, SDL_PROP_FILE_DIALOG_FILTERS_POINTER,
                                          state->sdlFilters.data());
            set.IsErr()) {
            return Result<NativeDialogOperation>::Err(std::move(set).TakeError());
        }
        if (auto set = SetNumberProperty(state->properties, SDL_PROP_FILE_DIALOG_NFILTERS_NUMBER,
                                         static_cast<std::int64_t>(state->sdlFilters.size()));
            set.IsErr()) {
            return Result<NativeDialogOperation>::Err(std::move(set).TakeError());
        }
    }
    if (auto set = SetStringPropertyIfPresent(
            state->properties, SDL_PROP_FILE_DIALOG_LOCATION_STRING, initialLocation.Unwrap());
        set.IsErr()) {
        return Result<NativeDialogOperation>::Err(std::move(set).TakeError());
    }
    if (auto set = SetStringPropertyIfPresent(state->properties, SDL_PROP_FILE_DIALOG_TITLE_STRING,
                                              desc.title);
        set.IsErr()) {
        return Result<NativeDialogOperation>::Err(std::move(set).TakeError());
    }
    if (auto set = SetBooleanProperty(state->properties, SDL_PROP_FILE_DIALOG_MANY_BOOLEAN, false);
        set.IsErr()) {
        return Result<NativeDialogOperation>::Err(std::move(set).TakeError());
    }

    auto* callbackState = new NativeDialogCallbackState{.operationState = state};
    SDL_ShowFileDialogWithProperties(type, DialogCallback, callbackState, state->properties);
    return Result<NativeDialogOperation>::Ok(
        detail::NativeDialogBackendAccess::CreateOperation(std::move(state)));
}

[[nodiscard]] auto ShowFolderDialog(const NativeFolderDialogDesc& desc)
    -> Result<NativeDialogOperation> {
    if (desc.owner == nullptr) {
        return Result<NativeDialogOperation>::Err(ErrorCode::InvalidData,
                                                  "Native folder dialog requires an owner window",
                                                  duct::ErrorSubsystem::Platform);
    }
    auto nativeHandle = desc.owner->GetNativeHandle();
    if (nativeHandle.IsErr()) {
        return Result<NativeDialogOperation>::Err(std::move(nativeHandle).TakeError());
    }

    auto initialLocation = BuildInitialLocation(desc);
    if (initialLocation.IsErr()) {
        return Result<NativeDialogOperation>::Err(std::move(initialLocation).TakeError());
    }
    auto state = std::make_shared<NativeDialogOperation::State>();
    state->properties = SDL_CreateProperties();
    if (state->properties == 0) {
        return Result<NativeDialogOperation>::Err(ErrorCode::PlatformFailure,
                                                  SdlErrorMessage("SDL_CreateProperties failed"),
                                                  duct::ErrorSubsystem::Platform);
    }

    if (auto set = SetPointerProperty(state->properties, SDL_PROP_FILE_DIALOG_WINDOW_POINTER,
                                      static_cast<SDL_Window*>(nativeHandle.Unwrap()));
        set.IsErr()) {
        return Result<NativeDialogOperation>::Err(std::move(set).TakeError());
    }
    if (auto set = SetStringPropertyIfPresent(
            state->properties, SDL_PROP_FILE_DIALOG_LOCATION_STRING, initialLocation.Unwrap());
        set.IsErr()) {
        return Result<NativeDialogOperation>::Err(std::move(set).TakeError());
    }
    if (auto set = SetStringPropertyIfPresent(state->properties, SDL_PROP_FILE_DIALOG_TITLE_STRING,
                                              desc.title);
        set.IsErr()) {
        return Result<NativeDialogOperation>::Err(std::move(set).TakeError());
    }

    auto* callbackState = new NativeDialogCallbackState{.operationState = state};
    SDL_ShowFileDialogWithProperties(SDL_FILEDIALOG_OPENFOLDER, DialogCallback, callbackState,
                                     state->properties);
    return Result<NativeDialogOperation>::Ok(
        detail::NativeDialogBackendAccess::CreateOperation(std::move(state)));
}

[[nodiscard]] auto WaitForDialog(NativeDialogOperation operation)
    -> Result<std::optional<std::filesystem::path>> {
    using namespace std::chrono_literals;
    while (true) {
        auto polled = operation.Poll();
        if (polled.IsErr()) {
            return Result<std::optional<std::filesystem::path>>::Err(std::move(polled).TakeError());
        }
        auto value = polled.Unwrap();
        if (value.status == NativeDialogOperationStatus::Completed) {
            return Result<std::optional<std::filesystem::path>>::Ok(std::move(value.path));
        }
        SDL_PumpEvents();
        std::this_thread::sleep_for(10ms);
    }
}

} // namespace

auto detail::NativeDialogBackendAccess::CreateOperation(
    std::shared_ptr<NativeDialogOperation::State> state) -> NativeDialogOperation {
    return NativeDialogOperation(std::move(state));
}

auto detail::NativeDialogBackendAccess::CreatePendingOperation() -> NativeDialogOperation {
    return NativeDialogOperation(std::make_shared<NativeDialogOperation::State>());
}

auto detail::NativeDialogBackendAccess::CompleteOperation(const NativeDialogOperation& operation,
                                                          NativeDialogBackendResult result)
    -> Result<void> {
    if (!operation.state_) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Native dialog backend operation is invalid",
                                 duct::ErrorSubsystem::Platform);
    }

    std::lock_guard lock(operation.state_->mutex);
    if (operation.state_->done) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Native dialog backend operation is already completed",
                                 duct::ErrorSubsystem::Platform);
    }
    operation.state_->result = std::move(result);
    operation.state_->done = true;
    return Result<void>::Ok();
}

NativeDialogOperation::NativeDialogOperation(std::shared_ptr<State> state) noexcept
    : state_(std::move(state)) {}

auto NativeDialogOperation::IsValid() const noexcept -> bool {
    return state_ != nullptr;
}

auto NativeDialogOperation::Poll() const -> Result<NativeDialogOperationResult> {
    if (!state_) {
        return Result<NativeDialogOperationResult>::Err(ErrorCode::InvalidData,
                                                        "Native dialog operation is invalid",
                                                        duct::ErrorSubsystem::Platform);
    }

    detail::NativeDialogBackendResult result;
    {
        std::lock_guard lock(state_->mutex);
        if (!state_->done) {
            return Result<NativeDialogOperationResult>::Ok(NativeDialogOperationResult{
                .status = NativeDialogOperationStatus::Pending,
                .path = std::nullopt,
            });
        }
        result = state_->result;
    }

    auto normalized = detail::NormalizeNativeDialogBackendResult(result);
    if (normalized.IsErr()) {
        return Result<NativeDialogOperationResult>::Err(std::move(normalized).TakeError());
    }
    return Result<NativeDialogOperationResult>::Ok(NativeDialogOperationResult{
        .status = NativeDialogOperationStatus::Completed,
        .path = normalized.Unwrap(),
    });
}

auto detail::NormalizeNativeDialogBackendResult(const NativeDialogBackendResult& backend)
    -> Result<std::optional<std::filesystem::path>> {
    switch (backend.state) {
    case NativeDialogBackendState::Selected:
        if (backend.path.empty()) {
            return Result<std::optional<std::filesystem::path>>::Err(
                ErrorCode::InvalidPath, "Native dialog selected an empty path",
                duct::ErrorSubsystem::Platform);
        }
        return Result<std::optional<std::filesystem::path>>::Ok(backend.path);

    case NativeDialogBackendState::Cancelled:
        return Result<std::optional<std::filesystem::path>>::Ok(std::nullopt);

    case NativeDialogBackendState::Error:
        return Result<std::optional<std::filesystem::path>>::Err(
            ErrorCode::PlatformFailure,
            backend.message.empty() ? "Native dialog failed" : backend.message,
            duct::ErrorSubsystem::Platform);
    }

    return Result<std::optional<std::filesystem::path>>::Err(
        ErrorCode::InvalidData, "Native dialog backend returned an unknown state",
        duct::ErrorSubsystem::Platform);
}

auto BeginOpenFileDialog(const NativeFileDialogDesc& desc) -> Result<NativeDialogOperation> {
    return ShowFileDialog(SDL_FILEDIALOG_OPENFILE, desc);
}

auto BeginSaveFileDialog(const NativeFileDialogDesc& desc) -> Result<NativeDialogOperation> {
    return ShowFileDialog(SDL_FILEDIALOG_SAVEFILE, desc);
}

auto BeginSelectFolderDialog(const NativeFolderDialogDesc& desc) -> Result<NativeDialogOperation> {
    return ShowFolderDialog(desc);
}

auto OpenFileDialog(const NativeFileDialogDesc& desc)
    -> Result<std::optional<std::filesystem::path>> {
    auto operation = BeginOpenFileDialog(desc);
    if (operation.IsErr()) {
        return Result<std::optional<std::filesystem::path>>::Err(std::move(operation).TakeError());
    }
    return WaitForDialog(operation.Unwrap());
}

auto SaveFileDialog(const NativeFileDialogDesc& desc)
    -> Result<std::optional<std::filesystem::path>> {
    auto operation = BeginSaveFileDialog(desc);
    if (operation.IsErr()) {
        return Result<std::optional<std::filesystem::path>>::Err(std::move(operation).TakeError());
    }
    return WaitForDialog(operation.Unwrap());
}

auto SelectFolderDialog(const NativeFolderDialogDesc& desc)
    -> Result<std::optional<std::filesystem::path>> {
    auto operation = BeginSelectFolderDialog(desc);
    if (operation.IsErr()) {
        return Result<std::optional<std::filesystem::path>>::Err(std::move(operation).TakeError());
    }
    return WaitForDialog(operation.Unwrap());
}

} // namespace duct::platform
