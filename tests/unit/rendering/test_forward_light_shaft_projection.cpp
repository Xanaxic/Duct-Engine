#include "engine/rendering/pipelines/forward/light_shaft_pass.h"

#include "engine/core/math/vec3.h"

#include <gtest/gtest.h>
#include <utility>

TEST(ForwardLightShaftProjection, FourEdgesFadeUsingUnclampedLogicalCoordinates) {
    using namespace duct;
    using render_pipeline_forward::ProjectLightShaftSun;
    const auto projection = math::float4x4::TryPerspective(1.F, 1.F, .1F, 100.F).Unwrap();
    const auto viewDirection = [&](math::float2 uv) {
        return math::Normalize(math::float3{(2.F * uv.x - 1.F) / projection.m[0][0],
                                            (2.F * uv.y - 1.F) / projection.m[1][1], -1.F});
    };
    const auto center = ProjectLightShaftSun(projection, {0, 0, -1});
    ASSERT_TRUE(center.has_value());
    EXPECT_EQ(center->uv, (math::float2{.5F, .5F}));
    EXPECT_FLOAT_EQ(center->fade, 1.F);
    for (const auto direction : {math::float2{1, 0}, {-1, 0}, {0, 1}, {0, -1}}) {
        for (const auto [offset, fade] : {std::pair{.5F, 1.F}, {.6F, .5F}}) {
            const auto uv = math::float2{.5F, .5F} + direction * offset;
            const auto sun = ProjectLightShaftSun(projection, viewDirection(uv));
            ASSERT_TRUE(sun.has_value());
            EXPECT_NEAR(sun->uv.x, uv.x, 1e-6F);
            EXPECT_NEAR(sun->uv.y, uv.y, 1e-6F);
            EXPECT_NEAR(sun->fade, fade, 1e-6F);
        }
        EXPECT_FALSE(ProjectLightShaftSun(projection,
                                          viewDirection(math::float2{.5F, .5F} + direction * .7F))
                         .has_value());
        float lastFade = 1.F;
        for (int step = -2; step <= 22; ++step) {
            const auto sample = ProjectLightShaftSun(
                projection, viewDirection(math::float2{.5F, .5F} +
                                          direction * (.5F + .01F * static_cast<float>(step))));
            const float fade = sample ? sample->fade : 0.F;
            EXPECT_LE(fade, lastFade);
            EXPECT_LE(lastFade - fade, .08F);
            lastFade = fade;
        }
    }
    EXPECT_FALSE(ProjectLightShaftSun(projection, {0, 0, 1}).has_value());
    EXPECT_FALSE(ProjectLightShaftSun(math::float4x4::Ortho(-1, 1, -1, 1, .1F, 40.F), {0, 0, -1})
                     .has_value());
}
