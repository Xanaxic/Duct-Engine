import subprocess
import sys
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parents[2]
SCRIPT = REPO_ROOT / "tools" / "check_rename_only_diff.py"


def git(root: Path, *args: str) -> None:
    subprocess.run(["git", *args], cwd=root, check=True, capture_output=True)


def make_repo(tmp_path: Path) -> Path:
    root = tmp_path / "repo"
    root.mkdir()
    git(root, "init", "-q")
    git(root, "config", "user.email", "test@example.com")
    git(root, "config", "user.name", "test")
    header = root / "engine" / "presentation" / "presentation_target_handle.h"
    header.parent.mkdir(parents=True)
    header.write_text(
        "namespace duct::presentation {\n"
        "struct PresentationTargetHandle { int value = 0; };\n"
        "auto Submit(PresentationTargetHandle handle) -> int;\n"
        "}\n",
        encoding="utf-8",
    )
    user = root / "engine" / "presentation" / "user.cpp"
    user.write_text(
        '#include "engine/presentation/presentation_target_handle.h"\n'
        "namespace duct::presentation {\n"
        "auto Submit(PresentationTargetHandle handle) -> int { return handle.value; }\n"
        "}\n",
        encoding="utf-8",
    )
    (root / "engine" / "presentation" / "unrelated.cpp").write_text(
        "namespace duct::presentation {\nint Unrelated() { return 1; }\n}\n", encoding="utf-8"
    )
    git(root, "add", ".")
    git(root, "commit", "-q", "-m", "seed")
    return root


def run_check(root: Path, rename_map: Path) -> subprocess.CompletedProcess:
    return subprocess.run(
        [sys.executable, str(SCRIPT), "--root", str(root), "--map", str(rename_map.relative_to(root))],
        capture_output=True,
        text=True,
    )


def write_map(root: Path, *rows: str) -> Path:
    path = root / "rename.tsv"
    path.write_text("\n".join(rows) + "\n", encoding="utf-8")
    return path


def test_accepts_identifier_rename_with_reformatting(tmp_path: Path) -> None:
    root = make_repo(tmp_path)
    user = root / "engine" / "presentation" / "user.cpp"
    user.write_text(
        '#include "engine/presentation/presentation_target_handle.h"\n'
        "namespace duct::presentation {\n"
        "auto Submit(TargetHandle handle) -> int {\n"
        "    return handle.value;\n"
        "}\n"
        "}\n",
        encoding="utf-8",
    )
    header = root / "engine" / "presentation" / "presentation_target_handle.h"
    header.write_text(header.read_text(encoding="utf-8").replace("PresentationTargetHandle", "TargetHandle"))
    rename_map = write_map(root, "PresentationTargetHandle\tTargetHandle")

    result = run_check(root, rename_map)

    assert result.returncode == 0, result.stdout + result.stderr
    assert "2 changed file(s) fully explained" in result.stdout


def test_rejects_behaviour_change_hidden_in_rename(tmp_path: Path) -> None:
    root = make_repo(tmp_path)
    user = root / "engine" / "presentation" / "user.cpp"
    user.write_text(
        user.read_text(encoding="utf-8")
        .replace("PresentationTargetHandle", "TargetHandle")
        .replace("return handle.value;", "return handle.value + 1;"),
        encoding="utf-8",
    )
    rename_map = write_map(root, "PresentationTargetHandle\tTargetHandle")

    result = run_check(root, rename_map)

    assert result.returncode == 1
    assert "differs from base by more than the rename map" in result.stdout


def test_rejects_changed_file_not_covered_by_map(tmp_path: Path) -> None:
    root = make_repo(tmp_path)
    unrelated = root / "engine" / "presentation" / "unrelated.cpp"
    unrelated.write_text(unrelated.read_text(encoding="utf-8") + "// stray edit\n", encoding="utf-8")
    rename_map = write_map(root, "PresentationTargetHandle\tTargetHandle")

    result = run_check(root, rename_map)

    assert result.returncode == 1
    assert "no rename from the map applies to it" in result.stdout


def test_accepts_file_rename_listed_in_map(tmp_path: Path) -> None:
    root = make_repo(tmp_path)
    old = root / "engine" / "presentation" / "presentation_target_handle.h"
    new = root / "engine" / "presentation" / "target_handle.h"
    new.write_text(old.read_text(encoding="utf-8").replace("PresentationTargetHandle", "TargetHandle"))
    old.unlink()
    user = root / "engine" / "presentation" / "user.cpp"
    user.write_text(
        user.read_text(encoding="utf-8")
        .replace("presentation_target_handle.h", "target_handle.h")
        .replace("PresentationTargetHandle", "TargetHandle"),
        encoding="utf-8",
    )
    rename_map = write_map(
        root,
        "PresentationTargetHandle\tTargetHandle",
        "file\tengine/presentation/presentation_target_handle.h\tengine/presentation/target_handle.h",
    )

    result = run_check(root, rename_map)

    assert result.returncode == 0, result.stdout + result.stderr


def test_rejects_unlisted_new_file(tmp_path: Path) -> None:
    root = make_repo(tmp_path)
    (root / "engine" / "presentation" / "extra.h").write_text("struct Extra {};\n", encoding="utf-8")
    rename_map = write_map(root, "PresentationTargetHandle\tTargetHandle")

    result = run_check(root, rename_map)

    assert result.returncode == 1
    assert "not the target of a file rename" in result.stdout


def test_warns_when_rename_touches_string_literal(tmp_path: Path) -> None:
    root = make_repo(tmp_path)
    user = root / "engine" / "presentation" / "user.cpp"
    user.write_text(
        user.read_text(encoding="utf-8").replace(
            "return handle.value;", 'const char* k = "PresentationTargetHandle"; return handle.value;'
        ),
        encoding="utf-8",
    )
    git(root, "commit", "-q", "-am", "add literal")
    user.write_text(user.read_text(encoding="utf-8").replace("PresentationTargetHandle", "TargetHandle"))
    rename_map = write_map(root, "PresentationTargetHandle\tTargetHandle")

    result = run_check(root, rename_map)

    assert result.returncode == 0, result.stdout + result.stderr
    assert "rename touches string literal" in result.stdout
