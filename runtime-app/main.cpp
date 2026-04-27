#include "engine/application/application.h"
#include "engine/core/core.h"
#include "engine/core/log/log.h"

#include <cstdio>

int main() {
    using namespace duct;

    printf("Duct Runtime %s\n", core::VersionString());

    auto appResult = app::Application::Create(app::ApplicationDesc{});
    if (appResult.IsErr()) {
        printf("FATAL: Failed to create application: %s\n",
               appResult.GetMessage().data());
        return 1;
    }

    auto app = std::move(appResult).Unwrap();

    auto runResult = app.Run();
    if (runResult.IsErr()) {
        printf("FATAL: Application run failed: %s\n",
               runResult.GetMessage().data());
        return 1;
    }

    return 0;
}
