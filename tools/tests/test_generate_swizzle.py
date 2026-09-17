import shutil
import subprocess
import sys
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parents[2]
GENERATOR = REPO_ROOT / "tools" / "generate_swizzle.py"
SWIZZLE_DIMS = (2, 3, 4)


def committed_path(in_dim):
    return REPO_ROOT / "tools" / f"swizzle_float{in_dim}_gen.inl"


def normalized_text(path):
    return path.read_text(encoding="utf-8").replace("\r\n", "\n")


def copy_generator_into(tmp_path):
    tools_dir = tmp_path / "tools"
    tools_dir.mkdir()
    script = tools_dir / "generate_swizzle.py"
    shutil.copyfile(GENERATOR, script)
    for in_dim in SWIZZLE_DIMS:
        shutil.copyfile(committed_path(in_dim), tools_dir / committed_path(in_dim).name)
    return script


def run_generator(script, *args):
    return subprocess.run(
        [sys.executable, str(script), *args],
        cwd=script.parent.parent,
        check=False,
        capture_output=True,
        text=True,
    )


def test_generated_swizzle_output_matches_committed_files(tmp_path):
    script = copy_generator_into(tmp_path)

    result = run_generator(script)

    assert result.returncode == 0, result.stderr
    for in_dim in SWIZZLE_DIMS:
        generated = script.parent / committed_path(in_dim).name
        assert generated.is_file()
        assert normalized_text(generated) == normalized_text(committed_path(in_dim))


def test_check_flag_accepts_committed_output_and_rejects_tampered_copy(tmp_path):
    script = copy_generator_into(tmp_path)

    clean = run_generator(script, "--check")
    assert clean.returncode == 0, clean.stdout + clean.stderr

    tampered = script.parent / "swizzle_float3_gen.inl"
    lines = tampered.read_text(encoding="utf-8").splitlines()
    lines[1] = "// tampered line"
    tampered.write_text("\n".join(lines) + "\n", encoding="utf-8")

    dirty = run_generator(script, "--check")
    assert dirty.returncode != 0
    assert "swizzle_float3_gen.inl:2" in dirty.stdout
