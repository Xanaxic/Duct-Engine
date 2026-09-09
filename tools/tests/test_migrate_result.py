import importlib.util
import shutil
import subprocess
import sys
from pathlib import Path

import pytest


REPO_ROOT = Path(__file__).resolve().parents[2]
MODULE_PATH = REPO_ROOT / "tools" / "migrate_result.py"
SCRIPT = MODULE_PATH
MACROS = '#include "engine/core/error/result_macros.h"\n'
RESULT = '#include "engine/core/error/result.h"\n'


def load_module():
    spec = importlib.util.spec_from_file_location("migrate_result", MODULE_PATH)
    module = importlib.util.module_from_spec(spec)
    assert spec.loader is not None
    sys.modules[spec.name] = module
    spec.loader.exec_module(module)
    return module


def wrap(body: str, header: str = MACROS) -> str:
    return (
        header
        + "auto F() -> Result<void> {\n"
        + body
        + "    return Result<void>::Ok();\n"
        + "}\n"
    )


def shape_a(name: str = "r", expr: str = "Foo()") -> str:
    return (
        f"    auto {name} = {expr};\n"
        f"    if ({name}.IsErr()) {{\n"
        f"        return Result<void>::Err(std::move({name}).TakeError());\n"
        f"    }}\n"
    )


def shape_c(name: str = "r", expr: str = "Foo()", literal: str = '"loading"') -> str:
    return (
        f"    auto {name} = {expr};\n"
        f"    if ({name}.IsErr()) {{\n"
        f"        return duct::PropagateError(std::move({name}).TakeError(), {literal});\n"
        f"    }}\n"
    )


def git(root: Path, *args: str) -> None:
    subprocess.run(["git", *args], cwd=root, check=True, capture_output=True)


def write_bytes(path: Path, data: bytes) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)


def make_repo(tmp_path: Path) -> Path:
    root = tmp_path / "repo"
    root.mkdir()
    git(root, "init", "-q")
    git(root, "config", "user.email", "test@example.com")
    git(root, "config", "user.name", "test")
    git(root, "config", "core.autocrlf", "false")
    return root


def commit_all(root: Path, message: str = "seed") -> None:
    git(root, "add", ".")
    git(root, "commit", "-q", "-m", message)


def install_clang_stub(bin_dir: Path, body: str) -> Path:
    bin_dir.mkdir(parents=True, exist_ok=True)
    stub = bin_dir / "_clang_format_stub.py"
    stub.write_text(body, encoding="utf-8")
    cmd = bin_dir / "clang-format.cmd"
    cmd.write_text(f'@echo off\r\n"{sys.executable}" "{stub}" %*\r\n', encoding="utf-8")
    exe = bin_dir / "clang-format.bat"
    exe.write_text(f'@echo off\r\n"{sys.executable}" "{stub}" %*\r\n', encoding="utf-8")
    return cmd


def run_tool(root: Path, *args: str, env: dict | None = None) -> subprocess.CompletedProcess:
    return subprocess.run(
        [sys.executable, str(SCRIPT), *args],
        cwd=root,
        capture_output=True,
        text=True,
        env=env,
    )


def test_migrates_shape_a() -> None:
    mod = load_module()
    source = wrap(shape_a())
    outcome = mod.transform_text(source)
    assert [(hit.shape, hit.replacement.strip()) for hit in outcome.hits] == [
        ("A", "DUCT_TRY(Foo());")
    ]
    assert "DUCT_TRY(Foo());" in outcome.text
    assert "IsErr" not in outcome.text


def test_migrates_shape_b() -> None:
    mod = load_module()
    source = wrap(shape_a() + "    auto v = std::move(r).Unwrap();\n")
    outcome = mod.transform_text(source)
    assert len(outcome.hits) == 1
    assert outcome.hits[0].shape == "B"
    assert outcome.hits[0].replacement.strip() == "DUCT_TRY_ASSIGN(auto v, Foo());"


def test_migrates_shape_c() -> None:
    mod = load_module()
    source = wrap(shape_c())
    outcome = mod.transform_text(source)
    assert len(outcome.hits) == 1
    assert outcome.hits[0].shape == "C"
    assert outcome.hits[0].replacement.strip() == 'DUCT_TRY(Foo(), "loading");'


def test_migrates_const_auto_assign() -> None:
    mod = load_module()
    source = wrap(
        shape_c(literal='"loading asset"') + "    const auto v = std::move(r).Unwrap();\n"
    )
    outcome = mod.transform_text(source)
    assert len(outcome.hits) == 1
    assert outcome.hits[0].shape == "B"
    assert (
        outcome.hits[0].replacement.strip()
        == 'DUCT_TRY_ASSIGN(const auto v, Foo(), "loading asset");'
    )


def test_rejects_initializer_split_across_lines() -> None:
    mod = load_module()
    source = wrap(
        "    auto r =\n"
        "        Foo();\n"
        "    if (r.IsErr()) {\n"
        "        return Result<void>::Err(std::move(r).TakeError());\n"
        "    }\n"
    )
    outcome = mod.transform_text(source)
    assert outcome.hits == []
    assert outcome.text == source


def test_migrates_global_qualified_result_type() -> None:
    mod = load_module()
    source = wrap(
        "    auto r = Foo();\n"
        "    if (r.IsErr()) {\n"
        "        return ::duct::Result<void>::Err(std::move(r).TakeError());\n"
        "    }\n"
    )
    outcome = mod.transform_text(source)
    assert len(outcome.hits) == 1
    assert outcome.hits[0].shape == "A"
    assert outcome.hits[0].replacement.strip() == "DUCT_TRY(Foo());"


def test_unshadowed_result_alias_migrates() -> None:
    mod = load_module()
    source = (
        MACROS
        + "using LoadResult = Result<void>;\n"
        + "auto F() -> Result<void> {\n"
        + "    auto r = Foo();\n"
        + "    if (r.IsErr()) {\n"
        + "        return LoadResult::Err(std::move(r).TakeError());\n"
        + "    }\n"
        + "    return Result<void>::Ok();\n"
        + "}\n"
    )
    outcome = mod.transform_text(source)
    assert len(outcome.hits) == 1
    assert outcome.hits[0].replacement.strip() == "DUCT_TRY(Foo());"


def test_shadowed_result_alias_is_not_migrated() -> None:
    mod = load_module()
    source = (
        MACROS
        + "using R = Result<void>;\n"
        + "auto F() -> Result<void> {\n"
        + "    using R = Other;\n"
        + "    auto r = Foo();\n"
        + "    if (r.IsErr()) {\n"
        + "        return R::Err(std::move(r).TakeError());\n"
        + "    }\n"
        + "    return Result<void>::Ok();\n"
        + "}\n"
    )
    outcome = mod.transform_text(source)
    assert outcome.hits == []
    assert "DUCT_TRY" not in outcome.text
    assert outcome.text == source


def test_migrates_two_adjacent_candidates() -> None:
    mod = load_module()
    source = wrap(shape_a("r", "Foo()") + shape_a("s", "Bar()"))
    outcome = mod.transform_text(source)
    assert [hit.shape for hit in outcome.hits] == ["A", "A"]
    assert "DUCT_TRY(Foo());" in outcome.text
    assert "DUCT_TRY(Bar());" in outcome.text


def test_rejects_r_used_later() -> None:
    mod = load_module()
    source = wrap(shape_a() + "    Use(r);\n")
    outcome = mod.transform_text(source)
    assert outcome.hits == []
    assert outcome.skips["r_used_elsewhere"] == 1
    assert outcome.text == source


def test_same_name_in_different_scopes_are_independent() -> None:
    mod = load_module()
    body = (
        "    {\n"
        + shape_a()
        + "    }\n"
        + "    {\n"
        + shape_a()
        + "    }\n"
    )
    source = wrap(body)
    outcome = mod.transform_text(source)
    assert len(outcome.hits) == 2
    assert all(hit.shape == "A" for hit in outcome.hits)


def test_rejects_else_as_other_shape() -> None:
    mod = load_module()
    source = wrap(
        "    auto r = Foo();\n"
        "    if (r.IsErr()) {\n"
        "        return Result<void>::Err(std::move(r).TakeError());\n"
        "    } else {\n"
        "        Other();\n"
        "    }\n"
    )
    outcome = mod.transform_text(source)
    assert outcome.hits == []
    assert outcome.skips["other_shape"] >= 1


def test_rejects_if_init_as_other_shape() -> None:
    mod = load_module()
    source = wrap(
        "    if (auto r = Foo(); r.IsErr()) {\n"
        "        return Result<void>::Err(std::move(r).TakeError());\n"
        "    }\n"
    )
    outcome = mod.transform_text(source)
    assert outcome.hits == []
    assert outcome.skips["other_shape"] >= 1


def test_rejects_log_line_as_other_shape() -> None:
    mod = load_module()
    source = wrap(
        "    auto r = Foo();\n"
        "    if (r.IsErr()) {\n"
        "        Log(r);\n"
        "        return Result<void>::Err(std::move(r).TakeError());\n"
        "    }\n"
    )
    outcome = mod.transform_text(source)
    assert outcome.hits == []
    assert outcome.skips["other_shape"] >= 1


def test_rejects_return_r_as_other_shape() -> None:
    mod = load_module()
    source = wrap(
        "    auto r = Foo();\n"
        "    if (r.IsErr()) {\n"
        "        return r;\n"
        "    }\n"
    )
    outcome = mod.transform_text(source)
    assert outcome.hits == []
    assert outcome.skips["other_shape"] >= 1


def test_rejects_take_error_code_as_other_shape() -> None:
    mod = load_module()
    source = wrap(
        "    auto r = Foo();\n"
        "    if (r.IsErr()) {\n"
        "        return Result<void>::Err(std::move(r).TakeError().Code(), \"x\");\n"
        "    }\n"
    )
    outcome = mod.transform_text(source)
    assert outcome.hits == []
    assert outcome.skips["other_shape"] >= 1


def test_rejects_concatenated_context_as_other_shape() -> None:
    mod = load_module()
    source = wrap(
        "    auto r = Foo();\n"
        "    if (r.IsErr()) {\n"
        '        return duct::PropagateError(std::move(r).TakeError(), "a" "b");\n'
        "    }\n"
    )
    outcome = mod.transform_text(source)
    assert outcome.hits == []
    assert outcome.skips["other_shape"] >= 1


def test_rejects_comment_in_interval() -> None:
    mod = load_module()
    source = wrap(
        "    auto r = Foo();\n"
        "    // keep this branch\n"
        "    if (r.IsErr()) {\n"
        "        return Result<void>::Err(std::move(r).TakeError());\n"
        "    }\n"
    )
    outcome = mod.transform_text(source)
    assert outcome.hits == []
    assert outcome.skips["comment_or_directive"] == 1


def test_rejects_ifdef_in_interval() -> None:
    mod = load_module()
    source = wrap(
        "    auto r = Foo();\n"
        "#ifdef DUCT_TRACE\n"
        "    if (r.IsErr()) {\n"
        "        return Result<void>::Err(std::move(r).TakeError());\n"
        "    }\n"
        "#endif\n"
    )
    outcome = mod.transform_text(source)
    assert outcome.hits == []
    assert outcome.skips["comment_or_directive"] == 1


def test_rejects_too_long_replacement() -> None:
    mod = load_module()
    expr = "X" * 90 + "()"
    source = wrap(shape_a(expr=expr))
    outcome = mod.transform_text(source)
    assert outcome.hits == []
    assert outcome.skips["too_long"] == 1
    assert outcome.text == source


def test_inserts_macros_include_after_result_header() -> None:
    mod = load_module()
    source = wrap(shape_a(), header=RESULT)
    outcome = mod.transform_text(source)
    assert len(outcome.hits) == 1
    lines = outcome.text.splitlines()
    assert lines[0] == '#include "engine/core/error/result.h"'
    assert lines[1] == '#include "engine/core/error/result_macros.h"'
    assert "DUCT_TRY(Foo());" in outcome.text


def test_inserts_macros_include_after_project_include() -> None:
    mod = load_module()
    header = (
        '#include "engine/ui/dgui/dgui_controls.h"\n'
        '#include "engine/ui/ui_theme/ui_theme.h"\n'
        "\n"
        "#include <vector>\n"
    )
    source = wrap(shape_a(), header=header)
    outcome = mod.transform_text(source)
    assert len(outcome.hits) == 1
    assert outcome.include_skip is None
    lines = outcome.text.splitlines()
    assert lines[0] == '#include "engine/ui/dgui/dgui_controls.h"'
    assert lines[1] == '#include "engine/ui/ui_theme/ui_theme.h"'
    assert lines[2] == '#include "engine/core/error/result_macros.h"'
    assert lines[3] == ""
    assert lines[4] == "#include <vector>"
    assert lines.count('#include "engine/core/error/result_macros.h"') == 1
    assert "DUCT_TRY(Foo());" in outcome.text


def test_does_not_duplicate_existing_macros_include() -> None:
    mod = load_module()
    source = wrap(shape_a(), header=MACROS)
    outcome = mod.transform_text(source)
    assert len(outcome.hits) == 1
    assert outcome.text.count('#include "engine/core/error/result_macros.h"') == 1
    assert outcome.text.startswith(MACROS)


def test_skips_conditional_project_include_only() -> None:
    mod = load_module()
    header = "#ifdef DUCT_ENABLE_FOO\n" '#include "engine/foo/foo.h"\n' "#endif\n"
    source = wrap(shape_a(), header=header)
    outcome = mod.transform_text(source)
    assert outcome.hits == []
    assert outcome.skips["missing_include"] == 1
    assert outcome.include_skip == "conditional_include"
    assert outcome.text == source


def test_skips_when_no_safe_include_insert() -> None:
    mod = load_module()
    source = wrap(shape_a(), header="#include <vector>\n")
    outcome = mod.transform_text(source)
    assert outcome.hits == []
    assert outcome.skips["missing_include"] == 1
    assert outcome.include_skip == "no_safe_insert"
    assert outcome.text == source


def test_skips_module_unit() -> None:
    mod = load_module()
    source = 'export module duct.sample;\n#include "engine/foo/foo.h"\n\n' + wrap(
        shape_a(), header=""
    )
    outcome = mod.transform_text(source)
    assert outcome.hits == []
    assert outcome.skips["missing_include"] == 1
    assert outcome.include_skip == "module_unit"
    assert outcome.text == source


def test_does_not_add_include_without_hits() -> None:
    mod = load_module()
    source = '#include "engine/foo/foo.h"\n\nint Keep() { return 1; }\n'
    outcome = mod.transform_text(source)
    assert outcome.hits == []
    assert "result_macros.h" not in outcome.text
    assert outcome.text == source


def test_skips_file_without_result_includes() -> None:
    mod = load_module()
    source = wrap(shape_a(), header="")
    outcome = mod.transform_text(source)
    assert outcome.hits == []
    assert outcome.skips["missing_include"] == 1
    assert outcome.include_skip == "no_safe_insert"
    assert outcome.text == source


def test_preserves_lf_bytes() -> None:
    mod = load_module()
    source = wrap(shape_a())
    assert "\r\n" not in source
    outcome = mod.transform_text(source)
    assert "\r\n" not in outcome.text
    assert outcome.text.endswith("\n")
    assert "DUCT_TRY(Foo());\n" in outcome.text


def test_preserves_crlf_bytes() -> None:
    mod = load_module()
    source = wrap(shape_a()).replace("\n", "\r\n")
    outcome = mod.transform_text(source)
    assert "\n" in outcome.text
    assert outcome.text.splitlines(keepends=True)[0].endswith("\r\n")
    assert "DUCT_TRY(Foo());\r\n" in outcome.text


def test_block_comment_far_from_delimiters_is_not_a_hit() -> None:
    mod = load_module()
    source = wrap(
        "    /*\n"
        + shape_a("r", "Hidden()")
        + "    */\n"
        + "    int keep = 1;\n"
        + shape_a("s", "Bar()")
    )
    outcome = mod.transform_text(source)
    assert [hit.replacement.strip() for hit in outcome.hits] == ["DUCT_TRY(Bar());"]
    assert "Hidden()" in outcome.text


def test_raw_string_sample_is_not_a_hit() -> None:
    mod = load_module()
    source = wrap(
        '    const char* sample = R"cpp(\n'
        + shape_a("r", "Hidden()")
        + '    )cpp";\n'
        + shape_a("s", "Bar()")
    )
    outcome = mod.transform_text(source)
    assert [hit.replacement.strip() for hit in outcome.hits] == ["DUCT_TRY(Bar());"]
    assert "Hidden()" in outcome.text


def test_escaped_quotes_and_literal_braces_do_not_break_scope() -> None:
    mod = load_module()
    source = wrap(
        '    const char* text = "auto r = Foo(); \\" { } {";\n'
        "    char open = '{';\n"
        "    char close = '}';\n"
        "    {\n"
        + shape_a()
        + "    }\n"
    )
    outcome = mod.transform_text(source)
    assert len(outcome.hits) == 1
    assert outcome.hits[0].shape == "A"


def test_preprocessor_continuation_is_not_a_hit() -> None:
    mod = load_module()
    source = wrap(
        "#define SAMPLE() auto r = Foo(); \\\n"
        "    if (r.IsErr()) { \\\n"
        "        return Result<void>::Err(std::move(r).TakeError()); \\\n"
        "    }\n"
        "    int keep = 1;\n"
        + shape_a("s", "Bar()")
    )
    outcome = mod.transform_text(source)
    assert [hit.replacement.strip() for hit in outcome.hits] == ["DUCT_TRY(Bar());"]
    assert "auto r = Foo();" in outcome.text


def test_digit_separators_do_not_skip_file() -> None:
    mod = load_module()
    source = wrap("    constexpr auto kCount = 65'536U;\n    constexpr auto kMask = 0xffff'ffffULL;\n" + shape_a())
    outcome = mod.transform_text(source)
    assert outcome.file_error is None
    assert len(outcome.hits) == 1
    assert outcome.hits[0].shape == "A"


def test_unclosed_lexer_skips_file() -> None:
    mod = load_module()
    source = wrap(shape_a()) + "/* never closed\n"
    outcome = mod.transform_text(source)
    assert outcome.file_error
    assert outcome.hits == []
    assert outcome.text == source


def test_does_not_rewrite_existing_try_macros() -> None:
    mod = load_module()
    source = wrap("    DUCT_TRY(Foo());\n    DUCT_TRY_ASSIGN(auto v, Bar());\n")
    outcome = mod.transform_text(source)
    assert outcome.hits == []
    assert outcome.text == source


def test_apply_is_idempotent(tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> None:
    mod = load_module()
    stub_dir = tmp_path / "bin"
    install_clang_stub(stub_dir, "import sys\nsys.exit(0)\n")
    monkeypatch.setattr(mod, "which_clang_format", lambda: str(stub_dir / "clang-format.cmd"))
    root = make_repo(tmp_path)
    path = root / "engine" / "sample.cpp"
    write_bytes(path, wrap(shape_a()).encode("utf-8"))
    commit_all(root)
    assert mod.main(["--paths", str(path), "--apply"]) == 0
    first = path.read_bytes()
    assert b"DUCT_TRY(Foo());" in first
    assert mod.main(["--paths", str(path), "--apply"]) == 0
    assert path.read_bytes() == first


def test_dirty_candidate_is_rejected(tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> None:
    mod = load_module()
    stub_dir = tmp_path / "bin"
    install_clang_stub(stub_dir, "import sys\nsys.exit(0)\n")
    monkeypatch.setattr(mod, "which_clang_format", lambda: str(stub_dir / "clang-format.cmd"))
    root = make_repo(tmp_path)
    path = root / "engine" / "sample.cpp"
    original = wrap(shape_a()).encode("utf-8")
    write_bytes(path, original)
    commit_all(root)
    path.write_bytes(original + b"// dirty\n")
    dirty = path.read_bytes()
    assert mod.main(["--paths", str(path), "--apply"]) == 1
    assert path.read_bytes() == dirty


def test_apply_rejects_git_status_failure_without_writing(
    tmp_path: Path, monkeypatch: pytest.MonkeyPatch
) -> None:
    mod = load_module()
    stub_dir = tmp_path / "bin"
    install_clang_stub(stub_dir, "import sys\nsys.exit(0)\n")
    monkeypatch.setattr(mod, "which_clang_format", lambda: str(stub_dir / "clang-format.cmd"))
    root = make_repo(tmp_path)
    path = root / "engine" / "sample.cpp"
    original = wrap(shape_a()).encode("utf-8")
    write_bytes(path, original)
    commit_all(root)
    real_run = mod.subprocess.run

    def fake_run(command, *args, **kwargs):
        if isinstance(command, list) and "status" in command:
            return subprocess.CompletedProcess(
                command, 1, stdout="", stderr="simulated git status failure"
            )
        return real_run(command, *args, **kwargs)

    monkeypatch.setattr(mod.subprocess, "run", fake_run)
    assert mod.main(["--paths", str(path), "--apply"]) == 1
    assert path.read_bytes() == original


def test_no_change_apply_exits_without_clang_format(
    tmp_path: Path, monkeypatch: pytest.MonkeyPatch
) -> None:
    mod = load_module()
    monkeypatch.setattr(
        mod,
        "which_clang_format",
        lambda: (_ for _ in ()).throw(AssertionError("clang-format should not run")),
    )
    root = tmp_path / "plain"
    path = root / "engine" / "sample.cpp"
    original = wrap("    int x = 1;\n").encode("utf-8")
    write_bytes(path, original)
    assert mod.main(["--paths", str(path), "--apply"]) == 0
    assert path.read_bytes() == original


def test_apply_without_clang_format_does_not_write(
    tmp_path: Path, monkeypatch: pytest.MonkeyPatch
) -> None:
    mod = load_module()
    monkeypatch.setattr(mod, "which_clang_format", lambda: None)
    root = make_repo(tmp_path)
    path = root / "engine" / "sample.cpp"
    original = wrap(shape_a()).encode("utf-8")
    write_bytes(path, original)
    commit_all(root)
    assert mod.main(["--paths", str(path), "--apply"]) == 1
    assert path.read_bytes() == original


def test_apply_preserves_bom_and_trailing_newline(
    tmp_path: Path, monkeypatch: pytest.MonkeyPatch
) -> None:
    mod = load_module()
    stub_dir = tmp_path / "bin"
    install_clang_stub(stub_dir, "import sys\nsys.exit(0)\n")
    monkeypatch.setattr(mod, "which_clang_format", lambda: str(stub_dir / "clang-format.cmd"))
    root = make_repo(tmp_path)
    path = root / "engine" / "sample.cpp"
    original = b"\xef\xbb\xbf" + wrap(shape_a()).encode("utf-8")
    write_bytes(path, original)
    commit_all(root)
    assert mod.main(["--paths", str(path), "--apply"]) == 0
    data = path.read_bytes()
    assert data.startswith(b"\xef\xbb\xbf")
    assert data.endswith(b"\n")
    assert b"DUCT_TRY(Foo());" in data


def test_apply_project_include_insert_crlf_bom_idempotent(
    tmp_path: Path, monkeypatch: pytest.MonkeyPatch
) -> None:
    mod = load_module()
    stub_dir = tmp_path / "bin"
    install_clang_stub(stub_dir, "import sys\nsys.exit(0)\n")
    monkeypatch.setattr(mod, "which_clang_format", lambda: str(stub_dir / "clang-format.cmd"))
    root = make_repo(tmp_path)
    path = root / "engine" / "sample.cpp"
    header = '#include "engine/foo/foo.h"\n#include "engine/bar/bar.h"\n'
    source = wrap(shape_a(), header=header).replace("\n", "\r\n")
    original = b"\xef\xbb\xbf" + source.encode("utf-8")
    write_bytes(path, original)
    commit_all(root)
    assert mod.main(["--paths", str(path), "--apply"]) == 0
    first = path.read_bytes()
    assert first.startswith(b"\xef\xbb\xbf")
    assert first.endswith(b"\n")
    assert first.count(b'\r\n#include "engine/core/error/result_macros.h"\r\n') == 1 or (
        b'#include "engine/core/error/result_macros.h"\r\n' in first
        and first.count(b"result_macros.h") == 1
    )
    assert b"DUCT_TRY(Foo());" in first
    assert first.count(b'#include "engine/foo/foo.h"') == 1
    assert mod.main(["--paths", str(path), "--apply"]) == 0
    assert path.read_bytes() == first


def test_apply_formats_only_changed_line_ranges(
    tmp_path: Path, monkeypatch: pytest.MonkeyPatch
) -> None:
    clang = shutil.which("clang-format")
    if clang is None:
        pytest.skip("clang-format executable not found")
    mod = load_module()
    log = tmp_path / "clang-args.txt"
    stub = (
        "import sys\n"
        f"from pathlib import Path\n"
        f"Path(r'{log.as_posix()}').write_text('\\n'.join(sys.argv[1:]), encoding='utf-8')\n"
        f"import subprocess\n"
        f"subprocess.run({[clang]!r} + sys.argv[1:], check=True)\n"
    )
    stub_dir = tmp_path / "bin"
    cmd = install_clang_stub(stub_dir, stub)
    monkeypatch.setattr(mod, "which_clang_format", lambda: str(cmd))
    root = make_repo(tmp_path)
    path = root / "engine" / "sample.cpp"
    source = wrap("    int keep = 1;\n" + shape_a() + "    int also = 2;\n")
    write_bytes(path, source.encode("utf-8"))
    commit_all(root)
    assert mod.main(["--paths", str(path), "--apply"]) == 0
    args = log.read_text(encoding="utf-8")
    assert "--lines=" in args
    assert "-i" in args
    total_lines = path.read_text(encoding="utf-8").count("\n")
    assert f"--lines=1:{total_lines}" not in args.replace("\n", " ")


def test_unrelated_dirty_file_does_not_block_clean_candidate(
    tmp_path: Path, monkeypatch: pytest.MonkeyPatch
) -> None:
    mod = load_module()
    stub_dir = tmp_path / "bin"
    install_clang_stub(stub_dir, "import sys\nsys.exit(0)\n")
    monkeypatch.setattr(mod, "which_clang_format", lambda: str(stub_dir / "clang-format.cmd"))
    root = make_repo(tmp_path)
    target = root / "engine" / "sample.cpp"
    other = root / "engine" / "other.cpp"
    write_bytes(target, wrap(shape_a()).encode("utf-8"))
    write_bytes(other, b"int k = 1;\n")
    commit_all(root)
    other.write_bytes(b"int k = 2;\n")
    assert mod.main(["--paths", str(target), "--apply"]) == 0
    assert b"DUCT_TRY(Foo());" in target.read_bytes()
    assert other.read_bytes() == b"int k = 2;\n"
