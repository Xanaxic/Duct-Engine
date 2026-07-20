#include "probe_evidence.h"

#include "engine/core/error/error_code.h"

#include <chrono>
#include <ctime>
#include <iomanip>
#include <sstream>
#include <system_error>

namespace duct::startup_handoff_probe {

namespace {

[[nodiscard]] auto JsonEscape(std::string_view input) -> std::string {
    std::string output;
    output.reserve(input.size() + 8);
    for (const unsigned char character : input) {
        switch (character) {
        case '"':
            output += "\\\"";
            break;
        case '\\':
            output += "\\\\";
            break;
        case '\b':
            output += "\\b";
            break;
        case '\f':
            output += "\\f";
            break;
        case '\n':
            output += "\\n";
            break;
        case '\r':
            output += "\\r";
            break;
        case '\t':
            output += "\\t";
            break;
        default:
            if (character < 0x20U) {
                std::ostringstream escaped;
                escaped << "\\u" << std::hex << std::setw(4) << std::setfill('0')
                        << static_cast<unsigned int>(character);
                output += escaped.str();
            } else {
                output.push_back(static_cast<char>(character));
            }
            break;
        }
    }
    return output;
}

[[nodiscard]] auto UtcTimestamp() -> std::string {
    const auto now = std::chrono::system_clock::now();
    const std::time_t time = std::chrono::system_clock::to_time_t(now);
    std::tm utc{};
    gmtime_s(&utc, &time);
    std::ostringstream stream;
    stream << std::put_time(&utc, "%Y-%m-%dT%H:%M:%SZ");
    return stream.str();
}

[[nodiscard]] auto OpenFailureMessage(const std::filesystem::path& path) -> std::string {
    return "failed to open probe evidence file: " + path.string();
}

} // namespace

ProbeEvidence::ProbeEvidence(std::filesystem::path runDirectory, std::ofstream events)
    : runDirectory_(std::move(runDirectory)), events_(std::move(events)) {}

auto ProbeEvidence::Create(const std::filesystem::path& outputRoot, std::string_view runId)
    -> Result<ProbeEvidence> {
    if (runId.empty() || runId.find_first_of("/\\") != std::string_view::npos) {
        return Result<ProbeEvidence>::Err(ErrorCode::InvalidData,
                                          "probe run ID must be non-empty and path-separator free",
                                          ErrorSubsystem::Tooling);
    }

    const std::filesystem::path runDirectory = outputRoot / std::string{runId};
    std::error_code error;
    std::filesystem::create_directories(runDirectory, error);
    if (error) {
        return Result<ProbeEvidence>::Err(
            ErrorCode::PermissionDenied,
            "failed to create probe evidence directory: " + error.message(), ErrorSubsystem::IO);
    }

    const std::filesystem::path eventsPath = runDirectory / "events.jsonl";
    std::ofstream events(eventsPath, std::ios::binary | std::ios::trunc);
    if (!events) {
        return Result<ProbeEvidence>::Err(ErrorCode::PermissionDenied,
                                          OpenFailureMessage(eventsPath), ErrorSubsystem::IO);
    }
    return Result<ProbeEvidence>::Ok(ProbeEvidence{runDirectory, std::move(events)});
}

auto ProbeEvidence::Record(std::string_view event, std::initializer_list<EvidenceField> fields)
    -> Result<void> {
    if (!events_.is_open()) {
        return Result<void>::Err(ErrorCode::InvalidState, "probe evidence stream is not open",
                                 ErrorSubsystem::IO);
    }
    if (event.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "probe evidence event name must not be empty",
                                 ErrorSubsystem::Tooling);
    }
    for (const EvidenceField& field : fields) {
        if (field.name.empty()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "probe evidence field name must not be empty",
                                     ErrorSubsystem::Tooling);
        }
    }

    ++sequence_;
    events_ << "{\"sequence\":" << sequence_ << ",\"utc\":\"" << UtcTimestamp() << "\",\"event\":\""
            << JsonEscape(event) << '"';
    for (const EvidenceField& field : fields) {
        events_ << ",\"" << JsonEscape(field.name) << "\":\"" << JsonEscape(field.value) << '"';
    }
    events_ << "}\n";
    events_.flush();
    if (!events_) {
        return Result<void>::Err(ErrorCode::DiskFull, "failed while writing probe evidence event",
                                 ErrorSubsystem::IO);
    }
    return Result<void>::Ok();
}

auto ProbeEvidence::WriteSummary(bool succeeded, std::string_view message) -> Result<void> {
    const std::filesystem::path summaryPath = runDirectory_ / "summary.json";
    std::ofstream summary(summaryPath, std::ios::binary | std::ios::trunc);
    if (!summary) {
        return Result<void>::Err(ErrorCode::PermissionDenied, OpenFailureMessage(summaryPath),
                                 ErrorSubsystem::IO);
    }
    summary << "{\n  \"succeeded\": " << (succeeded ? "true" : "false") << ",\n  \"message\": \""
            << JsonEscape(message) << "\",\n  \"eventCount\": " << sequence_ << "\n}\n";
    summary.flush();
    if (!summary) {
        return Result<void>::Err(ErrorCode::DiskFull, "failed while writing probe evidence summary",
                                 ErrorSubsystem::IO);
    }
    return Result<void>::Ok();
}

auto ProbeEvidence::WriteTextArtifact(std::string_view fileName, std::string_view content)
    -> Result<void> {
    if (fileName.empty() || fileName.find_first_of("/\\") != std::string_view::npos) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "probe artifact name must be non-empty and path-separator free",
                                 ErrorSubsystem::Tooling);
    }
    const std::filesystem::path artifactPath = runDirectory_ / std::string{fileName};
    std::ofstream artifact(artifactPath, std::ios::binary | std::ios::trunc);
    if (!artifact) {
        return Result<void>::Err(ErrorCode::PermissionDenied, OpenFailureMessage(artifactPath),
                                 ErrorSubsystem::IO);
    }
    artifact.write(content.data(), static_cast<std::streamsize>(content.size()));
    artifact.flush();
    if (!artifact) {
        return Result<void>::Err(ErrorCode::DiskFull, "failed while writing probe text artifact",
                                 ErrorSubsystem::IO);
    }
    return Result<void>::Ok();
}

auto ToEvidenceString(bool value) -> std::string {
    return value ? "true" : "false";
}

} // namespace duct::startup_handoff_probe
