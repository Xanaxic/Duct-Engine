#include "pipeline_cache_file.h"

#include "application.h"

#include "engine/core/error/result_macros.h"
#include "engine/core/io/atomic_file.h"
#include "engine/core/log/log.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/shader_system/pipeline_cache.h"

#include <cstdlib>
#include <fstream>
#include <memory>

namespace duct::app {
namespace {

constexpr log::Category kLogCategory{"PipelineCache"};
constexpr std::size_t kHeaderBytes = 168;
constexpr std::size_t kChecksumOffset = 136;
constexpr std::uint32_t kKeyWidth = 32;
constexpr std::uint16_t kFileVersion = 1;
constexpr std::string_view kMagic{"DUCTPSO\0", 8};
using Header = std::array<std::byte, kHeaderBytes>;
static_assert(sizeof(rhi::PipelineRecipeSignature) == kKeyWidth);

template <typename T> void Put(Header& header, std::size_t offset, T value) {
    for (std::size_t i = 0; i < sizeof(T); ++i)
        header[offset + i] = static_cast<std::byte>(static_cast<std::uint64_t>(value) >> (8 * i));
}

template <typename T> auto Get(const Header& header, std::size_t offset) -> T {
    std::uint64_t value = 0;
    for (std::size_t i = 0; i < sizeof(T); ++i)
        value |= std::to_integer<std::uint64_t>(header[offset + i]) << (8 * i);
    return static_cast<T>(value);
}

template <std::size_t Size>
auto Bytes(const Header& header, std::size_t offset) -> std::array<std::byte, Size> {
    std::array<std::byte, Size> bytes;
    std::copy_n(header.begin() + offset, Size, bytes.begin());
    return bytes;
}

auto BackendId(rhi::Backend backend) -> std::uint32_t {
    return backend == rhi::Backend::Vulkan ? 1U : 2U;
}

auto Checksum(const Header& header, const rhi::PipelineCacheSeed& seed) -> core::Sha256Digest {
    core::Sha256Hasher hash;
    hash.Update(std::span{header}.first(kChecksumOffset));
    hash.Update(std::as_bytes(std::span{seed.directory}));
    hash.Update(seed.nativeBlob);
    return hash.Digest();
}

auto MakeHeader(const PipelineCacheFile& file, const rhi::PipelineCacheSeed& seed) -> Header {
    Header header{};
    std::ranges::copy(std::as_bytes(std::span{kMagic}), header.begin());
    Put(header, 8, kFileVersion);
    Put(header, 10, static_cast<std::uint16_t>(kHeaderBytes));
    Put(header, 12, rhi::kPipelineCacheAbi);
    Put(header, 16, rhi::kPipelineKeySchema);
    Put(header, 20, BackendId(file.identity.backend));
    Put(header, 24, file.identity.vendorId);
    Put(header, 28, file.identity.deviceId);
    Put(header, 32, file.identity.driverVersion);
    std::ranges::copy(file.identity.cacheUuid, header.begin() + 40);
    std::ranges::copy(file.manifest.bytes, header.begin() + 56);
    std::ranges::copy(file.identity.backendProfileDigest.bytes, header.begin() + 88);
    Put(header, 120, static_cast<std::uint32_t>(seed.directory.size()));
    Put(header, 124, kKeyWidth);
    Put(header, 128, static_cast<std::uint64_t>(seed.nativeBlob.size()));
    std::ranges::copy(Checksum(header, seed).bytes, header.begin() + kChecksumOffset);
    return header;
}

auto ValidateHeader(const Header& header, const PipelineCacheFile& file) -> std::string {
    if (!std::ranges::equal(std::as_bytes(std::span{kMagic}), Bytes<8>(header, 0)))
        return "magic mismatch";
    if (Get<std::uint16_t>(header, 8) != kFileVersion)
        return "file format version mismatch";
    if (Get<std::uint16_t>(header, 10) != kHeaderBytes)
        return "header size mismatch";
    if (Get<std::uint32_t>(header, 20) != BackendId(file.identity.backend))
        return "backend mismatch";
    const rhi::PipelineCacheIdentity stored{.backend = file.identity.backend,
                                            .vendorId = Get<std::uint32_t>(header, 24),
                                            .deviceId = Get<std::uint32_t>(header, 28),
                                            .driverVersion = Get<std::uint64_t>(header, 32),
                                            .cacheUuid = Bytes<16>(header, 40),
                                            .backendProfileDigest = {Bytes<32>(header, 88)}};
    if (stored.backend == rhi::Backend::D3D12 && stored.cacheUuid != decltype(stored.cacheUuid){})
        return "D3D12 cache UUID must be zero";
    const auto compatibility = shader::CheckPipelineCacheCompatibility(
        {.schema = Get<std::uint32_t>(header, 16),
         .abi = Get<std::uint32_t>(header, 12),
         .device = stored,
         .manifest = {Bytes<32>(header, 56)}},
        {.device = file.identity, .manifest = file.manifest});
    if (!compatibility.fileCompatible)
        return compatibility.diagnostics.front();
    return {};
}

#ifdef _WIN32
auto EnvPath(const wchar_t* name) -> std::filesystem::path {
    wchar_t* raw = nullptr;
    std::size_t length = 0;
    if (_wdupenv_s(&raw, &length, name) != 0 || raw == nullptr)
        return {};
    const std::unique_ptr<wchar_t, decltype(&std::free)> value(raw, std::free);
    return std::filesystem::path(value.get());
}
#else
auto EnvPath(const char* name) -> std::filesystem::path {
    const char* value = std::getenv(name);
    return value == nullptr ? std::filesystem::path{} : std::filesystem::path(value);
}
#endif

auto UserCacheRoot() -> std::filesystem::path {
#ifdef _WIN32
    const auto local = EnvPath(L"LOCALAPPDATA");
    return local.is_absolute() ? local / "DuctEngine" / "PipelineCache" : std::filesystem::path{};
#else
    const auto xdg = EnvPath("XDG_CACHE_HOME");
    if (xdg.is_absolute())
        return xdg / "duct-engine" / "pipeline-cache";
    const auto home = EnvPath("HOME");
    return home.is_absolute() ? home / ".cache/duct-engine/pipeline-cache"
                              : std::filesystem::path{};
#endif
}

auto ResolveCachePath(const PipelineDiskCacheDesc& desc, const rhi::PipelineCacheIdentity& identity)
    -> std::filesystem::path {
    if (desc.mode == PipelineDiskCacheMode::Directory)
        return desc.directory.is_absolute() ? desc.directory / "pipelines.bin"
                                            : std::filesystem::path{};
    const auto root = UserCacheRoot();
    if (root.empty())
        return {};
    const auto product = desc.product == PipelineDiskCacheProduct::Editor ? "Editor"
                         : desc.product == PipelineDiskCacheProduct::ProjectManager
                             ? "ProjectManager"
                             : "Runtime";
    const auto backend = identity.backend == rhi::Backend::Vulkan ? "vulkan" : "d3d12";
    return root / product / backend /
           (std::to_string(identity.vendorId) + "-" + std::to_string(identity.deviceId)) /
           "pipelines.bin";
}

auto HashShaderManifest(const std::filesystem::path& path) -> std::optional<core::Sha256Digest> {
    std::ifstream input(path, std::ios::binary);
    if (!input)
        return std::nullopt;
    core::Sha256Hasher hash;
    std::array<char, 16 * 1024> buffer;
    while (input.read(buffer.data(), buffer.size()) || input.gcount() != 0)
        hash.Update(
            std::as_bytes(std::span{buffer}.first(static_cast<std::size_t>(input.gcount()))));
    if (input.bad() || !input.eof())
        return std::nullopt;
    return hash.Digest();
}

} // namespace

auto ReadPipelineCacheFile(const PipelineCacheFile& file)
    -> Result<std::optional<rhi::PipelineCacheSeed>> {
    using ReadResult = Result<std::optional<rhi::PipelineCacheSeed>>;
    std::ifstream input(file.path, std::ios::binary | std::ios::ate);
    if (!input) {
        std::error_code ec;
        if (!std::filesystem::exists(file.path, ec) && !ec)
            return ReadResult::Ok(std::nullopt);
        return ReadResult::Err(ErrorCode::InvalidPath, "cannot open pipeline cache file",
                               ErrorSubsystem::Application);
    }
    const auto length = input.tellg();
    const auto invalid = [](std::string_view reason) {
        return ReadResult::Err(ErrorCode::FileCorrupted, std::string(reason),
                               ErrorSubsystem::Application);
    };
    Header header;
    if (length < static_cast<std::streamoff>(header.size()) || !input.seekg(0) ||
        !input.read(reinterpret_cast<char*>(header.data()), header.size()))
        return invalid("truncated pipeline cache header");
    if (const auto reason = ValidateHeader(header, file); !reason.empty())
        return invalid(reason);
    const auto count = Get<std::uint32_t>(header, 120);
    const auto width = Get<std::uint32_t>(header, 124);
    const auto blobBytes = Get<std::uint64_t>(header, 128);
    if (count > rhi::kPipelineCacheKeyLimit || width != kKeyWidth || blobBytes == 0 ||
        blobBytes > rhi::kPipelineCacheBlobLimit)
        return invalid("invalid or oversized pipeline cache directory or payload");
    // Multiplication and addition are bounded by the checks above before any payload allocation.
    const auto directoryBytes = std::uint64_t{count} * kKeyWidth;
    if (directoryBytes + blobBytes + kHeaderBytes != static_cast<std::uint64_t>(length))
        return invalid("pipeline cache length mismatch");
    rhi::PipelineCacheSeed seed;
    seed.directory.resize(count);
    seed.nativeBlob.resize(static_cast<std::size_t>(blobBytes));
    if ((count != 0 && !input.read(reinterpret_cast<char*>(seed.directory.data()),
                                   static_cast<std::streamsize>(directoryBytes))) ||
        !input.read(reinterpret_cast<char*>(seed.nativeBlob.data()),
                    static_cast<std::streamsize>(blobBytes)))
        return invalid("truncated pipeline cache payload");
    if (Checksum(header, seed).bytes != Bytes<32>(header, kChecksumOffset))
        return invalid("pipeline cache checksum mismatch");
    if (!rhi::IsPipelineCacheDirectoryOrdered(seed.directory))
        return invalid("pipeline cache directory must be strictly ascending");
    return ReadResult::Ok(std::move(seed));
}

auto WritePipelineCacheFile(const PipelineCacheFile& file, const rhi::PipelineCacheSeed& seed)
    -> Result<void> {
    if (seed.directory.size() > rhi::kPipelineCacheKeyLimit ||
        !rhi::IsPipelineCacheDirectoryOrdered(seed.directory) || seed.nativeBlob.empty() ||
        seed.nativeBlob.size() > rhi::kPipelineCacheBlobLimit)
        return Result<void>::Err(ErrorCode::InvalidData, "invalid pipeline cache export",
                                 ErrorSubsystem::Application);
    std::error_code ec;
    std::filesystem::create_directories(file.path.parent_path(), ec);
    if (ec)
        return Result<void>::Err(ErrorCode::InvalidPath, ec.message(), ErrorSubsystem::Application);
    const auto header = MakeHeader(file, seed);
    const std::array chunks{std::span<const std::byte>{header},
                            std::as_bytes(std::span{seed.directory}),
                            std::span<const std::byte>{seed.nativeBlob}};
    std::size_t chunk = 0, offset = 0;
    return io::WriteBinaryStreamAtomic(
        file.path,
        [&](std::span<std::byte> output) -> Result<std::size_t> {
            while (chunk < chunks.size() && offset == chunks[chunk].size()) {
                ++chunk;
                offset = 0;
            }
            if (chunk == chunks.size())
                return Result<std::size_t>::Ok(0);
            const auto bytes = chunks[chunk].subspan(offset).first(
                std::min(chunks[chunk].size() - offset, output.size()));
            std::ranges::copy(bytes, output.begin());
            offset += bytes.size();
            return Result<std::size_t>::Ok(bytes.size());
        },
        "Pipeline cache");
}

auto StartPipelineDiskCache(rhi::Device& device, const PipelineDiskCacheDesc& desc,
                            const std::filesystem::path& shaderDirectory)
    -> Result<std::optional<PipelineCacheFile>> {
    using StartResult = Result<std::optional<PipelineCacheFile>>;
    if (desc.mode == PipelineDiskCacheMode::Disabled)
        return StartResult::Ok(std::nullopt);
    DUCT_TRY_ASSIGN(auto identity, device.QueryPipelineCacheIdentity());
    if (!identity.persistent) {
        DUCT_LOG_INFO(kLogCategory, "disabled: %s", identity.unavailableReason.c_str());
        return StartResult::Ok(std::nullopt);
    }
    auto path = ResolveCachePath(desc, identity);
    if (path.empty()) {
        DUCT_LOG_WARN(kLogCategory, "disabled: pipeline cache requires an absolute directory");
        return StartResult::Ok(std::nullopt);
    }
    const auto manifest = HashShaderManifest(shaderDirectory / "shader_packages.ductshader");
    if (!manifest) {
        DUCT_LOG_WARN(kLogCategory, "disabled: cannot read shader package manifest digest");
        return StartResult::Ok(std::nullopt);
    }
    PipelineCacheFile file{std::move(path), std::move(identity), *manifest};
    auto loaded = ReadPipelineCacheFile(file);
    rhi::PipelineCacheSeed seed;
    if (loaded.IsErr()) {
        DUCT_LOG_WARN(kLogCategory, "discardReason: %s",
                      std::string(loaded.GetError().Message()).c_str());
    } else if (auto& value = loaded.Unwrap(); value) {
        seed = std::move(*value);
    }
    DUCT_TRY_ASSIGN(auto initialized, device.InitializePipelineCache(std::move(seed)));
    DUCT_LOG_INFO(
        kLogCategory, "available=%d nativeSeedAccepted=%d seedBytes=%llu discardReason=%s",
        initialized.available, initialized.nativeSeedAccepted,
        static_cast<unsigned long long>(initialized.seedBytes), initialized.discardReason.c_str());
    return initialized.available ? StartResult::Ok(std::move(file)) : StartResult::Ok(std::nullopt);
}

void FinishPipelineDiskCache(rhi::Device& device, const PipelineCacheFile& file) {
    auto exported = device.ExportPipelineCacheData();
    if (exported.IsErr()) {
        DUCT_LOG_WARN(kLogCategory, "writeStatus=export-failed: %s",
                      std::string(exported.GetError().Message()).c_str());
        return;
    }
    if (exported.Unwrap().data.nativeBlob.empty()) {
        DUCT_LOG_INFO(kLogCategory, "writeStatus=unchanged-or-unavailable");
        return;
    }
    const auto written = WritePipelineCacheFile(file, exported.Unwrap().data);
    if (written.IsErr()) {
        DUCT_LOG_WARN(kLogCategory, "writeStatus=write-failed: %s",
                      std::string(written.GetError().Message()).c_str());
        return;
    }
    DUCT_LOG_INFO(kLogCategory, "writeStatus=published");
}

} // namespace duct::app
