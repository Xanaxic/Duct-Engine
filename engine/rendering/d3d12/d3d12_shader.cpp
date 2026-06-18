#include "d3d12_shader.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <Windows.h>
#include <d3d12shader.h>
#include <wrl/client.h>

#ifdef GetMessage
#undef GetMessage
#endif

#include <cstdio>
#include <cstring>
#include <string>
#include <utility>

namespace duct::rhi::d3d12 {

namespace {

using Microsoft::WRL::ComPtr;

constexpr std::uint32_t kDxbcMagic = 'D' | ('X' << 8) | ('B' << 16) | ('C' << 24);
constexpr std::uint32_t kDxcPartDxil = 'D' | ('X' << 8) | ('I' << 16) | ('L' << 24);

[[nodiscard]] auto HResultMessage(const char* operation, HRESULT result) -> std::string {
    char buffer[176]{};
    std::snprintf(buffer, sizeof(buffer), "%s failed (HRESULT=0x%08X)", operation,
                  static_cast<unsigned int>(static_cast<unsigned long>(result)));
    return std::string(buffer);
}

// Minimal DXC declarations keep this backend free of a compile/link dependency on
// dxcapi.h or dxcompiler.lib while still using the official runtime COM interfaces.
struct __declspec(uuid("8BA5FB08-5195-40e2-AC58-0D989C3A0102")) IDxcBlob
    : public IUnknown {
    virtual auto STDMETHODCALLTYPE GetBufferPointer() -> LPVOID = 0;
    virtual auto STDMETHODCALLTYPE GetBufferSize() -> SIZE_T = 0;
};

struct __declspec(uuid("d2c21b26-8350-4bdc-976a-331ce6f4c54c")) IDxcContainerReflection
    : public IUnknown {
    virtual auto STDMETHODCALLTYPE Load(IDxcBlob* container) -> HRESULT = 0;
    virtual auto STDMETHODCALLTYPE GetPartCount(UINT32* result) -> HRESULT = 0;
    virtual auto STDMETHODCALLTYPE GetPartKind(UINT32 index, UINT32* result) -> HRESULT = 0;
    virtual auto STDMETHODCALLTYPE GetPartContent(UINT32 index, IDxcBlob** result) -> HRESULT = 0;
    virtual auto STDMETHODCALLTYPE FindFirstPartKind(UINT32 kind, UINT32* result) -> HRESULT = 0;
    virtual auto STDMETHODCALLTYPE GetPartReflection(UINT32 index, REFIID iid, void** object)
        -> HRESULT = 0;
};

class DxcPinnedBlob final : public IDxcBlob {
  public:
    DxcPinnedBlob(const void* data, SIZE_T size) noexcept
        : data_(const_cast<void*>(data)),
          size_(size) {}

    auto STDMETHODCALLTYPE QueryInterface(REFIID iid, void** object) -> HRESULT override {
        if (object == nullptr) {
            return E_POINTER;
        }
        *object = nullptr;
        if (iid == __uuidof(IUnknown) || iid == __uuidof(IDxcBlob)) {
            *object = static_cast<IDxcBlob*>(this);
            AddRef();
            return S_OK;
        }
        return E_NOINTERFACE;
    }

    auto STDMETHODCALLTYPE AddRef() -> ULONG override {
        return ++refCount_;
    }

    auto STDMETHODCALLTYPE Release() -> ULONG override {
        if (refCount_ > 1) {
            --refCount_;
        }
        return refCount_;
    }

    auto STDMETHODCALLTYPE GetBufferPointer() -> LPVOID override {
        return data_;
    }

    auto STDMETHODCALLTYPE GetBufferSize() -> SIZE_T override {
        return size_;
    }

  private:
    ULONG refCount_ = 1;
    void* data_ = nullptr;
    SIZE_T size_ = 0;
};

class DxcLibrary {
  public:
    DxcLibrary() noexcept = default;
    ~DxcLibrary() {
        if (module_ != nullptr) {
            FreeLibrary(module_);
        }
    }

    DxcLibrary(const DxcLibrary&) = delete;
    auto operator=(const DxcLibrary&) -> DxcLibrary& = delete;

    DxcLibrary(DxcLibrary&& other) noexcept
        : module_(other.module_),
          createInstance_(other.createInstance_) {
        other.module_ = nullptr;
        other.createInstance_ = nullptr;
    }

    auto operator=(DxcLibrary&& other) noexcept -> DxcLibrary& {
        if (this != &other) {
            if (module_ != nullptr) {
                FreeLibrary(module_);
            }
            module_ = other.module_;
            createInstance_ = other.createInstance_;
            other.module_ = nullptr;
            other.createInstance_ = nullptr;
        }
        return *this;
    }

    [[nodiscard]] static auto Load() -> Result<DxcLibrary> {
        DxcLibrary library;
        library.module_ = LoadLibraryA("dxcompiler.dll");
        if (library.module_ == nullptr) {
            return Result<DxcLibrary>::Err(
                ErrorCode::ShaderCompilationFailed,
                "D3D12 DXIL reflection requires dxcompiler.dll on PATH");
        }

        library.createInstance_ = reinterpret_cast<DxcCreateInstanceProc>(
            GetProcAddress(library.module_, "DxcCreateInstance"));
        if (library.createInstance_ == nullptr) {
            return Result<DxcLibrary>::Err(
                ErrorCode::ShaderCompilationFailed,
                "dxcompiler.dll does not export DxcCreateInstance");
        }

        return Result<DxcLibrary>::Ok(std::move(library));
    }

    [[nodiscard]] auto CreateContainerReflection() const
        -> Result<ComPtr<IDxcContainerReflection>> {
        const GUID clsidDxcContainerReflection = {
            0xb9f54489,
            0x55b8,
            0x400c,
            {0xba, 0x3a, 0x16, 0x75, 0xe4, 0x72, 0x8b, 0x91}};

        ComPtr<IDxcContainerReflection> reflection;
        const HRESULT result =
            createInstance_(clsidDxcContainerReflection, __uuidof(IDxcContainerReflection),
                            reinterpret_cast<void**>(reflection.GetAddressOf()));
        if (FAILED(result)) {
            return Result<ComPtr<IDxcContainerReflection>>::Err(
                ErrorCode::ShaderCompilationFailed,
                HResultMessage("DxcCreateInstance(CLSID_DxcContainerReflection)", result));
        }
        return Result<ComPtr<IDxcContainerReflection>>::Ok(std::move(reflection));
    }

  private:
    using DxcCreateInstanceProc = HRESULT(WINAPI*)(REFCLSID clsid, REFIID iid, LPVOID* object);

    HMODULE module_ = nullptr;
    DxcCreateInstanceProc createInstance_ = nullptr;
};

[[nodiscard]] auto ValidateDxilContainer(std::span<const std::byte> bytecode) -> Result<void> {
    if (bytecode.size() < sizeof(std::uint32_t)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "D3D12ShaderModule: DXIL bytecode too small for DXBC magic");
    }

    std::uint32_t magic = 0;
    std::memcpy(&magic, bytecode.data(), sizeof(magic));
    if (magic != kDxbcMagic) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "D3D12ShaderModule: DXIL bytecode missing DXBC container magic");
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto StageMask(ShaderStage stage) noexcept -> ShaderStageMask {
    switch (stage) {
    case ShaderStage::Vertex:
        return ShaderStageMask::Vertex;
    case ShaderStage::Fragment:
        return ShaderStageMask::Fragment;
    case ShaderStage::Compute:
        return ShaderStageMask::Compute;
    }
    return ShaderStageMask::None;
}

[[nodiscard]] auto ResourceKind(D3D_SHADER_INPUT_TYPE type)
    -> Result<D3D12ShaderResourceKind> {
    switch (type) {
    case D3D_SIT_CBUFFER:
        return Result<D3D12ShaderResourceKind>::Ok(D3D12ShaderResourceKind::ConstantBuffer);
    case D3D_SIT_TEXTURE:
        return Result<D3D12ShaderResourceKind>::Ok(D3D12ShaderResourceKind::TextureSrv);
    case D3D_SIT_SAMPLER:
        return Result<D3D12ShaderResourceKind>::Ok(D3D12ShaderResourceKind::Sampler);
    default:
        return Result<D3D12ShaderResourceKind>::Err(
            ErrorCode::ShaderCompilationFailed,
            "D3D12ShaderModule: DXIL reflection contains an unsupported resource type");
    }
}

[[nodiscard]] auto ReflectDxil(const ShaderModuleDesc& desc)
    -> Result<D3D12ShaderReflection> {
    auto libraryResult = DxcLibrary::Load();
    if (libraryResult.IsErr()) {
        return Result<D3D12ShaderReflection>::Err(libraryResult.GetError(),
                                                  std::string(libraryResult.GetMessage()));
    }
    DxcLibrary library = std::move(libraryResult).Unwrap();

    auto containerResult = library.CreateContainerReflection();
    if (containerResult.IsErr()) {
        return Result<D3D12ShaderReflection>::Err(containerResult.GetError(),
                                                  std::string(containerResult.GetMessage()));
    }
    ComPtr<IDxcContainerReflection> container = std::move(containerResult).Unwrap();

    DxcPinnedBlob blob(desc.bytecode.data(), desc.bytecode.size());
    HRESULT result = container->Load(&blob);
    if (FAILED(result)) {
        return Result<D3D12ShaderReflection>::Err(
            ErrorCode::ShaderCompilationFailed,
            HResultMessage("IDxcContainerReflection::Load", result));
    }

    UINT32 dxilPartIndex = 0;
    result = container->FindFirstPartKind(kDxcPartDxil, &dxilPartIndex);
    if (FAILED(result)) {
        return Result<D3D12ShaderReflection>::Err(
            ErrorCode::ShaderCompilationFailed,
            HResultMessage("IDxcContainerReflection::FindFirstPartKind(DXIL)", result));
    }

    ComPtr<ID3D12ShaderReflection> shaderReflection;
    result = container->GetPartReflection(
        dxilPartIndex, __uuidof(ID3D12ShaderReflection),
        reinterpret_cast<void**>(shaderReflection.GetAddressOf()));
    if (FAILED(result)) {
        return Result<D3D12ShaderReflection>::Err(
            ErrorCode::ShaderCompilationFailed,
            HResultMessage("IDxcContainerReflection::GetPartReflection", result));
    }

    D3D12_SHADER_DESC shaderDesc{};
    result = shaderReflection->GetDesc(&shaderDesc);
    if (FAILED(result)) {
        return Result<D3D12ShaderReflection>::Err(
            ErrorCode::ShaderCompilationFailed, HResultMessage("ID3D12ShaderReflection::GetDesc",
                                                               result));
    }

    D3D12ShaderReflection reflection;
    reflection.stage = desc.stage;
    reflection.entryPoint = desc.entryPoint;
    reflection.resources.reserve(shaderDesc.BoundResources);
    reflection.inputs.reserve(shaderDesc.InputParameters);

    const ShaderStageMask stages = StageMask(desc.stage);
    for (UINT index = 0; index < shaderDesc.BoundResources; ++index) {
        D3D12_SHADER_INPUT_BIND_DESC bindingDesc{};
        result = shaderReflection->GetResourceBindingDesc(index, &bindingDesc);
        if (FAILED(result)) {
            return Result<D3D12ShaderReflection>::Err(
                ErrorCode::ShaderCompilationFailed,
                HResultMessage("ID3D12ShaderReflection::GetResourceBindingDesc", result));
        }

        auto kindResult = ResourceKind(bindingDesc.Type);
        if (kindResult.IsErr()) {
            return Result<D3D12ShaderReflection>::Err(kindResult.GetError(),
                                                      std::string(kindResult.GetMessage()));
        }

        D3D12ShaderResourceBinding binding;
        binding.name = bindingDesc.Name != nullptr ? bindingDesc.Name : "";
        binding.kind = kindResult.Unwrap();
        binding.bindPoint = bindingDesc.BindPoint;
        binding.space = bindingDesc.Space;
        binding.count = bindingDesc.BindCount;
        binding.stages = stages;
        reflection.resources.push_back(std::move(binding));
    }

    for (UINT index = 0; index < shaderDesc.InputParameters; ++index) {
        D3D12_SIGNATURE_PARAMETER_DESC parameterDesc{};
        result = shaderReflection->GetInputParameterDesc(index, &parameterDesc);
        if (FAILED(result)) {
            return Result<D3D12ShaderReflection>::Err(
                ErrorCode::ShaderCompilationFailed,
                HResultMessage("ID3D12ShaderReflection::GetInputParameterDesc", result));
        }

        D3D12ShaderReflection::InputParameter input;
        input.semanticName = parameterDesc.SemanticName != nullptr ? parameterDesc.SemanticName
                                                                   : "";
        input.semanticIndex = parameterDesc.SemanticIndex;
        input.registerIndex = parameterDesc.Register;
        input.isSystemValue = parameterDesc.SystemValueType != D3D_NAME_UNDEFINED;
        reflection.inputs.push_back(std::move(input));
    }

    return Result<D3D12ShaderReflection>::Ok(std::move(reflection));
}

} // namespace

D3D12ShaderModule::D3D12ShaderModule(std::vector<std::byte> bytecode,
                                     D3D12ShaderReflection reflection)
    : bytecode_(std::move(bytecode)),
      reflection_(std::move(reflection)) {}

auto D3D12ShaderModule::Create(const ShaderModuleDesc& desc) -> Result<D3D12ShaderModule> {
    auto validateResult = Validate(desc);
    if (validateResult.IsErr()) {
        return Result<D3D12ShaderModule>::Err(validateResult.GetError(),
                                              std::string(validateResult.GetMessage()));
    }
    if (desc.format != ShaderBytecodeFormat::Dxil) {
        return Result<D3D12ShaderModule>::Err(
            ErrorCode::InvalidData, "D3D12ShaderModule only accepts DXIL shader bytecode");
    }

    auto dxilResult = ValidateDxilContainer(desc.bytecode);
    if (dxilResult.IsErr()) {
        return Result<D3D12ShaderModule>::Err(dxilResult.GetError(),
                                              std::string(dxilResult.GetMessage()));
    }

    auto reflectionResult = ReflectDxil(desc);
    if (reflectionResult.IsErr()) {
        return Result<D3D12ShaderModule>::Err(reflectionResult.GetError(),
                                              std::string(reflectionResult.GetMessage()));
    }

    std::vector<std::byte> bytecode(desc.bytecode.begin(), desc.bytecode.end());
    return Result<D3D12ShaderModule>::Ok(
        D3D12ShaderModule(std::move(bytecode), std::move(reflectionResult).Unwrap()));
}

} // namespace duct::rhi::d3d12
