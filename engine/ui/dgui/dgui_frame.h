#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/ui_runtime/ui_frame_contract.h"
#include "engine/ui/ui_runtime/ui_resource_handles.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace duct::dgui {

class DguiRuntime;
class DguiWindowScope;
class DguiCanvas;

enum class DguiSemanticTargetKind : std::uint8_t {
    HitTarget = 0,
    VerticalScrollbarThumb,
};

struct DguiSemanticTarget {
    std::string id;
    DguiSemanticTargetKind kind = DguiSemanticTargetKind::HitTarget;
    DguiRect logicalRect{};
};

struct DguiMainViewportResizePresentationDesc {
    std::string_view label{};
    std::uint32_t backgroundColor = 0;
    std::uint32_t labelColor = 0xFFFFFFFFU;
};

class DguiFrame final {
  public:
    DguiFrame() = default;
    ~DguiFrame();

    DguiFrame(const DguiFrame&) = delete;
    auto operator=(const DguiFrame&) -> DguiFrame& = delete;
    DguiFrame(DguiFrame&& other) noexcept;
    auto operator=(DguiFrame&& other) noexcept -> DguiFrame&;

    [[nodiscard]] auto HostToken() const noexcept -> ui_runtime::UiHostFrameToken {
        return hostToken_;
    }
    [[nodiscard]] auto Context() noexcept -> DguiContext& { return context_; }
    [[nodiscard]] auto Context() const noexcept -> const DguiContext& { return context_; }
    [[nodiscard]] auto IsActive() const noexcept -> bool { return active_; }
    [[nodiscard]] auto ObserveSemanticTarget(std::string_view id) -> Result<void>;
    [[nodiscard]] auto ObservedSemanticTarget() const -> Result<DguiSemanticTarget>;
    [[nodiscard]] auto
    DrawMainViewportResizePresentation(const DguiMainViewportResizePresentationDesc& desc)
        -> Result<void>;

    // End only finalizes the DGUI semantic recording session.  The backend
    // still owns native EndFrame/Render and must be called by the app layer.
    [[nodiscard]] auto End() -> Result<ui_runtime::UiSemanticFrameToken>;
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
    [[nodiscard]] auto RecordSemanticTarget(std::string_view id, DguiSemanticTargetKind kind,
                                            DguiRect logicalRect) -> Result<void>;

    DguiRuntime* runtime_ = nullptr;
    DguiContext context_{};
    ui_runtime::UiHostFrameToken hostToken_{};
    std::vector<WindowScopeRecord> windowScopes_{};
    std::uint64_t nextScopeId_ = 1;
    bool active_ = false;

    friend class DguiRuntime;
    friend class DguiWindowScope;
    friend class DguiCanvas;
};

class DguiRuntime final {
  public:
    DguiRuntime() = default;

    DguiRuntime(const DguiRuntime&) = delete;
    auto operator=(const DguiRuntime&) -> DguiRuntime& = delete;
    DguiRuntime(DguiRuntime&&) = delete;
    auto operator=(DguiRuntime&&) -> DguiRuntime& = delete;

    [[nodiscard]] auto BeginFrame(ui_runtime::UiHostFrameToken hostToken,
                                  const ui_runtime::UiDrawContext& ui) -> Result<DguiFrame>;
    [[nodiscard]] auto IsFrameActive(std::uint64_t serial) const noexcept -> bool;
    // Clear generation-owned semantic state after the native backend has been
    // quiesced. Reset during an active frame is a contract violation.
    void Reset() noexcept;

  private:
    struct SemanticScopeRecord {
        std::uint64_t id = 0;
        DguiSemanticScopeKind kind = DguiSemanticScopeKind::Style;
        bool nativeEndRequired = false;
        std::uint8_t variant = 0;
        void* nativeTarget = nullptr;
    };

    [[nodiscard]] auto CompleteFrame(std::uint64_t serial) -> Result<void>;
    [[nodiscard]] auto AbortFrame(std::uint64_t serial) -> Result<void>;
    [[nodiscard]] auto RegisterSemanticScope(std::uint64_t serial, DguiSemanticScopeKind kind,
                                             bool nativeEndRequired, std::uint8_t variant,
                                             void* nativeTarget = nullptr) -> Result<std::uint64_t>;
    [[nodiscard]] auto CloseSemanticScope(std::uint64_t serial, std::uint64_t id,
                                          DguiSemanticScopeKind kind, bool nativeEndRequired,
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
                                            DguiSemanticTargetKind kind, DguiRect logicalRect)
        -> Result<void>;
    [[nodiscard]] auto ObservedSemanticTarget(std::uint64_t serial) const
        -> Result<DguiSemanticTarget>;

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
    std::optional<DguiSemanticTarget> observedSemanticTarget_{};

    friend class DguiFrame;
    friend class DguiContext;
    friend auto detail::BuildDguiContext(DguiRuntime&, ui_runtime::UiHostFrameToken,
                                         const ui_runtime::UiDrawContext&) -> Result<DguiContext>;
};

enum class DguiWindowKind : std::uint8_t {
    Normal,
    Modal,
    Child,
};

enum class DguiWindowPlacement : std::uint8_t {
    Default,
    MainWorkArea,
    MainViewportOverlay,
};

struct DguiWindowDesc {
    const char* stableId = nullptr;
    const char* title = nullptr;
    DguiWindowKind kind = DguiWindowKind::Normal;
    DguiWindowPlacement placement = DguiWindowPlacement::Default;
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

class DguiWindowScope final {
  public:
    DguiWindowScope() = default;
    ~DguiWindowScope();

    DguiWindowScope(const DguiWindowScope&) = delete;
    auto operator=(const DguiWindowScope&) -> DguiWindowScope& = delete;
    DguiWindowScope(DguiWindowScope&& other) noexcept;
    auto operator=(DguiWindowScope&& other) noexcept -> DguiWindowScope&;

    [[nodiscard]] static auto Begin(DguiFrame& frame, const DguiWindowDesc& desc)
        -> Result<DguiWindowScope>;

    /// Fixed screen-space preview with a separate, input-transparent viewport when enabled.
    /// The scope borrows the active frame; stopping submission retires its native window.
    [[nodiscard]] static auto BeginPointerPreview(DguiFrame& frame, std::string_view stableId,
                                                  DguiRect rect) -> Result<DguiWindowScope>;

    [[nodiscard]] auto IsVisible() const noexcept -> bool { return visible_; }
    [[nodiscard]] auto IsActive() const noexcept -> bool { return active_; }
    [[nodiscard]] auto End() -> Result<void>;

  private:
    DguiFrame* frame_ = nullptr;
    DguiWindowKind kind_ = DguiWindowKind::Normal;
    bool active_ = false;
    bool visible_ = false;
    bool nativeEndRequired_ = false;
    std::uint8_t nativeStyleToken_ = 0;
    std::uint64_t scopeId_ = 0;
};

[[nodiscard]] auto HashStableId(std::string_view stableId) noexcept -> std::uint64_t;

} // namespace duct::dgui
