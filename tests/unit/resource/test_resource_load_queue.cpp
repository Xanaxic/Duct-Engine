#include "engine/core/io/vfs.h"
#include "engine/resource/resource_load_queue.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/raw_data.h"
#include "tests/shared/temp_dir.h"

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <string>
#include <utility>
#include <vector>

using duct::resource::AssetRegistry;
using duct::resource::RawData;
using duct::resource::ResourceLoadQueue;
using duct::resource::ResourceLoadState;
using duct::resource::ResourceLoadTicket;
using duct::resource::ResourceRegistry;

// Helpers

static void WriteBinaryFile(const std::filesystem::path& path,
                            const std::vector<std::byte>& bytes) {
    std::ofstream file(path, std::ios::binary);
    file.write(reinterpret_cast<const char*>(bytes.data()),
               static_cast<std::streamsize>(bytes.size()));
}

static void SetupVFS(duct::io::VFS& vfs, const std::filesystem::path& tempDir,
                     const std::string& virtualRoot = "/test/") {
    duct::io::MountDesc mount;
    mount.virtualRoot = virtualRoot;
    mount.physicalRoot = tempDir;
    auto result = vfs.Mount(mount);
    EXPECT_TRUE(result.IsOk());
}

// Submit valid request returns non-zero ticket
TEST(ResourceLoadQueue, SubmitValidRequestReturnsNonZeroTicket) {
    auto temp = duct::tests::TempDir::Create("resource_load_queue");
    ASSERT_TRUE(temp.IsOk()) << temp.GetError().Message();
    auto directory = std::move(temp).Unwrap();
    const auto& tempDir = directory.Path();
    std::vector<std::byte> rawBytes{std::byte{0x01}, std::byte{0x02}, std::byte{0x03}};
    WriteBinaryFile(tempDir / "data.raw", rawBytes);

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);
    ResourceRegistry resources(vfs);

    AssetRegistry assets;
    auto rawId = duct::core::AssetId{1, 1};
    auto regResult = assets.RegisterAsset(rawId, "/test/data.raw",
                                          duct::resource::ResourceTraits<RawData>::GetTypeHash());
    EXPECT_TRUE(regResult.IsOk());

    ResourceLoadQueue queue(resources, assets);
    auto result = queue.Submit(duct::resource::ResourceLoadRequest::For<RawData>(rawId));
    ASSERT_TRUE(result.IsOk());
    auto ticket = std::move(result).Unwrap();
    EXPECT_TRUE(ticket.id != 0);
}

// GetReadyHandle reaches Ready state (synchronous v0)
TEST(ResourceLoadQueue, GetReadyHandleReachesReadyState) {
    auto temp = duct::tests::TempDir::Create("resource_load_queue");
    ASSERT_TRUE(temp.IsOk()) << temp.GetError().Message();
    auto directory = std::move(temp).Unwrap();
    const auto& tempDir = directory.Path();
    std::vector<std::byte> rawBytes{std::byte{0xDE}, std::byte{0xAD}, std::byte{0xBE}};
    WriteBinaryFile(tempDir / "data.raw", rawBytes);

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);
    ResourceRegistry resources(vfs);

    AssetRegistry assets;
    auto rawId = duct::core::AssetId{1, 1};
    auto regResult = assets.RegisterAsset(rawId, "/test/data.raw",
                                          duct::resource::ResourceTraits<RawData>::GetTypeHash());
    EXPECT_TRUE(regResult.IsOk());

    ResourceLoadQueue queue(resources, assets);
    auto submitResult = queue.Submit(duct::resource::ResourceLoadRequest::For<RawData>(rawId));
    ASSERT_TRUE(submitResult.IsOk());
    auto ticket = std::move(submitResult).Unwrap();

    auto drainResult = queue.DrainReady();
    EXPECT_TRUE(drainResult.IsOk());

    auto handleResult = queue.GetReadyHandle<RawData>(ticket);
    EXPECT_TRUE(handleResult.IsOk());

    // Verify the request moved to Ready
    auto progressResult = queue.GetProgress(ticket);
    ASSERT_TRUE(progressResult.IsOk());
    auto progress = std::move(progressResult).Unwrap();
    EXPECT_TRUE(progress.state == ResourceLoadState::Ready);
}

// GetReadyHandle<T> returns the loaded handle with correct data
TEST(ResourceLoadQueue, GetReadyHandleReturnsLoadedHandle) {
    auto temp = duct::tests::TempDir::Create("resource_load_queue");
    ASSERT_TRUE(temp.IsOk()) << temp.GetError().Message();
    auto directory = std::move(temp).Unwrap();
    const auto& tempDir = directory.Path();
    std::vector<std::byte> rawBytes{std::byte{0x10}, std::byte{0x20}, std::byte{0x30}};
    WriteBinaryFile(tempDir / "data.raw", rawBytes);

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);
    ResourceRegistry resources(vfs);

    AssetRegistry assets;
    auto rawId = duct::core::AssetId{1, 1};
    auto regResult = assets.RegisterAsset(rawId, "/test/data.raw",
                                          duct::resource::ResourceTraits<RawData>::GetTypeHash());
    EXPECT_TRUE(regResult.IsOk());

    ResourceLoadQueue queue(resources, assets);
    auto submitResult = queue.Submit(duct::resource::ResourceLoadRequest::For<RawData>(rawId));
    ASSERT_TRUE(submitResult.IsOk());
    auto ticket = std::move(submitResult).Unwrap();

    auto drainResult = queue.DrainReady();
    EXPECT_TRUE(drainResult.IsOk());

    auto handleResult = queue.GetReadyHandle<RawData>(ticket);
    ASSERT_TRUE(handleResult.IsOk());
    auto handle = std::move(handleResult).Unwrap();
    EXPECT_TRUE(!handle.IsNull());

    // Verify the resource data matches
    auto getResult = resources.Get<RawData>(handle);
    ASSERT_TRUE(getResult.IsOk());
    const auto& rawData = std::move(getResult).Unwrap().get();
    EXPECT_TRUE(rawData.GetSize() == rawBytes.size());
}

// GetReadyHandle<T> rejects mismatched type
TEST(ResourceLoadQueue, GetReadyHandleRejectsMismatchedType) {
    auto temp = duct::tests::TempDir::Create("resource_load_queue");
    ASSERT_TRUE(temp.IsOk()) << temp.GetError().Message();
    auto directory = std::move(temp).Unwrap();
    const auto& tempDir = directory.Path();
    std::vector<std::byte> rawBytes{std::byte{0xAA}, std::byte{0xBB}};
    WriteBinaryFile(tempDir / "data.raw", rawBytes);

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);
    ResourceRegistry resources(vfs);

    AssetRegistry assets;
    auto rawId = duct::core::AssetId{1, 1};
    auto regResult = assets.RegisterAsset(rawId, "/test/data.raw",
                                          duct::resource::ResourceTraits<RawData>::GetTypeHash());
    EXPECT_TRUE(regResult.IsOk());

    ResourceLoadQueue queue(resources, assets);
    auto submitResult = queue.Submit(duct::resource::ResourceLoadRequest::For<RawData>(rawId));
    ASSERT_TRUE(submitResult.IsOk());
    auto ticket = std::move(submitResult).Unwrap();

    auto drainResult = queue.DrainReady();
    EXPECT_TRUE(drainResult.IsOk());

    // Request with RawData typeHash but try to GetReadyHandle<MeshResource>
    auto wrongResult = queue.GetReadyHandle<duct::resource::MeshResource>(ticket);
    ASSERT_TRUE(wrongResult.IsErr());
    EXPECT_TRUE(wrongResult.GetError().Code() == duct::ErrorCode::ResourceTypeMismatch);
}

// GetProgress on invalid ticket returns InvalidData
TEST(ResourceLoadQueue, GetProgressInvalidTicket) {
    auto temp = duct::tests::TempDir::Create("resource_load_queue");
    ASSERT_TRUE(temp.IsOk()) << temp.GetError().Message();
    auto directory = std::move(temp).Unwrap();
    const auto& tempDir = directory.Path();

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);
    ResourceRegistry resources(vfs);
    AssetRegistry assets;

    ResourceLoadQueue queue(resources, assets);
    ResourceLoadTicket bogus{999999};
    auto result = queue.GetProgress(bogus);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

// Cancel on pending ticket transitions to Cancelled
TEST(ResourceLoadQueue, CancelPendingTicket) {
    auto temp = duct::tests::TempDir::Create("resource_load_queue");
    ASSERT_TRUE(temp.IsOk()) << temp.GetError().Message();
    auto directory = std::move(temp).Unwrap();
    const auto& tempDir = directory.Path();
    std::vector<std::byte> rawBytes{std::byte{0x01}};
    WriteBinaryFile(tempDir / "data.raw", rawBytes);

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);
    ResourceRegistry resources(vfs);

    AssetRegistry assets;
    auto rawId = duct::core::AssetId{1, 1};
    auto regResult = assets.RegisterAsset(rawId, "/test/data.raw",
                                          duct::resource::ResourceTraits<RawData>::GetTypeHash());
    EXPECT_TRUE(regResult.IsOk());

    ResourceLoadQueue queue(resources, assets);
    auto submitResult = queue.Submit(duct::resource::ResourceLoadRequest::For<RawData>(rawId));
    ASSERT_TRUE(submitResult.IsOk());
    auto ticket = std::move(submitResult).Unwrap();

    auto cancelResult = queue.Cancel(ticket);
    EXPECT_TRUE(cancelResult.IsOk());

    auto progressResult = queue.GetProgress(ticket);
    ASSERT_TRUE(progressResult.IsOk());
    auto progress = std::move(progressResult).Unwrap();
    EXPECT_TRUE(progress.state == ResourceLoadState::Cancelled);
}

// GetReadyHandle on pending ticket returns InvalidData
TEST(ResourceLoadQueue, GetReadyHandlePendingTicketReturnsError) {
    auto temp = duct::tests::TempDir::Create("resource_load_queue");
    ASSERT_TRUE(temp.IsOk()) << temp.GetError().Message();
    auto directory = std::move(temp).Unwrap();
    const auto& tempDir = directory.Path();
    std::vector<std::byte> rawBytes{std::byte{0x01}};
    WriteBinaryFile(tempDir / "data.raw", rawBytes);

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);
    ResourceRegistry resources(vfs);

    AssetRegistry assets;
    auto rawId = duct::core::AssetId{1, 1};
    auto regResult = assets.RegisterAsset(rawId, "/test/data.raw",
                                          duct::resource::ResourceTraits<RawData>::GetTypeHash());
    EXPECT_TRUE(regResult.IsOk());

    ResourceLoadQueue queue(resources, assets);
    auto submitResult = queue.Submit(duct::resource::ResourceLoadRequest::For<RawData>(rawId));
    ASSERT_TRUE(submitResult.IsOk());
    auto ticket = std::move(submitResult).Unwrap();

    auto handleResult = queue.GetReadyHandle<RawData>(ticket);
    ASSERT_TRUE(handleResult.IsErr());
    EXPECT_TRUE(handleResult.GetError().Code() == duct::ErrorCode::InvalidData);
}

// Cancel on ready ticket is no-op
TEST(ResourceLoadQueue, CancelReadyTicketIsNoop) {
    auto temp = duct::tests::TempDir::Create("resource_load_queue");
    ASSERT_TRUE(temp.IsOk()) << temp.GetError().Message();
    auto directory = std::move(temp).Unwrap();
    const auto& tempDir = directory.Path();
    std::vector<std::byte> rawBytes{std::byte{0xA0}};
    WriteBinaryFile(tempDir / "data.raw", rawBytes);

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);
    ResourceRegistry resources(vfs);

    AssetRegistry assets;
    auto rawId = duct::core::AssetId{1, 1};
    auto regResult = assets.RegisterAsset(rawId, "/test/data.raw",
                                          duct::resource::ResourceTraits<RawData>::GetTypeHash());
    EXPECT_TRUE(regResult.IsOk());

    ResourceLoadQueue queue(resources, assets);
    auto submitResult = queue.Submit(duct::resource::ResourceLoadRequest::For<RawData>(rawId));
    ASSERT_TRUE(submitResult.IsOk());
    auto ticket = std::move(submitResult).Unwrap();

    auto drainResult = queue.DrainReady();
    EXPECT_TRUE(drainResult.IsOk());

    // Cancel on ready should succeed silently (no-op)
    auto cancelResult = queue.Cancel(ticket);
    EXPECT_TRUE(cancelResult.IsOk());

    // State should still be Ready
    auto progressResult = queue.GetProgress(ticket);
    ASSERT_TRUE(progressResult.IsOk());
    auto progress = std::move(progressResult).Unwrap();
    EXPECT_TRUE(progress.state == ResourceLoadState::Ready);
}

// Failed load preserves ErrorCode and message
TEST(ResourceLoadQueue, FailedLoadPreservesErrorAndMessage) {
    auto temp = duct::tests::TempDir::Create("resource_load_queue");
    ASSERT_TRUE(temp.IsOk()) << temp.GetError().Message();
    auto directory = std::move(temp).Unwrap();
    const auto& tempDir = directory.Path();
    // Do NOT write a file — the path is registered but doesn't exist on disk.

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);
    ResourceRegistry resources(vfs);

    AssetRegistry assets;
    auto rawId = duct::core::AssetId{1, 1};
    auto regResult = assets.RegisterAsset(rawId, "/test/nonexistent.raw",
                                          duct::resource::ResourceTraits<RawData>::GetTypeHash());
    EXPECT_TRUE(regResult.IsOk());

    ResourceLoadQueue queue(resources, assets);
    auto submitResult = queue.Submit(duct::resource::ResourceLoadRequest::For<RawData>(rawId));
    ASSERT_TRUE(submitResult.IsOk());
    auto ticket = std::move(submitResult).Unwrap();

    auto drainResult = queue.DrainReady();
    EXPECT_TRUE(drainResult.IsOk());

    auto handleResult = queue.GetReadyHandle<RawData>(ticket);
    ASSERT_TRUE(handleResult.IsErr());
    EXPECT_TRUE(handleResult.GetError().Code() == duct::ErrorCode::ResourceNotFound);

    // Progress should reflect Failed state with preserved error
    auto progressResult = queue.GetProgress(ticket);
    ASSERT_TRUE(progressResult.IsOk());
    auto progress = std::move(progressResult).Unwrap();
    EXPECT_TRUE(progress.state == ResourceLoadState::Failed);
    EXPECT_TRUE(progress.error.has_value());
    EXPECT_TRUE(progress.error->Code() == duct::ErrorCode::ResourceNotFound);
    EXPECT_FALSE(progress.error->Message().empty());

    // A second GetReadyHandle should return the same error
    auto handleResult2 = queue.GetReadyHandle<RawData>(ticket);
    ASSERT_TRUE(handleResult2.IsErr());
    EXPECT_TRUE(handleResult2.GetError().Code() == duct::ErrorCode::ResourceNotFound);
}

// Multiple submits create unique tickets
TEST(ResourceLoadQueue, MultipleSubmitsUniqueTickets) {
    auto temp = duct::tests::TempDir::Create("resource_load_queue");
    ASSERT_TRUE(temp.IsOk()) << temp.GetError().Message();
    auto directory = std::move(temp).Unwrap();
    const auto& tempDir = directory.Path();
    std::vector<std::byte> rawBytes{std::byte{0x01}};
    WriteBinaryFile(tempDir / "a.raw", rawBytes);
    WriteBinaryFile(tempDir / "b.raw", rawBytes);
    WriteBinaryFile(tempDir / "c.raw", rawBytes);

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);
    ResourceRegistry resources(vfs);

    AssetRegistry assets;
    auto id1 = duct::core::AssetId{1, 1};
    auto id2 = duct::core::AssetId{2, 2};
    auto id3 = duct::core::AssetId{3, 3};
    EXPECT_TRUE(assets
                    .RegisterAsset(id1, "/test/a.raw",
                                   duct::resource::ResourceTraits<RawData>::GetTypeHash())
                    .IsOk());
    EXPECT_TRUE(assets
                    .RegisterAsset(id2, "/test/b.raw",
                                   duct::resource::ResourceTraits<RawData>::GetTypeHash())
                    .IsOk());
    EXPECT_TRUE(assets
                    .RegisterAsset(id3, "/test/c.raw",
                                   duct::resource::ResourceTraits<RawData>::GetTypeHash())
                    .IsOk());

    ResourceLoadQueue queue(resources, assets);

    auto r1 = queue.Submit(duct::resource::ResourceLoadRequest::For<RawData>(id1));
    auto r2 = queue.Submit(duct::resource::ResourceLoadRequest::For<RawData>(id2));
    auto r3 = queue.Submit(duct::resource::ResourceLoadRequest::For<RawData>(id3));
    EXPECT_TRUE(r1.IsOk() && r2.IsOk() && r3.IsOk());

    auto t1 = std::move(r1).Unwrap();
    auto t2 = std::move(r2).Unwrap();
    auto t3 = std::move(r3).Unwrap();
    EXPECT_TRUE(t1.id != t2.id);
    EXPECT_TRUE(t1.id != t3.id);
    EXPECT_TRUE(t2.id != t3.id);
}

// GetReadyHandle on cancelled ticket returns error
TEST(ResourceLoadQueue, GetReadyHandleOnCancelledTicketReturnsError) {
    auto temp = duct::tests::TempDir::Create("resource_load_queue");
    ASSERT_TRUE(temp.IsOk()) << temp.GetError().Message();
    auto directory = std::move(temp).Unwrap();
    const auto& tempDir = directory.Path();
    std::vector<std::byte> rawBytes{std::byte{0xCC}};
    WriteBinaryFile(tempDir / "data.raw", rawBytes);

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);
    ResourceRegistry resources(vfs);

    AssetRegistry assets;
    auto rawId = duct::core::AssetId{1, 1};
    auto regResult = assets.RegisterAsset(rawId, "/test/data.raw",
                                          duct::resource::ResourceTraits<RawData>::GetTypeHash());
    EXPECT_TRUE(regResult.IsOk());

    ResourceLoadQueue queue(resources, assets);
    auto submitResult = queue.Submit(duct::resource::ResourceLoadRequest::For<RawData>(rawId));
    ASSERT_TRUE(submitResult.IsOk());
    auto ticket = std::move(submitResult).Unwrap();

    // Cancel before loading
    auto cancelResult = queue.Cancel(ticket);
    EXPECT_TRUE(cancelResult.IsOk());

    // GetReadyHandle should reject cancelled request
    auto handleResult = queue.GetReadyHandle<RawData>(ticket);
    ASSERT_TRUE(handleResult.IsErr());
    EXPECT_TRUE(handleResult.GetError().Code() == duct::ErrorCode::InvalidData);
}

// Cancel on Failed ticket preserves Failed state and error diagnostics
TEST(ResourceLoadQueue, CancelOnFailedPreservesState) {
    auto temp = duct::tests::TempDir::Create("resource_load_queue");
    ASSERT_TRUE(temp.IsOk()) << temp.GetError().Message();
    auto directory = std::move(temp).Unwrap();
    const auto& tempDir = directory.Path();
    // Do NOT write a file — the path is registered but doesn't exist on disk.

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);
    ResourceRegistry resources(vfs);

    AssetRegistry assets;
    auto rawId = duct::core::AssetId{1, 1};
    auto regResult = assets.RegisterAsset(rawId, "/test/nonexistent.raw",
                                          duct::resource::ResourceTraits<RawData>::GetTypeHash());
    EXPECT_TRUE(regResult.IsOk());

    ResourceLoadQueue queue(resources, assets);
    auto submitResult = queue.Submit(duct::resource::ResourceLoadRequest::For<RawData>(rawId));
    ASSERT_TRUE(submitResult.IsOk());
    auto ticket = std::move(submitResult).Unwrap();

    auto drainResult = queue.DrainReady();
    EXPECT_TRUE(drainResult.IsOk());

    auto handleResult = queue.GetReadyHandle<RawData>(ticket);
    ASSERT_TRUE(handleResult.IsErr());
    EXPECT_TRUE(handleResult.GetError().Code() == duct::ErrorCode::ResourceNotFound);

    // Verify state is Failed
    auto progressResult = queue.GetProgress(ticket);
    ASSERT_TRUE(progressResult.IsOk());
    auto progress = std::move(progressResult).Unwrap();
    EXPECT_TRUE(progress.state == ResourceLoadState::Failed);
    EXPECT_TRUE(progress.error.has_value());
    EXPECT_TRUE(progress.error->Code() == duct::ErrorCode::ResourceNotFound);

    // Cancel on failed ticket should be a no-op
    auto cancelResult = queue.Cancel(ticket);
    EXPECT_TRUE(cancelResult.IsOk());

    // Verify Failed state is preserved (not overwritten with Cancelled)
    auto progressResult2 = queue.GetProgress(ticket);
    ASSERT_TRUE(progressResult2.IsOk());
    auto progress2 = std::move(progressResult2).Unwrap();
    EXPECT_TRUE(progress2.state == ResourceLoadState::Failed);
    EXPECT_TRUE(progress2.error.has_value());
    EXPECT_TRUE(progress2.error->Code() == duct::ErrorCode::ResourceNotFound);
}
