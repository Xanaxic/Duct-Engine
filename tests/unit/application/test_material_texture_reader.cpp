#include "engine/application/material_texture_reader.h"

#include "engine/core/io/vfs.h"
#include "engine/jobs/job_system.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_registry.h"
#include "tests/shared/temp_dir.h"

#include <chrono>
#include <fstream>
#include <gtest/gtest.h>
#include <latch>
#include <thread>

namespace {

using namespace duct;

TEST(MaterialTextureReader, FileLeaseAndExplicitFullTextureHaveIndependentLifetimes) {
    auto temp = tests::TempDir::Create("material_texture_source");
    ASSERT_TRUE(temp.IsOk());
    const auto folder = temp.Unwrap().Path();
    const auto bytes = resource::WriteTextureToBytes(resource::TextureResource(
        1, 1, resource::TextureFormat::R8G8B8A8_UNorm, std::vector<std::byte>(4, std::byte{0x91})));
    ASSERT_TRUE(bytes.IsOk());
    {
        std::ofstream out(folder / "map.ducttex", std::ios::binary);
        out.write(reinterpret_cast<const char*>(bytes.Unwrap().data()),
                  static_cast<std::streamsize>(bytes.Unwrap().size()));
        ASSERT_TRUE(out.good());
    }
    io::VFS vfs;
    ASSERT_TRUE(vfs.Mount({"/material-maps", folder}).IsOk());
    resource::Registry resources(vfs);
    resource::AssetRegistry assets;
    constexpr core::AssetId id{3, 5};
    constexpr core::ArtifactId artifact{7, 11};
    constexpr auto uri = "/material-maps/map.ducttex";
    ASSERT_TRUE(assets
                    .RegisterAsset(id, uri,
                                   resource::Traits<resource::TextureResource>::GetTypeHash(),
                                   artifact)
                    .IsOk());
    const auto lease = resource::AcquireMaterialTexture(resources, assets, id);
    ASSERT_TRUE(lease.IsOk());
    ASSERT_TRUE(
        std::holds_alternative<resource::Handle<resource::MaterialTextureSource>>(lease.Unwrap()));
    const auto source = std::get<resource::Handle<resource::MaterialTextureSource>>(lease.Unwrap());
    EXPECT_EQ(resources.Get(source).Unwrap().get().Artifact(), artifact);
    EXPECT_EQ(resources
                  .FindLoaded<resource::MaterialTextureSource>(
                      "/material-texture-source/00000000-0000-0003-0000-000000000005/"
                      "00000000-0000-0007-0000-00000000000b")
                  .Unwrap(),
              source);
    EXPECT_TRUE(resources.FindLoaded<resource::TextureResource>(uri).IsErr());
    const auto full = resources.Load<resource::TextureResource>(uri);
    ASSERT_TRUE(full.IsOk());
    EXPECT_EQ(resources.Get(full.Unwrap()).Unwrap().get().GetData().front(), std::byte{0x91});
    EXPECT_EQ(resource::FindMaterialTexture(resources, assets, id).Unwrap(), lease.Unwrap());
    {
        resource::MaterialTextureLookup lookup(resources, assets);
        EXPECT_EQ(lookup.Find(id).Unwrap(), lease.Unwrap());
        EXPECT_EQ(lookup.Find(id).Unwrap(), lease.Unwrap());
    }
    ASSERT_TRUE(resources.Unload(source).IsOk());
    EXPECT_TRUE(resources.IsValid(full.Unwrap()));
    EXPECT_EQ(std::get<resource::Handle<resource::TextureResource>>(
                  resource::FindMaterialTexture(resources, assets, id).Unwrap()),
              full.Unwrap());
    {
        resource::MaterialTextureLookup lookup(resources, assets);
        EXPECT_EQ(std::get<resource::Handle<resource::TextureResource>>(lookup.Find(id).Unwrap()),
                  full.Unwrap());
    }
    ASSERT_TRUE(resources.Unload(full.Unwrap()).IsOk());
    EXPECT_EQ(resources.GetHeldRefCountTotal(), 0U);
}

TEST(MaterialTextureReader, BoundsConcurrentReadsAndRetainedBytesThenDrainsItsOwnJobs) {
    constexpr auto bandBytes = 2U * 1024 * 1024;
    const resource::TextureResource source(2048, 256, resource::TextureFormat::R8G8B8A8_UNorm,
                                           std::vector<std::byte>(bandBytes, std::byte{0x29}));
    auto temp = tests::TempDir::Create("material_texture_reader");
    ASSERT_TRUE(temp.IsOk()) << temp.GetError().Message();
    const auto path = temp.Unwrap().Path() / "map.ducttex";
    {
        const auto bytes = resource::WriteTextureToBytes(source).Unwrap();
        std::ofstream output(path, std::ios::binary);
        output.write(reinterpret_cast<const char*>(bytes.data()),
                     static_cast<std::streamsize>(bytes.size()));
        ASSERT_TRUE(output.good());
    }
    jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize({.workerCount = 2}).IsOk());
    auto reader = app::MakeMaterialTextureReader(jobs);
    std::latch release(1);
    const auto hold = [&](jobs::JobContext&) { release.wait(); };
    const auto blockOne = jobs.SubmitWorker({.body = hold});
    const auto blockTwo = jobs.SubmitWorker({.body = hold});
    const auto first = reader->TryOpen({1, 1}, path);
    const auto second = reader->TryOpen({2, 1}, path);
    const auto third = reader->TryOpen({3, 1}, path);
    release.count_down();
    ASSERT_TRUE(blockOne.IsOk());
    ASSERT_TRUE(blockTwo.IsOk());
    ASSERT_TRUE(jobs.Wait(blockOne.Unwrap()).IsOk());
    ASSERT_TRUE(jobs.Wait(blockTwo.Unwrap()).IsOk());
    ASSERT_TRUE(first.IsOk() && first.Unwrap());
    ASSERT_TRUE(second.IsOk() && second.Unwrap());
    ASSERT_TRUE(third.IsOk());
    EXPECT_FALSE(third.Unwrap());

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
    const auto waitLayout = [&](resource::MaterialTextureReader::FileId id) {
        do {
            const auto layout = reader->PollLayout(id);
            if (layout.IsErr())
                return false;
            if (layout.Unwrap())
                return layout.Unwrap()->levels[0].payloadBytes == bandBytes;
            std::this_thread::yield();
        } while (std::chrono::steady_clock::now() < deadline);
        return false;
    };
    std::vector<resource::MaterialTextureReader::FileId> files{*first.Unwrap(), *second.Unwrap()};
    ASSERT_TRUE(waitLayout(files[0]));
    ASSERT_TRUE(waitLayout(files[1]));
    for (std::uint32_t id = 3; id <= 9; ++id) {
        const auto opened = reader->TryOpen({id, 1}, path);
        ASSERT_TRUE(opened.IsOk() && opened.Unwrap());
        files.push_back(*opened.Unwrap());
        ASSERT_TRUE(waitLayout(files.back()));
    }
    for (std::size_t i = 0; i < files.size() - 1; ++i) {
        const auto read = reader->TryRead(files[i], {0, 0, 256});
        ASSERT_TRUE(read.IsOk() && read.Unwrap());
        std::span<const std::byte> received;
        while (received.empty() && std::chrono::steady_clock::now() < deadline) {
            const auto polled = reader->PollBand(files[i]);
            ASSERT_TRUE(polled.IsOk()) << polled.GetError().Message();
            received = polled.Unwrap();
            if (received.empty())
                std::this_thread::yield();
        }
        ASSERT_EQ(received.size(), bandBytes);
        EXPECT_EQ(received.back(), std::byte{0x29});
    }
    const auto overLimit = reader->TryRead(files.back(), {0, 0, 256});
    ASSERT_TRUE(overLimit.IsOk());
    EXPECT_FALSE(overLimit.Unwrap());
    reader->ReleaseBand(files.front());
    const auto admitted = reader->TryRead(files.back(), {0, 0, 256});
    ASSERT_TRUE(admitted.IsOk() && admitted.Unwrap());
    reader->Stop();
    EXPECT_EQ(jobs.SlotCount(), jobs.FreeSlotCount());
    EXPECT_EQ(jobs.FailedSlotCount(), 0U);
    EXPECT_TRUE(jobs.IsInitialized());
    EXPECT_TRUE(jobs.Shutdown().IsOk());
}

TEST(MaterialTextureReader, CanceledGenerationCannotCompleteTheReplacementRequest) {
    auto temp = tests::TempDir::Create("material_texture_generation");
    ASSERT_TRUE(temp.IsOk());
    const auto previous = temp.Unwrap().Path() / "previous.ducttex";
    const auto replacement = temp.Unwrap().Path() / "replacement.ducttex";
    const auto write = [](const auto& path, std::byte value) {
        const auto bytes = resource::WriteTextureToBytes(resource::TextureResource(
            1, 1, resource::TextureFormat::R8G8B8A8_UNorm, std::vector<std::byte>(4, value)));
        if (bytes.IsErr())
            return false;
        std::ofstream out(path, std::ios::binary);
        out.write(reinterpret_cast<const char*>(bytes.Unwrap().data()),
                  static_cast<std::streamsize>(bytes.Unwrap().size()));
        return out.good();
    };
    ASSERT_TRUE(write(previous, std::byte{0x31}));
    ASSERT_TRUE(write(replacement, std::byte{0x76}));
    jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize({.workerCount = 2}).IsOk());
    auto reader = app::MakeMaterialTextureReader(jobs);
    const auto old = reader->TryOpen({1, 1}, previous);
    ASSERT_TRUE(old.IsOk() && old.Unwrap());
    reader->Close(*old.Unwrap());
    const auto fresh = reader->TryOpen({1, 2}, replacement);
    ASSERT_TRUE(fresh.IsOk() && fresh.Unwrap());
    EXPECT_NE(*old.Unwrap(), *fresh.Unwrap());
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    const auto ready = [&] {
        while (std::chrono::steady_clock::now() < deadline) {
            const auto result = reader->PollLayout(*fresh.Unwrap());
            if (result.IsErr())
                return false;
            if (result.Unwrap())
                return true;
            std::this_thread::yield();
        }
        return false;
    };
    ASSERT_TRUE(ready());
    const auto submitted = reader->TryRead(*fresh.Unwrap(), {0, 0, 1});
    ASSERT_TRUE(submitted.IsOk() && submitted.Unwrap());
    std::span<const std::byte> received;
    while (received.empty() && std::chrono::steady_clock::now() < deadline) {
        const auto result = reader->PollBand(*fresh.Unwrap());
        ASSERT_TRUE(result.IsOk());
        received = result.Unwrap();
        if (received.empty())
            std::this_thread::yield();
    }
    ASSERT_EQ(received.size(), 4U);
    EXPECT_EQ(received.front(), std::byte{0x76});
    reader->Stop();
    EXPECT_EQ(jobs.SlotCount(), jobs.FreeSlotCount());
}

} // namespace
