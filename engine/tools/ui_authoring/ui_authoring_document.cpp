#include "engine/tools/ui_authoring/ui_authoring_document.h"

#include "engine/core/error/error_code.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace duct::ui_authoring {

namespace {

enum class JsonKind : std::uint8_t {
    Object,
    Array,
    String,
    Number,
};

struct JsonValue {
    JsonKind kind = JsonKind::Object;
    std::vector<std::pair<std::string, JsonValue>> object;
    std::vector<JsonValue> array;
    std::string string;
    std::uint64_t number = 0;
};

class JsonParser {
  public:
    explicit JsonParser(std::string_view text) noexcept : text_(text) {}

    [[nodiscard]] auto Parse() -> Result<JsonValue> {
        SkipWhitespace();
        auto value = ParseValue();
        if (value.IsErr()) {
            return value;
        }
        SkipWhitespace();
        if (pos_ != text_.size()) {
            return Result<JsonValue>::Err(ErrorCode::InvalidData, "Unexpected trailing JSON data");
        }
        return value;
    }

  private:
    [[nodiscard]] auto ParseValue() -> Result<JsonValue> {
        SkipWhitespace();
        if (pos_ >= text_.size()) {
            return Result<JsonValue>::Err(ErrorCode::InvalidData, "Unexpected end of JSON");
        }
        const char c = text_[pos_];
        if (c == '{') {
            return ParseObject();
        }
        if (c == '[') {
            return ParseArray();
        }
        if (c == '"') {
            auto parsed = ParseString();
            if (parsed.IsErr()) {
                return Result<JsonValue>::Err(parsed.GetError(), std::string(parsed.GetMessage()));
            }
            JsonValue value;
            value.kind = JsonKind::String;
            value.string = std::move(parsed).Unwrap();
            return Result<JsonValue>::Ok(std::move(value));
        }
        if (std::isdigit(static_cast<unsigned char>(c)) != 0) {
            return ParseNumber();
        }
        return Result<JsonValue>::Err(ErrorCode::InvalidData, "Unsupported JSON value");
    }

    [[nodiscard]] auto ParseObject() -> Result<JsonValue> {
        JsonValue value;
        value.kind = JsonKind::Object;
        ++pos_;
        SkipWhitespace();
        if (Consume('}')) {
            return Result<JsonValue>::Ok(std::move(value));
        }

        while (true) {
            auto key = ParseString();
            if (key.IsErr()) {
                return Result<JsonValue>::Err(key.GetError(), std::string(key.GetMessage()));
            }
            SkipWhitespace();
            if (!Consume(':')) {
                return Result<JsonValue>::Err(ErrorCode::InvalidData,
                                              "Expected ':' after JSON object key");
            }
            auto child = ParseValue();
            if (child.IsErr()) {
                return child;
            }
            value.object.push_back({std::move(key).Unwrap(), std::move(child).Unwrap()});
            SkipWhitespace();
            if (Consume('}')) {
                break;
            }
            if (!Consume(',')) {
                return Result<JsonValue>::Err(ErrorCode::InvalidData,
                                              "Expected ',' or '}' in JSON object");
            }
            SkipWhitespace();
        }
        return Result<JsonValue>::Ok(std::move(value));
    }

    [[nodiscard]] auto ParseArray() -> Result<JsonValue> {
        JsonValue value;
        value.kind = JsonKind::Array;
        ++pos_;
        SkipWhitespace();
        if (Consume(']')) {
            return Result<JsonValue>::Ok(std::move(value));
        }

        while (true) {
            auto child = ParseValue();
            if (child.IsErr()) {
                return child;
            }
            value.array.push_back(std::move(child).Unwrap());
            SkipWhitespace();
            if (Consume(']')) {
                break;
            }
            if (!Consume(',')) {
                return Result<JsonValue>::Err(ErrorCode::InvalidData,
                                              "Expected ',' or ']' in JSON array");
            }
        }
        return Result<JsonValue>::Ok(std::move(value));
    }

    [[nodiscard]] auto ParseString() -> Result<std::string> {
        if (!Consume('"')) {
            return Result<std::string>::Err(ErrorCode::InvalidData, "Expected JSON string");
        }
        std::string result;
        while (pos_ < text_.size()) {
            const char c = text_[pos_++];
            if (c == '"') {
                return Result<std::string>::Ok(std::move(result));
            }
            if (c == '\\') {
                if (pos_ >= text_.size()) {
                    return Result<std::string>::Err(ErrorCode::InvalidData,
                                                    "Unterminated JSON escape");
                }
                const char escaped = text_[pos_++];
                switch (escaped) {
                case '"':
                case '\\':
                case '/':
                    result.push_back(escaped);
                    break;
                case 'b':
                    result.push_back('\b');
                    break;
                case 'f':
                    result.push_back('\f');
                    break;
                case 'n':
                    result.push_back('\n');
                    break;
                case 'r':
                    result.push_back('\r');
                    break;
                case 't':
                    result.push_back('\t');
                    break;
                default:
                    return Result<std::string>::Err(ErrorCode::InvalidData,
                                                    "Unsupported JSON string escape");
                }
                continue;
            }
            if (static_cast<unsigned char>(c) < 0x20U) {
                return Result<std::string>::Err(ErrorCode::InvalidData,
                                                "Control character in JSON string");
            }
            result.push_back(c);
        }
        return Result<std::string>::Err(ErrorCode::InvalidData, "Unterminated JSON string");
    }

    [[nodiscard]] auto ParseNumber() -> Result<JsonValue> {
        const std::size_t begin = pos_;
        while (pos_ < text_.size() && std::isdigit(static_cast<unsigned char>(text_[pos_])) != 0) {
            ++pos_;
        }
        std::uint64_t parsed = 0;
        const auto number = text_.substr(begin, pos_ - begin);
        const auto* first = number.data();
        const auto* last = first + number.size();
        const auto [ptr, ec] = std::from_chars(first, last, parsed);
        if (ec != std::errc{} || ptr != last) {
            return Result<JsonValue>::Err(ErrorCode::InvalidData, "Invalid JSON number");
        }
        JsonValue value;
        value.kind = JsonKind::Number;
        value.number = parsed;
        return Result<JsonValue>::Ok(std::move(value));
    }

    void SkipWhitespace() noexcept {
        while (pos_ < text_.size()) {
            const char c = text_[pos_];
            if (c != ' ' && c != '\t' && c != '\n' && c != '\r') {
                return;
            }
            ++pos_;
        }
    }

    [[nodiscard]] bool Consume(char expected) noexcept {
        if (pos_ < text_.size() && text_[pos_] == expected) {
            ++pos_;
            return true;
        }
        return false;
    }

    std::string_view text_;
    std::size_t pos_ = 0;
};

[[nodiscard]] auto FindMember(const JsonValue& object, std::string_view key) -> const JsonValue* {
    if (object.kind != JsonKind::Object) {
        return nullptr;
    }
    for (const auto& [memberKey, memberValue] : object.object) {
        if (memberKey == key) {
            return &memberValue;
        }
    }
    return nullptr;
}

[[nodiscard]] auto RequireMember(const JsonValue& object, std::string_view key)
    -> Result<const JsonValue*> {
    const JsonValue* value = FindMember(object, key);
    if (value == nullptr) {
        return Result<const JsonValue*>::Err(ErrorCode::InvalidData,
                                             "Missing required field '" + std::string(key) + "'");
    }
    return Result<const JsonValue*>::Ok(value);
}

[[nodiscard]] auto RequireString(const JsonValue& object, std::string_view key)
    -> Result<std::string> {
    auto value = RequireMember(object, key);
    if (value.IsErr()) {
        return Result<std::string>::Err(value.GetError(), std::string(value.GetMessage()));
    }
    const JsonValue* json = value.Unwrap();
    if (json->kind != JsonKind::String) {
        return Result<std::string>::Err(ErrorCode::InvalidData,
                                        "Field '" + std::string(key) + "' must be a string");
    }
    return Result<std::string>::Ok(json->string);
}

[[nodiscard]] auto RequireU32(const JsonValue& object, std::string_view key)
    -> Result<std::uint32_t> {
    auto value = RequireMember(object, key);
    if (value.IsErr()) {
        return Result<std::uint32_t>::Err(value.GetError(), std::string(value.GetMessage()));
    }
    const JsonValue* json = value.Unwrap();
    if (json->kind != JsonKind::Number ||
        json->number > std::numeric_limits<std::uint32_t>::max()) {
        return Result<std::uint32_t>::Err(ErrorCode::InvalidData,
                                          "Field '" + std::string(key) + "' must be a u32 number");
    }
    return Result<std::uint32_t>::Ok(static_cast<std::uint32_t>(json->number));
}

[[nodiscard]] auto EscapeJsonString(std::string_view text) -> std::string {
    std::string escaped;
    escaped.reserve(text.size() + 8U);
    for (const char c : text) {
        switch (c) {
        case '"':
            escaped += "\\\"";
            break;
        case '\\':
            escaped += "\\\\";
            break;
        case '\b':
            escaped += "\\b";
            break;
        case '\f':
            escaped += "\\f";
            break;
        case '\n':
            escaped += "\\n";
            break;
        case '\r':
            escaped += "\\r";
            break;
        case '\t':
            escaped += "\\t";
            break;
        default:
            escaped.push_back(c);
            break;
        }
    }
    return escaped;
}

void AddIssue(UiValidationReport& report, UiValidationSeverity severity, std::string path,
              std::string message) {
    report.issues.push_back(UiValidationIssue{
        .severity = severity,
        .path = std::move(path),
        .message = std::move(message),
    });
}

[[nodiscard]] auto ContainsState(const std::vector<UiButtonState>& states,
                                 UiButtonState state) noexcept -> bool {
    return std::find(states.begin(), states.end(), state) != states.end();
}

} // namespace

auto UiValidationReport::HasErrors() const noexcept -> bool {
    return std::any_of(issues.begin(), issues.end(), [](const UiValidationIssue& issue) {
        return issue.severity == UiValidationSeverity::Error;
    });
}

auto ToString(UiPublishState value) noexcept -> std::string_view {
    switch (value) {
    case UiPublishState::Draft:
        return "Draft";
    case UiPublishState::Approved:
        return "Approved";
    case UiPublishState::Deprecated:
        return "Deprecated";
    }
    return "Draft";
}

auto ToString(UiButtonVariant value) noexcept -> std::string_view {
    switch (value) {
    case UiButtonVariant::Primary:
        return "Primary";
    case UiButtonVariant::Secondary:
        return "Secondary";
    case UiButtonVariant::Danger:
        return "Danger";
    case UiButtonVariant::Ghost:
        return "Ghost";
    }
    return "Secondary";
}

auto ToString(UiButtonState value) noexcept -> std::string_view {
    switch (value) {
    case UiButtonState::Idle:
        return "Idle";
    case UiButtonState::Hovered:
        return "Hovered";
    case UiButtonState::Pressed:
        return "Pressed";
    case UiButtonState::Disabled:
        return "Disabled";
    case UiButtonState::Selected:
        return "Selected";
    case UiButtonState::Focused:
        return "Focused";
    }
    return "Idle";
}

auto ToString(UiValidationSeverity value) noexcept -> std::string_view {
    switch (value) {
    case UiValidationSeverity::Info:
        return "Info";
    case UiValidationSeverity::Warning:
        return "Warning";
    case UiValidationSeverity::Error:
        return "Error";
    }
    return "Error";
}

auto ParseUiPublishState(std::string_view text) -> Result<UiPublishState> {
    if (text == "Draft") {
        return Result<UiPublishState>::Ok(UiPublishState::Draft);
    }
    if (text == "Approved") {
        return Result<UiPublishState>::Ok(UiPublishState::Approved);
    }
    if (text == "Deprecated") {
        return Result<UiPublishState>::Ok(UiPublishState::Deprecated);
    }
    return Result<UiPublishState>::Err(ErrorCode::InvalidData,
                                       "Unknown publishState '" + std::string(text) + "'");
}

auto ParseUiButtonVariant(std::string_view text) -> Result<UiButtonVariant> {
    if (text == "Primary") {
        return Result<UiButtonVariant>::Ok(UiButtonVariant::Primary);
    }
    if (text == "Secondary") {
        return Result<UiButtonVariant>::Ok(UiButtonVariant::Secondary);
    }
    if (text == "Danger") {
        return Result<UiButtonVariant>::Ok(UiButtonVariant::Danger);
    }
    if (text == "Ghost") {
        return Result<UiButtonVariant>::Ok(UiButtonVariant::Ghost);
    }
    return Result<UiButtonVariant>::Err(ErrorCode::InvalidData,
                                        "Unknown button variant '" + std::string(text) + "'");
}

auto ParseUiButtonState(std::string_view text) -> Result<UiButtonState> {
    if (text == "Idle") {
        return Result<UiButtonState>::Ok(UiButtonState::Idle);
    }
    if (text == "Hovered") {
        return Result<UiButtonState>::Ok(UiButtonState::Hovered);
    }
    if (text == "Pressed") {
        return Result<UiButtonState>::Ok(UiButtonState::Pressed);
    }
    if (text == "Disabled") {
        return Result<UiButtonState>::Ok(UiButtonState::Disabled);
    }
    if (text == "Selected") {
        return Result<UiButtonState>::Ok(UiButtonState::Selected);
    }
    if (text == "Focused") {
        return Result<UiButtonState>::Ok(UiButtonState::Focused);
    }
    return Result<UiButtonState>::Err(ErrorCode::InvalidData,
                                      "Unknown button state '" + std::string(text) + "'");
}

auto CreateDefaultButtonComponentDocument(std::string_view name) -> Result<UiAuthoringDocument> {
    if (name.empty()) {
        return Result<UiAuthoringDocument>::Err(ErrorCode::InvalidData,
                                                "Button component name is required");
    }

    UiAuthoringDocument document;
    document.assetId = core::GenerateAssetIdV4();
    document.name = std::string(name);
    document.component.button.label = std::string(name);
    document.component.button.variant = UiButtonVariant::Secondary;
    document.component.button.states = {
        UiButtonState::Idle,     UiButtonState::Hovered,  UiButtonState::Pressed,
        UiButtonState::Disabled, UiButtonState::Selected, UiButtonState::Focused,
    };
    return Result<UiAuthoringDocument>::Ok(std::move(document));
}

auto ValidateUiAuthoringDocument(const UiAuthoringDocument& document) -> UiValidationReport {
    UiValidationReport report;

    if (document.schemaVersion != kDuctWidgetSchemaVersion) {
        AddIssue(report, UiValidationSeverity::Error, "/schemaVersion",
                 "Only .ductwidget schemaVersion 1 is supported");
    }
    if (document.documentKind != UiDocumentKind::Component) {
        AddIssue(report, UiValidationSeverity::Error, "/documentKind",
                 "Only Component documents are supported");
    }
    if (document.assetId.IsNull()) {
        AddIssue(report, UiValidationSeverity::Error, "/assetId", "AssetId must not be null");
    }
    if (document.name.empty()) {
        AddIssue(report, UiValidationSeverity::Error, "/name", "Component name is required");
    }
    if (document.component.type != UiComponentType::Button) {
        AddIssue(report, UiValidationSeverity::Error, "/component/type",
                 "Only Button components are supported");
    }
    if (document.component.button.label.empty()) {
        AddIssue(report, UiValidationSeverity::Error, "/component/label",
                 "Button label is required");
    }

    std::array<bool, 6> seen{};
    for (const UiButtonState state : document.component.button.states) {
        const auto index = static_cast<std::size_t>(state);
        if (index >= seen.size()) {
            AddIssue(report, UiValidationSeverity::Error, "/component/states",
                     "Button state enum is out of range");
            continue;
        }
        if (seen[index]) {
            AddIssue(report, UiValidationSeverity::Error, "/component/states",
                     "Button state '" + std::string(ToString(state)) + "' is duplicated");
        }
        seen[index] = true;
    }

    if (!ContainsState(document.component.button.states, UiButtonState::Idle)) {
        AddIssue(report, UiValidationSeverity::Error, "/component/states",
                 "Button state coverage requires Idle");
    }
    if (!ContainsState(document.component.button.states, UiButtonState::Disabled)) {
        AddIssue(report, UiValidationSeverity::Error, "/component/states",
                 "Button state coverage requires Disabled");
    }
    if (!ContainsState(document.component.button.states, UiButtonState::Focused)) {
        AddIssue(report, UiValidationSeverity::Warning, "/component/states",
                 "Button state coverage should include Focused");
    }

    return report;
}

auto ParseDuctWidget(std::span<const std::byte> bytes) -> Result<UiAuthoringDocument> {
    if (bytes.empty()) {
        return Result<UiAuthoringDocument>::Err(ErrorCode::InvalidData,
                                                ".ductwidget file is empty");
    }
    const auto* text = reinterpret_cast<const char*>(bytes.data());
    JsonParser parser{std::string_view{text, bytes.size()}};
    auto root = parser.Parse();
    if (root.IsErr()) {
        return Result<UiAuthoringDocument>::Err(root.GetError(), std::string(root.GetMessage()));
    }
    const JsonValue& json = root.Unwrap();
    if (json.kind != JsonKind::Object) {
        return Result<UiAuthoringDocument>::Err(ErrorCode::InvalidData,
                                                ".ductwidget root must be an object");
    }

    auto schemaVersion = RequireU32(json, "schemaVersion");
    if (schemaVersion.IsErr()) {
        return Result<UiAuthoringDocument>::Err(schemaVersion.GetError(),
                                                std::string(schemaVersion.GetMessage()));
    }
    if (schemaVersion.Unwrap() != kDuctWidgetSchemaVersion) {
        return Result<UiAuthoringDocument>::Err(ErrorCode::InvalidData,
                                                "Unsupported .ductwidget schemaVersion " +
                                                    std::to_string(schemaVersion.Unwrap()));
    }

    auto documentKind = RequireString(json, "documentKind");
    if (documentKind.IsErr()) {
        return Result<UiAuthoringDocument>::Err(documentKind.GetError(),
                                                std::string(documentKind.GetMessage()));
    }
    if (documentKind.Unwrap() != "Component") {
        return Result<UiAuthoringDocument>::Err(
            ErrorCode::InvalidData, "Only Component .ductwidget documents are supported");
    }

    auto assetIdText = RequireString(json, "assetId");
    if (assetIdText.IsErr()) {
        return Result<UiAuthoringDocument>::Err(assetIdText.GetError(),
                                                std::string(assetIdText.GetMessage()));
    }
    auto assetId = core::ParseAssetId(assetIdText.Unwrap());
    if (assetId.IsErr()) {
        return Result<UiAuthoringDocument>::Err(
            assetId.GetError(), "Invalid assetId: " + std::string(assetId.GetMessage()));
    }
    if (assetId.Unwrap().IsNull()) {
        return Result<UiAuthoringDocument>::Err(ErrorCode::InvalidData, "assetId must not be null");
    }

    auto name = RequireString(json, "name");
    if (name.IsErr()) {
        return Result<UiAuthoringDocument>::Err(name.GetError(), std::string(name.GetMessage()));
    }
    auto publishStateText = RequireString(json, "publishState");
    if (publishStateText.IsErr()) {
        return Result<UiAuthoringDocument>::Err(publishStateText.GetError(),
                                                std::string(publishStateText.GetMessage()));
    }
    auto publishState = ParseUiPublishState(publishStateText.Unwrap());
    if (publishState.IsErr()) {
        return Result<UiAuthoringDocument>::Err(publishState.GetError(),
                                                std::string(publishState.GetMessage()));
    }

    auto componentValue = RequireMember(json, "component");
    if (componentValue.IsErr()) {
        return Result<UiAuthoringDocument>::Err(componentValue.GetError(),
                                                std::string(componentValue.GetMessage()));
    }
    const JsonValue& component = *componentValue.Unwrap();
    if (component.kind != JsonKind::Object) {
        return Result<UiAuthoringDocument>::Err(ErrorCode::InvalidData,
                                                "Field 'component' must be an object");
    }
    auto componentType = RequireString(component, "type");
    if (componentType.IsErr()) {
        return Result<UiAuthoringDocument>::Err(componentType.GetError(),
                                                std::string(componentType.GetMessage()));
    }
    if (componentType.Unwrap() != "Button") {
        return Result<UiAuthoringDocument>::Err(ErrorCode::InvalidData,
                                                "Only Button components are supported");
    }
    auto variantText = RequireString(component, "variant");
    if (variantText.IsErr()) {
        return Result<UiAuthoringDocument>::Err(variantText.GetError(),
                                                std::string(variantText.GetMessage()));
    }
    auto variant = ParseUiButtonVariant(variantText.Unwrap());
    if (variant.IsErr()) {
        return Result<UiAuthoringDocument>::Err(variant.GetError(),
                                                std::string(variant.GetMessage()));
    }
    auto label = RequireString(component, "label");
    if (label.IsErr()) {
        return Result<UiAuthoringDocument>::Err(label.GetError(), std::string(label.GetMessage()));
    }

    auto statesValue = RequireMember(component, "states");
    if (statesValue.IsErr()) {
        return Result<UiAuthoringDocument>::Err(statesValue.GetError(),
                                                std::string(statesValue.GetMessage()));
    }
    if (statesValue.Unwrap()->kind != JsonKind::Array) {
        return Result<UiAuthoringDocument>::Err(ErrorCode::InvalidData,
                                                "Field 'states' must be an array");
    }

    UiAuthoringDocument document;
    document.assetId = assetId.Unwrap();
    document.name = std::move(name).Unwrap();
    document.publishState = publishState.Unwrap();
    document.component.button.variant = variant.Unwrap();
    document.component.button.label = std::move(label).Unwrap();

    for (const JsonValue& stateValue : statesValue.Unwrap()->array) {
        if (stateValue.kind != JsonKind::String) {
            return Result<UiAuthoringDocument>::Err(ErrorCode::InvalidData,
                                                    "Every button state must be a string");
        }
        auto state = ParseUiButtonState(stateValue.string);
        if (state.IsErr()) {
            return Result<UiAuthoringDocument>::Err(state.GetError(),
                                                    std::string(state.GetMessage()));
        }
        document.component.button.states.push_back(state.Unwrap());
    }

    return Result<UiAuthoringDocument>::Ok(std::move(document));
}

auto WriteDuctWidget(const UiAuthoringDocument& document) -> Result<std::vector<std::byte>> {
    auto validation = ValidateUiAuthoringDocument(document);
    if (validation.HasErrors()) {
        return Result<std::vector<std::byte>>::Err(ErrorCode::InvalidData,
                                                   "Cannot write invalid .ductwidget: " +
                                                       validation.issues.front().message);
    }

    std::ostringstream out;
    out << "{\n";
    out << "  \"schemaVersion\": " << kDuctWidgetSchemaVersion << ",\n";
    out << "  \"documentKind\": \"Component\",\n";
    out << "  \"assetId\": \"" << core::FormatGuid(document.assetId) << "\",\n";
    out << "  \"name\": \"" << EscapeJsonString(document.name) << "\",\n";
    out << "  \"publishState\": \"" << ToString(document.publishState) << "\",\n";
    out << "  \"component\": {\n";
    out << "    \"type\": \"Button\",\n";
    out << "    \"variant\": \"" << ToString(document.component.button.variant) << "\",\n";
    out << "    \"label\": \"" << EscapeJsonString(document.component.button.label) << "\",\n";
    out << "    \"states\": [";
    for (std::size_t i = 0; i < document.component.button.states.size(); ++i) {
        if (i != 0U) {
            out << ", ";
        }
        out << "\"" << ToString(document.component.button.states[i]) << "\"";
    }
    out << "]\n";
    out << "  }\n";
    out << "}\n";

    const std::string text = out.str();
    std::vector<std::byte> bytes(text.size());
    std::transform(text.begin(), text.end(), bytes.begin(),
                   [](char c) { return static_cast<std::byte>(c); });
    return Result<std::vector<std::byte>>::Ok(std::move(bytes));
}

} // namespace duct::ui_authoring
