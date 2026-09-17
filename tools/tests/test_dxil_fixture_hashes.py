import hashlib
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parents[2]
FIXTURE_DIR = REPO_ROOT / "tests" / "data" / "d3d12"


def test_committed_dxil_fixtures_match_their_sha256_sidecars():
    hash_files = sorted(FIXTURE_DIR.glob("*.dxil.sha256"))
    assert hash_files, "expected committed DXIL fixture hash sidecars"

    for hash_path in hash_files:
        dxil_path = hash_path.with_suffix("")
        assert dxil_path.is_file(), f"{hash_path.name} points at missing {dxil_path.name}"

        expected = hash_path.read_text(encoding="ascii").strip().lower()
        assert len(expected) == 64 and all(c in "0123456789abcdef" for c in expected), hash_path

        actual = hashlib.sha256(dxil_path.read_bytes()).hexdigest()
        assert actual == expected, f"{dxil_path.name}: expected {expected}, got {actual}"


def test_every_committed_dxil_fixture_has_a_sha256_sidecar():
    dxil_files = sorted(FIXTURE_DIR.glob("*.dxil"))
    assert dxil_files, "expected committed DXIL fixtures"

    for dxil_path in dxil_files:
        assert dxil_path.with_name(dxil_path.name + ".sha256").is_file()
