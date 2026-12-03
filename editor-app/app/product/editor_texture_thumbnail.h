#pragma once

#include "engine/core/hash/sha256.h"
#include "engine/core/identity/artifact_id.h"
#include "engine/resource/resource_types/texture_resource.h"

#include <array>
#include <atomic>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace duct::editor {

inline constexpr std::uint32_t kThumbnailExtent = 128;
inline constexpr std::uint32_t kThumbnailAtlasExtent = 2048;
inline constexpr std::size_t kThumbnailCellCount = 256;
inline constexpr std::size_t kThumbnailUploadsPerFrame = 8;

[[nodiscard]] auto ResizeTextureThumbnail(const resource::TextureResource& source)
    -> resource::TextureResource;
[[nodiscard]] auto TextureThumbnailKey(core::AssetId asset, const core::Sha256Digest& content,
                                       core::ArtifactId artifact) -> std::string;
[[nodiscard]] auto ForwardThumbnailKey(core::AssetId asset,
                                       std::span<const core::ArtifactId> dependencies)
    -> std::string;

struct TextureThumbnailLoad {
    resource::TextureResource texture;
    bool cacheHit = false;
};
[[nodiscard]] auto LoadTextureThumbnail(const std::filesystem::path& source,
                                        const std::filesystem::path& cache,
                                        const std::atomic_bool& cancelled, bool environment = false)
    -> Result<TextureThumbnailLoad>;

// Atlas mappings have the project's lifetime; physical GPU storage survives project switches.
// Reservations are not readable until submission is confirmed. Keys contain asset + revision.
class ThumbnailSlots {
  public:
    void Reset(std::uint64_t epoch);
    void SetVisible(std::span<const std::string> keys);
    [[nodiscard]] auto Find(std::string_view key) const -> std::optional<std::size_t>;
    [[nodiscard]] auto Reserve(std::string_view key, std::uint64_t epoch)
        -> std::optional<std::size_t>;
    void Confirm(std::size_t slot);
    void Discard(std::size_t slot);
    void Remove(std::string_view key);

  private:
    struct Cell {
        std::string key;
        std::uint64_t touched = 0;
        bool visible = false;
        bool ready = false;
    };
    std::array<Cell, kThumbnailCellCount> cells_{};
    std::uint64_t epoch_ = 0;
    std::uint64_t clock_ = 0;
};

} // namespace duct::editor
