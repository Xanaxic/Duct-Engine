import hashlib
import importlib.util
from pathlib import Path
import struct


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
    return f"package|{package_id}|{variant}|1|0|{stage}|main|{bytecode_format}|{artifact}|test-tool|{digest}"


def sha256_of(data):
    return hashlib.sha256(data).hexdigest()


def test_product_manifest_passes_artifact_and_reflection_checks():
    validator = load_validator_module()
    shader_root = Path(__file__).resolve().parents[2] / "shaders"

    issues = []
    validator.ValidateShaderPackageManifest(shader_root, issues)

    assert issues == []


def test_manifest_accepts_matching_glsl_names_and_hash(tmp_path):
    validator = load_validator_module()
    spirv = bytes([0x03, 0x02, 0x23, 0x07])
    fixture_path(tmp_path, "compiled/mini.vert.spv").write_bytes(spirv)
    fixture_path(tmp_path, "src/mini.vert.glsl").write_text(
        "layout(set = 0, binding = 0) uniform FrameBlock { float x; } frame;\n"
        "layout(set = 0, binding = 1) uniform sampler2D albedoTexture;\n"
        "layout(push_constant) uniform ModelPushConstants { float y; } pc;\n",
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


def test_manifest_rejects_resource_name_drift_from_glsl_source(tmp_path):
    validator = load_validator_module()
    spirv = bytes([0x03, 0x02, 0x23, 0x07])
    fixture_path(tmp_path, "compiled/mini.frag.spv").write_bytes(spirv)
    fixture_path(tmp_path, "src/mini.frag.glsl").write_text(
        "layout(set = 1, binding = 4) uniform sampler2D emissiveTexture;\n",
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
    assert "does not match the GLSL declaration" in issues[0]
    assert "emissiveTexture" in issues[0]


def test_manifest_rejects_group_inconsistent_with_declared_descriptor_set(tmp_path):
    validator = load_validator_module()
    spirv = bytes([0x03, 0x02, 0x23, 0x07])
    fixture_path(tmp_path, "compiled/scene.frag.spv").write_bytes(spirv)
    fixture_path(tmp_path, "src/scene.frag.glsl").write_text(
        "layout(set = 1, binding = 0) uniform MaterialUniforms { float x; } material;\n"
        "layout(set = 2, binding = 0) uniform EnvironmentUniforms { float y; } environment;\n"
        "layout(set = 1, binding = 1) uniform sampler2D albedoTexture;\n",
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


def test_manifest_requires_standard_pbr_material_sampler_slots(tmp_path):
    validator = load_validator_module()
    spirv = bytes([0x03, 0x02, 0x23, 0x07])
    fixture_path(tmp_path, "compiled/scene.frag.spv").write_bytes(spirv)
    fixture_path(tmp_path, "src/scene.frag.glsl").write_text(
        "layout(set = 1, binding = 1) uniform sampler2D albedoTexture;\n"
        "layout(set = 1, binding = 2) uniform sampler2D normalTexture;\n"
        "layout(set = 1, binding = 3) uniform sampler2D metallicRoughnessTexture;\n"
        "layout(set = 1, binding = 5) uniform sampler2D occlusionTexture;\n",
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

    assert len(issues) == 1
    assert "missing required Material sampled slot 4" in issues[0]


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

    assert validator.DiscoverGraphicsHlslSources(tmp_path / "src") == [entry]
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
