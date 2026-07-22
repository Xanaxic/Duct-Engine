#include "engine/application/application.h"
#include "engine/application/render_path_runtime_contract.h"
#include "labs/multi_window_lab/multi_window_lab_render_path.h"

#include <charconv>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

#ifndef DUCT_MULTI_WINDOW_LAB_VULKAN_CONFIG
#error "DUCT_MULTI_WINDOW_LAB_VULKAN_CONFIG is required"
#endif

#ifndef DUCT_MULTI_WINDOW_LAB_D3D12_CONFIG
#error "DUCT_MULTI_WINDOW_LAB_D3D12_CONFIG is required"
#endif

#ifndef DUCT_MULTI_WINDOW_LAB_ENGINE_RESOURCES
#error "DUCT_MULTI_WINDOW_LAB_ENGINE_RESOURCES is required"
#endif

namespace {

enum class RequestedBackend : std::uint8_t {
    Vulkan,
    D3D12,
};

struct LaunchArgs {
    RequestedBackend backend = RequestedBackend::Vulkan;
    duct::multi_window_lab::MultiWindowLabOptions options{};
    bool valid = true;
    bool cyclesSpecified = false;
};

void PrintUsage() {
    std::fprintf(stderr, "usage: multi_window_lab --backend vulkan|d3d12 "
                         "[--mode manual|scripted] [--cycles <1..1000>] [--quit-on-complete] "
                         "[--inject none|create-target|resize|present|release]\n");
}

[[nodiscard]] auto ParsePositiveCount(std::string_view text, std::uint32_t& value) -> bool {
    std::uint32_t parsed = 0;
    const auto result = std::from_chars(text.data(), text.data() + text.size(), parsed);
    if (result.ec != std::errc{} || result.ptr != text.data() + text.size() || parsed == 0 ||
        parsed > 1000) {
        return false;
    }
    value = parsed;
    return true;
}

[[nodiscard]] auto ParseArgs(int argc, char** argv) -> LaunchArgs {
    LaunchArgs args{};
    bool backendSpecified = false;
    for (int index = 1; index < argc; ++index) {
        const std::string_view current{argv[index]};
        if (current == "--backend" && index + 1 < argc) {
            const std::string_view value{argv[++index]};
            if (value == "vulkan") {
                args.backend = RequestedBackend::Vulkan;
            } else if (value == "d3d12") {
                args.backend = RequestedBackend::D3D12;
            } else {
                args.valid = false;
            }
            backendSpecified = true;
        } else if (current == "--mode" && index + 1 < argc) {
            const std::string_view value{argv[++index]};
            if (value == "manual") {
                args.options.mode = duct::multi_window_lab::MultiWindowLabMode::Manual;
            } else if (value == "scripted") {
                args.options.mode = duct::multi_window_lab::MultiWindowLabMode::Scripted;
            } else {
                args.valid = false;
            }
        } else if (current == "--cycles" && index + 1 < argc) {
            args.valid =
                ParsePositiveCount(argv[++index], args.options.scriptedCycles) && args.valid;
            args.cyclesSpecified = true;
        } else if (current == "--quit-on-complete") {
            args.options.quitWhenScriptCompletes = true;
        } else if (current == "--inject" && index + 1 < argc) {
            const std::string_view value{argv[++index]};
            using Injection = duct::multi_window_lab::MultiWindowLabFailureInjection;
            if (value == "none") {
                args.options.initialFailureInjection = Injection::None;
            } else if (value == "create-target") {
                args.options.initialFailureInjection = Injection::PresentationTargetCreate;
            } else if (value == "resize") {
                args.options.initialFailureInjection = Injection::Resize;
            } else if (value == "present") {
                args.options.initialFailureInjection = Injection::Present;
            } else if (value == "release") {
                args.options.initialFailureInjection = Injection::Release;
            } else {
                args.valid = false;
            }
        } else {
            args.valid = false;
        }
    }
    args.valid = args.valid && backendSpecified;
    if (args.options.quitWhenScriptCompletes &&
        args.options.mode != duct::multi_window_lab::MultiWindowLabMode::Scripted) {
        args.valid = false;
    }
    if (args.cyclesSpecified &&
        args.options.mode != duct::multi_window_lab::MultiWindowLabMode::Scripted) {
        args.valid = false;
    }
    if (args.options.mode == duct::multi_window_lab::MultiWindowLabMode::Scripted &&
        args.options.initialFailureInjection !=
            duct::multi_window_lab::MultiWindowLabFailureInjection::None) {
        args.valid = false;
    }
    return args;
}

[[nodiscard]] auto ConfigPath(RequestedBackend backend) noexcept -> const char* {
    return backend == RequestedBackend::Vulkan ? DUCT_MULTI_WINDOW_LAB_VULKAN_CONFIG
                                               : DUCT_MULTI_WINDOW_LAB_D3D12_CONFIG;
}

} // namespace

int main(int argc, char** argv) {
    const LaunchArgs args = ParseArgs(argc, argv);
    if (!args.valid) {
        PrintUsage();
        return 2;
    }

    duct::app::ApplicationDesc desc;
    desc.configPath = ConfigPath(args.backend);
    desc.engineResourceRoot = std::filesystem::path{DUCT_MULTI_WINDOW_LAB_ENGINE_RESOURCES};
    desc.renderPathRequiresEngineResources = true;
    desc.pointerRoutingPolicy = duct::platform::PointerRoutingPolicy::CrossWindowDrag;
    desc.renderPathFactory = [options = args.options](duct::app::RenderPathCreateContext context)
        -> duct::Result<duct::app::RenderPathRuntimeContract> {
        auto path = duct::multi_window_lab::MultiWindowLabRenderPath::Create(
            context.engine, std::string(context.shaderDirectory), options);
        if (path.IsErr()) {
            return duct::Result<duct::app::RenderPathRuntimeContract>::Err(
                std::move(path).TakeError());
        }
        return duct::app::RenderPathRuntimeContract::CreateManagedImported(
            std::move(path).Unwrap());
    };

    auto application = duct::app::Application::Create(desc);
    if (application.IsErr()) {
        std::fprintf(stderr, "multi_window_lab create failed: %s\n",
                     std::string(application.GetError().Message()).c_str());
        return 1;
    }

    auto instance = std::move(application).Unwrap();
    auto run = instance.Run();
    if (run.IsErr()) {
        std::fprintf(stderr, "multi_window_lab run failed: %s\n",
                     std::string(run.GetError().Message()).c_str());
        return 1;
    }
    return 0;
}
