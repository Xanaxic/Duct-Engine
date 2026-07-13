#include "engine/core/identity/project_id.h"

#include <gtest/gtest.h>
#include <string>
#include <type_traits>

TEST(ProjectId, StrongGuidTypeParsesCanonicalUuid) {
    duct::core::ProjectId id{0x8F65773957DB4FC8ULL, 0xB0A846FD018AE5E8ULL};
    const std::string text = duct::core::FormatGuid(id);
    EXPECT_EQ(text, "8f657739-57db-4fc8-b0a8-46fd018ae5e8");

    auto parsed = duct::core::ParseProjectId(text);
    ASSERT_TRUE(parsed.IsOk()) << parsed.GetError().Message();
    EXPECT_EQ(parsed.Unwrap(), id);
}

TEST(ProjectId, ProjectIdIsNotImplicitlyAssetId) {
    static_assert(sizeof(duct::core::ProjectId) == 16);
    static_assert(!std::is_convertible_v<duct::core::ProjectId, duct::core::Guid>);
    EXPECT_TRUE(duct::core::ProjectId::Null().IsNull());
}

TEST(ProjectId, GeneratedProjectIdIsUuidV4) {
    const auto id = duct::core::GenerateProjectIdV4();
    ASSERT_FALSE(id.IsNull());
    const std::string text = duct::core::FormatGuid(id);
    EXPECT_EQ(text.size(), 36U);
    EXPECT_EQ(text[14], '4');
    EXPECT_TRUE(text[19] == '8' || text[19] == '9' || text[19] == 'a' || text[19] == 'b');
}
