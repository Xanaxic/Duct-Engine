import subprocess
import sys
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parents[2]
SCRIPT = REPO_ROOT / "tools" / "check_rename_only_diff.py"


def git(root: Path, *args: str) -> None:
    subprocess.run(["git", *args], cwd=root, check=True, capture_output=True)


def write_text(path: Path, text: str) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    with open(path, "w", encoding="utf-8", newline="") as handle:
        handle.write(text)


def read_text(path: Path) -> str:
    with open(path, encoding="utf-8", newline="") as handle:
        return handle.read()


def make_repo(tmp_path: Path) -> Path:
    root = tmp_path / "repo"
    root.mkdir()
    git(root, "init", "-q")
    git(root, "config", "user.email", "test@example.com")
    git(root, "config", "user.name", "test")
    git(root, "config", "core.autocrlf", "false")
    header = root / "engine" / "presentation" / "presentation_target_handle.h"
    write_text(
        header,
        "namespace duct::presentation {\n"
        "struct PresentationTargetHandle { int value = 0; };\n"
        "auto Submit(PresentationTargetHandle handle) -> int;\n"
        "}\n",
    )
    user = root / "engine" / "presentation" / "user.cpp"
    write_text(
        user,
        '#include "engine/presentation/presentation_target_handle.h"\n'
        "namespace duct::presentation {\n"
        "auto Submit(PresentationTargetHandle handle) -> int { return handle.value; }\n"
        "}\n",
    )
    write_text(
        root / "engine" / "presentation" / "unrelated.cpp",
        "namespace duct::presentation {\nint Unrelated() { return 1; }\n}\n",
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
    write_text(path, "\n".join(rows) + "\n")
    return path


def test_accepts_identifier_rename_without_reformatting(tmp_path: Path) -> None:
    root = make_repo(tmp_path)
    header = root / "engine" / "presentation" / "presentation_target_handle.h"
    write_text(header, read_text(header).replace("PresentationTargetHandle", "TargetHandle"))
    user = root / "engine" / "presentation" / "user.cpp"
    write_text(user, read_text(user).replace("PresentationTargetHandle", "TargetHandle"))
    rename_map = write_map(root, "PresentationTargetHandle\tTargetHandle")

    result = run_check(root, rename_map)

    assert result.returncode == 0, result.stdout + result.stderr
    assert "2 changed file(s) fully explained" in result.stdout


def test_rejects_identifier_rename_with_reformatting(tmp_path: Path) -> None:
    root = make_repo(tmp_path)
    user = root / "engine" / "presentation" / "user.cpp"
    write_text(
        user,
        '#include "engine/presentation/presentation_target_handle.h"\n'
        "namespace duct::presentation {\n"
        "auto Submit(TargetHandle handle) -> int {\n"
        "    return handle.value;\n"
        "}\n"
        "}\n",
    )
    header = root / "engine" / "presentation" / "presentation_target_handle.h"
    write_text(header, read_text(header).replace("PresentationTargetHandle", "TargetHandle"))
    rename_map = write_map(root, "PresentationTargetHandle\tTargetHandle")

    result = run_check(root, rename_map)

    assert result.returncode == 1
    assert "differs from base by more than the rename map" in result.stdout


def test_rejects_behaviour_change_hidden_in_rename(tmp_path: Path) -> None:
    root = make_repo(tmp_path)
    user = root / "engine" / "presentation" / "user.cpp"
    write_text(
        user,
        read_text(user)
        .replace("PresentationTargetHandle", "TargetHandle")
        .replace("return handle.value;", "return handle.value + 1;"),
    )
    rename_map = write_map(root, "PresentationTargetHandle\tTargetHandle")

    result = run_check(root, rename_map)

    assert result.returncode == 1
    assert "differs from base by more than the rename map" in result.stdout


def test_rejects_changed_file_not_covered_by_map(tmp_path: Path) -> None:
    root = make_repo(tmp_path)
    unrelated = root / "engine" / "presentation" / "unrelated.cpp"
    write_text(unrelated, read_text(unrelated) + "// stray edit\n")
    rename_map = write_map(root, "PresentationTargetHandle\tTargetHandle")

    result = run_check(root, rename_map)

    assert result.returncode == 1
    assert "no rename from the map applies to it" in result.stdout


def test_accepts_file_rename_listed_in_map(tmp_path: Path) -> None:
    root = make_repo(tmp_path)
    old = root / "engine" / "presentation" / "presentation_target_handle.h"
    new = root / "engine" / "presentation" / "target_handle.h"
    write_text(new, read_text(old).replace("PresentationTargetHandle", "TargetHandle"))
    old.unlink()
    user = root / "engine" / "presentation" / "user.cpp"
    write_text(
        user,
        read_text(user)
        .replace("presentation_target_handle.h", "target_handle.h")
        .replace("PresentationTargetHandle", "TargetHandle"),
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
    write_text(root / "engine" / "presentation" / "extra.h", "struct Extra {};\n")
    rename_map = write_map(root, "PresentationTargetHandle\tTargetHandle")

    result = run_check(root, rename_map)

    assert result.returncode == 1
    assert "not the target of a file rename" in result.stdout


def test_rejects_string_literal_whitespace_collapse(tmp_path: Path) -> None:
    root = make_repo(tmp_path)
    user = root / "engine" / "presentation" / "user.cpp"
    write_text(
        user,
        read_text(user).replace("return handle.value;", 'const char* k = "a b"; return handle.value;'),
    )
    git(root, "commit", "-q", "-am", "add spaced literal")
    write_text(
        user,
        read_text(user).replace("PresentationTargetHandle", "TargetHandle").replace('"a b"', '"ab"'),
    )
    rename_map = write_map(root, "PresentationTargetHandle\tTargetHandle")

    result = run_check(root, rename_map)

    assert result.returncode == 1
    assert "differs from base by more than the rename map" in result.stdout


def test_rejects_comment_swallowing_next_statement(tmp_path: Path) -> None:
    root = make_repo(tmp_path)
    user = root / "engine" / "presentation" / "user.cpp"
    write_text(
        user,
        read_text(user).replace("return handle.value;", "return handle.value;\n// keep\nint extra = 0;"),
    )
    git(root, "commit", "-q", "-am", "add comment and statement")
    write_text(
        user,
        read_text(user)
        .replace("PresentationTargetHandle", "TargetHandle")
        .replace("// keep\nint extra = 0;", "// keep int extra = 0;"),
    )
    rename_map = write_map(root, "PresentationTargetHandle\tTargetHandle")

    result = run_check(root, rename_map)

    assert result.returncode == 1
    assert "differs from base by more than the rename map" in result.stdout


def test_rejects_mapped_file_deleted_without_target(tmp_path: Path) -> None:
    root = make_repo(tmp_path)
    old = root / "engine" / "presentation" / "presentation_target_handle.h"
    old.unlink()
    rename_map = write_map(
        root,
        "PresentationTargetHandle\tTargetHandle",
        "file\tengine/presentation/presentation_target_handle.h\tengine/presentation/target_handle.h",
    )

    result = run_check(root, rename_map)

    assert result.returncode == 1
    assert "deleted but has no mapped target file" in result.stdout


def test_rejects_chained_identifier_replacement(tmp_path: Path) -> None:
    root = make_repo(tmp_path)
    header = root / "engine" / "presentation" / "presentation_target_handle.h"
    write_text(header, read_text(header).replace("PresentationTargetHandle", "Handle"))
    user = root / "engine" / "presentation" / "user.cpp"
    write_text(user, read_text(user).replace("PresentationTargetHandle", "Handle"))
    rename_map = write_map(
        root,
        "PresentationTargetHandle\tTargetHandle",
        "TargetHandle\tHandle",
    )

    result = run_check(root, rename_map)

    assert result.returncode == 1
    assert "differs from base by more than the rename map" in result.stdout


def test_warns_when_rename_touches_string_literal(tmp_path: Path) -> None:
    root = make_repo(tmp_path)
    user = root / "engine" / "presentation" / "user.cpp"
    write_text(
        user,
        read_text(user).replace(
            "return handle.value;", 'const char* k = "PresentationTargetHandle"; return handle.value;'
        ),
    )
    git(root, "commit", "-q", "-am", "add literal")
    write_text(user, read_text(user).replace("PresentationTargetHandle", "TargetHandle"))
    rename_map = write_map(root, "PresentationTargetHandle\tTargetHandle")

    result = run_check(root, rename_map)

    assert result.returncode == 0, result.stdout + result.stderr
    assert "rename touches string literal" in result.stdout
