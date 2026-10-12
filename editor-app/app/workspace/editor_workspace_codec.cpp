#include "editor_workspace_codec.h"

#include "editor_pane_registry.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/io/atomic_file.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <functional>
#include <initializer_list>
#include <iomanip>
#include <limits>
#include <optional>
#include <sstream>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

namespace duct::editor::workspace {

namespace {

constexpr std::string_view kSchema = "duct.editor.workspace.layout";
constexpr std::uint32_t kSchemaVersion = 7U;
constexpr std::size_t kMaximumJsonDepth = 128U;
constexpr std::size_t kMaximumJsonValues = 65'536U;
constexpr std::uintmax_t kMaximumFileBytes = 16U * 1024U * 1024U;

template <typename Value>
[[nodiscard]] auto CodecError(std::string message, ErrorCode code = ErrorCode::InvalidData)
    -> Result<Value> {
    return Result<Value>::Err(code, std::move(message), ErrorSubsystem::Editor);
}

struct JsonValue;
using JsonArray = std::vector<JsonValue>;
using JsonObject = std::vector<std::pair<std::string, JsonValue>>;

struct JsonValue {
    using Data = std::variant<std::nullptr_t, bool, double, std::string, JsonArray, JsonObject>;
    Data data = nullptr;
};

[[nodiscard]] auto JsonString(std::string value) -> JsonValue {
    return {.data = std::move(value)};
}

[[nodiscard]] auto JsonNumber(double value) -> JsonValue {
    return {.data = value};
}

[[nodiscard]] auto JsonBool(bool value) -> JsonValue {
    return {.data = value};
}

[[nodiscard]] auto JsonArrayValue(JsonArray value) -> JsonValue {
    return {.data = std::move(value)};
}

[[nodiscard]] auto JsonObjectValue(JsonObject value) -> JsonValue {
    return {.data = std::move(value)};
}

[[nodiscard]] auto BottomCoverageName(BottomStripCoverage coverage) -> Result<std::string_view> {
    switch (coverage) {
    case BottomStripCoverage::Main:
        return Result<std::string_view>::Ok("main");
    case BottomStripCoverage::LeftAndMain:
        return Result<std::string_view>::Ok("left_and_main");
    case BottomStripCoverage::MainAndRight:
        return Result<std::string_view>::Ok("main_and_right");
    case BottomStripCoverage::Full:
        return Result<std::string_view>::Ok("full");
    }
    return CodecError<std::string_view>("Editor Workspace Bottom Strip coverage is unsupported");
}

[[nodiscard]] auto ParseBottomCoverage(std::string_view name) -> Result<BottomStripCoverage> {
    if (name == "main") {
        return Result<BottomStripCoverage>::Ok(BottomStripCoverage::Main);
    }
    if (name == "left_and_main") {
        return Result<BottomStripCoverage>::Ok(BottomStripCoverage::LeftAndMain);
    }
    if (name == "main_and_right") {
        return Result<BottomStripCoverage>::Ok(BottomStripCoverage::MainAndRight);
    }
    if (name == "full") {
        return Result<BottomStripCoverage>::Ok(BottomStripCoverage::Full);
    }
    return CodecError<BottomStripCoverage>("Editor Workspace Bottom Strip coverage is unsupported");
}

[[nodiscard]] auto ContainerName(Container container) -> Result<std::string_view> {
    switch (container) {
    case Container::MainWorkArea:
        return Result<std::string_view>::Ok("main_work_area");
    case Container::LeftSide:
        return Result<std::string_view>::Ok("left_side");
    case Container::RightSide:
        return Result<std::string_view>::Ok("right_side");
    case Container::BottomStrip:
        return Result<std::string_view>::Ok("bottom_strip");
    }
    return CodecError<std::string_view>("Editor Workspace recovery container is unsupported");
}

[[nodiscard]] auto ParseContainer(std::string_view name) -> Result<Container> {
    if (name == "main_work_area") {
        return Result<Container>::Ok(Container::MainWorkArea);
    }
    if (name == "left_side") {
        return Result<Container>::Ok(Container::LeftSide);
    }
    if (name == "right_side") {
        return Result<Container>::Ok(Container::RightSide);
    }
    if (name == "bottom_strip") {
        return Result<Container>::Ok(Container::BottomStrip);
    }
    return CodecError<Container>("Editor Workspace recovery container is unsupported");
}

[[nodiscard]] auto SplitAxisName(SplitAxis axis) -> Result<std::string_view> {
    switch (axis) {
    case SplitAxis::LeftRight:
        return Result<std::string_view>::Ok("left_right");
    case SplitAxis::TopBottom:
        return Result<std::string_view>::Ok("top_bottom");
    }
    return CodecError<std::string_view>("Editor Workspace split axis is unsupported");
}

[[nodiscard]] auto ParseSplitAxis(std::string_view name) -> Result<SplitAxis> {
    if (name == "left_right") {
        return Result<SplitAxis>::Ok(SplitAxis::LeftRight);
    }
    if (name == "top_bottom") {
        return Result<SplitAxis>::Ok(SplitAxis::TopBottom);
    }
    return CodecError<SplitAxis>("Editor Workspace split axis is unsupported");
}

[[nodiscard]] auto SplitPlacementName(SplitPlacement placement) -> Result<std::string_view> {
    switch (placement) {
    case SplitPlacement::Before:
        return Result<std::string_view>::Ok("before");
    case SplitPlacement::After:
        return Result<std::string_view>::Ok("after");
    }
    return CodecError<std::string_view>("Editor Workspace split placement is unsupported");
}

[[nodiscard]] auto ParseSplitPlacement(std::string_view name) -> Result<SplitPlacement> {
    if (name == "before") {
        return Result<SplitPlacement>::Ok(SplitPlacement::Before);
    }
    if (name == "after") {
        return Result<SplitPlacement>::Ok(SplitPlacement::After);
    }
    return CodecError<SplitPlacement>("Editor Workspace split placement is unsupported");
}

void AppendUtf8(std::string& output, std::uint32_t codePoint) {
    if (codePoint <= 0x7FU) {
        output.push_back(static_cast<char>(codePoint));
    } else if (codePoint <= 0x7FFU) {
        output.push_back(static_cast<char>(0xC0U | (codePoint >> 6U)));
        output.push_back(static_cast<char>(0x80U | (codePoint & 0x3FU)));
    } else if (codePoint <= 0xFFFFU) {
        output.push_back(static_cast<char>(0xE0U | (codePoint >> 12U)));
        output.push_back(static_cast<char>(0x80U | ((codePoint >> 6U) & 0x3FU)));
        output.push_back(static_cast<char>(0x80U | (codePoint & 0x3FU)));
    } else {
        output.push_back(static_cast<char>(0xF0U | (codePoint >> 18U)));
        output.push_back(static_cast<char>(0x80U | ((codePoint >> 12U) & 0x3FU)));
        output.push_back(static_cast<char>(0x80U | ((codePoint >> 6U) & 0x3FU)));
        output.push_back(static_cast<char>(0x80U | (codePoint & 0x3FU)));
    }
}

class JsonParser final {
  public:
    explicit JsonParser(std::string_view input) : input_(input) {}

    [[nodiscard]] auto Parse() -> Result<JsonValue> {
        DUCT_TRY_ASSIGN(auto value, ParseValue(0U));
        SkipWhitespace();
        if (position_ != input_.size()) {
            return CodecError<JsonValue>("Editor Workspace JSON has trailing content");
        }
        return Result<JsonValue>::Ok(std::move(value));
    }

  private:
    [[nodiscard]] auto ParseValue(std::size_t depth) -> Result<JsonValue> {
        if (depth > kMaximumJsonDepth || ++valueCount_ > kMaximumJsonValues) {
            return CodecError<JsonValue>("Editor Workspace JSON exceeds structural limits");
        }
        SkipWhitespace();
        if (position_ >= input_.size()) {
            return CodecError<JsonValue>("Editor Workspace JSON ended before a value");
        }
        switch (input_[position_]) {
        case '{':
            return ParseObject(depth + 1U);
        case '[':
            return ParseArray(depth + 1U);
        case '"': {
            DUCT_TRY_ASSIGN(auto value, ParseString());
            return Result<JsonValue>::Ok(JsonString(std::move(value)));
        }
        case 't':
            return ParseLiteral("true", JsonBool(true));
        case 'f':
            return ParseLiteral("false", JsonBool(false));
        case 'n':
            return ParseLiteral("null", JsonValue{});
        default:
            return ParseNumber();
        }
    }

    [[nodiscard]] auto ParseObject(std::size_t depth) -> Result<JsonValue> {
        ++position_;
        JsonObject object;
        std::unordered_set<std::string> keys;
        SkipWhitespace();
        if (Consume('}')) {
            return Result<JsonValue>::Ok(JsonObjectValue(std::move(object)));
        }
        while (true) {
            SkipWhitespace();
            if (position_ >= input_.size() || input_[position_] != '"') {
                return CodecError<JsonValue>("Editor Workspace JSON object requires a key");
            }
            DUCT_TRY_ASSIGN(auto key, ParseString());
            if (!keys.insert(key).second) {
                return CodecError<JsonValue>("Editor Workspace JSON contains a duplicate key");
            }
            SkipWhitespace();
            if (!Consume(':')) {
                return CodecError<JsonValue>("Editor Workspace JSON object requires ':'");
            }
            DUCT_TRY_ASSIGN(auto value, ParseValue(depth));
            object.emplace_back(std::move(key), std::move(value));
            SkipWhitespace();
            if (Consume('}')) {
                break;
            }
            if (!Consume(',')) {
                return CodecError<JsonValue>("Editor Workspace JSON object requires ','");
            }
        }
        return Result<JsonValue>::Ok(JsonObjectValue(std::move(object)));
    }

    [[nodiscard]] auto ParseArray(std::size_t depth) -> Result<JsonValue> {
        ++position_;
        JsonArray array;
        SkipWhitespace();
        if (Consume(']')) {
            return Result<JsonValue>::Ok(JsonArrayValue(std::move(array)));
        }
        while (true) {
            DUCT_TRY_ASSIGN(auto value, ParseValue(depth));
            array.push_back(std::move(value));
            SkipWhitespace();
            if (Consume(']')) {
                break;
            }
            if (!Consume(',')) {
                return CodecError<JsonValue>("Editor Workspace JSON array requires ','");
            }
        }
        return Result<JsonValue>::Ok(JsonArrayValue(std::move(array)));
    }

    [[nodiscard]] auto ParseString() -> Result<std::string> {
        ++position_;
        std::string output;
        while (position_ < input_.size()) {
            const unsigned char byte = static_cast<unsigned char>(input_[position_++]);
            if (byte == '"') {
                return Result<std::string>::Ok(std::move(output));
            }
            if (byte < 0x20U) {
                return CodecError<std::string>(
                    "Editor Workspace JSON string contains a control character");
            }
            if (byte != '\\') {
                output.push_back(static_cast<char>(byte));
                continue;
            }
            if (position_ >= input_.size()) {
                return CodecError<std::string>("Editor Workspace JSON string escape is incomplete");
            }
            const char escaped = input_[position_++];
            switch (escaped) {
            case '"':
            case '\\':
            case '/':
                output.push_back(escaped);
                break;
            case 'b':
                output.push_back('\b');
                break;
            case 'f':
                output.push_back('\f');
                break;
            case 'n':
                output.push_back('\n');
                break;
            case 'r':
                output.push_back('\r');
                break;
            case 't':
                output.push_back('\t');
                break;
            case 'u': {
                DUCT_TRY_ASSIGN(auto codePoint, ParseHexCodeUnit());
                if (codePoint >= 0xD800U && codePoint <= 0xDBFFU) {
                    if (position_ + 2U > input_.size() || input_.substr(position_, 2U) != "\\u") {
                        return CodecError<std::string>(
                            "Editor Workspace JSON high surrogate has no pair");
                    }
                    position_ += 2U;
                    DUCT_TRY_ASSIGN(auto low, ParseHexCodeUnit());
                    if (low < 0xDC00U || low > 0xDFFFU) {
                        return CodecError<std::string>(
                            "Editor Workspace JSON surrogate pair is invalid");
                    }
                    codePoint = 0x10000U + ((codePoint - 0xD800U) << 10U) + (low - 0xDC00U);
                } else if (codePoint >= 0xDC00U && codePoint <= 0xDFFFU) {
                    return CodecError<std::string>(
                        "Editor Workspace JSON contains an unpaired low surrogate");
                }
                AppendUtf8(output, codePoint);
                break;
            }
            default:
                return CodecError<std::string>("Editor Workspace JSON string escape is invalid");
            }
        }
        return CodecError<std::string>("Editor Workspace JSON string is unterminated");
    }

    [[nodiscard]] auto ParseHexCodeUnit() -> Result<std::uint32_t> {
        if (position_ + 4U > input_.size()) {
            return CodecError<std::uint32_t>("Editor Workspace JSON Unicode escape is incomplete");
        }
        std::uint32_t value = 0;
        for (std::size_t index = 0; index < 4U; ++index) {
            const char digit = input_[position_++];
            value <<= 4U;
            if (digit >= '0' && digit <= '9') {
                value += static_cast<std::uint32_t>(digit - '0');
            } else if (digit >= 'a' && digit <= 'f') {
                value += static_cast<std::uint32_t>(digit - 'a' + 10);
            } else if (digit >= 'A' && digit <= 'F') {
                value += static_cast<std::uint32_t>(digit - 'A' + 10);
            } else {
                return CodecError<std::uint32_t>("Editor Workspace JSON Unicode escape is invalid");
            }
        }
        return Result<std::uint32_t>::Ok(value);
    }

    [[nodiscard]] auto ParseNumber() -> Result<JsonValue> {
        const auto start = position_;
        if (Consume('-') && position_ >= input_.size()) {
            return CodecError<JsonValue>("Editor Workspace JSON number is incomplete");
        }
        if (Consume('0')) {
            if (position_ < input_.size() && input_[position_] >= '0' && input_[position_] <= '9') {
                return CodecError<JsonValue>("Editor Workspace JSON number has a leading zero");
            }
        } else {
            if (position_ >= input_.size() || input_[position_] < '1' || input_[position_] > '9') {
                return CodecError<JsonValue>("Editor Workspace JSON value is invalid");
            }
            while (position_ < input_.size() && input_[position_] >= '0' &&
                   input_[position_] <= '9') {
                ++position_;
            }
        }
        if (Consume('.')) {
            const auto fractionStart = position_;
            while (position_ < input_.size() && input_[position_] >= '0' &&
                   input_[position_] <= '9') {
                ++position_;
            }
            if (position_ == fractionStart) {
                return CodecError<JsonValue>("Editor Workspace JSON fraction is incomplete");
            }
        }
        if (position_ < input_.size() && (input_[position_] == 'e' || input_[position_] == 'E')) {
            ++position_;
            if (position_ < input_.size() &&
                (input_[position_] == '+' || input_[position_] == '-')) {
                ++position_;
            }
            const auto exponentStart = position_;
            while (position_ < input_.size() && input_[position_] >= '0' &&
                   input_[position_] <= '9') {
                ++position_;
            }
            if (position_ == exponentStart) {
                return CodecError<JsonValue>("Editor Workspace JSON exponent is incomplete");
            }
        }
        double value = 0.0;
        const auto text = input_.substr(start, position_ - start);
        const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value,
                                                  std::chars_format::general);
        if (error != std::errc{} || end != text.data() + text.size() || !std::isfinite(value)) {
            return CodecError<JsonValue>("Editor Workspace JSON number is out of range");
        }
        return Result<JsonValue>::Ok(JsonNumber(value));
    }

    [[nodiscard]] auto ParseLiteral(std::string_view literal, JsonValue value)
        -> Result<JsonValue> {
        if (input_.substr(position_, literal.size()) != literal) {
            return CodecError<JsonValue>("Editor Workspace JSON literal is invalid");
        }
        position_ += literal.size();
        return Result<JsonValue>::Ok(std::move(value));
    }

    void SkipWhitespace() {
        while (position_ < input_.size() &&
               (input_[position_] == ' ' || input_[position_] == '\t' ||
                input_[position_] == '\r' || input_[position_] == '\n')) {
            ++position_;
        }
    }

    [[nodiscard]] auto Consume(char expected) -> bool {
        if (position_ < input_.size() && input_[position_] == expected) {
            ++position_;
            return true;
        }
        return false;
    }

    std::string_view input_;
    std::size_t position_ = 0;
    std::size_t valueCount_ = 0;
};

void WriteIndent(std::ostream& output, std::size_t depth) {
    for (std::size_t index = 0; index < depth * 2U; ++index) {
        output.put(' ');
    }
}

void WriteString(std::ostream& output, std::string_view value) {
    output.put('"');
    for (const unsigned char byte : value) {
        switch (byte) {
        case '"':
            output << "\\\"";
            break;
        case '\\':
            output << "\\\\";
            break;
        case '\b':
            output << "\\b";
            break;
        case '\f':
            output << "\\f";
            break;
        case '\n':
            output << "\\n";
            break;
        case '\r':
            output << "\\r";
            break;
        case '\t':
            output << "\\t";
            break;
        default:
            if (byte < 0x20U) {
                constexpr char digits[] = "0123456789abcdef";
                output << "\\u00" << digits[(byte >> 4U) & 0x0FU] << digits[byte & 0x0FU];
            } else {
                output.put(static_cast<char>(byte));
            }
            break;
        }
    }
    output.put('"');
}

void WriteJson(std::ostream& output, const JsonValue& value, std::size_t depth) {
    if (std::holds_alternative<std::nullptr_t>(value.data)) {
        output << "null";
    } else if (const auto* boolean = std::get_if<bool>(&value.data)) {
        output << (*boolean ? "true" : "false");
    } else if (const auto* number = std::get_if<double>(&value.data)) {
        output << std::setprecision(std::numeric_limits<double>::max_digits10) << *number;
    } else if (const auto* string = std::get_if<std::string>(&value.data)) {
        WriteString(output, *string);
    } else if (const auto* array = std::get_if<JsonArray>(&value.data)) {
        output << '[';
        for (std::size_t index = 0; index < array->size(); ++index) {
            if (index != 0U) {
                output << ',';
            }
            output << '\n';
            WriteIndent(output, depth + 1U);
            WriteJson(output, (*array)[index], depth + 1U);
        }
        if (!array->empty()) {
            output << '\n';
            WriteIndent(output, depth);
        }
        output << ']';
    } else {
        const auto& object = std::get<JsonObject>(value.data);
        output << '{';
        for (std::size_t index = 0; index < object.size(); ++index) {
            if (index != 0U) {
                output << ',';
            }
            output << '\n';
            WriteIndent(output, depth + 1U);
            WriteString(output, object[index].first);
            output << ": ";
            WriteJson(output, object[index].second, depth + 1U);
        }
        if (!object.empty()) {
            output << '\n';
            WriteIndent(output, depth);
        }
        output << '}';
    }
}

[[nodiscard]] auto Object(const JsonValue& value, std::string_view field)
    -> Result<std::reference_wrapper<const JsonObject>> {
    const auto* object = std::get_if<JsonObject>(&value.data);
    if (object == nullptr) {
        return CodecError<std::reference_wrapper<const JsonObject>>(
            "Editor Workspace field must be an object: " + std::string(field));
    }
    return Result<std::reference_wrapper<const JsonObject>>::Ok(std::cref(*object));
}

[[nodiscard]] auto Array(const JsonValue& value, std::string_view field)
    -> Result<std::reference_wrapper<const JsonArray>> {
    const auto* array = std::get_if<JsonArray>(&value.data);
    if (array == nullptr) {
        return CodecError<std::reference_wrapper<const JsonArray>>(
            "Editor Workspace field must be an array: " + std::string(field));
    }
    return Result<std::reference_wrapper<const JsonArray>>::Ok(std::cref(*array));
}

[[nodiscard]] auto Field(const JsonObject& object, std::string_view name)
    -> Result<std::reference_wrapper<const JsonValue>> {
    const auto found = std::ranges::find(object, name, &std::pair<std::string, JsonValue>::first);
    if (found == object.end()) {
        return CodecError<std::reference_wrapper<const JsonValue>>(
            "Editor Workspace JSON is missing field: " + std::string(name));
    }
    return Result<std::reference_wrapper<const JsonValue>>::Ok(std::cref(found->second));
}

[[nodiscard]] auto RequireFields(const JsonObject& object,
                                 std::initializer_list<std::string_view> names) -> Result<void> {
    if (object.size() != names.size()) {
        return CodecError<void>("Editor Workspace JSON object has unexpected fields");
    }
    for (const auto name : names) {
        DUCT_TRY_ASSIGN(auto field, Field(object, name));
        (void)field;
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto String(const JsonValue& value, std::string_view field)
    -> Result<std::string_view> {
    const auto* string = std::get_if<std::string>(&value.data);
    if (string == nullptr || string->empty()) {
        return CodecError<std::string_view>("Editor Workspace field must be a non-empty string: " +
                                            std::string(field));
    }
    return Result<std::string_view>::Ok(*string);
}

[[nodiscard]] auto Boolean(const JsonValue& value, std::string_view field) -> Result<bool> {
    const auto* boolean = std::get_if<bool>(&value.data);
    if (boolean == nullptr) {
        return CodecError<bool>("Editor Workspace field must be a boolean: " + std::string(field));
    }
    return Result<bool>::Ok(*boolean);
}

template <typename Integer>
[[nodiscard]] auto IntegerValue(const JsonValue& value, std::string_view field) -> Result<Integer> {
    const auto* number = std::get_if<double>(&value.data);
    if (number == nullptr || *number < 0.0 || std::floor(*number) != *number ||
        *number > static_cast<double>(std::numeric_limits<Integer>::max())) {
        return CodecError<Integer>("Editor Workspace field must be an unsigned integer: " +
                                   std::string(field));
    }
    return Result<Integer>::Ok(static_cast<Integer>(*number));
}

[[nodiscard]] auto FloatValue(const JsonValue& value, std::string_view field) -> Result<float> {
    const auto* number = std::get_if<double>(&value.data);
    if (number == nullptr || !std::isfinite(*number) ||
        std::abs(*number) > static_cast<double>(std::numeric_limits<float>::max())) {
        return CodecError<float>("Editor Workspace field must be a finite float: " +
                                 std::string(field));
    }
    return Result<float>::Ok(static_cast<float>(*number));
}

[[nodiscard]] auto RectJson(const LogicalRect& rect) -> JsonValue {
    return JsonObjectValue({{"x", JsonNumber(rect.x)},
                            {"y", JsonNumber(rect.y)},
                            {"width", JsonNumber(rect.width)},
                            {"height", JsonNumber(rect.height)}});
}

[[nodiscard]] auto DecodeRect(const JsonValue& value) -> Result<LogicalRect> {
    DUCT_TRY_ASSIGN(auto objectRef, Object(value, "logicalRect"));
    const auto& object = objectRef.get();
    DUCT_TRY(RequireFields(object, {"x", "y", "width", "height"}));
    DUCT_TRY_ASSIGN(auto xField, Field(object, "x"));
    DUCT_TRY_ASSIGN(auto yField, Field(object, "y"));
    DUCT_TRY_ASSIGN(auto widthField, Field(object, "width"));
    DUCT_TRY_ASSIGN(auto heightField, Field(object, "height"));
    DUCT_TRY_ASSIGN(auto x, FloatValue(xField.get(), "x"));
    DUCT_TRY_ASSIGN(auto y, FloatValue(yField.get(), "y"));
    DUCT_TRY_ASSIGN(auto width, FloatValue(widthField.get(), "width"));
    DUCT_TRY_ASSIGN(auto height, FloatValue(heightField.get(), "height"));
    return Result<LogicalRect>::Ok({.x = x, .y = y, .width = width, .height = height});
}

[[nodiscard]] auto FindNode(const NodeArena& arena, NodeId id) -> const Node* {
    const auto found = std::ranges::find(arena.Nodes(), id, &Node::id);
    return found == arena.Nodes().end() ? nullptr : &*found;
}

struct EncodedGraph {
    JsonArray nodes;
    std::unordered_map<std::uint32_t, std::size_t> localIndexByNode;
};

[[nodiscard]] auto LocalIndex(const EncodedGraph& graph, NodeId id) -> Result<std::size_t> {
    const auto found = graph.localIndexByNode.find(id.Value());
    if (found == graph.localIndexByNode.end()) {
        return CodecError<std::size_t>("Editor Workspace codec cannot encode a node reference");
    }
    return Result<std::size_t>::Ok(found->second);
}

[[nodiscard]] auto EncodeGraph(const NodeArena& arena, const std::vector<NodeId>& roots)
    -> Result<EncodedGraph> {
    std::vector<NodeId> ordered;
    std::unordered_set<std::uint32_t> visited;
    std::function<Result<void>(NodeId)> collect = [&](NodeId id) -> Result<void> {
        if (!visited.insert(id.Value()).second) {
            return CodecError<void>("Editor Workspace graph contains a shared or cyclic node");
        }
        const auto* node = FindNode(arena, id);
        if (node == nullptr) {
            return CodecError<void>("Editor Workspace graph references an unknown node");
        }
        ordered.push_back(id);
        if (const auto* split = std::get_if<BinarySplit>(&node->content)) {
            DUCT_TRY(collect(split->first));
            DUCT_TRY(collect(split->second));
        }
        return Result<void>::Ok();
    };
    for (const auto root : roots) {
        DUCT_TRY(collect(root));
    }
    if (ordered.size() != arena.Nodes().size()) {
        return CodecError<EncodedGraph>("Editor Workspace graph contains an orphan node");
    }

    EncodedGraph encoded;
    for (std::size_t index = 0; index < ordered.size(); ++index) {
        encoded.localIndexByNode.emplace(ordered[index].Value(), index);
    }
    for (const auto id : ordered) {
        const auto* node = FindNode(arena, id);
        if (std::holds_alternative<ViewportLeaf>(node->content)) {
            encoded.nodes.push_back(JsonObjectValue({{"type", JsonString("viewport")}}));
        } else if (const auto* group = std::get_if<PaneGroup>(&node->content)) {
            JsonArray tabs;
            for (const auto& pane : group->tabs) {
                tabs.push_back(JsonString(pane.value));
            }
            encoded.nodes.push_back(JsonObjectValue({
                {"type", JsonString("pane_group")},
                {"tabs", JsonArrayValue(std::move(tabs))},
                {"activePane", JsonString(group->activePane.value)},
            }));
        } else {
            const auto& split = std::get<BinarySplit>(node->content);
            DUCT_TRY_ASSIGN(auto first, LocalIndex(encoded, split.first));
            DUCT_TRY_ASSIGN(auto second, LocalIndex(encoded, split.second));
            DUCT_TRY_ASSIGN(auto axisName, SplitAxisName(split.axis));
            encoded.nodes.push_back(JsonObjectValue({
                {"type", JsonString("split")},
                {"axis", JsonString(std::string(axisName))},
                {"first", JsonNumber(static_cast<double>(first))},
                {"second", JsonNumber(static_cast<double>(second))},
                {"ratio", JsonNumber(split.ratio)},
            }));
        }
    }
    return Result<EncodedGraph>::Ok(std::move(encoded));
}

struct DecodedGraph {
    NodeArena arena;
    std::vector<NodeId> nodesByLocalIndex;
};

[[nodiscard]] auto DecodeGraph(const JsonValue& value) -> Result<DecodedGraph> {
    DUCT_TRY_ASSIGN(auto nodesRef, Array(value, "nodes"));
    const auto& nodes = nodesRef.get();
    if (nodes.empty() || nodes.size() > kMaximumJsonValues) {
        return CodecError<DecodedGraph>("Editor Workspace node array size is invalid");
    }
    enum class DecodeState : std::uint8_t { Pending, Visiting, Complete };
    DecodedGraph graph;
    graph.nodesByLocalIndex.resize(nodes.size());
    std::vector<DecodeState> states(nodes.size(), DecodeState::Pending);
    std::function<Result<NodeId>(std::size_t)> decodeNode =
        [&](std::size_t index) -> Result<NodeId> {
        if (index >= nodes.size()) {
            return CodecError<NodeId>("Editor Workspace node reference is outside the node array");
        }
        if (states[index] == DecodeState::Visiting) {
            return CodecError<NodeId>("Editor Workspace graph contains a cycle");
        }
        if (states[index] == DecodeState::Complete) {
            return Result<NodeId>::Ok(graph.nodesByLocalIndex[index]);
        }
        states[index] = DecodeState::Visiting;
        DUCT_TRY_ASSIGN(auto objectRef, Object(nodes[index], "node"));
        DUCT_TRY_ASSIGN(auto typeField, Field(objectRef.get(), "type"));
        DUCT_TRY_ASSIGN(auto type, String(typeField.get(), "type"));
        NodeContent content;
        if (type == "viewport") {
            DUCT_TRY(RequireFields(objectRef.get(), {"type"}));
            content = ViewportLeaf{};
        } else if (type == "pane_group") {
            DUCT_TRY(RequireFields(objectRef.get(), {"type", "tabs", "activePane"}));
            DUCT_TRY_ASSIGN(auto tabsField, Field(objectRef.get(), "tabs"));
            DUCT_TRY_ASSIGN(auto tabsRef, Array(tabsField.get(), "tabs"));
            PaneGroup group;
            for (const auto& tab : tabsRef.get()) {
                DUCT_TRY_ASSIGN(auto pane, String(tab, "tab"));
                group.tabs.push_back(PaneStableKey{.value = std::string(pane)});
            }
            DUCT_TRY_ASSIGN(auto activeField, Field(objectRef.get(), "activePane"));
            DUCT_TRY_ASSIGN(auto active, String(activeField.get(), "activePane"));
            group.activePane = {.value = std::string(active)};
            content = std::move(group);
        } else if (type == "split") {
            DUCT_TRY(RequireFields(objectRef.get(), {"type", "axis", "first", "second", "ratio"}));
            DUCT_TRY_ASSIGN(auto axisField, Field(objectRef.get(), "axis"));
            DUCT_TRY_ASSIGN(auto axisName, String(axisField.get(), "axis"));
            DUCT_TRY_ASSIGN(auto axis, ParseSplitAxis(axisName));
            DUCT_TRY_ASSIGN(auto firstField, Field(objectRef.get(), "first"));
            DUCT_TRY_ASSIGN(auto secondField, Field(objectRef.get(), "second"));
            DUCT_TRY_ASSIGN(auto ratioField, Field(objectRef.get(), "ratio"));
            DUCT_TRY_ASSIGN(auto firstIndex, IntegerValue<std::size_t>(firstField.get(), "first"));
            DUCT_TRY_ASSIGN(auto secondIndex,
                            IntegerValue<std::size_t>(secondField.get(), "second"));
            DUCT_TRY_ASSIGN(auto first, decodeNode(firstIndex));
            DUCT_TRY_ASSIGN(auto second, decodeNode(secondIndex));
            DUCT_TRY_ASSIGN(auto ratio, FloatValue(ratioField.get(), "ratio"));
            content = BinarySplit{
                .axis = axis,
                .first = first,
                .second = second,
                .ratio = ratio,
            };
        } else {
            return CodecError<NodeId>("Editor Workspace node type is unsupported");
        }
        DUCT_TRY_ASSIGN(auto node, graph.arena.AddNode(std::move(content)));
        graph.nodesByLocalIndex[index] = node;
        states[index] = DecodeState::Complete;
        return Result<NodeId>::Ok(node);
    };
    for (std::size_t index = 0; index < nodes.size(); ++index) {
        DUCT_TRY_ASSIGN(auto node, decodeNode(index));
        (void)node;
    }
    return Result<DecodedGraph>::Ok(std::move(graph));
}

[[nodiscard]] auto GraphNode(const DecodedGraph& graph, const JsonValue& value,
                             std::string_view field) -> Result<NodeId> {
    DUCT_TRY_ASSIGN(auto index, IntegerValue<std::size_t>(value, field));
    if (index >= graph.nodesByLocalIndex.size()) {
        return CodecError<NodeId>("Editor Workspace node reference is invalid");
    }
    return Result<NodeId>::Ok(graph.nodesByLocalIndex[index]);
}

[[nodiscard]] auto OptionalGraphNode(const DecodedGraph& graph, const JsonValue& value,
                                     std::string_view field) -> Result<std::optional<NodeId>> {
    if (std::holds_alternative<std::nullptr_t>(value.data)) {
        return Result<std::optional<NodeId>>::Ok(std::nullopt);
    }
    DUCT_TRY_ASSIGN(auto node, GraphNode(graph, value, field));
    return Result<std::optional<NodeId>>::Ok(std::optional<NodeId>{node});
}

[[nodiscard]] auto EncodeToolStation(const ToolStationState& station) -> JsonValue {
    return JsonObjectValue({
        {"visible", JsonBool(station.visible)},
        {"contextDeckExpanded", JsonBool(station.contextDeckExpanded)},
    });
}

[[nodiscard]] auto DecodeToolStation(const JsonValue& value) -> Result<ToolStationState> {
    DUCT_TRY_ASSIGN(auto objectRef, Object(value, "toolStation"));
    const auto& object = objectRef.get();
    DUCT_TRY(RequireFields(object, {"visible", "contextDeckExpanded"}));
    DUCT_TRY_ASSIGN(auto visibleField, Field(object, "visible"));
    DUCT_TRY_ASSIGN(auto expandedField, Field(object, "contextDeckExpanded"));
    DUCT_TRY_ASSIGN(auto visible, Boolean(visibleField.get(), "visible"));
    DUCT_TRY_ASSIGN(auto expanded, Boolean(expandedField.get(), "contextDeckExpanded"));
    return Result<ToolStationState>::Ok({.visible = visible, .contextDeckExpanded = expanded});
}

constexpr std::array<std::string_view, 5> kViewportLayouts{"Single", "TwoColumns", "TwoRows",
                                                           "Three", "Four"};
constexpr std::array<std::string_view, 5> kViewportProjections{"Perspective", "Top", "Front",
                                                               "Left", "Right"};

constexpr std::array<std::string_view, 2> kViewportRenderModes{"Lit", "Wireframe"};

[[nodiscard]] auto EncodeViewport(const ViewportWorkspaceState& state) -> JsonValue {
    JsonArray renderModes;
    for (const auto mode : state.renderModes) {
        renderModes.push_back(
            JsonString(std::string(kViewportRenderModes[static_cast<std::size_t>(mode)])));
    }
    JsonArray cameras;
    for (const auto& camera : state.cameras) {
        cameras.push_back(JsonObjectValue({
            {"projection", JsonString(std::string(
                               kViewportProjections[static_cast<std::size_t>(camera.projection)]))},
            {"position",
             JsonArrayValue({JsonNumber(camera.position.x), JsonNumber(camera.position.y),
                             JsonNumber(camera.position.z)})},
            {"yaw", JsonNumber(camera.yawRadians)},
            {"pitch", JsonNumber(camera.pitchRadians)},
            {"horizontalFov", JsonNumber(camera.horizontalFovRadians)},
            {"nearPlane", JsonNumber(camera.nearPlane)},
            {"farPlane", JsonNumber(camera.farPlane)},
            {"orthographicHeight", JsonNumber(camera.orthographicHeight)},
            {"focusDistance", JsonNumber(camera.focusDistance)},
        }));
    }
    return JsonObjectValue({
        {"layout",
         JsonString(std::string(kViewportLayouts[static_cast<std::size_t>(state.layoutMode)]))},
        {"activeSlot", JsonNumber(static_cast<double>(state.activeSlot))},
        {"cameras", JsonArrayValue(std::move(cameras))},
        {"renderModes", JsonArrayValue(std::move(renderModes))},
        {"splitRatios", JsonObjectValue({
                            {"TwoColumns", JsonObjectValue({{"x", JsonNumber(state.twoColumnsX)}})},
                            {"TwoRows", JsonObjectValue({{"y", JsonNumber(state.twoRowsY)}})},
                            {"Three", JsonObjectValue({{"x", JsonNumber(state.threeRatios.x)},
                                                       {"y", JsonNumber(state.threeRatios.y)}})},
                            {"Four", JsonObjectValue({{"x", JsonNumber(state.fourRatios.x)},
                                                      {"y", JsonNumber(state.fourRatios.y)}})},
                        })},
    });
}

[[nodiscard]] auto DecodeViewport(const JsonValue& value) -> Result<ViewportWorkspaceState> {
    DUCT_TRY_ASSIGN(auto objectRef, Object(value, "viewport"));
    const auto& object = objectRef.get();
    DUCT_TRY(
        RequireFields(object, {"layout", "activeSlot", "cameras", "splitRatios", "renderModes"}));
    DUCT_TRY_ASSIGN(auto layoutField, Field(object, "layout"));
    DUCT_TRY_ASSIGN(auto layout, String(layoutField.get(), "viewport.layout"));
    const auto layoutIt = std::find(kViewportLayouts.begin(), kViewportLayouts.end(), layout);
    if (layoutIt == kViewportLayouts.end())
        return CodecError<ViewportWorkspaceState>("Viewport layout is unsupported");
    ViewportWorkspaceState state;
    state.layoutMode =
        static_cast<scene_viewport::LayoutMode>(std::distance(kViewportLayouts.begin(), layoutIt));
    DUCT_TRY_ASSIGN(auto ratiosField, Field(object, "splitRatios"));
    DUCT_TRY_ASSIGN(auto ratiosObject, Object(ratiosField.get(), "viewport.splitRatios"));
    DUCT_TRY(RequireFields(ratiosObject.get(), {"TwoColumns", "TwoRows", "Three", "Four"}));
    const auto readRatio = [&](std::string_view layoutName,
                               std::string_view axis) -> Result<float> {
        DUCT_TRY_ASSIGN(auto group, Field(ratiosObject.get(), layoutName));
        DUCT_TRY_ASSIGN(auto groupObject, Object(group.get(), layoutName));
        DUCT_TRY(RequireFields(
            groupObject.get(),
            layoutName == "TwoColumns" ? std::initializer_list<std::string_view>{"x"}
            : layoutName == "TwoRows"  ? std::initializer_list<std::string_view>{"y"}
                                       : std::initializer_list<std::string_view>{"x", "y"}));
        DUCT_TRY_ASSIGN(auto field, Field(groupObject.get(), axis));
        DUCT_TRY_ASSIGN(auto ratio, FloatValue(field.get(), axis));
        if (!std::isfinite(ratio) || ratio <= 0 || ratio >= 1)
            return CodecError<float>(
                "Viewport split ratio must be finite and between zero and one");
        return Result<float>::Ok(ratio);
    };
    DUCT_TRY_ASSIGN(state.twoColumnsX, readRatio("TwoColumns", "x"));
    DUCT_TRY_ASSIGN(state.twoRowsY, readRatio("TwoRows", "y"));
    DUCT_TRY_ASSIGN(state.threeRatios.x, readRatio("Three", "x"));
    DUCT_TRY_ASSIGN(state.threeRatios.y, readRatio("Three", "y"));
    DUCT_TRY_ASSIGN(state.fourRatios.x, readRatio("Four", "x"));
    DUCT_TRY_ASSIGN(state.fourRatios.y, readRatio("Four", "y"));
    DUCT_TRY_ASSIGN(auto activeField, Field(object, "activeSlot"));
    DUCT_TRY_ASSIGN(state.activeSlot,
                    IntegerValue<std::size_t>(activeField.get(), "viewport.activeSlot"));
    DUCT_TRY_ASSIGN(auto modesField, Field(object, "renderModes"));
    DUCT_TRY_ASSIGN(auto modesRef, Array(modesField.get(), "viewport.renderModes"));
    if (modesRef.get().size() != state.renderModes.size()) {
        return CodecError<ViewportWorkspaceState>("Viewport requires four render modes");
    }
    for (std::size_t slot = 0; slot < state.renderModes.size(); ++slot) {
        DUCT_TRY_ASSIGN(auto mode, String(modesRef.get()[slot], "viewport.renderMode"));
        const auto found =
            std::find(kViewportRenderModes.begin(), kViewportRenderModes.end(), mode);
        if (found == kViewportRenderModes.end()) {
            return CodecError<ViewportWorkspaceState>("Viewport render mode is unsupported");
        }
        state.renderModes[slot] =
            static_cast<ViewportRenderMode>(std::distance(kViewportRenderModes.begin(), found));
    }
    DUCT_TRY_ASSIGN(auto camerasField, Field(object, "cameras"));
    DUCT_TRY_ASSIGN(auto camerasRef, Array(camerasField.get(), "viewport.cameras"));
    if (camerasRef.get().size() != state.cameras.size())
        return CodecError<ViewportWorkspaceState>("Viewport requires four stable camera slots");
    for (std::size_t slot = 0; slot < state.cameras.size(); ++slot) {
        DUCT_TRY_ASSIGN(auto cameraRef, Object(camerasRef.get()[slot], "viewport.camera"));
        const auto& objectCamera = cameraRef.get();
        DUCT_TRY(RequireFields(objectCamera,
                               {"projection", "position", "yaw", "pitch", "horizontalFov",
                                "nearPlane", "farPlane", "orthographicHeight", "focusDistance"}));
        DUCT_TRY_ASSIGN(auto projectionField, Field(objectCamera, "projection"));
        DUCT_TRY_ASSIGN(auto projection, String(projectionField.get(), "camera.projection"));
        const auto projectionIt =
            std::find(kViewportProjections.begin(), kViewportProjections.end(), projection);
        if (projectionIt == kViewportProjections.end())
            return CodecError<ViewportWorkspaceState>("Viewport projection is unsupported");
        auto& camera = state.cameras[slot];
        camera.projection = static_cast<ViewportProjection>(
            std::distance(kViewportProjections.begin(), projectionIt));
        DUCT_TRY_ASSIGN(auto positionField, Field(objectCamera, "position"));
        DUCT_TRY_ASSIGN(auto positionRef, Array(positionField.get(), "camera.position"));
        if (positionRef.get().size() != 3)
            return CodecError<ViewportWorkspaceState>(
                "Viewport camera position requires three coordinates");
        DUCT_TRY_ASSIGN(camera.position.x, FloatValue(positionRef.get()[0], "camera.x"));
        DUCT_TRY_ASSIGN(camera.position.y, FloatValue(positionRef.get()[1], "camera.y"));
        DUCT_TRY_ASSIGN(camera.position.z, FloatValue(positionRef.get()[2], "camera.z"));
        const auto readFloat = [&](std::string_view name) -> Result<float> {
            DUCT_TRY_ASSIGN(auto field, Field(objectCamera, name));
            return FloatValue(field.get(), name);
        };
        DUCT_TRY_ASSIGN(camera.yawRadians, readFloat("yaw"));
        DUCT_TRY_ASSIGN(camera.pitchRadians, readFloat("pitch"));
        DUCT_TRY_ASSIGN(camera.horizontalFovRadians, readFloat("horizontalFov"));
        DUCT_TRY_ASSIGN(camera.nearPlane, readFloat("nearPlane"));
        DUCT_TRY_ASSIGN(camera.farPlane, readFloat("farPlane"));
        DUCT_TRY_ASSIGN(camera.orthographicHeight, readFloat("orthographicHeight"));
        DUCT_TRY_ASSIGN(camera.focusDistance, readFloat("focusDistance"));
        camera.focusDistance = std::max(camera.focusDistance, kMinimumViewportFocusDistance);
    }
    DUCT_TRY(ValidateViewportWorkspaceState(state));
    return Result<ViewportWorkspaceState>::Ok(state);
}

[[nodiscard]] auto EncodeAcceptedState(const AcceptedState& state,
                                       const ViewportWorkspaceState& viewportState)
    -> Result<JsonValue> {
    std::vector<NodeId> roots = SceneWorkspaceProductRoots(state.anchors);
    for (const auto& floating : state.layout.floatingRoots) {
        roots.push_back(floating.root);
    }
    DUCT_TRY_ASSIGN(auto graph, EncodeGraph(state.layout.nodes, roots));
    JsonArray floatingRoots;
    for (const auto& floating : state.layout.floatingRoots) {
        DUCT_TRY_ASSIGN(auto root, LocalIndex(graph, floating.root));
        floatingRoots.push_back(JsonObjectValue({
            {"root", JsonNumber(static_cast<double>(root))},
            {"logicalRect", RectJson(floating.logicalRect)},
        }));
    }
    DUCT_TRY_ASSIGN(auto viewport, LocalIndex(graph, state.anchors.viewportLeaf));
    DUCT_TRY_ASSIGN(auto mainWorkArea, LocalIndex(graph, state.anchors.mainWorkAreaRoot));
    JsonValue leftSide;
    if (state.anchors.leftSideRoot.has_value()) {
        DUCT_TRY_ASSIGN(auto root, LocalIndex(graph, *state.anchors.leftSideRoot));
        leftSide = JsonNumber(static_cast<double>(root));
    }
    JsonValue rightSide;
    if (state.anchors.rightSideRoot.has_value()) {
        DUCT_TRY_ASSIGN(auto root, LocalIndex(graph, *state.anchors.rightSideRoot));
        rightSide = JsonNumber(static_cast<double>(root));
    }
    JsonValue bottomRoot;
    if (state.anchors.bottomStrip.root.has_value()) {
        DUCT_TRY_ASSIGN(auto root, LocalIndex(graph, *state.anchors.bottomStrip.root));
        bottomRoot = JsonNumber(static_cast<double>(root));
    }
    DUCT_TRY_ASSIGN(auto bottomCoverage, BottomCoverageName(state.anchors.bottomStrip.coverage));
    auto bottomStrip = JsonObjectValue({
        {"root", std::move(bottomRoot)},
        {"coverage", JsonString(std::string(bottomCoverage))},
        {"collapsed", JsonBool(state.anchors.bottomStrip.collapsed)},
        {"rememberedHeight", JsonNumber(state.anchors.bottomStrip.rememberedHeight)},
    });

    JsonArray hiddenPanes;
    for (const auto& hidden : state.hidden.panes) {
        JsonValue recovery;
        if (const auto* docked = std::get_if<DockedPaneRecovery>(&hidden.recovery)) {
            JsonArray candidates;
            for (const auto& candidate : docked->candidates) {
                if (const auto* tab = std::get_if<TabRecoveryCandidate>(&candidate)) {
                    DUCT_TRY_ASSIGN(auto paneGroup, LocalIndex(graph, tab->paneGroup));
                    candidates.push_back(JsonObjectValue({
                        {"kind", JsonString("tab")},
                        {"paneGroup", JsonNumber(static_cast<double>(paneGroup))},
                        {"tabIndex", JsonNumber(static_cast<double>(tab->tabIndex))},
                    }));
                } else if (const auto* split = std::get_if<SplitRecoveryCandidate>(&candidate)) {
                    DUCT_TRY_ASSIGN(auto target, LocalIndex(graph, split->targetNode));
                    DUCT_TRY_ASSIGN(auto axisName, SplitAxisName(split->axis));
                    DUCT_TRY_ASSIGN(auto placementName, SplitPlacementName(split->placement));
                    candidates.push_back(JsonObjectValue({
                        {"kind", JsonString("split")},
                        {"targetNode", JsonNumber(static_cast<double>(target))},
                        {"axis", JsonString(std::string(axisName))},
                        {"placement", JsonString(std::string(placementName))},
                        {"firstChildRatio", JsonNumber(split->firstChildRatio)},
                    }));
                } else {
                    const auto& container = std::get<ContainerRecoveryCandidate>(candidate);
                    DUCT_TRY_ASSIGN(auto name, ContainerName(container.container));
                    candidates.push_back(JsonObjectValue({
                        {"kind", JsonString("container")},
                        {"container", JsonString(std::string(name))},
                    }));
                }
            }
            recovery = JsonObjectValue({{"kind", JsonString("docked")},
                                        {"candidates", JsonArrayValue(std::move(candidates))}});
        } else {
            const auto& floating = std::get<FloatingPaneRecovery>(hidden.recovery);
            recovery = JsonObjectValue({
                {"kind", JsonString("floating")},
                {"group", JsonNumber(static_cast<double>(floating.group.Value()))},
            });
        }
        hiddenPanes.push_back(JsonObjectValue({
            {"pane", JsonString(hidden.pane.value)},
            {"recovery", std::move(recovery)},
        }));
    }

    JsonArray floatingGroups;
    for (const auto& group : state.hidden.floatingGroups) {
        DUCT_TRY_ASSIGN(auto blueprint, EncodeGraph(group.blueprint.nodes, {group.blueprint.root}));
        DUCT_TRY_ASSIGN(auto blueprintRoot, LocalIndex(blueprint, group.blueprint.root));
        JsonValue placement;
        if (const auto* stored = std::get_if<StoredFloatingRecoveryPlacement>(&group.placement)) {
            placement = JsonObjectValue(
                {{"kind", JsonString("stored")}, {"logicalRect", RectJson(stored->logicalRect)}});
        } else {
            const auto& visible = std::get<VisibleFloatingRecoveryPlacement>(group.placement);
            DUCT_TRY_ASSIGN(auto root, LocalIndex(graph, visible.root));
            placement = JsonObjectValue({
                {"kind", JsonString("visible")},
                {"root", JsonNumber(static_cast<double>(root))},
            });
        }
        floatingGroups.push_back(JsonObjectValue({
            {"id", JsonNumber(static_cast<double>(group.id.Value()))},
            {"blueprint", JsonObjectValue({
                              {"nodes", JsonArrayValue(std::move(blueprint.nodes))},
                              {"root", JsonNumber(static_cast<double>(blueprintRoot))},
                          })},
            {"placement", std::move(placement)},
        }));
    }

    return Result<JsonValue>::Ok(JsonObjectValue({
        {"layout", JsonObjectValue({
                       {"nodes", JsonArrayValue(std::move(graph.nodes))},
                       {"floatingRoots", JsonArrayValue(std::move(floatingRoots))},
                   })},
        {"anchors",
         JsonObjectValue({
             {"viewportLeaf", JsonNumber(static_cast<double>(viewport))},
             {"mainWorkAreaRoot", JsonNumber(static_cast<double>(mainWorkArea))},
             {"leftSideRoot", std::move(leftSide)},
             {"rightSideRoot", std::move(rightSide)},
             {"leftSideRememberedWidth", JsonNumber(state.anchors.leftSideRememberedWidth)},
             {"rightSideRememberedWidth", JsonNumber(state.anchors.rightSideRememberedWidth)},
             {"bottomStrip", std::move(bottomStrip)},
         })},
        {"toolStation", EncodeToolStation(state.toolStation)},
        {"viewport", EncodeViewport(viewportState)},
        {"hidden", JsonObjectValue({
                       {"panes", JsonArrayValue(std::move(hiddenPanes))},
                       {"floatingGroups", JsonArrayValue(std::move(floatingGroups))},
                   })},
    }));
}

[[nodiscard]] auto DecodeAcceptedState(const JsonValue& value) -> Result<AcceptedState> {
    DUCT_TRY_ASSIGN(auto stateObjectRef, Object(value, "state"));
    const auto& stateObject = stateObjectRef.get();
    DUCT_TRY(
        RequireFields(stateObject, {"layout", "anchors", "toolStation", "hidden", "viewport"}));
    DUCT_TRY_ASSIGN(auto layoutField, Field(stateObject, "layout"));
    DUCT_TRY_ASSIGN(auto layoutObjectRef, Object(layoutField.get(), "layout"));
    const auto& layoutObject = layoutObjectRef.get();
    DUCT_TRY(RequireFields(layoutObject, {"nodes", "floatingRoots"}));
    DUCT_TRY_ASSIGN(auto nodesField, Field(layoutObject, "nodes"));
    DUCT_TRY_ASSIGN(auto graph, DecodeGraph(nodesField.get()));
    DUCT_TRY_ASSIGN(auto floatingRootsField, Field(layoutObject, "floatingRoots"));
    DUCT_TRY_ASSIGN(auto floatingRootsRef, Array(floatingRootsField.get(), "floatingRoots"));
    Layout layout{.nodes = std::move(graph.arena)};
    for (const auto& floatingValue : floatingRootsRef.get()) {
        DUCT_TRY_ASSIGN(auto objectRef, Object(floatingValue, "floatingRoot"));
        DUCT_TRY(RequireFields(objectRef.get(), {"root", "logicalRect"}));
        DUCT_TRY_ASSIGN(auto rootField, Field(objectRef.get(), "root"));
        DUCT_TRY_ASSIGN(auto rectField, Field(objectRef.get(), "logicalRect"));
        DUCT_TRY_ASSIGN(auto root, GraphNode(graph, rootField.get(), "floatingRoot.root"));
        DUCT_TRY_ASSIGN(auto rect, DecodeRect(rectField.get()));
        layout.floatingRoots.push_back({.root = root, .logicalRect = rect});
    }

    DUCT_TRY_ASSIGN(auto anchorsField, Field(stateObject, "anchors"));
    DUCT_TRY_ASSIGN(auto anchorsObjectRef, Object(anchorsField.get(), "anchors"));
    const auto& anchorsObject = anchorsObjectRef.get();
    DUCT_TRY(RequireFields(anchorsObject,
                           {"viewportLeaf", "mainWorkAreaRoot", "leftSideRoot", "rightSideRoot",
                            "leftSideRememberedWidth", "rightSideRememberedWidth", "bottomStrip"}));
    DUCT_TRY_ASSIGN(auto viewportField, Field(anchorsObject, "viewportLeaf"));
    DUCT_TRY_ASSIGN(auto mainField, Field(anchorsObject, "mainWorkAreaRoot"));
    DUCT_TRY_ASSIGN(auto leftSideField, Field(anchorsObject, "leftSideRoot"));
    DUCT_TRY_ASSIGN(auto rightSideField, Field(anchorsObject, "rightSideRoot"));
    DUCT_TRY_ASSIGN(auto leftWidthField, Field(anchorsObject, "leftSideRememberedWidth"));
    DUCT_TRY_ASSIGN(auto rightWidthField, Field(anchorsObject, "rightSideRememberedWidth"));
    DUCT_TRY_ASSIGN(auto bottomField, Field(anchorsObject, "bottomStrip"));
    DUCT_TRY_ASSIGN(auto viewport, GraphNode(graph, viewportField.get(), "viewportLeaf"));
    DUCT_TRY_ASSIGN(auto mainWorkArea, GraphNode(graph, mainField.get(), "mainWorkAreaRoot"));
    DUCT_TRY_ASSIGN(auto leftSideRoot,
                    OptionalGraphNode(graph, leftSideField.get(), "leftSideRoot"));
    DUCT_TRY_ASSIGN(auto rightSideRoot,
                    OptionalGraphNode(graph, rightSideField.get(), "rightSideRoot"));
    DUCT_TRY_ASSIGN(auto leftSideRememberedWidth,
                    FloatValue(leftWidthField.get(), "leftSideRememberedWidth"));
    DUCT_TRY_ASSIGN(auto rightSideRememberedWidth,
                    FloatValue(rightWidthField.get(), "rightSideRememberedWidth"));

    DUCT_TRY_ASSIGN(auto bottomObjectRef, Object(bottomField.get(), "bottomStrip"));
    const auto& bottomObject = bottomObjectRef.get();
    DUCT_TRY(RequireFields(bottomObject, {"root", "coverage", "collapsed", "rememberedHeight"}));
    DUCT_TRY_ASSIGN(auto bottomRootField, Field(bottomObject, "root"));
    DUCT_TRY_ASSIGN(auto coverageField, Field(bottomObject, "coverage"));
    DUCT_TRY_ASSIGN(auto collapsedField, Field(bottomObject, "collapsed"));
    DUCT_TRY_ASSIGN(auto rememberedField, Field(bottomObject, "rememberedHeight"));
    DUCT_TRY_ASSIGN(auto bottomRoot,
                    OptionalGraphNode(graph, bottomRootField.get(), "bottomStrip.root"));
    DUCT_TRY_ASSIGN(auto coverageName, String(coverageField.get(), "bottomStrip.coverage"));
    DUCT_TRY_ASSIGN(auto bottomCoverage, ParseBottomCoverage(coverageName));
    DUCT_TRY_ASSIGN(auto bottomCollapsed, Boolean(collapsedField.get(), "bottomStrip.collapsed"));
    DUCT_TRY_ASSIGN(auto bottomHeight,
                    FloatValue(rememberedField.get(), "bottomStrip.rememberedHeight"));
    if (!std::isfinite(bottomHeight) || bottomHeight <= 0.0F) {
        return CodecError<AcceptedState>(
            "Editor Workspace Bottom Strip height must be finite and positive");
    }

    DUCT_TRY_ASSIGN(auto toolStationField, Field(stateObject, "toolStation"));
    DUCT_TRY_ASSIGN(auto toolStation, DecodeToolStation(toolStationField.get()));
    AcceptedState state{
        .layout = std::move(layout),
        .anchors = {.viewportLeaf = viewport,
                    .mainWorkAreaRoot = mainWorkArea,
                    .leftSideRoot = leftSideRoot,
                    .rightSideRoot = rightSideRoot,
                    .leftSideRememberedWidth = leftSideRememberedWidth,
                    .rightSideRememberedWidth = rightSideRememberedWidth,
                    .bottomStrip = {.root = bottomRoot,
                                    .coverage = bottomCoverage,
                                    .collapsed = bottomCollapsed,
                                    .rememberedHeight = bottomHeight}},
        .toolStation = std::move(toolStation),
    };

    DUCT_TRY_ASSIGN(auto hiddenField, Field(stateObject, "hidden"));
    DUCT_TRY_ASSIGN(auto hiddenObjectRef, Object(hiddenField.get(), "hidden"));
    const auto& hiddenObject = hiddenObjectRef.get();
    DUCT_TRY(RequireFields(hiddenObject, {"panes", "floatingGroups"}));
    DUCT_TRY_ASSIGN(auto panesField, Field(hiddenObject, "panes"));
    DUCT_TRY_ASSIGN(auto panesRef, Array(panesField.get(), "panes"));
    for (const auto& paneValue : panesRef.get()) {
        DUCT_TRY_ASSIGN(auto paneObjectRef, Object(paneValue, "hiddenPane"));
        const auto& paneObject = paneObjectRef.get();
        DUCT_TRY(RequireFields(paneObject, {"pane", "recovery"}));
        DUCT_TRY_ASSIGN(auto paneField, Field(paneObject, "pane"));
        DUCT_TRY_ASSIGN(auto pane, String(paneField.get(), "pane"));
        DUCT_TRY_ASSIGN(auto recoveryField, Field(paneObject, "recovery"));
        DUCT_TRY_ASSIGN(auto recoveryObjectRef, Object(recoveryField.get(), "recovery"));
        const auto& recoveryObject = recoveryObjectRef.get();
        DUCT_TRY_ASSIGN(auto kindField, Field(recoveryObject, "kind"));
        DUCT_TRY_ASSIGN(auto kind, String(kindField.get(), "kind"));
        PaneRecovery recovery;
        if (kind == "docked") {
            DUCT_TRY(RequireFields(recoveryObject, {"kind", "candidates"}));
            DUCT_TRY_ASSIGN(auto candidatesField, Field(recoveryObject, "candidates"));
            DUCT_TRY_ASSIGN(auto candidatesRef, Array(candidatesField.get(), "candidates"));
            DockedPaneRecovery docked;
            for (const auto& candidateValue : candidatesRef.get()) {
                DUCT_TRY_ASSIGN(auto candidateObjectRef, Object(candidateValue, "candidate"));
                const auto& candidateObject = candidateObjectRef.get();
                DUCT_TRY_ASSIGN(auto candidateKindField, Field(candidateObject, "kind"));
                DUCT_TRY_ASSIGN(auto candidateKind,
                                String(candidateKindField.get(), "candidate.kind"));
                if (candidateKind == "tab") {
                    DUCT_TRY(RequireFields(candidateObject, {"kind", "paneGroup", "tabIndex"}));
                    DUCT_TRY_ASSIGN(auto groupField, Field(candidateObject, "paneGroup"));
                    DUCT_TRY_ASSIGN(auto indexField, Field(candidateObject, "tabIndex"));
                    DUCT_TRY_ASSIGN(auto paneGroup,
                                    GraphNode(graph, groupField.get(), "paneGroup"));
                    DUCT_TRY_ASSIGN(auto tabIndex,
                                    IntegerValue<std::size_t>(indexField.get(), "tabIndex"));
                    docked.candidates.emplace_back(TabRecoveryCandidate{
                        .paneGroup = paneGroup,
                        .tabIndex = tabIndex,
                    });
                } else if (candidateKind == "split") {
                    DUCT_TRY(RequireFields(candidateObject, {"kind", "targetNode", "axis",
                                                             "placement", "firstChildRatio"}));
                    DUCT_TRY_ASSIGN(auto targetField, Field(candidateObject, "targetNode"));
                    DUCT_TRY_ASSIGN(auto axisField, Field(candidateObject, "axis"));
                    DUCT_TRY_ASSIGN(auto placementField, Field(candidateObject, "placement"));
                    DUCT_TRY_ASSIGN(auto ratioField, Field(candidateObject, "firstChildRatio"));
                    DUCT_TRY_ASSIGN(auto target, GraphNode(graph, targetField.get(), "targetNode"));
                    DUCT_TRY_ASSIGN(auto axisName, String(axisField.get(), "axis"));
                    DUCT_TRY_ASSIGN(auto placementName, String(placementField.get(), "placement"));
                    DUCT_TRY_ASSIGN(auto ratio, FloatValue(ratioField.get(), "firstChildRatio"));
                    const auto axis = ParseSplitAxis(axisName);
                    const auto placement = ParseSplitPlacement(placementName);
                    if (axis.IsErr() || placement.IsErr()) {
                        return CodecError<AcceptedState>(
                            "Editor Workspace Split recovery enum is unsupported");
                    }
                    docked.candidates.emplace_back(SplitRecoveryCandidate{
                        .targetNode = target,
                        .axis = axis.Unwrap(),
                        .placement = placement.Unwrap(),
                        .firstChildRatio = ratio,
                    });
                } else if (candidateKind == "container") {
                    DUCT_TRY(RequireFields(candidateObject, {"kind", "container"}));
                    DUCT_TRY_ASSIGN(auto containerField, Field(candidateObject, "container"));
                    DUCT_TRY_ASSIGN(auto containerName, String(containerField.get(), "container"));
                    DUCT_TRY_ASSIGN(auto container, ParseContainer(containerName));
                    docked.candidates.emplace_back(
                        ContainerRecoveryCandidate{.container = container});
                } else {
                    return CodecError<AcceptedState>(
                        "Editor Workspace recovery candidate kind is unsupported");
                }
            }
            recovery = std::move(docked);
        } else if (kind == "floating") {
            DUCT_TRY(RequireFields(recoveryObject, {"kind", "group"}));
            DUCT_TRY_ASSIGN(auto groupField, Field(recoveryObject, "group"));
            DUCT_TRY_ASSIGN(auto groupId, IntegerValue<std::uint32_t>(groupField.get(), "group"));
            recovery = FloatingPaneRecovery{.group = RecoveryGroupId{groupId}};
        } else {
            return CodecError<AcceptedState>("Editor Workspace Pane recovery kind is unsupported");
        }
        state.hidden.panes.push_back({
            .pane = {.value = std::string(pane)},
            .recovery = std::move(recovery),
        });
    }

    DUCT_TRY_ASSIGN(auto groupsField, Field(hiddenObject, "floatingGroups"));
    DUCT_TRY_ASSIGN(auto groupsRef, Array(groupsField.get(), "floatingGroups"));
    for (const auto& groupValue : groupsRef.get()) {
        DUCT_TRY_ASSIGN(auto groupObjectRef, Object(groupValue, "floatingGroup"));
        const auto& groupObject = groupObjectRef.get();
        DUCT_TRY(RequireFields(groupObject, {"id", "blueprint", "placement"}));
        DUCT_TRY_ASSIGN(auto idField, Field(groupObject, "id"));
        DUCT_TRY_ASSIGN(auto id, IntegerValue<std::uint32_t>(idField.get(), "id"));
        DUCT_TRY_ASSIGN(auto blueprintField, Field(groupObject, "blueprint"));
        DUCT_TRY_ASSIGN(auto blueprintObjectRef, Object(blueprintField.get(), "blueprint"));
        DUCT_TRY(RequireFields(blueprintObjectRef.get(), {"nodes", "root"}));
        DUCT_TRY_ASSIGN(auto blueprintNodesField, Field(blueprintObjectRef.get(), "nodes"));
        DUCT_TRY_ASSIGN(auto blueprint, DecodeGraph(blueprintNodesField.get()));
        DUCT_TRY_ASSIGN(auto blueprintRootField, Field(blueprintObjectRef.get(), "root"));
        DUCT_TRY_ASSIGN(auto blueprintRoot,
                        GraphNode(blueprint, blueprintRootField.get(), "blueprint.root"));
        DUCT_TRY_ASSIGN(auto placementField, Field(groupObject, "placement"));
        DUCT_TRY_ASSIGN(auto placementObjectRef, Object(placementField.get(), "placement"));
        const auto& placementObject = placementObjectRef.get();
        DUCT_TRY_ASSIGN(auto kindField, Field(placementObject, "kind"));
        DUCT_TRY_ASSIGN(auto kind, String(kindField.get(), "placement.kind"));
        FloatingRecoveryPlacement placement;
        if (kind == "stored") {
            DUCT_TRY(RequireFields(placementObject, {"kind", "logicalRect"}));
            DUCT_TRY_ASSIGN(auto rectField, Field(placementObject, "logicalRect"));
            DUCT_TRY_ASSIGN(auto rect, DecodeRect(rectField.get()));
            placement = StoredFloatingRecoveryPlacement{.logicalRect = rect};
        } else if (kind == "visible") {
            DUCT_TRY(RequireFields(placementObject, {"kind", "root"}));
            DUCT_TRY_ASSIGN(auto rootField, Field(placementObject, "root"));
            DUCT_TRY_ASSIGN(auto root, GraphNode(graph, rootField.get(), "placement.root"));
            placement = VisibleFloatingRecoveryPlacement{.root = root};
        } else {
            return CodecError<AcceptedState>(
                "Editor Workspace floating recovery placement is unsupported");
        }
        state.hidden.floatingGroups.push_back({
            .id = RecoveryGroupId{id},
            .blueprint = {.root = blueprintRoot, .nodes = std::move(blueprint.arena)},
            .placement = std::move(placement),
        });
    }
    return Result<AcceptedState>::Ok(std::move(state));
}

} // namespace

auto Encode(const PersistenceState& state, const FrozenPaneRegistry& paneRegistry)
    -> Result<std::string> {
    DUCT_TRY(ValidateAcceptedState(state.acceptedState, paneRegistry));
    DUCT_TRY(ValidateViewportWorkspaceState(state.viewport));
    DUCT_TRY_ASSIGN(auto stateJson, EncodeAcceptedState(state.acceptedState, state.viewport));
    const auto root = JsonObjectValue({
        {"schema", JsonString(std::string(kSchema))},
        {"version", JsonNumber(kSchemaVersion)},
        {"state", std::move(stateJson)},
    });
    std::ostringstream output;
    WriteJson(output, root, 0U);
    output << '\n';
    return Result<std::string>::Ok(output.str());
}

auto Decode(std::string_view json, const CodecContext& context) -> Result<PersistenceState> {
    if (json.empty() || json.size() > kMaximumFileBytes) {
        return CodecError<PersistenceState>(
            "Editor Workspace JSON size is outside the supported range");
    }
    DUCT_TRY_ASSIGN(auto root, JsonParser(json).Parse());
    DUCT_TRY_ASSIGN(auto rootObjectRef, Object(root, "root"));
    const auto& rootObject = rootObjectRef.get();
    DUCT_TRY(RequireFields(rootObject, {"schema", "version", "state"}));
    DUCT_TRY_ASSIGN(auto schemaField, Field(rootObject, "schema"));
    DUCT_TRY_ASSIGN(auto schema, String(schemaField.get(), "schema"));
    if (schema != kSchema) {
        return CodecError<PersistenceState>("Editor Workspace schema is unsupported",
                                            ErrorCode::SchemaVersionMismatch);
    }
    DUCT_TRY_ASSIGN(auto versionField, Field(rootObject, "version"));
    DUCT_TRY_ASSIGN(auto version, IntegerValue<std::uint32_t>(versionField.get(), "version"));
    if (version != kSchemaVersion) {
        return CodecError<PersistenceState>("Editor Workspace schema version is unsupported",
                                            ErrorCode::SchemaVersionMismatch);
    }
    DUCT_TRY_ASSIGN(auto stateField, Field(rootObject, "state"));
    DUCT_TRY_ASSIGN(auto state, DecodeAcceptedState(stateField.get()));
    DUCT_TRY_ASSIGN(auto stateObject, Object(stateField.get(), "state"));
    DUCT_TRY_ASSIGN(auto viewportField, Field(stateObject.get(), "viewport"));
    DUCT_TRY_ASSIGN(auto viewport, DecodeViewport(viewportField.get()));
    DUCT_TRY(ValidateAcceptedState(state, context.paneRegistry));
    DUCT_TRY_ASSIGN(auto geometry, SolveGeometry({
                                       .layout = state.layout,
                                       .paneRegistry = context.paneRegistry,
                                       .anchors = state.anchors,
                                       .toolStation = state.toolStation,
                                       .workspaceRect = context.workspaceRect,
                                       .viewportSizeContract = context.viewportSizeContract,
                                       .splitterThickness = context.splitterThickness,
                                       .uiScale = context.uiScale,
                                       .sizeTier = context.sizeTier,
                                       .paneTabHeight = context.paneTabHeight,
                                   }));
    (void)geometry;
    return Result<PersistenceState>::Ok({std::move(state), std::move(viewport)});
}

auto SaveAtomic(const PersistenceState& state, const std::filesystem::path& path,
                const FrozenPaneRegistry& paneRegistry) -> Result<void> {
    DUCT_TRY_ASSIGN(auto json, Encode(state, paneRegistry));
    return io::WriteTextFileAtomic(path, json, "SaveEditorWorkspaceAtomic");
}

auto Load(const std::filesystem::path& path, const CodecContext& context)
    -> Result<PersistenceState> {
    if (path.empty()) {
        return CodecError<PersistenceState>("Editor Workspace path must not be empty",
                                            ErrorCode::InvalidPath);
    }
    std::error_code sizeError;
    const auto size = std::filesystem::file_size(path, sizeError);
    if (sizeError || size == 0U || size > kMaximumFileBytes) {
        return CodecError<PersistenceState>(
            "Editor Workspace file size cannot be read or is outside the supported range",
            ErrorCode::InvalidData);
    }
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        return CodecError<PersistenceState>("Editor Workspace file cannot be opened",
                                            ErrorCode::PermissionDenied);
    }
    std::string json(static_cast<std::size_t>(size), '\0');
    input.read(json.data(), static_cast<std::streamsize>(json.size()));
    if (!input || input.gcount() != static_cast<std::streamsize>(json.size())) {
        return CodecError<PersistenceState>("Editor Workspace file cannot be read completely",
                                            ErrorCode::PlatformFailure);
    }
    return Decode(json, context);
}

} // namespace duct::editor::workspace
