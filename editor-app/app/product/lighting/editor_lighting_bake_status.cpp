#include "editor_lighting_bake_internal.h"

#include "editor-app/app/product/editor_lightmap_bake.h"
#include "editor-app/app/workbench/document/editor_document_controller.h"
#include "editor-app/app/workbench/document/editor_scene_document.h"
#include "engine/core/math/packing.h"
#include "engine/core/profiler/profiler.h"
#include "engine/rendering/scene_renderer/loaded_resource_resolver.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_registry.h"
#include "engine/scene/components/environment.h"
#include "engine/scene/components/irradiance_volume.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/scene_world.h"
#include "engine/scene/systems/compute_world_transforms.h"
#include "lightmap_bake_stream.h"

#include <algorithm>
#include <array>
#include <map>
#include <utility>

namespace duct::editor {

auto FormatLightingCount(std::uint64_t value) -> std::string {
    auto text = std::to_string(value);
    for (auto i = static_cast<std::ptrdiff_t>(text.size()) - 3; i > 0; i -= 3)
        text.insert(static_cast<std::size_t>(i), ",");
    return text;
}
namespace {
auto Activity(const LightingBakeStatus& status) -> std::string {
    if (status.saving)
        return "Saving";
    switch (status.phase) {
    case LightingBakePhase::Queued:
        return "Queued";
    case LightingBakePhase::Capturing:
    case LightingBakePhase::Filtering:
    case LightingBakePhase::Uploading:
        if (status.stage != LightingBakeStage::Reflections)
            return "Baking " + FormatLightingCount(status.completedProbes) + "/" +
                   FormatLightingCount(status.totalProbes);
        return "Baking " + FormatLightingCount(status.activeSamples) + "/" +
               FormatLightingCount(status.targetSamples);
    case LightingBakePhase::Cancelled:
        return "Cancelled";
    case LightingBakePhase::Failed:
        return "Failed";
    default:
        return {};
    }
}
} // namespace
auto FormatLightingProbeState(LightingProbeState state, std::string_view activity) -> std::string {
    if (state.invalid != scene::ReflectionProbeInvalidReason::None) {
        switch (state.invalid) {
        case scene::ReflectionProbeInvalidReason::BoxSize:
            return "Box size must be positive";
        case scene::ReflectionProbeInvalidReason::CaptureOutside:
            return "Capture point outside box";
        default:
            return "Invalid value";
        }
    }
    std::string text;
    switch (state.validity) {
    case LightingProbeValidity::NotBaked:
        text = "Not baked";
        break;
    case LightingProbeValidity::OutOfDate:
        text = "Out of date";
        break;
    case LightingProbeValidity::Preview:
        text = "Preview";
        break;
    case LightingProbeValidity::NotSaved:
        text = "Not saved";
        break;
    case LightingProbeValidity::Baked:
        text = "Baked";
        break;
    }
    if (!activity.empty())
        text += " · " + std::string(activity);
    return text;
}

auto LightingBake::ProbeState(core::SceneEntityId id) const -> LightingProbeState {
    const auto invalid = impl_->status.invalidProbes.find(id);
    if (invalid != impl_->status.invalidProbes.end())
        return {.invalid = invalid->second};
    bool linked = false;
    if (impl_->observed) {
        const auto entity = impl_->observed->world->FindBySceneId(id);
        if (entity)
            if (const auto* probe =
                    impl_->observed->world->GetWorld().TryGetComponent<scene::ReflectionProbe>(
                        *entity))
                linked = !probe->reflection.IsNull();
    }
    const bool preview = impl_->current && impl_->current->probeIds.contains(id);
    if (preview && impl_->current->reflectionInputs == impl_->inputs.reflections &&
        impl_->status.preview == LightingPreviewValidity::Current) {
        if (!impl_->current->finalReflections)
            return {.validity = LightingProbeValidity::Preview};
        return {.validity = linked && impl_->publishedProbes.contains(id)
                                ? LightingProbeValidity::Baked
                                : LightingProbeValidity::NotSaved};
    }
    return {.validity = linked && impl_->completedReflections == impl_->inputs.reflections
                            ? LightingProbeValidity::Baked
                        : preview || linked ? LightingProbeValidity::OutOfDate
                                            : LightingProbeValidity::NotBaked};
}

auto LightingBake::ProbeText(core::SceneEntityId id) const -> std::string {
    return FormatLightingProbeState(ProbeState(id), ActivityText());
}

auto LightingBake::VolumeState(core::SceneEntityId id) const -> LightingVolumeState {
    const resource::IrradianceVolumeResourceDesc* data = nullptr;
    if (impl_->current)
        for (const auto& volume : impl_->current->irradiance)
            if (volume->description.volumeId == id)
                data = &volume->description;
    const bool preview = data != nullptr;
    bool linked = false;
    if (impl_->observed) {
        const auto entity = impl_->observed->world->FindBySceneId(id);
        const auto* volume =
            entity ? impl_->observed->world->GetWorld().TryGetComponent<scene::IrradianceVolume>(
                         *entity)
                   : nullptr;
        if (volume && !volume->irradiance.IsNull()) {
            auto loaded = scene_renderer::FindLoadedResourceRef(volume->irradiance, impl_->assets,
                                                                impl_->resources);
            if (loaded.IsOk()) {
                auto resource = impl_->resources.Get(loaded.Unwrap());
                if (resource.IsOk()) {
                    linked = true;
                    if (!data)
                        data = &resource.Unwrap().get().GetDesc();
                }
            }
        }
    }
    LightingVolumeState state;
    if (preview && (impl_->current->finalIrradiance
                        ? impl_->completedIrradiance == impl_->inputs.irradiance
                        : impl_->completedPreview && impl_->completedPreview->irradianceInputs ==
                                                         impl_->inputs.irradiance)) {
        state.validity = !impl_->current->finalIrradiance ? LightingProbeValidity::Preview
                         : linked && impl_->publishedVolumes.contains(id)
                             ? LightingProbeValidity::Baked
                             : LightingProbeValidity::NotSaved;
    } else {
        state.validity = linked && impl_->completedIrradiance == impl_->inputs.irradiance
                             ? LightingProbeValidity::Baked
                         : preview || linked ? LightingProbeValidity::OutOfDate
                                             : LightingProbeValidity::NotBaked;
    }
    if (data) {
        state.probeCount = static_cast<std::uint32_t>(data->grid.ProbeCount());
        for (std::uint32_t i = 0; i < state.probeCount; ++i) {
            std::uint16_t valid;
            std::memcpy(&valid, data->probeData.data() + data->grid.SkyIndex(i) * 8 + 6,
                        sizeof(valid));
            state.invalidProbes += math::HalfBitsToFloat(valid) == 0 ? 1U : 0U;
        }
    }
    if (impl_->status.stage != LightingBakeStage::Reflections ||
        (impl_->status.saving && impl_->bakeIrradiance) ||
        (impl_->status.phase == LightingBakePhase::Queued &&
         state.validity != LightingProbeValidity::Baked))
        state.activity = Activity(impl_->status);
    return state;
}

auto LightingBake::VolumeText(core::SceneEntityId id) const -> std::string {
    const auto state = VolumeState(id);
    return FormatLightingProbeState({state.validity}, state.activity);
}

auto LightingBake::ActivityText() const -> std::string {
    if (impl_->status.stage != LightingBakeStage::Reflections)
        return HasWork() && impl_->bakeReflections ? "Queued" : "";
    return Activity(impl_->status);
}
auto LightingBake::LightmapsNeedRebake() const noexcept -> bool {
    if (!impl_->observed || impl_->observed->documentGeneration() != impl_->observedGeneration)
        return false;
    const auto& world = *impl_->observed->world;
    const auto* mounted = world.GetLightmaps();
    return mounted ? mounted->inputRevision != impl_->inputs.lightmaps ||
                         mounted->bakeSettings != world.GetLightmapBakeSettings() ||
                         mounted->samplePairs !=
                             LightmapFixedPairs(world.GetLightmapBakeSettings(),
                                                impl_->observed->quality.lightmapPairs)
                   : !world.GetBakedLightmapAssetId().IsNull();
}
auto LightingBake::StatusText() const -> std::string {
    if (impl_->upToDateFeedback)
        return "Up to date.";
    const auto phase = impl_->status.phase;
    const bool baking = phase == LightingBakePhase::Capturing ||
                        phase == LightingBakePhase::Filtering ||
                        phase == LightingBakePhase::Uploading;
    if (impl_->status.stage == LightingBakeStage::Lightmaps && impl_->lightmapPreparation)
        return "Preparing lightmaps\xE2\x80\xA6";
    if (impl_->pendingLightmapMount)
        return "Uploading lightmaps\xE2\x80\xA6";
    if (impl_->pendingLightmapPublication || impl_->PublishingLightmap())
        return "Saving";
    if (baking) {
        if (impl_->status.stage == LightingBakeStage::Reflections && impl_->capture) {
            if (const auto shadow = impl_->capture->ShadowPreparation())
                return "Preparing reflection shadows " + FormatLightingCount(shadow->faces) + "/" +
                       FormatLightingCount(shadow->totalFaces);
        }
        const auto progress = FormatLightingCount(impl_->status.completedProbes) + "/" +
                              FormatLightingCount(impl_->status.totalProbes);
        if (impl_->status.stage == LightingBakeStage::Lightmaps && impl_->lightmapWork)
            return "Lightmaps " + std::to_string(impl_->lightmapWork->Progress().percent) + "%";
        if (impl_->status.stage != LightingBakeStage::Reflections) {
            if (!impl_->rayReady)
                return "Preparing irradiance";
            const std::string stage = impl_->status.stage == LightingBakeStage::IrradiancePreview
                                          ? "Irradiance preview"
                                          : "Irradiance";
            return stage + " " + progress;
        }
        if (impl_->status.totalProbes != 0)
            return "Reflections " + progress;
    }
    if (!impl_->observed)
        return {};
    using Validity = LightingProbeValidity;
    struct Layer {
        std::string_view name;
        Validity validity = Validity::Baked;
    };
    std::array layers{Layer{"GI"}, Layer{"Lightmaps"}, Layer{"Reflections"}};
    const auto add = [](Layer& layer, Validity state) {
        if (state == Validity::OutOfDate || layer.validity == Validity::OutOfDate)
            layer.validity = Validity::OutOfDate;
        else
            layer.validity = std::min(layer.validity, state);
    };
    const auto& scene = *impl_->observed->world;
    const auto& world = scene.GetWorld();
    world.ForEachEntityWith<const scene::IrradianceVolume>([&](auto entity, const auto&) {
        add(layers[0], VolumeState(*scene.GetSceneId(entity)).validity);
    });
    if (impl_->hasLightmapReceivers) {
        if (LightmapsNeedRebake())
            layers[1].validity = Validity::OutOfDate;
        else if (!scene.GetLightmaps())
            layers[1].validity = Validity::NotBaked;
    }
    world.ForEachEntityWith<const scene::ReflectionProbe>([&](auto entity, const auto&) {
        const auto state = ProbeState(*scene.GetSceneId(entity));
        if (state.invalid == scene::ReflectionProbeInvalidReason::None)
            add(layers[2], state.validity);
    });
    const auto describe = [&](Validity validity, std::string_view suffix) {
        std::string names;
        for (const auto& layer : layers) {
            if (layer.validity != validity)
                continue;
            if (!names.empty())
                names += ", ";
            names += layer.name;
        }
        if (!names.empty())
            names += suffix;
        return names;
    };
    if (auto stale = describe(Validity::OutOfDate, " out of date"); !stale.empty())
        return stale;
    std::string remaining;
    for (const auto& [validity, suffix] : {std::pair{Validity::NotBaked, " not baked"},
                                           {Validity::Preview, " preview"},
                                           {Validity::NotSaved, " not saved"}}) {
        auto text = describe(validity, suffix);
        if (text.empty())
            continue;
        if (!remaining.empty())
            remaining += " · ";
        remaining += text;
    }
    return remaining;
}

auto LightingBake::TakeFeedback() -> std::string {
    return std::exchange(impl_->feedback, {});
}

auto LightingBake::Status() const noexcept -> const LightingBakeStatus& {
    return impl_->status;
}
auto LightingBake::CompleteResources() const noexcept
    -> std::span<const resource::ReflectionProbeData> {
    if (!impl_->current || impl_->status.phase != LightingBakePhase::Complete ||
        impl_->status.preview != LightingPreviewValidity::Current)
        return {};
    return impl_->current->descriptions;
}

} // namespace duct::editor
