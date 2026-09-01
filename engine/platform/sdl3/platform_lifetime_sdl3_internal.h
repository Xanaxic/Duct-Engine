#pragma once

#include <thread>

namespace duct::platform::detail {

class SdlWindowRegistry;
class SdlPointerCaptureController;
class SdlRelativePointerController;

/// Shared non-owning lifetime witness carried by Platform and each Window lease.
///
/// The token never owns Platform or its registry. Platform invalidates the pointers before SDL
/// shutdown so an incorrectly late Window destructor reports the ownership violation instead of
/// dereferencing destroyed Platform state or calling SDL after shutdown.
struct SdlPlatformLifetimeState {
    SdlWindowRegistry* registry = nullptr;
    SdlPointerCaptureController* pointerCapture = nullptr;
    SdlRelativePointerController* relativePointer = nullptr;
    std::thread::id ownerThread{};
    bool sdlAlive = false;
};

} // namespace duct::platform::detail
