import importlib.util
import sys
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parents[2]
MODULE_PATH = REPO_ROOT / "tools" / "check_naming_budget.py"


def load_module():
    spec = importlib.util.spec_from_file_location("check_naming_budget", MODULE_PATH)
    module = importlib.util.module_from_spec(spec)
    assert spec.loader is not None
    sys.modules[spec.name] = module
    spec.loader.exec_module(module)
    return module


def violations_for(source: str, path: str = "engine/sample/sample.h"):
    module = load_module()
    return {(v.category, v.identifier): v.detail for v in module.file_violations(path, source)}


def test_splits_words_with_acronyms_and_digits() -> None:
    module = load_module()
    assert module.split_words("RHIDevice") == ["RHI", "Device"]
    assert module.split_words("D3D12PresentationOwner") == ["D3D12", "Presentation", "Owner"]
    assert module.split_words("Vec3Storage") == ["Vec3", "Storage"]
    assert module.split_words("GpuRetirementToken") == ["Gpu", "Retirement", "Token"]


def test_splits_lowercase_leading_segments() -> None:
    module = load_module()
    assert module.split_words("buttonWidth") == ["button", "Width"]
    assert module.split_words("kPmChromeHeight") == ["k", "Pm", "Chrome", "Height"]


def test_accepts_names_within_budget() -> None:
    source = """
namespace duct::presentation {
struct TargetHandle {};
enum class RetirementKind { Idle, Pending };
auto SubmitTarget(TargetHandle handle) -> Result<void>;
auto AccessMaskForLayout(int layout) -> int;
auto DebugNameOrEmpty() -> const char*;
void ReleaseIfOwned();
void WaitForLastSubmittedProgress();
} // namespace duct::presentation
"""
    assert violations_for(source) == {}


def test_reports_types_and_functions_over_word_budget() -> None:
    source = """
namespace duct::presentation {
struct BackendResourceRetirementTicketRegistry {};
auto ServiceSupplementalRetirementsAtSafePoint() -> Result<void>;
}
"""
    result = violations_for(source)
    assert ("type-words", "BackendResourceRetirementTicketRegistry") in result
    assert ("function-words", "ServiceSupplementalRetirementsAtSafePoint") in result
    assert "words, budget" in result[("type-words", "BackendResourceRetirementTicketRegistry")]
    assert "words, budget" in result[("function-words", "ServiceSupplementalRetirementsAtSafePoint")]


def test_reports_condition_clauses_as_review_candidates() -> None:
    source = """
namespace duct::gpu {
auto IssueAlreadyCompletedToken() -> Token;
auto RecordIfDeviceRemoved() -> void;
auto MaximizeOrRestoreCustomWindowChrome() -> void;
auto ApplyResizeForIdleOrSynchronousWork() -> void;
}
"""
    result = violations_for(source)
    already = result[("clause", "IssueAlreadyCompletedToken")]
    if_detail = result[("clause", "RecordIfDeviceRemoved")]
    or_detail = result[("clause", "MaximizeOrRestoreCustomWindowChrome")]
    connectors = result[("clause", "ApplyResizeForIdleOrSynchronousWork")]
    assert "Already" in already
    assert "'If'" in if_detail
    assert "after 'Or'" in or_detail
    assert "more than one connector word" in connectors
    for detail in (already, if_detail, or_detail, connectors):
        lowered = detail.lower()
        assert "banned" not in lowered
        assert "rejected" not in lowered
        assert "dictionary" not in lowered
        assert "comment" not in lowered
        assert "enum" not in lowered
        assert "duty check" in lowered


def test_rejects_type_names_that_start_with_their_namespace() -> None:
    source = """
namespace duct::editor {
struct EditorLaunchDesc {};
namespace project_manager {
struct ProjectManagerActionLayout {};
struct ActionLayout {};
}
}
"""
    result = violations_for(source)
    assert ("namespace-echo", "EditorLaunchDesc") in result
    assert ("namespace-echo", "ProjectManagerActionLayout") in result
    assert ("namespace-echo", "ActionLayout") not in result


def test_backend_namespaces_may_prefix_their_implementation_types() -> None:
    source = """
namespace duct::vulkan {
struct VulkanDescriptorBinder {};
}
namespace duct::d3d12 {
class D3D12PresentationOwner {};
}
"""
    assert violations_for(source) == {}


def test_functions_are_not_checked_for_namespace_echo() -> None:
    source = """
namespace duct::editor {
auto RunEditor() -> int;
}
"""
    assert violations_for(source) == {}


def test_reports_suffixes_for_duty_review() -> None:
    source = """
namespace duct::scene {
struct NodeInfo {};
struct UploadResult {};
class ResidencyManager {};
struct Result {};
}
"""
    result = violations_for(source)
    assert ("suffix", "NodeInfo") in result
    assert ("suffix", "UploadResult") in result
    assert ("suffix", "ResidencyManager") in result
    assert ("suffix", "Result") not in result
    for identifier in ("NodeInfo", "UploadResult", "ResidencyManager"):
        detail = result[("suffix", identifier)].lower()
        assert "duty check" in detail
        assert "banned" not in detail
        assert "rejected" not in detail
        assert "dictionary" not in detail
        assert "replace" not in detail


def test_clause_and_suffix_details_do_not_adjudicate_as_errors() -> None:
    source = """
namespace duct::gpu {
struct UploadResult {};
class ResidencyManager {};
auto IssueAlreadyCompletedToken() -> Token;
auto RecordIfDeviceRemoved() -> void;
}
"""
    result = violations_for(source)
    details = [
        result[("suffix", "UploadResult")],
        result[("suffix", "ResidencyManager")],
        result[("clause", "IssueAlreadyCompletedToken")],
        result[("clause", "RecordIfDeviceRemoved")],
    ]
    for detail in details:
        lowered = detail.lower()
        assert "duty check" in lowered
        assert "banned" not in lowered
        assert "rejected" not in lowered
        assert "dictionary" not in lowered
        assert "belongs in a comment" not in lowered
        assert "enum parameter" not in lowered
        assert "always replace" not in lowered


def test_external_identifiers_are_ignored() -> None:
    source = """
namespace duct::vulkan {
using VkPresentationRetirementServiceModeSelection = int;
struct ImGuiHoveredFlagsAllowWhenBlockedByActiveItemProbe {};
}
"""
    assert violations_for(source) == {}


def test_comments_and_literals_do_not_produce_declarations() -> None:
    source = """
namespace duct::core {
// struct CommentedOutVeryLongTypeNameThatShouldBeIgnoredEntirely {};
const char* kText = "class LiteralVeryLongTypeNameThatShouldBeIgnoredEntirely";
}
"""
    assert violations_for(source) == {}


def test_baseline_roundtrip_and_ratchet(tmp_path: Path) -> None:
    module = load_module()
    root = tmp_path
    header = root / "engine" / "presentation" / "target.h"
    header.parent.mkdir(parents=True)
    header.write_text(
        "namespace duct::presentation {\nstruct PresentationTargetRetirementTicketRegistry {};\n}\n",
        encoding="utf-8",
    )
    baseline = root / "tools" / "naming_budget_baseline.txt"
    baseline.parent.mkdir()

    current = module.dedupe(module.collect(root, None))
    module.write_baseline(baseline, current)
    assert module.load_baseline(baseline) == set(current)

    header.write_text(
        "namespace duct::presentation {\nstruct RetirementTicketRegistry {};\n}\n", encoding="utf-8"
    )
    after = module.dedupe(module.collect(root, None))
    assert after == {}
    assert module.load_baseline(baseline) - set(after) == set(current)


def write_engine_header(root: Path, source: str) -> Path:
    header = root / "engine" / "sample" / "sample.h"
    header.parent.mkdir(parents=True, exist_ok=True)
    header.write_text(source, encoding="utf-8")
    return header


def invoke_main(module, monkeypatch, argv: list[str]) -> int:
    monkeypatch.setattr(sys, "argv", ["check_naming_budget.py", *argv])
    try:
        return module.main()
    except SystemExit as exc:
        code = exc.code
        if code is None:
            return 0
        return int(code)


def long_type_names(count: int) -> list[str]:
    names = []
    for index in range(count):
        suffix = chr(ord("A") + index) * 3
        names.append(f"LongNameBudgetProbe{suffix}")
    return names


def mixed_candidate_source(long_count: int = 12) -> str:
    lines = ["namespace duct::editor {"]
    for name in long_type_names(long_count):
        lines.append(f"struct {name} {{}};")
    lines.append("struct NodeInfo {};")
    lines.append("struct EditorLaunchDesc {};")
    lines.append("auto IssueAlreadyCompletedToken() -> int;")
    lines.append("}")
    return "\n".join(lines) + "\n"


def test_advisory_returns_zero_when_candidates_exist(tmp_path: Path, monkeypatch, capsys) -> None:
    module = load_module()
    write_engine_header(tmp_path, mixed_candidate_source(1))

    code = invoke_main(module, monkeypatch, ["--root", str(tmp_path), "--advisory"])
    output = capsys.readouterr().out

    assert code == 0
    assert output.startswith("naming candidates:")
    assert "total=" in output


def test_advisory_summary_counts_and_caps_samples(tmp_path: Path, monkeypatch, capsys) -> None:
    module = load_module()
    write_engine_header(tmp_path, mixed_candidate_source(12))

    code = invoke_main(module, monkeypatch, ["--root", str(tmp_path), "--advisory"])
    output = capsys.readouterr().out
    lines = output.splitlines()
    samples = [line for line in lines[1:] if line.startswith("  ")]

    assert code == 0
    summary = lines[0]
    assert "total=15" in summary
    assert "type-words=12" in summary
    assert "suffix=1" in summary
    assert "namespace-echo=1" in summary
    assert "clause=1" in summary
    assert len(samples) == module.ADVISORY_SAMPLE_LIMIT
    assert all(":" in line and "[" in line for line in samples)


def test_advisory_succeeds_with_no_candidates(tmp_path: Path, monkeypatch, capsys) -> None:
    module = load_module()
    write_engine_header(
        tmp_path,
        "namespace duct::core {\nstruct TargetHandle {};\n}\n",
    )

    code = invoke_main(module, monkeypatch, ["--root", str(tmp_path), "--advisory"])
    output = capsys.readouterr().out

    assert code == 0
    assert "total=0" in output.splitlines()[0]
    assert not any(line.startswith("  ") for line in output.splitlines()[1:])


def test_advisory_ignores_stale_and_new_baseline_without_writing(
    tmp_path: Path, monkeypatch, capsys
) -> None:
    module = load_module()
    write_engine_header(tmp_path, mixed_candidate_source(1))
    tools_dir = tmp_path / "tools"
    tools_dir.mkdir()
    baseline = tools_dir / "naming_budget_baseline.txt"
    allowlist = tools_dir / "naming_budget_allowlist.txt"
    baseline_text = "# stale\nclause\tFakeName\tengine/missing.h:1\n"
    allowlist_text = "# keep\nAllowedName\n"
    baseline.write_text(baseline_text, encoding="utf-8")
    allowlist.write_text(allowlist_text, encoding="utf-8")

    code = invoke_main(module, monkeypatch, ["--root", str(tmp_path), "--advisory"])
    capsys.readouterr()

    assert code == 0
    assert baseline.read_text(encoding="utf-8") == baseline_text
    assert allowlist.read_text(encoding="utf-8") == allowlist_text


def test_advisory_scan_exception_does_not_succeed(tmp_path: Path, monkeypatch) -> None:
    module = load_module()

    def boom(*_args, **_kwargs):
        raise OSError("scan failed")

    monkeypatch.setattr(module, "collect", boom)
    monkeypatch.setattr(sys, "argv", ["check_naming_budget.py", "--root", str(tmp_path), "--advisory"])
    try:
        code = module.main()
    except SystemExit as exc:
        code = 0 if exc.code is None else int(exc.code)
        assert code != 0
        return
    except OSError:
        return
    assert code != 0


def test_advisory_rejects_conflicting_mode_flags(monkeypatch) -> None:
    module = load_module()
    for extra in ("--report", "--write-baseline"):
        code = invoke_main(module, monkeypatch, ["--advisory", extra])
        assert code != 0, extra


def test_default_mode_still_fails_on_new_candidates(tmp_path: Path, monkeypatch, capsys) -> None:
    module = load_module()
    write_engine_header(tmp_path, mixed_candidate_source(1))

    code = invoke_main(module, monkeypatch, ["--root", str(tmp_path)])
    capsys.readouterr()

    assert code == 1
