#include "d3d12_pipeline.h"

#include "d3d12_debug.h"

#include "engine/core/error/assert.h"

#include <algorithm>
#include <cstdio>
#include <limits>
#include <string>
#include <utility>

namespace duct::rhi::d3d12 {

namespace {

[[nodiscard]] auto HResultMessage(const char* operation, HRESULT result) -> std::string {
    char buffer[176]{};
    std::snprintf(buffer, sizeof(buffer), "%s failed (HRESULT=0x%08X)", operation,
                  static_cast<unsigned int>(static_cast<unsigned long>(result)));
    return std::string(buffer);
}

[[nodiscard]] auto ToDxgiFormat(Format format) noexcept -> DXGI_FORMAT {
    switch (format) {
    case Format::B8G8R8A8_UNorm:
        return DXGI_FORMAT_B8G8R8A8_UNORM;
    case Format::R8G8B8A8_UNorm:
        return DXGI_FORMAT_R8G8B8A8_UNORM;
    case Format::B8G8R8A8_SRGB:
        return DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
    case Format::R8G8B8A8_SRGB:
        return DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    case Format::R16G16B16A16_SFloat:
        return DXGI_FORMAT_R16G16B16A16_FLOAT;
    case Format::R16G16_SFloat:
        return DXGI_FORMAT_R16G16_FLOAT;
    case Format::D32_SFloat:
        return DXGI_FORMAT_D32_FLOAT;
    case Format::D16_UNorm:
        return DXGI_FORMAT_D16_UNORM;
    case Format::Undefined:
        break;
    }
    return DXGI_FORMAT_UNKNOWN;
}

[[nodiscard]] auto ToDxgiVertexFormat(VertexFormat format) noexcept -> DXGI_FORMAT {
    switch (format) {
    case VertexFormat::Float32:
        return DXGI_FORMAT_R32_FLOAT;
    case VertexFormat::Float32x2:
        return DXGI_FORMAT_R32G32_FLOAT;
    case VertexFormat::Float32x3:
        return DXGI_FORMAT_R32G32B32_FLOAT;
    case VertexFormat::Float32x4:
        return DXGI_FORMAT_R32G32B32A32_FLOAT;
    case VertexFormat::Undefined:
        break;
    }
    return DXGI_FORMAT_UNKNOWN;
}

[[nodiscard]] auto IsValidPrimitiveTopology(PrimitiveTopology topology) noexcept -> bool {
    switch (topology) {
    case PrimitiveTopology::TriangleList:
    case PrimitiveTopology::LineList:
        return true;
    }
    return false;
}

[[nodiscard]] auto ToD3D12TopologyType(PrimitiveTopology topology) noexcept
    -> D3D12_PRIMITIVE_TOPOLOGY_TYPE {
    switch (topology) {
    case PrimitiveTopology::TriangleList:
        return D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    case PrimitiveTopology::LineList:
        return D3D12_PRIMITIVE_TOPOLOGY_TYPE_LINE;
    }
    ::duct::Fatal("D3D12GraphicsPipeline", "unknown primitive topology");
}

[[nodiscard]] auto IsValidCompareOp(CompareOp op) noexcept -> bool {
    switch (op) {
    case CompareOp::Never:
    case CompareOp::Less:
    case CompareOp::Equal:
    case CompareOp::LessOrEqual:
    case CompareOp::Greater:
    case CompareOp::NotEqual:
    case CompareOp::GreaterOrEqual:
    case CompareOp::Always:
        return true;
    }
    return false;
}

[[nodiscard]] auto ToD3D12CompareFunc(CompareOp op) noexcept -> D3D12_COMPARISON_FUNC {
    switch (op) {
    case CompareOp::Never:
        return D3D12_COMPARISON_FUNC_NEVER;
    case CompareOp::Less:
        return D3D12_COMPARISON_FUNC_LESS;
    case CompareOp::Equal:
        return D3D12_COMPARISON_FUNC_EQUAL;
    case CompareOp::LessOrEqual:
        return D3D12_COMPARISON_FUNC_LESS_EQUAL;
    case CompareOp::Greater:
        return D3D12_COMPARISON_FUNC_GREATER;
    case CompareOp::NotEqual:
        return D3D12_COMPARISON_FUNC_NOT_EQUAL;
    case CompareOp::GreaterOrEqual:
        return D3D12_COMPARISON_FUNC_GREATER_EQUAL;
    case CompareOp::Always:
        return D3D12_COMPARISON_FUNC_ALWAYS;
    }
    ::duct::Fatal("D3D12GraphicsPipeline", "unknown compare operation");
}

[[nodiscard]] auto IsValidBlendFactor(BlendFactor factor) noexcept -> bool {
    switch (factor) {
    case BlendFactor::Zero:
    case BlendFactor::One:
    case BlendFactor::SrcAlpha:
    case BlendFactor::OneMinusSrcAlpha:
    case BlendFactor::DstAlpha:
    case BlendFactor::OneMinusDstAlpha:
    case BlendFactor::SrcColor:
    case BlendFactor::OneMinusSrcColor:
    case BlendFactor::DstColor:
    case BlendFactor::OneMinusDstColor:
        return true;
    }
    return false;
}

[[nodiscard]] auto ToD3D12Blend(BlendFactor factor) noexcept -> D3D12_BLEND {
    switch (factor) {
    case BlendFactor::Zero:
        return D3D12_BLEND_ZERO;
    case BlendFactor::One:
        return D3D12_BLEND_ONE;
    case BlendFactor::SrcAlpha:
        return D3D12_BLEND_SRC_ALPHA;
    case BlendFactor::OneMinusSrcAlpha:
        return D3D12_BLEND_INV_SRC_ALPHA;
    case BlendFactor::DstAlpha:
        return D3D12_BLEND_DEST_ALPHA;
    case BlendFactor::OneMinusDstAlpha:
        return D3D12_BLEND_INV_DEST_ALPHA;
    case BlendFactor::SrcColor:
        return D3D12_BLEND_SRC_COLOR;
    case BlendFactor::OneMinusSrcColor:
        return D3D12_BLEND_INV_SRC_COLOR;
    case BlendFactor::DstColor:
        return D3D12_BLEND_DEST_COLOR;
    case BlendFactor::OneMinusDstColor:
        return D3D12_BLEND_INV_DEST_COLOR;
    }
    ::duct::Fatal("D3D12GraphicsPipeline", "unknown blend factor");
}

[[nodiscard]] auto IsValidBlendOp(BlendOp op) noexcept -> bool {
    switch (op) {
    case BlendOp::Add:
    case BlendOp::Subtract:
    case BlendOp::ReverseSubtract:
    case BlendOp::Min:
    case BlendOp::Max:
        return true;
    }
    return false;
}

[[nodiscard]] auto ToD3D12BlendOp(BlendOp op) noexcept -> D3D12_BLEND_OP {
    switch (op) {
    case BlendOp::Add:
        return D3D12_BLEND_OP_ADD;
    case BlendOp::Subtract:
        return D3D12_BLEND_OP_SUBTRACT;
    case BlendOp::ReverseSubtract:
        return D3D12_BLEND_OP_REV_SUBTRACT;
    case BlendOp::Min:
        return D3D12_BLEND_OP_MIN;
    case BlendOp::Max:
        return D3D12_BLEND_OP_MAX;
    }
    ::duct::Fatal("D3D12GraphicsPipeline", "unknown blend operation");
}

[[nodiscard]] auto MakeRasterizerDesc() noexcept -> D3D12_RASTERIZER_DESC {
    D3D12_RASTERIZER_DESC desc{};
    desc.FillMode = D3D12_FILL_MODE_SOLID;
    desc.CullMode = D3D12_CULL_MODE_NONE;
    desc.FrontCounterClockwise = TRUE;
    desc.DepthBias = D3D12_DEFAULT_DEPTH_BIAS;
    desc.DepthBiasClamp = D3D12_DEFAULT_DEPTH_BIAS_CLAMP;
    desc.SlopeScaledDepthBias = D3D12_DEFAULT_SLOPE_SCALED_DEPTH_BIAS;
    desc.DepthClipEnable = TRUE;
    desc.MultisampleEnable = FALSE;
    desc.AntialiasedLineEnable = FALSE;
    desc.ForcedSampleCount = 0;
    desc.ConservativeRaster = D3D12_CONSERVATIVE_RASTERIZATION_MODE_OFF;
    return desc;
}

[[nodiscard]] auto MakeBlendDesc(const ColorBlendState& state) noexcept -> D3D12_BLEND_DESC {
    D3D12_BLEND_DESC desc{};
    desc.AlphaToCoverageEnable = FALSE;
    desc.IndependentBlendEnable = FALSE;

    D3D12_RENDER_TARGET_BLEND_DESC& target = desc.RenderTarget[0];
    target.BlendEnable = state.blendEnable ? TRUE : FALSE;
    target.LogicOpEnable = FALSE;
    target.SrcBlend = ToD3D12Blend(state.srcColorBlendFactor);
    target.DestBlend = ToD3D12Blend(state.dstColorBlendFactor);
    target.BlendOp = ToD3D12BlendOp(state.colorBlendOp);
    target.SrcBlendAlpha = ToD3D12Blend(state.srcAlphaBlendFactor);
    target.DestBlendAlpha = ToD3D12Blend(state.dstAlphaBlendFactor);
    target.BlendOpAlpha = ToD3D12BlendOp(state.alphaBlendOp);
    target.LogicOp = D3D12_LOGIC_OP_NOOP;
    target.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    return desc;
}

[[nodiscard]] auto MakeDepthStencilDesc(const DepthStencilState& state) noexcept
    -> D3D12_DEPTH_STENCIL_DESC {
    D3D12_DEPTH_STENCIL_DESC desc{};
    desc.DepthEnable = state.depthTestEnable || state.depthWriteEnable;
    desc.DepthWriteMask =
        state.depthWriteEnable ? D3D12_DEPTH_WRITE_MASK_ALL : D3D12_DEPTH_WRITE_MASK_ZERO;
    desc.DepthFunc = ToD3D12CompareFunc(state.depthCompareOp);
    desc.StencilEnable = FALSE;
    desc.StencilReadMask = D3D12_DEFAULT_STENCIL_READ_MASK;
    desc.StencilWriteMask = D3D12_DEFAULT_STENCIL_WRITE_MASK;
    const D3D12_DEPTH_STENCILOP_DESC keepAlways = {D3D12_STENCIL_OP_KEEP, D3D12_STENCIL_OP_KEEP,
                                                   D3D12_STENCIL_OP_KEEP,
                                                   D3D12_COMPARISON_FUNC_ALWAYS};
    desc.FrontFace = keepAlways;
    desc.BackFace = keepAlways;
    return desc;
}

[[nodiscard]] auto MakeShaderBytecode(const D3D12ShaderModule& shader) noexcept
    -> D3D12_SHADER_BYTECODE {
    const std::span<const std::byte> bytecode = shader.Bytecode();
    D3D12_SHADER_BYTECODE result{};
    result.pShaderBytecode = bytecode.data();
    result.BytecodeLength = bytecode.size();
    return result;
}

[[nodiscard]] auto FindInputParameter(const D3D12ShaderReflection& reflection,
                                      std::uint32_t registerIndex)
    -> const D3D12ShaderReflection::InputParameter* {
    const auto it = std::find_if(
        reflection.inputs.begin(), reflection.inputs.end(), [registerIndex](auto& input) {
            return !input.isSystemValue && input.registerIndex == registerIndex;
        });
    return it == reflection.inputs.end() ? nullptr : &(*it);
}

[[nodiscard]] auto BuildInputLayout(std::span<const VertexBufferLayoutDesc> vertexBuffers,
                                    const D3D12ShaderReflection& vertexReflection)
    -> Result<std::vector<D3D12_INPUT_ELEMENT_DESC>> {
    std::vector<D3D12_INPUT_ELEMENT_DESC> elements;
    std::vector<std::uint32_t> usedLocations;

    for (const VertexBufferLayoutDesc& vertexBuffer : vertexBuffers) {
        auto validation = Validate(vertexBuffer);
        if (validation.IsErr()) {
            return Result<std::vector<D3D12_INPUT_ELEMENT_DESC>>::Err(
                std::move(validation).TakeError());
        }
        if (vertexBuffer.binding > std::numeric_limits<UINT>::max()) {
            return Result<std::vector<D3D12_INPUT_ELEMENT_DESC>>::Err(
                ErrorCode::InvalidData, "D3D12 vertex buffer binding exceeds UINT range",
                duct::ErrorSubsystem::Rendering);
        }

        for (const VertexAttributeDesc& attribute : vertexBuffer.attributes) {
            if (std::find(usedLocations.begin(), usedLocations.end(), attribute.location) !=
                usedLocations.end()) {
                return Result<std::vector<D3D12_INPUT_ELEMENT_DESC>>::Err(
                    ErrorCode::InvalidData,
                    "D3D12 vertex attribute location appears in more than one buffer",
                    duct::ErrorSubsystem::Rendering);
            }
            usedLocations.push_back(attribute.location);

            const D3D12ShaderReflection::InputParameter* input =
                FindInputParameter(vertexReflection, attribute.location);
            if (input == nullptr || input->semanticName.empty()) {
                return Result<std::vector<D3D12_INPUT_ELEMENT_DESC>>::Err(
                    ErrorCode::InvalidData,
                    "D3D12 vertex attribute has no matching shader input register",
                    duct::ErrorSubsystem::Rendering);
            }

            const DXGI_FORMAT format = ToDxgiVertexFormat(attribute.format);
            if (format == DXGI_FORMAT_UNKNOWN) {
                return Result<std::vector<D3D12_INPUT_ELEMENT_DESC>>::Err(
                    ErrorCode::InvalidData, "D3D12 vertex attribute format is unsupported",
                    duct::ErrorSubsystem::Rendering);
            }

            D3D12_INPUT_ELEMENT_DESC element{};
            element.SemanticName = input->semanticName.c_str();
            element.SemanticIndex = input->semanticIndex;
            element.Format = format;
            element.InputSlot = static_cast<UINT>(vertexBuffer.binding);
            element.AlignedByteOffset = attribute.offset;
            element.InputSlotClass = D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA;
            element.InstanceDataStepRate = 0;
            elements.push_back(element);
        }
    }

    for (const D3D12ShaderReflection::InputParameter& input : vertexReflection.inputs) {
        if (input.isSystemValue) {
            continue;
        }
        if (std::find(usedLocations.begin(), usedLocations.end(), input.registerIndex) !=
            usedLocations.end()) {
            continue;
        }

        std::string message = "D3D12 shader input has no matching vertex attribute";
        if (!input.semanticName.empty()) {
            message += ": ";
            message += input.semanticName;
        }
        return Result<std::vector<D3D12_INPUT_ELEMENT_DESC>>::Err(
            ErrorCode::InvalidData, std::move(message), duct::ErrorSubsystem::Rendering);
    }

    return Result<std::vector<D3D12_INPUT_ELEMENT_DESC>>::Ok(std::move(elements));
}

[[nodiscard]] auto ValidatePipelineDesc(const D3D12GraphicsPipelineDesc& desc) -> Result<void> {
    if (desc.vertexShader == nullptr || !desc.vertexShader->IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "D3D12 graphics pipeline requires a vertex shader",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.fragmentShader == nullptr || !desc.fragmentShader->IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "D3D12 graphics pipeline requires a fragment shader",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.vertexShader->Stage() != ShaderStage::Vertex) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "D3D12 graphics pipeline vertex shader stage mismatch",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.fragmentShader->Stage() != ShaderStage::Fragment) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "D3D12 graphics pipeline fragment shader stage mismatch",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.rootSignature == nullptr || !desc.rootSignature->IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "D3D12 graphics pipeline requires a root signature",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (ToDxgiFormat(desc.colorAttachmentFormat) == DXGI_FORMAT_UNKNOWN ||
        IsDepthFormat(desc.colorAttachmentFormat)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "D3D12 graphics pipeline color format is unsupported",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.depthStencil.depthAttachmentFormat != Format::Undefined &&
        !IsDepthFormat(desc.depthStencil.depthAttachmentFormat)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "D3D12 graphics pipeline depth format is unsupported",
                                 duct::ErrorSubsystem::Rendering);
    }
    if ((desc.depthStencil.depthTestEnable || desc.depthStencil.depthWriteEnable) &&
        desc.depthStencil.depthAttachmentFormat == Format::Undefined) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "D3D12 graphics pipeline depth test/write requires a depth format",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!IsValidPrimitiveTopology(desc.topology)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "D3D12 graphics pipeline topology is unsupported",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!IsValidCompareOp(desc.depthStencil.depthCompareOp)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "D3D12 graphics pipeline depth compare operation is unsupported",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!IsValidBlendFactor(desc.colorBlend.srcColorBlendFactor) ||
        !IsValidBlendFactor(desc.colorBlend.dstColorBlendFactor) ||
        !IsValidBlendFactor(desc.colorBlend.srcAlphaBlendFactor) ||
        !IsValidBlendFactor(desc.colorBlend.dstAlphaBlendFactor)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "D3D12 graphics pipeline blend factor is unsupported",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!IsValidBlendOp(desc.colorBlend.colorBlendOp) ||
        !IsValidBlendOp(desc.colorBlend.alphaBlendOp)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "D3D12 graphics pipeline blend operation is unsupported",
                                 duct::ErrorSubsystem::Rendering);
    }

    auto vertexCompatibility = ValidateD3D12RootSignatureCompatibility(
        desc.rootSignature->Plan(), desc.vertexShader->Reflection());
    if (vertexCompatibility.IsErr()) {
        return vertexCompatibility;
    }
    return ValidateD3D12RootSignatureCompatibility(desc.rootSignature->Plan(),
                                                   desc.fragmentShader->Reflection());
}

} // namespace

D3D12GraphicsPipeline::D3D12GraphicsPipeline(
    Microsoft::WRL::ComPtr<ID3D12PipelineState> pipelineState)
    : pipelineState_(std::move(pipelineState)) {}

auto D3D12GraphicsPipeline::Create(ID3D12Device& device, const D3D12GraphicsPipelineDesc& desc)
    -> Result<D3D12GraphicsPipeline> {
    auto validation = ValidatePipelineDesc(desc);
    if (validation.IsErr()) {
        return Result<D3D12GraphicsPipeline>::Err(std::move(validation).TakeError());
    }

    auto inputLayoutResult = BuildInputLayout(desc.vertexBuffers, desc.vertexShader->Reflection());
    if (inputLayoutResult.IsErr()) {
        return Result<D3D12GraphicsPipeline>::Err(std::move(inputLayoutResult).TakeError());
    }
    std::vector<D3D12_INPUT_ELEMENT_DESC> inputElements = std::move(inputLayoutResult).Unwrap();

    D3D12_GRAPHICS_PIPELINE_STATE_DESC pipelineDesc{};
    pipelineDesc.pRootSignature = desc.rootSignature->Native();
    pipelineDesc.VS = MakeShaderBytecode(*desc.vertexShader);
    pipelineDesc.PS = MakeShaderBytecode(*desc.fragmentShader);
    pipelineDesc.BlendState = MakeBlendDesc(desc.colorBlend);
    pipelineDesc.SampleMask = UINT_MAX;
    pipelineDesc.RasterizerState = MakeRasterizerDesc();
    pipelineDesc.DepthStencilState = MakeDepthStencilDesc(desc.depthStencil);
    pipelineDesc.InputLayout.NumElements = static_cast<UINT>(inputElements.size());
    pipelineDesc.InputLayout.pInputElementDescs =
        inputElements.empty() ? nullptr : inputElements.data();
    pipelineDesc.PrimitiveTopologyType = ToD3D12TopologyType(desc.topology);
    pipelineDesc.NumRenderTargets = 1;
    pipelineDesc.RTVFormats[0] = ToDxgiFormat(desc.colorAttachmentFormat);
    pipelineDesc.DSVFormat = ToDxgiFormat(desc.depthStencil.depthAttachmentFormat);
    pipelineDesc.SampleDesc.Count = 1;
    pipelineDesc.SampleDesc.Quality = 0;

    Microsoft::WRL::ComPtr<ID3D12PipelineState> pipelineState;
    const HRESULT result = device.CreateGraphicsPipelineState(
        &pipelineDesc, IID_PPV_ARGS(pipelineState.GetAddressOf()));
    if (FAILED(result)) {
        const std::string debugName =
            desc.debugName == nullptr ? std::string{"<unnamed>"} : std::string{desc.debugName};
        std::string message = "D3D12 graphics pipeline '" + debugName + "': " +
                              HResultMessage("ID3D12Device::CreateGraphicsPipelineState", result);
        return Result<D3D12GraphicsPipeline>::Err(
            ErrorCode::PipelineCreationFailed, std::move(message), duct::ErrorSubsystem::Rendering);
    }
    SetD3D12ObjectName(*pipelineState.Get(), desc.debugName, desc.enableDebugLabels);

    return Result<D3D12GraphicsPipeline>::Ok(D3D12GraphicsPipeline(std::move(pipelineState)));
}

} // namespace duct::rhi::d3d12
