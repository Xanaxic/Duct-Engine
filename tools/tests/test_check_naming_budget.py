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


def test_rejects_types_and_functions_over_word_budget() -> None:
    source = """
namespace duct::presentation {
struct BackendResourceRetirementTicketRegistry {};
auto ServiceSupplementalRetirementsAtSafePoint() -> Result<void>;
}
"""
    result = violations_for(source)
    assert ("type-words", "BackendResourceRetirementTicketRegistry") in result
    assert ("function-words", "ServiceSupplementalRetirementsAtSafePoint") in result


def test_rejects_condition_clauses_in_names() -> None:
    source = """
namespace duct::gpu {
auto IssueAlreadyCompletedToken() -> Token;
auto RecordIfDeviceRemoved() -> void;
auto MaximizeOrRestoreCustomWindowChrome() -> void;
auto ApplyResizeForIdleOrSynchronousWork() -> void;
}
"""
    result = violations_for(source)
    assert "Already" in result[("clause", "IssueAlreadyCompletedToken")]
    assert "'If'" in result[("clause", "RecordIfDeviceRemoved")]
    assert "after 'Or'" in result[("clause", "MaximizeOrRestoreCustomWindowChrome")]
    assert result[("clause", "ApplyResizeForIdleOrSynchronousWork")] == "more than one connector word"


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


def test_rejects_suffixes_outside_the_dictionary() -> None:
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
