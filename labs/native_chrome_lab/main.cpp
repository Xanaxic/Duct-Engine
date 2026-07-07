#include "engine/application/application.h"
#include "engine/application/engine_context.h"
#include "engine/application/render_path.h"
#include "labs/native_chrome_lab/native_chrome_lab_render_path.h"

#include <cstdio>
#include <memory>
#include <string>
#include <utility>

namespace {

struct LaunchArgs {
    const char* configPath = "config/engine.toml";
    duct::native_chrome_lab::NativeChromeLabOptions options{};
    bool valid = true;
};

void PrintUsage() {
    std::fprintf(stderr, "usage: native_chrome_lab [--config <path>] [--mode native|custom] "
                         "[--dirty] [--dpi-warning]\n");
}

auto ParseArgs(int argc, char** argv) -> LaunchArgs {
    LaunchArgs args{};
    for (int i = 1; i < argc; ++i) {
        const std::string current = argv[i];
        if (current == "--config" && i + 1 < argc) {
            args.configPath = argv[++i];
        } else if (current == "--mode" && i + 1 < argc) {
            const std::string mode = argv[++i];
            if (mode == "native") {
                args.options.mode = duct::native_chrome_lab::NativeChromeLabMode::Native;
            } else if (mode == "custom") {
                args.options.mode = duct::native_chrome_lab::NativeChromeLabMode::Custom;
            } else {
                args.valid = false;
            }
        } else if (current == "--dirty") {
            args.options.startDirty = true;
        } else if (current == "--dpi-warning") {
            args.options.dpiWarning = true;
        } else {
            args.valid = false;
        }
    }
    return args;
}

} // namespace

int main(int argc, char** argv) {
    const LaunchArgs args = ParseArgs(argc, argv);
    if (!args.valid) {
        PrintUsage();
        return 2;
    }

    duct::app::ApplicationDesc desc;
    desc.configPath = args.configPath;
    desc.renderPathRequiresEngineResources = true;
    desc.windowChromeMode = duct::native_chrome_lab::ToWindowChromeMode(args.options.mode);
    desc.renderPathFactory =
        [options = args.options](
            duct::app::EngineContext& context,
            const std::string& shaderDir) -> duct::Result<std::unique_ptr<duct::app::IRenderPath>> {
        auto path =
            duct::native_chrome_lab::NativeChromeLabRenderPath::Create(context, shaderDir, options);
        if (path.IsErr()) {
            return duct::Result<std::unique_ptr<duct::app::IRenderPath>>::Err(
                path.GetError(), std::string(path.GetMessage()));
        }
        return duct::Result<std::unique_ptr<duct::app::IRenderPath>>::Ok(std::move(path).Unwrap());
    };

    auto app = duct::app::Application::Create(desc);
    if (app.IsErr()) {
        std::fprintf(stderr, "native_chrome_lab create failed: %s\n",
                     std::string(app.GetMessage()).c_str());
        return 1;
    }

    auto application = std::move(app).Unwrap();
    auto run = application.Run();
    if (run.IsErr()) {
        std::fprintf(stderr, "native_chrome_lab run failed: %s\n",
                     std::string(run.GetMessage()).c_str());
        return 1;
    }
    return 0;
}
