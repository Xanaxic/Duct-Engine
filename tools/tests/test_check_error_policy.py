import importlib.util
import sys
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parents[2]
MODULE_PATH = REPO_ROOT / "tools" / "check_error_policy.py"


def load_module():
    spec = importlib.util.spec_from_file_location("check_error_policy", MODULE_PATH)
    module = importlib.util.module_from_spec(spec)
    assert spec.loader is not None
    sys.modules[spec.name] = module
    spec.loader.exec_module(module)
    return module


def write_source(root: Path, relative_path: str, source: str) -> None:
    path = root / relative_path
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(source, encoding="utf-8")


def test_accepts_explicit_production_error_taxonomy(tmp_path: Path) -> None:
    check_error_policy = load_module()
    write_source(
        tmp_path,
        "engine/resource/loader.cpp",
        "return Result<void>::Err(ErrorCode::InvalidData, \"bad asset\", "
        "ErrorSubsystem::Resource);\n",
    )

    assert check_error_policy.check_root(tmp_path) == []


def test_rejects_unknown_error_code_in_production_source(tmp_path: Path) -> None:
    check_error_policy = load_module()
    write_source(
        tmp_path,
        "runtime-app/main.cpp",
        "return Result<void>::Err(ErrorCode::Unknown, \"startup failed\", "
        "ErrorSubsystem::Application);\n",
    )

    violations = check_error_policy.check_root(tmp_path)

    assert len(violations) == 1
    assert violations[0].path == Path("runtime-app/main.cpp")
    assert violations[0].line == 1
    assert "ErrorCode::Unknown" in violations[0].message


def test_rejects_unspecified_subsystem_in_production_source(tmp_path: Path) -> None:
    check_error_policy = load_module()
    write_source(
        tmp_path,
        "editor-app/session.cpp",
        "return Result<void>::Err(ErrorCode::InvalidState, \"session closed\", "
        "ErrorSubsystem::Unspecified);\n",
    )

    violations = check_error_policy.check_root(tmp_path)

    assert len(violations) == 1
    assert violations[0].path == Path("editor-app/session.cpp")
    assert violations[0].line == 1
    assert "ErrorSubsystem::Unspecified" in violations[0].message


def test_ignores_non_production_test_sources(tmp_path: Path) -> None:
    check_error_policy = load_module()
    write_source(
        tmp_path,
        "tests/unit/core/fake.cpp",
        "auto sentinel = ErrorSubsystem::Unspecified;\n",
    )

    assert check_error_policy.check_root(tmp_path) == []


def test_allows_narrow_core_enum_and_name_switch_sites(tmp_path: Path) -> None:
    check_error_policy = load_module()
    write_source(
        tmp_path,
        "engine/core/error/error.h",
        "enum class ErrorSubsystem { Unspecified = 0 };\n",
    )
    write_source(
        tmp_path,
        "engine/core/error/error.cpp",
        "case ErrorCode::Unknown:\ncase ErrorSubsystem::Unspecified:\n",
    )

    assert check_error_policy.check_root(tmp_path) == []


def test_rejects_direct_error_copy_propagation(tmp_path: Path) -> None:
    check_error_policy = load_module()
    write_source(
        tmp_path,
        "engine/resource/loader.cpp",
        "auto child = Load();\n"
        "if (child.IsErr()) {\n"
        "    return Result<Resource>::Err(child.GetError());\n"
        "}\n",
    )

    violations = check_error_policy.check_root(tmp_path)

    assert len(violations) == 1
    assert violations[0].line == 3
    assert "TakeError" in violations[0].message


def test_rejects_multiline_propagate_error_copy(tmp_path: Path) -> None:
    check_error_policy = load_module()
    write_source(
        tmp_path,
        "editor-app/session.cpp",
        "return duct::PropagateError(\n"
        "    session.GetError(),\n"
        "    \"opening editor session\");\n",
    )

    violations = check_error_policy.check_root(tmp_path)

    assert len(violations) == 1
    assert violations[0].line == 2
    assert "TakeError" in violations[0].message


def test_accepts_move_propagation(tmp_path: Path) -> None:
    check_error_policy = load_module()
    write_source(
        tmp_path,
        "engine/resource/loader.cpp",
        "return Result<Resource>::Err(std::move(child).TakeError());\n"
        "return duct::PropagateError(std::move(other).TakeError(), \"loading resource\");\n",
    )

    assert check_error_policy.check_root(tmp_path) == []


def test_rejects_legacy_colon_context(tmp_path: Path) -> None:
    check_error_policy = load_module()
    write_source(
        tmp_path,
        "engine/application/startup.cpp",
        "return duct::PropagateError(std::move(result).TakeError(), \"Starting engine: \" );\n"
        "auto error = std::move(root).WithContext(\"rolling back: \");\n",
    )

    violations = check_error_policy.check_root(tmp_path)

    assert len(violations) == 2
    assert all("context" in violation.message for violation in violations)


def test_allows_ternary_context_without_colon_suffix(tmp_path: Path) -> None:
    check_error_policy = load_module()
    write_source(
        tmp_path,
        "editor-app/app/render/editor_render_path.cpp",
        'auto error = std::move(root).WithContext(recovering ? "Recovery failed"\n'
        '                                                   : "Render failed");\n',
    )

    assert check_error_policy.check_root(tmp_path) == []


def test_rejects_unbraced_try_assign_control_flow(tmp_path: Path) -> None:
    check_error_policy = load_module()
    write_source(
        tmp_path,
        "engine/resource/loader.cpp",
        "if (shouldLoad)\n"
        "    DUCT_TRY_ASSIGN(auto value, Load());\n"
        "else\n"
        "    return Result<Resource>::Ok({});\n",
    )

    violations = check_error_policy.check_root(tmp_path)

    assert len(violations) == 1
    assert violations[0].line == 2
    assert "braced" in violations[0].message


def test_accepts_braced_try_assign_control_flow(tmp_path: Path) -> None:
    check_error_policy = load_module()
    write_source(
        tmp_path,
        "engine/resource/loader.cpp",
        "if (shouldLoad) {\n"
        "    DUCT_TRY_ASSIGN(auto value, Load());\n"
        "}\n",
    )

    assert check_error_policy.check_root(tmp_path) == []


def test_ignores_policy_like_text_in_comments_and_literals(tmp_path: Path) -> None:
    check_error_policy = load_module()
    write_source(
        tmp_path,
        "engine/resource/loader.cpp",
        "// return Result<Resource>::Err(child.GetError());\n"
        'const char* example = "DUCT_TRY_ASSIGN(auto value, Load())";\n'
        "/* PropagateError(child.GetError(), \"loading: \" ); */\n",
    )

    assert check_error_policy.check_root(tmp_path) == []


def test_context_rule_only_checks_the_context_argument(tmp_path: Path) -> None:
    check_error_policy = load_module()
    write_source(
        tmp_path,
        "engine/resource/loader.cpp",
        'return duct::PropagateError(MakeError("native: "), "loading resource");\n',
    )

    assert check_error_policy.check_root(tmp_path) == []


def test_try_context_checks_only_the_optional_context(tmp_path: Path) -> None:
    check_error_policy = load_module()
    write_source(
        tmp_path,
        "engine/application/startup.cpp",
        'DUCT_TRY(Open("drive:"), "opening file");\n'
        'DUCT_TRY_ASSIGN(auto value, Read("key:"), "reading value");\n'
        'DUCT_TRY(Open("drive:"));\n'
        'DUCT_TRY_ASSIGN(auto value, Read("key:"));\n',
    )
    assert check_error_policy.check_root(tmp_path) == []


def test_rejects_colon_in_try_context(tmp_path: Path) -> None:
    check_error_policy = load_module()
    write_source(
        tmp_path,
        "engine/application/startup.cpp",
        'DUCT_TRY(Open(), "opening file: ");\n'
        'DUCT_TRY_ASSIGN(auto value, Read(), "reading value:");\n',
    )
    violations = check_error_policy.check_root(tmp_path)
    assert len(violations) == 2
    assert all("context" in violation.message for violation in violations)


def _copy_propagation_after(prefix: str) -> str:
    return (
        f"{prefix}\n"
        "if (child.IsErr()) {\n"
        "    return Result<Resource>::Err(child.GetError());\n"
        "}\n"
    )


def test_digit_separator_does_not_hide_copy_propagation(tmp_path: Path) -> None:
    check_error_policy = load_module()
    write_source(tmp_path, "engine/plain.cpp", _copy_propagation_after("int count = 1000;"))
    write_source(
        tmp_path, "engine/separated.cpp", _copy_propagation_after("int count = 1'000;")
    )
    write_source(
        tmp_path, "engine/hex.cpp", _copy_propagation_after("auto mask = 0xFFFF'FFFFULL;")
    )

    violations = {
        violation.path.as_posix(): violation
        for violation in check_error_policy.check_root(tmp_path)
    }

    assert set(violations) == {"engine/plain.cpp", "engine/separated.cpp", "engine/hex.cpp"}
    assert {violation.line for violation in violations.values()} == {3}
    assert all("TakeError" in violation.message for violation in violations.values())


def test_char_literals_strings_and_raw_strings_stay_ignored(tmp_path: Path) -> None:
    check_error_policy = load_module()
    write_source(
        tmp_path,
        "engine/resource/loader.cpp",
        "char letter = 'x';\n"
        "char16_t wide = u'y';\n"
        "char8_t utf = u8'z';\n"
        "char escaped = '\\'';\n"
        'const char* text = "return Err(child.GetError())";\n'
        'const char* raw = R"(aaa "return Err(child.GetError());" bbb)";\n'
        "auto size = sizeof 'A';\n",
    )

    assert check_error_policy.check_root(tmp_path) == []


def test_copy_propagation_after_literals_is_still_found(tmp_path: Path) -> None:
    check_error_policy = load_module()
    write_source(
        tmp_path,
        "engine/resource/loader.cpp",
        "char letter = 'x';\n"
        'const char* raw = R"(ignore GetError() here "quoted")";\n'
        "return Result<Resource>::Err(child.GetError());\n",
    )

    violations = check_error_policy.check_root(tmp_path)

    assert len(violations) == 1
    assert violations[0].line == 3
    assert "TakeError" in violations[0].message
