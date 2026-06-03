#include "engine/core/config/cvar.h"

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

[[nodiscard]] std::string BuildConfigError(
    const char* filePath, std::size_t lineNumber, std::string_view message) {
    return std::string(filePath) + ":" + std::to_string(lineNumber) + ": " + std::string(message);
}

[[nodiscard]] Result<std::string> ParseTomlString(const std::string& value) {
    const std::string trimmed = Trim(value);
    if (trimmed.size() < 2U || trimmed.front() != '"' || trimmed.back() != '"') {
        return Result<std::string>::Err(ErrorCode::InvalidData, "expected quoted TOML string");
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
                return Result<std::string>::Err(ErrorCode::InvalidData, "unsupported string escape");
            }
            escaped = false;
            continue;
        }
        result.push_back(character);
    }

    if (escaped) {
        return Result<std::string>::Err(ErrorCode::InvalidData, "unterminated string escape");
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
    if (cvar == nullptr || cvar->GetName() == nullptr || cvar->GetName()[0] == '\0') {
        return Result<void>::Err(ErrorCode::InvalidData, "CVar registration requires a name");
    }

    const std::string name = cvar->GetName();
    if (cvars_.find(name) != cvars_.end()) {
        return Result<void>::Err(ErrorCode::InvalidData, "Duplicate CVar registration: " + name);
    }

    cvars_.emplace(name, cvar);
    orderedNames_.push_back(name);
    return Result<void>::Ok();
}

void CVarRegistry::Unregister(CVarBase* cvar) noexcept {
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
    if (name.empty()) {
        return Result<std::reference_wrapper<CVarBase>>::Err(
            ErrorCode::InvalidData, "CVar lookup requires a name");
    }

    const auto found = cvars_.find(std::string(name));
    if (found == cvars_.end()) {
        return Result<std::reference_wrapper<CVarBase>>::Err(
            ErrorCode::InvalidData, "CVar not found: " + std::string(name));
    }
    return Result<std::reference_wrapper<CVarBase>>::Ok(std::ref(*found->second));
}

auto CVarRegistry::Get(std::string_view name) const
    -> Result<std::reference_wrapper<const CVarBase>> {
    if (name.empty()) {
        return Result<std::reference_wrapper<const CVarBase>>::Err(
            ErrorCode::InvalidData, "CVar lookup requires a name");
    }

    const auto found = cvars_.find(std::string(name));
    if (found == cvars_.end()) {
        return Result<std::reference_wrapper<const CVarBase>>::Err(
            ErrorCode::InvalidData, "CVar not found: " + std::string(name));
    }
    return Result<std::reference_wrapper<const CVarBase>>::Ok(std::cref(*found->second));
}

std::size_t CVarRegistry::Count() const noexcept {
    return cvars_.size();
}

template <>
std::string CVar<int>::GetAsString() const {
    return std::to_string(*value_);
}

template <>
std::string CVar<float>::GetAsString() const {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%g", *value_);
    return std::string(buf);
}

template <>
std::string CVar<bool>::GetAsString() const {
    return *value_ ? "true" : "false";
}

template <>
std::string CVar<std::string>::GetAsString() const {
    return *value_;
}

template <>
std::string CVar<duct::math::float4>::GetAsString() const {
    char buf[256];
    std::snprintf(buf, sizeof(buf), "[%g, %g, %g, %g]", value_->x, value_->y, value_->z, value_->w);
    return std::string(buf);
}

template <>
Result<void> CVar<int>::SetFromString(const std::string& value) {
    const std::string trimmed = Trim(value);
    int parsed = 0;
    const char* begin = trimmed.data();
    const char* end = begin + trimmed.size();
    const auto [ptr, error] = std::from_chars(begin, end, parsed);
    if (error != std::errc{} || ptr != end) {
        DUCT_LOG_WARN(kLogCategory, "Failed to parse '%s' as int for CVar '%s'", value.c_str(), name_);
        return Result<void>::Err(ErrorCode::InvalidData, "invalid integer value for CVar: " + std::string(name_));
    }

    return Set(parsed);
}

template <>
Result<void> CVar<float>::SetFromString(const std::string& value) {
    const std::string trimmed = Trim(value);
    float parsed = 0.0F;
    const char* begin = trimmed.data();
    const char* end = begin + trimmed.size();
    const auto [ptr, error] = std::from_chars(begin, end, parsed);
    if (error != std::errc{} || ptr != end) {
        DUCT_LOG_WARN(kLogCategory, "Failed to parse '%s' as float for CVar '%s'", value.c_str(), name_);
        return Result<void>::Err(ErrorCode::InvalidData, "invalid float value for CVar: " + std::string(name_));
    }

    return Set(parsed);
}

template <>
Result<void> CVar<bool>::SetFromString(const std::string& value) {
    std::string lower = Trim(value);
    std::transform(lower.begin(), lower.end(), lower.begin(),
        [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

    if (lower == "true" || lower == "1" || lower == "yes" || lower == "on") {
        return Set(true);
    }
    if (lower == "false" || lower == "0" || lower == "no" || lower == "off") {
        return Set(false);
    }

    DUCT_LOG_WARN(kLogCategory, "Failed to parse '%s' as bool for CVar '%s'", value.c_str(), name_);
    return Result<void>::Err(ErrorCode::InvalidData, "invalid bool value for CVar: " + std::string(name_));
}

template <>
Result<void> CVar<std::string>::SetFromString(const std::string& value) {
    const std::string trimmed = Trim(value);
    if (!trimmed.empty() && trimmed.front() == '"') {
        Result<std::string> parsed = ParseTomlString(trimmed);
        if (parsed.IsErr()) {
            return Result<void>::Err(parsed.GetError(), std::string(parsed.GetMessage()));
        }
        return Set(parsed.Unwrap());
    }

    return Set(trimmed);
}

template <>
Result<void> CVar<duct::math::float4>::SetFromString(const std::string& value) {
    // Phase 0 supports only flat TOML arrays for float4 values: [x, y, z, w].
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

    if (!(stream >> open >> x >> comma0 >> y >> comma1 >> z >> comma2 >> w >> close)
        || open != '[' || comma0 != ',' || comma1 != ',' || comma2 != ',' || close != ']') {
        DUCT_LOG_WARN(
            kLogCategory, "Failed to parse '%s' as float4 for CVar '%s'", value.c_str(), name_);
        return Result<void>::Err(ErrorCode::InvalidData, "invalid float4 value for CVar: " + std::string(name_));
    }

    std::string trailing;
    if (stream >> trailing) {
        DUCT_LOG_WARN(
            kLogCategory, "Trailing data while parsing '%s' for CVar '%s'", value.c_str(), name_);
        return Result<void>::Err(ErrorCode::InvalidData, "trailing data after float4 CVar: " + std::string(name_));
    }

    return Set(duct::math::float4{x, y, z, w});
}

Result<void> LoadConfigFromTOML(const char* filePath) {
    std::ifstream file(filePath);
    if (!file.is_open()) {
        DUCT_LOG_WARN(kLogCategory, "Failed to open config file: %s", filePath);
        return Result<void>::Err(ErrorCode::FileNotFound, std::string("Failed to open config file: ") + filePath);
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
                    ErrorCode::FileCorrupted, BuildConfigError(filePath, lineNumber, "invalid TOML section"));
            }
            currentSection = line.substr(1, line.length() - 2);
            continue;
        }

        const auto eqPos = line.find('=');
        if (eqPos == std::string::npos) {
            return Result<void>::Err(
                ErrorCode::FileCorrupted, BuildConfigError(filePath, lineNumber, "expected key=value"));
        }

        const std::string key = Trim(std::string_view(line).substr(0, eqPos));
        const std::string value = Trim(std::string_view(line).substr(eqPos + 1U));
        if (key.empty() || value.empty()) {
            return Result<void>::Err(
                ErrorCode::FileCorrupted, BuildConfigError(filePath, lineNumber, "empty key or value"));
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
            Result<void> setResult = cvar.Unwrap().get().SetFromString(value);
            if (setResult.IsErr()) {
                return Result<void>::Err(setResult.GetError(),
                    BuildConfigError(filePath, lineNumber, setResult.GetMessage()));
            }
        } else {
            DUCT_LOG_DEBUG(kLogCategory, "Unknown CVar in config: %s", fullKey.c_str());
        }
    }

    if (file.bad()) {
        return Result<void>::Err(ErrorCode::Unknown, std::string("Failed while reading config file: ") + filePath);
    }

    return Result<void>::Ok();
}

Result<void> SaveConfigToTOML(const char* filePath) {
    std::ofstream file(filePath);
    if (!file.is_open()) {
        DUCT_LOG_WARN(kLogCategory, "Failed to open config file for writing: %s", filePath);
        return Result<void>::Err(ErrorCode::PermissionDenied,
            std::string("Failed to open config file for writing: ") + filePath);
    }

    std::string currentSection;

    CVarRegistry::Instance().ForEach([&](CVarBase* cvar) {
        if ((cvar->GetFlags() & CVarFlags::Archive) == CVarFlags::None) {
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
        return Result<void>::Err(ErrorCode::DiskFull, std::string("Failed while writing config file: ") + filePath);
    }

    return Result<void>::Ok();
}

} // namespace duct::config
