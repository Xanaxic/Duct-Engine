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

enum class StartupLaunchSource : std::uint8_t {
    ProjectManager,
    CommandLine,
};

class StartupSession;

namespace detail {

struct StartupProductModelControl;
class StartupSessionFactory;

} // namespace detail

class StartupSession final {
  public:
    [[nodiscard]] static auto Create(std::vector<app::StartupGateSpec> productPlan,
                                     startup_presentation::StartupSplashSpec visualSpec,
                                     StartupLaunchSource launchSource)
        -> Result<StartupSession>;

    StartupSession(StartupSession&&) noexcept = default;
    auto operator=(StartupSession&&) noexcept -> StartupSession& = default;

    StartupSession(const StartupSession&) = delete;
    auto operator=(const StartupSession&) -> StartupSession& = delete;

    [[nodiscard]] auto ShareTransaction() const -> std::shared_ptr<app::StartupTransaction>;

    // Mutates only the observer-owned product model. The next transaction emission publishes the
    // subject with its own sequence; this function never writes the native presentation directly.
    [[nodiscard]] auto UpdateProjectSubject(std::string_view validatedProjectName) -> Result<void>;

    // Returns at most one creation/capability diagnostic followed by the transaction's at-most-one
    // observer diagnostic. Presentation failures never change real startup transaction state.
    [[nodiscard]] auto TakePresentationDiagnostic() -> std::optional<Error>;

  private:
    StartupSession(std::shared_ptr<app::StartupTransaction> transaction,
                         std::weak_ptr<detail::StartupProductModelControl> productModel,
                         std::optional<Error> presentationDiagnostic,
                         std::thread::id ownerThread) noexcept;

    std::shared_ptr<app::StartupTransaction> transaction_;
    std::weak_ptr<detail::StartupProductModelControl> productModel_;
    std::optional<Error> presentationDiagnostic_;
    std::thread::id ownerThread_;

    friend class detail::StartupSessionFactory;
};

} // namespace duct::editor
