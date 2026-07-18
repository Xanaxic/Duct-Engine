#include "engine/rendering/shader_system/shader_library.h"

#include "engine/core/error/error_code.h"

#include <algorithm>
#include <fstream>
#include <sstream>

namespace duct::shader {

namespace {

constexpr const char* kPackageManifestName = "shader_packages.ductshader";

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

[[nodiscard]] auto ParseStage(const std::string& text) -> Result<ShaderStage> {
    if (text == "vertex") {
        return Result<ShaderStage>::Ok(ShaderStage::Vertex);
    }
    if (text == "fragment") {
        return Result<ShaderStage>::Ok(ShaderStage::Fragment);
    }
    if (text == "compute") {
        return Result<ShaderStage>::Ok(ShaderStage::Compute);
    }
    if (text == "raygen") {
        return Result<ShaderStage>::Ok(ShaderStage::RayGeneration);
    }
    if (text == "miss") {
        return Result<ShaderStage>::Ok(ShaderStage::Miss);
    }
    if (text == "closesthit") {
        return Result<ShaderStage>::Ok(ShaderStage::ClosestHit);
    }
    if (text == "anyhit") {
        return Result<ShaderStage>::Ok(ShaderStage::AnyHit);
    }
    if (text == "intersection") {
        return Result<ShaderStage>::Ok(ShaderStage::Intersection);
    }
    if (text == "callable") {
        return Result<ShaderStage>::Ok(ShaderStage::Callable);
    }
    return Result<ShaderStage>::Err(ErrorCode::InvalidData, "unknown shader stage: " + text,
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

[[nodiscard]] auto ExpectedFormatForBackend(rhi::Backend backend) noexcept
    -> rhi::ShaderBytecodeFormat {
    switch (backend) {
    case rhi::Backend::Vulkan:
        return rhi::ShaderBytecodeFormat::Spirv;
    case rhi::Backend::D3D12:
        return rhi::ShaderBytecodeFormat::Dxil;
    }
    return rhi::ShaderBytecodeFormat::Undefined;
}

[[nodiscard]] auto MatchesPackageKey(const ShaderPackage& package, const ShaderId& id,
                                     const std::string& variant, ShaderStage stage) noexcept
    -> bool {
    return package.id == id && package.variant == variant && package.stage == stage;
}

void AddResourceBindingUnique(ShaderPackage& package, ShaderResourceBinding binding) {
    const auto it = std::find_if(
        package.reflection.resources.begin(), package.reflection.resources.end(),
        [&binding](const ShaderResourceBinding& existing) { return existing == binding; });
    if (it == package.reflection.resources.end()) {
        package.reflection.resources.push_back(std::move(binding));
    }
}

void AddPushConstantUnique(ShaderPackage& package, ShaderPushConstantRange range) {
    const auto it = std::find_if(
        package.reflection.pushConstants.begin(), package.reflection.pushConstants.end(),
        [&range](const ShaderPushConstantRange& existing) { return existing == range; });
    if (it == package.reflection.pushConstants.end()) {
        package.reflection.pushConstants.push_back(std::move(range));
    }
}

void AddVertexAttributeUnique(ShaderPackage& package, ShaderVertexAttribute attribute,
                              std::uint32_t stride) {
    package.reflection.vertexInput.stride = stride;
    const auto it = std::find_if(
        package.reflection.vertexInput.attributes.begin(),
        package.reflection.vertexInput.attributes.end(),
        [&attribute](const ShaderVertexAttribute& existing) { return existing == attribute; });
    if (it == package.reflection.vertexInput.attributes.end()) {
        package.reflection.vertexInput.attributes.push_back(std::move(attribute));
    }
}

[[nodiscard]] auto CopyReflectionFromExistingPackage(const std::vector<ShaderPackage>& packages,
                                                     const ShaderId& id, const std::string& variant,
                                                     ShaderStage stage) -> ShaderReflection {
    const auto it =
        std::find_if(packages.begin(), packages.end(), [&id, &variant, stage](const auto& package) {
            return MatchesPackageKey(package, id, variant, stage);
        });
    return it == packages.end() ? ShaderReflection{} : it->reflection;
}

} // namespace

auto ShaderLibrary::LoadFromPackageRoot(const std::filesystem::path& packageRoot)
    -> Result<ShaderLibrary> {
    const std::filesystem::path manifestPath = packageRoot / kPackageManifestName;
    std::ifstream manifest(manifestPath);
    if (!manifest) {
        return Result<ShaderLibrary>::Err(
            ErrorCode::FileNotFound, "missing shader package manifest: " + manifestPath.string(),
            duct::ErrorSubsystem::Rendering);
    }

    ShaderLibrary library;
    library.packageRoot_ = packageRoot;
    std::string line;
    std::uint32_t lineNumber = 0;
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
            if (parts.size() != 2 || parts[1] != "1") {
                return Result<ShaderLibrary>::Err(ErrorCode::InvalidData,
                                                  "unsupported shader package manifest version",
                                                  duct::ErrorSubsystem::Rendering);
            }
            continue;
        }
        if (parts[0] == "package") {
            if (parts.size() != 10) {
                return Result<ShaderLibrary>::Err(ErrorCode::InvalidData,
                                                  "invalid package row at line " +
                                                      std::to_string(lineNumber),
                                                  duct::ErrorSubsystem::Rendering);
            }
            if (parts[9].empty()) {
                return Result<ShaderLibrary>::Err(
                    ErrorCode::InvalidData,
                    "shader package compiler version must not be empty at line " +
                        std::to_string(lineNumber),
                    duct::ErrorSubsystem::Rendering);
            }
            auto major = ParseU32(parts[3], "package major");
            if (major.IsErr()) {
                return Result<ShaderLibrary>::Err(std::move(major).TakeError());
            }
            auto minor = ParseU32(parts[4], "package minor");
            if (minor.IsErr()) {
                return Result<ShaderLibrary>::Err(std::move(minor).TakeError());
            }
            auto stage = ParseStage(parts[5]);
            if (stage.IsErr()) {
                return Result<ShaderLibrary>::Err(std::move(stage).TakeError());
            }
            auto format = ParseFormat(parts[7]);
            if (format.IsErr()) {
                return Result<ShaderLibrary>::Err(std::move(format).TakeError());
            }
            auto bytecode = ReadBinaryFile(packageRoot / parts[8]);
            if (bytecode.IsErr()) {
                return Result<ShaderLibrary>::Err(std::move(bytecode).TakeError());
            }
            ShaderPackage package;
            package.id = ShaderId{parts[1]};
            package.variant = parts[2];
            package.packageVersion =
                ShaderPackageVersion{std::move(major).Unwrap(), std::move(minor).Unwrap()};
            package.stage = stage.Unwrap();
            package.entryPoint = ShaderEntryPointId{parts[6]};
            package.bytecode.format = format.Unwrap();
            package.bytecode.bytes = std::move(bytecode).Unwrap();
            package.bytecode.contentHash = HashBytes(package.bytecode.bytes);
            package.reflection = CopyReflectionFromExistingPackage(library.packages_, package.id,
                                                                   package.variant, package.stage);
            package.sourcePath = parts[8];
            package.compilerVersion = parts[9];
            library.packages_.push_back(std::move(package));
            continue;
        }
        if (parts[0] == "resource") {
            if (parts.size() != 9) {
                return Result<ShaderLibrary>::Err(ErrorCode::InvalidData,
                                                  "invalid resource row at line " +
                                                      std::to_string(lineNumber),
                                                  duct::ErrorSubsystem::Rendering);
            }
            auto stage = ParseStage(parts[3]);
            if (stage.IsErr()) {
                return Result<ShaderLibrary>::Err(std::move(stage).TakeError());
            }
            auto slot = ParseU32(parts[6], "resource slot");
            auto type = ParseBindingType(parts[7]);
            auto stages = ParseStageMask(parts[8]);
            if (slot.IsErr() || type.IsErr() || stages.IsErr()) {
                return Result<ShaderLibrary>::Err(ErrorCode::InvalidData,
                                                  "invalid shader resource binding row",
                                                  duct::ErrorSubsystem::Rendering);
            }
            const ShaderResourceBinding binding{
                .group = BindingGroupId{parts[4]},
                .name = parts[5],
                .slot = slot.Unwrap(),
                .type = type.Unwrap(),
                .stages = stages.Unwrap(),
                .count = 1,
            };
            bool applied = false;
            const ShaderId id{parts[1]};
            const std::string& variant = parts[2];
            const ShaderStage parsedStage = stage.Unwrap();
            for (ShaderPackage& package : library.packages_) {
                if (!MatchesPackageKey(package, id, variant, parsedStage)) {
                    continue;
                }
                applied = true;
                AddResourceBindingUnique(package, binding);
            }
            if (!applied) {
                return Result<ShaderLibrary>::Err(ErrorCode::InvalidData,
                                                  "resource row references missing shader package",
                                                  duct::ErrorSubsystem::Rendering);
            }
            continue;
        }
        if (parts[0] == "push") {
            if (parts.size() != 8) {
                return Result<ShaderLibrary>::Err(ErrorCode::InvalidData,
                                                  "invalid push row at line " +
                                                      std::to_string(lineNumber),
                                                  duct::ErrorSubsystem::Rendering);
            }
            auto stage = ParseStage(parts[3]);
            auto stages = ParseStageMask(parts[5]);
            auto offset = ParseU32(parts[6], "push offset");
            auto size = ParseU32(parts[7], "push size");
            if (stage.IsErr() || stages.IsErr() || offset.IsErr() || size.IsErr()) {
                return Result<ShaderLibrary>::Err(ErrorCode::InvalidData,
                                                  "invalid shader push constant row",
                                                  duct::ErrorSubsystem::Rendering);
            }
            const ShaderPushConstantRange range{
                .name = parts[4],
                .stages = stages.Unwrap(),
                .offset = offset.Unwrap(),
                .size = size.Unwrap(),
            };
            bool applied = false;
            const ShaderId id{parts[1]};
            const std::string& variant = parts[2];
            const ShaderStage parsedStage = stage.Unwrap();
            for (ShaderPackage& package : library.packages_) {
                if (!MatchesPackageKey(package, id, variant, parsedStage)) {
                    continue;
                }
                applied = true;
                AddPushConstantUnique(package, range);
            }
            if (!applied) {
                return Result<ShaderLibrary>::Err(ErrorCode::InvalidData,
                                                  "push row references missing shader package",
                                                  duct::ErrorSubsystem::Rendering);
            }
            continue;
        }
        if (parts[0] == "vertex") {
            if (parts.size() != 9) {
                return Result<ShaderLibrary>::Err(ErrorCode::InvalidData,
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
                return Result<ShaderLibrary>::Err(ErrorCode::InvalidData,
                                                  "invalid shader vertex input row",
                                                  duct::ErrorSubsystem::Rendering);
            }
            const ShaderVertexAttribute attribute{
                .semantic = parts[4],
                .location = location.Unwrap(),
                .format = format.Unwrap(),
                .offset = offset.Unwrap(),
            };
            const std::uint32_t parsedStride = stride.Unwrap();
            bool applied = false;
            const ShaderId id{parts[1]};
            const std::string& variant = parts[2];
            const ShaderStage parsedStage = stage.Unwrap();
            for (ShaderPackage& package : library.packages_) {
                if (!MatchesPackageKey(package, id, variant, parsedStage)) {
                    continue;
                }
                applied = true;
                AddVertexAttributeUnique(package, attribute, parsedStride);
            }
            if (!applied) {
                return Result<ShaderLibrary>::Err(ErrorCode::InvalidData,
                                                  "vertex row references missing shader package",
                                                  duct::ErrorSubsystem::Rendering);
            }
            continue;
        }
        return Result<ShaderLibrary>::Err(ErrorCode::InvalidData,
                                          "unknown shader package manifest row at line " +
                                              std::to_string(lineNumber),
                                          duct::ErrorSubsystem::Rendering);
    }

    if (library.packages_.empty()) {
        return Result<ShaderLibrary>::Err(ErrorCode::InvalidData,
                                          "shader package manifest contains no packages",
                                          duct::ErrorSubsystem::Rendering);
    }
    return Result<ShaderLibrary>::Ok(std::move(library));
}

auto ShaderLibrary::FindVariant(const ShaderVariantKey& key, rhi::Backend backend) const
    -> Result<ShaderPackage> {
    const rhi::ShaderBytecodeFormat expectedFormat = ExpectedFormatForBackend(backend);
    const auto packageStart =
        std::find_if(packages_.begin(), packages_.end(),
                     [&key](const ShaderPackage& package) { return package.id == key.shader; });
    if (packageStart == packages_.end()) {
        return Result<ShaderPackage>::Err(ErrorCode::FileNotFound,
                                          "missing shader package: " + key.shader.value,
                                          duct::ErrorSubsystem::Rendering);
    }
    const auto matches =
        std::count_if(packages_.begin(), packages_.end(), [&key](const ShaderPackage& package) {
            return package.id == key.shader && package.variant == key.variant &&
                   package.entryPoint == key.entryPoint;
        });
    if (matches == 0) {
        return Result<ShaderPackage>::Err(ErrorCode::InvalidData,
                                          "missing shader variant: " + key.shader.value + "/" +
                                              key.variant,
                                          duct::ErrorSubsystem::Rendering);
    }
    const ShaderPackage* selected = nullptr;
    std::size_t backendMatches = 0;
    for (const ShaderPackage& package : packages_) {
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
            std::find_if(packages_.begin(), packages_.end(), [&key](const ShaderPackage& package) {
                return package.id == key.shader && package.variant == key.variant &&
                       package.entryPoint == key.entryPoint;
            });
        auto backendValidation = ValidatePackageForBackend(*variantIt, backend);
        return Result<ShaderPackage>::Err(std::move(backendValidation).TakeError());
    }
    if (backendMatches > 1) {
        return Result<ShaderPackage>::Err(
            ErrorCode::InvalidData,
            "shader variant has multiple stages for backend; use FindVariantStage: " +
                key.shader.value + "/" + key.variant,
            duct::ErrorSubsystem::Rendering);
    }
    auto backendValidation = ValidatePackageForBackend(*selected, backend);
    if (backendValidation.IsErr()) {
        return Result<ShaderPackage>::Err(std::move(backendValidation).TakeError());
    }
    return Result<ShaderPackage>::Ok(*selected);
}

auto ShaderLibrary::FindVariantStage(const ShaderVariantKey& key, ShaderStage stage,
                                     rhi::Backend backend) const -> Result<ShaderPackage> {
    const rhi::ShaderBytecodeFormat expectedFormat = ExpectedFormatForBackend(backend);
    const auto packageStart =
        std::find_if(packages_.begin(), packages_.end(),
                     [&key](const ShaderPackage& package) { return package.id == key.shader; });
    if (packageStart == packages_.end()) {
        return Result<ShaderPackage>::Err(ErrorCode::FileNotFound,
                                          "missing shader package: " + key.shader.value,
                                          duct::ErrorSubsystem::Rendering);
    }
    const ShaderPackage* firstStageMatch = nullptr;
    const ShaderPackage* selected = nullptr;
    std::size_t backendMatches = 0;
    for (const ShaderPackage& package : packages_) {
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
        return Result<ShaderPackage>::Err(ErrorCode::InvalidData,
                                          "missing shader variant stage: " + key.shader.value +
                                              "/" + key.variant,
                                          duct::ErrorSubsystem::Rendering);
    }
    if (backendMatches == 0) {
        auto backendValidation = ValidatePackageForBackend(*firstStageMatch, backend);
        return Result<ShaderPackage>::Err(std::move(backendValidation).TakeError());
    }
    if (backendMatches > 1) {
        return Result<ShaderPackage>::Err(ErrorCode::InvalidData,
                                          "shader variant stage has duplicate backend packages: " +
                                              key.shader.value + "/" + key.variant,
                                          duct::ErrorSubsystem::Rendering);
    }
    auto backendValidation = ValidatePackageForBackend(*selected, backend);
    if (backendValidation.IsErr()) {
        return Result<ShaderPackage>::Err(std::move(backendValidation).TakeError());
    }
    return Result<ShaderPackage>::Ok(*selected);
}

} // namespace duct::shader
