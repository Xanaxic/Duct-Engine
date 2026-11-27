#include "engine/rendering/d3d12/d3d12_dxc_blob.h"

#include <atomic>
#include <utility>
#include <vector>

namespace duct::rhi::d3d12 {

namespace {

class DxcOwnedBlob final : public IDxcBlob {
  public:
    explicit DxcOwnedBlob(std::span<const std::byte> bytecode)
        : bytecode_(bytecode.begin(), bytecode.end()) {}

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
        return refCount_.fetch_add(1, std::memory_order_relaxed) + 1u;
    }

    auto STDMETHODCALLTYPE Release() -> ULONG override {
        const ULONG newCount = refCount_.fetch_sub(1, std::memory_order_acq_rel) - 1u;
        if (newCount == 0u) {
            delete this;
        }
        return newCount;
    }

    auto STDMETHODCALLTYPE GetBufferPointer() -> LPVOID override { return bytecode_.data(); }

    auto STDMETHODCALLTYPE GetBufferSize() -> SIZE_T override { return bytecode_.size(); }

  private:
    ~DxcOwnedBlob() = default;

    std::atomic<ULONG> refCount_{1};
    std::vector<std::byte> bytecode_;
};

} // namespace

auto CreateDxcOwnedBlob(std::span<const std::byte> bytecode)
    -> Result<Microsoft::WRL::ComPtr<IDxcBlob>> {
    if (bytecode.empty()) {
        return Result<Microsoft::WRL::ComPtr<IDxcBlob>>::Err(
            ErrorCode::InvalidData, "D3D12 DXC blob requires non-empty bytecode",
            duct::ErrorSubsystem::Rendering);
    }

    Microsoft::WRL::ComPtr<IDxcBlob> blob;
    blob.Attach(new DxcOwnedBlob(bytecode));
    return Result<Microsoft::WRL::ComPtr<IDxcBlob>>::Ok(std::move(blob));
}

} // namespace duct::rhi::d3d12
