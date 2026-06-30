#!/usr/bin/env python3
"""Validate GLSL shader sources against committed SPIR-V binaries."""

import argparse
import difflib
import shutil
import subprocess
import sys
from pathlib import Path
from typing import Iterable


STAGE_SUFFIXES = (
    (".vert.glsl", "vert"),
    (".frag.glsl", "frag"),
    (".comp.glsl", "comp"),
    (".geom.glsl", "geom"),
    (".tesc.glsl", "tesc"),
    (".tese.glsl", "tese"),
    (".task.glsl", "task"),
    (".mesh.glsl", "mesh"),
    (".rgen.glsl", "rgen"),
    (".rchit.glsl", "rchit"),
    (".rmiss.glsl", "rmiss"),
)

PACKAGE_MANIFEST = "shader_packages.ductshader"
PACKAGE_STAGES = {
    "vertex",
    "fragment",
    "compute",
    "raygen",
    "miss",
    "closesthit",
    "anyhit",
    "intersection",
    "callable",
}
PACKAGE_FORMATS = {"spirv", "dxil"}
RESOURCE_TYPES = {"uniform", "combined_image_sampler"}
STAGE_MASKS = {"vertex", "fragment", "compute"}


def ResolveTool(explicit_path: str | None, fallback_name: str) -> str | None:
    if explicit_path:
        explicit = Path(explicit_path)
        if explicit.is_file():
            return str(explicit)
        resolved = shutil.which(explicit_path)
        if resolved:
            return resolved
        return None

    return shutil.which(fallback_name)


def GetStage(source: Path) -> str | None:
    name = source.name
    for suffix, stage in STAGE_SUFFIXES:
        if name.endswith(suffix):
            return stage
    return None


def DiscoverShaderSources(shader_root: Path) -> list[Path]:
    return sorted(path for path in shader_root.rglob("*.glsl") if path.is_file())


def RunCommand(command: list[str], cwd: Path | None = None) -> subprocess.CompletedProcess[str]:
    return subprocess.run(
        command,
        cwd=str(cwd) if cwd else None,
        text=True,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        check=False,
    )


def FormatCommand(command: Iterable[str]) -> str:
    return " ".join(f'"{part}"' if " " in part else part for part in command)


def AppendCommandFailure(issues: list[str], label: str, command: list[str],
                         result: subprocess.CompletedProcess[str]) -> None:
    message = [
        f"{label} failed with exit code {result.returncode}",
        f"command: {FormatCommand(command)}",
    ]
    if result.stdout.strip():
        message.append("stdout:")
        message.append(result.stdout.rstrip())
    if result.stderr.strip():
        message.append("stderr:")
        message.append(result.stderr.rstrip())
    issues.append("\n".join(message))


def CompileShader(source: Path, stage: str, output_spv: Path, glslang: str,
                  issues: list[str]) -> bool:
    output_spv.parent.mkdir(parents=True, exist_ok=True)
    command = [glslang, "-V", "-S", stage, str(source), "-o", str(output_spv)]
    result = RunCommand(command, cwd=source.parent)
    if result.returncode != 0:
        AppendCommandFailure(issues, f"compile {source}", command, result)
        return False
    return True


def ValidateSpirv(spv_path: Path, spirv_val: str, issues: list[str]) -> bool:
    command = [spirv_val, str(spv_path)]
    result = RunCommand(command)
    if result.returncode != 0:
        AppendCommandFailure(issues, f"validate {spv_path}", command, result)
        return False
    return True


def Disassemble(spv_path: Path, spirv_dis: str, issues: list[str]) -> str | None:
    command = [spirv_dis, "--no-header", "--no-color", str(spv_path)]
    result = RunCommand(command)
    if result.returncode != 0:
        AppendCommandFailure(issues, f"disassemble {spv_path}", command, result)
        return None
    return NormalizeDisassembly(result.stdout)


def NormalizeDisassembly(disassembly: str) -> str:
    return "\n".join(line.rstrip() for line in disassembly.splitlines()).strip() + "\n"


def AppendDisassemblyDiff(issues: list[str], source: Path, committed_spv: Path,
                          compiled_spv: Path, committed_disasm: str,
                          compiled_disasm: str) -> None:
    diff = list(
        difflib.unified_diff(
            committed_disasm.splitlines(),
            compiled_disasm.splitlines(),
            fromfile=str(committed_spv),
            tofile=str(compiled_spv),
            lineterm="",
            n=3,
        ))
    max_lines = 120
    shown = diff[:max_lines]
    if len(diff) > max_lines:
        shown.append(f"... diff truncated after {max_lines} lines ...")

    issues.append(
        "\n".join([
            f"committed SPIR-V is out of date for {source}",
            "regenerate the committed .spv from the GLSL source with the project shader toolchain",
            *shown,
        ]))


def ValidateShader(source: Path, root: Path, build_dir: Path, glslang: str, spirv_val: str,
                   spirv_dis: str, issues: list[str]) -> None:
    stage = GetStage(source)
    if stage is None:
        issues.append(
            f"shader source has no recognized stage suffix: {source}\n"
            "expected names like *.vert.glsl, *.frag.glsl, or *.comp.glsl")
        return

    relative = source.relative_to(root)
    compiled_spv = (build_dir / "compiled" / relative).with_suffix(".spv")
    committed_spv = source.with_suffix(".spv")

    if not committed_spv.is_file():
        issues.append(f"missing committed SPIR-V for {source}: expected {committed_spv}")
        return

    compiled_ok = CompileShader(source, stage, compiled_spv, glslang, issues)
    committed_ok = ValidateSpirv(committed_spv, spirv_val, issues)

    if compiled_ok:
        ValidateSpirv(compiled_spv, spirv_val, issues)

    if not compiled_ok or not committed_ok:
        return

    committed_disasm = Disassemble(committed_spv, spirv_dis, issues)
    compiled_disasm = Disassemble(compiled_spv, spirv_dis, issues)
    if committed_disasm is None or compiled_disasm is None:
        return

    if committed_disasm != compiled_disasm:
        AppendDisassemblyDiff(issues, source, committed_spv, compiled_spv, committed_disasm,
                              compiled_disasm)


def ValidateShaderPackageManifest(shader_root: Path, issues: list[str]) -> None:
    manifest = shader_root / PACKAGE_MANIFEST
    if not manifest.is_file():
        issues.append(f"missing shader package manifest: {manifest}")
        return

    packages: set[tuple[str, str, str]] = set()
    version_seen = False
    for line_number, raw_line in enumerate(manifest.read_text(encoding="utf-8").splitlines(),
                                           start=1):
        line = raw_line.strip()
        if not line or line.startswith("#"):
            continue
        parts = line.split("|")
        row = parts[0]
        if row == "version":
            if parts != ["version", "1"]:
                issues.append(f"{manifest}:{line_number}: unsupported manifest version row")
            version_seen = True
            continue
        if row == "package":
            if len(parts) != 10:
                issues.append(f"{manifest}:{line_number}: package row must have 10 fields")
                continue
            (_, package_id, variant, major, minor, stage, entry, bytecode_format, artifact,
             compiler_version) = parts
            if not package_id or not variant or not entry:
                issues.append(f"{manifest}:{line_number}: package id/variant/entry must be set")
            if not compiler_version:
                issues.append(f"{manifest}:{line_number}: package compiler version must be set")
            if not major.isdecimal() or not minor.isdecimal():
                issues.append(f"{manifest}:{line_number}: package version must be numeric")
            if stage not in PACKAGE_STAGES:
                issues.append(f"{manifest}:{line_number}: unsupported package stage: {stage}")
            if bytecode_format not in PACKAGE_FORMATS:
                issues.append(
                    f"{manifest}:{line_number}: unsupported bytecode format: {bytecode_format}")
            artifact_path = shader_root / artifact
            if not artifact_path.is_file():
                issues.append(f"{manifest}:{line_number}: missing package artifact: {artifact_path}")
            elif bytecode_format == "spirv" and artifact_path.suffix != ".spv":
                issues.append(f"{manifest}:{line_number}: SPIR-V package artifact must be .spv")
            elif bytecode_format == "dxil" and artifact_path.suffix != ".dxil":
                issues.append(f"{manifest}:{line_number}: DXIL package artifact must be .dxil")
            packages.add((package_id, variant, stage))
            continue
        if row == "resource":
            if len(parts) != 9:
                issues.append(f"{manifest}:{line_number}: resource row must have 9 fields")
                continue
            _, package_id, variant, stage, group, name, slot, resource_type, stages = parts
            if (package_id, variant, stage) not in packages:
                issues.append(
                    f"{manifest}:{line_number}: resource references missing package stage")
            if not group or not name:
                issues.append(f"{manifest}:{line_number}: resource group/name must be set")
            if not slot.isdecimal():
                issues.append(f"{manifest}:{line_number}: resource slot must be numeric")
            if resource_type not in RESOURCE_TYPES:
                issues.append(
                    f"{manifest}:{line_number}: unsupported resource type: {resource_type}")
            for stage_mask in stages.split("+"):
                if stage_mask not in STAGE_MASKS:
                    issues.append(
                        f"{manifest}:{line_number}: unsupported resource stage mask: {stage_mask}")
            continue
        if row == "push":
            if len(parts) != 8:
                issues.append(f"{manifest}:{line_number}: push row must have 8 fields")
                continue
            _, package_id, variant, stage, name, stages, offset, size = parts
            if (package_id, variant, stage) not in packages:
                issues.append(f"{manifest}:{line_number}: push references missing package stage")
            if not name:
                issues.append(f"{manifest}:{line_number}: push name must be set")
            if not offset.isdecimal() or not size.isdecimal():
                issues.append(f"{manifest}:{line_number}: push offset/size must be numeric")
            for stage_mask in stages.split("+"):
                if stage_mask not in STAGE_MASKS:
                    issues.append(
                        f"{manifest}:{line_number}: unsupported push stage mask: {stage_mask}")
            continue
        if row == "vertex":
            if len(parts) != 9:
                issues.append(f"{manifest}:{line_number}: vertex row must have 9 fields")
                continue
            _, package_id, variant, stage, semantic, location, _fmt, offset, stride = parts
            if (package_id, variant, stage) not in packages:
                issues.append(
                    f"{manifest}:{line_number}: vertex references missing package stage")
            if not semantic:
                issues.append(f"{manifest}:{line_number}: vertex semantic must be set")
            if not location.isdecimal() or not offset.isdecimal() or not stride.isdecimal():
                issues.append(f"{manifest}:{line_number}: vertex location/offset/stride must be numeric")
            continue
        issues.append(f"{manifest}:{line_number}: unknown manifest row type: {row}")

    if not version_seen:
        issues.append(f"{manifest}: missing version row")


def main() -> int:
    parser = argparse.ArgumentParser(description="Validate Duct Engine GLSL/SPIR-V shaders")
    parser.add_argument("--root", default=None, help="Project root directory")
    parser.add_argument("--build-dir", default=None, help="Directory for generated validation files")
    parser.add_argument("--glslang", default=None, help="Path to glslangValidator")
    parser.add_argument("--spirv-val", default=None, help="Path to spirv-val")
    parser.add_argument("--spirv-dis", default=None, help="Path to spirv-dis")
    args = parser.parse_args()

    root = Path(args.root).resolve() if args.root else Path(__file__).resolve().parent.parent
    shader_root = root / "shaders"
    build_dir = (Path(args.build_dir).resolve()
                 if args.build_dir else root / "build" / "shader-validation")

    glslang = ResolveTool(args.glslang, "glslangValidator")
    spirv_val = ResolveTool(args.spirv_val, "spirv-val")
    spirv_dis = ResolveTool(args.spirv_dis, "spirv-dis")

    missing_tools = [
        name for name, value in (("glslangValidator", glslang), ("spirv-val", spirv_val),
                                 ("spirv-dis", spirv_dis)) if value is None
    ]
    if missing_tools:
        print("Missing shader validation tool(s): " + ", ".join(missing_tools), file=sys.stderr)
        print("Install Vulkan SDK or the platform packages that provide glslang/SPIR-V tools.",
              file=sys.stderr)
        return 2

    if not shader_root.is_dir():
        print(f"Shader root not found: {shader_root}", file=sys.stderr)
        return 2

    sources = DiscoverShaderSources(shader_root)
    if not sources:
        print(f"No GLSL shader sources found under {shader_root}", file=sys.stderr)
        return 2

    print(f"Validating {len(sources)} shader source(s)")
    print(f"glslangValidator: {glslang}")
    print(f"spirv-val: {spirv_val}")
    print(f"spirv-dis: {spirv_dis}")

    issues: list[str] = []
    for source in sources:
        ValidateShader(source, root, build_dir, glslang, spirv_val, spirv_dis, issues)
    ValidateShaderPackageManifest(shader_root, issues)

    if issues:
        print()
        print(f"Shader validation failed with {len(issues)} issue(s):", file=sys.stderr)
        for index, issue in enumerate(issues, start=1):
            print(file=sys.stderr)
            print(f"[{index}] {issue}", file=sys.stderr)
        return 1

    print("Shader validation passed.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
