from __future__ import annotations

import importlib.util
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parents[2]
MODULE_PATH = REPO_ROOT / "tools" / "check_clang_format.py"


def load_module():
    spec = importlib.util.spec_from_file_location("check_clang_format", MODULE_PATH)
    module = importlib.util.module_from_spec(spec)
    assert spec.loader is not None
    spec.loader.exec_module(module)
    return module


def write_pin(root: Path, version: str = "22.1.4") -> None:
    pin_path = root / "tools" / "clang-format-version.txt"
    pin_path.parent.mkdir(parents=True, exist_ok=True)
    pin_path.write_text(f"{version}\n", encoding="utf-8")


def write_source(root: Path, relative_path: str, source: str = "int x;\n") -> Path:
    path = root / relative_path
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(source, encoding="utf-8")
    return path


def test_load_pinned_version_from_repo() -> None:
    module = load_module()

    assert module.load_pinned_version(REPO_ROOT) == "22.1.4"


def test_parse_clang_format_version_from_llvm_and_pypi_text() -> None:
    module = load_module()

    assert (
        module.parse_clang_format_version(
            "clang-format version 22.1.4 "
            "(https://github.com/llvm/llvm-project 35990504507d79e0b9deb809c8ee5e1b34ceef20)"
        )
        == "22.1.4"
    )
    assert module.parse_clang_format_version("clang-format version 18.1.8") == "18.1.8"
    assert module.parse_clang_format_version("clang-format 23.1.1") == "23.1.1"


def test_iter_format_sources_skips_generated_extern_and_build(tmp_path: Path) -> None:
    module = load_module()
    kept = write_source(tmp_path, "engine/core/error/error.h")
    write_source(tmp_path, "engine/ui/ui_runtime/generated/icons.generated.h")
    write_source(tmp_path, "extern/imguizmo/ImGuizmo.h")
    write_source(tmp_path, "build/debug-msvc-ninja/generated.cpp")
    write_source(tmp_path, "tests/unit/core/test_error.cpp")

    sources = {path.relative_to(tmp_path).as_posix() for path in module.iter_format_sources(tmp_path)}

    assert sources == {
        "engine/core/error/error.h",
        "tests/unit/core/test_error.cpp",
    }
    assert kept.exists()


def test_collect_dirty_files_deduplicates_paths() -> None:
    module = load_module()
    stderr = (
        "engine/core/error/error.h:1:1: error: code should be clang-formatted "
        "[-Wclang-format-violations]\n"
        "engine/core/error/error.h:4:8: error: code should be clang-formatted "
        "[-Wclang-format-violations]\n"
        "tests/unit/core/test_error.cpp:2:1: error: code should be clang-formatted "
        "[-Wclang-format-violations]\n"
    )

    assert module.collect_dirty_files(stderr) == [
        "engine/core/error/error.h",
        "tests/unit/core/test_error.cpp",
    ]


def test_version_only_rejects_mismatched_binary(
    tmp_path: Path, monkeypatch
) -> None:
    module = load_module()
    write_pin(tmp_path, "22.1.4")
    fake_binary = tmp_path / "clang-format.exe"
    fake_binary.write_text("", encoding="utf-8")

    monkeypatch.setattr(module, "resolve_clang_format", lambda explicit: fake_binary)
    monkeypatch.setattr(module, "read_clang_format_version", lambda binary: "18.1.8")

    assert module.main(["--root", str(tmp_path), "--version-only"]) == 1


def test_version_only_accepts_pinned_binary(tmp_path: Path, monkeypatch) -> None:
    module = load_module()
    write_pin(tmp_path, "22.1.4")
    fake_binary = tmp_path / "clang-format.exe"
    fake_binary.write_text("", encoding="utf-8")

    monkeypatch.setattr(module, "resolve_clang_format", lambda explicit: fake_binary)
    monkeypatch.setattr(module, "read_clang_format_version", lambda binary: "22.1.4")

    assert module.main(["--root", str(tmp_path), "--version-only"]) == 0


def test_dry_run_reports_dirty_files(tmp_path: Path, monkeypatch) -> None:
    module = load_module()
    write_pin(tmp_path, "22.1.4")
    write_source(tmp_path, "engine/core/error/error.h")
    fake_binary = tmp_path / "clang-format.exe"
    fake_binary.write_text("", encoding="utf-8")

    monkeypatch.setattr(module, "resolve_clang_format", lambda explicit: fake_binary)
    monkeypatch.setattr(module, "read_clang_format_version", lambda binary: "22.1.4")
    monkeypatch.setattr(
        module,
        "dry_run_files",
        lambda binary, root, files: ["engine/core/error/error.h"],
    )

    assert module.main(["--root", str(tmp_path)]) == 1
