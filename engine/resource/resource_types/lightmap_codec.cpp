#include "lightmap_codec.h"

#include "engine/core/error/assert.h"
#include "engine/core/error/result_macros.h"
#include "engine/resource/resource_types/resource_binary_io.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <fstream>
#include <limits>
#include <tuple>
#include <utility>

namespace duct::resource {
namespace {

constexpr std::uint32_t kMagic = 0x304D4C44U;
constexpr std::size_t kHeaderBytes = 56;
constexpr std::size_t kSurfaceBytes = 80;
constexpr std::size_t kIdBytes = 16;
constexpr std::size_t kValidationChunk = 256 * 1024;
constexpr auto kU32Max = std::numeric_limits<std::uint32_t>::max();
constexpr auto kU64Max = std::numeric_limits<std::uint64_t>::max();

auto Invalid(std::string message) -> Error {
    return Error(ErrorCode::InvalidData, std::move(message), ErrorSubsystem::Resource);
}

auto ReadFile(std::ifstream& file, std::uint64_t offset, std::span<std::byte> dst) -> Result<void> {
    if (offset > static_cast<std::uint64_t>(std::numeric_limits<std::streamoff>::max()) ||
        dst.size() > static_cast<std::size_t>(std::numeric_limits<std::streamsize>::max()))
        return Result<void>::Err(Invalid("DLM0 file range is not representable"));
    if (!dst.empty() &&
        (!file.seekg(static_cast<std::streamoff>(offset)) ||
         !file.read(reinterpret_cast<char*>(dst.data()), static_cast<std::streamsize>(dst.size()))))
        return Result<void>::Err(ErrorCode::FileCorrupted, "Cannot read the requested DLM0 bytes",
                                 ErrorSubsystem::Resource);
    return Result<void>::Ok();
}

template <typename Id> auto ReadId(const std::byte* data) -> Id {
    return {detail::ReadU64LE(data), detail::ReadU64LE(data + 8)};
}

void WriteId(std::vector<std::byte>& bytes, core::Guid id) {
    detail::WriteU64LE(bytes, id.hi);
    detail::WriteU64LE(bytes, id.lo);
}

constexpr auto IdOrder = [](auto id) {
    const auto guid = id.ToGuid();
    return std::pair{guid.hi, guid.lo};
};

auto CheckMetadata(const LightmapResourceDesc& desc) -> Result<std::uint64_t> {
    DUCT_TRY_ASSIGN(const auto pixelBytes,
                    LightmapPixelBytes(desc.pageWidth, desc.pageHeight, desc.pageCount));
    if (desc.surfaces.empty() || desc.surfaces.size() > kU32Max ||
        desc.dependencies.size() > kU32Max || desc.inputRevision.size() > kU32Max)
        return Result<std::uint64_t>::Err(Invalid("DLM0 provenance or surface count is invalid"));
    std::vector<core::SceneEntityId> ids;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> ranges;
    ids.reserve(desc.surfaces.size());
    ranges.reserve(desc.surfaces.size());
    for (const auto& s : desc.surfaces) {
        const auto count = std::uint64_t{s.tilesX} * s.tilesY;
        const bool tiled = s.tilesX > 1 || s.tilesY > 1;
        if (s.entity.IsNull() || s.mesh.IsNull() || s.artifact.IsNull() ||
            !IsValidLightmapUvScaleBias(s.uvScaleBias) || count == 0 ||
            s.pageIndex >= desc.pageCount || count > desc.pageCount - s.pageIndex ||
            (tiled && (desc.pageWidth <= 2 || desc.pageHeight <= 2)))
            return Result<std::uint64_t>::Err(
                Invalid("Invalid DLM0 surface " + core::FormatGuid(s.entity.ToGuid())));
        ids.push_back(s.entity);
        ranges.emplace_back(s.pageIndex, s.pageIndex + count);
    }
    std::ranges::sort(ids, {}, IdOrder);
    if (std::ranges::adjacent_find(ids) != ids.end())
        return Result<std::uint64_t>::Err(Invalid("Duplicate DLM0 surface entity"));
    std::ranges::sort(ranges);
    for (std::size_t i = 1; i < ranges.size(); ++i) {
        const auto [start, end] = ranges[i];
        const auto [previousStart, previousEnd] = ranges[i - 1];
        if (start < previousEnd && (end - start > 1 || previousEnd - previousStart > 1))
            return Result<std::uint64_t>::Err(Invalid("Overlapping exclusive DLM0 page ranges"));
    }
    return Result<std::uint64_t>::Ok(pixelBytes);
}

template <class Read>
auto ScanPixels(std::uint64_t offset, std::uint64_t bytes, Read&& read) -> Result<void> {
    std::vector<std::byte> chunk(
        static_cast<std::size_t>(std::min<std::uint64_t>(bytes, kValidationChunk)));
    for (std::uint64_t start = 0; start < bytes;) {
        const auto length =
            static_cast<std::size_t>(std::min<std::uint64_t>(chunk.size(), bytes - start));
        DUCT_TRY(read(offset + start, std::span{chunk}.first(length)));
        for (std::size_t i = 1; i < length; i += 2) {
            if ((std::to_integer<unsigned>(chunk[i]) & 0x7cU) == 0x7cU)
                return Result<void>::Err(Invalid("Non-finite DLM0 atlas channel at byte " +
                                                 std::to_string(start + i - 1)));
        }
        start += length;
    }
    return Result<void>::Ok();
}

template <class Read, class MakeSource>
auto Decode(std::uint64_t size, Read&& read, MakeSource&& makeSource) -> Result<LightmapResource> {
    using namespace detail;
    using R = Result<LightmapResource>;
    std::array<std::byte, kHeaderBytes> header{};
    if (size < 8)
        return R::Err(Invalid("Truncated DLM0 header"));
    DUCT_TRY(read(0, std::span{header}.first(8)));
    const auto* p = header.data();
    if (ReadU32LE(p) != kMagic)
        return R::Err(Invalid("Invalid DLM0 magic"));
    const auto version = ReadU32LE(p + 4);
    if (version != 1 && version != kLightmapFormatVersion)
        return R::Err(ErrorCode::SchemaVersionMismatch, "Unsupported .ductlightmap version",
                      ErrorSubsystem::Resource);
    const bool v1 = version == 1;
    const std::uint64_t headerBytes = v1 ? 48U : kHeaderBytes;
    const std::uint64_t recordBytes = v1 ? 64U : kSurfaceBytes;
    if (size < headerBytes)
        return R::Err(Invalid("Truncated DLM0 header"));
    DUCT_TRY(read(8, std::span{header}.subspan(8, headerBytes - 8)));
    LightmapResourceDesc desc{.sourceScene = ReadId<core::AssetId>(p + 8),
                              .pageWidth = ReadU32LE(p + 24),
                              .pageHeight = ReadU32LE(p + 28),
                              .pageCount = v1 ? 1U : ReadU32LE(p + 32)};
    const auto surfaceCount = ReadU32LE(p + (v1 ? 32 : 36));
    const auto revisionBytes = ReadU32LE(p + (v1 ? 36 : 40));
    const auto dependencyCount = ReadU32LE(p + (v1 ? 40 : 44));
    const std::uint64_t pixelBytes = v1 ? ReadU32LE(p + 44) : ReadU64LE(p + 48);
    DUCT_TRY_ASSIGN(const auto expected,
                    LightmapPixelBytes(desc.pageWidth, desc.pageHeight, desc.pageCount));
    const auto payload = headerBytes + revisionBytes + kIdBytes * std::uint64_t{dependencyCount} +
                         recordBytes * surfaceCount;
    if (surfaceCount == 0 || pixelBytes != expected || payload > size ||
        pixelBytes != size - payload ||
        (v1 && (desc.pageWidth > 4096 || desc.pageHeight > 4096 || surfaceCount > 64)))
        return R::Err(Invalid("DLM0 atlas dimensions, surface count or file length mismatch"));

    auto cursor = headerBytes;
    desc.inputRevision.resize(revisionBytes);
    DUCT_TRY(read(cursor, std::as_writable_bytes(std::span{desc.inputRevision})));
    cursor += revisionBytes;
    std::array<std::byte, kSurfaceBytes> record{};
    desc.dependencies.reserve(dependencyCount);
    for (std::uint32_t i = 0; i < dependencyCount; ++i, cursor += kIdBytes) {
        DUCT_TRY(read(cursor, std::span{record}.first(kIdBytes)));
        desc.dependencies.push_back(ReadId<core::AssetId>(record.data()));
    }
    desc.surfaces.reserve(surfaceCount);
    for (std::uint32_t i = 0; i < surfaceCount; ++i, cursor += recordBytes) {
        DUCT_TRY(read(cursor, std::span{record}.first(recordBytes)));
        const auto* r = record.data();
        if (!v1 && ReadU32LE(r + 60) != 0)
            return R::Err(Invalid("DLM0 surface reserved word is nonzero"));
        desc.surfaces.push_back({.entity = ReadId<core::SceneEntityId>(r),
                                 .mesh = ReadId<core::AssetId>(r + 16),
                                 .artifact = ReadId<core::ArtifactId>(r + 32),
                                 .uvScaleBias = ReadFloat4LE(r + (v1 ? 48 : 64)),
                                 .pageIndex = v1 ? 0U : ReadU32LE(r + 48),
                                 .tilesX = v1 ? 1U : ReadU32LE(r + 52),
                                 .tilesY = v1 ? 1U : ReadU32LE(r + 56)});
    }
    const auto entityOrder = [](const auto& s) { return IdOrder(s.entity); };
    if (!v1 && (!std::ranges::is_sorted(desc.surfaces, {}, entityOrder) ||
                !std::ranges::is_sorted(desc.dependencies, {}, IdOrder)))
        return R::Err(Invalid("DLM0 v2 metadata is not in persistent ID order"));
    DUCT_TRY_ASSIGN([[maybe_unused]] const auto validatedBytes, CheckMetadata(desc));
    DUCT_TRY(ScanPixels(payload, pixelBytes, read));
    desc.planes = makeSource(payload, pixelBytes);
    return R::Ok(LightmapResource(std::move(desc)));
}

} // namespace

auto LightmapPlaneSource::FromMemory(std::vector<std::byte> bytes) -> LightmapPlaneSource {
    auto owner = std::make_shared<const std::vector<std::byte>>(std::move(bytes));
    const std::span<const std::byte> view{*owner};
    return FromView(view, std::move(owner));
}

auto LightmapPlaneSource::FromView(std::span<const std::byte> bytes,
                                   std::shared_ptr<const void> lease) -> LightmapPlaneSource {
    DUCT_ASSERT(bytes.empty() || lease, "Lightmap byte view requires a lifetime lease");
    LightmapPlaneSource source;
    source.size_ = bytes.size();
    source.memory_ = bytes;
    source.lease_ = std::move(lease);
    return source;
}

auto LightmapPlaneSource::FromFile(std::filesystem::path path, std::uint64_t offset,
                                   std::uint64_t size, std::shared_ptr<const void> lease)
    -> LightmapPlaneSource {
    LightmapPlaneSource source;
    source.path_ = std::move(path);
    source.offset_ = offset;
    source.size_ = size;
    source.lease_ = std::move(lease);
    return source;
}

auto LightmapPlaneSource::ReadRows(std::uint64_t offset, std::size_t rowBytes, std::uint32_t rows,
                                   std::span<std::byte> dst, std::size_t pitch) const
    -> Result<void> {
    if (rows == 0 || rowBytes == 0 || pitch < rowBytes || offset > size_ ||
        rowBytes > (size_ - offset) / rows || dst.size() < rowBytes ||
        (rows - 1) > (dst.size() - rowBytes) / pitch || offset_ > kU64Max - size_)
        return Result<void>::Err(Invalid("Invalid DLM0 source or destination row range"));
    std::ifstream file;
    if (memory_.empty()) {
        file.open(path_, std::ios::binary);
        if (!file)
            return Result<void>::Err(ErrorCode::PermissionDenied,
                                     "Cannot open DLM0 pixels at " + path_.string(),
                                     ErrorSubsystem::Resource);
    }
    if (pitch == rowBytes) {
        rowBytes *= rows;
        rows = 1;
    }
    for (std::uint32_t y = 0; y < rows; ++y) {
        const auto start = offset + std::uint64_t{y} * rowBytes;
        auto row = dst.subspan(y * pitch, rowBytes);
        if (!memory_.empty())
            std::memcpy(row.data(), memory_.data() + start, row.size());
        else
            DUCT_TRY(ReadFile(file, offset_ + start, row));
    }
    return Result<void>::Ok();
}

auto LightmapPlaneSource::Read(std::uint64_t offset, std::span<std::byte> dst) const
    -> Result<void> {
    if (dst.empty() && offset <= size_)
        return Result<void>::Ok();
    return ReadRows(offset, dst.size(), 1, dst, dst.size());
}

auto LightmapResourceDesc::ReadPlaneRows(std::uint32_t page, std::uint32_t component,
                                         std::uint32_t firstRow, std::uint32_t rowCount,
                                         std::span<std::byte> dst, std::size_t dstPitch) const
    -> Result<void> {
    if (page >= pageCount || component >= 2 || firstRow >= pageHeight || rowCount == 0 ||
        rowCount > pageHeight - firstRow)
        return Result<void>::Err(Invalid("Invalid DLM0 page, component or row"));
    DUCT_TRY_ASSIGN(const auto bytes, LightmapPixelBytes(pageWidth, pageHeight, pageCount));
    if (planes.ByteCount() != bytes)
        return Result<void>::Err(Invalid("DLM0 pixel source length mismatch"));
    const auto rowBytes = std::uint64_t{pageWidth} * kLightmapTexelBytes;
    const auto offset = ((2ULL * page + component) * pageHeight + firstRow) * rowBytes;
    return planes.ReadRows(offset, static_cast<std::size_t>(rowBytes), rowCount, dst, dstPitch);
}

auto LightmapPixelBytes(std::uint32_t width, std::uint32_t height, std::uint32_t pages)
    -> Result<std::uint64_t> {
    const auto area = std::uint64_t{width} * height;
    if (area == 0 || pages == 0 || area > kU64Max / 16 / pages)
        return Result<std::uint64_t>::Err(Invalid("DLM0 pixel byte count overflows or is zero"));
    return Result<std::uint64_t>::Ok(area * 16 * pages);
}

auto ValidateLightmapLayout(const LightmapResourceDesc& desc) -> Result<void> {
    DUCT_TRY_ASSIGN(const auto bytes, CheckMetadata(desc));
    if (desc.planes.ByteCount() != bytes)
        return Result<void>::Err(Invalid("DLM0 pixel source length mismatch"));
    return Result<void>::Ok();
}

auto ValidateLightmap(const LightmapResourceDesc& desc) -> Result<void> {
    DUCT_TRY(ValidateLightmapLayout(desc));
    return ScanPixels(0, desc.planes.ByteCount(),
                      [&](auto offset, auto dst) { return desc.planes.Read(offset, dst); });
}

auto EncodeLightmapHeader(const LightmapResourceDesc& d) -> Result<std::vector<std::byte>> {
    using namespace detail;
    DUCT_TRY_ASSIGN(const auto bytes, CheckMetadata(d));
    std::vector<std::byte> header;
    WriteU32LE(header, kMagic);
    WriteU32LE(header, kLightmapFormatVersion);
    WriteId(header, d.sourceScene.ToGuid());
    WriteU32LE(header, d.pageWidth);
    WriteU32LE(header, d.pageHeight);
    WriteU32LE(header, d.pageCount);
    WriteU32LE(header, static_cast<std::uint32_t>(d.surfaces.size()));
    WriteU32LE(header, static_cast<std::uint32_t>(d.inputRevision.size()));
    WriteU32LE(header, static_cast<std::uint32_t>(d.dependencies.size()));
    WriteU64LE(header, bytes);
    const auto revision = std::as_bytes(std::span{d.inputRevision});
    header.insert(header.end(), revision.begin(), revision.end());
    auto dependencies = d.dependencies;
    std::ranges::sort(dependencies, {}, IdOrder);
    for (auto id : dependencies)
        WriteId(header, id.ToGuid());
    auto surfaces = d.surfaces;
    std::ranges::sort(surfaces, {}, [](const auto& s) { return IdOrder(s.entity); });
    for (const auto& s : surfaces) {
        WriteId(header, s.entity.ToGuid());
        WriteId(header, s.mesh.ToGuid());
        WriteId(header, s.artifact.ToGuid());
        WriteU32LE(header, s.pageIndex);
        WriteU32LE(header, s.tilesX);
        WriteU32LE(header, s.tilesY);
        WriteU32LE(header, 0);
        WriteFloat4LE(header, s.uvScaleBias);
    }
    return Result<std::vector<std::byte>>::Ok(std::move(header));
}

auto Traits<LightmapResource>::LoadFromBytes(std::span<const std::byte> data)
    -> Result<LightmapResource> {
    return Decode(
        data.size(),
        [&](std::uint64_t offset, std::span<std::byte> dst) {
            if (!dst.empty())
                std::memcpy(dst.data(), data.data() + offset, dst.size());
            return Result<void>::Ok();
        },
        [&](auto offset, auto size) {
            const auto pixels = data.subspan(offset, size);
            return LightmapPlaneSource::FromMemory({pixels.begin(), pixels.end()});
        });
}

auto OpenLightmapFile(const std::filesystem::path& path, std::shared_ptr<const void> lease)
    -> Result<LightmapResource> {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file)
        return Result<LightmapResource>::Err(ErrorCode::PermissionDenied,
                                             "Cannot open DLM0 file: " + path.string(),
                                             ErrorSubsystem::Resource);
    const auto end = file.tellg();
    if (end < 0)
        return Result<LightmapResource>::Err(Invalid("Cannot read DLM0 file size"));
    return Decode(
        static_cast<std::uint64_t>(end),
        [&](auto offset, auto dst) { return ReadFile(file, offset, dst); },
        [&](auto offset, auto size) {
            return LightmapPlaneSource::FromFile(path, offset, size, std::move(lease));
        });
}

auto WriteLightmapToBytes(const LightmapResourceDesc& desc) -> Result<std::vector<std::byte>> {
    DUCT_TRY(ValidateLightmap(desc));
    DUCT_TRY_ASSIGN(auto buffer, EncodeLightmapHeader(desc));
    const auto prefix = buffer.size();
    if (desc.planes.ByteCount() > buffer.max_size() - prefix)
        return Result<std::vector<std::byte>>::Err(Invalid("DLM0 in-memory output is too large"));
    buffer.resize(prefix + static_cast<std::size_t>(desc.planes.ByteCount()));
    DUCT_TRY(desc.planes.Read(0, std::span{buffer}.subspan(prefix)));
    return Result<std::vector<std::byte>>::Ok(std::move(buffer));
}

auto WriteLightmapFile(const std::filesystem::path& path, const LightmapResourceDesc& desc,
                       const std::atomic_bool& cancelled) -> Result<StagedLightmap> {
    DUCT_TRY(ValidateLightmapLayout(desc));
    DUCT_TRY_ASSIGN(const auto header, EncodeLightmapHeader(desc));
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file)
        return Result<StagedLightmap>::Err(ErrorCode::PermissionDenied,
                                           "Cannot open staged DLM0 file: " + path.string(),
                                           ErrorSubsystem::Resource);
    core::Sha256Hasher hash;
    const auto write = [&](std::span<const std::byte> data) -> Result<void> {
        if (cancelled.load(std::memory_order_relaxed))
            return Result<void>::Err(ErrorCode::OperationCancelled,
                                     "Lightmap publication cancelled while staging",
                                     ErrorSubsystem::Resource);
        if (!file.write(reinterpret_cast<const char*>(data.data()),
                        static_cast<std::streamsize>(data.size())))
            return Result<void>::Err(ErrorCode::FileCorrupted,
                                     "Cannot write staged DLM0 file: " + path.string(),
                                     ErrorSubsystem::Resource);
        hash.Update(data);
        return Result<void>::Ok();
    };
    DUCT_TRY(write(header));
    DUCT_TRY(ScanPixels(0, desc.planes.ByteCount(), [&](auto offset, auto dst) -> Result<void> {
        DUCT_TRY(desc.planes.Read(offset, dst));
        return write(dst);
    }));
    file.close();
    if (!file)
        return Result<StagedLightmap>::Err(
            ErrorCode::FileCorrupted, "Cannot flush staged DLM0 file", ErrorSubsystem::Resource);
    return Result<StagedLightmap>::Ok({header.size() + desc.planes.ByteCount(), hash.Digest()});
}

} // namespace duct::resource
