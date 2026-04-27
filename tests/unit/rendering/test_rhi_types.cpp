#include "engine/rendering/rhi/rhi_config.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/rendering/rhi/rhi_types.h"

#include <cassert>
#include <cmath>
#include <string_view>

namespace {

void TestClearColorDefaults() {
    const duct::rhi::ClearColor c;
    assert(std::fabs(c.r - 0.05f) < 0.001f);
    assert(std::fabs(c.g - 0.08f) < 0.001f);
    assert(std::fabs(c.b - 0.12f) < 0.001f);
    assert(std::fabs(c.a - 1.0f) < 0.001f);
}

void TestClearColorCustom() {
    const duct::rhi::ClearColor c{0.2f, 0.4f, 0.6f, 0.8f};
    assert(std::fabs(c.r - 0.2f) < 0.001f);
    assert(std::fabs(c.g - 0.4f) < 0.001f);
    assert(std::fabs(c.b - 0.6f) < 0.001f);
    assert(std::fabs(c.a - 0.8f) < 0.001f);
}

void TestRHIConfigDefaults() {
    const duct::rhi::RHIConfig cfg;
    assert(cfg.enableValidation);
    assert(cfg.enableDebugLabels);
    assert(cfg.maxFramesInFlight == 2);
    assert(cfg.preferredPresentMode == duct::rhi::PresentMode::Mailbox);
}

void TestRHIConfigCustom() {
    const duct::rhi::RHIConfig cfg{false, false, 3, duct::rhi::PresentMode::Immediate};
    assert(!cfg.enableValidation);
    assert(!cfg.enableDebugLabels);
    assert(cfg.maxFramesInFlight == 3);
    assert(cfg.preferredPresentMode == duct::rhi::PresentMode::Immediate);
}

void TestBackendEnum() {
    assert(static_cast<int>(duct::rhi::Backend::Vulkan) == 0);
}

void TestFormatEnum() {
    using duct::rhi::Format;
    assert(static_cast<int>(Format::Undefined) == 0);
    assert(static_cast<int>(Format::B8G8R8A8_UNorm) == 1);
    assert(static_cast<int>(Format::R8G8B8A8_UNorm) == 2);
    assert(static_cast<int>(Format::B8G8R8A8_SRGB) == 3);
    assert(static_cast<int>(Format::R8G8B8A8_SRGB) == 4);
}

void TestPresentModeEnum() {
    using duct::rhi::PresentMode;
    assert(static_cast<int>(PresentMode::Immediate) == 0);
    assert(static_cast<int>(PresentMode::Fifo) == 1);
    assert(static_cast<int>(PresentMode::Mailbox) == 2);
}

void TestBackendName() {
    const std::string_view name{duct::rhi::BackendName()};
    assert(name == "Vulkan");
}

// --- RHI Handle tests ---

template<typename Handle>
void TestHandleType() {
    // Default-constructed handle is invalid
    const Handle h;
    assert(!h.IsValid());
    assert(!h);
    assert(h.index == Handle::kInvalidIndex);
    assert(h.generation == 0);

    // Constructed with index+generation is valid
    const Handle h2(5, 1);
    assert(h2.IsValid());
    assert(h2);
    assert(h2.index == 5);
    assert(h2.generation == 1);

    // Two handles with same index+generation are equal
    const Handle h3(5, 1);
    assert(h2 == h3);
    assert(!(h2 != h3));

    // Two handles with different index are NOT equal
    const Handle h4(6, 1);
    assert(h2 != h4);
    assert(!(h2 == h4));

    // Two handles with same index but different generation are NOT equal
    const Handle h5(5, 2);
    assert(h2 != h5);
    assert(!(h2 == h5));

    // Reset() makes handle invalid
    Handle h6(10, 3);
    assert(h6.IsValid());
    h6.Reset();
    assert(!h6.IsValid());
    assert(!h6);
    assert(h6.index == Handle::kInvalidIndex);

    // Destroy/recreate scenario: old handle should NOT equal new handle
    const Handle oldHandle(5, 1);
    const Handle newHandle(5, 2); // same index, new generation after destroy+recreate
    assert(oldHandle != newHandle);

    // Hash: same handle produces same hash
    const std::size_t hash1 = duct::rhi::Hash(h2);
    const std::size_t hash2 = duct::rhi::Hash(h3);
    assert(hash1 == hash2);

    // Hash: different handles produce different hash (basic smoke)
    const std::size_t hash3 = duct::rhi::Hash(h4);
    assert(hash1 != hash3);

    // Hash: invalid handles produce consistent hash
    const Handle invalid1;
    const Handle invalid2;
    assert(duct::rhi::Hash(invalid1) == duct::rhi::Hash(invalid2));
}

void TestBufferHandle() { TestHandleType<duct::rhi::BufferHandle>(); }
void TestTextureHandle() { TestHandleType<duct::rhi::TextureHandle>(); }
void TestSamplerHandle() { TestHandleType<duct::rhi::SamplerHandle>(); }
void TestShaderHandle() { TestHandleType<duct::rhi::ShaderHandle>(); }
void TestPipelineHandle() { TestHandleType<duct::rhi::PipelineHandle>(); }
void TestDescriptorSetHandle() { TestHandleType<duct::rhi::DescriptorSetHandle>(); }
void TestCommandListHandle() { TestHandleType<duct::rhi::CommandListHandle>(); }

void TestHandleTypeSafety() {
    // BufferHandle and TextureHandle are distinct types — cannot be compared
    const duct::rhi::BufferHandle buf(1, 0);
    const duct::rhi::TextureHandle tex(1, 0);
    // These are different types; the following would not compile:
    // assert(buf == tex); // compile error
    (void)buf;
    (void)tex;
}

} // namespace

int main() {
    TestClearColorDefaults();
    TestClearColorCustom();
    TestRHIConfigDefaults();
    TestRHIConfigCustom();
    TestBackendEnum();
    TestFormatEnum();
    TestPresentModeEnum();
    TestBackendName();
    TestBufferHandle();
    TestTextureHandle();
    TestSamplerHandle();
    TestShaderHandle();
    TestPipelineHandle();
    TestDescriptorSetHandle();
    TestCommandListHandle();
    TestHandleTypeSafety();
    return 0;
}
