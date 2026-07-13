#include "engine/core/config/cvar.h"

#include "engine/core/error/assert.h"
#include "engine/core/log/log.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstdio>
#include <fstream>
#include <functional>
#include <sstream>
#include <string_view>
#include <system_error>
#include <utility>

namespace duct::config {

namespace {

constexpr duct::log::Category kLogCategory{"CVar"};

[[nodiscard]] bool IsSpace(char value) {
    return std::isspace(static_cast<unsigned char>(value)) != 0;
}

[[nodiscard]] std::string Trim(std::string_view value) {
    std::size_t first = 0;
    while (first < value.size() && IsSpace(value[first])) {
        ++first;
    }

    std::size_t last = value.size();
    while (last > first && IsSpace(value[last - 1U])) {
        --last;
    }

    return std::string(value.substr(first, last - first));
}

[[nodiscard]] std::string StripComment(std::string_view line) {
    bool inString = false;
    bool escaped = false;

    for (std::size_t index = 0; index < line.size(); ++index) {
        const char value = line[index];
        if (escaped) {
            escaped = false;
            continue;
        }
        if (inString && value == '\\') {
            escaped = true;
            continue;
        }
        if (value == '"') {
            inString = !inString;
            continue;
        }
        if (!inString && value == '#') {
            return std::string(line.substr(0, index));
        }
    }

    return std::string(line);
}

[[nodiscard]] std::string BuildConfigError(const char* filePath, std::size_t lineNumber,
                                           std::string_view message) {
    return std::string(filePath) + ":" + std::to_string(lineNumber) + ": " + std::string(message);
}

[[nodiscard]] Result<std::string> ParseTomlString(const std::string& value) {
    const std::string trimmed = Trim(value);
    if (trimmed.size() < 2U || trimmed.front() != '"' || trimmed.back() != '"') {
        return Result<std::string>::Err(ErrorCode::InvalidData, "expected quoted TOML string",
                                        duct::ErrorSubsystem::Core);
    }

    std::string result;
    result.reserve(trimmed.size() - 2U);
    bool escaped = false;
    for (std::size_t index = 1; index + 1U < trimmed.size(); ++index) {
        const char character = trimmed[index];
        if (!escaped && character == '\\') {
            escaped = true;
            continue;
        }
        if (escaped) {
            switch (character) {
            case '"':
                result.push_back('"');
                break;
            case '\\':
                result.push_back('\\');
                break;
            case 'n':
                result.push_back('\n');
                break;
            case 't':
                result.push_back('\t');
                break;
            default:
                return Result<std::string>::Err(ErrorCode::InvalidData, "unsupported string escape",
                                                duct::ErrorSubsystem::Core);
            }
            escaped = false;
            continue;
        }
        result.push_back(character);
    }

    if (escaped) {
        return Result<std::string>::Err(ErrorCode::InvalidData, "unterminated string escape",
                                        duct::ErrorSubsystem::Core);
    }

    return Result<std::string>::Ok(std::move(result));
}

[[nodiscard]] std::string QuoteTomlString(const std::string& value) {
    std::string result = "\"";
    for (const char character : value) {
        switch (character) {
        case '"':
            result += "\\\"";
            break;
        case '\\':
            result += "\\\\";
            break;
        case '\n':
            result += "\\n";
            break;
        case '\t':
            result += "\\t";
            break;
        default:
            result.push_back(character);
            break;
        }
    }
    result += '"';
    return result;
}

[[nodiscard]] Result<int> ParseIntCVarValue(const std::string& value, const char* name) {
    const std::string trimmed = Trim(value);
    int parsed = 0;
    const char* begin = trimmed.data();
    const char* end = begin + trimmed.size();
    const auto [ptr, error] = std::from_chars(begin, end, parsed);
    if (error != std::errc{} || ptr != end) {
        DUCT_LOG_WARN(kLogCategory, "Failed to parse '%s' as int for CVar '%s'", value.c_str(),
                      name);
        return Result<int>::Err(ErrorCode::InvalidData,
                                "invalid integer value for CVar: " + std::string(name),
                                duct::ErrorSubsystem::Core);
    }

    return Result<int>::Ok(parsed);
}

[[nodiscard]] Result<float> ParseFloatCVarValue(const std::string& value, const char* name) {
    const std::string trimmed = Trim(value);
    float parsed = 0.0F;
    const char* begin = trimmed.data();
    const char* end = begin + trimmed.size();
    const auto [ptr, error] = std::from_chars(begin, end, parsed);
    if (error != std::errc{} || ptr != end) {
        DUCT_LOG_WARN(kLogCategory, "Failed to parse '%s' as float for CVar '%s'", value.c_str(),
                      name);
        return Result<float>::Err(ErrorCode::InvalidData,
                                  "invalid float value for CVar: " + std::string(name),
                                  duct::ErrorSubsystem::Core);
    }

    return Result<float>::Ok(parsed);
}

[[nodiscard]] Result<bool> ParseBoolCVarValue(const std::string& value, const char* name) {
    std::string lower = Trim(value);
    std::transform(lower.begin(), lower.end(), lower.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

    if (lower == "true" || lower == "1" || lower == "yes" || lower == "on") {
        return Result<bool>::Ok(true);
    }
    if (lower == "false" || lower == "0" || lower == "no" || lower == "off") {
        return Result<bool>::Ok(false);
    }

    DUCT_LOG_WARN(kLogCategory, "Failed to parse '%s' as bool for CVar '%s'", value.c_str(), name);
    return Result<bool>::Err(ErrorCode::InvalidData,
                             "invalid bool value for CVar: " + std::string(name),
                             duct::ErrorSubsystem::Core);
}

[[nodiscard]] Result<std::string> ParseStringCVarValue(const std::string& value) {
    const std::string trimmed = Trim(value);
    if (!trimmed.empty() && trimmed.front() == '"') {
        return ParseTomlString(trimmed);
    }

    return Result<std::string>::Ok(trimmed);
}

[[nodiscard]] Result<duct::math::float4> ParseFloat4CVarValue(const std::string& value,
                                                              const char* name) {
    // Supports only flat TOML arrays for float4 values: [x, y, z, w].
    std::stringstream stream(Trim(value));
    float x = 0.0F;
    float y = 0.0F;
    float z = 0.0F;
    float w = 0.0F;
    char open = '\0';
    char comma0 = '\0';
    char comma1 = '\0';
    char comma2 = '\0';
    char close = '\0';

    if (!(stream >> open >> x >> comma0 >> y >> comma1 >> z >> comma2 >> w >> close) ||
        open != '[' || comma0 != ',' || comma1 != ',' || comma2 != ',' || close != ']') {
        DUCT_LOG_WARN(kLogCategory, "Failed to parse '%s' as float4 for CVar '%s'", value.c_str(),
                      name);
        return Result<duct::math::float4>::Err(
            ErrorCode::InvalidData, "invalid float4 value for CVar: " + std::string(name),
            duct::ErrorSubsystem::Core);
    }

    std::string trailing;
    if (stream >> trailing) {
        DUCT_LOG_WARN(kLogCategory, "Trailing data while parsing '%s' for CVar '%s'", value.c_str(),
                      name);
        return Result<duct::math::float4>::Err(
            ErrorCode::InvalidData, "trailing data after float4 CVar: " + std::string(name),
            duct::ErrorSubsystem::Core);
    }

    return Result<duct::math::float4>::Ok(duct::math::float4{x, y, z, w});
}

[[nodiscard]] std::string FormatValueForTOML(const CVarBase& cvar) {
    if (std::string_view(cvar.GetTypeInfo()) == "string") {
        return QuoteTomlString(cvar.GetAsString());
    }
    return cvar.GetAsString();
}

} // namespace

CVarRegistry& CVarRegistry::Instance() {
    static CVarRegistry instance;
    return instance;
}

Result<void> CVarRegistry::Register(CVarBase* cvar) {
    CheckOwnerThread();

    if (cvar == nullptr || cvar->GetName() == nullptr || cvar->GetName()[0] == '\0') {
        return Result<void>::Err(ErrorCode::InvalidData, "CVar registration requires a name",
                                 duct::ErrorSubsystem::Core);
    }

    const std::string name = cvar->GetName();
    if (cvars_.find(name) != cvars_.end()) {
        return Result<void>::Err(ErrorCode::InvalidData, "Duplicate CVar registration: " + name,
                                 duct::ErrorSubsystem::Core);
    }

    cvars_.emplace(name, cvar);
    orderedNames_.push_back(name);
    return Result<void>::Ok();
}

void CVarRegistry::Unregister(CVarBase* cvar) noexcept {
    CheckOwnerThread();

    if (cvar == nullptr || cvar->GetName() == nullptr) {
        return;
    }

    const std::string name = cvar->GetName();
    const auto found = cvars_.find(name);
    if (found == cvars_.end() || found->second != cvar) {
        return;
    }

    cvars_.erase(found);
    orderedNames_.erase(std::remove(orderedNames_.begin(), orderedNames_.end(), name),
                        orderedNames_.end());
}

auto CVarRegistry::Get(std::string_view name) -> Result<std::reference_wrapper<CVarBase>> {
    CheckOwnerThread();

    if (name.empty()) {
        return Result<std::reference_wrapper<CVarBase>>::Err(
            ErrorCode::InvalidData, "CVar lookup requires a name", duct::ErrorSubsystem::Core);
    }

    const auto found = cvars_.find(std::string(name));
    if (found == cvars_.end()) {
        return Result<std::reference_wrapper<CVarBase>>::Err(ErrorCode::InvalidData,
                                                             "CVar not found: " + std::string(name),
                                                             duct::ErrorSubsystem::Core);
    }
    return Result<std::reference_wrapper<CVarBase>>::Ok(std::ref(*found->second));
}

auto CVarRegistry::Get(std::string_view name) const
    -> Result<std::reference_wrapper<const CVarBase>> {
    CheckOwnerThread();

    if (name.empty()) {
        return Result<std::reference_wrapper<const CVarBase>>::Err(
            ErrorCode::InvalidData, "CVar lookup requires a name", duct::ErrorSubsystem::Core);
    }

    const auto found = cvars_.find(std::string(name));
    if (found == cvars_.end()) {
        return Result<std::reference_wrapper<const CVarBase>>::Err(
            ErrorCode::InvalidData, "CVar not found: " + std::string(name),
            duct::ErrorSubsystem::Core);
    }
    return Result<std::reference_wrapper<const CVarBase>>::Ok(std::cref(*found->second));
}

auto CVarRegistry::BuildSnapshot() const -> Result<CVarSnapshot> {
    CheckOwnerThread();

    std::vector<CVarSnapshotEntry> entries;
    entries.reserve(orderedNames_.size());

    for (const std::string& name : orderedNames_) {
        const auto found = cvars_.find(name);
        if (found == cvars_.end() || found->second == nullptr) {
            return Result<CVarSnapshot>::Err(ErrorCode::InvalidData,
                                             "CVar registry contains a stale entry: " + name,
                                             duct::ErrorSubsystem::Core);
        }

        const CVarBase& cvar = *found->second;
        entries.push_back(CVarSnapshotEntry{
            .name = name,
            .flags = cvar.GetFlags(),
            .value = cvar.GetSnapshotValue(),
        });
    }

    return Result<CVarSnapshot>::Ok(CVarSnapshot(std::move(entries)));
}

std::size_t CVarRegistry::Count() const noexcept {
    CheckOwnerThread();
    return cvars_.size();
}

void CVarRegistry::CheckOwnerThread() const noexcept {
#if defined(DUCT_DEBUG) || defined(DUCT_DEVELOPMENT)
    DUCT_ASSERT(std::this_thread::get_id() == ownerThread_,
                "CVarRegistry: cross-thread access detected");
#else
    (void)this;
#endif
}

template <> std::string CVar<int>::GetAsString() const {
    CVarRegistry::Instance().CheckOwnerThread();
    return std::to_string(*value_);
}

template <> std::string CVar<float>::GetAsString() const {
    CVarRegistry::Instance().CheckOwnerThread();
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%g", *value_);
    return std::string(buf);
}

template <> std::string CVar<bool>::GetAsString() const {
    CVarRegistry::Instance().CheckOwnerThread();
    return *value_ ? "true" : "false";
}

template <> std::string CVar<std::string>::GetAsString() const {
    CVarRegistry::Instance().CheckOwnerThread();
    return *value_;
}

template <> std::string CVar<duct::math::float4>::GetAsString() const {
    CVarRegistry::Instance().CheckOwnerThread();
    char buf[256];
    std::snprintf(buf, sizeof(buf), "[%g, %g, %g, %g]", value_->x, value_->y, value_->z, value_->w);
    return std::string(buf);
}

template <> Result<void> CVar<int>::SetFromString(const std::string& value) {
    auto parsed = ParseIntCVarValue(value, name_.c_str());
    if (parsed.IsErr()) {
        return Result<void>::Err(std::move(parsed).TakeError());
    }

    return Set(std::move(parsed).Unwrap());
}

template <>
Result<void> CVar<int>::LoadFromConfigString(const std::string& value, CVarConfigLoadToken) {
    auto parsed = ParseIntCVarValue(value, name_.c_str());
    if (parsed.IsErr()) {
        return Result<void>::Err(std::move(parsed).TakeError());
    }

    return LoadConfigValue(std::move(parsed).Unwrap());
}

template <> Result<void> CVar<float>::SetFromString(const std::string& value) {
    auto parsed = ParseFloatCVarValue(value, name_.c_str());
    if (parsed.IsErr()) {
        return Result<void>::Err(std::move(parsed).TakeError());
    }

    return Set(std::move(parsed).Unwrap());
}

template <>
Result<void> CVar<float>::LoadFromConfigString(const std::string& value, CVarConfigLoadToken) {
    auto parsed = ParseFloatCVarValue(value, name_.c_str());
    if (parsed.IsErr()) {
        return Result<void>::Err(std::move(parsed).TakeError());
    }

    return LoadConfigValue(std::move(parsed).Unwrap());
}

template <> Result<void> CVar<bool>::SetFromString(const std::string& value) {
    auto parsed = ParseBoolCVarValue(value, name_.c_str());
    if (parsed.IsErr()) {
        return Result<void>::Err(std::move(parsed).TakeError());
    }

    return Set(std::move(parsed).Unwrap());
}

template <>
Result<void> CVar<bool>::LoadFromConfigString(const std::string& value, CVarConfigLoadToken) {
    auto parsed = ParseBoolCVarValue(value, name_.c_str());
    if (parsed.IsErr()) {
        return Result<void>::Err(std::move(parsed).TakeError());
    }

    return LoadConfigValue(std::move(parsed).Unwrap());
}

template <> Result<void> CVar<std::string>::SetFromString(const std::string& value) {
    auto parsed = ParseStringCVarValue(value);
    if (parsed.IsErr()) {
        return Result<void>::Err(std::move(parsed).TakeError());
    }

    return Set(std::move(parsed).Unwrap());
}

template <>
Result<void> CVar<std::string>::LoadFromConfigString(const std::string& value,
                                                     CVarConfigLoadToken) {
    auto parsed = ParseStringCVarValue(value);
    if (parsed.IsErr()) {
        return Result<void>::Err(std::move(parsed).TakeError());
    }

    return LoadConfigValue(std::move(parsed).Unwrap());
}

template <> Result<void> CVar<duct::math::float4>::SetFromString(const std::string& value) {
    auto parsed = ParseFloat4CVarValue(value, name_.c_str());
    if (parsed.IsErr()) {
        return Result<void>::Err(std::move(parsed).TakeError());
    }

    return Set(std::move(parsed).Unwrap());
}

template <>
Result<void> CVar<duct::math::float4>::LoadFromConfigString(const std::string& value,
                                                            CVarConfigLoadToken) {
    auto parsed = ParseFloat4CVarValue(value, name_.c_str());
    if (parsed.IsErr()) {
        return Result<void>::Err(std::move(parsed).TakeError());
    }

    return LoadConfigValue(std::move(parsed).Unwrap());
}

Result<void> LoadConfigFromTOML(const char* filePath) {
    CVarRegistry::Instance().CheckOwnerThread();

    std::ifstream file(filePath);
    if (!file.is_open()) {
        DUCT_LOG_WARN(kLogCategory, "Failed to open config file: %s", filePath);
        return Result<void>::Err(ErrorCode::FileNotFound,
                                 std::string("Failed to open config file: ") + filePath,
                                 duct::ErrorSubsystem::Core);
    }

    std::string line;
    std::string currentSection;
    std::size_t lineNumber = 0;

    while (std::getline(file, line)) {
        ++lineNumber;
        line = Trim(StripComment(line));

        if (line.empty()) {
            continue;
        }

        if (line.front() == '[') {
            if (line.back() != ']' || line.size() <= 2U) {
                return Result<void>::Err(
                    ErrorCode::FileCorrupted,
                    BuildConfigError(filePath, lineNumber, "invalid TOML section"),
                    duct::ErrorSubsystem::Core);
            }
            currentSection = line.substr(1, line.length() - 2);
            continue;
        }

        const auto eqPos = line.find('=');
        if (eqPos == std::string::npos) {
            return Result<void>::Err(ErrorCode::FileCorrupted,
                                     BuildConfigError(filePath, lineNumber, "expected key=value"),
                                     duct::ErrorSubsystem::Core);
        }

        const std::string key = Trim(std::string_view(line).substr(0, eqPos));
        const std::string value = Trim(std::string_view(line).substr(eqPos + 1U));
        if (key.empty() || value.empty()) {
            return Result<void>::Err(ErrorCode::FileCorrupted,
                                     BuildConfigError(filePath, lineNumber, "empty key or value"),
                                     duct::ErrorSubsystem::Core);
        }

        std::string fullKey;
        if (currentSection.empty()) {
            fullKey = key;
        } else {
            fullKey = currentSection;
            fullKey += '.';
            fullKey += key;
        }

        auto cvar = CVarRegistry::Instance().Get(fullKey);
        if (cvar.IsOk()) {
            Result<void> setResult =
                cvar.Unwrap().get().LoadFromConfigString(value, CVarConfigLoadToken{});
            if (setResult.IsErr()) {
                return PropagateError(std::move(setResult).TakeError(),
                                      BuildConfigError(filePath, lineNumber, "CVar load failed"));
            }
        } else {
            DUCT_LOG_DEBUG(kLogCategory, "Unknown CVar in config: %s", fullKey.c_str());
        }
    }

    if (file.bad()) {
        return Result<void>::Err(ErrorCode::PlatformFailure,
                                 std::string("Failed while reading config file: ") + filePath,
                                 duct::ErrorSubsystem::Core);
    }

    return Result<void>::Ok();
}

Result<void> SaveConfigToTOML(const char* filePath) {
    CVarRegistry::Instance().CheckOwnerThread();

    std::ofstream file(filePath);
    if (!file.is_open()) {
        DUCT_LOG_WARN(kLogCategory, "Failed to open config file for writing: %s", filePath);
        return Result<void>::Err(ErrorCode::PermissionDenied,
                                 std::string("Failed to open config file for writing: ") + filePath,
                                 duct::ErrorSubsystem::Core);
    }

    std::string currentSection;

    CVarRegistry::Instance().ForEach([&](CVarBase* cvar) {
        if (!HasFlag(cvar->GetFlags(), CVarFlags::Archive)) {
            return;
        }

        std::string name = cvar->GetName();
        auto dotPos = name.rfind('.');

        std::string section = (dotPos != std::string::npos) ? name.substr(0, dotPos) : "";
        std::string key = (dotPos != std::string::npos) ? name.substr(dotPos + 1) : name;

        if (section != currentSection) {
            if (!currentSection.empty()) {
                file << "\n";
            }
            if (!section.empty()) {
                file << "[" << section << "]\n";
            }
            currentSection = section;
        }

        file << key << " = " << FormatValueForTOML(*cvar) << "\n";
    });

    if (!file.good()) {
        return Result<void>::Err(ErrorCode::DiskFull,
                                 std::string("Failed while writing config file: ") + filePath,
                                 duct::ErrorSubsystem::Core);
    }

    return Result<void>::Ok();
}

} // namespace duct::config
