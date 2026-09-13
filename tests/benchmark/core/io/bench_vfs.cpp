#include "engine/core/io/vfs.h"

#include "../../math/bench_utils.h"

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <string>
#include <vector>

static const bool kFlushEnvRegistered = [] {
    duct::bench::RegisterBenchmarkFlush();
    return true;
}();

namespace {

class TempDir {
  public:
    explicit TempDir(const char* name) : path_(std::filesystem::temp_directory_path() / name) {
        std::error_code ec;
        std::filesystem::remove_all(path_, ec);
        std::filesystem::create_directories(path_);
    }

    ~TempDir() {
        std::error_code ec;
        std::filesystem::remove_all(path_, ec);
    }

    [[nodiscard]] auto Path() const -> const std::filesystem::path& { return path_; }

  private:
    std::filesystem::path path_;
};

void WriteText(const std::filesystem::path& path, const std::string& content) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream stream(path, std::ios::out | std::ios::binary);
    stream << content;
}

[[nodiscard]] auto CreateMountedRoots(std::vector<TempDir>& roots, int count) -> duct::io::VFS {
    duct::io::VFS vfs;
    roots.reserve(static_cast<std::size_t>(count));
    for (int i = 0; i < count; ++i) {
        roots.emplace_back(
            ("duct_bench_vfs_root_" + std::to_string(count) + "_" + std::to_string(i)).c_str());
        auto mount = vfs.Mount({"/assets", roots.back().Path(), count - i});
        EXPECT_TRUE(mount.IsOk()) << mount.GetError().Message();
    }
    return vfs;
}

} // namespace

TEST(CoreIoVfsBenchmark, RecordsTiming) {
    constexpr int kResolveIterations = 2'000;
    constexpr int kReadIterations = 200;
    constexpr int kMissingIterations = 500;
    constexpr std::size_t kBatches = 7;

    bool benchmarkFailed = false;
    const char* failureMessage = nullptr;

    {
        std::vector<TempDir> roots;
        duct::io::VFS vfs = CreateMountedRoots(roots, 1);
        WriteText(roots.front().Path() / "small.txt", "small payload");

        const auto summary =
            duct::bench::Measure<kBatches>(kResolveIterations, [&](int iterations) {
                double checksum = 0.0;
                for (int i = 0; i < iterations; ++i) {
                    auto resolved = vfs.Resolve("/assets/small.txt");
                    if (resolved.IsErr()) {
                        benchmarkFailed = true;
                        failureMessage = "single-mount resolve failed";
                        break;
                    }
                    checksum += static_cast<double>(resolved.Unwrap().string().size());
                }
                return checksum;
            });
        ASSERT_FALSE(benchmarkFailed) << failureMessage;
        duct::bench::PrintResult("vfs resolve 1", summary);
        duct::bench::Record("resolve one mount", "core-io-vfs", summary, kResolveIterations);
    }

    {
        std::vector<TempDir> roots;
        duct::io::VFS vfs = CreateMountedRoots(roots, 8);
        WriteText(roots.front().Path() / "small.txt", "small payload");

        const auto summary =
            duct::bench::Measure<kBatches>(kResolveIterations, [&](int iterations) {
                double checksum = 0.0;
                for (int i = 0; i < iterations; ++i) {
                    auto resolved = vfs.Resolve("/assets/small.txt");
                    if (resolved.IsErr()) {
                        benchmarkFailed = true;
                        failureMessage = "eight-mount resolve failed";
                        break;
                    }
                    checksum += static_cast<double>(resolved.Unwrap().string().size());
                }
                return checksum;
            });
        ASSERT_FALSE(benchmarkFailed) << failureMessage;
        duct::bench::PrintResult("vfs resolve 8", summary);
        duct::bench::Record("resolve eight mounts", "core-io-vfs", summary, kResolveIterations);
    }

    {
        std::vector<TempDir> roots;
        duct::io::VFS vfs = CreateMountedRoots(roots, 32);
        WriteText(roots.front().Path() / "small.txt", "small payload");

        const auto summary =
            duct::bench::Measure<kBatches>(kResolveIterations, [&](int iterations) {
                double checksum = 0.0;
                for (int i = 0; i < iterations; ++i) {
                    auto resolved = vfs.Resolve("/assets/small.txt");
                    if (resolved.IsErr()) {
                        benchmarkFailed = true;
                        failureMessage = "thirty-two-mount resolve failed";
                        break;
                    }
                    checksum += static_cast<double>(resolved.Unwrap().string().size());
                }
                return checksum;
            });
        ASSERT_FALSE(benchmarkFailed) << failureMessage;
        duct::bench::PrintResult("vfs resolve 32", summary);
        duct::bench::Record("resolve thirty-two mounts", "core-io-vfs", summary,
                            kResolveIterations);
    }

    {
        std::vector<TempDir> roots;
        duct::io::VFS vfs = CreateMountedRoots(roots, 32);

        const auto summary =
            duct::bench::Measure<kBatches>(kMissingIterations, [&](int iterations) {
                double checksum = 0.0;
                for (int i = 0; i < iterations; ++i) {
                    auto missing = vfs.ReadText("/assets/missing.txt");
                    if (missing.IsOk()) {
                        benchmarkFailed = true;
                        failureMessage = "missing read unexpectedly succeeded";
                        break;
                    }
                    checksum +=
                        missing.GetError().Code() == duct::ErrorCode::FileNotFound ? 1.0 : 10.0;
                }
                return checksum;
            });
        ASSERT_FALSE(benchmarkFailed) << failureMessage;
        duct::bench::PrintResult("vfs missing 32", summary);
        duct::bench::Record("not-found fallback thirty-two mounts", "core-io-vfs", summary,
                            kMissingIterations);
    }

    {
        std::vector<TempDir> roots;
        duct::io::VFS vfs = CreateMountedRoots(roots, 1);
        WriteText(roots.front().Path() / "small.txt", "small payload");

        const auto summary = duct::bench::Measure<kBatches>(kReadIterations, [&](int iterations) {
            double checksum = 0.0;
            for (int i = 0; i < iterations; ++i) {
                auto content = vfs.ReadText("/assets/small.txt");
                if (content.IsErr()) {
                    benchmarkFailed = true;
                    failureMessage = "small read failed";
                    break;
                }
                checksum += static_cast<double>(content.Unwrap().size());
            }
            return checksum;
        });
        ASSERT_FALSE(benchmarkFailed) << failureMessage;
        duct::bench::PrintResult("vfs read small", summary);
        duct::bench::Record("read small text", "core-io-vfs", summary, kReadIterations);
    }
}
