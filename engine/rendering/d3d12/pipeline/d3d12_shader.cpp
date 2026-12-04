#include "engine/rendering/d3d12/d3d12_shader.h"

#include "engine/core/error/result_macros.h"
#include "engine/core/io/path_codec.h"
#include "engine/rendering/d3d12/d3d12_device_lost.h"
#include "engine/rendering/d3d12/d3d12_dxc_blob.h"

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

#include <bit>
#include <cstring>
#include <filesystem>
#include <string>
#include <utility>

namespace duct::rhi::d3d12 {

namespace {

using Microsoft::WRL::ComPtr;

constexpr std::uint32_t kDxbcMagic = 'D' | ('X' << 8) | ('B' << 16) | ('C' << 24);
constexpr std::uint32_t kDxcPartDxil = 'D' | ('X' << 8) | ('I' << 16) | ('L' << 24);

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
        : module_(other.module_), createInstance_(other.createInstance_) {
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
        std::wstring executablePath(MAX_PATH, L'\0');
        for (;;) {
            const DWORD length = GetModuleFileNameW(nullptr, executablePath.data(),
                                                    static_cast<DWORD>(executablePath.size()));
            if (length == 0) {
                return Result<DxcLibrary>::Err(
                    MakeWin32Error("GetModuleFileNameW", GetLastError()));
            }
            if (length < executablePath.size()) {
                executablePath.resize(length);
                break;
            }
            executablePath.resize(executablePath.size() * 2);
        }
        const auto libraryPath =
            std::filesystem::path(executablePath).parent_path() / L"dxcompiler.dll";
        DUCT_TRY_ASSIGN(auto libraryPathText, io::PathToUtf8(libraryPath));

        DxcLibrary library;
        library.module_ =
            LoadLibraryExW(libraryPath.c_str(), nullptr,
                           LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (library.module_ == nullptr) {
            const DWORD nativeError = GetLastError();
            return Result<DxcLibrary>::Err(
                MakeWin32Error(("LoadLibraryExW: " + libraryPathText).c_str(), nativeError,
                               ErrorCode::ShaderCompilationFailed));
        }

        static_assert(sizeof(DxcCreateInstanceProc) == sizeof(FARPROC));
        const FARPROC rawCreateInstance = GetProcAddress(library.module_, "DxcCreateInstance");
        if (rawCreateInstance == nullptr) {
            const DWORD nativeError = GetLastError();
            return Result<DxcLibrary>::Err(
                MakeWin32Error(("GetProcAddress(DxcCreateInstance): " + libraryPathText).c_str(),
                               nativeError, ErrorCode::ShaderCompilationFailed));
        }
        library.createInstance_ = std::bit_cast<DxcCreateInstanceProc>(rawCreateInstance);

        return Result<DxcLibrary>::Ok(std::move(library));
    }

    [[nodiscard]] auto CreateContainerReflection() const
        -> Result<ComPtr<IDxcContainerReflection>> {
        const GUID clsidDxcContainerReflection = {
            0xb9f54489, 0x55b8, 0x400c, {0xba, 0x3a, 0x16, 0x75, 0xe4, 0x72, 0x8b, 0x91}};

        ComPtr<IDxcContainerReflection> reflection;
        const HRESULT result =
            createInstance_(clsidDxcContainerReflection, __uuidof(IDxcContainerReflection),
                            reinterpret_cast<void**>(reflection.GetAddressOf()));
        if (FAILED(result)) {
            return Result<ComPtr<IDxcContainerReflection>>::Err(
                MakeError("DxcCreateInstance(CLSID_DxcContainerReflection)", result,
                          ErrorCode::ShaderCompilationFailed));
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
                                 "D3D12ShaderModule: DXIL bytecode too small for DXBC magic",
                                 duct::ErrorSubsystem::Rendering);
    }

    std::uint32_t magic = 0;
    std::memcpy(&magic, bytecode.data(), sizeof(magic));
    if (magic != kDxbcMagic) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "D3D12ShaderModule: DXIL bytecode missing DXBC container magic",
                                 duct::ErrorSubsystem::Rendering);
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

[[nodiscard]] auto ResourceKind(D3D_SHADER_INPUT_TYPE type, D3D_SRV_DIMENSION dimension)
    -> Result<ShaderResourceKind> {
    switch (type) {
    case D3D_SIT_CBUFFER:
        return Result<ShaderResourceKind>::Ok(ShaderResourceKind::ConstantBuffer);
    case D3D_SIT_UAV_RWTYPED:
        if (dimension == D3D_SRV_DIMENSION_TEXTURE2D ||
            dimension == D3D_SRV_DIMENSION_TEXTURE2DARRAY ||
            dimension == D3D_SRV_DIMENSION_TEXTURE3D)
            return Result<ShaderResourceKind>::Ok(ShaderResourceKind::StorageTexture);
        [[fallthrough]];
    default:
        return Result<ShaderResourceKind>::Err(
            ErrorCode::ShaderCompilationFailed,
            "D3D12ShaderModule: DXIL reflection contains an unsupported resource type",
            ErrorSubsystem::Rendering);
    case D3D_SIT_UAV_RWSTRUCTURED:
        return Result<ShaderResourceKind>::Ok(ShaderResourceKind::StorageBuffer);
    case D3D_SIT_RTACCELERATIONSTRUCTURE:
        return Result<ShaderResourceKind>::Ok(ShaderResourceKind::AccelerationStructure);
    case D3D_SIT_STRUCTURED:
        return Result<ShaderResourceKind>::Ok(ShaderResourceKind::ReadOnlyStorageBuffer);
    case D3D_SIT_TEXTURE:
        return Result<ShaderResourceKind>::Ok(ShaderResourceKind::TextureSrv);
    case D3D_SIT_SAMPLER:
        return Result<ShaderResourceKind>::Ok(ShaderResourceKind::Sampler);
    }
}

[[nodiscard]] auto ReflectDxil(const ShaderModuleDesc& desc) -> Result<ShaderReflection> {
    // Keep the library and its load result for the process lifetime. Reflection
    // objects remain local to each call and are released before the library.
    static const auto libraryResult = DxcLibrary::Load();
    if (libraryResult.IsErr()) {
        // Each caller owns its diagnostic; the cached failure must survive for later calls.
        Error loadFailure = libraryResult.GetError();
        return Result<ShaderReflection>::Err(std::move(loadFailure));
    }
    const auto& library = libraryResult.Unwrap();

    auto containerResult = library.CreateContainerReflection();
    if (containerResult.IsErr()) {
        return Result<ShaderReflection>::Err(std::move(containerResult).TakeError());
    }
    ComPtr<IDxcContainerReflection> container = std::move(containerResult).Unwrap();

    auto blobResult = CreateDxcOwnedBlob(desc.bytecode);
    if (blobResult.IsErr()) {
        return Result<ShaderReflection>::Err(std::move(blobResult).TakeError());
    }

    ComPtr<IDxcBlob> blob = std::move(blobResult).Unwrap();
    HRESULT result = container->Load(blob.Get());
    if (FAILED(result)) {
        return Result<ShaderReflection>::Err(
            MakeError("IDxcContainerReflection::Load", result, ErrorCode::ShaderCompilationFailed));
    }

    UINT32 dxilPartIndex = 0;
    result = container->FindFirstPartKind(kDxcPartDxil, &dxilPartIndex);
    if (FAILED(result)) {
        return Result<ShaderReflection>::Err(
            MakeError("IDxcContainerReflection::FindFirstPartKind(DXIL)", result,
                      ErrorCode::ShaderCompilationFailed));
    }

    ComPtr<ID3D12ShaderReflection> shaderReflection;
    result =
        container->GetPartReflection(dxilPartIndex, __uuidof(ID3D12ShaderReflection),
                                     reinterpret_cast<void**>(shaderReflection.GetAddressOf()));
    if (FAILED(result)) {
        return Result<ShaderReflection>::Err(MakeError("IDxcContainerReflection::GetPartReflection",
                                                       result, ErrorCode::ShaderCompilationFailed));
    }

    D3D12_SHADER_DESC shaderDesc{};
    result = shaderReflection->GetDesc(&shaderDesc);
    if (FAILED(result)) {
        return Result<ShaderReflection>::Err(MakeError("ID3D12ShaderReflection::GetDesc", result,
                                                       ErrorCode::ShaderCompilationFailed));
    }

    ShaderReflection reflection;
    reflection.stage = desc.stage;
    reflection.entryPoint = desc.entryPoint;
    reflection.resources.reserve(shaderDesc.BoundResources);
    reflection.inputs.reserve(shaderDesc.InputParameters);

    const ShaderStageMask stages = StageMask(desc.stage);
    for (UINT index = 0; index < shaderDesc.BoundResources; ++index) {
        D3D12_SHADER_INPUT_BIND_DESC bindingDesc{};
        result = shaderReflection->GetResourceBindingDesc(index, &bindingDesc);
        if (FAILED(result)) {
            return Result<ShaderReflection>::Err(
                MakeError("ID3D12ShaderReflection::GetResourceBindingDesc", result,
                          ErrorCode::ShaderCompilationFailed));
        }

        auto kindResult = ResourceKind(bindingDesc.Type, bindingDesc.Dimension);
        if (kindResult.IsErr()) {
            return Result<ShaderReflection>::Err(std::move(kindResult).TakeError());
        }

        ShaderResourceBinding binding;
        binding.name = bindingDesc.Name != nullptr ? bindingDesc.Name : "";
        binding.kind = kindResult.Unwrap();
        binding.bindPoint = bindingDesc.BindPoint;
        binding.space = bindingDesc.Space;
        binding.count = bindingDesc.BindCount;
        binding.stages = stages;
        binding.dimension = bindingDesc.Dimension;
        binding.returnType = bindingDesc.ReturnType;
        reflection.resources.push_back(std::move(binding));
    }

    for (UINT index = 0; index < shaderDesc.InputParameters; ++index) {
        D3D12_SIGNATURE_PARAMETER_DESC parameterDesc{};
        result = shaderReflection->GetInputParameterDesc(index, &parameterDesc);
        if (FAILED(result)) {
            return Result<ShaderReflection>::Err(
                MakeError("ID3D12ShaderReflection::GetInputParameterDesc", result,
                          ErrorCode::ShaderCompilationFailed));
        }

        ShaderReflection::InputParameter input;
        input.semanticName =
            parameterDesc.SemanticName != nullptr ? parameterDesc.SemanticName : "";
        input.semanticIndex = parameterDesc.SemanticIndex;
        input.registerIndex = parameterDesc.Register;
        input.isSystemValue = parameterDesc.SystemValueType != D3D_NAME_UNDEFINED;
        input.componentType = parameterDesc.ComponentType;
        input.mask = parameterDesc.Mask;
        reflection.inputs.push_back(std::move(input));
    }

    return Result<ShaderReflection>::Ok(std::move(reflection));
}

} // namespace

ShaderModule::ShaderModule(std::vector<std::byte> bytecode, ShaderReflection reflection)
    : bytecode_(std::move(bytecode)), reflection_(std::move(reflection)),
      digest_(core::Sha256(bytecode_)) {}

auto ShaderModule::Create(const ShaderModuleDesc& desc) -> Result<ShaderModule> {
    DUCT_TRY(Validate(desc));
    if (desc.format != ShaderBytecodeFormat::Dxil) {
        return Result<ShaderModule>::Err(ErrorCode::InvalidData,
                                         "D3D12ShaderModule only accepts DXIL shader bytecode",
                                         duct::ErrorSubsystem::Rendering);
    }

    DUCT_TRY(ValidateDxilContainer(desc.bytecode));

    auto reflectionResult = ReflectDxil(desc);
    if (reflectionResult.IsErr()) {
        return Result<ShaderModule>::Err(std::move(reflectionResult).TakeError());
    }

    std::vector<std::byte> bytecode(desc.bytecode.begin(), desc.bytecode.end());
    return Result<ShaderModule>::Ok(
        ShaderModule(std::move(bytecode), std::move(reflectionResult).Unwrap()));
}

} // namespace duct::rhi::d3d12
