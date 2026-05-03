#include "engine/resource/resource_types/raw_data.h"

namespace duct::resource {

auto RawData::GetData() const noexcept -> const std::vector<std::byte>& { return data_; }

auto RawData::GetSize() const noexcept -> std::size_t { return data_.size(); }

} // namespace duct::resource

auto duct::resource::ResourceTraits<duct::resource::RawData>::LoadFromBytes(
    std::span<const std::byte> data) -> Result<duct::resource::RawData> {
    return Result<duct::resource::RawData>::Ok(
        duct::resource::RawData(std::vector<std::byte>(data.begin(), data.end())));
}
