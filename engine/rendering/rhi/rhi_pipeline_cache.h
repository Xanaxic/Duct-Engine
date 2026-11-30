#pragma once

#include "engine/core/hash/sha256.h"
#include "rhi_pipeline.h"

#include <compare>
#include <string_view>

namespace duct::rhi {

inline constexpr std::uint32_t kPipelineKeySchema = 3;
inline constexpr std::uint32_t kPipelineCacheAbi = 1;
inline constexpr std::uint32_t kPipelineCacheKeyLimit = 65'536;
inline constexpr std::uint64_t kPipelineCacheBlobLimit = 128ULL * 1024 * 1024;

struct PipelineRecipeSignature {
    std::array<std::byte, 32> bytes{};

    auto operator<=>(const PipelineRecipeSignature&) const = default;
};

struct PipelineCacheIdentity {
    Backend backend = Backend::Vulkan;
    std::uint32_t vendorId = 0;
    std::uint32_t deviceId = 0;
    std::uint64_t driverVersion = 0;
    std::array<std::byte, 16> cacheUuid{};
    core::Sha256Digest backendProfileDigest;
    bool persistent = false;
    std::string unavailableReason;
};

struct PipelineCacheSeed {
    std::vector<std::byte> nativeBlob;
    std::vector<PipelineRecipeSignature> directory;
};

struct PipelineCacheInitReport {
    bool available = false;
    bool nativeSeedAccepted = false;
    std::uint64_t seedBytes = 0;
    std::string discardReason;
};

struct PipelineCacheExport {
    // An empty payload means there is no new healthy cache to publish.
    PipelineCacheSeed data;
};

struct PipelineCacheStats {
    std::uint64_t nativeCreateNs = 0;
    std::uint64_t nativeLoadNs = 0;
    std::uint64_t slowestNativeNs = 0;
    std::uint64_t graphicsHits = 0;
    std::uint64_t computeHits = 0;
    std::uint64_t graphicsSeedHits = 0;
    std::uint64_t computeSeedHits = 0;
    std::uint64_t confirmedHits = 0;
    std::uint64_t misses = 0;
    std::uint64_t unknown = 0;
    std::uint64_t duplicateStores = 0;
    std::uint64_t recipeMismatches = 0;
    std::uint64_t seededRecipes = 0;
    std::uint64_t prewarmCandidates = 0;
    std::uint64_t prewarmAttempted = 0;
    std::uint64_t prewarmedPipelines = 0;
    std::uint64_t prewarmedThenUsed = 0;
    std::uint64_t prewarmNs = 0;
};

enum class PipelineDomain : std::uint8_t { Graphics, Compute };

// Canonical, field-wise little-endian encoding. Backend extensions append the native
// state that is absent from the public RHI descriptor, never object identity or padding.
class PipelineRecipeWriter {
  public:
    void Put(std::uint32_t value);
    void Put64(std::uint64_t value);
    void Float(float value);
    void Bytes(std::span<const std::byte> bytes);
    void Text(std::string_view value);

    [[nodiscard]] auto Digest() const -> core::Sha256Digest { return hash_.Digest(); }
    [[nodiscard]] auto Signature() const -> PipelineRecipeSignature { return {Digest().bytes}; }

  private:
    core::Sha256Hasher hash_;
};

struct PipelineShaderRecipe {
    ShaderStage stage;
    ShaderBytecodeFormat format;
    core::Sha256Digest bytecode;
    std::string_view entry;
};

struct FeatureProfile;

[[nodiscard]] auto PipelineProfileDigest(const FeatureProfile& profile, std::uint32_t nativeVersion,
                                         std::uint32_t nativeOptions = 0) -> core::Sha256Digest;
[[nodiscard]] auto DescribeBindGroupLayout(const BindGroupLayoutDesc& desc) -> core::Sha256Digest;
[[nodiscard]] auto DescribePipelineLayout(std::span<const core::Sha256Digest> groups,
                                          std::span<const PushConstantRange> push,
                                          const core::Sha256Digest* nativeRoot = nullptr)
    -> core::Sha256Digest;
[[nodiscard]] auto
BeginPipelineRecipe(Backend backend, PipelineDomain domain, const core::Sha256Digest& profile,
                    const core::Sha256Digest& layout, const PipelineShaderRecipe& stage,
                    const PipelineShaderRecipe* fragment = nullptr) -> PipelineRecipeWriter;
void AppendGraphicsRecipe(PipelineRecipeWriter& writer, const GraphicsPipelineDesc& desc);

[[nodiscard]] auto PipelineCacheIdentityMismatch(const PipelineCacheIdentity& stored,
                                                 const PipelineCacheIdentity& requested) noexcept
    -> std::string_view;
[[nodiscard]] auto
IsPipelineCacheDirectoryOrdered(std::span<const PipelineRecipeSignature> directory) noexcept
    -> bool;

} // namespace duct::rhi
