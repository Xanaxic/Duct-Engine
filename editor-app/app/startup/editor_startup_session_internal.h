#pragma once

#include "editor_startup_session.h"

#include <functional>
#include <memory>
#include <vector>

namespace duct::editor::detail {

// Internal presentation lifetime boundary. Production owns a native StartupWindow through this
// interface; unit tests replace only this leaf so transaction/session behavior never opens a
// window. It is intentionally absent from the public product header.
class IEditorStartupPresentation {
  public:
    virtual ~IEditorStartupPresentation() = default;

    [[nodiscard]] virtual auto Update(startup_presentation::StartupSplashSnapshot snapshot)
        -> Result<void> = 0;
    [[nodiscard]] virtual auto Close() -> Result<void> = 0;
};

using EditorStartupPresentationFactory =
    std::function<Result<std::unique_ptr<IEditorStartupPresentation>>(
        startup_presentation::StartupSplashSpec, startup_presentation::StartupSplashSnapshot,
        std::shared_ptr<startup_presentation::IStartupWindowEventSink>)>;

class EditorStartupSessionFactory final {
  public:
    // Test seam for the presentation leaf only. Product callers use EditorStartupSession::Create.
    [[nodiscard]] static auto
    CreateWithFactory(std::vector<app::StartupGateSpec> productPlan,
                      startup_presentation::StartupSplashSpec visualSpec,
                      EditorStartupLaunchSource launchSource,
                      const EditorStartupPresentationFactory& presentationFactory)
        -> Result<EditorStartupSession>;
};

} // namespace duct::editor::detail
