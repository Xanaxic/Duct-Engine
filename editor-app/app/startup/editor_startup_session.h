#pragma once

#include "engine/application/startup_transaction.h"
#include "engine/platform/startup_presentation/startup_window.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string_view>
#include <thread>
#include <vector>

namespace duct::editor {

enum class EditorStartupLaunchSource : std::uint8_t {
    ProjectManager,
    CommandLine,
};

class EditorStartupSession;

namespace detail {

struct EditorStartupProductModelControl;
class EditorStartupSessionFactory;

} // namespace detail

class EditorStartupSession final {
  public:
    [[nodiscard]] static auto Create(std::vector<app::StartupGateSpec> productPlan,
                                     startup_presentation::StartupSplashSpec visualSpec,
                                     EditorStartupLaunchSource launchSource)
        -> Result<EditorStartupSession>;

    EditorStartupSession(EditorStartupSession&&) noexcept = default;
    auto operator=(EditorStartupSession&&) noexcept -> EditorStartupSession& = default;

    EditorStartupSession(const EditorStartupSession&) = delete;
    auto operator=(const EditorStartupSession&) -> EditorStartupSession& = delete;

    [[nodiscard]] auto ShareTransaction() const -> std::shared_ptr<app::StartupTransaction>;

    // Mutates only the observer-owned product model. The next transaction emission publishes the
    // subject with its own sequence; this function never writes the native presentation directly.
    [[nodiscard]] auto UpdateProjectSubject(std::string_view validatedProjectName) -> Result<void>;

    // Returns at most one creation/capability diagnostic followed by the transaction's at-most-one
    // observer diagnostic. Presentation failures never change real startup transaction state.
    [[nodiscard]] auto TakePresentationDiagnostic() -> std::optional<Error>;

  private:
    EditorStartupSession(std::shared_ptr<app::StartupTransaction> transaction,
                         std::weak_ptr<detail::EditorStartupProductModelControl> productModel,
                         std::optional<Error> presentationDiagnostic,
                         std::thread::id ownerThread) noexcept;

    std::shared_ptr<app::StartupTransaction> transaction_;
    std::weak_ptr<detail::EditorStartupProductModelControl> productModel_;
    std::optional<Error> presentationDiagnostic_;
    std::thread::id ownerThread_;

    friend class detail::EditorStartupSessionFactory;
};

} // namespace duct::editor
