from __future__ import annotations

import importlib.util
from pathlib import Path


MODULE_PATH = Path(__file__).resolve().parents[2] / "tools" / "check_test_edits.py"


def _load_module():
    spec = importlib.util.spec_from_file_location("check_test_edits", MODULE_PATH)
    module = importlib.util.module_from_spec(spec)
    assert spec.loader is not None
    spec.loader.exec_module(module)
    return module


def test_reports_modified_deleted_and_renamed_tests_but_not_added_ones() -> None:
    module = _load_module()
    output = "\n".join(
        [
            "M\ttests/unit/ui/tab_strip_test.cpp",
            "D\ttools/tests/test_old.py",
            "R087\ttests/unit/a.cpp\ttests/unit/b.cpp",
            "A\ttests/unit/new_test.cpp",
            "M\tengine/ui/editor_widgets/duct_workspace_tab_strip.cpp",
        ]
    )

    edited_tests, other_changes = module.parse_name_status(output)

    assert edited_tests == [
        "M tests/unit/ui/tab_strip_test.cpp",
        "D tools/tests/test_old.py",
        "R tests/unit/a.cpp -> tests/unit/b.cpp",
    ]
    assert other_changes == ["engine/ui/editor_widgets/duct_workspace_tab_strip.cpp"]


def test_tool_sources_are_not_test_paths() -> None:
    module = _load_module()

    assert not module.is_test_path("tools/check_test_edits.py")
    assert not module.is_test_path("tools/tests")
    assert module.is_test_path("tools/archmap/tests/test_cli.py")
