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
    path = root / rel_path
    path.parent.mkdir(parents=True)
    path.write_text(
        f"#include {NATIVE_DIALOG_INTERNAL_INCLUDE}\n",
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


def test_native_dialog_backend_internal_header_allows_platform_and_unit_tests(
    tmp_path: Path,
) -> None:
    module = _load_module()
    platform_source = _write_source(tmp_path, "engine/platform/native_dialog.cpp")
    platform_test = _write_source(tmp_path, "tests/unit/platform/test_native_dialog.cpp")

    assert module.check_file(platform_source, tmp_path) == []
    assert module.check_file(platform_test, tmp_path) == []
