#pragma once

#include "engine/core/error/result.h"
#include "engine/core/math/simd.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <mutex>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

// CPU brand + family detection — cpuid available on x86 MSVC and GCC/Clang
#if defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
#include <intrin.h>
#define DUCT_BENCH_CPUID_MSVC 1
#elif (defined(__GNUC__) || defined(__clang__)) && (defined(__x86_64__) || defined(__i386__))
#include <cpuid.h>
#define DUCT_BENCH_CPUID_GNU 1
#endif

// For argv[0] capture fallback (when DUCT_BENCH_TARGET is not set via CTest ENVIRONMENT).
#if defined(_MSC_VER)
#include <stdlib.h> // __argv
#elif defined(__linux__)
#include <unistd.h>
#endif

namespace duct::bench {

// ---------------------------------------------------------------------------
// Existing measurement primitives (unchanged — measurement algorithm frozen)
// ---------------------------------------------------------------------------

struct BenchmarkSummary {
    double bestNsPerOp = 0.0;
    double medianNsPerOp = 0.0;
    double worstNsPerOp = 0.0;
    double checksum = 0.0;
    // Added per §4.1b option (a): single source of truth for batchCount/warmupIterations.
    // Filled by Measure<BatchCount>; callers read from here — no formula duplication.
    int batchCount = 0;
    int warmupIterations = 0;
};

inline void Consume(double value) {
    static volatile double sink = 0.0;
    sink += value;
    std::atomic_signal_fence(std::memory_order_seq_cst);
}

template <size_t BatchCount, typename Fn>
[[nodiscard]] BenchmarkSummary Measure(int iterations, Fn&& batchFn) {
    static_assert(BatchCount > 0);

    const int warmupIterations = iterations > 10 ? iterations / 10 : 1;
    Consume(batchFn(warmupIterations));

    std::array<double, BatchCount> samples{};
    double checksum = 0.0;

    for (size_t batch = 0; batch < BatchCount; ++batch) {
        std::atomic_signal_fence(std::memory_order_seq_cst);
        const auto start = std::chrono::steady_clock::now();
        const double batchChecksum = batchFn(iterations);
        const auto end = std::chrono::steady_clock::now();
        std::atomic_signal_fence(std::memory_order_seq_cst);

        samples[batch] = static_cast<double>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(end - start).count());
        checksum += batchChecksum;
        Consume(batchChecksum);
    }

    std::sort(samples.begin(), samples.end());
    return {
        samples.front() / static_cast<double>(iterations),
        samples[BatchCount / 2] / static_cast<double>(iterations),
        samples.back() / static_cast<double>(iterations),
        checksum,
        static_cast<int>(BatchCount),
        warmupIterations,
    };
}

inline void PrintResult(const char* label, const BenchmarkSummary& summary) {
    const double opsPerSecond = summary.medianNsPerOp > 0.0 ? 1.0e9 / summary.medianNsPerOp : 0.0;
    std::printf(
        "%-16s median %8.2f ns/op  %10.0f ops/sec  best %8.2f  worst %8.2f  checksum=%0.6f\n",
        label, summary.medianNsPerOp, opsPerSecond, summary.bestNsPerOp, summary.worstNsPerOp,
        summary.checksum);
}

// ---------------------------------------------------------------------------
// §4.1  BenchmarkCase — per-case structured result
// ---------------------------------------------------------------------------

struct BenchmarkCase {
    std::string name;
    std::string group;
    double bestNsPerOp = 0.0;
    double medianNsPerOp = 0.0;
    double worstNsPerOp = 0.0;
    double opsPerSec = 0.0; // median > 0 ? 1e9/median : 0 (same as PrintResult)
    long long iterations = 0;
    int batchCount = 0;
    int warmupIterations = 0;
    double checksum = 0.0;
};

// ---------------------------------------------------------------------------
// CPU environment helpers (§4.3)
// ---------------------------------------------------------------------------

namespace detail {

// Escape JSON string minimal set: backslash, double-quote, control chars < 0x20.
inline std::string JsonEscape(std::string_view s) {
    std::string out;
    out.reserve(s.size() + 4);
    for (unsigned char c : s) {
        if (c == '"') {
            out += "\\\"";
        } else if (c == '\\') {
            out += "\\\\";
        } else if (c < 0x20) {
            char buf[8];
            std::snprintf(buf, sizeof(buf), "\\u%04x", c);
            out += buf;
        } else {
            out += static_cast<char>(c);
        }
    }
    return out;
}

// CPU brand string via cpuid leaves 0x80000002–0x80000004.
// Returns empty string if cpuid is unavailable on this platform/toolchain.
inline std::string GetCpuBrand() {
#if defined(DUCT_BENCH_CPUID_MSVC)
    char brand[49] = {};
    int regs[4] = {};
    for (int leaf = 0; leaf < 3; ++leaf) {
        __cpuid(regs, 0x80000002 + leaf);
        std::memcpy(brand + leaf * 16, regs, 16);
    }
    brand[48] = '\0';
    // Trim leading and trailing spaces
    const char* start = brand;
    while (*start == ' ') {
        ++start;
    }
    std::string result(start);
    while (!result.empty() && result.back() == ' ') {
        result.pop_back();
    }
    return result;
#elif defined(DUCT_BENCH_CPUID_GNU)
    char brand[49] = {};
    unsigned int regs[4] = {};
    for (int leaf = 0; leaf < 3; ++leaf) {
        __get_cpuid(static_cast<unsigned int>(0x80000002 + leaf), &regs[0], &regs[1], &regs[2],
                    &regs[3]);
        std::memcpy(brand + leaf * 16, regs, 16);
    }
    brand[48] = '\0';
    const char* start = brand;
    while (*start == ' ') {
        ++start;
    }
    std::string result(start);
    while (!result.empty() && result.back() == ' ') {
        result.pop_back();
    }
    return result;
#else
    return "";
#endif
}

// Coarse stable CPU family id from brand string.
// Rules (stable — changing them breaks A2 baseline filenames):
//   - brand contains "Ryzen" or "EPYC" → try to identify Zen generation via model family
//   - brand contains "Core" or "Xeon"  → try to identify Intel generation
//   - Fallback: "<arch>-generic" (not "unknown") — deterministic and comparable
//
// cpuid EAX leaf 1: family/model extraction for x86.
inline std::string GetCpuFamily(const std::string& brand) {
#if defined(DUCT_BENCH_CPUID_MSVC) || defined(DUCT_BENCH_CPUID_GNU)
    // Read family/model from cpuid leaf 1
#if defined(DUCT_BENCH_CPUID_MSVC)
    int eax1[4] = {};
    __cpuid(eax1, 1);
    unsigned int eax = static_cast<unsigned int>(eax1[0]);
#else
    unsigned int eax = 0, ebx = 0, ecx = 0, edx = 0;
    __get_cpuid(1, &eax, &ebx, &ecx, &edx);
#endif
    unsigned int baseFamily = (eax >> 8) & 0xF;
    unsigned int extFamily = (eax >> 20) & 0xFF;
    unsigned int baseModel = (eax >> 4) & 0xF;
    unsigned int extModel = (eax >> 16) & 0xF;
    unsigned int family = (baseFamily == 0xF) ? (baseFamily + extFamily) : baseFamily;
    unsigned int model =
        (baseFamily == 0xF || baseFamily == 0x6) ? ((extModel << 4) | baseModel) : baseModel;

    // AMD families: 0x17 = Zen/Zen+/Zen2, 0x19 = Zen3/Zen4, 0x1A = Zen5
    if (brand.find("AMD") != std::string::npos || brand.find("Ryzen") != std::string::npos ||
        brand.find("EPYC") != std::string::npos ||
        brand.find("Threadripper") != std::string::npos) {
        if (family == 0x1A) {
            return "amd-zen5";
        }
        if (family == 0x19) {
            // Zen4: models 0x10-0x1F and 0x60-0x7F; Zen3: models 0x00-0x0F and 0x20-0x5F
            if ((model >= 0x10 && model <= 0x1F) || (model >= 0x60 && model <= 0x7F)) {
                return "amd-zen4";
            }
            return "amd-zen3";
        }
        if (family == 0x17) {
            if (model >= 0x30) {
                return "amd-zen2";
            }
            if (model >= 0x10) {
                return "amd-zen+";
            }
            return "amd-zen1";
        }
        return "amd-x86-64-generic";
    }

    // Intel families: 0x06 covers all modern Intel
    if (brand.find("Intel") != std::string::npos || brand.find("Core") != std::string::npos ||
        brand.find("Xeon") != std::string::npos || brand.find("Celeron") != std::string::npos ||
        brand.find("Pentium") != std::string::npos) {
        if (family == 0x06) {
            // Raptor Lake: 0xB7, 0xBA, 0xBF; Alder Lake: 0x97, 0x9A; Rocket Lake: 0xA7
            // Comet Lake: 0xA5; Ice Lake: 0x7E; Tiger Lake: 0x8C, 0x8D; Skylake+: 0x55, 0x5E, 0x8E,
            // 0x9E
            if (model == 0xB7 || model == 0xBA || model == 0xBF || model == 0xB6) {
                return "intel-raptorlake";
            }
            if (model == 0x97 || model == 0x9A) {
                return "intel-alderlake";
            }
            if (model == 0xA7) {
                return "intel-rocketlake";
            }
            if (model == 0xA5 || model == 0xA6) {
                return "intel-cometlake";
            }
            if (model == 0x8C || model == 0x8D) {
                return "intel-tigerlake";
            }
            if (model == 0x7E) {
                return "intel-icelake";
            }
            if (model == 0x55) {
                return "intel-skylake-server";
            }
            if (model == 0x5E || model == 0x9E || model == 0x8E) {
                return "intel-skylake";
            }
            return "intel-x86-64-generic";
        }
        return "intel-x86-64-generic";
    }

    (void)model; // suppress warning if neither branch fires
#endif

#if defined(_M_X64) || defined(__x86_64__)
    return "x86-64-generic";
#elif defined(_M_ARM64) || defined(__aarch64__)
    return "arm64-generic";
#else
    return "x86-64-generic";
#endif
}

inline std::string GetOsString() {
#if defined(DUCT_PLATFORM_WINDOWS)
    return "windows";
#elif defined(DUCT_PLATFORM_LINUX)
    return "linux";
#else
    return "unknown";
#endif
}

inline std::string GetArchString() {
#if defined(_M_X64) || defined(__x86_64__)
    return "x64";
#elif defined(_M_ARM64) || defined(__aarch64__)
    return "arm64";
#else
    return "unknown";
#endif
}

inline std::string GetCompilerString() {
#if defined(__clang__)
    return "clang";
#elif defined(_MSC_VER)
    return "msvc";
#elif defined(__GNUC__)
    return "gcc";
#else
    return "unknown";
#endif
}

inline std::string GetCompilerVersionMacro() {
#if defined(__clang__)
    return std::to_string(__clang_major__) + "." + std::to_string(__clang_minor__);
#elif defined(_MSC_VER)
    return std::to_string(_MSC_VER);
#elif defined(__GNUC__)
    return std::to_string(__GNUC__) + "." + std::to_string(__GNUC_MINOR__);
#else
    return "unknown";
#endif
}

inline std::string GetBuildConfig() {
#if defined(DUCT_DEBUG)
    return "Debug";
#elif defined(DUCT_DEVELOPMENT)
    return "RelWithDebInfo";
#elif defined(DUCT_RELEASE)
    return "Release";
#else
    return "unknown";
#endif
}

// ISO 8601 UTC timestamp, or empty string on failure (§4.3: "omit if unavailable, no fake time")
inline std::string GetUtcTimestamp() {
    try {
        const auto now = std::chrono::system_clock::now();
        const auto t = std::chrono::system_clock::to_time_t(now);
        struct tm tmBuf{};
#if defined(_MSC_VER)
        if (gmtime_s(&tmBuf, &t) != 0) {
            return "";
        }
#else
        if (!gmtime_r(&t, &tmBuf)) {
            return "";
        }
#endif
        char buf[32];
        std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", &tmBuf);
        return buf;
    } catch (...) {
        return "";
    }
}

// Safe cross-platform wrapper for std::getenv.
// MSVC marks getenv deprecated (C4996) in favour of _dupenv_s; suppress locally.
inline const char* SafeGetenv(const char* name) noexcept {
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4996)
#endif
    return std::getenv(name);
#if defined(_MSC_VER)
#pragma warning(pop)
#endif
}

// Best-effort process basename for argv[0] fallback.
// Returns empty string if unavailable (caller must treat that as an error).
inline std::string GetProcessBasename() {
#if defined(_MSC_VER)
    // __argv is the CRT argv array; __argv[0] is the executable path.
    if (__argv && __argv[0] && __argv[0][0] != '\0') {
        return std::filesystem::path(__argv[0]).stem().string();
    }
#elif defined(__linux__)
    // Read /proc/self/exe symlink for the executable path.
    char buf[4096] = {};
    const ssize_t n = ::readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (n > 0) {
        buf[n] = '\0';
        return std::filesystem::path(buf).stem().string();
    }
#endif
    return "";
}

} // namespace detail

// ---------------------------------------------------------------------------
// §4.2  BenchmarkRecorder — process-level singleton
// ---------------------------------------------------------------------------

class BenchmarkRecorder {
  public:
    static BenchmarkRecorder& Instance() {
        static BenchmarkRecorder sInstance;
        return sInstance;
    }

    void Add(BenchmarkCase c) {
        std::lock_guard<std::mutex> lock(mutex_);
        cases_.push_back(std::move(c));
    }

    // Write all cases to <outputDir>/<target>.json.
    // Returns Err if: outputDir unset, target name unavailable, empty cases, IO failure.
    // Never silently writes an empty or wrong-location file (§2 guardrails 1, 3).
    [[nodiscard]] duct::Result<void> FlushJson() {
        // --- Determine output directory ---
        const char* outputDirEnv = detail::SafeGetenv("DUCT_BENCH_OUTPUT_DIR");
        if (!outputDirEnv || outputDirEnv[0] == '\0') {
            return duct::Result<void>::Err(
                duct::ErrorCode::InvalidPath,
                "DUCT_BENCH_OUTPUT_DIR is not set; cannot write benchmark JSON "
                "(benchmark will be marked FAILED as intended — set the env var via CMake "
                "PROPERTIES ENVIRONMENT)",
                duct::ErrorSubsystem::Core);
        }

        // --- Determine target name ---
        const char* targetEnv = detail::SafeGetenv("DUCT_BENCH_TARGET");
        std::string targetName;
        if (targetEnv && targetEnv[0] != '\0') {
            targetName = targetEnv;
        } else {
            // Fallback: executable basename from argv[0] / /proc/self/exe.
            // Multiple processes writing 'unknown.json' would collide, so this
            // must return a deterministic per-process name or fail (spec §4.2).
            targetName = detail::GetProcessBasename();
            if (targetName.empty()) {
                return duct::Result<void>::Err(
                    duct::ErrorCode::InvalidPath,
                    "DUCT_BENCH_TARGET is not set and process basename could not be determined; "
                    "cannot reliably name the output file (multiple processes writing the same "
                    "filename would collide and silently lose data)",
                    duct::ErrorSubsystem::Core);
            }
        }

        // --- Guard: empty recorder ---
        std::lock_guard<std::mutex> lock(mutex_);
        if (cases_.empty()) {
            return duct::Result<void>::Err(
                duct::ErrorCode::InvalidData,
                "BenchmarkRecorder has no cases; did you forget to call Record()?  "
                "Writing an empty cases[] JSON would silently mislead downstream aggregators.",
                duct::ErrorSubsystem::Core);
        }

        // --- Prepare output path ---
        std::filesystem::path outDir(outputDirEnv);
        std::error_code ec;
        std::filesystem::create_directories(outDir, ec);
        if (ec) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidPath,
                                           "Failed to create benchmark output directory '" +
                                               outDir.string() + "': " + ec.message(),
                                           duct::ErrorSubsystem::Core);
        }

        std::filesystem::path outPath = outDir / (targetName + ".json");

        // --- Collect environment ---
        const std::string cpuBrand = detail::GetCpuBrand();
        const std::string cpuFamily = detail::GetCpuFamily(cpuBrand);
        const std::string simdName =
            duct::math::simd::BackendName(duct::math::simd::DetectBackend());
        const std::string timestamp = detail::GetUtcTimestamp();

        // --- Build JSON via ostringstream ---
        std::ostringstream json;
        json << std::setprecision(9); // sufficient for double round-trip (17 max, 9 typical)
        json << "{\n";
        json << "  \"schemaVersion\": 1,\n";
        json << "  \"target\": \"" << detail::JsonEscape(targetName) << "\",\n";
        if (!timestamp.empty()) {
            json << "  \"generatedAtUtc\": \"" << detail::JsonEscape(timestamp) << "\",\n";
        }
        json << "  \"environment\": {\n";
        json << "    \"os\": \"" << detail::JsonEscape(detail::GetOsString()) << "\",\n";
        json << "    \"arch\": \"" << detail::JsonEscape(detail::GetArchString()) << "\",\n";
        json << "    \"compiler\": \"" << detail::JsonEscape(detail::GetCompilerString())
             << "\",\n";
        json << "    \"compilerVersionMacro\": \""
             << detail::JsonEscape(detail::GetCompilerVersionMacro()) << "\",\n";
        json << "    \"buildConfig\": \"" << detail::JsonEscape(detail::GetBuildConfig())
             << "\",\n";
        json << "    \"simd\": \"" << detail::JsonEscape(simdName) << "\",\n";
        json << "    \"cpuFamily\": \"" << detail::JsonEscape(cpuFamily) << "\",\n";
        json << "    \"cpuBrand\": \"" << detail::JsonEscape(cpuBrand) << "\"\n";
        json << "  },\n";
        json << "  \"cases\": [\n";
        for (std::size_t i = 0; i < cases_.size(); ++i) {
            const auto& c = cases_[i];
            json << "    {\n";
            json << "      \"name\": \"" << detail::JsonEscape(c.name) << "\",\n";
            json << "      \"group\": \"" << detail::JsonEscape(c.group) << "\",\n";
            json << "      \"bestNsPerOp\": " << c.bestNsPerOp << ",\n";
            json << "      \"medianNsPerOp\": " << c.medianNsPerOp << ",\n";
            json << "      \"worstNsPerOp\": " << c.worstNsPerOp << ",\n";
            json << "      \"opsPerSec\": " << c.opsPerSec << ",\n";
            json << "      \"iterations\": " << c.iterations << ",\n";
            json << "      \"batchCount\": " << c.batchCount << ",\n";
            json << "      \"warmupIterations\": " << c.warmupIterations << ",\n";
            json << "      \"checksum\": " << c.checksum << "\n";
            json << "    }";
            if (i + 1 < cases_.size()) {
                json << ",";
            }
            json << "\n";
        }
        json << "  ]\n";
        json << "}\n";

        // --- Write ---
        std::ofstream ofs(outPath);
        if (!ofs) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidPath,
                                           "Failed to open benchmark output file for writing: " +
                                               outPath.string(),
                                           duct::ErrorSubsystem::Core);
        }
        ofs << json.str();
        if (!ofs) {
            return duct::Result<void>::Err(duct::ErrorCode::DiskFull,
                                           "Write failed for benchmark output file: " +
                                               outPath.string(),
                                           duct::ErrorSubsystem::Core);
        }
        return duct::Result<void>::Ok();
    }

  private:
    BenchmarkRecorder() = default;
    std::mutex mutex_;
    std::vector<BenchmarkCase> cases_;
};

// ---------------------------------------------------------------------------
// §4.5  Record() — the one-line helper called from each bench_*.cpp case
// ---------------------------------------------------------------------------

// Record a measured case into the process singleton.
// opsPerSec is computed same as PrintResult (single source: median > 0 ? 1e9/median : 0).
inline void Record(std::string_view name, std::string_view group, const BenchmarkSummary& summary,
                   long long iterations) {
    const double ops = summary.medianNsPerOp > 0.0 ? 1.0e9 / summary.medianNsPerOp : 0.0;
    BenchmarkRecorder::Instance().Add(BenchmarkCase{
        std::string(name),
        std::string(group),
        summary.bestNsPerOp,
        summary.medianNsPerOp,
        summary.worstNsPerOp,
        ops,
        iterations,
        summary.batchCount,
        summary.warmupIterations,
        summary.checksum,
    });
}

// ---------------------------------------------------------------------------
// §4.4  GTest global environment — flush after all tests, fail on error
// ---------------------------------------------------------------------------

class BenchmarkFlushEnvironment : public ::testing::Environment {
  public:
    void TearDown() override {
        auto result = BenchmarkRecorder::Instance().FlushJson();
        if (result.IsErr()) {
            ADD_FAILURE() << "BenchmarkRecorder::FlushJson failed: " << result.GetError().Message();
        }
    }
};

// Register the flush environment.
// Call this once per benchmark process — typically at the top of the single TEST file.
inline void RegisterBenchmarkFlush() {
    ::testing::AddGlobalTestEnvironment(new BenchmarkFlushEnvironment());
}

} // namespace duct::bench
