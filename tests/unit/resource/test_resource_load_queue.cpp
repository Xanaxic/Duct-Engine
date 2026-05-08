#include "engine/core/io/vfs.h"
#include "engine/resource/resource_load_queue.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/raw_data.h"

#include <cassert>
#include <cstdint>
#include <filesystem>
#include <fstream>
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

static auto CreateTempDir() -> std::filesystem::path {
    static std::uint32_t counter = 0;
    auto dir = std::filesystem::temp_directory_path() /
               ("duct_test_resource_load_queue_" + std::to_string(counter++));
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir);
    return dir;
}

static void RemoveTempDir(const std::filesystem::path& dir) {
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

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
    assert(result.IsOk());
}

// LQ1: Submit valid request returns non-zero ticket
static void TestSubmitValidRequestReturnsNonZeroTicket() {
    auto tempDir = CreateTempDir();
    std::vector<std::byte> rawBytes{std::byte{0x01}, std::byte{0x02}, std::byte{0x03}};
    WriteBinaryFile(tempDir / "data.raw", rawBytes);

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);
    ResourceRegistry resources(vfs);

    AssetRegistry assets;
    auto rawId = duct::core::AssetId{1, 1};
    auto regResult = assets.RegisterAsset(rawId, "/test/data.raw",
                                          duct::resource::ResourceTraits<RawData>::GetTypeHash());
    assert(regResult.IsOk());

    ResourceLoadQueue queue(resources, assets);
    auto result = queue.Submit(
        duct::resource::ResourceLoadRequest::For<RawData>(rawId));
    assert(result.IsOk());
    auto ticket = std::move(result).Unwrap();
    assert(ticket.id != 0);

    RemoveTempDir(tempDir);
}

// LQ2: GetReadyHandle reaches Ready state (synchronous v0)
static void TestGetReadyHandleReachesReadyState() {
    auto tempDir = CreateTempDir();
    std::vector<std::byte> rawBytes{std::byte{0xDE}, std::byte{0xAD}, std::byte{0xBE}};
    WriteBinaryFile(tempDir / "data.raw", rawBytes);

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);
    ResourceRegistry resources(vfs);

    AssetRegistry assets;
    auto rawId = duct::core::AssetId{1, 1};
    auto regResult = assets.RegisterAsset(rawId, "/test/data.raw",
                                          duct::resource::ResourceTraits<RawData>::GetTypeHash());
    assert(regResult.IsOk());

    ResourceLoadQueue queue(resources, assets);
    auto submitResult = queue.Submit(
        duct::resource::ResourceLoadRequest::For<RawData>(rawId));
    assert(submitResult.IsOk());
    auto ticket = std::move(submitResult).Unwrap();

    auto drainResult = queue.DrainReady();
    assert(drainResult.IsOk());

    auto handleResult = queue.GetReadyHandle<RawData>(ticket);
    assert(handleResult.IsOk());

    // Verify the request moved to Ready
    auto progressResult = queue.GetProgress(ticket);
    assert(progressResult.IsOk());
    auto progress = std::move(progressResult).Unwrap();
    assert(progress.state == ResourceLoadState::Ready);

    RemoveTempDir(tempDir);
}

// LQ3: GetReadyHandle<T> returns the loaded handle with correct data
static void TestGetReadyHandleReturnsLoadedHandle() {
    auto tempDir = CreateTempDir();
    std::vector<std::byte> rawBytes{std::byte{0x10}, std::byte{0x20}, std::byte{0x30}};
    WriteBinaryFile(tempDir / "data.raw", rawBytes);

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);
    ResourceRegistry resources(vfs);

    AssetRegistry assets;
    auto rawId = duct::core::AssetId{1, 1};
    auto regResult = assets.RegisterAsset(rawId, "/test/data.raw",
                                          duct::resource::ResourceTraits<RawData>::GetTypeHash());
    assert(regResult.IsOk());

    ResourceLoadQueue queue(resources, assets);
    auto submitResult = queue.Submit(
        duct::resource::ResourceLoadRequest::For<RawData>(rawId));
    assert(submitResult.IsOk());
    auto ticket = std::move(submitResult).Unwrap();

    auto drainResult = queue.DrainReady();
    assert(drainResult.IsOk());

    auto handleResult = queue.GetReadyHandle<RawData>(ticket);
    assert(handleResult.IsOk());
    auto handle = std::move(handleResult).Unwrap();
    assert(!handle.IsNull());

    // Verify the resource data matches
    auto getResult = resources.Get<RawData>(handle);
    assert(getResult.IsOk());
    const auto& rawData = std::move(getResult).Unwrap().get();
    assert(rawData.GetSize() == rawBytes.size());

    RemoveTempDir(tempDir);
}

// LQ4: GetReadyHandle<T> rejects mismatched type
static void TestGetReadyHandleRejectsMismatchedType() {
    auto tempDir = CreateTempDir();
    std::vector<std::byte> rawBytes{std::byte{0xAA}, std::byte{0xBB}};
    WriteBinaryFile(tempDir / "data.raw", rawBytes);

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);
    ResourceRegistry resources(vfs);

    AssetRegistry assets;
    auto rawId = duct::core::AssetId{1, 1};
    auto regResult = assets.RegisterAsset(rawId, "/test/data.raw",
                                          duct::resource::ResourceTraits<RawData>::GetTypeHash());
    assert(regResult.IsOk());

    ResourceLoadQueue queue(resources, assets);
    auto submitResult = queue.Submit(
        duct::resource::ResourceLoadRequest::For<RawData>(rawId));
    assert(submitResult.IsOk());
    auto ticket = std::move(submitResult).Unwrap();

    auto drainResult = queue.DrainReady();
    assert(drainResult.IsOk());

    // Request with RawData typeHash but try to GetReadyHandle<MeshResource>
    auto wrongResult = queue.GetReadyHandle<duct::resource::MeshResource>(ticket);
    assert(wrongResult.IsErr());
    assert(wrongResult.GetError() == duct::ErrorCode::ResourceTypeMismatch);

    RemoveTempDir(tempDir);
}

// LQ5: GetProgress on invalid ticket returns InvalidData
static void TestGetProgressInvalidTicket() {
    auto tempDir = CreateTempDir();

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);
    ResourceRegistry resources(vfs);
    AssetRegistry assets;

    ResourceLoadQueue queue(resources, assets);
    ResourceLoadTicket bogus{999999};
    auto result = queue.GetProgress(bogus);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);

    RemoveTempDir(tempDir);
}

// LQ6: Cancel on pending ticket transitions to Cancelled
static void TestCancelPendingTicket() {
    auto tempDir = CreateTempDir();
    std::vector<std::byte> rawBytes{std::byte{0x01}};
    WriteBinaryFile(tempDir / "data.raw", rawBytes);

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);
    ResourceRegistry resources(vfs);

    AssetRegistry assets;
    auto rawId = duct::core::AssetId{1, 1};
    auto regResult = assets.RegisterAsset(rawId, "/test/data.raw",
                                          duct::resource::ResourceTraits<RawData>::GetTypeHash());
    assert(regResult.IsOk());

    ResourceLoadQueue queue(resources, assets);
    auto submitResult = queue.Submit(
        duct::resource::ResourceLoadRequest::For<RawData>(rawId));
    assert(submitResult.IsOk());
    auto ticket = std::move(submitResult).Unwrap();

    auto cancelResult = queue.Cancel(ticket);
    assert(cancelResult.IsOk());

    auto progressResult = queue.GetProgress(ticket);
    assert(progressResult.IsOk());
    auto progress = std::move(progressResult).Unwrap();
    assert(progress.state == ResourceLoadState::Cancelled);

    RemoveTempDir(tempDir);
}

// LQ7: GetReadyHandle on pending ticket returns InvalidData
static void TestGetReadyHandlePendingTicketReturnsError() {
    auto tempDir = CreateTempDir();
    std::vector<std::byte> rawBytes{std::byte{0x01}};
    WriteBinaryFile(tempDir / "data.raw", rawBytes);

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);
    ResourceRegistry resources(vfs);

    AssetRegistry assets;
    auto rawId = duct::core::AssetId{1, 1};
    auto regResult = assets.RegisterAsset(rawId, "/test/data.raw",
                                          duct::resource::ResourceTraits<RawData>::GetTypeHash());
    assert(regResult.IsOk());

    ResourceLoadQueue queue(resources, assets);
    auto submitResult = queue.Submit(
        duct::resource::ResourceLoadRequest::For<RawData>(rawId));
    assert(submitResult.IsOk());
    auto ticket = std::move(submitResult).Unwrap();

    auto handleResult = queue.GetReadyHandle<RawData>(ticket);
    assert(handleResult.IsErr());
    assert(handleResult.GetError() == duct::ErrorCode::InvalidData);

    RemoveTempDir(tempDir);
}

// LQ8: Cancel on ready ticket is no-op
static void TestCancelReadyTicketIsNoop() {
    auto tempDir = CreateTempDir();
    std::vector<std::byte> rawBytes{std::byte{0xA0}};
    WriteBinaryFile(tempDir / "data.raw", rawBytes);

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);
    ResourceRegistry resources(vfs);

    AssetRegistry assets;
    auto rawId = duct::core::AssetId{1, 1};
    auto regResult = assets.RegisterAsset(rawId, "/test/data.raw",
                                          duct::resource::ResourceTraits<RawData>::GetTypeHash());
    assert(regResult.IsOk());

    ResourceLoadQueue queue(resources, assets);
    auto submitResult = queue.Submit(
        duct::resource::ResourceLoadRequest::For<RawData>(rawId));
    assert(submitResult.IsOk());
    auto ticket = std::move(submitResult).Unwrap();

    auto drainResult = queue.DrainReady();
    assert(drainResult.IsOk());

    // Cancel on ready should succeed silently (no-op)
    auto cancelResult = queue.Cancel(ticket);
    assert(cancelResult.IsOk());

    // State should still be Ready
    auto progressResult = queue.GetProgress(ticket);
    assert(progressResult.IsOk());
    auto progress = std::move(progressResult).Unwrap();
    assert(progress.state == ResourceLoadState::Ready);

    RemoveTempDir(tempDir);
}

// LQ9: Failed load preserves ErrorCode and message
static void TestFailedLoadPreservesErrorAndMessage() {
    auto tempDir = CreateTempDir();
    // Do NOT write a file — the path is registered but doesn't exist on disk.

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);
    ResourceRegistry resources(vfs);

    AssetRegistry assets;
    auto rawId = duct::core::AssetId{1, 1};
    auto regResult = assets.RegisterAsset(rawId, "/test/nonexistent.raw",
                                          duct::resource::ResourceTraits<RawData>::GetTypeHash());
    assert(regResult.IsOk());

    ResourceLoadQueue queue(resources, assets);
    auto submitResult = queue.Submit(
        duct::resource::ResourceLoadRequest::For<RawData>(rawId));
    assert(submitResult.IsOk());
    auto ticket = std::move(submitResult).Unwrap();

    auto drainResult = queue.DrainReady();
    assert(drainResult.IsOk());

    auto handleResult = queue.GetReadyHandle<RawData>(ticket);
    assert(handleResult.IsErr());
    assert(handleResult.GetError() == duct::ErrorCode::ResourceNotFound);

    // Progress should reflect Failed state with preserved error
    auto progressResult = queue.GetProgress(ticket);
    assert(progressResult.IsOk());
    auto progress = std::move(progressResult).Unwrap();
    assert(progress.state == ResourceLoadState::Failed);
    assert(progress.error.has_value());
    assert(progress.error.value() == duct::ErrorCode::ResourceNotFound);
    assert(!progress.message.empty());

    // A second GetReadyHandle should return the same error
    auto handleResult2 = queue.GetReadyHandle<RawData>(ticket);
    assert(handleResult2.IsErr());
    assert(handleResult2.GetError() == duct::ErrorCode::ResourceNotFound);

    RemoveTempDir(tempDir);
}

// LQ10: Multiple submits create unique tickets
static void TestMultipleSubmitsUniqueTickets() {
    auto tempDir = CreateTempDir();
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
    assert(assets.RegisterAsset(id1, "/test/a.raw",
                                duct::resource::ResourceTraits<RawData>::GetTypeHash()).IsOk());
    assert(assets.RegisterAsset(id2, "/test/b.raw",
                                duct::resource::ResourceTraits<RawData>::GetTypeHash()).IsOk());
    assert(assets.RegisterAsset(id3, "/test/c.raw",
                                duct::resource::ResourceTraits<RawData>::GetTypeHash()).IsOk());

    ResourceLoadQueue queue(resources, assets);

    auto r1 = queue.Submit(duct::resource::ResourceLoadRequest::For<RawData>(id1));
    auto r2 = queue.Submit(duct::resource::ResourceLoadRequest::For<RawData>(id2));
    auto r3 = queue.Submit(duct::resource::ResourceLoadRequest::For<RawData>(id3));
    assert(r1.IsOk() && r2.IsOk() && r3.IsOk());

    auto t1 = std::move(r1).Unwrap();
    auto t2 = std::move(r2).Unwrap();
    auto t3 = std::move(r3).Unwrap();
    assert(t1.id != t2.id);
    assert(t1.id != t3.id);
    assert(t2.id != t3.id);

    RemoveTempDir(tempDir);
}

// LQ11: GetReadyHandle on cancelled ticket returns error
static void TestGetReadyHandleOnCancelledTicketReturnsError() {
    auto tempDir = CreateTempDir();
    std::vector<std::byte> rawBytes{std::byte{0xCC}};
    WriteBinaryFile(tempDir / "data.raw", rawBytes);

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);
    ResourceRegistry resources(vfs);

    AssetRegistry assets;
    auto rawId = duct::core::AssetId{1, 1};
    auto regResult = assets.RegisterAsset(rawId, "/test/data.raw",
                                          duct::resource::ResourceTraits<RawData>::GetTypeHash());
    assert(regResult.IsOk());

    ResourceLoadQueue queue(resources, assets);
    auto submitResult = queue.Submit(
        duct::resource::ResourceLoadRequest::For<RawData>(rawId));
    assert(submitResult.IsOk());
    auto ticket = std::move(submitResult).Unwrap();

    // Cancel before loading
    auto cancelResult = queue.Cancel(ticket);
    assert(cancelResult.IsOk());

    // GetReadyHandle should reject cancelled request
    auto handleResult = queue.GetReadyHandle<RawData>(ticket);
    assert(handleResult.IsErr());
    assert(handleResult.GetError() == duct::ErrorCode::InvalidData);

    RemoveTempDir(tempDir);
}

// LQ12: Cancel on Failed ticket preserves Failed state and error diagnostics
static void TestCancelOnFailedPreservesState() {
    auto tempDir = CreateTempDir();
    // Do NOT write a file — the path is registered but doesn't exist on disk.

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);
    ResourceRegistry resources(vfs);

    AssetRegistry assets;
    auto rawId = duct::core::AssetId{1, 1};
    auto regResult = assets.RegisterAsset(rawId, "/test/nonexistent.raw",
                                          duct::resource::ResourceTraits<RawData>::GetTypeHash());
    assert(regResult.IsOk());

    ResourceLoadQueue queue(resources, assets);
    auto submitResult = queue.Submit(
        duct::resource::ResourceLoadRequest::For<RawData>(rawId));
    assert(submitResult.IsOk());
    auto ticket = std::move(submitResult).Unwrap();

    auto drainResult = queue.DrainReady();
    assert(drainResult.IsOk());

    auto handleResult = queue.GetReadyHandle<RawData>(ticket);
    assert(handleResult.IsErr());
    assert(handleResult.GetError() == duct::ErrorCode::ResourceNotFound);

    // Verify state is Failed
    auto progressResult = queue.GetProgress(ticket);
    assert(progressResult.IsOk());
    auto progress = std::move(progressResult).Unwrap();
    assert(progress.state == ResourceLoadState::Failed);
    assert(progress.error.has_value());
    assert(progress.error.value() == duct::ErrorCode::ResourceNotFound);

    // Cancel on failed ticket should be a no-op
    auto cancelResult = queue.Cancel(ticket);
    assert(cancelResult.IsOk());

    // Verify Failed state is preserved (not overwritten with Cancelled)
    auto progressResult2 = queue.GetProgress(ticket);
    assert(progressResult2.IsOk());
    auto progress2 = std::move(progressResult2).Unwrap();
    assert(progress2.state == ResourceLoadState::Failed);
    assert(progress2.error.has_value());
    assert(progress2.error.value() == duct::ErrorCode::ResourceNotFound);

    RemoveTempDir(tempDir);
}

int main() {
    TestSubmitValidRequestReturnsNonZeroTicket();
    TestGetReadyHandleReachesReadyState();
    TestGetReadyHandleReturnsLoadedHandle();
    TestGetReadyHandleRejectsMismatchedType();
    TestGetProgressInvalidTicket();
    TestCancelPendingTicket();
    TestGetReadyHandlePendingTicketReturnsError();
    TestCancelReadyTicketIsNoop();
    TestFailedLoadPreservesErrorAndMessage();
    TestMultipleSubmitsUniqueTickets();
    TestGetReadyHandleOnCancelledTicketReturnsError();
    TestCancelOnFailedPreservesState();
    return 0;
}
