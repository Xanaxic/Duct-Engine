#include "engine/application/application.h"
#include "engine/application/engine_context.h"
#include "engine/application/render_path.h"
#include "labs/rendering_lab/rendering_lab_render_path.h"

#include <cstdio>
#include <memory>
#include <string>
#include <utility>

namespace {

struct LaunchArgs {
    const char* configPath = "config/engine.toml";
};

auto ParseArgs(int argc, char** argv) -> LaunchArgs {
    LaunchArgs args{};
    for (int i = 1; i < argc; ++i) {
        const std::string current = argv[i];
        if (current == "--config" && i + 1 < argc) {
            args.configPath = argv[++i];
        }
    }
    return args;
}

} // namespace

int main(int argc, char** argv) {
    const LaunchArgs args = ParseArgs(argc, argv);

    duct::app::ApplicationDesc desc;
    desc.configPath = args.configPath;
    desc.renderPathFactory =
        [](duct::app::EngineContext& context,
           const std::string& shaderDir) -> duct::Result<std::unique_ptr<duct::app::IRenderPath>> {
        auto path = duct::rendering_lab::RenderingLabRenderPath::Create(context, shaderDir);
        if (path.IsErr()) {
            return duct::Result<std::unique_ptr<duct::app::IRenderPath>>::Err(
                path.GetError(), std::string(path.GetMessage()));
        }
        return duct::Result<std::unique_ptr<duct::app::IRenderPath>>::Ok(std::move(path).Unwrap());
    };

    auto app = duct::app::Application::Create(desc);
    if (app.IsErr()) {
        std::fprintf(stderr, "rendering_lab create failed: %s\n",
                     std::string(app.GetMessage()).c_str());
        return 1;
    }

    auto application = std::move(app).Unwrap();
    auto run = application.Run();
    if (run.IsErr()) {
        std::fprintf(stderr, "rendering_lab run failed: %s\n",
                     std::string(run.GetMessage()).c_str());
        return 1;
    }
    return 0;
}
