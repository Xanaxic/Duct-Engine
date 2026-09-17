#!/usr/bin/env python3
"""Dependency boundary checker for Duct Engine.

Verifies that layer dependencies flow in the correct direction:
  engine/core              -> (no SDL, Vulkan, EnTT)
  engine/platform/*.h      -> (no RHI, Vulkan)
  engine/platform/startup_presentation -> (no Application/product/UI/rendering/SDL)
  engine/rendering/rhi/*.h -> (no SDL or Vulkan)
  engine/rendering/frame_graph -> (no Vulkan)
  engine/rendering/render_core -> (no application/editor/scene/backend implementation)
  engine/rendering/render_runtime -> (no application/editor/backend/concrete pipeline)
  engine/rendering/scene_renderer -> (no GPU owners, overlays, or concrete pipelines)
  engine/rendering/pipelines/forward geometry -> (no ECS, Window, editor-app)
  engine/rendering/postprocess/overlays -> (no Forward pipeline headers)
  engine/rendering/gpu_runtime -> (core + RHI only; no backend/native allocator or higher layers)
  engine/rendering/render_residency -> (no backend/platform/application/scene/ECS)
  engine/ecs               -> (no rendering/platform/application/SDL/Vulkan/EnTT)
  engine/scene             -> (no rendering/platform/application/SDL/Vulkan/EnTT)
  engine/serialization     -> (no ECS/rendering/platform/application/SDL/Vulkan/EnTT)
  engine/resource          -> (no rendering/platform/application/ECS/Scene/Serialization/SDL/Vulkan/EnTT)
  tests/unit/resource      -> (same restrictions as engine/resource)
  tests/unit/scene         -> (same restrictions as engine/scene)
  runtime-app              -> (no engine/rendering/vulkan/**)
  labs/**                  -> (no editor-app/ or runtime-app/; engine/-only downward deps)
  engine|editor-app|runtime-app|tests -> (no labs/**; production never depends on the sandbox)
  engine/**/internal       -> owner module implementation only
  engine/rendering/vulkan  -> Vulkan backend implementation and backend unit tests only
  engine/platform/sdl3     -> SDL3 backend implementation and backend unit tests only
  engine/ui                -> no official Dear ImGui SDL/Vulkan backend headers;
                              native Dear ImGui headers are private to DGUI/backend

CMake target/link boundaries are audited by tools/build_test/audit_build_graph.py.

Usage:
    python tools/check_include_boundaries.py [--root DIR] [--allow-empty]

Exit code: 0 if clean, 1 if violations found or the scan found no files.
"""

import argparse
import os
import re
import sys
from pathlib import Path
from typing import List, Tuple

# Patterns that indicate a dependency violation when found in #include directives
# Each rule: (scope_glob, forbidden_include_patterns, description)
Rule = Tuple[str, List[str], str]

SKIP_DIR_NAMES = {
    ".git",
    ".pytest-managed",
    ".pytest_cache",
    "build",
    "Testing",
    "extern",
}

RULES: List[Rule] = [
    # engine/core/** must NOT include SDL, Vulkan, or EnTT headers
    (
        "engine/core/**",
        [
            r"<SDL3/",
            r'"SDL3/',
            r"<SDL/",
            r'"SDL/',
            r"<vulkan/",
            r'"vulkan/',
            r"<vk_",
            r'"vk_',
            r"<entt/",
            r'"entt/',
            r"<EnTT/",
            r'"EnTT/',
        ],
        "engine/core must not include SDL, Vulkan, or EnTT headers",
    ),
    # engine/platform/** public headers must NOT include RHI headers
    (
        "engine/platform/**/*.h",
        [
            r'"engine/rendering/rhi/',
            r'"engine/rendering/vulkan/',
            r"<rhi_",
            r'"rhi_',
            r"<vk_",
            r'"vk_',
        ],
        "engine/platform public headers must not include RHI headers",
    ),
    # Startup presentation is a pre-Application native capability. Keep its implementation and
    # public contract independent from product composition, editor UI, rendering, and SDL.
    (
        "engine/platform/startup_presentation/**",
        [
            r'"engine/application/',
            r'"engine/ui/',
            r'"engine/rendering/',
            r'"engine/platform/sdl3/',
            r'"editor-app/',
            r'"runtime-app/',
            r"<SDL3/",
            r'"SDL3/',
            r"<SDL/",
            r'"SDL/',
            r"<imgui",
            r'"imgui',
        ],
        "startup presentation must not include Application, product app, editor UI, rendering, or SDL headers",
    ),
    # engine/jobs public headers must stay facade-only: core + jobs + stdlib only.
    (
        "engine/jobs/**/*.h",
        [
            r"<TaskScheduler\.h>",
            r"<enkiTS/",
            r'"enkiTS/',
            r"<SDL3/",
            r'"SDL3/',
            r"<SDL/",
            r'"SDL/',
            r"<vulkan/",
            r'"vulkan/',
            r"<vk_",
            r'"vk_',
            r"<entt/",
            r'"entt/',
            r"<EnTT/",
            r'"EnTT/',
            r'"engine/platform/',
            r'"engine/rendering/',
            r'"engine/ecs/',
            r'"engine/scene/',
            r'"engine/serialization/',
            r'"engine/resource/',
            r'"engine/camera/',
            r'"engine/application/',
        ],
        "engine/jobs public headers must not include enkiTS, SDL, Vulkan, EnTT, or upper-layer engine headers",
    ),
    # engine/jobs implementation may use enkiTS, but must stay isolated from platform and upper layers.
    (
        "engine/jobs/**/*.cpp",
        [
            r"<SDL3/",
            r'"SDL3/',
            r"<SDL/",
            r'"SDL/',
            r"<vulkan/",
            r'"vulkan/',
            r"<vk_",
            r'"vk_',
            r"<entt/",
            r'"entt/',
            r"<EnTT/",
            r'"EnTT/',
            r'"engine/platform/',
            r'"engine/rendering/',
            r'"engine/ecs/',
            r'"engine/scene/',
            r'"engine/serialization/',
            r'"engine/resource/',
            r'"engine/camera/',
            r'"engine/application/',
        ],
        "engine/jobs implementation must stay within jobs/core/std/enkiTS boundaries",
    ),
    # engine/rendering/rhi/** public headers must NOT include SDL or Vulkan
    (
        "engine/rendering/rhi/**/*.h",
        [
            r"<SDL3/",
            r'"SDL3/',
            r"<SDL/",
            r'"SDL/',
            r"<vulkan/",
            r'"vulkan/',
            r'"engine/rendering/vulkan/',
            r'"engine/rendering/gpu_runtime/',
            r'"engine/rendering/render_residency/',
        ],
        "engine/rendering/rhi public headers must not include SDL, Vulkan, gpu_runtime, or render_residency headers",
    ),
    (
        "engine/rendering/rhi_dispatch/**",
        [
            r'"engine/rendering/gpu_runtime/',
            r'"engine/rendering/render_residency/',
        ],
        "engine/rendering/rhi_dispatch must not include gpu_runtime or render_residency headers",
    ),
    (
        "engine/rendering/vulkan/**",
        [
            r'"engine/rendering/gpu_runtime/',
            r'"engine/rendering/render_residency/',
        ],
        "engine/rendering/vulkan must not include gpu_runtime or render_residency headers",
    ),
    (
        "engine/rendering/d3d12/**",
        [
            r'"engine/rendering/gpu_runtime/',
            r'"engine/rendering/render_residency/',
        ],
        "engine/rendering/d3d12 must not include gpu_runtime or render_residency headers",
    ),
    # frame_graph must remain backend-agnostic
    (
        "engine/rendering/frame_graph/**",
        [
            r"<vulkan/",
            r'"vulkan/',
            r'"engine/rendering/vulkan/',
        ],
        "engine/rendering/frame_graph must not include Vulkan headers",
    ),
    # render_core is the backend-neutral renderer contract layer. It may depend
    # on core, RHI, and FrameGraph, but not product/application, scene, upload,
    # postprocess, runtime lifecycle owners, or backend implementation modules.
    (
        "engine/rendering/render_core/**",
        [
            r"<vulkan/",
            r'"vulkan/',
            r'"engine/rendering/vulkan/',
            r'"engine/rendering/d3d12/',
            r'"engine/application/',
            r'"editor-app/',
            r'"engine/scene/',
            r'"engine/rendering/scene_renderer/',
            r'"engine/rendering/postprocess/',
            r'"engine/rendering/gpu_upload/',
            r'"engine/rendering/gpu_runtime/',
            r'"engine/platform/',
        ],
        "engine/rendering/render_core must stay backend-neutral and must not include application, editor-app, scene, scene_renderer, postprocess, gpu_upload, gpu_runtime, platform, Vulkan, or D3D12 headers",
    ),
    # render_runtime owns renderer-domain composition for migration/runtime paths,
    # but it must not depend upward on product adapters, backend internals, or a
    # concrete pipeline implementation.
    (
        "engine/rendering/render_runtime/**",
        [
            r"<vulkan/",
            r'"vulkan/',
            r'"engine/rendering/vulkan/',
            r'"engine/rendering/d3d12/',
            r'"engine/application/',
            r'"editor-app/',
            r'"engine/rendering/pipelines/',
        ],
        "engine/rendering/render_runtime must not include application, editor-app, Vulkan, D3D12, or concrete pipeline headers",
    ),
    # render_transient_runtime owns the persistent TransientResourcePool, the physicalize step and
    # the GpuRuntime ledger sink. It is the only new library allowed to link duct_gpu_runtime for
    # transient aliasing. It must stay backend-neutral (no Vulkan/D3D12 internals), and must not
    # reach into product adapters, scene, ECS, or asset cook paths.
    (
        "engine/rendering/render_transient_runtime/**",
        [
            r"<vulkan/",
            r'"vulkan/',
            r'"engine/rendering/vulkan/',
            r'"engine/rendering/d3d12/',
            r'"engine/application/',
            r'"editor-app/',
            r'"engine/scene/',
            r'"engine/ecs/',
            r'"engine/resource/',
            r'"engine/serialization/',
            r'"engine/rendering/render_assets/',
            r'"engine/rendering/render_residency/',
            r'"engine/rendering/scene_renderer/',
            r'"engine/rendering/postprocess/',
            r'"engine/rendering/gpu_upload/',
        ],
        "engine/rendering/render_transient_runtime must stay backend-neutral and must not include application, editor-app, scene, ECS, resource, serialization, render_assets, render_residency, scene_renderer, postprocess, gpu_upload, Vulkan, or D3D12 headers",
    ),
    # gpu_runtime is the final L2 GPU lifecycle owner above RHI. It may use RHI and core only.
    (
        "engine/rendering/gpu_runtime/**",
        [
            r"<vulkan/",
            r'"vulkan/',
            r'"engine/rendering/vulkan/',
            r'"engine/rendering/d3d12/',
            r'"engine/rendering/rhi_dispatch/',
            r'"engine/rendering/gpu_upload/',
            r'"engine/rendering/render_residency/',
            r'"engine/rendering/render_assets/',
            r'"engine/rendering/scene_renderer/',
            r'"engine/platform/',
            r'"engine/application/',
            r'"engine/ecs/',
            r'"engine/resource/',
            r'"engine/scene/',
            r'"editor-app/',
            r'"runtime-app/',
            r"<D3D12MemAlloc",
            r'"D3D12MemAlloc',
            r"<vk_mem_alloc",
            r'"vk_mem_alloc',
        ],
        "engine/rendering/gpu_runtime may depend only on core and RHI; no backend internals, native allocator headers, or higher layers",
    ),
    # gpu_upload converts Resource CPU data into runtime upload requests; execution/lifecycle
    # belongs to gpu_runtime. It must not include backend internals or higher systems.
    (
        "engine/rendering/gpu_upload/**",
        [
            r"<vulkan/",
            r'"vulkan/',
            r'"engine/rendering/vulkan/',
            r'"engine/rendering/d3d12/',
            r'"engine/rendering/render_residency/',
            r'"engine/platform/',
            r'"engine/ecs/',
            r'"engine/scene/',
            r'"engine/serialization/',
        ],
        "engine/rendering/gpu_upload must not include backend internals, render_residency, platform, ECS, Scene, or Serialization headers",
    ),
    (
        "engine/rendering/render_assets/**",
        [
            r'"engine/rendering/gpu_runtime/',
            r'"engine/rendering/render_residency/',
        ],
        "engine/rendering/render_assets must not include gpu_runtime or render_residency runtime state",
    ),
    # render_residency is L5 typed runtime GPU state. It may depend on resource/render_assets and
    # GPU runtime/upload/RHI, but must not reach into backends, product adapters, Scene, or ECS.
    (
        "engine/rendering/render_residency/**",
        [
            r"<vulkan/",
            r'"vulkan/',
            r'"engine/rendering/vulkan/',
            r'"engine/rendering/d3d12/',
            r'"engine/rendering/rhi_dispatch/',
            r'"engine/platform/',
            r'"engine/application/',
            r'"engine/ecs/',
            r'"engine/scene/',
            r'"engine/serialization/',
            r'"editor-app/',
            r'"runtime-app/',
        ],
        "engine/rendering/render_residency must not include backend internals, platform/application, Scene, ECS, or Serialization headers",
    ),
    # scene_renderer is the CPU scene source. It must not include GPU owners or a
    # concrete pipeline.
    (
        "engine/rendering/scene_renderer/**",
        [
            r"<vulkan/",
            r'"vulkan/',
            r'"engine/rendering/vulkan/',
            r'"engine/platform/',
            r'"engine/application/',
            r'"engine/serialization/',
            r'"engine/rendering/gpu_runtime/',
            r'"engine/rendering/render_residency/',
            r'"engine/rendering/postprocess/',
            r'"engine/rendering/overlays/',
            r'"engine/rendering/pipelines/',
        ],
        "engine/rendering/scene_renderer must not include Vulkan, platform, application, serialization, gpu_runtime, render_residency, postprocess, overlays, or pipeline headers",
    ),
    # Forward geometry owners prepare indexed draws. They consume published scene
    # items and residency, not ECS, Window, or editor-app.
    (
        "engine/rendering/pipelines/forward/forward_geometry_pass.*",
        [
            r'"engine/ecs/',
            r'"engine/platform/window',
            r'"editor-app/',
        ],
        "Forward geometry pass must not include ECS, platform Window, or editor-app headers",
    ),
    (
        "engine/rendering/pipelines/forward/indexed_object_mask_pass.*",
        [
            r'"engine/ecs/',
            r'"engine/platform/window',
            r'"editor-app/',
        ],
        "Forward indexed object mask pass must not include ECS, platform Window, or editor-app headers",
    ),
    (
        "engine/rendering/postprocess/**",
        [
            r'"engine/rendering/pipelines/forward/',
        ],
        "engine/rendering/postprocess must not include Forward pipeline headers",
    ),
    (
        "engine/rendering/overlays/**",
        [
            r'"engine/rendering/pipelines/forward/',
        ],
        "engine/rendering/overlays must not include Forward pipeline headers",
    ),
    # engine/application/** must not bind directly to Vulkan backend internals
    (
        "engine/application/**",
        [
            r'"engine/rendering/vulkan/',
        ],
        "engine/application must not include engine/rendering/vulkan headers directly",
    ),
    # rendering unit tests should not pull in window/GPU-specific implementation headers
    (
        "tests/unit/rendering/**",
        [
            r"<SDL3/",
            r'"SDL3/',
            r'"engine/platform/',
            r"<vulkan/",
            r'"vulkan/',
            r'"engine/rendering/vulkan/',
        ],
        "tests/unit/rendering must not include platform, SDL, Vulkan, or GPU backend headers",
    ),
    # runtime-app/** must NOT include engine/rendering/vulkan/**
    (
        "runtime-app/**",
        [
            r'"engine/rendering/vulkan/',
        ],
        "runtime-app must not include engine/rendering/vulkan headers directly",
    ),
    # Triangle integration test must NOT include Vulkan backend directly
    (
        "tests/integration/rendering/test_triangle_frame_graph.cpp",
        [
            r'"engine/rendering/vulkan/',
        ],
        "test_triangle_frame_graph.cpp must not include Vulkan backend headers",
    ),
    # Textured quad integration test must NOT include Vulkan backend directly
    (
        "tests/integration/rendering/test_textured_quad.cpp",
        [
            r'"engine/rendering/vulkan/',
        ],
        "test_textured_quad.cpp must not include Vulkan backend headers",
    ),
    # GPU integration tests may include <vulkan/vulkan.h> only for GPU probe;
    # they must NOT include Vulkan backend implementation headers
    (
        "tests/integration/**",
        [
            r'"engine/rendering/vulkan/',
        ],
        "GPU integration tests must not include Vulkan backend headers",
    ),
    # ECS must NOT depend on Rendering/Platform/Application
    (
        "engine/ecs/**",
        [
            r'"engine/rendering/',
            r'"engine/platform/',
            r'"engine/application/',
            r"<vulkan/",
            r'"vulkan/',
            r"<SDL3/",
            r'"SDL3/',
            r"<SDL_",
            r'"SDL_',
        ],
        "engine/ecs must not include rendering, platform, application, SDL, or Vulkan headers",
    ),
    # Scene must NOT include rendering, platform, application, SDL, Vulkan, or EnTT headers
    (
        "engine/scene/**",
        [
            r'"engine/rendering/',
            r'"engine/platform/',
            r'"engine/application/',
            r"<vulkan/",
            r'"vulkan/',
            r"<SDL3/",
            r'"SDL3/',
            r"<SDL_",
            r'"SDL_',
            r"<entt/",
            r'"entt/',
            r"<EnTT/",
            r'"EnTT/',
        ],
        "engine/scene must not include rendering, platform, application, SDL, Vulkan, or EnTT headers",
    ),
    # Serialization must NOT depend on ECS/Rendering/Platform/Application
    (
        "engine/serialization/**",
        [
            r'"engine/ecs/',
            r'"engine/rendering/',
            r'"engine/platform/',
            r'"engine/application/',
            r"<vulkan/",
            r'"vulkan/',
            r"<SDL3/",
            r'"SDL3/',
            r"<SDL_",
            r'"SDL_',
            r"<entt/",
            r'"entt/',
        ],
        "engine/serialization must not include ECS, rendering, platform, application, SDL, Vulkan, or EnTT headers",
    ),
    # Resource (L4) must NOT include rendering, platform, application, ECS, Scene,
    # or Serialization headers. L2b gpu_upload consumes Resource CPU data; Resource
    # must not include it back and create a dependency cycle.
    (
        "engine/resource/**",
        [
            r'"engine/rendering/',
            r'"engine/platform/',
            r'"engine/application/',
            r'"engine/ecs/',
            r'"engine/scene/',
            r'"engine/serialization/',
            r"<vulkan/",
            r'"vulkan/',
            r"<SDL3/",
            r'"SDL3/',
            r"<SDL_",
            r'"SDL_',
            r"<entt/",
            r'"entt/',
            r"<EnTT/",
            r'"EnTT/',
        ],
        "engine/resource must not include rendering, platform, application, ECS, Scene, Serialization, SDL, Vulkan, or EnTT headers",
    ),
    # Resource unit tests must not bypass module boundaries.
    # L2b gpu_upload is below L4; allowed as downward dependency.
    (
        "tests/unit/resource/**",
        [
            r'"engine/rendering/vulkan/',
            r'"engine/rendering/rhi/',
            r'"engine/rendering/frame_graph/',
            r'"engine/rendering/scene_renderer/',
            r'"engine/platform/',
            r'"engine/application/',
            r'"engine/ecs/',
            r'"engine/scene/',
            r'"engine/serialization/',
            r"<vulkan/",
            r'"vulkan/',
            r"<SDL3/",
            r'"SDL3/',
            r"<entt/",
            r'"entt/',
        ],
        "resource unit tests must not include rendering (except L2b), platform, application, ECS, Scene, Serialization, SDL, Vulkan, or EnTT headers",
    ),
    # Scene unit tests must not bypass module boundaries (Scene may include engine/resource/)
    (
        "tests/unit/scene/**",
        [
            r'"engine/rendering/',
            r'"engine/platform/',
            r'"engine/application/',
            r"<vulkan/",
            r'"vulkan/',
            r"<SDL3/",
            r'"SDL3/',
            r"<SDL_",
            r'"SDL_',
            r"<entt/",
            r'"entt/',
            r"<EnTT/",
            r'"EnTT/',
        ],
        "scene unit tests must not include rendering, platform, application, SDL, Vulkan, or EnTT headers",
    ),
    # Asset importer tools must not pull in runtime/rendering/SDL/Vulkan/ECS/Scene/Application
    (
        "tools/asset_importer/**",
        [
            r"<vulkan/",
            r'"vulkan/',
            r'"engine/rendering/',
            r'"engine/platform/',
            r'"engine/ecs/',
            r'"engine/scene/',
            r'"engine/serialization/',
            r'"engine/application/',
            r"<SDL3/",
            r'"SDL3/',
        ],
        "tools/asset_importer must not include rendering, platform, ECS, Scene, Serialization, Application, SDL, or Vulkan headers",
    ),
    # stb_image.h stays private to explicitly registered owners:
    # tools/asset_importer for offline texture import and duct_imgui_backend for
    # the runtime UI PNG texture decode boundary.
    (
        "engine/**",
        [
            r"<stb_image\.h>",
            r'"stb_image\.h"',
        ],
        "stb_image.h must never be included from engine/ except duct_imgui_backend UI texture decode",
    ),
    (
        "runtime-app/**",
        [
            r"<stb_image\.h>",
            r'"stb_image\.h"',
        ],
        "stb_image.h must never be included from runtime-app/ (importer-only)",
    ),
    (
        "editor-app/**",
        [
            r"<stb_image\.h>",
            r'"stb_image\.h"',
        ],
        "stb_image.h must never be included from editor-app/ (importer-only)",
    ),
    (
        "tests/**",
        [
            r"<stb_image\.h>",
            r'"stb_image\.h"',
        ],
        "stb_image.h must never be included from tests/ (importer-only)",
    ),
    # Importer integration tests must follow the same runtime-free boundary.
    # L2b gpu_upload is allowed; importer may validate/upload mesh data.
    (
        "tests/integration/tools/**",
        [
            r"<vulkan/",
            r'"vulkan/',
            r'"engine/rendering/vulkan/',
            r'"engine/rendering/rhi/',
            r'"engine/rendering/frame_graph/',
            r'"engine/rendering/scene_renderer/',
            r'"engine/platform/',
            r'"engine/ecs/',
            r'"engine/scene/',
            r'"engine/serialization/',
            r'"engine/application/',
            r"<SDL3/",
            r'"SDL3/',
        ],
        "importer integration tests must not include rendering (except L2b), platform, ECS, Scene, Serialization, Application, SDL, or Vulkan headers",
    ),
    # Importer unit tests must follow the same runtime-free boundary
    (
        "tests/unit/tools/**",
        [
            r"<vulkan/",
            r'"vulkan/',
            r'"engine/rendering/vulkan/',
            r'"engine/rendering/rhi/',
            r'"engine/rendering/frame_graph/',
            r'"engine/rendering/scene_renderer/',
            r'"engine/platform/',
            r'"engine/ecs/',
            r'"engine/scene/',
            r'"engine/serialization/',
            r'"engine/application/',
            r"<SDL3/",
            r'"SDL3/',
        ],
        "importer unit tests must not include rendering (except L2b), platform, ECS, Scene, Serialization, Application, SDL, or Vulkan headers",
    ),
    # nlohmann-json must stay tool-only; never appear in engine/, runtime-app/, editor-app/, or tests/
    (
        "engine/**",
        [
            r"<nlohmann/json\.hpp>",
            r'"nlohmann/json\.hpp"',
        ],
        "nlohmann/json.hpp must never be included from engine/ (tool-only)",
    ),
    (
        "runtime-app/**",
        [
            r"<nlohmann/json\.hpp>",
            r'"nlohmann/json\.hpp"',
        ],
        "nlohmann/json.hpp must never be included from runtime-app/ (tool-only)",
    ),
    (
        "editor-app/**",
        [
            r"<nlohmann/json\.hpp>",
            r'"nlohmann/json\.hpp"',
        ],
        "nlohmann/json.hpp must never be included from editor-app/ (tool-only)",
    ),
    (
        "tests/**",
        [
            r"<nlohmann/json\.hpp>",
            r'"nlohmann/json\.hpp"',
        ],
        "nlohmann/json.hpp must never be included from tests/ (tool-only)",
    ),
    # nlohmann/json.hpp must not appear in importer core
    (
        "tools/asset_importer/**",
        [
            r"<nlohmann/json\.hpp>",
            r'"nlohmann/json\.hpp"',
        ],
        "nlohmann/json.hpp must never be included from asset importer (manifest IO or asset database only)",
    ),
    # nlohmann/json.hpp must not appear in any header file
    (
        "tools/asset_manifest_io/**/*.h",
        [
            r"<nlohmann/json\.hpp>",
            r'"nlohmann/json\.hpp"',
        ],
        "nlohmann/json.hpp must never be included from headers (implementation-only)",
    ),
    (
        "tools/asset_database/**/*.h",
        [
            r"<nlohmann/json\.hpp>",
            r'"nlohmann/json\.hpp"',
        ],
        "nlohmann/json.hpp must never be included from headers (implementation-only)",
    ),
    # tools/asset_database must not pull in runtime/rendering/SDL/Vulkan/ECS/Scene/Application
    (
        "tools/asset_database/**",
        [
            r"<vulkan/",
            r'"vulkan/',
            r'"engine/rendering/',
            r'"engine/platform/',
            r'"engine/ecs/',
            r'"engine/scene/',
            r'"engine/serialization/',
            r'"engine/application/',
            r"<SDL3/",
            r'"SDL3/',
        ],
        "tools/asset_database must not include rendering, platform, ECS, Scene, Serialization, Application, SDL, or Vulkan headers",
    ),
    # tools/asset_manifest_io must not pull in runtime/rendering/SDL/Vulkan/ECS/Scene/Application
    (
        "tools/asset_manifest_io/**",
        [
            r"<vulkan/",
            r'"vulkan/',
            r'"engine/rendering/',
            r'"engine/platform/',
            r'"engine/ecs/',
            r'"engine/scene/',
            r'"engine/serialization/',
            r'"engine/application/',
            r"<SDL3/",
            r'"SDL3/',
        ],
        "tools/asset_manifest_io must not include rendering, platform, ECS, Scene, Serialization, Application, SDL, or Vulkan headers",
    ),
    # ── E0 UI / Editor layer boundary rules ─────────────────────────────────
    #
    # duct_imgui_backend (~L7): pure glue between Dear ImGui and the platform /
    # RHI.  It must NOT reach into the Vulkan backend internals or SDL3 platform
    # internals — it only uses the RHI abstraction and the platform event/window
    # surface abstraction.
    (
        "engine/ui/imgui_backend/**",
        [
            r'"engine/rendering/vulkan/',
            r"<vulkan/",
            r'"vulkan/',
            r'"engine/platform/sdl3/',
            r"<SDL3/",
            r'"SDL3/',
            r"<SDL/",
            r'"SDL/',
        ],
        "engine/ui/imgui_backend must not include Vulkan backend internals or SDL3 platform internals",
    ),
    # The editor UI stack uses Dear ImGui as a public UI substrate, but the
    # official SDL/Vulkan backend headers are forbidden.  Duct owns the
    # platform event bridge and RHI renderer.
    (
        "engine/ui/**",
        [
            r"imgui_impl_vulkan",
            r"imgui_impl_sdl",
            r"backends/imgui_impl_",
        ],
        "engine/ui must not include official Dear ImGui SDL/Vulkan backend headers",
    ),
    (
        "editor-app/**",
        [
            r"imgui_impl_vulkan",
            r"imgui_impl_sdl",
            r"backends/imgui_impl_",
        ],
        "editor-app must not include official Dear ImGui SDL/Vulkan backend headers",
    ),
    # Native Dear ImGui is an implementation detail of DGUI and the backend.
    # Product-facing editor layers and their tests must consume the Duct-owned
    # semantic APIs instead of coupling themselves to the native substrate.
    # Keep this as explicit scopes so the private DGUI/backend allowlist remains
    # obvious and cannot accidentally expand to the whole engine/ui tree.
    (
        "engine/ui/editor_widgets/**",
        [
            r"<imgui(?:_internal)?\.h>",
            r'"imgui(?:_internal)?\.h"',
            r"<ImGuizmo\.h>",
            r'"ImGuizmo\.h"',
        ],
        "editor widgets must not include native Dear ImGui or ImGuizmo headers; use DGUI",
    ),
    (
        "engine/ui/editor_framework/**",
        [
            r"<imgui(?:_internal)?\.h>",
            r'"imgui(?:_internal)?\.h"',
            r"<ImGuizmo\.h>",
            r'"ImGuizmo\.h"',
        ],
        "editor framework must not include native Dear ImGui or ImGuizmo headers; use DGUI",
    ),
    (
        "engine/ui/editor_surfaces/**",
        [
            r"<imgui(?:_internal)?\.h>",
            r'"imgui(?:_internal)?\.h"',
            r"<ImGuizmo\.h>",
            r'"ImGuizmo\.h"',
        ],
        "editor surfaces must not include native Dear ImGui or ImGuizmo headers; use DGUI",
    ),
    (
        "engine/ui/editor_tools/**",
        [
            r"<imgui(?:_internal)?\.h>",
            r'"imgui(?:_internal)?\.h"',
            r"<ImGuizmo\.h>",
            r'"ImGuizmo\.h"',
        ],
        "editor tools must not include native Dear ImGui or ImGuizmo headers; use DGUI",
    ),
    (
        "engine/ui/editor_ui/**",
        [
            r"<imgui(?:_internal)?\.h>",
            r'"imgui(?:_internal)?\.h"',
            r"<ImGuizmo\.h>",
            r'"ImGuizmo\.h"',
        ],
        "legacy editor UI must not include native Dear ImGui or ImGuizmo headers; use DGUI",
    ),
    (
        "editor-app/**",
        [
            r"<imgui(?:_internal)?\.h>",
            r'"imgui(?:_internal)?\.h"',
            r"<ImGuizmo\.h>",
            r'"ImGuizmo\.h"',
        ],
        "editor-app must not include native Dear ImGui or ImGuizmo headers; use DGUI",
    ),
    (
        "tests/unit/editor_*/**",
        [
            r"<imgui(?:_internal)?\.h>",
            r'"imgui(?:_internal)?\.h"',
            r"<ImGuizmo\.h>",
            r'"ImGuizmo\.h"',
        ],
        "editor unit tests must not include native Dear ImGui or ImGuizmo headers; test DGUI contracts",
    ),
    # duct_editor_widgets (~L8): stateless widget helpers — no engine application
    # state, no ECS, no Scene.
    (
        "engine/ui/editor_widgets/**",
        [
            r'"engine/application/',
            r'"engine/ecs/',
            r'"engine/scene/',
            r'"engine/rendering/vulkan/',
        ],
        "engine/ui/editor_widgets must not include application, ECS, scene, or Vulkan backend headers",
    ),
    # duct_editor_ui (~L9): layout helpers — same restrictions as editor_widgets.
    (
        "engine/ui/editor_ui/**",
        [
            r'"engine/application/',
            r'"engine/ecs/',
            r'"engine/scene/',
            r'"engine/rendering/vulkan/',
        ],
        "engine/ui/editor_ui must not include application, ECS, scene, or Vulkan backend headers",
    ),
    # editor-app/** (duct_editor_app, L12): allowed to depend on
    # duct_application, but must NEVER reach into the internal implementation
    # header which is reserved for application.cpp and game_loop.cpp only.
    (
        "editor-app/**",
        [
            r'"engine/application/internal/',
            r'"engine/application/application_internal\.h"',
        ],
        "editor-app must not include engine/application internal headers (application_internal.h is forbidden)",
    ),
    # engine/application/** must NOT include any editor or UI headers.
    # The application layer is lower than the editor layer; reverse
    # dependencies are forbidden.
    (
        "engine/application/**",
        [
            r'"engine/ui/',
            r'"editor-app/',
        ],
        "engine/application must not include engine/ui or editor-app headers (no reverse dependency on editor)",
    ),
    # ── N0 Networking layer boundary rules ──────────────────────────────────
    #
    # duct_networking (L12) depends ONLY on duct_core in this batch. It must not
    # reach into rendering, scene, application, or the editor/UI stack. ECS and
    # serialization are deliberately NOT yet dependencies (deferred to N2+, see
    # batch-N0 spec §3/§7); they are intentionally left out of the active link
    # set rather than forbidden here, since a future batch may add them.
    (
        "engine/networking/**",
        [
            r'"engine/rendering/',
            r'"engine/scene/',
            r'"engine/application/',
            r'"engine/ui/',
            r'"editor-app/',
            r"<vulkan/",
            r'"vulkan/',
            r"<SDL3/",
            r'"SDL3/',
        ],
        "engine/networking must not include rendering, scene, application, UI/editor, SDL, or Vulkan headers",
    ),
    # Reverse-dependency ban: core (L1) must never include networking (L12).
    (
        "engine/core/**",
        [
            r'"engine/networking/',
        ],
        "engine/core must not include engine/networking headers (no reverse dependency)",
    ),
    # ── labs/ sandbox boundary rules ────────────────────────────────────────
    #
    # labs/ holds isolated experimentation executables (see labs/README.md and
    # AGENTS.md). Two invariants keep the sandbox a leaf that production never
    # depends on, enforced here regardless of whether DUCT_BUILD_LABS is on:
    #
    #   1. labs may only depend DOWNWARD on engine/. They must not include any
    #      production app (editor-app/ or runtime-app/) — a lab validates an
    #      engine library, not product glue.
    (
        "labs/**",
        [
            r'"editor-app/',
            r'"runtime-app/',
        ],
        "labs/ must not include editor-app or runtime-app headers (labs depend downward on engine/ only)",
    ),
    #   2. No production code may depend on labs. engine/, editor-app/,
    #      runtime-app/, and tests/ must never include labs/** — this keeps every
    #      lab a deletable leaf.
    (
        "engine/**",
        [
            r'"labs/',
        ],
        "engine/ must not include labs/ headers (production must not depend on the sandbox)",
    ),
    (
        "editor-app/**",
        [
            r'"labs/',
        ],
        "editor-app must not include labs/ headers (production must not depend on the sandbox)",
    ),
    (
        "runtime-app/**",
        [
            r'"labs/',
        ],
        "runtime-app must not include labs/ headers (production must not depend on the sandbox)",
    ),
    (
        "tests/**",
        [
            r'"labs/',
        ],
        "tests/ must not include labs/ headers (production must not depend on the sandbox)",
    ),
]

# Regex to match #include directives
INCLUDE_RE = re.compile(r'^\s*#\s*include\s+([<"][^>"]+[>"])')


# Explicit, reviewed exemptions to the RULES above. Each entry whitelists a
# specific (file, include) pair that a broad rule would otherwise flag, with a
# recorded reason. Use this only for genuine, narrow exceptions — never to
# weaken a rule for a whole directory.
#
# Each rule: (file_glob, allowed_include_regex, reason)
Exemption = Tuple[str, str, str]

EXEMPTIONS: List[Exemption] = [
    # rhi_dispatch's public API is intentionally platform-coupled: its
    # CreateRHIDevice / AdapterSupportsPresentation signatures take
    # const platform::Window&. Its unit test must include window.h to name that
    # type, even though tests/unit/rendering/** otherwise forbids platform
    # headers.
    (
        "tests/unit/rendering/test_rhi_dispatch.cpp",
        r'"engine/platform/window\.h"',
        "rhi_dispatch public API is platform-coupled; its test needs the Window type",
    ),
    (
        "engine/ui/imgui_backend/imgui_texture_asset.cpp",
        r"<stb_image\.h>",
        "duct_imgui_backend privately owns runtime PNG decode for registered UI texture assets",
    ),
]


def is_exempt(rel_path: Path, include_text: str) -> bool:
    """Return True if (file, include) matches a reviewed exemption."""
    rel = rel_path.as_posix()
    for file_glob, allowed_pattern, _reason in EXEMPTIONS:
        import fnmatch
        if fnmatch.fnmatch(rel, file_glob) and re.search(allowed_pattern, include_text):
            return True
    return False


def quoted_include_path(include_text: str) -> str:
    """Return the raw path for quoted includes, or empty for system includes."""
    if include_text.startswith('"') and include_text.endswith('"'):
        return include_text[1:-1].replace("\\", "/")
    return ""


def private_include_violation(rel_path: Path, include_text: str) -> str:
    """Check global private include contracts that depend on source location."""
    include_path = quoted_include_path(include_text)
    if not include_path:
        return ""

    rel = rel_path.as_posix()
    parts = include_path.split("/")

    if include_path.startswith("engine/") and "internal" in parts:
        internal_index = parts.index("internal")
        owner_prefix = "/".join(parts[:internal_index])
        if not rel.startswith(owner_prefix + "/"):
            return "engine internal headers may only be included by their owning module"

    if include_path.startswith("engine/rendering/vulkan/"):
        if not (
            rel.startswith("engine/rendering/vulkan/")
            or rel.startswith("engine/rendering/rhi_dispatch/")
            or rel.startswith("tests/unit/rendering_vulkan/")
        ):
            return (
                "engine/rendering/vulkan headers are backend-private; only the Vulkan backend, "
                "the rhi_dispatch backend dispatcher, and rendering_vulkan unit tests may include them"
            )

    if include_path.startswith("engine/platform/sdl3/"):
        if not (
            rel.startswith("engine/platform/")
            or rel.startswith("tests/unit/platform_sdl3/")
        ):
            return (
                "engine/platform/sdl3 headers are backend-private; only the platform backend "
                "and platform_sdl3 unit tests may include them"
            )

    if include_path == "engine/platform/native_dialog_backend_internal.h":
        if not (
            rel.startswith("engine/platform/")
            or rel.startswith("tests/unit/platform/")
        ):
            return (
                "engine/platform/native_dialog_backend_internal.h is a backend/test seam; "
                "only engine/platform and tests/unit/platform may include it"
            )

    return ""


def matches_glob(path: Path, pattern: str) -> bool:
    """Simple glob matching against a path relative to root."""
    import fnmatch
    # Convert path to forward-slash relative string
    rel = path.as_posix()
    return fnmatch.fnmatch(rel, pattern)


def check_file(filepath: Path, root: Path) -> List[Tuple[str, int, str, str]]:
    """Check a single file for boundary violations.

    Returns list of (file, line_number, include_text, rule_description) tuples.
    """
    violations = []
    rel_path = filepath.relative_to(root)

    try:
        with open(filepath, "r", encoding="utf-8", errors="replace") as f:
            lines = f.readlines()
    except (OSError, IOError) as exc:
        violations.append((str(rel_path), 0, "<read error>", f"could not read file: {exc}"))
        return violations

    for line_num, line in enumerate(lines, start=1):
        m = INCLUDE_RE.match(line)
        if not m:
            continue

        include_text = m.group(1)

        # Reviewed exemptions short-circuit both the private-include check and
        # the RULES loop for this specific (file, include) pair.
        if is_exempt(rel_path, include_text):
            continue

        private_violation = private_include_violation(rel_path, include_text)
        if private_violation:
            violations.append((str(rel_path), line_num, include_text, private_violation))

        for scope_glob, forbidden_patterns, description in RULES:
            if not matches_glob(rel_path, scope_glob):
                continue

            for pat in forbidden_patterns:
                if re.search(pat, include_text):
                    violations.append((str(rel_path), line_num, include_text, description))
                    break  # Don't report same line multiple times for same rule

    return violations


def find_source_files(root: Path) -> List[Path]:
    """Find all .h, .hpp, .cpp, .c source files under root."""
    extensions = {".h", ".hpp", ".cpp", ".c", ".inl"}
    files = []
    for dirpath, dirnames, filenames in os.walk(root):
        dirnames[:] = [name for name in dirnames if name not in SKIP_DIR_NAMES]
        for fname in filenames:
            p = Path(dirpath) / fname
            if p.suffix in extensions:
                files.append(p)
    return files


def main() -> int:
    parser = argparse.ArgumentParser(description="Check Duct Engine dependency boundaries")
    parser.add_argument("--root", default=None, help="Project root directory (default: script parent)")
    parser.add_argument(
        "--allow-empty",
        action="store_true",
        help="accept a scan that finds no source files",
    )
    args = parser.parse_args()

    if args.root:
        root = Path(args.root).resolve()
    else:
        # Default: parent of tools/ directory
        root = Path(__file__).resolve().parent.parent

    if not root.is_dir():
        print(f"Error: root directory not found: {root}", file=sys.stderr)
        return 1

    print(f"Checking dependency boundaries in: {root}")
    try:
        source_files = find_source_files(root)
    except OSError as exc:
        print(f"Error: could not scan {root}: {exc}", file=sys.stderr)
        return 1

    print(f"Scanned {len(source_files)} source file(s).")
    if not source_files and not args.allow_empty:
        print(
            "Error: no source files scanned; pass --allow-empty to accept an empty scan.",
            file=sys.stderr,
        )
        return 1
    print()

    all_violations: List[Tuple[str, int, str, str]] = []

    for filepath in sorted(source_files):
        violations = check_file(filepath, root)
        all_violations.extend(violations)

    if all_violations:
        print(f"FOUND {len(all_violations)} VIOLATION(S):\n")
        for file_path, line_num, include_text, description in all_violations:
            print(f"  {file_path}:{line_num}")
            print(f"    #include {include_text}")
            print(f"    Rule: {description}")
            print()
        return 1
    else:
        print("All dependency boundaries clean. No violations found.")
        return 0


if __name__ == "__main__":
    sys.exit(main())
