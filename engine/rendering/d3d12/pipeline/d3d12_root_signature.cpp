#include "engine/rendering/d3d12/d3d12_root_signature.h"

#include "engine/core/error/assert.h"
#include "engine/core/error/result_macros.h"
#include "engine/rendering/d3d12/d3d12_debug.h"
#include "engine/rendering/d3d12/d3d12_device_lost.h"

#include <algorithm>
#include <iterator>
#include <limits>
#include <string>
#include <unordered_map>
#include <utility>

namespace duct::rhi::d3d12 {

namespace {

constexpr std::uint32_t kRootSignatureDwordBudget = 64;

[[nodiscard]] auto BlobMessage(ID3DBlob* blob) -> std::string {
    if (blob == nullptr || blob->GetBufferPointer() == nullptr || blob->GetBufferSize() == 0) {
        return {};
    }
    return std::string(static_cast<const char*>(blob->GetBufferPointer()), blob->GetBufferSize());
}

[[nodiscard]] auto ToDescriptorRangeType(BindingType type, bool sampler) noexcept
    -> D3D12_DESCRIPTOR_RANGE_TYPE {
    if (sampler)
        return D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER;
    switch (type) {
    case BindingType::UniformBuffer:
        return D3D12_DESCRIPTOR_RANGE_TYPE_CBV;
    case BindingType::StorageBuffer:
    case BindingType::StorageTexture:
        return D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
    case BindingType::ReadOnlyStorageBuffer:
    case BindingType::AccelerationStructure:
    case BindingType::CombinedImageSampler:
    case BindingType::SampledTexture:
        return D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    case BindingType::Sampler:
        return D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER;
    }
    ::duct::Fatal("RootSignature", "unknown descriptor binding type");
}

[[nodiscard]] auto ToShaderVisibility(ShaderStageMask stages) noexcept -> D3D12_SHADER_VISIBILITY {
    if (stages == ShaderStageMask::Vertex) {
        return D3D12_SHADER_VISIBILITY_VERTEX;
    }
    if (stages == ShaderStageMask::Fragment) {
        return D3D12_SHADER_VISIBILITY_PIXEL;
    }
    return D3D12_SHADER_VISIBILITY_ALL;
}

[[nodiscard]] auto ExpectedBindingType(ShaderResourceKind kind) -> Result<BindingType> {
    switch (kind) {
    case ShaderResourceKind::StorageTexture:
        return Result<BindingType>::Ok(BindingType::StorageTexture);
    case ShaderResourceKind::StorageBuffer:
        return Result<BindingType>::Ok(BindingType::StorageBuffer);
    case ShaderResourceKind::ReadOnlyStorageBuffer:
        return Result<BindingType>::Ok(BindingType::ReadOnlyStorageBuffer);
    case ShaderResourceKind::AccelerationStructure:
        return Result<BindingType>::Ok(BindingType::AccelerationStructure);
    case ShaderResourceKind::ConstantBuffer:
        return Result<BindingType>::Ok(BindingType::UniformBuffer);
    case ShaderResourceKind::TextureSrv:
        return Result<BindingType>::Ok(BindingType::SampledTexture);
    case ShaderResourceKind::Sampler:
        return Result<BindingType>::Ok(BindingType::Sampler);
    }
    return Result<BindingType>::Err(ErrorCode::InvalidData,
                                    "D3D12 reflection contains an unknown resource kind",
                                    duct::ErrorSubsystem::Rendering);
}

[[nodiscard]] auto ShaderResourceKindName(ShaderResourceKind kind) noexcept -> std::string_view {
    switch (kind) {
    case ShaderResourceKind::StorageTexture:
        return "storage-texture";
    case ShaderResourceKind::StorageBuffer:
        return "storage-buffer";
    case ShaderResourceKind::ReadOnlyStorageBuffer:
        return "read-only-storage-buffer";
    case ShaderResourceKind::AccelerationStructure:
        return "acceleration-structure";
    case ShaderResourceKind::ConstantBuffer:
        return "constant-buffer";
    case ShaderResourceKind::TextureSrv:
        return "texture-srv";
    case ShaderResourceKind::Sampler:
        return "sampler";
    }
    return "unknown";
}

[[nodiscard]] auto FindBinding(const BindGroupLayoutDesc& layout, std::uint32_t binding)
    -> const BindGroupLayoutEntry* {
    const auto it = std::find_if(
        layout.bindings.begin(), layout.bindings.end(),
        [binding](const BindGroupLayoutEntry& entry) { return entry.binding == binding; });
    return it == layout.bindings.end() ? nullptr : &(*it);
}

[[nodiscard]] auto FindRootConstant(const RootSignaturePlan& plan, std::uint32_t space,
                                    std::uint32_t shaderRegister) -> const RootConstantRange* {
    const auto it =
        std::find_if(plan.rootConstants.begin(), plan.rootConstants.end(), [&](const auto& range) {
            return range.registerSpace == space && range.shaderRegister == shaderRegister;
        });
    return it == plan.rootConstants.end() ? nullptr : &(*it);
}

[[nodiscard]] auto
ValidateReflectionAgainstLayouts(std::span<const BindGroupLayoutDesc> layouts,
                                 std::span<const PushConstantRange> pushConstantRanges,
                                 const ShaderReflection& reflection) -> Result<void> {
    for (const ShaderResourceBinding& resource : reflection.resources) {
        if (resource.space >= layouts.size()) {
            const std::size_t pushConstantIndex =
                static_cast<std::size_t>(resource.space) - layouts.size();
            if (resource.kind == ShaderResourceKind::ConstantBuffer && resource.bindPoint == 0 &&
                resource.count == 1 && pushConstantIndex < pushConstantRanges.size()) {
                if (!HasAllFlags(pushConstantRanges[pushConstantIndex].stages, resource.stages)) {
                    return Result<void>::Err(
                        ErrorCode::InvalidData,
                        "D3D12 reflection push constant stage is not visible in RHI pipeline "
                        "layout",
                        duct::ErrorSubsystem::Rendering);
                }
                continue;
            }
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "D3D12 reflection resource references a register space without a bind group",
                duct::ErrorSubsystem::Rendering);
        }

        const BindGroupLayoutEntry* entry =
            FindBinding(layouts[resource.space], resource.bindPoint);
        if (entry == nullptr) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "D3D12 reflection resource has no matching RHI binding",
                                     duct::ErrorSubsystem::Rendering);
        }

        auto expectedType = ExpectedBindingType(resource.kind);
        if (expectedType.IsErr()) {
            return Result<void>::Err(std::move(expectedType).TakeError());
        }
        const auto type = expectedType.Unwrap();
        const bool combined = entry->type == BindingType::CombinedImageSampler &&
                              (type == BindingType::Sampler || type == BindingType::SampledTexture);
        if (entry->type != type && !combined) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "D3D12 reflection resource type does not match RHI bind group layout",
                duct::ErrorSubsystem::Rendering);
        }
        if (entry->count != resource.count) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "D3D12 reflection resource count does not match RHI bind group layout",
                duct::ErrorSubsystem::Rendering);
        }
        if (!HasAllFlags(entry->stages, resource.stages)) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "D3D12 reflection resource stage is not visible in RHI bind group layout",
                duct::ErrorSubsystem::Rendering);
        }
    }
    return Result<void>::Ok();
}

void AppendRootConstant(RootSignaturePlan& plan, std::uint32_t registerSpace,
                        const PushConstantRange& range) {
    RootConstantRange rootConstant;
    rootConstant.rootParameterIndex =
        static_cast<std::uint32_t>(plan.tables.size() + plan.rootConstants.size());
    rootConstant.shaderRegister = 0;
    rootConstant.registerSpace = registerSpace;
    rootConstant.offsetBytes = range.offset;
    rootConstant.sizeBytes = range.size;
    rootConstant.dwordCount = range.size / 4;
    rootConstant.stages = range.stages;
    plan.rootConstants.push_back(rootConstant);
}

[[nodiscard]] auto SerializeRootSignature(const RootSignaturePlan& plan)
    -> Result<Microsoft::WRL::ComPtr<ID3DBlob>> {
    std::vector<std::vector<D3D12_DESCRIPTOR_RANGE1>> ranges(plan.tables.size());
    std::vector<D3D12_ROOT_PARAMETER1> parameters(plan.tables.size() + plan.rootConstants.size());

    for (std::size_t i = 0; i < plan.tables.size(); ++i) {
        const auto& rootTable = plan.tables[i];
        const auto& table = (*rootTable.group)[rootTable.groupTableIndex];
        auto& native = ranges[i];
        std::uint32_t offset = 0;
        for (const auto& entry : table.bindings) {
            const auto kind = ToDescriptorRangeType(entry.type, table.sampler);
            const bool indexed = table.mode == DescriptorLayoutMode::Indexed;
            auto flags = kind == D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER
                             ? D3D12_DESCRIPTOR_RANGE_FLAG_NONE
                         : kind == D3D12_DESCRIPTOR_RANGE_TYPE_UAV
                             ? D3D12_DESCRIPTOR_RANGE_FLAG_DATA_VOLATILE
                             : D3D12_DESCRIPTOR_RANGE_FLAG_DATA_STATIC_WHILE_SET_AT_EXECUTE;
            if (indexed)
                flags |= D3D12_DESCRIPTOR_RANGE_FLAG_DESCRIPTORS_VOLATILE;
            if (!indexed && !native.empty() && native.back().RangeType == kind &&
                entry.binding - native.back().BaseShaderRegister == native.back().NumDescriptors) {
                native.back().NumDescriptors += entry.count;
            } else {
                native.push_back({
                    .RangeType = kind,
                    .NumDescriptors = entry.count,
                    .BaseShaderRegister = entry.binding,
                    .RegisterSpace = rootTable.groupIndex,
                    .Flags = flags,
                    .OffsetInDescriptorsFromTableStart = offset,
                });
            }
            offset += entry.count;
        }
        auto& parameter = parameters[rootTable.rootParameterIndex];
        parameter.ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        parameter.ShaderVisibility = ToShaderVisibility(table.stages);
        parameter.DescriptorTable.NumDescriptorRanges = static_cast<UINT>(native.size());
        parameter.DescriptorTable.pDescriptorRanges = native.data();
    }

    for (const RootConstantRange& rootConstant : plan.rootConstants) {
        D3D12_ROOT_PARAMETER1& parameter = parameters[rootConstant.rootParameterIndex];
        parameter.ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        parameter.ShaderVisibility = ToShaderVisibility(rootConstant.stages);
        parameter.Constants.ShaderRegister = rootConstant.shaderRegister;
        parameter.Constants.RegisterSpace = rootConstant.registerSpace;
        parameter.Constants.Num32BitValues = rootConstant.dwordCount;
    }

    D3D12_VERSIONED_ROOT_SIGNATURE_DESC desc{};
    desc.Version = D3D_ROOT_SIGNATURE_VERSION_1_1;
    desc.Desc_1_1.NumParameters = static_cast<UINT>(parameters.size());
    desc.Desc_1_1.pParameters = parameters.empty() ? nullptr : parameters.data();
    desc.Desc_1_1.NumStaticSamplers = 0;
    desc.Desc_1_1.pStaticSamplers = nullptr;
    desc.Desc_1_1.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;

    Microsoft::WRL::ComPtr<ID3DBlob> signature;
    Microsoft::WRL::ComPtr<ID3DBlob> errors;
    const HRESULT result = D3D12SerializeVersionedRootSignature(&desc, signature.GetAddressOf(),
                                                                errors.GetAddressOf());
    if (FAILED(result)) {
        Error error =
            MakeError("D3D12SerializeVersionedRootSignature", result, ErrorCode::InvalidData);
        std::string errorText = BlobMessage(errors.Get());
        if (!errorText.empty()) {
            error = std::move(error).WithContext("root signature compiler diagnostics " +
                                                 std::move(errorText));
        }
        return Result<Microsoft::WRL::ComPtr<ID3DBlob>>::Err(std::move(error));
    }

    return Result<Microsoft::WRL::ComPtr<ID3DBlob>>::Ok(std::move(signature));
}

} // namespace

auto BuildBindGroupTablePlan(const BindGroupLayoutDesc& desc)
    -> Result<std::shared_ptr<const BindGroupTablePlan>> {
    auto plan = std::make_shared<BindGroupTablePlan>();
    std::vector<BindGroupLayoutEntry> ordered(desc.bindings.begin(), desc.bindings.end());
    std::ranges::sort(ordered, {}, &BindGroupLayoutEntry::binding);
    for (const auto& entry : ordered) {
        for (bool sampler : {false, true}) {
            if (entry.type != BindingType::CombinedImageSampler &&
                sampler != (entry.type == BindingType::Sampler))
                continue;
            auto table = std::ranges::find_if(*plan, [&](const auto& candidate) {
                return candidate.stages == entry.stages && candidate.sampler == sampler;
            });
            if (table == plan->end()) {
                plan->push_back({.stages = entry.stages, .sampler = sampler, .mode = desc.mode});
                table = std::prev(plan->end());
            }
            if (entry.count >
                (std::numeric_limits<std::uint32_t>::max)() - table->descriptorCount) {
                return Result<std::shared_ptr<const BindGroupTablePlan>>::Err(
                    ErrorCode::InvalidData, "D3D12 table descriptor count overflows",
                    ErrorSubsystem::Rendering);
            }
            table->bindings.push_back(entry);
            table->descriptorCount += entry.count;
        }
    }
    if (desc.mode == DescriptorLayoutMode::Conventional) {
        // AllocateBindGroup appends the view tables first, then the sampler-only bindings
        // in declaration order. Combined bindings use the same logical slots in both tables.
        std::size_t nextSlot = 0;
        std::unordered_map<std::uint32_t, std::size_t> samplerBases;
        for (auto& table : *plan) {
            if (table.sampler)
                continue;
            for (const auto& binding : table.bindings) {
                table.bindingSlotBases.push_back(nextSlot);
                if (binding.type == BindingType::CombinedImageSampler)
                    samplerBases.emplace(binding.binding, nextSlot);
                nextSlot += binding.count;
            }
        }
        for (const auto& binding : desc.bindings) {
            if (binding.type == BindingType::Sampler) {
                samplerBases.emplace(binding.binding, nextSlot);
                nextSlot += binding.count;
            }
        }
        for (auto& table : *plan) {
            if (table.sampler)
                for (const auto& binding : table.bindings)
                    table.bindingSlotBases.push_back(samplerBases.at(binding.binding));
        }
    }
    return Result<std::shared_ptr<const BindGroupTablePlan>>::Ok(std::move(plan));
}

auto BuildRootSignaturePlan(const RootSignatureDesc& desc) -> Result<RootSignaturePlan> {
    for (const BindGroupLayoutDesc& layout : desc.bindGroupLayouts) {
        DUCT_TRY(Validate(layout));
    }

    const PipelineLayoutDesc layoutValidationDesc{
        .pushConstantRanges = desc.pushConstantRanges,
        .debugName = desc.debugName,
    };
    DUCT_TRY(Validate(layoutValidationDesc));

    for (const ShaderReflection& reflection : desc.shaderReflections) {
        auto validation = ValidateReflectionAgainstLayouts(desc.bindGroupLayouts,
                                                           desc.pushConstantRanges, reflection);
        if (validation.IsErr()) {
            return Result<RootSignaturePlan>::Err(std::move(validation).TakeError());
        }
    }

    RootSignaturePlan plan;
    plan.maxBindGroups = static_cast<std::uint32_t>(desc.bindGroupLayouts.size());
    plan.maxPushConstantBytes = 0;

    for (std::uint32_t groupIndex = 0; groupIndex < desc.bindGroupLayouts.size(); ++groupIndex) {
        std::shared_ptr<const BindGroupTablePlan> group;
        if (desc.groupTables.empty()) {
            DUCT_TRY_ASSIGN(group, BuildBindGroupTablePlan(desc.bindGroupLayouts[groupIndex]));
        } else {
            group = desc.groupTables[groupIndex];
        }
        for (std::uint32_t i = 0; i < group->size(); ++i) {
            plan.tables.push_back(
                {.groupIndex = groupIndex,
                 .groupTableIndex = i,
                 .rootParameterIndex = static_cast<std::uint32_t>(plan.tables.size()),
                 .group = group});
        }
    }

    for (std::uint32_t rangeIndex = 0; rangeIndex < desc.pushConstantRanges.size(); ++rangeIndex) {
        const PushConstantRange& range = desc.pushConstantRanges[rangeIndex];
        const std::uint32_t registerSpace = plan.maxBindGroups + rangeIndex;
        AppendRootConstant(plan, registerSpace, range);
        const std::uint32_t rangeEnd = range.offset + range.size;
        plan.maxPushConstantBytes = (std::max)(plan.maxPushConstantBytes, rangeEnd);
    }

    plan.rootDwordCost = static_cast<std::uint32_t>(plan.tables.size());
    for (const RootConstantRange& rootConstant : plan.rootConstants) {
        plan.rootDwordCost += rootConstant.dwordCount;
    }
    if (plan.rootDwordCost > kRootSignatureDwordBudget) {
        return Result<RootSignaturePlan>::Err(ErrorCode::InvalidData,
                                              "D3D12 root signature exceeds 64 DWORD budget",
                                              duct::ErrorSubsystem::Rendering);
    }

    for (const ShaderReflection& reflection : desc.shaderReflections) {
        DUCT_TRY(ValidateRootSignatureCompatibility(plan, reflection));
    }

    return Result<RootSignaturePlan>::Ok(std::move(plan));
}

auto ValidateRootSignatureCompatibility(const RootSignaturePlan& plan,
                                        const ShaderReflection& reflection) -> Result<void> {
    for (const ShaderResourceBinding& resource : reflection.resources) {
        DUCT_TRY_ASSIGN(auto type, ExpectedBindingType(resource.kind));
        const BindGroupLayoutEntry* entry = nullptr;
        const bool sampler = resource.kind == ShaderResourceKind::Sampler;
        for (const auto& rootTable : plan.tables) {
            if (rootTable.groupIndex != resource.space)
                continue;
            const auto& table = (*rootTable.group)[rootTable.groupTableIndex];
            if (table.sampler != sampler)
                continue;
            entry = FindBinding({.bindings = table.bindings}, resource.bindPoint);
            if (entry)
                break;
        }
        if (entry == nullptr) {
            const RootConstantRange* rootConstant =
                FindRootConstant(plan, resource.space, resource.bindPoint);
            if (rootConstant == nullptr) {
                std::string message = "D3D12 root signature does not cover shader reflection";
                message += " resource '";
                message += resource.name;
                message += "' (kind=";
                message += ShaderResourceKindName(resource.kind);
                message += ", register=";
                message += std::to_string(resource.bindPoint);
                message += ", space=";
                message += std::to_string(resource.space);
                message += ", count=";
                message += std::to_string(resource.count);
                message += ", entry=";
                message += reflection.entryPoint;
                message += ")";
                return Result<void>::Err(ErrorCode::InvalidData, std::move(message),
                                         duct::ErrorSubsystem::Rendering);
            }
            if (resource.kind != ShaderResourceKind::ConstantBuffer || resource.count != 1) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "D3D12 root signature push constant reflection must be a single cbuffer",
                    duct::ErrorSubsystem::Rendering);
            }
            if (!HasAllFlags(rootConstant->stages, resource.stages)) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "D3D12 root signature shader visibility mismatch",
                                         duct::ErrorSubsystem::Rendering);
            }
            continue;
        }
        const bool combined = entry->type == BindingType::CombinedImageSampler &&
                              (type == BindingType::Sampler || type == BindingType::SampledTexture);
        if (entry->count != resource.count || (entry->type != type && !combined)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "D3D12 root signature descriptor type or count mismatch",
                                     duct::ErrorSubsystem::Rendering);
        }
        if (entry->sampledView == SampledViewClass::Float2D &&
            (resource.dimension != D3D_SRV_DIMENSION_TEXTURE2D ||
             (resource.returnType != D3D_RETURN_TYPE_FLOAT &&
              resource.returnType != D3D_RETURN_TYPE_UNORM &&
              resource.returnType != D3D_RETURN_TYPE_SNORM))) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "D3D12 Float2D table requires float-sampled Texture2D reflection",
                ErrorSubsystem::Rendering);
        }
        if (!HasAllFlags(entry->stages, resource.stages)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "D3D12 root signature shader visibility mismatch",
                                     duct::ErrorSubsystem::Rendering);
        }
    }
    return Result<void>::Ok();
}

RootSignature::RootSignature(Microsoft::WRL::ComPtr<ID3D12RootSignature> rootSignature,
                             RootSignaturePlan plan, core::Sha256Digest digest)
    : rootSignature_(std::move(rootSignature)), plan_(std::move(plan)), digest_(digest) {}

auto RootSignature::Create(ID3D12Device& device, const RootSignatureDesc& desc)
    -> Result<RootSignature> {
    auto planResult = BuildRootSignaturePlan(desc);
    if (planResult.IsErr()) {
        return Result<RootSignature>::Err(std::move(planResult).TakeError());
    }
    RootSignaturePlan plan = std::move(planResult).Unwrap();

    auto blobResult = SerializeRootSignature(plan);
    if (blobResult.IsErr()) {
        return Result<RootSignature>::Err(std::move(blobResult).TakeError());
    }
    Microsoft::WRL::ComPtr<ID3DBlob> blob = std::move(blobResult).Unwrap();

    Microsoft::WRL::ComPtr<ID3D12RootSignature> rootSignature;
    const HRESULT result =
        device.CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(),
                                   IID_PPV_ARGS(rootSignature.GetAddressOf()));
    if (FAILED(result)) {
        return Result<RootSignature>::Err(MakeError("ID3D12Device::CreateRootSignature", result));
    }
    SetObjectName(*rootSignature.Get(), desc.debugName, desc.enableDebugLabels);

    const auto digest = core::Sha256(
        {static_cast<const std::byte*>(blob->GetBufferPointer()), blob->GetBufferSize()});
    return Result<RootSignature>::Ok(
        RootSignature(std::move(rootSignature), std::move(plan), digest));
}

} // namespace duct::rhi::d3d12
