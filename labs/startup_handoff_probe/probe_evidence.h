#pragma once

#include "engine/core/error/result.h"

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <string>
#include <string_view>

namespace duct::startup_handoff_probe {

struct EvidenceField {
    std::string_view name;
    std::string value;
};

class ProbeEvidence final {
  public:
    static auto Create(const std::filesystem::path& outputRoot, std::string_view runId)
        -> Result<ProbeEvidence>;

    ProbeEvidence(ProbeEvidence&&) noexcept = default;
    auto operator=(ProbeEvidence&&) noexcept -> ProbeEvidence& = default;
    ProbeEvidence(const ProbeEvidence&) = delete;
    auto operator=(const ProbeEvidence&) -> ProbeEvidence& = delete;

    [[nodiscard]] auto Record(std::string_view event,
                              std::initializer_list<EvidenceField> fields = {}) -> Result<void>;
    [[nodiscard]] auto WriteSummary(bool succeeded, std::string_view message) -> Result<void>;
    [[nodiscard]] auto WriteTextArtifact(std::string_view fileName, std::string_view content)
        -> Result<void>;
    [[nodiscard]] auto RunDirectory() const noexcept -> const std::filesystem::path& {
        return runDirectory_;
    }

  private:
    explicit ProbeEvidence(std::filesystem::path runDirectory, std::ofstream events);

    std::filesystem::path runDirectory_;
    std::ofstream events_;
    std::uint64_t sequence_ = 0;
};

[[nodiscard]] auto ToEvidenceString(bool value) -> std::string;

} // namespace duct::startup_handoff_probe
