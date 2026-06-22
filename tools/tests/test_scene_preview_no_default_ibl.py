from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parents[2]


def _extract_function_body(source: str, function_name: str) -> str:
    marker = f"auto {function_name}"
    start = source.index(marker)
    open_brace = source.index("{", start)
    depth = 0
    for index in range(open_brace, len(source)):
        char = source[index]
        if char == "{":
            depth += 1
        elif char == "}":
            depth -= 1
            if depth == 0:
                return source[open_brace + 1 : index]
    raise AssertionError(f"could not extract {function_name} body")


def test_preview_sample_bootstrap_does_not_install_default_environment():
    source_path = REPO_ROOT / "engine" / "application" / "scene_preview_render_path.cpp"
    source = source_path.read_text(encoding="utf-8")
    register_preview_scene = _extract_function_body(source, "RegisterPreviewScene")

    assert "EnsureDefaultEnvironmentLoaded" not in register_preview_scene
    assert "kDefaultEnvironmentAssetId" not in register_preview_scene
    assert "EnvironmentComponent" not in register_preview_scene
    assert "previewEnvironmentEntity" not in register_preview_scene
