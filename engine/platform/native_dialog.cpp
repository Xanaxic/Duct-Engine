#include "native_dialog.h"

#include "window.h"

#include "engine/core/error/error_code.h"

#include <SDL3/SDL_dialog.h>
#include <SDL3/SDL_error.h>
#include <SDL3/SDL_events.h>
#include <SDL3/SDL_properties.h>
#include <SDL3/SDL_video.h>

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace duct::platform {

namespace {

struct NativeDialogWaitState {
    std::mutex mutex;
    std::condition_variable completed;
    bool done = false;
    NativeDialogBackendResult result;
};

[[nodiscard]] auto SdlErrorMessage(std::string prefix) -> std::string {
    const char* sdlError = SDL_GetError();
    if (sdlError == nullptr || sdlError[0] == '\0') {
        return prefix;
    }
    return prefix + ": " + sdlError;
}

void SDLCALL DialogCallback(void* userdata, const char* const* filelist, int /*filter*/) {
    auto* state = static_cast<NativeDialogWaitState*>(userdata);
    NativeDialogBackendResult result;
    if (filelist == nullptr) {
        result.state = NativeDialogBackendState::Error;
        result.message = SdlErrorMessage("SDL native file dialog failed");
    } else if (filelist[0] == nullptr) {
        result.state = NativeDialogBackendState::Cancelled;
    } else {
        result.state = NativeDialogBackendState::Selected;
        result.path = std::filesystem::path(filelist[0]);
    }

    {
        std::lock_guard lock(state->mutex);
        state->result = std::move(result);
        state->done = true;
    }
    state->completed.notify_one();
}

[[nodiscard]] auto ValidateFilters(const std::vector<NativeDialogFilter>& filters) -> Result<void> {
    for (const auto& filter : filters) {
        if (filter.name.empty()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Native dialog filter name must not be empty");
        }
        if (filter.pattern.empty()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Native dialog filter pattern must not be empty");
        }
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto BuildInitialLocation(const NativeFileDialogDesc& desc) -> std::string {
    if (desc.initialDirectory.empty()) {
        return desc.defaultFileName;
    }
    if (desc.defaultFileName.empty()) {
        return desc.initialDirectory.string();
    }
    return (desc.initialDirectory / desc.defaultFileName).string();
}

[[nodiscard]] auto BuildInitialLocation(const NativeFolderDialogDesc& desc) -> std::string {
    return desc.initialDirectory.string();
}

[[nodiscard]] auto SetStringPropertyIfPresent(SDL_PropertiesID props, const char* name,
                                              const std::string& value) -> Result<void> {
    if (value.empty()) {
        return Result<void>::Ok();
    }
    if (!SDL_SetStringProperty(props, name, value.c_str())) {
        return Result<void>::Err(ErrorCode::Unknown,
                                 SdlErrorMessage("SDL_SetStringProperty failed"));
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto SetPointerProperty(SDL_PropertiesID props, const char* name, void* value)
    -> Result<void> {
    if (!SDL_SetPointerProperty(props, name, value)) {
        return Result<void>::Err(ErrorCode::Unknown,
                                 SdlErrorMessage("SDL_SetPointerProperty failed"));
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto SetNumberProperty(SDL_PropertiesID props, const char* name, std::int64_t value)
    -> Result<void> {
    if (!SDL_SetNumberProperty(props, name, value)) {
        return Result<void>::Err(ErrorCode::Unknown,
                                 SdlErrorMessage("SDL_SetNumberProperty failed"));
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto SetBooleanProperty(SDL_PropertiesID props, const char* name, bool value)
    -> Result<void> {
    if (!SDL_SetBooleanProperty(props, name, value)) {
        return Result<void>::Err(ErrorCode::Unknown,
                                 SdlErrorMessage("SDL_SetBooleanProperty failed"));
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto WaitForDialog(NativeDialogWaitState& state)
    -> Result<std::optional<std::filesystem::path>> {
    using namespace std::chrono_literals;
    std::unique_lock lock(state.mutex);
    while (!state.done) {
        if (state.completed.wait_for(lock, 10ms, [&state] { return state.done; })) {
            break;
        }
        lock.unlock();
        SDL_PumpEvents();
        lock.lock();
    }
    const auto result = state.result;
    lock.unlock();
    return NormalizeNativeDialogBackendResult(result);
}

[[nodiscard]] auto ShowFileDialog(SDL_FileDialogType type, const NativeFileDialogDesc& desc)
    -> Result<std::optional<std::filesystem::path>> {
    if (desc.owner == nullptr) {
        return Result<std::optional<std::filesystem::path>>::Err(
            ErrorCode::InvalidData, "Native file dialog requires an owner window");
    }
    auto filtersValid = ValidateFilters(desc.filters);
    if (filtersValid.IsErr()) {
        return Result<std::optional<std::filesystem::path>>::Err(
            filtersValid.GetError(), std::string(filtersValid.GetMessage()));
    }
    auto nativeHandle = desc.owner->GetNativeHandle();
    if (nativeHandle.IsErr()) {
        return Result<std::optional<std::filesystem::path>>::Err(
            nativeHandle.GetError(), std::string(nativeHandle.GetMessage()));
    }

    std::vector<SDL_DialogFileFilter> sdlFilters;
    sdlFilters.reserve(desc.filters.size());
    for (const auto& filter : desc.filters) {
        sdlFilters.push_back(SDL_DialogFileFilter{
            .name = filter.name.c_str(),
            .pattern = filter.pattern.c_str(),
        });
    }

    const auto initialLocation = BuildInitialLocation(desc);
    SDL_PropertiesID props = SDL_CreateProperties();
    if (props == 0) {
        return Result<std::optional<std::filesystem::path>>::Err(
            ErrorCode::Unknown, SdlErrorMessage("SDL_CreateProperties failed"));
    }

    auto cleanupProps = [props]() { SDL_DestroyProperties(props); };
    if (auto set = SetPointerProperty(props, SDL_PROP_FILE_DIALOG_WINDOW_POINTER,
                                      static_cast<SDL_Window*>(nativeHandle.Unwrap()));
        set.IsErr()) {
        cleanupProps();
        return Result<std::optional<std::filesystem::path>>::Err(set.GetError(),
                                                                 std::string(set.GetMessage()));
    }
    if (!sdlFilters.empty()) {
        if (auto set =
                SetPointerProperty(props, SDL_PROP_FILE_DIALOG_FILTERS_POINTER, sdlFilters.data());
            set.IsErr()) {
            cleanupProps();
            return Result<std::optional<std::filesystem::path>>::Err(set.GetError(),
                                                                     std::string(set.GetMessage()));
        }
        if (auto set = SetNumberProperty(props, SDL_PROP_FILE_DIALOG_NFILTERS_NUMBER,
                                         static_cast<std::int64_t>(sdlFilters.size()));
            set.IsErr()) {
            cleanupProps();
            return Result<std::optional<std::filesystem::path>>::Err(set.GetError(),
                                                                     std::string(set.GetMessage()));
        }
    }
    if (auto set = SetStringPropertyIfPresent(props, SDL_PROP_FILE_DIALOG_LOCATION_STRING,
                                              initialLocation);
        set.IsErr()) {
        cleanupProps();
        return Result<std::optional<std::filesystem::path>>::Err(set.GetError(),
                                                                 std::string(set.GetMessage()));
    }
    if (auto set = SetStringPropertyIfPresent(props, SDL_PROP_FILE_DIALOG_TITLE_STRING, desc.title);
        set.IsErr()) {
        cleanupProps();
        return Result<std::optional<std::filesystem::path>>::Err(set.GetError(),
                                                                 std::string(set.GetMessage()));
    }
    if (auto set = SetBooleanProperty(props, SDL_PROP_FILE_DIALOG_MANY_BOOLEAN, false);
        set.IsErr()) {
        cleanupProps();
        return Result<std::optional<std::filesystem::path>>::Err(set.GetError(),
                                                                 std::string(set.GetMessage()));
    }

    NativeDialogWaitState state;
    SDL_ShowFileDialogWithProperties(type, DialogCallback, &state, props);
    cleanupProps();
    return WaitForDialog(state);
}

[[nodiscard]] auto ShowFolderDialog(const NativeFolderDialogDesc& desc)
    -> Result<std::optional<std::filesystem::path>> {
    if (desc.owner == nullptr) {
        return Result<std::optional<std::filesystem::path>>::Err(
            ErrorCode::InvalidData, "Native folder dialog requires an owner window");
    }
    auto nativeHandle = desc.owner->GetNativeHandle();
    if (nativeHandle.IsErr()) {
        return Result<std::optional<std::filesystem::path>>::Err(
            nativeHandle.GetError(), std::string(nativeHandle.GetMessage()));
    }

    const auto initialLocation = BuildInitialLocation(desc);
    SDL_PropertiesID props = SDL_CreateProperties();
    if (props == 0) {
        return Result<std::optional<std::filesystem::path>>::Err(
            ErrorCode::Unknown, SdlErrorMessage("SDL_CreateProperties failed"));
    }
    auto cleanupProps = [props]() { SDL_DestroyProperties(props); };

    if (auto set = SetPointerProperty(props, SDL_PROP_FILE_DIALOG_WINDOW_POINTER,
                                      static_cast<SDL_Window*>(nativeHandle.Unwrap()));
        set.IsErr()) {
        cleanupProps();
        return Result<std::optional<std::filesystem::path>>::Err(set.GetError(),
                                                                 std::string(set.GetMessage()));
    }
    if (auto set = SetStringPropertyIfPresent(props, SDL_PROP_FILE_DIALOG_LOCATION_STRING,
                                              initialLocation);
        set.IsErr()) {
        cleanupProps();
        return Result<std::optional<std::filesystem::path>>::Err(set.GetError(),
                                                                 std::string(set.GetMessage()));
    }
    if (auto set = SetStringPropertyIfPresent(props, SDL_PROP_FILE_DIALOG_TITLE_STRING, desc.title);
        set.IsErr()) {
        cleanupProps();
        return Result<std::optional<std::filesystem::path>>::Err(set.GetError(),
                                                                 std::string(set.GetMessage()));
    }

    NativeDialogWaitState state;
    SDL_ShowFileDialogWithProperties(SDL_FILEDIALOG_OPENFOLDER, DialogCallback, &state, props);
    cleanupProps();
    return WaitForDialog(state);
}

} // namespace

auto NormalizeNativeDialogBackendResult(const NativeDialogBackendResult& backend)
    -> Result<std::optional<std::filesystem::path>> {
    switch (backend.state) {
    case NativeDialogBackendState::Selected:
        if (backend.path.empty()) {
            return Result<std::optional<std::filesystem::path>>::Err(
                ErrorCode::InvalidPath, "Native dialog selected an empty path");
        }
        return Result<std::optional<std::filesystem::path>>::Ok(backend.path);

    case NativeDialogBackendState::Cancelled:
        return Result<std::optional<std::filesystem::path>>::Ok(std::nullopt);

    case NativeDialogBackendState::Error:
        return Result<std::optional<std::filesystem::path>>::Err(
            ErrorCode::Unknown, backend.message.empty() ? "Native dialog failed" : backend.message);
    }

    return Result<std::optional<std::filesystem::path>>::Err(
        ErrorCode::InvalidData, "Native dialog backend returned an unknown state");
}

auto OpenFileDialog(const NativeFileDialogDesc& desc)
    -> Result<std::optional<std::filesystem::path>> {
    return ShowFileDialog(SDL_FILEDIALOG_OPENFILE, desc);
}

auto SaveFileDialog(const NativeFileDialogDesc& desc)
    -> Result<std::optional<std::filesystem::path>> {
    return ShowFileDialog(SDL_FILEDIALOG_SAVEFILE, desc);
}

auto SelectFolderDialog(const NativeFolderDialogDesc& desc)
    -> Result<std::optional<std::filesystem::path>> {
    return ShowFolderDialog(desc);
}

} // namespace duct::platform
