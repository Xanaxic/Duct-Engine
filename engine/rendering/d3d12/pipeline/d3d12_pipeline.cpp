#include "engine/rendering/d3d12/d3d12_pipeline.h"
#include "d3d12_pipeline_library.h"

#include "engine/rendering/d3d12/d3d12_debug.h"
#include "engine/rendering/d3d12/d3d12_device_lost.h"
#include "engine/rendering/d3d12/resources/d3d12_format.h"

#include "engine/core/error/assert.h"
#include "engine/core/error/result_macros.h"

#include <algorithm>
#include <bit>
#include <limits>
#include <string>
#include <utility>

namespace duct::rhi::d3d12 {

namespace {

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
    case VertexFormat::UInt32:
        return DXGI_FORMAT_R32_UINT;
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

[[nodiscard]] auto MakeRasterizerDesc(const GraphicsPipelineDesc& state) noexcept
    -> D3D12_RASTERIZER_DESC {
    D3D12_RASTERIZER_DESC desc{};
    switch (state.fillMode) {
    case FillMode::Solid:
        desc.FillMode = D3D12_FILL_MODE_SOLID;
        break;
    case FillMode::Wireframe:
        desc.FillMode = D3D12_FILL_MODE_WIREFRAME;
        break;
    default:
        ::duct::Fatal("D3D12GraphicsPipeline", "unknown fill mode");
    }
    switch (state.cullMode) {
    case CullMode::None:
        desc.CullMode = D3D12_CULL_MODE_NONE;
        break;
    case CullMode::Front:
        desc.CullMode = D3D12_CULL_MODE_FRONT;
        break;
    case CullMode::Back:
        desc.CullMode = D3D12_CULL_MODE_BACK;
        break;
    default:
        ::duct::Fatal("D3D12GraphicsPipeline", "unknown cull mode");
    }
    switch (state.frontFace) {
    case FrontFace::CounterClockwise:
        desc.FrontCounterClockwise = TRUE;
        break;
    case FrontFace::Clockwise:
        desc.FrontCounterClockwise = FALSE;
        break;
    default:
        ::duct::Fatal("D3D12GraphicsPipeline", "unknown front face");
    }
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

[[nodiscard]] auto MakeShaderBytecode(const ShaderModule& shader) noexcept
    -> D3D12_SHADER_BYTECODE {
    const std::span<const std::byte> bytecode = shader.Bytecode();
    D3D12_SHADER_BYTECODE result{};
    result.pShaderBytecode = bytecode.data();
    result.BytecodeLength = bytecode.size();
    return result;
}

[[nodiscard]] auto FindInputParameter(const ShaderReflection& reflection,
                                      const VertexAttributeDesc& attribute)
    -> const ShaderReflection::InputParameter* {
    const auto it = std::find_if(
        reflection.inputs.begin(), reflection.inputs.end(), [&attribute](const auto& input) {
            return !input.isSystemValue &&
                   (attribute.semanticName ? input.semanticName == attribute.semanticName &&
                                                 input.semanticIndex == attribute.semanticIndex
                                           : input.registerIndex == attribute.location);
        });
    return it == reflection.inputs.end() ? nullptr : &(*it);
}

[[nodiscard]] auto BuildInputLayout(std::span<const VertexBufferLayoutDesc> vertexBuffers,
                                    const ShaderReflection& vertexReflection)
    -> Result<std::vector<D3D12_INPUT_ELEMENT_DESC>> {
    std::vector<D3D12_INPUT_ELEMENT_DESC> elements;
    std::vector<const ShaderReflection::InputParameter*> matchedInputs;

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
            const ShaderReflection::InputParameter* input =
                FindInputParameter(vertexReflection, attribute);
            if (input == nullptr || input->semanticName.empty()) {
                return Result<std::vector<D3D12_INPUT_ELEMENT_DESC>>::Err(
                    ErrorCode::InvalidData,
                    "D3D12 vertex attribute has no matching shader input semantic or register",
                    duct::ErrorSubsystem::Rendering);
            }
            if (std::ranges::find(matchedInputs, input) != matchedInputs.end()) {
                return Result<std::vector<D3D12_INPUT_ELEMENT_DESC>>::Err(
                    ErrorCode::InvalidData, "D3D12 shader input appears in more than one attribute",
                    ErrorSubsystem::Rendering);
            }
            matchedInputs.push_back(input);
            if (attribute.format == VertexFormat::UInt32 &&
                (input->componentType != D3D_REGISTER_COMPONENT_UINT32 ||
                 std::popcount(input->mask) != 1)) {
                return Result<std::vector<D3D12_INPUT_ELEMENT_DESC>>::Err(
                    ErrorCode::InvalidData,
                    "D3D12 UInt32 vertex input must be one unsigned component",
                    ErrorSubsystem::Rendering);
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
            const bool instanced = vertexBuffer.stepMode == VertexStepMode::PerInstance;
            element.InputSlotClass = instanced ? D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA
                                               : D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA;
            element.InstanceDataStepRate = instanced ? 1 : 0;
            elements.push_back(element);
        }
    }

    for (const ShaderReflection::InputParameter& input : vertexReflection.inputs) {
        if (input.isSystemValue) {
            continue;
        }
        if (std::ranges::find(matchedInputs, &input) != matchedInputs.end()) {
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

[[nodiscard]] auto ValidatePipelineDesc(const GraphicsPipelineDesc& desc) -> Result<void> {
    if (desc.vertexShader == nullptr || !desc.vertexShader->IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "D3D12 graphics pipeline requires a vertex shader",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.colorAttachmentFormat != Format::Undefined && desc.fragmentShader == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "D3D12 graphics pipeline requires a fragment shader",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.vertexShader->Stage() != ShaderStage::Vertex) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "D3D12 graphics pipeline vertex shader stage mismatch",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.fragmentShader != nullptr && (!desc.fragmentShader->IsValid() ||
                                           desc.fragmentShader->Stage() != ShaderStage::Fragment)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "D3D12 graphics pipeline fragment shader stage mismatch",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.rootSignature == nullptr || !desc.rootSignature->IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "D3D12 graphics pipeline requires a root signature",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.colorAttachmentFormat != Format::Undefined &&
        (ToDxgiFormat(desc.colorAttachmentFormat) == DXGI_FORMAT_UNKNOWN ||
         IsDepthFormat(desc.colorAttachmentFormat))) {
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
    if (desc.colorAttachmentFormat == Format::Undefined &&
        desc.depthStencil.depthAttachmentFormat == Format::Undefined) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "D3D12 graphics pipeline requires a color or depth format",
                                 ErrorSubsystem::Rendering);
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

    auto vertexCompatibility = ValidateRootSignatureCompatibility(desc.rootSignature->Plan(),
                                                                  desc.vertexShader->Reflection());
    if (vertexCompatibility.IsErr()) {
        return vertexCompatibility;
    }
    if (desc.fragmentShader != nullptr) {
        return ValidateRootSignatureCompatibility(desc.rootSignature->Plan(),
                                                  desc.fragmentShader->Reflection());
    }
    return Result<void>::Ok();
}

void AppendNativeGraphics(PipelineRecipeWriter& writer,
                          const D3D12_GRAPHICS_PIPELINE_STATE_DESC& desc) {
    const auto& raster = desc.RasterizerState;
    writer.Put(raster.FillMode);
    writer.Put(raster.CullMode);
    writer.Put(raster.FrontCounterClockwise);
    writer.Put(static_cast<std::uint32_t>(raster.DepthBias));
    writer.Float(raster.DepthBiasClamp);
    writer.Float(raster.SlopeScaledDepthBias);
    writer.Put(raster.DepthClipEnable);
    writer.Put(raster.MultisampleEnable);
    writer.Put(raster.AntialiasedLineEnable);
    writer.Put(raster.ForcedSampleCount);
    writer.Put(raster.ConservativeRaster);
    writer.Put(desc.SampleDesc.Count);
    writer.Put(desc.SampleDesc.Quality);
    writer.Put(desc.SampleMask);
    writer.Put(desc.PrimitiveTopologyType);
    writer.Put(desc.NumRenderTargets);
    for (const auto format : desc.RTVFormats)
        writer.Put(format);
    writer.Put(desc.DSVFormat);

    writer.Put(desc.BlendState.AlphaToCoverageEnable);
    writer.Put(desc.BlendState.IndependentBlendEnable);
    for (const auto& rt : desc.BlendState.RenderTarget) {
        writer.Put(rt.BlendEnable);
        writer.Put(rt.LogicOpEnable);
        writer.Put(rt.SrcBlend);
        writer.Put(rt.DestBlend);
        writer.Put(rt.BlendOp);
        writer.Put(rt.SrcBlendAlpha);
        writer.Put(rt.DestBlendAlpha);
        writer.Put(rt.BlendOpAlpha);
        writer.Put(rt.LogicOp);
        writer.Put(rt.RenderTargetWriteMask);
    }

    const auto& depth = desc.DepthStencilState;
    writer.Put(depth.DepthEnable);
    writer.Put(depth.DepthWriteMask);
    writer.Put(depth.DepthFunc);
    writer.Put(depth.StencilEnable);
    writer.Put(depth.StencilReadMask);
    writer.Put(depth.StencilWriteMask);
    for (const auto& face : {depth.FrontFace, depth.BackFace}) {
        writer.Put(face.StencilFailOp);
        writer.Put(face.StencilDepthFailOp);
        writer.Put(face.StencilPassOp);
        writer.Put(face.StencilFunc);
    }

    writer.Put(desc.InputLayout.NumElements);
    for (const auto& input :
         std::span(desc.InputLayout.pInputElementDescs, desc.InputLayout.NumElements)) {
        writer.Text(input.SemanticName);
        writer.Put(input.SemanticIndex);
        writer.Put(input.Format);
        writer.Put(input.InputSlot);
        writer.Put(input.AlignedByteOffset);
        writer.Put(input.InputSlotClass);
        writer.Put(input.InstanceDataStepRate);
    }
    writer.Put(desc.NodeMask);
    writer.Put(desc.Flags);
    writer.Put(desc.IBStripCutValue);
    // RHI has no tessellation, geometry shader or stream output stages.
    writer.Put64(desc.HS.BytecodeLength);
    writer.Put64(desc.DS.BytecodeLength);
    writer.Put64(desc.GS.BytecodeLength);
    writer.Put(desc.StreamOutput.NumEntries);
    writer.Put(desc.StreamOutput.NumStrides);
    writer.Put(desc.StreamOutput.RasterizedStream);
}

} // namespace

GraphicsPipeline::GraphicsPipeline(Microsoft::WRL::ComPtr<ID3D12PipelineState> pipelineState)
    : pipelineState_(std::move(pipelineState)) {}

auto GraphicsPipeline::Create(ID3D12Device& device, const GraphicsPipelineDesc& desc,
                              const GraphicsPipelinePersistence* persistence)
    -> Result<GraphicsPipeline> {
    DUCT_TRY(ValidatePipelineDesc(desc));

    auto inputLayoutResult = BuildInputLayout(desc.vertexBuffers, desc.vertexShader->Reflection());
    if (inputLayoutResult.IsErr()) {
        return Result<GraphicsPipeline>::Err(std::move(inputLayoutResult).TakeError());
    }
    std::vector<D3D12_INPUT_ELEMENT_DESC> inputElements = std::move(inputLayoutResult).Unwrap();

    D3D12_GRAPHICS_PIPELINE_STATE_DESC pipelineDesc{};
    pipelineDesc.pRootSignature = desc.rootSignature->Native();
    pipelineDesc.VS = MakeShaderBytecode(*desc.vertexShader);
    if (desc.fragmentShader != nullptr) {
        pipelineDesc.PS = MakeShaderBytecode(*desc.fragmentShader);
    }
    pipelineDesc.BlendState = MakeBlendDesc(desc.colorBlend);
    pipelineDesc.SampleMask = UINT_MAX;
    pipelineDesc.RasterizerState = MakeRasterizerDesc(desc);
    pipelineDesc.DepthStencilState = MakeDepthStencilDesc(desc.depthStencil);
    pipelineDesc.InputLayout.NumElements = static_cast<UINT>(inputElements.size());
    pipelineDesc.InputLayout.pInputElementDescs =
        inputElements.empty() ? nullptr : inputElements.data();
    pipelineDesc.PrimitiveTopologyType = ToD3D12TopologyType(desc.topology);
    pipelineDesc.NumRenderTargets = desc.colorAttachmentFormat == Format::Undefined ? 0 : 1;
    pipelineDesc.RTVFormats[0] = ToDxgiFormat(desc.colorAttachmentFormat);
    pipelineDesc.DSVFormat = ToDxgiFormat(desc.depthStencil.depthAttachmentFormat);
    pipelineDesc.SampleDesc.Count = 1;
    pipelineDesc.SampleDesc.Quality = 0;

    Microsoft::WRL::ComPtr<ID3D12PipelineState> pipelineState;
    if (persistence) {
        auto& library = persistence->library;
        PipelineRecipeSignature signature;
        if (library.HasLibrary()) {
            const auto fragment =
                desc.fragmentShader ? std::optional{desc.fragmentShader->Recipe()} : std::nullopt;
            auto key = BeginPipelineRecipe(
                Backend::D3D12, PipelineDomain::Graphics, library.ProfileDigest(),
                persistence->layout, desc.vertexShader->Recipe(), fragment ? &*fragment : nullptr);
            AppendGraphicsRecipe(key, persistence->recipe);
            AppendNativeGraphics(key, pipelineDesc);
            signature = key.Signature();
        }
        DUCT_TRY_ASSIGN(pipelineState, library.Create(device, persistence->lost, pipelineDesc,
                                                      signature, persistence->recipe.creationMode));
        if (!pipelineState)
            return Result<GraphicsPipeline>::Ok({});
        SetObjectName(*pipelineState.Get(), desc.debugName, desc.enableDebugLabels);
        return Result<GraphicsPipeline>::Ok(GraphicsPipeline(std::move(pipelineState)));
    }
    const HRESULT result = device.CreateGraphicsPipelineState(
        &pipelineDesc, IID_PPV_ARGS(pipelineState.GetAddressOf()));
    if (FAILED(result)) {
        const std::string debugName =
            desc.debugName == nullptr ? std::string{"<unnamed>"} : std::string{desc.debugName};
        return Result<GraphicsPipeline>::Err(
            MakeError("ID3D12Device::CreateGraphicsPipelineState", result,
                      ErrorCode::PipelineCreationFailed)
                .WithContext("creating D3D12 graphics pipeline '" + debugName + "'"));
    }
    SetObjectName(*pipelineState.Get(), desc.debugName, desc.enableDebugLabels);

    return Result<GraphicsPipeline>::Ok(GraphicsPipeline(std::move(pipelineState)));
}

} // namespace duct::rhi::d3d12
