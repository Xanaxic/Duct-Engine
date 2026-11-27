from __future__ import annotations

import importlib.util
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parents[2]
MODULE_PATH = REPO_ROOT / "tools" / "check_include_boundaries.py"
NATIVE_DIALOG_INTERNAL_INCLUDE = '"engine/platform/native_dialog_backend_internal.h"'


def _load_module():
    spec = importlib.util.spec_from_file_location("check_include_boundaries", MODULE_PATH)
    module = importlib.util.module_from_spec(spec)
    assert spec.loader is not None
    spec.loader.exec_module(module)
    return module


def _write_source(root: Path, rel_path: str) -> Path:
    return _write_source_with_include(root, rel_path, NATIVE_DIALOG_INTERNAL_INCLUDE)


def _write_source_with_include(root: Path, rel_path: str, include_text: str) -> Path:
    path = root / rel_path
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(
        f"#include {include_text}\n",
        encoding="utf-8",
    )
    return path


def test_native_dialog_backend_internal_header_is_platform_owned(tmp_path: Path) -> None:
    module = _load_module()
    source = _write_source(tmp_path, "editor-app/app/illegal_native_dialog_seam.cpp")

    violations = module.check_file(source, tmp_path)

    assert any(
        include_text == NATIVE_DIALOG_INTERNAL_INCLUDE
        and "native_dialog_backend_internal.h" in description
        for _file, _line, include_text, description in violations
    )


def test_source_discovery_ignores_pytest_managed_fixtures(tmp_path: Path) -> None:
    module = _load_module()
    production = _write_source(tmp_path, "editor-app/app/production.cpp")
    _write_source(tmp_path, ".pytest-managed/fixture/editor-app/app/generated.cpp")

    assert module.find_source_files(tmp_path) == [production]


def test_native_dialog_backend_internal_header_allows_platform_and_unit_tests(
    tmp_path: Path,
) -> None:
    module = _load_module()
    platform_source = _write_source(tmp_path, "engine/platform/native_dialog.cpp")
    platform_test = _write_source(tmp_path, "tests/unit/platform/test_native_dialog.cpp")

    assert module.check_file(platform_source, tmp_path) == []
    assert module.check_file(platform_test, tmp_path) == []


def test_editor_layers_reject_native_dear_imgui_headers(tmp_path: Path) -> None:
    module = _load_module()
    source = _write_source_with_include(
        tmp_path,
        "editor-app/app/illegal_native_ui_seam.cpp",
        "<imgui_internal.h>",
    )

    violations = module.check_file(source, tmp_path)

    assert any(
        include_text == "<imgui_internal.h>"
        and "native Dear ImGui" in description
        for _file, _line, include_text, description in violations
    )


def test_dgui_native_bridge_may_include_dear_imgui_headers(tmp_path: Path) -> None:
    module = _load_module()
    source = _write_source_with_include(tmp_path, "engine/ui/dgui/dgui_native.cpp", "<imgui.h>")

    assert module.check_file(source, tmp_path) == []


def test_startup_presentation_rejects_upper_layer_and_sdl_includes(tmp_path: Path) -> None:
    module = _load_module()
    forbidden_includes = (
        '"engine/application/application.h"',
        '"engine/ui/dgui/dgui.h"',
        '"engine/rendering/rhi/rhi_device.h"',
        '"engine/platform/sdl3/window_sdl3_internal.h"',
        '"editor-app/app/bootstrap/editor_app.h"',
        '"runtime-app/runtime_app.h"',
        "<SDL3/SDL.h>",
        "<imgui.h>",
    )

    for index, include_text in enumerate(forbidden_includes):
        source = _write_source_with_include(
            tmp_path,
            f"engine/platform/startup_presentation/illegal_dependency_{index}.cpp",
            include_text,
        )
        violations = module.check_file(source, tmp_path)
        assert any(
            "startup presentation" in description
            for _file, _line, _include, description in violations
        ), include_text


def test_startup_presentation_allows_core_and_owned_headers(tmp_path: Path) -> None:
    module = _load_module()
    core_source = _write_source_with_include(
        tmp_path,
        "engine/platform/startup_presentation/core_dependency.cpp",
        '"engine/core/error/result.h"',
    )
    owned_source = _write_source_with_include(
        tmp_path,
        "engine/platform/startup_presentation/owned_dependency.cpp",
        '"engine/platform/startup_presentation/startup_window.h"',
    )

    assert module.check_file(core_source, tmp_path) == []
    assert module.check_file(owned_source, tmp_path) == []


def test_render_runtime_rejects_concrete_forward_pipeline_include(tmp_path: Path) -> None:
    module = _load_module()
    source = _write_source_with_include(
        tmp_path,
        "engine/rendering/render_runtime/illegal_forward.cpp",
        '"engine/rendering/pipelines/forward/forward_render_pipeline.h"',
    )

    violations = module.check_file(source, tmp_path)

    assert any(
        include_text == '"engine/rendering/pipelines/forward/forward_render_pipeline.h"'
        and "concrete pipeline" in description
        for _file, _line, include_text, description in violations
    )


def test_render_runtime_cmake_does_not_link_forward() -> None:
    cmake = (REPO_ROOT / "engine" / "rendering" / "render_runtime" / "CMakeLists.txt").read_text(
        encoding="utf-8"
    )
    assert "duct_render_pipeline_forward" not in cmake


def test_scene_renderer_rejects_gpu_owner_includes(tmp_path: Path) -> None:
    module = _load_module()
    forbidden_includes = (
        '"engine/rendering/gpu_runtime/gpu_runtime.h"',
        '"engine/rendering/render_residency/render_residency_manager.h"',
        '"engine/rendering/postprocess/post_chain.h"',
        '"engine/rendering/overlays/analytic_grid_overlay.h"',
        '"engine/rendering/pipelines/forward/forward_render_pipeline.h"',
    )

    for index, include_text in enumerate(forbidden_includes):
        source = _write_source_with_include(
            tmp_path,
            f"engine/rendering/scene_renderer/illegal_gpu_owner_{index}.cpp",
            include_text,
        )
        violations = module.check_file(source, tmp_path)
        assert any(
            "scene_renderer" in description for _file, _line, _include, description in violations
        ), include_text


def test_forward_geometry_rejects_ecs_window_and_editor_includes(tmp_path: Path) -> None:
    module = _load_module()
    cases = (
        (
            "engine/rendering/pipelines/forward/geometry/forward_geometry_pass.cpp",
            '"engine/ecs/world.h"',
            "geometry pass",
        ),
        (
            "engine/rendering/pipelines/forward/geometry/indexed_object_mask_pass.cpp",
            '"engine/platform/window.h"',
            "indexed object mask",
        ),
        (
            "engine/rendering/pipelines/forward/forward_geometry_pass.h",
            '"editor-app/app/render/editor_render_path.h"',
            "geometry pass",
        ),
        (
            "engine/rendering/pipelines/forward/indexed_object_mask_pass.h",
            '"engine/ecs/world.h"',
            "indexed object mask",
        ),
    )

    for rel_path, include_text, expected in cases:
        source = _write_source_with_include(tmp_path, rel_path, include_text)
        violations = module.check_file(source, tmp_path)
        assert any(
            expected in description for _file, _line, _include, description in violations
        ), include_text


def test_postprocess_and_overlays_reject_forward_includes(tmp_path: Path) -> None:
    module = _load_module()
    cases = (
        (
            "engine/rendering/postprocess/illegal_forward.cpp",
            '"engine/rendering/pipelines/forward/forward_render_pipeline.h"',
            "postprocess",
        ),
        (
            "engine/rendering/overlays/illegal_forward.cpp",
            '"engine/rendering/pipelines/forward/forward_geometry_pass.h"',
            "overlays",
        ),
    )

    for rel_path, include_text, expected in cases:
        source = _write_source_with_include(tmp_path, rel_path, include_text)
        violations = module.check_file(source, tmp_path)
        assert any(
            expected in description for _file, _line, _include, description in violations
        ), include_text


def test_labs_reject_product_app_includes(tmp_path: Path) -> None:
    module = _load_module()
    cases = (
        "labs/rendering_lab/illegal_editor.cpp",
        "labs/rendering_lab/illegal_runtime.cpp",
    )
    includes = (
        '"editor-app/app/bootstrap/editor_app.h"',
        '"runtime-app/runtime_app.h"',
    )

    for rel_path, include_text in zip(cases, includes):
        source = _write_source_with_include(tmp_path, rel_path, include_text)
        violations = module.check_file(source, tmp_path)
        assert any(
            include_text == included and "labs depend downward on engine/" in description
            for _file, _line, included, description in violations
        ), include_text


def test_labs_may_include_engine_headers(tmp_path: Path) -> None:
    module = _load_module()
    source = _write_source_with_include(
        tmp_path,
        "labs/rendering_lab/engine_dependency.cpp",
        '"engine/rendering/rhi/rhi_device.h"',
    )

    assert module.check_file(source, tmp_path) == []


def test_production_must_not_include_labs_headers(tmp_path: Path) -> None:
    module = _load_module()
    include_text = '"labs/rendering_lab/scene_probe.h"'
    rel_paths = (
        "engine/rendering/rhi/leaky.cpp",
        "editor-app/app/leaky.cpp",
        "runtime-app/leaky.cpp",
        "tests/unit/core/leaky.cpp",
    )

    for rel_path in rel_paths:
        source = _write_source_with_include(tmp_path, rel_path, include_text)
        violations = module.check_file(source, tmp_path)
        assert any(
            include_text == included
            and "production must not depend on the sandbox" in description
            for _file, _line, included, description in violations
        ), rel_path


def test_lifecycle_fault_seams_authorize_only_exact_test_header_pairs(tmp_path: Path) -> None:
    module = _load_module()
    pairs = [
        ("tests/unit/application/test_application_render_path_lifecycle.cpp",
         '"engine/application/internal/render_frame_transaction.h"'),
        ("tests/integration/rendering/rhi/test_rhi_device_loss.cpp",
         '"engine/rendering/vulkan/vk_device_internal.h"'),
    ]
    for source, header in pairs:
        allowed = _write_source_with_include(tmp_path, source, header)
        assert module.check_file(allowed, tmp_path) == []
        unrelated = _write_source_with_include(tmp_path, source.replace(".cpp", "_unrelated.cpp"), header)
        assert module.check_file(unrelated, tmp_path)
    source, _ = pairs[0]
    other_header = _write_source_with_include(
        tmp_path, source, '"engine/application/internal/application_internal.h"')
    assert module.check_file(other_header, tmp_path)
    source, _ = pairs[1]
    other_header = _write_source_with_include(
        tmp_path, source, '"engine/rendering/vulkan/resources/vk_resource_manager.h"')
    assert module.check_file(other_header, tmp_path)


def test_importer_allows_only_cpu_environment_render_assets(tmp_path: Path) -> None:
    module = _load_module()
    for header in ("environment_convolution.h", "cube_radiance.h", "cube_prefilter.h"):
        source = _write_source_with_include(
            tmp_path, "tools/asset_importer/environment.cpp",
            f'"engine/rendering/render_assets/environment/{header}"',
        )
        assert module.check_file(source, tmp_path) == []

    for header in (
        "render_assets/material/standard_pbr_material.h",
        "render_assets/environment_extra/extension.h",
        "rhi/rhi_device.h", "gpu_runtime/gpu_runtime.h", "render_runtime/hdr_cube_capture.h",
    ):
        source = _write_source_with_include(
            tmp_path, "tools/asset_importer/environment.cpp", f'"engine/rendering/{header}"',
        )
        assert module.check_file(source, tmp_path), header


def test_importer_still_rejects_json(tmp_path: Path) -> None:
    module = _load_module()
    source = _write_source_with_include(
        tmp_path, "tools/asset_importer/environment.cpp", "<nlohmann/json.hpp>",
    )
    assert module.check_file(source, tmp_path)
