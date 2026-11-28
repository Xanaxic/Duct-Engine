import hashlib
import importlib.util
from pathlib import Path
import struct
import subprocess

import pytest


def load_validator_module():
    script = Path(__file__).resolve().parents[1] / "validate_shaders.py"
    spec = importlib.util.spec_from_file_location("validate_shaders", script)
    module = importlib.util.module_from_spec(spec)
    assert spec.loader is not None
    spec.loader.exec_module(module)
    return module


def make_dxbc_container(total_size_override=None, payload=b"DXIL"):
    chunk_count = 1
    chunk_offset = 32 + 4 * chunk_count
    chunk = b"DXIL" + struct.pack("<I", len(payload)) + payload
    total_size = chunk_offset + len(chunk)
    if total_size_override is not None:
        total_size = total_size_override
    return (b"DXBC" + bytes(16) + struct.pack("<III", 1, total_size, chunk_count) +
            struct.pack("<I", chunk_offset) + chunk)


def fixture_path(root, relative):
    path = root / relative
    path.parent.mkdir(parents=True, exist_ok=True)
    return path


def write_package(root, package_rows, resource_rows=(), push_rows=()):
    root.mkdir(parents=True, exist_ok=True)
    lines = ["version|2"]
    lines.extend(package_rows)
    lines.extend(resource_rows)
    lines.extend(push_rows)
    (root / "shader_packages.ductshader").write_text("\n".join(lines) + "\n", encoding="utf-8")


def package_row(package_id, variant, stage, bytecode_format, artifact, digest):
    return f"package|{package_id}|{variant}|1|0|{stage}|main|{bytecode_format}|{artifact}|dxc.1.9.2602.24.d355aa836|{digest}"


def sha256_of(data):
    return hashlib.sha256(data).hexdigest()


def test_product_manifest_passes_artifact_and_reflection_checks():
    validator = load_validator_module()
    shader_root = Path(__file__).resolve().parents[2] / "shaders"

    issues = []
    validator.ValidateShaderPackageManifest(shader_root, issues)

    assert issues == []


def test_manifest_accepts_matching_hlsl_names_and_hash(tmp_path):
    validator = load_validator_module()
    spirv = bytes([0x03, 0x02, 0x23, 0x07])
    fixture_path(tmp_path, "compiled/mini.vert.spv").write_bytes(spirv)
    fixture_path(tmp_path, "src/mini.vert.hlsl").write_text(
        "[[vk::binding(0, 0)]] ConstantBuffer<Params> FrameBlock;\n"
        "[[vk::binding(1, 0), vk::combinedImageSampler]] Texture2D<float4> albedoTexture;\n"
        "[[vk::push_constant]] ConstantBuffer<Params> ModelPushConstants;\n",
        encoding="utf-8")
    write_package(
        tmp_path,
        [package_row("mini", "default", "vertex", "spirv", "compiled/mini.vert.spv", sha256_of(spirv))],
        resource_rows=[
            "resource|mini|default|vertex|Frame|FrameBlock|0|uniform|vertex",
            "resource|mini|default|vertex|Material|albedoTexture|1|combined_image_sampler|vertex",
        ],
        push_rows=["push|mini|default|vertex|ModelPushConstants|vertex|0|4"])

    issues = []
    validator.ValidateShaderPackageManifest(tmp_path, issues)

    assert issues == []


def test_manifest_rejects_resource_name_drift_from_hlsl_source(tmp_path):
    validator = load_validator_module()
    spirv = bytes([0x03, 0x02, 0x23, 0x07])
    fixture_path(tmp_path, "compiled/mini.frag.spv").write_bytes(spirv)
    fixture_path(tmp_path, "src/mini.frag.hlsl").write_text(
        "[[vk::binding(4, 1), vk::combinedImageSampler]] Texture2D<float4> emissiveTexture;\n",
        encoding="utf-8")
    write_package(
        tmp_path,
        [package_row("mini", "default", "fragment", "spirv", "compiled/mini.frag.spv", sha256_of(spirv))],
        resource_rows=[
            "resource|mini|default|fragment|Material|OcclusionTexture|4|combined_image_sampler|fragment",
        ])

    issues = []
    validator.ValidateShaderPackageManifest(tmp_path, issues)

    assert len(issues) == 1
    assert "does not match the HLSL declaration" in issues[0]
    assert "emissiveTexture" in issues[0]


def test_manifest_rejects_group_inconsistent_with_declared_descriptor_set(tmp_path):
    validator = load_validator_module()
    spirv = bytes([0x03, 0x02, 0x23, 0x07])
    fixture_path(tmp_path, "compiled/scene.frag.spv").write_bytes(spirv)
    fixture_path(tmp_path, "src/scene.frag.hlsl").write_text(
        "[[vk::binding(0, 1)]] ConstantBuffer<Params> MaterialUniforms;\n"
        "[[vk::binding(0, 2)]] ConstantBuffer<Params> EnvironmentUniforms;\n"
        "[[vk::binding(1, 1), vk::combinedImageSampler]] Texture2D<float4> albedoTexture;\n",
        encoding="utf-8")
    write_package(
        tmp_path,
        [package_row("mini", "default", "fragment", "spirv", "compiled/scene.frag.spv", sha256_of(spirv))],
        resource_rows=[
            "resource|mini|default|fragment|Material|MaterialUniforms|0|uniform|fragment",
            "resource|mini|default|fragment|Environment|EnvironmentUniforms|0|uniform|fragment",
            "resource|mini|default|fragment|Environment|albedoTexture|1|combined_image_sampler|fragment",
        ])

    issues = []
    validator.ValidateShaderPackageManifest(tmp_path, issues)

    assert len(issues) == 1
    assert "Environment|albedoTexture|1" in issues[0]
    assert "descriptor set" in issues[0]


def test_manifest_rejects_artifact_hash_mismatch_and_malformed_hash(tmp_path):
    validator = load_validator_module()
    spirv = bytes([0x03, 0x02, 0x23, 0x07])
    fixture_path(tmp_path, "compiled/mini.vert.spv").write_bytes(spirv)
    fixture_path(tmp_path, "src/mini.vert.hlsl").write_text("", encoding="utf-8")
    write_package(
        tmp_path,
        [package_row("mini", "default", "vertex", "spirv", "compiled/mini.vert.spv", "0" * 64)],
        resource_rows=[])
    issues = []
    validator.ValidateShaderPackageManifest(tmp_path, issues)
    assert len(issues) == 1
    assert "artifact sha256 mismatch" in issues[0]

    write_package(tmp_path,
                  [package_row("mini", "default", "vertex", "spirv", "compiled/mini.vert.spv", "not-a-hash")])
    issues = []
    validator.ValidateShaderPackageManifest(tmp_path, issues)
    assert len(issues) == 1
    assert "must be 64 hex characters" in issues[0]


def test_manifest_rejects_dxil_container_magic_size_and_truncation(tmp_path):
    validator = load_validator_module()

    wrong_magic = b"NOTDXBC!" + bytes(40)
    fixture_path(tmp_path, "compiled/mini.ps.dxil").write_bytes(wrong_magic)
    write_package(
        tmp_path,
        [package_row("mini", "default", "fragment", "dxil", "compiled/mini.ps.dxil",
                     sha256_of(wrong_magic))])
    issues = []
    validator.ValidateShaderPackageManifest(tmp_path, issues)
    assert len(issues) == 1
    assert "missing the DXBC magic" in issues[0]

    container = make_dxbc_container(total_size_override=4)
    fixture_path(tmp_path, "compiled/mini.ps.dxil").write_bytes(container)
    write_package(tmp_path,
                  [package_row("mini", "default", "fragment", "dxil", "compiled/mini.ps.dxil",
                               sha256_of(container))])
    issues = []
    validator.ValidateShaderPackageManifest(tmp_path, issues)
    assert len(issues) == 1
    assert "does not match its totalSize" in issues[0]

    fixture_path(tmp_path, "compiled/mini.ps.dxil").write_bytes(b"DXBC")
    write_package(tmp_path,
                  [package_row("mini", "default", "fragment", "dxil", "compiled/mini.ps.dxil",
                               sha256_of(b"DXBC"))])
    issues = []
    validator.ValidateShaderPackageManifest(tmp_path, issues)
    assert len(issues) == 1
    assert "truncated" in issues[0]


def test_dxil_container_rejects_oversized_part_payload():
    validator = load_validator_module()
    chunk_count = 1
    offset = 32 + 4 * chunk_count
    part_header = b"DXIL" + struct.pack("<I", 1 << 20)
    data = (b"DXBC" + bytes(16) + struct.pack("<HHII", 1, 0, 48, chunk_count) +
            struct.pack("<I", offset) + part_header + bytes(4))
    assert len(data) == 48
    issues = validator.ValidateDxilContainer(Path("oversized.dxil"), data)
    assert issues
    assert any("payload size" in issue for issue in issues)


def test_dxil_container_rejects_part_offset_inside_header():
    validator = load_validator_module()
    payload = b"DXIL"
    chunk = b"DXIL" + struct.pack("<I", len(payload)) + payload
    total_size = 32 + 4 + len(chunk)
    data = (b"DXBC" + bytes(16) + struct.pack("<HHII", 1, 0, total_size, 1) +
            struct.pack("<I", 0) + chunk)
    issues = validator.ValidateDxilContainer(Path("header-offset.dxil"), data)
    assert issues
    assert any("overlaps the header" in issue for issue in issues)


def test_manifest_rejects_per_material_slots_in_forward_color(tmp_path):
    validator = load_validator_module()
    spirv = bytes([0x03, 0x02, 0x23, 0x07])
    fixture_path(tmp_path, "compiled/scene.frag.spv").write_bytes(spirv)
    fixture_path(tmp_path, "src/scene.frag.hlsl").write_text(
        "[[vk::binding(1, 1), vk::combinedImageSampler]] Texture2D<float4> albedoTexture;\n"
        "[[vk::binding(2, 1), vk::combinedImageSampler]] Texture2D<float4> normalTexture;\n"
        "[[vk::binding(3, 1), vk::combinedImageSampler]] Texture2D<float4> metallicRoughnessTexture;\n"
        "[[vk::binding(5, 1), vk::combinedImageSampler]] Texture2D<float4> occlusionTexture;\n",
        encoding="utf-8")
    write_package(
        tmp_path,
        [package_row("scene_renderer.forward", "standard_pbr", "fragment", "spirv",
                     "compiled/scene.frag.spv", sha256_of(spirv))],
        resource_rows=[
            "resource|scene_renderer.forward|standard_pbr|fragment|Material|albedoTexture|1|combined_image_sampler|fragment",
            "resource|scene_renderer.forward|standard_pbr|fragment|Material|normalTexture|2|combined_image_sampler|fragment",
            "resource|scene_renderer.forward|standard_pbr|fragment|Material|metallicRoughnessTexture|3|combined_image_sampler|fragment",
            "resource|scene_renderer.forward|standard_pbr|fragment|Material|occlusionTexture|5|combined_image_sampler|fragment",
        ])

    issues = []
    validator.ValidateShaderPackageManifest(tmp_path, issues)

    assert sum("must not declare Material" in issue for issue in issues) == 4
    assert any("requires indexed_material_table" in issue for issue in issues)


def test_compute_manifest_uses_hlsl_and_rejects_resource_name_drift(tmp_path):
    validator = load_validator_module()
    spirv = bytes([0x03, 0x02, 0x23, 0x07])
    fixture_path(tmp_path, "compiled/storage.comp.spv").write_bytes(spirv)
    fixture_path(tmp_path, "src/storage.comp.hlsl").write_text(
        "[[vk::binding(0, 0)]] RWStructuredBuffer<uint4> outputValues : register(u0);\n"
        "[[vk::push_constant]] ConstantBuffer<Parameters> parameters : register(b0, space1);\n",
        encoding="utf-8")
    write_package(tmp_path,
        [package_row("storage", "default", "compute", "spirv", "compiled/storage.comp.spv", sha256_of(spirv))],
        resource_rows=["resource|storage|default|compute|Frame|outputValues|0|storage_buffer|compute"],
        push_rows=["push|storage|default|compute|parameters|compute|0|16"])
    issues = []
    validator.ValidateShaderPackageManifest(tmp_path, issues)
    assert issues == []
    manifest = tmp_path / "shader_packages.ductshader"
    manifest.write_text(manifest.read_text().replace("|outputValues|", "|wrongName|"))
    validator.ValidateShaderPackageManifest(tmp_path, issues)
    assert len(issues) == 1
    assert "outputValues" in issues[0]


def test_nested_motion_variant_is_discovered_and_resolves_mirrored_source(tmp_path):
    validator = load_validator_module()
    relative = "scene_renderer/motion/variants/scene_motion_dynamic_masked.frag"
    spirv = bytes([0x03, 0x02, 0x23, 0x07])
    fixture_path(tmp_path, f"compiled/{relative}.spv").write_bytes(spirv)
    entry = fixture_path(tmp_path, f"src/{relative}.hlsl")
    entry.write_text('#include "../motion_input.hlsli"\n', encoding="utf-8")
    (entry.parent.parent / "motion_input.hlsli").write_text(
        "[[vk::binding(2, 0)]] Texture2D<float4> motionInput : register(t2);\n",
        encoding="utf-8")
    write_package(
        tmp_path,
        [package_row("motion", "masked", "fragment", "spirv", f"compiled/{relative}.spv",
                     sha256_of(spirv))],
        resource_rows=["resource|motion|masked|fragment|Frame|motionInput|2|combined_image_sampler|fragment"])

    assert validator.DiscoverHlslSources(tmp_path / "src") == [entry]
    issues = []
    validator.ValidateShaderPackageManifest(tmp_path, issues)
    assert issues == []


def test_dxil_comparison_ignores_only_host_compiler_identity_and_container_hash():
    validator = load_validator_module()
    windows = ('; shader hash: 0123\n%v = add i32 %a, 1\n'
               '!llvm.ident = !{!0}\n!0 = !{!"dxcoob 1.9.2602.24 (d355aa836)"}\n'
               '!1 = !{!"outputValues"}\n')
    linux = windows.replace('0123', '4567').replace('dxcoob 1.9.2602.24', 'dxc(private) 1.9.0.5191')
    assert validator.NormalizeDxilDisassembly(windows) == validator.NormalizeDxilDisassembly(linux)
    assert validator.NormalizeDxilDisassembly(windows) != validator.NormalizeDxilDisassembly(linux.replace('add i32', 'sub i32'))
    assert validator.NormalizeDxilDisassembly(windows) != validator.NormalizeDxilDisassembly(linux.replace('outputValues', 'wrongBinding'))


@pytest.mark.parametrize(("statement", "target"), [
    ("if (alpha < cutoff) discard;", "vulkan1.2"),
    ("clip(alpha - cutoff);", "vulkan1.2"),
    ("// clip(alpha);\n/* discard; */ int clipCount = 0;", "vulkan1.3"),
])
def test_fragment_spirv_target_uses_included_discard_not_entry_name(tmp_path, monkeypatch,
                                                                  statement, target):
    validator = load_validator_module()
    source = tmp_path / "unrelated_name.frag.hlsl"
    source.write_text('#include "coverage.hlsli"\n', encoding="utf-8")
    (tmp_path / "coverage.hlsli").write_text(statement, encoding="utf-8")
    commands = []

    def run(command):
        commands.append(command)
        return subprocess.CompletedProcess(command, 0, "", "")

    monkeypatch.setattr(validator, "RunCommand", run)
    assert validator.CompileHlsl(source, tmp_path / "dual.frag.spv", "dxc", True, [])
    assert validator.CompileHlsl(source, tmp_path / "dual.frag.dxil", "dxc", False, [])
    assert f"-fspv-target-env={target}" in commands[0]
    assert "-spirv" not in commands[1]


@pytest.mark.parametrize(("op", "rejected"), [
    ("OpKill", False),
    ("OpDemoteToHelperInvocation", True),
    ("OpDemoteToHelperInvocationEXT", True),
])
def test_disassembly_rejects_helper_demotion(monkeypatch, op, rejected):
    validator = load_validator_module()
    monkeypatch.setattr(validator, "RunCommand", lambda command:
                        subprocess.CompletedProcess(command, 0, f"               {op}\n", ""))
    issues = []
    validator.Disassemble(Path("depth.frag.spv"), "spirv-dis", issues)
    assert bool(issues) == rejected
    if rejected:
        assert "must use OpKill" in issues[0]


def test_clipped_graphics_abi_reads_spirv_locations_bindings_and_push_layout():
    validator = load_validator_module()
    source = Path("shadow_depth_clipped.vert.hlsl")
    spirv = """\
OpDecorate %in_var_POSITION Location 0
OpDecorate %out_var_TEXCOORD3 Location 3
OpDecorate %ClipPlane DescriptorSet 0
OpDecorate %ClipPlane Binding 0
OpMemberDecorate %push 0 Offset 0
OpMemberDecorate %push 0 MatrixStride 16
OpMemberDecorate %push 0 RowMajor
OpMemberDecorate %push 1 Offset 64
OpMemberDecorate %push 1 MatrixStride 16
OpMemberDecorate %push 1 RowMajor
OpDecorate %push Block
OpMemberDecorate %plane 0 Offset 0
%mat4v4float = OpTypeMatrix %v4float 4
%push = OpTypeStruct %mat4v4float %mat4v4float
%plane = OpTypeStruct %v4float
%push_ptr = OpTypePointer PushConstant %push
%plane_ptr = OpTypePointer Uniform %plane
%ShadowDepthPush = OpVariable %push_ptr PushConstant
%ClipPlane = OpVariable %plane_ptr Uniform
"""
    issues = []
    validator.ValidateShadowDepthInterface(source, ".spv", spirv, issues)
    assert issues == []
    for original, changed, reason in (
        ("Location 3", "Location 0", "locations"),
        ("DescriptorSet 0", "DescriptorSet 1", "descriptor sets/bindings"),
        ("Offset 64", "Offset 48", "128-byte push block"),
        ("MatrixStride 16", "MatrixStride 32", "matrix strides of 16"),
    ):
        issues = []
        validator.ValidateShadowDepthInterface(source, ".spv", spirv.replace(original, changed),
                                               issues)
        assert len(issues) == 1 and reason in issues[0]


def test_clipped_graphics_abi_reads_dxil_signatures_registers_and_push_size():
    validator = load_validator_module()
    source = Path("shadow_depth_clipped.vert.hlsl")
    dxil = """\
; Input signature:
;
; Name                 Index   Mask Register SysValue  Format   Used
; POSITION                 0   xyz         0     NONE   float   xyz
;
;
; Output signature:
;
; SV_Position              0   xyzw        0      POS   float   xyzw
; TEXCOORD                 3   x           1     NONE   float   x
;
;
;       column_major float4x4 model;              ; Offset:    0
;       column_major float4x4 shadowMatrix;       ; Offset:   64
;   } ShadowDepthPush;                            ; Offset:    0 Size:   128
;       float4 emitterPlane;                      ; Offset:    0
;   } ClipPlane;                                  ; Offset:    0 Size:    16
; ShadowDepthPush                    cbuffer      NA          NA     CB0     cb0,space2     1
; ClipPlane                          cbuffer      NA          NA     CB1            cb0     1
"""
    issues = []
    validator.ValidateShadowDepthInterface(source, ".dxil", dxil, issues)
    assert issues == []
    for original, changed, reason in (
        ("TEXCOORD                 3", "TEXCOORD                 0", "semantics"),
        ("x           1     NONE", "x           0     NONE", "semantics and registers"),
        ("cb0,space2", "cb0,space1", "registers/spaces"),
        ("Size:   128", "Size:    64", "ShadowDepthPush size/field offsets"),
    ):
        issues = []
        validator.ValidateShadowDepthInterface(source, ".dxil", dxil.replace(original, changed),
                                               issues)
        assert len(issues) == 1 and reason in issues[0]


def test_shadow_depth_manifest_requires_dxil_to_mirror_spirv_source(tmp_path):
    validator = load_validator_module()
    relative = "scene_renderer/shadows/shadow_depth_clipped.vert"
    spirv = b"\x03\x02\x23\x07"
    dxil = make_dxbc_container()
    fixture_path(tmp_path, f"src/{relative}.hlsl").write_text(
        "[[vk::push_constant]] ConstantBuffer<ShadowDepthConstants> ShadowDepthPush;\n")
    fixture_path(tmp_path, f"compiled/{relative}.spv").write_bytes(spirv)
    fixture_path(tmp_path, f"compiled/{relative}.dxil").write_bytes(dxil)
    fixture_path(tmp_path, "compiled/other.vert.dxil").write_bytes(dxil)
    package = "scene_renderer.shadow_depth_clipped"
    write_package(tmp_path, [
        package_row(package, "opaque", "vertex", "spirv", f"compiled/{relative}.spv",
                    sha256_of(spirv)),
        package_row(package, "opaque", "vertex", "dxil", f"compiled/{relative}.dxil",
                    sha256_of(dxil)),
    ], push_rows=[f"push|{package}|opaque|vertex|ShadowDepthPush|vertex|0|128"])
    issues = []
    validator.ValidateShaderPackageManifest(tmp_path, issues)
    assert issues == []

    manifest = tmp_path / "shader_packages.ductshader"
    manifest.write_text(manifest.read_text().replace(f"compiled/{relative}.dxil",
                                                     "compiled/other.vert.dxil"))
    validator.ValidateShaderPackageManifest(tmp_path, issues)
    assert len(issues) == 1 and "must mirror one HLSL source" in issues[0]


def test_indexed_reflection_checks_the_descriptor_access_chain_not_just_the_decoration():
    validator = load_validator_module()
    spirv = """
    OpDecorate %MaterialRecords DescriptorSet 1
    OpDecorate %MaterialRecords Binding 0
    OpDecorate %MaterialTextures DescriptorSet 1
    OpDecorate %MaterialTextures Binding 1
    OpDecorate %MaterialSamplers DescriptorSet 1
    OpDecorate %MaterialSamplers Binding 2
    OpDecorate %records ArrayStride 272
    OpMemberDecorate %buffer 0 NonWritable
    OpMemberDecorate %row 0 Offset 0
    OpMemberDecorate %row 1 Offset 16
    OpMemberDecorate %row 2 Offset 32
    OpMemberDecorate %row 3 Offset 48
    OpMemberDecorate %row 4 Offset 64
    OpMemberDecorate %row 5 Offset 224
    OpMemberDecorate %row 6 Offset 240
    OpMemberDecorate %row 7 Offset 256
    OpDecorate %textureIndex NonUniform
    OpDecorate %samplerIndex NonUniform
    %float = OpTypeFloat 32
    %image = OpTypeImage %float 2D 2 0 0 1 Unknown
    %sampler = OpTypeSampler
    %row = OpTypeStruct %v4f %v4f %v4f %v4f %uv %v4u %v4u %v4u
    %records = OpTypeRuntimeArray %row
    %buffer = OpTypeStruct %records
    %bufferPointer = OpTypePointer StorageBuffer %buffer
    %nImages = OpConstant %uint 4096
    %nSamplers = OpConstant %uint 256
    %images = OpTypeArray %image %nImages
    %samplers = OpTypeArray %sampler %nSamplers
    %imagesPointer = OpTypePointer UniformConstant %images
    %samplersPointer = OpTypePointer UniformConstant %samplers
    %MaterialRecords = OpVariable %bufferPointer StorageBuffer
    %MaterialTextures = OpVariable %imagesPointer UniformConstant
    %MaterialSamplers = OpVariable %samplersPointer UniformConstant
    %ip = OpAccessChain %imagePointer %MaterialTextures %textureIndex
    %sp = OpAccessChain %samplerPointer %MaterialSamplers %samplerIndex
    %i = OpLoad %image %ip
    %s = OpLoad %sampler %sp
    OpKill
    """
    assert validator.ValidateIndexedMaterialSpirv(spirv) == []
    for source, replacement, message in (
        ("%MaterialSamplers %samplerIndex", "%MaterialSamplers %other", "NonUniform access chain"),
        ("StorageBuffer %buffer", "Uniform %buffer", "read-only with 272-byte"),
        ("OpTypeImage %float 2D 2 0 0", "OpTypeImage %float 2D 2 1 0", "typed SPIR-V array"),
        ("OpConstant %uint 4096", "OpConstant %uint 4095", "typed SPIR-V array"),
        ("OpKill", "OpDemoteToHelperInvocation", "not helper demotion"),
    ):
        issues = validator.ValidateIndexedMaterialSpirv(spirv.replace(source, replacement))
        assert any(message in issue for issue in issues)


def test_indexed_dxil_requires_nonuniform_handles_for_both_reflected_ranges():
    validator = load_validator_module()
    dxil = """
; MaterialRecords texture struct r/o T0 t0,space1 1
; MaterialTextures texture f32 2d T1 t1,space1 4096
; MaterialSamplers sampler NA NA S0 s2,space1 256
%t = call %dx.types.Handle @dx.op.createHandle(i32 57, i8 0, i32 1, i32 %ti, i1 true)
%s = call %dx.types.Handle @dx.op.createHandle(i32 57, i8 3, i32 0, i32 %si, i1 true)
; baseColorFactor; ; Offset: 0
; emissiveAndNormalScale; ; Offset: 16
; metallicRoughnessPadding; ; Offset: 32
; alphaParams; ; Offset: 48
; uvRows[10]; ; Offset: 64
; textures0123; ; Offset: 224
; texture4Samplers012; ; Offset: 240
; samplers34Padding; ; Offset: 256
; } $Element; ; Offset: 0 Size: 272
"""
    assert validator.ValidateIndexedMaterialDxil(dxil) == []
    # A correct access does not hide a later access to the same range with a missing flag.
    mixed = dxil + "%t2 = call %dx.types.Handle @dx.op.createHandle(i32 57, i8 0, i32 1, i32 %ti, i1 false)\n"
    assert validator.ValidateIndexedMaterialDxil(mixed) == [
        "MaterialTextures must be loaded through a nonuniform DXIL handle"]
    assert validator.ValidateIndexedMaterialDxil(dxil.replace("%si, i1 true", "%si, i1 false")) == [
        "MaterialSamplers must be loaded through a nonuniform DXIL handle"]
    assert validator.ValidateIndexedMaterialDxil(dxil.replace("t1,space1", "t1,space0")) == [
        "MaterialTextures must be t1,space1 with 4096 typed DXIL descriptors"]

@pytest.mark.parametrize("suffix", [".glsl", ".glsli"])
def test_rejects_glsl_in_any_source_subdirectory(tmp_path, suffix):
    validator = load_validator_module()
    rejected = fixture_path(tmp_path, "nested/new_shader" + suffix)
    rejected.write_text("", encoding="utf-8")
    fixture_path(tmp_path, "nested/shared.hlsli").write_text("", encoding="utf-8")
    issues = []
    validator.RejectGlslSources(tmp_path, issues)
    assert len(issues) == 1
    assert str(rejected) in issues[0]


def test_manifest_rejects_unpinned_compiler_even_for_valid_artifact(tmp_path):
    validator = load_validator_module()
    spirv = bytes([0x03, 0x02, 0x23, 0x07])
    fixture_path(tmp_path, "compiled/mini.vert.spv").write_bytes(spirv)
    fixture_path(tmp_path, "src/mini.vert.hlsl").write_text("", encoding="utf-8")
    row = package_row("mini", "default", "vertex", "spirv", "compiled/mini.vert.spv", sha256_of(spirv))
    write_package(tmp_path, [row.replace(validator.PINNED_COMPILER, "dxc.1.9.0.5180")])
    issues = []
    validator.ValidateShaderPackageManifest(tmp_path, issues)
    assert len(issues) == 1
    assert "package compiler must be" in issues[0]


def test_stage_discovery_includes_graphics_and_compute_outside_product_domains(tmp_path):
    validator = load_validator_module()
    sources = [fixture_path(tmp_path, f"unlisted/simple.{stage}.hlsl") for stage in ("vert", "frag", "comp")]
    for source in sources:
        source.write_text("", encoding="utf-8")
    fixture_path(tmp_path, "unlisted/common.hlsli").write_text("", encoding="utf-8")
    assert validator.DiscoverHlslSources(tmp_path) == sorted(sources)
