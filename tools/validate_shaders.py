#!/usr/bin/env python3
"""Validate GLSL shader sources, committed bytecode artifacts, and the package manifest.

Checks cover three layers:
  - GLSL sources are recompiled and compared against the committed SPIR-V disassembly.
  - Committed DXIL artifacts are structural DXBC containers and match the manifest sha256.
  - Manifest reflection names match the shader source identifiers for every declared slot, and a
    manifest group name must map to a single declared descriptor set per stage source.

See shaders/README.md for the ShaderPackage contract.
"""

import argparse
import difflib
import hashlib
import re
import shutil
import struct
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
PACKAGE_FIELDS = 11
RESOURCE_TYPES = {"uniform", "combined_image_sampler", "storage_buffer", "read_only_storage_buffer", "storage_texture", "acceleration_structure"}
STAGE_MASKS = {"vertex", "fragment", "compute"}
SHA256_HEX_RE = re.compile(r"^[0-9a-fA-F]{64}$")

# DXBC/DXIL container header: fourCC, 16-byte digest, 16-bit version major/minor,
# totalSize, chunkCount, then chunkCount chunk offsets. Mirrors DxilContainerHeader in
# DirectXShaderCompiler include/dxc/DxilContainer/DxilContainer.h (HeaderFourCC, Hash,
# Version, ContainerSizeInBytes, PartCount, PartOffset[]).
DXBC_MAGIC = b"DXBC"
DXBC_HEADER_SIZE = 32

# Product passes that consume shader reflection names. Material texture slots 1-4 are
# pinned here so manifest drift fails the
# gate; every pinned name must also be declared by the GLSL source.
REQUIRED_SAMPLED_SLOT_NAMES = {
    ("scene_renderer.forward", "standard_pbr", "fragment"): {
        ("Material", 1): "albedoTexture",
        ("Material", 2): "normalTexture",
        ("Material", 3): "metallicRoughnessTexture",
        ("Material", 4): "emissiveTexture",
        ("Material", 5): "occlusionTexture",
    },
}

# Manifest reflection rows whose name intentionally does not match a GLSL identifier.
# Each entry is (package, variant, stage, group, slot) with the reason it is exempt.
SOURCE_MATCH_EXEMPTIONS = {
    # The ImGui renderer owns this reflection contract and reads group/name/slot from
    # the manifest (engine/ui/imgui_backend/imgui_rhi_renderer.cpp); the GLSL source
    # declares uTexture instead. Renaming requires an engine/ui change outside this
    # contract.
    ("ui.imgui", "default", "fragment", "UiTexture", 0): "ImGui renderer reflection contract",
    # The skybox fragment shader samples only the environment cubemap at slot 1 and
    # reads no frame data; the Frame and remaining Environment declarations mirror the
    # shared scene descriptor ABI so the pipeline layout stays complete.
    ("scene_renderer.skybox", "default", "fragment", "Frame", 0):
        "shared frame ABI is declared by the vertex stage",
    ("scene_renderer.skybox", "default", "fragment", "Environment", 0):
        "shared environment ABI is declared by the scene shader",
    ("scene_renderer.skybox", "default", "fragment", "Environment", 2):
        "shared environment ABI is declared by the scene shader",
    ("scene_renderer.skybox", "default", "fragment", "Environment", 3):
        "shared environment ABI is declared by the scene shader",
    ("scene_renderer.skybox", "default", "fragment", "Environment", 4):
        "shared environment ABI is declared by the scene shader",
}

# Push constant rows that are fixed by a consumer contract rather than the GLSL block
# name: the ImGui renderer validates the `Transform` push name directly.
SOURCE_MATCH_PUSH_EXEMPTIONS = {
    ("ui.imgui", "default", "vertex"): "ImGui renderer push constant contract",
}

GLSL_LAYOUT_BINDING_RE = re.compile(
    r"layout\s*\(\s*set\s*=\s*(\d+)\s*,\s*binding\s*=\s*(\d+)\s*\)\s*([^\n]*)")
GLSL_PUSH_BLOCK_RE = re.compile(r"layout\s*\(\s*push_constant\s*\)\s*uniform\s+([A-Za-z_]\w*)")
GLSL_DECLARATION_QUALIFIERS = {
    "uniform",
    "buffer",
    "readonly",
    "writeonly",
    "coherent",
    "volatile",
    "restrict",
}
GLSL_DECLARATION_TYPES_RE = re.compile(r"^(?:sampler|texture|image|subpassInput)")


def ReadSource(path: Path) -> str:
    text = path.read_text(encoding="utf-8")
    return re.sub(r'^\s*#include\s+"([^"\n]+)"\s*$',
                  lambda match: ReadSource(path.parent / match.group(1)),
                  text, flags=re.MULTILINE)


def ParseGlslDeclarations(source: Path) -> tuple[dict[tuple[int, int], set[str]], set[str]]:
    """Return (declared sampler/uniform names per (descriptor set, binding), push constant names)."""
    declared: dict[tuple[int, int], set[str]] = {}
    push_blocks: set[str] = set()
    text = ReadSource(source)
    for match in GLSL_LAYOUT_BINDING_RE.finditer(text):
        descriptor_set = int(match.group(1))
        binding = int(match.group(2))
        name = None
        for token in match.group(3).replace("{", " ").replace(";", " ").split():
            clean = token.strip(",()[]").split("[", 1)[0]
            if not clean or clean in GLSL_DECLARATION_QUALIFIERS:
                continue
            if GLSL_DECLARATION_TYPES_RE.match(clean):
                continue
            name = clean
            break
        if name is not None:
            declared.setdefault((descriptor_set, binding), set()).add(name)
    for match in GLSL_PUSH_BLOCK_RE.finditer(text):
        push_blocks.add(match.group(1))
    return declared, push_blocks


def ParseHlslDeclarations(source: Path) -> tuple[dict[tuple[int, int], set[str]], set[str]]:
    def Collect(path: Path, seen: set[Path]) -> str:
        path = path.resolve()
        if path in seen or not path.is_file():
            return ""
        seen.add(path)
        source = path.read_text(encoding="utf-8")
        included = re.findall(r'^\s*#\s*include\s+"([^"]+)"', source, re.MULTILINE)
        return source + "\n" + "\n".join(Collect(path.parent / item, seen) for item in included)

    text = Collect(source, set())
    # Preprocessor guards retain vk attributes for SPIR-V and register() for DXIL.
    text = re.sub(r"^\s*#.*$", "", text, flags=re.MULTILINE)
    declared: dict[tuple[int, int], set[str]] = {}
    pattern = (r"\[\[vk::binding\((\d+),\s*(\d+)\).*?\]\]\s*"
               r"(?:(?:RW)?StructuredBuffer|RWTexture\w*|Texture\w*|SamplerState|ConstantBuffer|RaytracingAccelerationStructure|cbuffer)(?:<[^>]+>)?\s+(\w+)")
    for match in re.finditer(pattern, text, flags=re.DOTALL):
        declared.setdefault((int(match[2]), int(match[1])), set()).add(match[3])
    push = set(re.findall(r"\[\[vk::push_constant\]\]\s*ConstantBuffer<\w+>\s+(\w+)", text))
    return declared, push


def CompileHlsl(source: Path, output: Path, dxc: str, spirv: bool, issues: list[str],
                requirement: str | None = None) -> bool:
    output.parent.mkdir(parents=True, exist_ok=True)
    profile = {"vert": "vs_6_0", "frag": "ps_6_0", "comp": "cs_6_0"}[source.name.split(".")[-2]]
    command = [dxc, "-T", requirement or profile, "-E", "main", "-HV", "2021", "-O3", "-WX"]
    if spirv:
        # The masked pass uses OpKill; the renderer does not enable helper demotion.
        target = ("vulkan1.2" if requirement or source.name == "scene_motion_dynamic_masked.frag.hlsl"
                  else "vulkan1.3")
        command += ["-spirv", f"-fspv-target-env={target}"]
        if requirement == "cs_6_5":
            command += ["-fspv-extension=SPV_KHR_ray_query"]
    command += [str(source), "-Fo", str(output)]
    result = RunCommand(command)
    if result.returncode != 0:
        AppendCommandFailure(issues, f"compile {source}", command, result)
        return False
    return True


def NormalizeDxilDisassembly(text: str) -> str:
    # Official Windows/Linux builds at the same DXC commit embed different llvm.ident strings.
    # Preserve every instruction, resource/entry-point record and all other metadata.
    identity = re.search(r"^!llvm\.ident = !\{!(\d+)\}$", text, flags=re.MULTILINE)
    if identity:
        text = re.sub(rf'^!{identity[1]} = !\{{!"[^"\n]*"\}}$',
                      f'!{identity[1]} = !{{!"<compiler-ident>"}}', text, flags=re.MULTILINE)
    text = re.sub(r"^; shader hash: [0-9a-f]+$", "; shader hash: <container-dependent>",
                  text, flags=re.MULTILINE)
    return NormalizeDisassembly(text)


def DisassembleDxil(artifact: Path, dxc: str, issues: list[str]) -> str | None:
    command = [dxc, "-dumpbin", str(artifact)]
    result = RunCommand(command)
    if result.returncode != 0:
        AppendCommandFailure(issues, f"disassemble {artifact}", command, result)
        return None
    return NormalizeDxilDisassembly(result.stdout)


def ValidateVolumeImageInterface(source: Path, extension: str, text: str,
                                 issues: list[str]) -> None:
    fixtures = {
        "volume_texture_write.comp.hlsl": (("volumeMip", "u0"),),
        "volume_texture_read.comp.hlsl": (("volumeSource", "t0"),),
        "volumetric_fog_inject.comp.hlsl": (("currentSource", "u11"),),
        "volumetric_fog_temporal.comp.hlsl": (
            ("currentSource", "t1"), ("previousSource", "t2"), ("temporalSource", "u3")),
        "volumetric_fog_integrate.comp.hlsl": (("temporalSource", "t1"), ("integratedFog", "u2")),
        "atmosphere_composite_froxel.comp.hlsl": (("integratedFog", "t5"),),
    }.get(source.name, ())
    if source.name.startswith("scene") and "_froxel.frag." in source.name:
        fixtures = (("integratedFog", "t8"),)
    if not fixtures:
        return
    if extension == ".spv":
        definitions = dict(re.findall(r"(%\S+)\s*=\s*(Op\w+[^\r\n]*)", text))
    for name, register in fixtures:
        binding = register[1:]
        storage = register.startswith("u")
        dx_kind = "UAV" if storage else "texture"
        if extension == ".spv":
            names = re.search(r'OpName\s+(%\S+)\s+"' + name + '"', text)
            image = []
            decorated = False
            if names:
                variable = names[1]
                decorated = all(re.search(r"OpDecorate\s+" + re.escape(variable) +
                                          r"\s+" + key + r"\s+" + value + r"\b", text)
                                for key, value in (("DescriptorSet", "0"), ("Binding", binding)))
                operands = definitions.get(variable, "").split()
                for op, index in (("OpVariable", 1), ("OpTypePointer", 2),
                                  ("OpTypeSampledImage", 1)):
                    if operands and operands[0] == op and len(operands) > index:
                        operands = definitions.get(operands[index], "").split()
                image = operands
            sampled, fmt = ("2", "Rgba16f") if storage else ("1", "Unknown")
            valid = (decorated and len(image) == 8 and image[0] == "OpTypeImage" and
                     image[2] == "3D" and image[4:6] == ["0", "0"] and
                     image[6:] == [sampled, fmt])
        else:
            valid = re.search(r"(?m)^;\s+" + name + r"\s+" + dx_kind +
                              r"\s+\S+\s+3d\s+\S+\s+" + register + r"\s+1\s*$", text)
        if not valid:
            issues.append(f"{source}: {extension} {name} must be a 3D {dx_kind} at "
                          f"set/space 0 slot {binding}")


def ValidateLightmapArrayInterface(compiled_root: Path, dxc: str, spirv_dis: str,
                                  issues: list[str]) -> None:
    for suffix in ("", "_froxel"):
        variants = compiled_root / "scene_renderer" / "forward" / "variants"
        if suffix:
            variants /= "froxel"
        stem = variants / (
            "scene_shadowed_local_reflections_lightmapped" + suffix)
        spv = stem.with_suffix(".frag.spv")
        disassembly = Disassemble(spv, spirv_dis, issues)
        if disassembly is not None:
            definitions = dict(re.findall(r"(%\S+)\s*=\s*(Op\w+[^\r\n]*)", disassembly))
            variable = re.search(r'OpName\s+(%\S+)\s+"lightmapAtlas"', disassembly)
            valid = variable is not None
            value = variable[1] if variable else ""
            for key, number in (("DescriptorSet", 0), ("Binding", 6)):
                valid = valid and bool(re.search(
                    rf"OpDecorate\s+{re.escape(value)}\s+{key}\s+{number}\b", disassembly))
            for opcode, operand in (("OpVariable", 1), ("OpTypePointer", 2),
                                    ("OpTypeSampledImage", 1)):
                fields = definitions.get(value, "").split()
                valid = valid and len(fields) > operand and fields[0] == opcode
                value = fields[operand] if valid else ""
            fields = definitions.get(value, "").split()
            if not (valid and len(fields) == 8 and fields[0] == "OpTypeImage"
                    and fields[2:] == ["2D", "0", "1", "0", "1", "Unknown"]):
                issues.append(f"{spv}: t6 must be one combined sampled 2D array texture")

        dxil = stem.with_suffix(".frag.dxil" if suffix else ".ps.dxil")
        disassembly = DisassembleDxil(dxil, dxc, issues)
        if disassembly is not None and not all(re.search(pattern, disassembly) for pattern in (
                r"(?m)^;\s+lightmapAtlas\s+texture\s+\S+\s+2darray\s+\S+\s+t6\s+1\s*$",
                r"(?m)^;\s+lightmapSampler\s+sampler\s+\S+\s+\S+\s+\S+\s+s6\s+1\s*$")):
            issues.append(f"{dxil}: space0 t6/s6 must be one Texture2DArray and one sampler")


def ValidateRayQueryInterface(source: Path, extension: str, text: str, issues: list[str]) -> None:
    if extension == ".spv":
        name = re.search(r'OpName\s+(%\S+)\s+"bakeTlas"', text)
        valid = bool(name and all(re.search(r"OpDecorate\s+" + re.escape(name[1]) + field, text)
                                  for field in (r"\s+DescriptorSet\s+0\b", r"\s+Binding\s+2\b")))
        valid = valid and all(marker in text for marker in (
            "OpCapability RayQueryKHR", "OpTypeAccelerationStructureKHR",
            "OpRayQueryInitializeKHR", "OpRayQueryProceedKHR", "OpRayQueryConfirmIntersectionKHR"))
    else:
        # DXIL disassembly's 'ras' dimension is the native RTAccelerationStructure SRV type.
        valid = bool(re.search(r'!\{!"cs", i32 6, i32 5\}', text) and re.search(
            r"(?m)^;\s+bakeTlas\s+texture\s+\S+\s+ras\s+\S+\s+t2\s+1\s*$", text))
        valid = valid and all(re.search(r"\bcall\b[^\n]+@dx\.op\." + name, text)
                              for name in ("rayQuery_TraceRayInline", "rayQuery_Proceed",
                                           "rayQuery_CommitNonOpaqueTriangleHit"))
    if not valid:
        issues.append(f"{source}: {extension} lacks the required inline RayQuery or TLAS binding")


def ValidateHlsl(source: Path, src_root: Path, compiled_root: Path, build_dir: Path,
                 dxc: str, spirv_val: str, spirv_dis: str, issues: list[str],
                 requirement: str | None = None) -> None:
    # A companion GLSL source owns SPIR-V when the shader has separate backend entrypoints.
    extensions = (".dxil",) if source.with_suffix(".glsl").is_file() else (".spv", ".dxil")
    relative = source.relative_to(src_root)
    for extension in extensions:
        committed = (compiled_root / relative).with_suffix(extension)
        compiled = (build_dir / "hlsl" / relative).with_suffix(extension)
        if not committed.is_file():
            issues.append(f"Missing committed HLSL artifact: {committed}")
            continue
        if not CompileHlsl(source, compiled, dxc, extension == ".spv", issues, requirement):
            continue
        if extension == ".spv":
            if not (ValidateSpirv(committed, spirv_val, issues) and ValidateSpirv(compiled, spirv_val, issues)):
                continue
            before = Disassemble(committed, spirv_dis, issues)
            after = Disassemble(compiled, spirv_dis, issues)
            if before is not None:
                ValidateVolumeImageInterface(source, extension, before, issues)
                if requirement == "cs_6_5":
                    ValidateRayQueryInterface(source, extension, before, issues)
            if before is not None and after is not None and before != after:
                AppendDisassemblyDiff(issues, source, committed, compiled, before, after)
        else:
            before = DisassembleDxil(committed, dxc, issues)
            after = DisassembleDxil(compiled, dxc, issues)
            if before is not None:
                ValidateVolumeImageInterface(source, extension, before, issues)
                if requirement == "cs_6_5":
                    ValidateRayQueryInterface(source, extension, before, issues)
            if before is not None and after is not None and before != after:
                issues.append(f"Committed HLSL DXIL is out of date for {source}")


def ValidateDxilContainer(artifact: Path, data: bytes) -> list[str]:
    """Validate the committed DXIL artifact is a structurally complete DXBC container."""
    issues: list[str] = []
    if len(data) < DXBC_HEADER_SIZE:
        issues.append(f"DXIL container is truncated: {artifact}")
        return issues
    if data[:4] != DXBC_MAGIC:
        issues.append(f"DXIL container is missing the DXBC magic: {artifact}")
        return issues
    major, minor, total_size, chunk_count = struct.unpack_from("<HHII", data, 20)
    if major != 1:
        issues.append(
            f"DXIL container has an unsupported major version {major}.{minor}: {artifact}")
    if total_size != len(data):
        issues.append(
            f"DXIL container length {len(data)} does not match its totalSize {total_size}: "
            f"{artifact}")
    if chunk_count == 0:
        issues.append(f"DXIL container declares no chunks: {artifact}")
    offsets_end = DXBC_HEADER_SIZE + 4 * chunk_count
    if chunk_count > 0 and offsets_end > len(data):
        issues.append(f"DXIL container chunk table is truncated: {artifact}")
        return issues
    part_ranges: list[tuple[int, int, int]] = []
    for index in range(chunk_count):
        offset = struct.unpack_from("<I", data, DXBC_HEADER_SIZE + 4 * index)[0]
        if offset < offsets_end:
            issues.append(
                f"DXIL container chunk {index} offset {offset} overlaps the header or "
                f"offset table: {artifact}")
            continue
        if offset + 8 > len(data):
            issues.append(
                f"DXIL container chunk {index} offset {offset} is out of bounds: {artifact}")
            continue
        part_size = struct.unpack_from("<I", data, offset + 4)[0]
        if part_size > len(data) - offset - 8:
            issues.append(
                f"DXIL container chunk {index} payload size {part_size} exceeds the file: "
                f"{artifact}")
            continue
        part_ranges.append((offset, offset + 8 + part_size, index))
    part_ranges.sort()
    for previous, current in zip(part_ranges, part_ranges[1:]):
        if current[0] < previous[1]:
            issues.append(
                f"DXIL container chunks {previous[2]} and {current[2]} overlap: {artifact}")
    return issues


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


def DiscoverGraphicsHlslSources(src_root: Path) -> list[Path]:
    scene = src_root / "scene_renderer"
    return sorted(
        set((src_root / "postprocess").rglob("tonemap_*bloom.frag.hlsl"))
        | set((scene / "motion").rglob("scene_motion_dynamic*.hlsl"))
        | set((scene / "sky").glob("physical_sky.*.hlsl"))
        | set((scene / "forward" / "variants" / "froxel").glob("scene*_froxel.frag.hlsl"))
    )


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
            "regenerate the committed .spv from the source with the project shader toolchain",
            *shown,
        ]))


def ValidateShader(source: Path, src_root: Path, compiled_root: Path, build_dir: Path,
                   glslang: str, spirv_val: str, spirv_dis: str, issues: list[str]) -> None:
    stage = GetStage(source)
    if stage is None:
        issues.append(
            f"shader source has no recognized stage suffix: {source}\n"
            "expected names like *.vert.glsl, *.frag.glsl, or *.comp.glsl")
        return

    relative = source.relative_to(src_root)
    compiled_spv = (build_dir / "glsl" / relative).with_suffix(".spv")
    committed_spv = (compiled_root / relative).with_suffix(".spv")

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

    ValidateVolumeImageInterface(source, ".spv", committed_disasm, issues)
    if committed_disasm != compiled_disasm:
        AppendDisassemblyDiff(issues, source, committed_spv, compiled_spv, committed_disasm,
                              compiled_disasm)


def ValidateArtifactHash(manifest: Path, line_number: int, artifact_path: Path,
                         declared_hash: str, issues: list[str]) -> None:
    if not SHA256_HEX_RE.match(declared_hash):
        issues.append(
            f"{manifest}:{line_number}: package artifact sha256 must be 64 hex characters")
        return
    actual_hash = hashlib.sha256(artifact_path.read_bytes()).hexdigest()
    if actual_hash != declared_hash.lower():
        issues.append(
            f"{manifest}:{line_number}: artifact sha256 mismatch for {artifact_path.name}: "
            f"manifest declares {declared_hash.lower()}, file hashes to {actual_hash}")


def ValidateReflectionNames(glsl_sources: dict[tuple[str, str, str], Path],
                            packages: set[tuple[str, str, str]],
                            resource_rows: list[tuple[int, str, str, str, str, str, int, str]],
                            push_rows: list[tuple[int, str, str, str, str]],
                            issues: list[str]) -> None:
    declarations: dict[tuple[str, str, str],
                       tuple[dict[tuple[int, int], set[str]], set[str]]] = {}

    def SourceDeclarations(key: tuple[str, str, str]) -> tuple[dict[tuple[int, int], set[str]],
                                                             set[str]]:
        if key not in declarations:
            source = glsl_sources.get(key)
            if source is None or not source.is_file():
                declarations[key] = ({}, set())
            else:
                declarations[key] = (ParseHlslDeclarations(source) if source.suffix == ".hlsl"
                                     else ParseGlslDeclarations(source))
        return declarations[key]

    def SourceLabel(key: tuple[str, str, str]) -> str:
        source = glsl_sources.get(key)
        if source is None:
            return "no SPIR-V package row"
        return str(source)

    rows_by_stage: dict[tuple[str, str, str], dict[tuple[str, int], tuple[str, str, int]]] = {}
    for line_number, package_id, variant, stage, group, name, slot, resource_type in resource_rows:
        rows_by_stage.setdefault((package_id, variant, stage), {})[(group, slot)] = (
            name, resource_type, line_number)

    for key, required in REQUIRED_SAMPLED_SLOT_NAMES.items():
        if key not in packages:
            continue
        rows = rows_by_stage.get(key, {})
        for (group, slot), expected_name in required.items():
            row = rows.get((group, slot))
            if row is None:
                issues.append(
                    f"{key[0]}/{key[1]}/{key[2]}: missing required {group} sampled slot {slot} "
                    f"named {expected_name}")
                continue
            name, resource_type, line_number = row
            if name != expected_name:
                issues.append(
                    f"{key[0]}/{key[1]}/{key[2]}:{line_number}: {group} slot {slot} must be named "
                    f"{expected_name}, found {name}")
            if resource_type != "combined_image_sampler":
                issues.append(
                    f"{key[0]}/{key[1]}/{key[2]}:{line_number}: {group} slot {slot} must be a "
                    "combined_image_sampler")

    group_sets: dict[tuple[str, str, str, str], tuple[set[int], int]] = {}
    for line_number, package_id, variant, stage, group, name, slot, _type in resource_rows:
        key = (package_id, variant, stage)
        declared_bindings, _push_blocks = SourceDeclarations(key)
        declared_names = {
            declared_name
            for (_set, binding), names in declared_bindings.items()
            if binding == slot
            for declared_name in names
        }
        if name in declared_names:
            declared_sets = {
                declared_set
                for (declared_set, binding), names in declared_bindings.items()
                if binding == slot and name in names
            }
            group_key = (package_id, variant, stage, group)
            previous = group_sets.get(group_key)
            if previous is None:
                group_sets[group_key] = (declared_sets, line_number)
            else:
                implied_sets, first_line = previous
                consistent = implied_sets & declared_sets
                if not consistent:
                    issues.append(
                        f"resource {group}|{name}|{slot} at line {line_number} declares descriptor "
                        f"set(s) {sorted(declared_sets)}, but {group} rows in {SourceLabel(key)} "
                        f"already use set(s) {sorted(implied_sets)} (first at line {first_line})")
                else:
                    group_sets[group_key] = (consistent, first_line)
            continue
        if (package_id, variant, stage, group, slot) in SOURCE_MATCH_EXEMPTIONS:
            continue
        if declared_names:
            issues.append(
                f"resource {group}|{name}|{slot} does not match the GLSL declaration at line "
                f"{line_number} (found {sorted(declared_names)} in {SourceLabel(key)})")
        else:
            issues.append(
                f"resource {group}|{name}|{slot} at line {line_number} has no declaration in "
                f"{SourceLabel(key)}")

    for line_number, package_id, variant, stage, name in push_rows:
        key = (package_id, variant, stage)
        _declared_bindings, push_blocks = SourceDeclarations(key)
        if name in push_blocks:
            continue
        if (package_id, variant, stage) in SOURCE_MATCH_PUSH_EXEMPTIONS:
            continue
        issues.append(
            f"push constant {name} at line {line_number} has no matching GLSL block in "
            f"{SourceLabel(key)}")


def ValidateShaderPackageManifest(package_root: Path, issues: list[str]) -> dict[Path, str]:
    manifest = package_root / PACKAGE_MANIFEST
    if not manifest.is_file():
        issues.append(f"missing shader package manifest: {manifest}")
        return {}
    src_root = package_root / "src"
    compiled_root = package_root / "compiled"

    packages: set[tuple[str, str, str]] = set()
    glsl_sources: dict[tuple[str, str, str], Path] = {}
    resource_rows: list[tuple[int, str, str, str, str, str, int, str]] = []
    push_rows: list[tuple[int, str, str, str, str]] = []
    manifest_version = ""
    requirements: dict[tuple[str, str, str], str] = {}
    tlas_stages: set[tuple[str, str, str]] = set()
    for line_number, raw_line in enumerate(manifest.read_text(encoding="utf-8").splitlines(),
                                           start=1):
        line = raw_line.strip()
        if not line or line.startswith("#"):
            continue
        parts = line.split("|")
        row = parts[0]
        if row == "version":
            if manifest_version or parts not in (["version", "2"], ["version", "3"]):
                issues.append(f"{manifest}:{line_number}: unsupported manifest version row")
            else:
                manifest_version = parts[1]
            continue
        if not manifest_version:
            issues.append(f"{manifest}:{line_number}: missing version row")
            continue
        if row == "require":
            if (manifest_version != "3" or len(parts) != 6 or
                    parts[3:] != ["compute", "cs_6_5", "inline_ray_query"]):
                issues.append(f"{manifest}:{line_number}: invalid inline ray query requirement")
                continue
            key = tuple(parts[1:4])
            if key not in packages or key in requirements:
                issues.append(f"{manifest}:{line_number}: invalid or duplicate requirement stage")
                continue
            requirements[key] = parts[4]
            continue
        if row == "package":
            if len(parts) != PACKAGE_FIELDS:
                issues.append(
                    f"{manifest}:{line_number}: package row must have {PACKAGE_FIELDS} fields")
                continue
            (_, package_id, variant, major, minor, stage, entry, bytecode_format, artifact,
             compiler_version, artifact_sha256) = parts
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
            artifact_path = package_root / artifact
            try:
                relative = artifact_path.relative_to(compiled_root)
            except ValueError:
                issues.append(f"{manifest}:{line_number}: expected artifact under compiled/: {artifact}")
                continue
            if not artifact_path.is_file():
                issues.append(f"{manifest}:{line_number}: missing package artifact: {artifact_path}")
            else:
                if bytecode_format == "spirv" and artifact_path.suffix != ".spv":
                    issues.append(f"{manifest}:{line_number}: SPIR-V package artifact must be .spv")
                elif bytecode_format == "dxil" and artifact_path.suffix != ".dxil":
                    issues.append(f"{manifest}:{line_number}: DXIL package artifact must be .dxil")
                ValidateArtifactHash(manifest, line_number, artifact_path, artifact_sha256, issues)
                if bytecode_format == "dxil":
                    for problem in ValidateDxilContainer(artifact_path,
                                                         artifact_path.read_bytes()):
                        issues.append(f"{manifest}:{line_number}: {problem}")
            if bytecode_format == "spirv":
                glsl_source = (src_root / relative).with_suffix(".glsl")
                hlsl_source = (src_root / relative).with_suffix(".hlsl")
                glsl_sources[(package_id, variant, stage)] = (
                    hlsl_source if not glsl_source.is_file() and hlsl_source.is_file()
                    else glsl_source
                )
            packages.add((package_id, variant, stage))
            continue
        if row == "resource":
            if len(parts) not in (9, 10):
                issues.append(f"{manifest}:{line_number}: resource row must have 9 or 10 fields")
                continue
            _, package_id, variant, stage, group, name, slot, resource_type, stages = parts[:9]
            if len(parts) == 10 and (not parts[9].isdecimal() or int(parts[9]) == 0):
                issues.append(f"{manifest}:{line_number}: resource count must be positive")
            if (package_id, variant, stage) not in packages:
                issues.append(
                    f"{manifest}:{line_number}: resource references missing package stage")
            if not group or not name:
                issues.append(f"{manifest}:{line_number}: resource group/name must be set")
            if not slot.isdecimal():
                issues.append(f"{manifest}:{line_number}: resource slot must be numeric")
                continue
            if resource_type not in RESOURCE_TYPES:
                issues.append(
                    f"{manifest}:{line_number}: unsupported resource type: {resource_type}")
            if resource_type == "acceleration_structure":
                if (manifest_version != "3" or (stage, stages) != ("compute", "compute") or
                        (len(parts) == 10 and parts[9] != "1")):
                    issues.append(f"{manifest}:{line_number}: acceleration_structure requires one Compute binding")
                tlas_stages.add((package_id, variant, stage))
            if resource_type == "storage_texture" and ((stage, stages) != ("compute", "compute")):
                issues.append(
                    f"{manifest}:{line_number}: storage_texture requires a compute shader and visibility")
            if (resource_type == "read_only_storage_buffer" and
                    (stage, stages) not in (("vertex", "vertex"), ("fragment", "fragment"),
                                            ("compute", "compute"))):
                issues.append(
                    f"{manifest}:{line_number}: read_only_storage_buffer requires single-stage visibility")
            for stage_mask in stages.split("+"):
                if stage_mask not in STAGE_MASKS:
                    issues.append(
                        f"{manifest}:{line_number}: unsupported resource stage mask: {stage_mask}")
            resource_rows.append(
                (line_number, package_id, variant, stage, group, name, int(slot), resource_type))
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
            push_rows.append((line_number, package_id, variant, stage, name))
            continue
        if row == "vertex":
            if len(parts) not in (9, 11):
                issues.append(f"{manifest}:{line_number}: vertex row must have 9 or 11 fields")
                continue
            _, package_id, variant, stage, semantic, location, _fmt, offset, stride = parts[:9]
            if len(parts) == 11 and (not parts[9].isdecimal() or
                                     parts[10] not in ("vertex", "instance")):
                issues.append(f"{manifest}:{line_number}: invalid vertex binding or step mode")
            if (package_id, variant, stage) not in packages:
                issues.append(
                    f"{manifest}:{line_number}: vertex references missing package stage")
            if not semantic:
                issues.append(f"{manifest}:{line_number}: vertex semantic must be set")
            if not location.isdecimal() or not offset.isdecimal() or not stride.isdecimal():
                issues.append(f"{manifest}:{line_number}: vertex location/offset/stride must be numeric")
            continue
        issues.append(f"{manifest}:{line_number}: unknown manifest row type: {row}")

    if not manifest_version:
        issues.append(f"{manifest}: missing version row")
    if tlas_stages != set(requirements):
        issues.append(f"{manifest}: inline_ray_query and acceleration_structure must be declared together")
    ValidateReflectionNames(glsl_sources, packages, resource_rows, push_rows, issues)

    profiles = {}
    for key, profile in requirements.items():
        source = glsl_sources.get(key)
        if source is None or source.suffix != ".hlsl":
            issues.append(f"{manifest}: required {profile} stage must have a SPIR-V HLSL source: {key}")
            continue
        profiles[source] = profile
    return profiles


def main() -> int:
    parser = argparse.ArgumentParser(description="Validate Duct Engine shader package artifacts")
    parser.add_argument("--root", default=None, help="Project root directory")
    parser.add_argument("--build-dir", default=None, help="Directory for generated validation files")
    parser.add_argument("--glslang", default=None, help="Path to glslangValidator")
    parser.add_argument("--spirv-val", default=None, help="Path to spirv-val")
    parser.add_argument("--spirv-dis", default=None, help="Path to spirv-dis")
    parser.add_argument("--dxc", default=None, help="Fixed vcpkg directx-dxc executable")
    args = parser.parse_args()

    root = Path(args.root).resolve() if args.root else Path(__file__).resolve().parent.parent
    package_root = root / "shaders"
    src_root = package_root / "src"
    compiled_root = package_root / "compiled"
    build_dir = (Path(args.build_dir).resolve()
                 if args.build_dir else root / "build" / "shader-validation")

    glslang = ResolveTool(args.glslang, "glslangValidator")
    spirv_val = ResolveTool(args.spirv_val, "spirv-val")
    spirv_dis = ResolveTool(args.spirv_dis, "spirv-dis")
    dxc = ResolveTool(args.dxc, "dxc")

    missing_tools = [
        name for name, value in (("glslangValidator", glslang), ("spirv-val", spirv_val),
                                 ("spirv-dis", spirv_dis), ("dxc", dxc)) if value is None
    ]
    if missing_tools:
        print("Missing shader validation tool(s): " + ", ".join(missing_tools), file=sys.stderr)
        print("Install Vulkan SDK or the platform packages that provide glslang/SPIR-V tools.",
              file=sys.stderr)
        return 2

    if not src_root.is_dir() or not compiled_root.is_dir():
        print(f"Shader source or compiled root not found under {package_root}", file=sys.stderr)
        return 2

    sources = DiscoverShaderSources(src_root)
    if not sources:
        print(f"No GLSL shader sources found under {src_root}", file=sys.stderr)
        return 2

    compute_sources = sorted(src_root.rglob("*.comp.hlsl"))
    graphics_hlsl = DiscoverGraphicsHlslSources(src_root)
    print(f"Validating {len(sources)} GLSL source(s), {len(compute_sources)} HLSL compute source(s), "
          f"and {len(graphics_hlsl)} HLSL graphics source(s)")
    print(f"glslangValidator: {glslang}")
    print(f"spirv-val: {spirv_val}")
    print(f"spirv-dis: {spirv_dis}")

    version = RunCommand([dxc, "--version"])
    if version.returncode != 0 or "d355aa83" not in version.stdout:
        print("Compute shaders require the baseline DXC commit d355aa83 (directx-dxc 2026-05-27).", file=sys.stderr)
        return 2
    print(f"DXC: {version.stdout.strip()}")
    issues: list[str] = []
    profiles = ValidateShaderPackageManifest(package_root, issues)
    ValidateLightmapArrayInterface(compiled_root, dxc, spirv_dis, issues)
    for source in sources:
        ValidateShader(source, src_root, compiled_root, build_dir, glslang, spirv_val, spirv_dis,
                       issues)
    for source in compute_sources + graphics_hlsl:
        ValidateHlsl(source, src_root, compiled_root, build_dir, dxc, spirv_val, spirv_dis, issues,
                     profiles.get(source))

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
