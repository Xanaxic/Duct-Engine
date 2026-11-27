#include "engine/rendering/shader_system/shader_library.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"

#include <algorithm>
#include <fstream>
#include <sstream>

namespace duct::shader {

namespace {

[[nodiscard]] auto Split(const std::string& line, char delimiter) -> std::vector<std::string> {
    std::vector<std::string> parts;
    std::stringstream stream(line);
    std::string part;
    while (std::getline(stream, part, delimiter)) {
        parts.push_back(std::move(part));
    }
    return parts;
}

[[nodiscard]] auto ParseU32(const std::string& text, const char* fieldName)
    -> Result<std::uint32_t> {
    try {
        std::size_t consumed = 0;
        const unsigned long value = std::stoul(text, &consumed, 10);
        if (consumed != text.size()) {
            return Result<std::uint32_t>::Err(ErrorCode::InvalidData,
                                              std::string("invalid numeric field: ") + fieldName,
                                              duct::ErrorSubsystem::Rendering);
        }
        return Result<std::uint32_t>::Ok(static_cast<std::uint32_t>(value));
    } catch (...) {
        return Result<std::uint32_t>::Err(ErrorCode::InvalidData,
                                          std::string("invalid numeric field: ") + fieldName,
                                          duct::ErrorSubsystem::Rendering);
    }
}

[[nodiscard]] auto ParseStage(const std::string& text) -> Result<Stage> {
    if (text == "vertex") {
        return Result<Stage>::Ok(Stage::Vertex);
    }
    if (text == "fragment") {
        return Result<Stage>::Ok(Stage::Fragment);
    }
    if (text == "compute") {
        return Result<Stage>::Ok(Stage::Compute);
    }
    if (text == "raygen") {
        return Result<Stage>::Ok(Stage::RayGeneration);
    }
    if (text == "miss") {
        return Result<Stage>::Ok(Stage::Miss);
    }
    if (text == "closesthit") {
        return Result<Stage>::Ok(Stage::ClosestHit);
    }
    if (text == "anyhit") {
        return Result<Stage>::Ok(Stage::AnyHit);
    }
    if (text == "intersection") {
        return Result<Stage>::Ok(Stage::Intersection);
    }
    if (text == "callable") {
        return Result<Stage>::Ok(Stage::Callable);
    }
    return Result<Stage>::Err(ErrorCode::InvalidData, "unknown shader stage: " + text,
                              duct::ErrorSubsystem::Rendering);
}

[[nodiscard]] auto ParseFormat(const std::string& text) -> Result<rhi::ShaderBytecodeFormat> {
    if (text == "spirv") {
        return Result<rhi::ShaderBytecodeFormat>::Ok(rhi::ShaderBytecodeFormat::Spirv);
    }
    if (text == "dxil") {
        return Result<rhi::ShaderBytecodeFormat>::Ok(rhi::ShaderBytecodeFormat::Dxil);
    }
    return Result<rhi::ShaderBytecodeFormat>::Err(ErrorCode::InvalidData,
                                                  "unknown shader bytecode format: " + text,
                                                  duct::ErrorSubsystem::Rendering);
}

[[nodiscard]] auto ParseBindingType(const std::string& text) -> Result<rhi::BindingType> {
    if (text == "storage_texture") {
        return Result<rhi::BindingType>::Ok(rhi::BindingType::StorageTexture);
    }
    if (text == "storage_buffer") {
        return Result<rhi::BindingType>::Ok(rhi::BindingType::StorageBuffer);
    }
    if (text == "read_only_storage_buffer") {
        return Result<rhi::BindingType>::Ok(rhi::BindingType::ReadOnlyStorageBuffer);
    }
    if (text == "sampled_texture") {
        return Result<rhi::BindingType>::Ok(rhi::BindingType::SampledTexture);
    }
    if (text == "sampler") {
        return Result<rhi::BindingType>::Ok(rhi::BindingType::Sampler);
    }
    if (text == "acceleration_structure") {
        return Result<rhi::BindingType>::Ok(rhi::BindingType::AccelerationStructure);
    }
    if (text == "uniform") {
        return Result<rhi::BindingType>::Ok(rhi::BindingType::UniformBuffer);
    }
    if (text == "combined_image_sampler") {
        return Result<rhi::BindingType>::Ok(rhi::BindingType::CombinedImageSampler);
    }
    return Result<rhi::BindingType>::Err(ErrorCode::InvalidData,
                                         "unknown shader binding type: " + text,
                                         duct::ErrorSubsystem::Rendering);
}

[[nodiscard]] auto ParseStageMask(const std::string& text) -> Result<rhi::ShaderStageMask> {
    rhi::ShaderStageMask mask = rhi::ShaderStageMask::None;
    for (const std::string& part : Split(text, '+')) {
        if (part == "vertex") {
            mask = mask | rhi::ShaderStageMask::Vertex;
        } else if (part == "fragment") {
            mask = mask | rhi::ShaderStageMask::Fragment;
        } else if (part == "compute") {
            mask = mask | rhi::ShaderStageMask::Compute;
        } else {
            return Result<rhi::ShaderStageMask>::Err(ErrorCode::InvalidData,
                                                     "unknown shader stage mask: " + part,
                                                     duct::ErrorSubsystem::Rendering);
        }
    }
    if (mask == rhi::ShaderStageMask::None) {
        return Result<rhi::ShaderStageMask>::Err(ErrorCode::InvalidData,
                                                 "shader stage mask must not be empty",
                                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<rhi::ShaderStageMask>::Ok(mask);
}

[[nodiscard]] auto ParseVertexFormat(const std::string& text) -> Result<rhi::VertexFormat> {
    if (text == "float") {
        return Result<rhi::VertexFormat>::Ok(rhi::VertexFormat::Float32);
    }
    if (text == "float2") {
        return Result<rhi::VertexFormat>::Ok(rhi::VertexFormat::Float32x2);
    }
    if (text == "float3") {
        return Result<rhi::VertexFormat>::Ok(rhi::VertexFormat::Float32x3);
    }
    if (text == "float4") {
        return Result<rhi::VertexFormat>::Ok(rhi::VertexFormat::Float32x4);
    }
    if (text == "uint") {
        return Result<rhi::VertexFormat>::Ok(rhi::VertexFormat::UInt32);
    }
    return Result<rhi::VertexFormat>::Err(ErrorCode::InvalidData,
                                          "unknown vertex input format: " + text,
                                          duct::ErrorSubsystem::Rendering);
}

[[nodiscard]] auto ReadBinaryFile(const std::filesystem::path& path)
    -> Result<std::vector<std::byte>> {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) {
        return Result<std::vector<std::byte>>::Err(
            ErrorCode::FileNotFound, "missing shader package artifact: " + path.string(),
            duct::ErrorSubsystem::Rendering);
    }
    const auto size = file.tellg();
    if (size <= 0) {
        return Result<std::vector<std::byte>>::Err(
            ErrorCode::FileCorrupted, "empty shader package artifact: " + path.string(),
            duct::ErrorSubsystem::Rendering);
    }
    file.seekg(0, std::ios::beg);
    std::vector<std::byte> bytes(static_cast<std::size_t>(size));
    if (!file.read(reinterpret_cast<char*>(bytes.data()), size)) {
        return Result<std::vector<std::byte>>::Err(
            ErrorCode::FileCorrupted, "failed to read shader package artifact: " + path.string(),
            duct::ErrorSubsystem::Rendering);
    }
    return Result<std::vector<std::byte>>::Ok(std::move(bytes));
}

[[nodiscard]] auto MatchesPackageKey(const Package& package, const Id& id,
                                     const std::string& variant, Stage stage) noexcept -> bool {
    return package.id == id && package.variant == variant && package.stage == stage;
}

void AddResourceBindingUnique(Package& package, ResourceBinding binding) {
    const auto it =
        std::find_if(package.reflection.resources.begin(), package.reflection.resources.end(),
                     [&binding](const ResourceBinding& existing) { return existing == binding; });
    if (it == package.reflection.resources.end()) {
        package.reflection.resources.push_back(std::move(binding));
    }
}

void AddPushConstantUnique(Package& package, PushConstantRange range) {
    const auto it = std::find_if(
        package.reflection.pushConstants.begin(), package.reflection.pushConstants.end(),
        [&range](const PushConstantRange& existing) { return existing == range; });
    if (it == package.reflection.pushConstants.end()) {
        package.reflection.pushConstants.push_back(std::move(range));
    }
}

void AddVertexAttributeUnique(Package& package, VertexAttribute attribute, std::uint32_t stride) {
    if (attribute.binding == 0)
        package.reflection.vertexInput.stride = stride;
    const auto it = std::find_if(
        package.reflection.vertexInput.attributes.begin(),
        package.reflection.vertexInput.attributes.end(),
        [&attribute](const VertexAttribute& existing) { return existing == attribute; });
    if (it == package.reflection.vertexInput.attributes.end()) {
        package.reflection.vertexInput.attributes.push_back(std::move(attribute));
    }
}

[[nodiscard]] auto CopyReflectionFromExistingPackage(const std::vector<Package>& packages,
                                                     const Id& id, const std::string& variant,
                                                     Stage stage) -> Reflection {
    const auto it =
        std::find_if(packages.begin(), packages.end(), [&id, &variant, stage](const auto& package) {
            return MatchesPackageKey(package, id, variant, stage);
        });
    return it == packages.end() ? Reflection{} : it->reflection;
}

} // namespace

auto Library::LoadFromPackageRoot(const std::filesystem::path& packageRoot) -> Result<Library> {
    const std::filesystem::path manifestPath = packageRoot / kPackageManifestName;
    std::ifstream manifest(manifestPath);
    if (!manifest) {
        return Result<Library>::Err(ErrorCode::FileNotFound,
                                    "missing shader package manifest: " + manifestPath.string(),
                                    duct::ErrorSubsystem::Rendering);
    }

    Library library;
    library.packageRoot_ = packageRoot;
    std::string line;
    std::uint32_t lineNumber = 0;
    bool supportsRequirements = false;
    bool supportsIndexed = false;
    bool versionSeen = false;
    while (std::getline(manifest, line)) {
        ++lineNumber;
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (line.empty() || line[0] == '#') {
            continue;
        }
        const std::vector<std::string> parts = Split(line, '|');
        if (parts.empty()) {
            continue;
        }
        if (parts[0] == "version") {
            if (versionSeen || parts.size() != 2 ||
                (parts[1] != "2" && parts[1] != "3" && parts[1] != "4")) {
                return Result<Library>::Err(ErrorCode::InvalidData,
                                            "unsupported shader package manifest version",
                                            duct::ErrorSubsystem::Rendering);
            }
            supportsIndexed = parts[1] == "4";
            supportsRequirements = supportsIndexed || parts[1] == "3";
            versionSeen = true;
            continue;
        }
        if (!versionSeen) {
            return Result<Library>::Err(ErrorCode::InvalidData,
                                        "missing shader package manifest version",
                                        duct::ErrorSubsystem::Rendering);
        }
        if (parts[0] == "package") {
            if (parts.size() != 11) {
                return Result<Library>::Err(ErrorCode::InvalidData,
                                            "invalid package row at line " +
                                                std::to_string(lineNumber),
                                            duct::ErrorSubsystem::Rendering);
            }
            if (parts[9].empty()) {
                return Result<Library>::Err(
                    ErrorCode::InvalidData,
                    "shader package compiler version must not be empty at line " +
                        std::to_string(lineNumber),
                    duct::ErrorSubsystem::Rendering);
            }
            auto declaredDigest = core::ParseSha256Hex(parts[10]);
            if (declaredDigest.IsErr()) {
                return Result<Library>::Err(ErrorCode::InvalidData,
                                            "invalid shader package artifact sha256 at line " +
                                                std::to_string(lineNumber),
                                            duct::ErrorSubsystem::Rendering);
            }
            auto major = ParseU32(parts[3], "package major");
            if (major.IsErr()) {
                return Result<Library>::Err(std::move(major).TakeError());
            }
            auto minor = ParseU32(parts[4], "package minor");
            if (minor.IsErr()) {
                return Result<Library>::Err(std::move(minor).TakeError());
            }
            auto stage = ParseStage(parts[5]);
            if (stage.IsErr()) {
                return Result<Library>::Err(std::move(stage).TakeError());
            }
            auto format = ParseFormat(parts[7]);
            if (format.IsErr()) {
                return Result<Library>::Err(std::move(format).TakeError());
            }
            Package package;
            package.id = Id{parts[1]};
            package.variant = parts[2];
            package.packageVersion =
                PackageVersion{std::move(major).Unwrap(), std::move(minor).Unwrap()};
            package.stage = stage.Unwrap();
            package.entryPoint = EntryPointId{parts[6]};
            package.bytecode.format = format.Unwrap();
            package.reflection = CopyReflectionFromExistingPackage(library.packages_, package.id,
                                                                   package.variant, package.stage);
            package.sourcePath = parts[8];
            package.compilerVersion = parts[9];
            library.artifactDigests_.push_back(declaredDigest.Unwrap());
            library.packages_.push_back(std::move(package));
            continue;
        }
        if (parts[0] == "require") {
            const bool inlineRayQuery = supportsRequirements && parts.size() == 6 &&
                                        parts[3] == "compute" && parts[4] == "cs_6_5" &&
                                        parts[5] == "inline_ray_query";
            const bool indexed = supportsIndexed && parts.size() == 6 && parts[3] == "fragment" &&
                                 parts[4] == "ps_6_0" && parts[5] == "indexed_material_table";
            if (!inlineRayQuery && !indexed) {
                return Result<Library>::Err(ErrorCode::InvalidData,
                                            "invalid shader feature requirement",
                                            duct::ErrorSubsystem::Rendering);
            }
            bool applied = false;
            const auto requiredStage = indexed ? Stage::Fragment : Stage::Compute;
            for (auto& package : library.packages_) {
                if (!MatchesPackageKey(package, Id{parts[1]}, parts[2], requiredStage))
                    continue;
                auto& feature = indexed ? package.featureSet.indexedMaterialTable
                                        : package.featureSet.inlineRayQuery;
                if (feature) {
                    return Result<Library>::Err(ErrorCode::InvalidData,
                                                "duplicate shader feature requirement",
                                                duct::ErrorSubsystem::Rendering);
                }
                feature = true;
                package.targetProfile = parts[4];
                applied = true;
            }
            if (!applied) {
                return Result<Library>::Err(ErrorCode::InvalidData,
                                            "require row references missing shader package",
                                            duct::ErrorSubsystem::Rendering);
            }
            continue;
        }
        if (parts[0] == "resource") {
            const bool typed =
                supportsIndexed && parts.size() == 12 && parts[4] == "SceneResources";
            if (parts.size() != 9 && parts.size() != 10 && !typed) {
                return Result<Library>::Err(ErrorCode::InvalidData,
                                            "invalid resource row at line " +
                                                std::to_string(lineNumber),
                                            duct::ErrorSubsystem::Rendering);
            }
            auto stage = ParseStage(parts[3]);
            if (stage.IsErr()) {
                return Result<Library>::Err(std::move(stage).TakeError());
            }
            auto slot = ParseU32(parts[6], "resource slot");
            auto type = ParseBindingType(parts[7]);
            auto stages = ParseStageMask(parts[8]);
            auto count = parts.size() >= 10 ? ParseU32(parts[9], "resource count")
                                            : Result<std::uint32_t>::Ok(1);
            if (slot.IsErr() || type.IsErr() || stages.IsErr() || count.IsErr() ||
                count.Unwrap() == 0) {
                return Result<Library>::Err(ErrorCode::InvalidData,
                                            "invalid shader resource binding row",
                                            duct::ErrorSubsystem::Rendering);
            }
            auto view = rhi::SampledViewClass::Unspecified;
            std::uint32_t stride = 0;
            const bool newType = type.Unwrap() == rhi::BindingType::SampledTexture ||
                                 type.Unwrap() == rhi::BindingType::Sampler;
            if ((newType || parts[4] == "SceneResources") && !typed) {
                return Result<Library>::Err(ErrorCode::InvalidData,
                                            "typed resources require v4 SceneResources metadata",
                                            ErrorSubsystem::Rendering);
            }
            if (typed) {
                if (parts[10] == "float_2d") {
                    view = rhi::SampledViewClass::Float2D;
                } else if (parts[10] != "none") {
                    return Result<Library>::Err(ErrorCode::InvalidData,
                                                "unknown sampled view class",
                                                ErrorSubsystem::Rendering);
                }
                DUCT_TRY_ASSIGN(stride, ParseU32(parts[11], "resource stride"));
            }
            if (type.Unwrap() == rhi::BindingType::AccelerationStructure &&
                (!supportsRequirements || stage.Unwrap() != Stage::Compute ||
                 stages.Unwrap() != rhi::ShaderStageMask::Compute || count.Unwrap() != 1)) {
                return Result<Library>::Err(ErrorCode::InvalidData,
                                            "acceleration_structure requires one Compute binding",
                                            duct::ErrorSubsystem::Rendering);
            }
            const ResourceBinding binding{
                .group = BindingGroupId{parts[4]},
                .name = parts[5],
                .slot = slot.Unwrap(),
                .type = type.Unwrap(),
                .stages = stages.Unwrap(),
                .count = count.Unwrap(),
                .sampledView = view,
                .stride = stride,
            };
            bool applied = false;
            const Id id{parts[1]};
            const std::string& variant = parts[2];
            const Stage parsedStage = stage.Unwrap();
            for (Package& package : library.packages_) {
                if (!MatchesPackageKey(package, id, variant, parsedStage)) {
                    continue;
                }
                applied = true;
                AddResourceBindingUnique(package, binding);
            }
            if (!applied) {
                return Result<Library>::Err(ErrorCode::InvalidData,
                                            "resource row references missing shader package",
                                            duct::ErrorSubsystem::Rendering);
            }
            continue;
        }
        if (parts[0] == "push") {
            if (parts.size() != 8) {
                return Result<Library>::Err(ErrorCode::InvalidData,
                                            "invalid push row at line " +
                                                std::to_string(lineNumber),
                                            duct::ErrorSubsystem::Rendering);
            }
            auto stage = ParseStage(parts[3]);
            auto stages = ParseStageMask(parts[5]);
            auto offset = ParseU32(parts[6], "push offset");
            auto size = ParseU32(parts[7], "push size");
            if (stage.IsErr() || stages.IsErr() || offset.IsErr() || size.IsErr()) {
                return Result<Library>::Err(ErrorCode::InvalidData,
                                            "invalid shader push constant row",
                                            duct::ErrorSubsystem::Rendering);
            }
            const PushConstantRange range{
                .name = parts[4],
                .stages = stages.Unwrap(),
                .offset = offset.Unwrap(),
                .size = size.Unwrap(),
            };
            bool applied = false;
            const Id id{parts[1]};
            const std::string& variant = parts[2];
            const Stage parsedStage = stage.Unwrap();
            for (Package& package : library.packages_) {
                if (!MatchesPackageKey(package, id, variant, parsedStage)) {
                    continue;
                }
                applied = true;
                AddPushConstantUnique(package, range);
            }
            if (!applied) {
                return Result<Library>::Err(ErrorCode::InvalidData,
                                            "push row references missing shader package",
                                            duct::ErrorSubsystem::Rendering);
            }
            continue;
        }
        if (parts[0] == "vertex") {
            if (parts.size() != 9 && parts.size() != 11) {
                return Result<Library>::Err(ErrorCode::InvalidData,
                                            "invalid vertex row at line " +
                                                std::to_string(lineNumber),
                                            duct::ErrorSubsystem::Rendering);
            }
            auto stage = ParseStage(parts[3]);
            auto location = ParseU32(parts[5], "vertex location");
            auto format = ParseVertexFormat(parts[6]);
            auto offset = ParseU32(parts[7], "vertex offset");
            auto stride = ParseU32(parts[8], "vertex stride");
            if (stage.IsErr() || location.IsErr() || format.IsErr() || offset.IsErr() ||
                stride.IsErr()) {
                return Result<Library>::Err(ErrorCode::InvalidData,
                                            "invalid shader vertex input row",
                                            duct::ErrorSubsystem::Rendering);
            }
            std::uint32_t binding = 0;
            auto stepMode = rhi::VertexStepMode::PerVertex;
            if (parts.size() == 11) {
                DUCT_TRY_ASSIGN(binding, ParseU32(parts[9], "vertex binding"));
                if (parts[10] == "instance")
                    stepMode = rhi::VertexStepMode::PerInstance;
                else if (parts[10] != "vertex")
                    return Result<Library>::Err(ErrorCode::InvalidData,
                                                "invalid shader vertex input step mode",
                                                ErrorSubsystem::Rendering);
            }
            const VertexAttribute attribute{
                .semantic = parts[4],
                .location = location.Unwrap(),
                .format = format.Unwrap(),
                .offset = offset.Unwrap(),
                .binding = binding,
                .stride = binding == 0 ? 0U : stride.Unwrap(),
                .stepMode = stepMode,
            };
            const std::uint32_t parsedStride = stride.Unwrap();
            bool applied = false;
            const Id id{parts[1]};
            const std::string& variant = parts[2];
            const Stage parsedStage = stage.Unwrap();
            for (Package& package : library.packages_) {
                if (!MatchesPackageKey(package, id, variant, parsedStage)) {
                    continue;
                }
                applied = true;
                AddVertexAttributeUnique(package, attribute, parsedStride);
            }
            if (!applied) {
                return Result<Library>::Err(ErrorCode::InvalidData,
                                            "vertex row references missing shader package",
                                            duct::ErrorSubsystem::Rendering);
            }
            continue;
        }
        return Result<Library>::Err(ErrorCode::InvalidData,
                                    "unknown shader package manifest row at line " +
                                        std::to_string(lineNumber),
                                    duct::ErrorSubsystem::Rendering);
    }

    if (library.packages_.empty()) {
        return Result<Library>::Err(ErrorCode::InvalidData,
                                    "shader package manifest contains no packages",
                                    duct::ErrorSubsystem::Rendering);
    }
    for (auto& package : library.packages_) {
        const bool bindsTlas =
            std::ranges::any_of(package.reflection.resources, [](const auto& binding) {
                return binding.type == rhi::BindingType::AccelerationStructure;
            });
        if (package.featureSet.inlineRayQuery != bindsTlas) {
            return Result<Library>::Err(
                ErrorCode::InvalidData,
                "inline_ray_query and acceleration_structure must be declared together",
                duct::ErrorSubsystem::Rendering);
        }
        const bool usesSceneResources =
            std::ranges::any_of(package.reflection.resources, [](const auto& binding) {
                return binding.group.value == "SceneResources";
            });
        if (package.featureSet.indexedMaterialTable != usesSceneResources ||
            (usesSceneResources && !HasSceneResourcesAbi(package.reflection.resources))) {
            return Result<Library>::Err(
                ErrorCode::InvalidData,
                "indexed_material_table must declare the SceneResources ABI",
                ErrorSubsystem::Rendering);
        }
        if (!package.featureSet.inlineRayQuery) {
            // Keep eager artifact verification for ordinary packages, including v2 manifests.
            DUCT_TRY_ASSIGN(auto loaded,
                            library.LoadArtifact(package, package.bytecode.format ==
                                                                  rhi::ShaderBytecodeFormat::Dxil
                                                              ? rhi::Backend::D3D12
                                                              : rhi::Backend::Vulkan));
            package.bytecode = std::move(loaded.bytecode);
        }
    }
    return Result<Library>::Ok(std::move(library));
}

auto Library::LoadArtifact(const Package& package, rhi::Backend backend) const -> Result<Package> {
    Package loaded = package;
    if (loaded.bytecode.bytes.empty()) {
        const auto path = packageRoot_ / package.sourcePath;
        DUCT_TRY_ASSIGN(loaded.bytecode.bytes, ReadBinaryFile(path));
        const auto index = static_cast<std::size_t>(&package - packages_.data());
        if (core::Sha256(loaded.bytecode.bytes) != artifactDigests_[index]) {
            return Result<Package>::Err(ErrorCode::FileCorrupted,
                                        "shader package artifact sha256 mismatch: " + path.string(),
                                        duct::ErrorSubsystem::Rendering);
        }
        loaded.bytecode.contentHash = HashBytes(loaded.bytecode.bytes);
    }
    DUCT_TRY(ValidatePackageForBackend(loaded, backend));
    return Result<Package>::Ok(std::move(loaded));
}

auto Library::FindVariant(const VariantKey& key, rhi::Backend backend) const -> Result<Package> {
    const rhi::ShaderBytecodeFormat expectedFormat = ExpectedBytecodeFormatForBackend(backend);
    const auto packageStart =
        std::find_if(packages_.begin(), packages_.end(),
                     [&key](const Package& package) { return package.id == key.shader; });
    if (packageStart == packages_.end()) {
        return Result<Package>::Err(ErrorCode::FileNotFound,
                                    "missing shader package: " + key.shader.value,
                                    duct::ErrorSubsystem::Rendering);
    }
    const auto matches =
        std::count_if(packages_.begin(), packages_.end(), [&key](const Package& package) {
            return package.id == key.shader && package.variant == key.variant &&
                   package.entryPoint == key.entryPoint;
        });
    if (matches == 0) {
        return Result<Package>::Err(ErrorCode::InvalidData,
                                    "missing shader variant: " + key.shader.value + "/" +
                                        key.variant,
                                    duct::ErrorSubsystem::Rendering);
    }
    const Package* selected = nullptr;
    std::size_t backendMatches = 0;
    for (const Package& package : packages_) {
        if (package.id != key.shader || package.variant != key.variant ||
            package.entryPoint != key.entryPoint) {
            continue;
        }
        if (package.bytecode.format == expectedFormat) {
            selected = &package;
            ++backendMatches;
        }
    }
    if (backendMatches == 0) {
        const auto variantIt =
            std::find_if(packages_.begin(), packages_.end(), [&key](const Package& package) {
                return package.id == key.shader && package.variant == key.variant &&
                       package.entryPoint == key.entryPoint;
            });
        auto backendValidation = ValidatePackageForBackend(*variantIt, backend);
        return Result<Package>::Err(std::move(backendValidation).TakeError());
    }
    if (backendMatches > 1) {
        return Result<Package>::Err(
            ErrorCode::InvalidData,
            "shader variant has multiple stages for backend; use FindVariantStage: " +
                key.shader.value + "/" + key.variant,
            duct::ErrorSubsystem::Rendering);
    }
    return LoadArtifact(*selected, backend);
}

auto Library::FindVariantStage(const VariantKey& key, Stage stage, rhi::Backend backend) const
    -> Result<Package> {
    const rhi::ShaderBytecodeFormat expectedFormat = ExpectedBytecodeFormatForBackend(backend);
    const auto packageStart =
        std::find_if(packages_.begin(), packages_.end(),
                     [&key](const Package& package) { return package.id == key.shader; });
    if (packageStart == packages_.end()) {
        return Result<Package>::Err(ErrorCode::FileNotFound,
                                    "missing shader package: " + key.shader.value,
                                    duct::ErrorSubsystem::Rendering);
    }
    const Package* firstStageMatch = nullptr;
    const Package* selected = nullptr;
    std::size_t backendMatches = 0;
    for (const Package& package : packages_) {
        if (package.id != key.shader || package.variant != key.variant ||
            package.entryPoint != key.entryPoint || package.stage != stage) {
            continue;
        }
        if (firstStageMatch == nullptr) {
            firstStageMatch = &package;
        }
        if (package.bytecode.format == expectedFormat) {
            selected = &package;
            ++backendMatches;
        }
    }
    if (firstStageMatch == nullptr) {
        return Result<Package>::Err(ErrorCode::InvalidData,
                                    "missing shader variant stage: " + key.shader.value + "/" +
                                        key.variant,
                                    duct::ErrorSubsystem::Rendering);
    }
    if (backendMatches == 0) {
        auto backendValidation = ValidatePackageForBackend(*firstStageMatch, backend);
        return Result<Package>::Err(std::move(backendValidation).TakeError());
    }
    if (backendMatches > 1) {
        return Result<Package>::Err(ErrorCode::InvalidData,
                                    "shader variant stage has duplicate backend packages: " +
                                        key.shader.value + "/" + key.variant,
                                    duct::ErrorSubsystem::Rendering);
    }
    return LoadArtifact(*selected, backend);
}

} // namespace duct::shader
