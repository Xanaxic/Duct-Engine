#pragma once

#include "engine/core/error/result.h"

#include <memory>

namespace duct::dgui {

struct VirtualListDesc {
    int itemCount = 0;
    float itemHeight = 0.0F;
};

struct VirtualListRange {
    int start = 0;
    int end = 0;
};

struct VirtualListStep {
    bool visible = false;
    VirtualListRange range{};
};

class VirtualList {
  public:
    VirtualList();
    ~VirtualList();

    VirtualList(const VirtualList&) = delete;
    auto operator=(const VirtualList&) -> VirtualList& = delete;
    VirtualList(VirtualList&&) noexcept;
    auto operator=(VirtualList&&) noexcept -> VirtualList&;

    [[nodiscard]] auto Begin(const VirtualListDesc& desc) -> Result<void>;
    [[nodiscard]] auto Step() -> Result<VirtualListStep>;
    [[nodiscard]] auto End() -> Result<void>;
    [[nodiscard]] auto IsActive() const noexcept -> bool;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace duct::dgui
