from __future__ import annotations

import hashlib
import json
import subprocess
import sys
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parents[2]
CHECKER = REPO_ROOT / "tools/ui_visual/project_manager_visual_baselines.py"


def _sha256(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def _text_sha256(path: Path) -> str:
    return hashlib.sha256(path.read_text(encoding="utf-8").encode("utf-8")).hexdigest()


def _asset_group_fingerprint(records: list[dict[str, str]]) -> str:
    digest = hashlib.sha256()
    for record in records:
        digest.update(record["path"].encode("utf-8"))
        digest.update(b"\0")
        digest.update(record["sha256"].encode("ascii"))
        digest.update(b"\n")
    return digest.hexdigest()


def _write_json(path: Path, value: object) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(value, indent=2) + "\n", encoding="utf-8")


def _read_json(path: Path) -> dict[str, object]:
    return json.loads(path.read_text(encoding="utf-8"))


def _create_complete_corpus(tmp_path: Path) -> tuple[Path, Path, Path]:
    repo_root = tmp_path / "repo"
    matrix_path = repo_root / "tools/ui_visual/project_manager_visual_matrix.json"
    matrix = {
        "version": 4,
        "logicalClientSize": {"width": 1360, "height": 980},
        "dpiPercents": [100],
        "windowStates": ["restored"],
        "scenarios": ["projects"],
        "interactionCases": [],
        "baselineRoot": "docs/reference/editor-ui/project-manager-preview/matrix-v4",
        "baselineManifest": (
            "docs/reference/editor-ui/project-manager-preview/matrix-v4/"
            "baseline_manifest.json"
        ),
    }
    _write_json(matrix_path, matrix)

    baseline_root = repo_root / matrix["baselineRoot"]
    baseline_root.mkdir(parents=True)
    baseline_path = baseline_root / "projects-dpi100-restored-none-client.png"
    baseline_path.write_bytes(b"approved-png")

    theme_path = repo_root / "engine/ui/ui_theme/ui_theme.cpp"
    font_path = repo_root / "resources/engine/ui/fonts/Inter-Regular.ttf"
    icon_path = repo_root / "resources/engine/ui/icons/duct_editor_icons.png"
    for path, content in (
        (theme_path, b"theme-source"),
        (font_path, b"font-source"),
        (icon_path, b"icon-source"),
    ):
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(content)

    theme_assets = [
        {
            "path": theme_path.relative_to(repo_root).as_posix(),
            "sha256": _text_sha256(theme_path),
        }
    ]
    manifest_path = repo_root / matrix["baselineManifest"]
    manifest = {
        "version": 1,
        "matrix": {"version": 4, "sha256": _text_sha256(matrix_path)},
        "sourceRevision": "1" * 40,
        "approval": {
            "status": "approved",
            "approvedAtUtc": "2026-07-17T00:00:00Z",
            "record": "manual-review:test",
        },
        "environment": {
            "os": {"name": "Windows", "build": "test-build"},
            "renderer": {"backend": "Vulkan", "adapter": "Test Adapter"},
            "theme": {
                "id": "PreviewGraphite",
                "version": f"sha256:{_asset_group_fingerprint(theme_assets)}",
                "assets": theme_assets,
            },
            "fonts": [
                {
                    "path": font_path.relative_to(repo_root).as_posix(),
                    "sha256": _sha256(font_path),
                }
            ],
            "icons": [
                {
                    "path": icon_path.relative_to(repo_root).as_posix(),
                    "sha256": _sha256(icon_path),
                }
            ],
        },
        "baselines": [
            {
                "scenario": "projects",
                "dpiPercent": 100,
                "windowState": "restored",
                "interaction": "none",
                "file": baseline_path.name,
                "sha256": _sha256(baseline_path),
            }
        ],
    }
    _write_json(manifest_path, manifest)
    return repo_root, matrix_path, manifest_path


def _run_checker(repo_root: Path, matrix_path: Path, manifest_path: Path) -> subprocess.CompletedProcess[str]:
    return subprocess.run(
        [
            sys.executable,
            str(CHECKER),
            "check",
            "--repo-root",
            str(repo_root),
            "--matrix",
            str(matrix_path),
            "--manifest",
            str(manifest_path),
        ],
        check=False,
        capture_output=True,
        text=True,
    )


def _run_candidate_builder(
    repo_root: Path,
    matrix_path: Path,
    capture_root: Path,
    output_root: Path,
) -> subprocess.CompletedProcess[str]:
    return subprocess.run(
        [
            sys.executable,
            str(CHECKER),
            "prepare-candidate",
            "--repo-root",
            str(repo_root),
            "--matrix",
            str(matrix_path),
            "--capture-root",
            str(capture_root),
            "--output-root",
            str(output_root),
            "--source-revision",
            "2" * 40,
            "--os-name",
            "Windows",
            "--os-build",
            "test-build",
            "--renderer-backend",
            "Vulkan",
            "--renderer-adapter",
            "Test Adapter",
            "--theme-asset",
            "engine/ui/ui_theme/ui_theme.cpp",
            "--font-asset",
            "resources/engine/ui/fonts/Inter-Regular.ttf",
            "--icon-asset",
            "resources/engine/ui/icons/duct_editor_icons.png",
        ],
        check=False,
        capture_output=True,
        text=True,
    )


def test_complete_approved_baseline_corpus_passes(tmp_path: Path) -> None:
    repo_root, matrix_path, manifest_path = _create_complete_corpus(tmp_path)

    result = _run_checker(repo_root, matrix_path, manifest_path)

    assert result.returncode == 0, result.stderr
    assert "1 approved Project Manager visual baselines verified" in result.stdout


def test_matrix_hash_is_stable_across_checkout_line_endings(tmp_path: Path) -> None:
    repo_root, matrix_path, manifest_path = _create_complete_corpus(tmp_path)
    matrix_lf = matrix_path.read_bytes().replace(b"\r\n", b"\n").replace(b"\r", b"\n")

    matrix_path.write_bytes(matrix_lf)
    lf_result = _run_checker(repo_root, matrix_path, manifest_path)
    matrix_path.write_bytes(matrix_lf.replace(b"\n", b"\r\n"))
    crlf_result = _run_checker(repo_root, matrix_path, manifest_path)

    assert lf_result.returncode == 0, lf_result.stderr
    assert crlf_result.returncode == 0, crlf_result.stderr


def test_theme_hash_is_stable_across_checkout_line_endings(tmp_path: Path) -> None:
    repo_root, matrix_path, manifest_path = _create_complete_corpus(tmp_path)
    manifest = _read_json(manifest_path)
    theme = manifest["environment"]["theme"]
    theme_path = repo_root / theme["assets"][0]["path"]
    theme_lf = b"theme\nsource\n"
    theme_path.write_bytes(theme_lf)
    theme["assets"][0]["sha256"] = _text_sha256(theme_path)
    theme["version"] = f"sha256:{_asset_group_fingerprint(theme['assets'])}"
    _write_json(manifest_path, manifest)

    lf_result = _run_checker(repo_root, matrix_path, manifest_path)
    theme_path.write_bytes(theme_lf.replace(b"\n", b"\r\n"))
    crlf_result = _run_checker(repo_root, matrix_path, manifest_path)

    assert lf_result.returncode == 0, lf_result.stderr
    assert crlf_result.returncode == 0, crlf_result.stderr


def test_candidate_builder_respects_interaction_window_states(tmp_path: Path) -> None:
    repo_root, matrix_path, _ = _create_complete_corpus(tmp_path)
    matrix = _read_json(matrix_path)
    matrix["dpiPercents"] = [100, 150]
    matrix["windowStates"] = ["restored", "maximized"]
    matrix["interactionCases"] = [
        {
            "scenario": "projects",
            "states": [
                {
                    "id": "project-list-scrollbar-hover",
                    "action": "hover",
                    "target": "projects.scrollbar.thumb",
                    "windowStates": ["restored"],
                    "dpiPercents": [100],
                }
            ],
        }
    ]
    _write_json(matrix_path, matrix)
    capture_root = repo_root / "build/captures"
    capture_root.mkdir(parents=True)
    expected_files = {
        "projects-dpi100-restored-none-client.png",
        "projects-dpi100-maximized-none-client.png",
        "projects-dpi100-restored-project-list-scrollbar-hover-client.png",
        "projects-dpi150-restored-none-client.png",
        "projects-dpi150-maximized-none-client.png",
    }
    for file_name in expected_files:
        (capture_root / file_name).write_bytes(file_name.encode("utf-8"))

    output_root = repo_root / "build/candidate"
    result = _run_candidate_builder(repo_root, matrix_path, capture_root, output_root)

    assert result.returncode == 0, result.stderr
    candidate = _read_json(output_root / "baseline_manifest.json")
    assert {entry["file"] for entry in candidate["baselines"]} == expected_files


def test_missing_baseline_is_rejected(tmp_path: Path) -> None:
    repo_root, matrix_path, manifest_path = _create_complete_corpus(tmp_path)
    manifest = _read_json(manifest_path)
    baseline = manifest["baselines"][0]
    (manifest_path.parent / baseline["file"]).unlink()

    result = _run_checker(repo_root, matrix_path, manifest_path)

    assert result.returncode == 1
    assert "missing baseline file" in result.stderr


def test_orphan_baseline_is_rejected(tmp_path: Path) -> None:
    repo_root, matrix_path, manifest_path = _create_complete_corpus(tmp_path)
    (manifest_path.parent / "orphan-dpi100-restored-none-client.png").write_bytes(
        b"orphan"
    )

    result = _run_checker(repo_root, matrix_path, manifest_path)

    assert result.returncode == 1
    assert "orphan baseline file" in result.stderr


def test_baseline_hash_mismatch_is_rejected(tmp_path: Path) -> None:
    repo_root, matrix_path, manifest_path = _create_complete_corpus(tmp_path)
    manifest = _read_json(manifest_path)
    baseline = manifest["baselines"][0]
    (manifest_path.parent / baseline["file"]).write_bytes(b"modified")

    result = _run_checker(repo_root, matrix_path, manifest_path)

    assert result.returncode == 1
    assert "baseline SHA256 mismatch" in result.stderr


def test_duplicate_case_is_rejected(tmp_path: Path) -> None:
    repo_root, matrix_path, manifest_path = _create_complete_corpus(tmp_path)
    manifest = _read_json(manifest_path)
    manifest["baselines"].append(dict(manifest["baselines"][0]))
    _write_json(manifest_path, manifest)

    result = _run_checker(repo_root, matrix_path, manifest_path)

    assert result.returncode == 1
    assert "duplicate baseline case" in result.stderr


def test_unapproved_manifest_is_rejected(tmp_path: Path) -> None:
    repo_root, matrix_path, manifest_path = _create_complete_corpus(tmp_path)
    manifest = _read_json(manifest_path)
    manifest["approval"]["status"] = "candidate"
    _write_json(manifest_path, manifest)

    result = _run_checker(repo_root, matrix_path, manifest_path)

    assert result.returncode == 1
    assert "approval status must be 'approved'" in result.stderr


def test_invalid_approval_timestamp_is_rejected(tmp_path: Path) -> None:
    repo_root, matrix_path, manifest_path = _create_complete_corpus(tmp_path)
    manifest = _read_json(manifest_path)
    manifest["approval"]["approvedAtUtc"] = "today"
    _write_json(manifest_path, manifest)

    result = _run_checker(repo_root, matrix_path, manifest_path)

    assert result.returncode == 1
    assert "approvedAtUtc must use UTC" in result.stderr


def test_forged_theme_fingerprint_is_rejected(tmp_path: Path) -> None:
    repo_root, matrix_path, manifest_path = _create_complete_corpus(tmp_path)
    manifest = _read_json(manifest_path)
    manifest["environment"]["theme"]["version"] = f"sha256:{'f' * 64}"
    _write_json(manifest_path, manifest)

    result = _run_checker(repo_root, matrix_path, manifest_path)

    assert result.returncode == 1
    assert "theme fingerprint mismatch" in result.stderr


def test_stale_environment_asset_hash_is_rejected(tmp_path: Path) -> None:
    repo_root, matrix_path, manifest_path = _create_complete_corpus(tmp_path)
    manifest = _read_json(manifest_path)
    theme = manifest["environment"]["theme"]["assets"][0]
    (repo_root / theme["path"]).write_bytes(b"changed-theme")

    result = _run_checker(repo_root, matrix_path, manifest_path)

    assert result.returncode == 1
    assert "environment asset SHA256 mismatch" in result.stderr


def test_baseline_path_escape_is_rejected(tmp_path: Path) -> None:
    repo_root, matrix_path, manifest_path = _create_complete_corpus(tmp_path)
    manifest = _read_json(manifest_path)
    manifest["baselines"][0]["file"] = "../outside-client.png"
    _write_json(manifest_path, manifest)

    result = _run_checker(repo_root, matrix_path, manifest_path)

    assert result.returncode == 1
    assert "baseline file must be a plain file name" in result.stderr


def test_candidate_builder_writes_only_build_output_with_unapproved_manifest(
    tmp_path: Path,
) -> None:
    repo_root, matrix_path, manifest_path = _create_complete_corpus(tmp_path)
    baseline = _read_json(manifest_path)["baselines"][0]
    capture_root = repo_root / "build/captures"
    capture_root.mkdir(parents=True)
    capture_path = capture_root / baseline["file"]
    capture_path.write_bytes(b"fresh-candidate")
    output_root = repo_root / "build/project-manager-baseline-candidate"

    result = _run_candidate_builder(repo_root, matrix_path, capture_root, output_root)

    assert result.returncode == 0, result.stderr
    candidate_manifest = _read_json(output_root / "baseline_manifest.json")
    assert candidate_manifest["approval"] == {"status": "candidate"}
    assert candidate_manifest["sourceRevision"] == "2" * 40
    assert candidate_manifest["environment"]["theme"]["assets"][0][
        "sha256"
    ] == _text_sha256(repo_root / "engine/ui/ui_theme/ui_theme.cpp")
    assert candidate_manifest["baselines"][0]["sha256"] == _sha256(capture_path)
    assert (output_root / capture_path.name).read_bytes() == b"fresh-candidate"


def test_candidate_builder_rejects_output_outside_build(tmp_path: Path) -> None:
    repo_root, matrix_path, manifest_path = _create_complete_corpus(tmp_path)
    baseline = _read_json(manifest_path)["baselines"][0]
    capture_root = repo_root / "build/captures"
    capture_root.mkdir(parents=True)
    (capture_root / baseline["file"]).write_bytes(b"fresh-candidate")

    result = _run_candidate_builder(
        repo_root,
        matrix_path,
        capture_root,
        repo_root / "docs/reference/forbidden-candidate",
    )

    assert result.returncode == 1
    assert "candidate output must stay below build/" in result.stderr
