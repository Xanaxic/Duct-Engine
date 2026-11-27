#include "engine/rendering/d3d12/d3d12_dxc_blob.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <span>
#include <utility>

namespace {

[[nodiscard]] auto BlobBytes(duct::rhi::d3d12::IDxcBlob& blob) -> std::span<const std::byte> {
    return std::span<const std::byte>(static_cast<const std::byte*>(blob.GetBufferPointer()),
                                      blob.GetBufferSize());
}

TEST(D3D12DxcBlob, OwnsCopiedBytecodeAfterSourceMutation) {
    std::array<std::byte, 4> source{
        std::byte{'D'},
        std::byte{'X'},
        std::byte{'B'},
        std::byte{'C'},
    };
    const std::array<std::byte, 4> expected = source;

    auto blobResult = duct::rhi::d3d12::CreateDxcOwnedBlob(source);
    ASSERT_TRUE(blobResult.IsOk()) << blobResult.GetError().Message();
    auto blob = std::move(blobResult).Unwrap();

    source.fill(std::byte{0});

    ASSERT_EQ(blob->GetBufferSize(), expected.size());
    const std::span<const std::byte> bytes = BlobBytes(*blob.Get());
    EXPECT_TRUE(std::equal(bytes.begin(), bytes.end(), expected.begin(), expected.end()));
}

TEST(D3D12DxcBlob, KeepsDataAliveThroughComReferences) {
    const std::array<std::byte, 4> source{
        std::byte{'D'},
        std::byte{'X'},
        std::byte{'B'},
        std::byte{'C'},
    };

    auto blobResult = duct::rhi::d3d12::CreateDxcOwnedBlob(source);
    ASSERT_TRUE(blobResult.IsOk()) << blobResult.GetError().Message();
    auto blob = std::move(blobResult).Unwrap();

    duct::rhi::d3d12::IDxcBlob* retained = nullptr;
    ASSERT_EQ(blob->QueryInterface(__uuidof(duct::rhi::d3d12::IDxcBlob),
                                   reinterpret_cast<void**>(&retained)),
              S_OK);
    ASSERT_NE(retained, nullptr);

    blob.Reset();

    ASSERT_EQ(retained->GetBufferSize(), source.size());
    const std::span<const std::byte> bytes = BlobBytes(*retained);
    EXPECT_TRUE(std::equal(bytes.begin(), bytes.end(), source.begin(), source.end()));
    EXPECT_EQ(retained->Release(), 0u);
}

} // namespace
