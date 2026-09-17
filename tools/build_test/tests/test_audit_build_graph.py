from __future__ import annotations

import json
import subprocess
import sys
from pathlib import Path


def _find_repo_root() -> Path:
    for parent in Path(__file__).resolve().parents:
        if (parent / "CMakePresets.json").is_file():
            return parent
    raise RuntimeError("Could not find Duct Engine repository root")


REPO_ROOT = _find_repo_root()
SCRIPT_PATH = REPO_ROOT / "tools" / "build_test" / "audit_build_graph.py"


def _write(path: Path, text: str) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding="utf-8")


def _run_audit(root: Path, *args: str) -> subprocess.CompletedProcess[str]:
    return subprocess.run(
        [sys.executable, str(SCRIPT_PATH), "--root", str(root), *args],
        cwd=REPO_ROOT,
        text=True,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        check=False,
    )


def test_audit_build_graph_accepts_anchored_commands_and_labeled_tests(tmp_path: Path) -> None:
    _write(
        tmp_path / "CMakeLists.txt",
        """
add_custom_command(
    OUTPUT "${CMAKE_BINARY_DIR}/generated/widget.h"
    COMMAND tool --out "${CMAKE_BINARY_DIR}/generated/widget.h"
)
duct_add_gtest(duct_test_widget
    SOURCES widget_test.cpp
    LIBS duct_widget
    LABELS "unit;widget"
)
""".lstrip(),
    )

    result = _run_audit(tmp_path, "--format", "json")

    assert result.returncode == 0, result.stdout + result.stderr
    data = json.loads(result.stdout)
    assert data["schemaVersion"] == 1
    assert data["status"] == "passed"
    assert data["findings"] == []


def test_audit_build_graph_ignores_pytest_managed_fixtures(tmp_path: Path) -> None:
    _write(tmp_path / "CMakeLists.txt", "")
    _write(
        tmp_path / ".pytest-managed" / "fixture" / "CMakeLists.txt",
        "duct_add_gtest(duct_test_fixture SOURCES fixture.cpp)\n",
    )

    result = _run_audit(tmp_path, "--format", "json")

    assert result.returncode == 0, result.stdout + result.stderr
    assert json.loads(result.stdout)["findings"] == []


def test_audit_build_graph_fails_missing_root(tmp_path: Path) -> None:
    result = _run_audit(tmp_path / "missing", "--format", "json")

    assert result.returncode != 0
    assert "root directory not found" in result.stderr


def test_audit_build_graph_fails_empty_scan_unless_allowed(tmp_path: Path) -> None:
    result = _run_audit(tmp_path, "--format", "json")
    allowed = _run_audit(tmp_path, "--format", "json", "--allow-empty")

    assert result.returncode != 0
    assert "scanned 0 CMake files" in result.stderr
    assert allowed.returncode == 0, allowed.stdout + allowed.stderr


def test_audit_build_graph_reports_doc_target_audit_skip(tmp_path: Path) -> None:
    _write(tmp_path / "CMakeLists.txt", "")

    result = _run_audit(tmp_path, "--format", "json")

    assert result.returncode == 0, result.stdout + result.stderr
    assert json.loads(result.stdout)["docTargetAudit"] == "skipped-no-build-dir"


def test_audit_build_graph_skips_runtime_test_helper_template_add_tests(
    tmp_path: Path,
) -> None:
    _write(
        tmp_path / "cmake" / "DuctTests.cmake",
        """
function(duct_add_runtime_test target_name test_name)
    add_test(NAME ${test_name}
        COMMAND $<TARGET_FILE:${target_name}>
    )
endfunction()
""".lstrip(),
    )
    _write(
        tmp_path / "tests" / "unit" / "widget" / "CMakeLists.txt",
        """
duct_add_runtime_test(duct_test_widget duct_test_widget_alias)
set_tests_properties(duct_test_widget_alias PROPERTIES
    LABELS "unit;widget"
)
""".lstrip(),
    )

    result = _run_audit(tmp_path, "--format", "json")

    assert result.returncode == 0, result.stdout + result.stderr
    data = json.loads(result.stdout)
    assert data["findings"] == []


def test_audit_build_graph_reports_unlabeled_runtime_test_helper_calls(
    tmp_path: Path,
) -> None:
    _write(
        tmp_path / "tests" / "unit" / "widget" / "CMakeLists.txt",
        "duct_add_runtime_test(duct_test_widget duct_test_widget_alias)\n",
    )

    result = _run_audit(tmp_path, "--format", "json")

    assert result.returncode == 1
    data = json.loads(result.stdout)
    findings = [
        finding
        for finding in data["findings"]
        if finding["code"] == "ctest-target-missing-labels"
    ]
    assert [finding["target"] for finding in findings] == ["duct_test_widget_alias"]


def test_audit_build_graph_reports_unanchored_custom_commands_and_unlabeled_tests(
    tmp_path: Path,
) -> None:
    _write(
        tmp_path / "tests" / "unit" / "widget" / "CMakeLists.txt",
        """
add_custom_command(
    COMMAND tool --out "${CMAKE_CURRENT_SOURCE_DIR}/generated/widget.h"
)
duct_add_gtest(duct_test_widget
    SOURCES widget_test.cpp
    LIBS duct_widget
)
""".lstrip(),
    )

    result = _run_audit(tmp_path, "--format", "json")

    assert result.returncode == 1
    data = json.loads(result.stdout)
    finding_codes = {finding["code"] for finding in data["findings"]}
    assert "custom-command-missing-output-anchor" in finding_codes
    assert "custom-command-touches-source-tree" in finding_codes
    assert "gtest-target-missing-labels" in finding_codes


def test_audit_build_graph_compares_doc_targets_when_file_api_reply_exists(
    tmp_path: Path,
) -> None:
    _write(tmp_path / "CMakeLists.txt", "")
    reply_dir = tmp_path / "build" / ".cmake" / "api" / "v1" / "reply"
    _write(
        reply_dir / "index-123.json",
        json.dumps(
            {
                "reply": {
                    "target-duct_real-Debug-abc.json": {
                        "kind": "target",
                        "jsonFile": "target-duct_real-Debug-abc.json",
                    }
                }
            }
        ),
    )
    _write(reply_dir / "target-duct_real-Debug-abc.json", json.dumps({"name": "duct_real"}))
    _write(
        tmp_path / "docs" / "plans" / "example.md",
        "Expected target references: `duct_real`, `duct_missing`.\n",
    )

    result = _run_audit(tmp_path, "--build-dir", str(tmp_path / "build"), "--format", "json")

    assert result.returncode == 1
    data = json.loads(result.stdout)
    missing = [
        finding
        for finding in data["findings"]
        if finding["code"] == "doc-target-reference-missing"
    ]
    assert [finding["target"] for finding in missing] == ["duct_missing"]


def test_audit_build_graph_skips_extern_third_party_cmake(tmp_path: Path) -> None:
    _write(tmp_path / "CMakeLists.txt", "")
    _write(
        tmp_path / "extern" / "vcpkg" / "buildtrees" / "third_party" / "CMakeLists.txt",
        """
add_custom_command(
    COMMAND third_party_generator
)
add_test(NAME third_party_test COMMAND third_party_test)
""".lstrip(),
    )

    result = _run_audit(tmp_path, "--format", "json")

    assert result.returncode == 0, result.stdout + result.stderr
    data = json.loads(result.stdout)
    assert data["findings"] == []


def test_audit_build_graph_allows_source_tree_script_inputs(tmp_path: Path) -> None:
    _write(
        tmp_path / "cmake" / "DuctRuntimeDlls.cmake",
        """
add_custom_command(TARGET ${target} POST_BUILD
    COMMAND ${CMAKE_COMMAND}
        -D "DUCT_EXECUTABLE=$<TARGET_FILE:${target}>"
        -P "${PROJECT_SOURCE_DIR}/cmake/copy_vcpkg_runtime_dlls.cmake"
)
""".lstrip(),
    )

    result = _run_audit(tmp_path, "--format", "json")

    assert result.returncode == 0, result.stdout + result.stderr
    data = json.loads(result.stdout)
    assert data["findings"] == []


def test_startup_presentation_link_allows_private_product_owner_and_unit_tests(
    tmp_path: Path,
) -> None:
    _write(
        tmp_path / "editor-app" / "app" / "CMakeLists.txt",
        "target_link_libraries(duct_editor_app PRIVATE duct_startup_presentation)\n",
    )
    _write(
        tmp_path / "tests" / "unit" / "startup_presentation" / "CMakeLists.txt",
        "target_link_libraries(duct_test_startup PRIVATE duct_startup_presentation)\n",
    )

    result = _run_audit(tmp_path, "--format", "json")

    assert result.returncode == 0, result.stdout + result.stderr
    data = json.loads(result.stdout)
    assert data["findings"] == []


def test_startup_presentation_link_rejects_other_production_consumers(tmp_path: Path) -> None:
    _write(
        tmp_path / "engine" / "platform" / "CMakeLists.txt",
        "target_link_libraries(duct_platform PRIVATE duct_startup_presentation)\n",
    )
    _write(
        tmp_path / "runtime-app" / "CMakeLists.txt",
        "target_link_libraries(duct_runtime PRIVATE duct_startup_presentation)\n",
    )

    result = _run_audit(tmp_path, "--format", "json")

    assert result.returncode == 1
    data = json.loads(result.stdout)
    findings = [
        finding
        for finding in data["findings"]
        if finding["code"] == "startup-presentation-consumer-not-allowed"
    ]
    assert {finding["target"] for finding in findings} == {"duct_platform", "duct_runtime"}


def test_startup_presentation_target_rejects_upper_layer_and_sdl_links(tmp_path: Path) -> None:
    _write(
        tmp_path / "engine" / "platform" / "startup_presentation" / "CMakeLists.txt",
        """
target_link_libraries(duct_startup_presentation PRIVATE
    duct_application
    SDL3::SDL3
)
""".lstrip(),
    )

    result = _run_audit(tmp_path, "--format", "json")

    assert result.returncode == 1
    data = json.loads(result.stdout)
    findings = [
        finding
        for finding in data["findings"]
        if finding["code"] == "startup-presentation-dependency-not-allowed"
    ]
    assert len(findings) == 1
    assert findings[0]["target"] == "duct_startup_presentation"
    assert "duct_application" in findings[0]["message"]
    assert "SDL3::SDL3" in findings[0]["message"]


def test_startup_presentation_product_link_must_be_private(tmp_path: Path) -> None:
    _write(
        tmp_path / "editor-app" / "app" / "CMakeLists.txt",
        "target_link_libraries(duct_editor_app PUBLIC duct_startup_presentation)\n",
    )

    result = _run_audit(tmp_path, "--format", "json")

    assert result.returncode == 1
    data = json.loads(result.stdout)
    assert any(
        finding["code"] == "startup-presentation-product-link-not-private"
        and finding["target"] == "duct_editor_app"
        for finding in data["findings"]
    )


def test_duct_platform_rejects_startup_compositor_native_libraries(tmp_path: Path) -> None:
    _write(
        tmp_path / "engine" / "platform" / "CMakeLists.txt",
        """
target_link_libraries(duct_platform PRIVATE
    d2d1
    dwrite
    windowscodecs
)
""".lstrip(),
    )

    result = _run_audit(tmp_path, "--format", "json")

    assert result.returncode == 1
    data = json.loads(result.stdout)
    findings = [
        finding
        for finding in data["findings"]
        if finding["code"] == "platform-startup-native-library-leak"
    ]
    assert len(findings) == 1
    assert findings[0]["target"] == "duct_platform"
    assert all(
        library in findings[0]["message"]
        for library in ("d2d1", "dwrite", "windowscodecs")
    )


def test_lab_targets_may_link_engine_and_other_lab_targets(tmp_path: Path) -> None:
    _write(
        tmp_path / "labs" / "multi_window_lab" / "CMakeLists.txt",
        "add_executable(multi_window_lab main.cpp)\n",
    )
    _write(
        tmp_path / "labs" / "rendering_lab" / "CMakeLists.txt",
        "add_executable(rendering_lab main.cpp)\n"
        "target_link_libraries(rendering_lab PRIVATE duct_core multi_window_lab)\n",
    )

    result = _run_audit(tmp_path, "--format", "json")

    assert result.returncode == 0, result.stdout + result.stderr
    assert json.loads(result.stdout)["findings"] == []


def test_production_targets_must_not_link_lab_targets(tmp_path: Path) -> None:
    _write(
        tmp_path / "labs" / "rendering_lab" / "CMakeLists.txt",
        "add_executable(rendering_lab main.cpp)\n",
    )
    _write(
        tmp_path / "engine" / "application" / "CMakeLists.txt",
        "target_link_libraries(duct_application PRIVATE rendering_lab)\n",
    )

    result = _run_audit(tmp_path, "--format", "json")

    assert result.returncode == 1
    data = json.loads(result.stdout)
    findings = [
        finding
        for finding in data["findings"]
        if finding["code"] == "labs-target-consumer-not-allowed"
    ]
    assert [finding["target"] for finding in findings] == ["duct_application"]
    assert "rendering_lab" in findings[0]["message"]


def test_production_targets_must_not_link_labs_paths(tmp_path: Path) -> None:
    _write(
        tmp_path / "CMakeLists.txt",
        "target_link_libraries(duct_engine PRIVATE labs/rendering_lab)\n",
    )

    result = _run_audit(tmp_path, "--format", "json")

    assert result.returncode == 1
    data = json.loads(result.stdout)
    assert any(
        finding["code"] == "labs-target-consumer-not-allowed"
        and "labs/rendering_lab" in finding["message"]
        for finding in data["findings"]
    )
