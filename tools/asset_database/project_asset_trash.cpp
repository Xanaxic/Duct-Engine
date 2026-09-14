#include "project_asset_trash.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/io/path_codec.h"
#include <algorithm>
#include <fstream>
#include <nlohmann/json.hpp>

namespace duct::asset_database {
namespace {

auto ValidHash(std::string_view value) -> bool {
    return value.size() == 64 && std::ranges::all_of(value, [](char c) {
               return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
           });
}
auto ValidateRelative(std::string_view value) -> Result<void> {
    DUCT_TRY_ASSIGN(auto path, io::PathFromUtf8(value));
    if (path.empty() || path.is_absolute() || path.has_root_name() ||
        std::ranges::any_of(path, [](const auto& part) { return part == "." || part == ".."; }))
        return Result<void>::Err(Error(ErrorCode::InvalidData, "Asset Trash record is invalid",
                                       ErrorSubsystem::Tooling));
    return Result<void>::Ok();
}
} // namespace
auto ParseTrashRecord(std::span<const std::byte> bytes) -> Result<TrashRecord> {
    if (bytes.empty() || bytes.size() > 1024U * 1024U)
        return Result<TrashRecord>::Err(Error(
            ErrorCode::InvalidData, "Asset Trash record is invalid", ErrorSubsystem::Tooling));
    try {
        const auto json = nlohmann::json::parse(bytes.begin(), bytes.end());
        if (json.at("schemaVersion") != 1)
            return Result<TrashRecord>::Err(Error(
                ErrorCode::InvalidData, "Asset Trash record is invalid", ErrorSubsystem::Tooling));
        TrashRecord record;
        DUCT_TRY_ASSIGN(record.sourceId,
                        core::ParseAssetId(json.at("sourceId").get<std::string>()));
        record.sourcePath = json.at("sourcePath").get<std::string>();
        record.metadataHash = json.at("metadataHash").get<std::string>();
        if (record.sourceId.IsNull() || !ValidHash(record.metadataHash))
            return Result<TrashRecord>::Err(Error(
                ErrorCode::InvalidData, "Asset Trash record is invalid", ErrorSubsystem::Tooling));
        DUCT_TRY(ValidateRelative(record.sourcePath));
        const auto& inputs = json.at("inputs");
        if (!inputs.is_object() || inputs.empty() || inputs.size() > 4096)
            return Result<TrashRecord>::Err(Error(
                ErrorCode::InvalidData, "Asset Trash record is invalid", ErrorSubsystem::Tooling));
        for (const auto& [path, hash] : inputs.items()) {
            DUCT_TRY(ValidateRelative(path));
            const auto text = hash.get<std::string>();
            if (!ValidHash(text))
                return Result<TrashRecord>::Err(Error(ErrorCode::InvalidData,
                                                      "Asset Trash record is invalid",
                                                      ErrorSubsystem::Tooling));
            record.inputHashes.emplace(path, text);
        }
        return Result<TrashRecord>::Ok(std::move(record));
    } catch (const nlohmann::json::exception&) {
        return Result<TrashRecord>::Err(Error(
            ErrorCode::InvalidData, "Asset Trash record is invalid", ErrorSubsystem::Tooling));
    }
}
auto SerializeTrashRecord(const TrashRecord& record) -> Result<std::vector<std::byte>> {
    const nlohmann::ordered_json json{{"schemaVersion", 1},
                                      {"sourceId", core::FormatGuid(record.sourceId)},
                                      {"sourcePath", record.sourcePath},
                                      {"metadataHash", record.metadataHash},
                                      {"inputs", record.inputHashes}};
    const auto text = json.dump(2);
    const auto bytes = std::as_bytes(std::span(text.data(), text.size()));
    DUCT_TRY_ASSIGN(auto checked, ParseTrashRecord(bytes));
    (void)checked;
    return Result<std::vector<std::byte>>::Ok({bytes.begin(), bytes.end()});
}
auto LoadTrashRecord(const std::filesystem::path& root, core::AssetId id) -> Result<TrashRecord> {
    std::ifstream file(TrashRoot(root, id) / "record.json", std::ios::binary | std::ios::ate);
    const auto count = file.tellg();
    if (!file || count <= 0 || count > 1024 * 1024)
        return Result<TrashRecord>::Err(Error(
            ErrorCode::InvalidData, "Asset Trash record is invalid", ErrorSubsystem::Tooling));
    std::vector<std::byte> bytes(static_cast<std::size_t>(count));
    file.seekg(0);
    file.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    if (!file || file.peek() != std::char_traits<char>::eof())
        return Result<TrashRecord>::Err(Error(
            ErrorCode::InvalidData, "Asset Trash record is invalid", ErrorSubsystem::Tooling));
    DUCT_TRY_ASSIGN(auto record, ParseTrashRecord(bytes));
    if (record.sourceId != id)
        return Result<TrashRecord>::Err(Error(
            ErrorCode::InvalidData, "Asset Trash record is invalid", ErrorSubsystem::Tooling));
    return Result<TrashRecord>::Ok(std::move(record));
}
auto TrashRoot(const std::filesystem::path& root, core::AssetId id) -> std::filesystem::path {
    return root / ".duct/trash" / core::FormatGuid(id);
}
} // namespace duct::asset_database
