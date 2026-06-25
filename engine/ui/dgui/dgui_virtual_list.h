#pragma once

#include "engine/core/error/result.h"

#include <memory>

namespace duct::dgui {

struct DguiVirtualListDesc {
    int itemCount = 0;
    float itemHeight = 0.0F;
};

struct DguiVirtualListRange {
    int start = 0;
    int end = 0;
};

struct DguiVirtualListStep {
    bool visible = false;
    DguiVirtualListRange range{};
};

class DguiVirtualList {
  public:
    DguiVirtualList();
    ~DguiVirtualList();

    DguiVirtualList(const DguiVirtualList&) = delete;
    auto operator=(const DguiVirtualList&) -> DguiVirtualList& = delete;
    DguiVirtualList(DguiVirtualList&&) noexcept;
    auto operator=(DguiVirtualList&&) noexcept -> DguiVirtualList&;

    [[nodiscard]] auto Begin(const DguiVirtualListDesc& desc) -> Result<void>;
    [[nodiscard]] auto Step() -> Result<DguiVirtualListStep>;
    [[nodiscard]] auto End() -> Result<void>;
    [[nodiscard]] auto IsActive() const noexcept -> bool;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace duct::dgui
