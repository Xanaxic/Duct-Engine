#include "engine/platform/window_id.h"

#include <gtest/gtest.h>

#include <type_traits>
#include <unordered_set>

namespace {

using duct::platform::Hash;
using duct::platform::WindowId;

struct WindowIdHasher {
    [[nodiscard]] auto operator()(WindowId id) const noexcept -> std::size_t { return Hash(id); }
};

} // namespace

static_assert(std::is_trivially_copyable_v<WindowId>);
static_assert(std::is_standard_layout_v<WindowId>);

TEST(WindowId, DefaultValueIsInvalid) {
    constexpr WindowId id{};

    static_assert(!id.IsValid());
    static_assert(!static_cast<bool>(id));
    EXPECT_EQ(id.index, WindowId::kInvalidIndex);
    EXPECT_EQ(id.generation, 0U);
}

TEST(WindowId, RequiresBothAUsableIndexAndNonZeroGeneration) {
    constexpr WindowId valid{.index = 0, .generation = 1};
    constexpr WindowId invalidIndex{.index = WindowId::kInvalidIndex, .generation = 1};
    constexpr WindowId invalidGeneration{.index = 0, .generation = 0};

    static_assert(valid.IsValid());
    static_assert(!invalidIndex.IsValid());
    static_assert(!invalidGeneration.IsValid());
}

TEST(WindowId, EqualityAndHashIncludeGeneration) {
    const WindowId first{.index = 7, .generation = 1};
    const WindowId nextGeneration{.index = 7, .generation = 2};
    const WindowId otherSlot{.index = 8, .generation = 1};

    std::unordered_set<WindowId, WindowIdHasher> ids;
    ids.insert(first);
    ids.insert(nextGeneration);
    ids.insert(otherSlot);
    ids.insert(first);

    EXPECT_EQ(ids.size(), 3U);
    EXPECT_EQ(Hash(first), Hash(first));
}
