#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/dgui/dgui_input.h"
#include "engine/ui/ui_runtime/ui_frame_contract.h"
#include "engine/ui/ui_runtime/ui_resource_handles.h"

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace duct::dgui {

class Runtime;
class WindowScope;
class Canvas;

enum class SemanticTargetKind : std::uint8_t {
    HitTarget = 0,
    VerticalScrollbarThumb,
};

struct SemanticTarget {
    std::string id;
    SemanticTargetKind kind = SemanticTargetKind::HitTarget;
    Rect logicalRect{};
};

struct MainViewportResizePresentationDesc {
    std::string_view label{};
    std::uint32_t backgroundColor = 0;
    std::uint32_t labelColor = 0xFFFFFFFFU;
};

class Frame final {
  public:
    Frame() = default;
    ~Frame();

    Frame(const Frame&) = delete;
    auto operator=(const Frame&) -> Frame& = delete;
    Frame(Frame&& other) noexcept;
    auto operator=(Frame&& other) noexcept -> Frame&;

    [[nodiscard]] auto HostToken() const noexcept -> ui_runtime::HostFrameToken {
        return hostToken_;
    }
    [[nodiscard]] auto Context() noexcept -> dgui::Context& { return context_; }
    [[nodiscard]] auto Context() const noexcept -> const dgui::Context& { return context_; }
    [[nodiscard]] auto IsActive() const noexcept -> bool { return active_; }
    [[nodiscard]] auto ObserveSemanticTarget(std::string_view id) -> Result<void>;
    [[nodiscard]] auto ObservedSemanticTarget() const -> Result<SemanticTarget>;
    [[nodiscard]] auto
    DrawMainViewportResizePresentation(const MainViewportResizePresentationDesc& desc)
        -> Result<void>;

    // End only finalizes the DGUI semantic recording session.  The backend
    // still owns native EndFrame/Render and must be called by the app layer.
    [[nodiscard]] auto End() -> Result<ui_runtime::SemanticFrameToken>;
    [[nodiscard]] auto Abort() -> Result<void>;

  private:
    struct WindowScopeRecord {
        std::uint64_t id = 0;
        std::uint8_t kind = 0;
        bool nativeEndRequired = false;
        std::uint8_t nativeStyleToken = 0;
    };

    [[nodiscard]] auto RegisterWindowScope(std::uint8_t kind, bool nativeEndRequired,
                                           std::uint8_t nativeStyleToken) -> std::uint64_t;
    [[nodiscard]] auto CloseWindowScope(std::uint64_t id, std::uint8_t kind, bool nativeEndRequired,
                                        std::uint8_t nativeStyleToken) -> Result<void>;
    [[nodiscard]] auto RecordSemanticTarget(std::string_view id, SemanticTargetKind kind,
                                            Rect logicalRect) -> Result<void>;

    Runtime* runtime_ = nullptr;
    dgui::Context context_{};
    ui_runtime::HostFrameToken hostToken_{};
    std::vector<WindowScopeRecord> windowScopes_{};
    std::uint64_t nextScopeId_ = 1;
    bool active_ = false;

    friend class Runtime;
    friend class WindowScope;
    friend class Canvas;
    friend struct detail::ContextAccess;
};

class Runtime final {
  public:
    Runtime() = default;

    Runtime(const Runtime&) = delete;
    auto operator=(const Runtime&) -> Runtime& = delete;
    Runtime(Runtime&&) = delete;
    auto operator=(Runtime&&) -> Runtime& = delete;

    [[nodiscard]] auto BeginFrame(ui_runtime::HostFrameToken hostToken,
                                  const ui_runtime::UiDrawContext& ui) -> Result<Frame>;
    [[nodiscard]] auto IsFrameActive(std::uint64_t serial) const noexcept -> bool;
    // Clear generation-owned semantic state after the native backend has been
    // quiesced. Reset during an active frame is a contract violation.
    void Reset() noexcept;
    [[nodiscard]] auto InputObservations() const noexcept -> std::span<const InputObservation> {
        return inputObservations_;
    }

  private:
    struct NumberEditSession {
        std::uint64_t observedFrame = 0;
        std::uint64_t inputGeneration = 0;
        double initial = 0;
        double raw = 0;
        float pressX = 0;
        float previousX = 0;
        bool dragging = false;
        bool textEditing = false;
        std::array<char, 256> buffer{};
    };

    struct SemanticScopeRecord {
        std::uint64_t id = 0;
        SemanticScopeKind kind = SemanticScopeKind::Style;
        bool nativeEndRequired = false;
        std::uint8_t variant = 0;
        void* nativeTarget = nullptr;
        Rect clipRect{};
    };

    [[nodiscard]] auto CompleteFrame(std::uint64_t serial) -> Result<void>;
    [[nodiscard]] auto AbortFrame(std::uint64_t serial) -> Result<void>;
    [[nodiscard]] auto RegisterSemanticScope(std::uint64_t serial, SemanticScopeKind kind,
                                             bool nativeEndRequired, std::uint8_t variant,
                                             void* nativeTarget = nullptr, Rect clipRect = {})
        -> Result<std::uint64_t>;
    [[nodiscard]] auto ClipHitRect(void* nativeTarget, Rect rect) const noexcept -> Rect;
    [[nodiscard]] auto CloseSemanticScope(std::uint64_t serial, std::uint64_t id,
                                          SemanticScopeKind kind, bool nativeEndRequired,
                                          std::uint8_t variant) -> Result<void>;
    [[nodiscard]] auto HasSemanticScopes(std::uint64_t serial) const noexcept -> bool;
    [[nodiscard]] auto AbortSemanticScopes(std::uint64_t serial) -> Result<void>;
    [[nodiscard]] auto ValidatePopupOpenRequest(std::uint64_t serial, std::string_view stableId)
        -> Result<void>;
    [[nodiscard]] auto RegisterVisibleModal(std::uint64_t serial, std::string_view stableId,
                                            std::uint32_t nativeId) -> Result<void>;
    [[nodiscard]] auto CloseActiveModal(std::uint64_t serial) -> Result<void>;
    [[nodiscard]] auto ObserveSemanticTarget(std::uint64_t serial, std::string_view id)
        -> Result<void>;
    [[nodiscard]] auto RecordSemanticTarget(std::uint64_t serial, std::string_view id,
                                            SemanticTargetKind kind, Rect logicalRect)
        -> Result<void>;
    [[nodiscard]] auto ObservedSemanticTarget(std::uint64_t serial) const -> Result<SemanticTarget>;
    void RecordScopeCleanupFailure(Result<void> failure) noexcept;
    [[nodiscard]] auto TakeScopeCleanupFailure() noexcept -> std::optional<Error>;
    void ClearScopeCleanupFailure() noexcept;

    std::uint64_t activeSerial_ = 0;
    // Process-unique lifecycle identity allocated lazily by BeginFrame and
    // invalidated by Reset. It is consumed by generation-bound DGUI handles.
    std::uint64_t generation_ = 0;
    std::uint64_t nextScopeId_ = 1;
    std::vector<SemanticScopeRecord> semanticScopes_{};
    std::string activeModalStableId_{};
    std::string visibleModalStableId_{};
    std::uint32_t activeModalNativeId_ = 0;
    std::string observedSemanticTargetId_{};
    std::optional<SemanticTarget> observedSemanticTarget_{};
    std::optional<Error> deferredScopeCleanupError_{};
    std::vector<InputObservation> inputObservations_;
    std::unordered_map<std::uint32_t, NumberEditSession> numberEdits_;
    struct DwellState {
        std::uint32_t id = 0;
        int frame = 0;
        Vec2 startPointer{};
        double since = 0;
        bool keyboard = false;
        bool dismissed = false;
        bool ready = false;
    } dwell_;

    friend class Frame;
    friend class Context;
    friend struct detail::ContextAccess;
    friend auto NumberEdit(const Context&, const NumberEditDesc&) -> Result<NumberEditResult>;
    friend auto detail::BuildContext(Runtime&, ui_runtime::HostFrameToken,
                                     const ui_runtime::UiDrawContext&) -> Result<Context>;
};

enum class WindowKind : std::uint8_t {
    Normal,
    Modal,
    Child,
};

enum class WindowPlacement : std::uint8_t {
    Default,
    MainWorkArea,
    MainViewportOverlay,
};

struct WindowDesc {
    const char* stableId = nullptr;
    const char* title = nullptr;
    WindowKind kind = WindowKind::Normal;
    WindowPlacement placement = WindowPlacement::Default;
    float topInset = 0.0F;
    float overlayHeight = 0.0F;
    bool noSavedState = false;
    bool noBackground = false;
    bool noTitleBar = false;
    bool noCollapse = false;
    bool noResize = false;
    bool noMove = false;
    bool noBringToFront = false;
    bool noNavigation = false;
    bool noScrollbar = false;
    bool noScrollWithMouse = false;
    bool noWindowPadding = false;
    bool noWindowBorder = false;
    bool autoResize = false;
    bool menuBar = false;
    /// Optional owned state for a closable normal/modal window. DGUI borrows
    /// the pointer only for the native Begin call.
    bool* open = nullptr;
};

class WindowScope final {
  public:
    WindowScope() = default;
    ~WindowScope();

    WindowScope(const WindowScope&) = delete;
    auto operator=(const WindowScope&) -> WindowScope& = delete;
    WindowScope(WindowScope&& other) noexcept;
    auto operator=(WindowScope&& other) noexcept -> WindowScope&;

    [[nodiscard]] static auto Begin(Frame& frame, const WindowDesc& desc) -> Result<WindowScope>;

    /// Fixed screen-space preview with a separate, input-transparent viewport when enabled.
    /// The scope borrows the active frame; stopping submission retires its native window.
    [[nodiscard]] static auto BeginPointerPreview(Frame& frame, std::string_view stableId,
                                                  Rect rect) -> Result<WindowScope>;

    [[nodiscard]] auto IsVisible() const noexcept -> bool { return visible_; }
    [[nodiscard]] auto IsActive() const noexcept -> bool { return active_; }
    [[nodiscard]] auto End() -> Result<void>;

  private:
    Frame* frame_ = nullptr;
    WindowKind kind_ = WindowKind::Normal;
    bool active_ = false;
    bool visible_ = false;
    bool nativeEndRequired_ = false;
    std::uint8_t nativeStyleToken_ = 0;
    std::uint64_t scopeId_ = 0;
};

[[nodiscard]] auto HashStableId(std::string_view stableId) noexcept -> std::uint64_t;

} // namespace duct::dgui
