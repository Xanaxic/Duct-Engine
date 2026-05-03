#pragma once

#include "engine/resource/resource_base.h"
#include "engine/resource/resource_traits.h"

#include <cstddef>
#include <utility>
#include <vector>

namespace duct::resource {

class RawData : public ResourceBase {
public:
    // Constructors use ResourceTypeHash directly so they can be inline —
    // the trait specialization (DUCT_RESOURCE_TRAITS below) is not yet visible.
    // ResourceTypeHash("duct.resource.RawData") produces the same hash as
    // ResourceTraits<RawData>::GetTypeHash(), computed at compile time.
    RawData() : ResourceBase(ResourceTypeHash("duct.resource.RawData")) {}

    explicit RawData(std::vector<std::byte> data)
        : ResourceBase(ResourceTypeHash("duct.resource.RawData")), data_(std::move(data)) {}

    [[nodiscard]] auto GetData() const noexcept -> const std::vector<std::byte>&;
    [[nodiscard]] auto GetSize() const noexcept -> std::size_t;

private:
    std::vector<std::byte> data_;
};

} // namespace duct::resource

DUCT_RESOURCE_TRAITS(duct::resource::RawData, "duct.resource.RawData")
