#include "engine/scene/components/ocean.h"

#include <gtest/gtest.h>

#include <limits>
#include <utility>

namespace {

namespace scene = duct::scene;

TEST(OceanComponent, PresetsOnlyChangeSeaState) {

    scene::OceanComponent ocean;

    EXPECT_FLOAT_EQ(ocean.seaState, 2.0F);

    EXPECT_FLOAT_EQ(ocean.swellWavelength, 300.0F);

    EXPECT_FLOAT_EQ(ocean.waterDepth, 200.0F);

    EXPECT_EQ(scene::OceanResolution(ocean.quality), 512U);

    ocean.waveScale = 1.4F;

    ocean.foamEnabled = false;

    for (const auto [preset, state] : {std::pair{scene::OceanPreset::Calm, 0.5F},

                                       std::pair{scene::OceanPreset::Storm, 7.0F},

                                       std::pair{scene::OceanPreset::Breeze, 2.0F}}) {

        scene::ApplyOceanPreset(ocean, preset);

        EXPECT_EQ(ocean.preset, preset);

        EXPECT_FLOAT_EQ(ocean.seaState, state);

        EXPECT_FLOAT_EQ(ocean.waveScale, 1.4F);

        EXPECT_FALSE(ocean.foamEnabled);
    }
}

TEST(OceanComponent, SwellWavelengthDomainAndInvalidValuesAreRejected) {

    scene::OceanComponent ocean;

    for (float wavelength : {150.0F, 1500.0F}) {

        ocean.swellWavelength = wavelength;

        EXPECT_EQ(scene::ValidateOceanFields(ocean), scene::OceanFieldIssue::None);
    }

    for (float wavelength : {149.0F, 1501.0F, std::numeric_limits<float>::quiet_NaN()}) {

        ocean.swellWavelength = wavelength;

        EXPECT_EQ(scene::ValidateOceanFields(ocean), scene::OceanFieldIssue::ScalarRange);
    }
}

} // namespace
