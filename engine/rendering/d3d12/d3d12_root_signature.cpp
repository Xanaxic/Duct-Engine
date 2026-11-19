#include "d3d12_root_signature.h"

#include "d3d12_debug.h"
#include "d3d12_device_lost.h"
#include "engine/core/error/assert.h"
#include "engine/core/error/result_macros.h"

#include <algorithm>
#include <array>
#include <string>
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

[[nodiscard]] auto ToDescriptorRangeType(RootDescriptorTableKind kind) noexcept
    -> D3D12_DESCRIPTOR_RANGE_TYPE {
    switch (kind) {
    case RootDescriptorTableKind::Cbv:
        return D3D12_DESCRIPTOR_RANGE_TYPE_CBV;
    case RootDescriptorTableKind::Uav:
        return D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
    case RootDescriptorTableKind::Srv:
        return D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    case RootDescriptorTableKind::Sampler:
        return D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER;
    }
    ::duct::Fatal("RootSignature", "unknown descriptor table kind");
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
    case ShaderResourceKind::StorageBuffer:
        return Result<BindingType>::Ok(BindingType::StorageBuffer);
    case ShaderResourceKind::ReadOnlyStorageBuffer:
        return Result<BindingType>::Ok(BindingType::ReadOnlyStorageBuffer);
    case ShaderResourceKind::ConstantBuffer:
        return Result<BindingType>::Ok(BindingType::UniformBuffer);
    case ShaderResourceKind::TextureSrv:
    case ShaderResourceKind::Sampler:
        return Result<BindingType>::Ok(BindingType::CombinedImageSampler);
    }
    return Result<BindingType>::Err(ErrorCode::InvalidData,
                                    "D3D12 reflection contains an unknown resource kind",
                                    duct::ErrorSubsystem::Rendering);
}

[[nodiscard]] auto ShaderResourceKindName(ShaderResourceKind kind) noexcept -> std::string_view {
    switch (kind) {
    case ShaderResourceKind::StorageBuffer:
        return "storage-buffer";
    case ShaderResourceKind::ReadOnlyStorageBuffer:
        return "read-only-storage-buffer";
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

[[nodiscard]] auto FindTable(const RootSignaturePlan& plan, RootDescriptorTableKind kind,
                             std::uint32_t space, std::uint32_t shaderRegister)
    -> const RootDescriptorTable* {
    const auto it = std::find_if(plan.tables.begin(), plan.tables.end(), [&](const auto& table) {
        return table.kind == kind && table.registerSpace == space &&
               shaderRegister >= table.shaderRegister &&
               shaderRegister - table.shaderRegister <
                   (table.consecutiveBindings ? table.descriptorCount : 1U);
    });
    return it == plan.tables.end() ? nullptr : &(*it);
}

[[nodiscard]] auto FindRootConstant(const RootSignaturePlan& plan, std::uint32_t space,
                                    std::uint32_t shaderRegister) -> const RootConstantRange* {
    const auto it =
        std::find_if(plan.rootConstants.begin(), plan.rootConstants.end(), [&](const auto& range) {
            return range.registerSpace == space && range.shaderRegister == shaderRegister;
        });
    return it == plan.rootConstants.end() ? nullptr : &(*it);
}

[[nodiscard]] auto TableKindForResource(ShaderResourceKind kind)
    -> Result<RootDescriptorTableKind> {
    switch (kind) {
    case ShaderResourceKind::StorageBuffer:
        return Result<RootDescriptorTableKind>::Ok(RootDescriptorTableKind::Uav);
    case ShaderResourceKind::ConstantBuffer:
        return Result<RootDescriptorTableKind>::Ok(RootDescriptorTableKind::Cbv);
    case ShaderResourceKind::TextureSrv:
    case ShaderResourceKind::ReadOnlyStorageBuffer:
        return Result<RootDescriptorTableKind>::Ok(RootDescriptorTableKind::Srv);
    case ShaderResourceKind::Sampler:
        return Result<RootDescriptorTableKind>::Ok(RootDescriptorTableKind::Sampler);
    }
    return Result<RootDescriptorTableKind>::Err(
        ErrorCode::InvalidData, "D3D12 reflection contains an unknown resource kind",
        duct::ErrorSubsystem::Rendering);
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
        if (entry->type != expectedType.Unwrap()) {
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

void AppendTable(RootSignaturePlan& plan, RootDescriptorTableKind kind, std::uint32_t groupIndex,
                 const BindGroupLayoutEntry& entry) {
    RootDescriptorTable table;
    table.kind = kind;
    table.rootParameterIndex =
        static_cast<std::uint32_t>(plan.tables.size() + plan.rootConstants.size());
    table.groupIndex = groupIndex;
    table.binding = entry.binding;
    table.registerSpace = groupIndex;
    table.shaderRegister = entry.binding;
    table.descriptorCount = entry.count;
    table.stages = entry.stages;
    plan.tables.push_back(table);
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
    std::vector<D3D12_DESCRIPTOR_RANGE1> ranges(plan.tables.size());
    std::vector<D3D12_ROOT_PARAMETER1> parameters(plan.tables.size() + plan.rootConstants.size());

    for (std::size_t i = 0; i < plan.tables.size(); ++i) {
        const RootDescriptorTable& table = plan.tables[i];
        D3D12_ROOT_PARAMETER1& parameter = parameters[table.rootParameterIndex];

        ranges[i].RangeType = ToDescriptorRangeType(table.kind);
        ranges[i].NumDescriptors = table.descriptorCount;
        ranges[i].BaseShaderRegister = table.shaderRegister;
        ranges[i].RegisterSpace = table.registerSpace;
        ranges[i].Flags = table.kind == RootDescriptorTableKind::Sampler
                              ? D3D12_DESCRIPTOR_RANGE_FLAG_NONE
                              : D3D12_DESCRIPTOR_RANGE_FLAG_DATA_STATIC_WHILE_SET_AT_EXECUTE;
        ranges[i].OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;

        parameter.ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        parameter.ShaderVisibility = ToShaderVisibility(table.stages);
        parameter.DescriptorTable.NumDescriptorRanges = 1;
        parameter.DescriptorTable.pDescriptorRanges = &ranges[i];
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

auto FramePixelSrvCount(std::span<const BindGroupLayoutEntry> bindings) noexcept -> std::uint32_t {
    using Type = BindingType;
    constexpr auto pixel = ShaderStageMask::Fragment;
    constexpr std::array types{Type::UniformBuffer,        Type::UniformBuffer,
                               Type::CombinedImageSampler, Type::CombinedImageSampler,
                               Type::CombinedImageSampler, Type::ReadOnlyStorageBuffer,
                               Type::CombinedImageSampler};
    // The clustered scene Frame layout has t2–t5; a scalar atlas at t6 extends the same run.
    if (bindings.size() != types.size() - 1 && bindings.size() != types.size()) {
        return 0;
    }
    for (const auto& entry : bindings) {
        if (entry.binding >= bindings.size() || entry.count != 1 ||
            entry.type != types[entry.binding] ||
            entry.stages != (entry.binding == 0 ? ShaderStageMask::Vertex | pixel : pixel)) {
            return 0;
        }
    }
    return static_cast<std::uint32_t>(bindings.size()) - kFirstFramePixelSrvBinding;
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
        const auto bindings = desc.bindGroupLayouts[groupIndex].bindings;
        const auto frameSrvs = groupIndex == 0 ? FramePixelSrvCount(bindings) : 0U;
        for (const BindGroupLayoutEntry& entry : bindings) {
            if (frameSrvs != 0 && entry.binding >= kFirstFramePixelSrvBinding) {
                if (entry.binding == kFirstFramePixelSrvBinding) {
                    AppendTable(plan, RootDescriptorTableKind::Srv, groupIndex, entry);
                    plan.tables.back().descriptorCount = frameSrvs;
                    plan.tables.back().consecutiveBindings = true;
                }
                if (entry.type == BindingType::CombinedImageSampler) {
                    AppendTable(plan, RootDescriptorTableKind::Sampler, groupIndex, entry);
                }
                continue;
            }
            switch (entry.type) {
            case BindingType::StorageBuffer:
                AppendTable(plan, RootDescriptorTableKind::Uav, groupIndex, entry);
                break;
            case BindingType::ReadOnlyStorageBuffer:
                AppendTable(plan, RootDescriptorTableKind::Srv, groupIndex, entry);
                break;
            case BindingType::UniformBuffer:
                AppendTable(plan, RootDescriptorTableKind::Cbv, groupIndex, entry);
                break;
            case BindingType::CombinedImageSampler:
                AppendTable(plan, RootDescriptorTableKind::Srv, groupIndex, entry);
                AppendTable(plan, RootDescriptorTableKind::Sampler, groupIndex, entry);
                break;
            }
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
        auto tableKind = TableKindForResource(resource.kind);
        if (tableKind.IsErr()) {
            return Result<void>::Err(std::move(tableKind).TakeError());
        }

        const RootDescriptorTable* table =
            FindTable(plan, tableKind.Unwrap(), resource.space, resource.bindPoint);
        if (table == nullptr) {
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
        if ((table->consecutiveBindings ? 1U : table->descriptorCount) != resource.count) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "D3D12 root signature descriptor count mismatch",
                                     duct::ErrorSubsystem::Rendering);
        }
        if (!HasAllFlags(table->stages, resource.stages)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "D3D12 root signature shader visibility mismatch",
                                     duct::ErrorSubsystem::Rendering);
        }
    }
    return Result<void>::Ok();
}

RootSignature::RootSignature(Microsoft::WRL::ComPtr<ID3D12RootSignature> rootSignature,
                             RootSignaturePlan plan)
    : rootSignature_(std::move(rootSignature)), plan_(std::move(plan)) {}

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

    return Result<RootSignature>::Ok(RootSignature(std::move(rootSignature), std::move(plan)));
}

} // namespace duct::rhi::d3d12
