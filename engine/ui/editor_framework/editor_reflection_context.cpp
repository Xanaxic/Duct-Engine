#include "engine/ui/editor_framework/editor_reflection_context.h"

#include "engine/camera/camera_component.h"
#include "engine/core/error/result_macros.h"
#include "engine/scene/components/environment.h"
#include "engine/scene/components/irradiance_volume.h"
#include "engine/scene/components/light.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/ocean.h"
#include "engine/scene/components/reflection_probe.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/serialization/scene_component_persistence.h"

#include <utility>

namespace duct::editor_framework {

namespace {

template <typename T>
auto RegisterInspectorAccessors(ecs::ComponentInspectorRegistry& inspector,
                                ecs::ComponentEditorRegistry& editors) -> Result<void> {
    if (auto result = inspector.RegisterComponent<T>(T::StaticTypeHash());
        result.IsErr() && result.GetError().Code() != ErrorCode::AlreadyExists) {
        return result;
    }
    if (auto result = editors.RegisterComponent<T>(T::StaticTypeHash());
        result.IsErr() && result.GetError().Code() != ErrorCode::AlreadyExists) {
        return result;
    }
    return Result<void>::Ok();
}

} // namespace

auto ReflectionContext::Create() -> Result<ReflectionContext> {
    ReflectionContext context;
    if (auto result = context.RegisterBuiltinComponents(); result.IsErr()) {
        return Result<ReflectionContext>::Err(std::move(result).TakeError());
    }
    return Result<ReflectionContext>::Ok(std::move(context));
}

auto ReflectionContext::RegisterBuiltinComponents() -> Result<void> {
    // Persistable scene types must be in TypeRegistry *and* have Inspector
    // accessors before the first Load/Save. Otherwise the product frame
    // fail-closes when a selected entity carries MeshRenderer / Light /
    // Environment after those types are registered as a Save/Load side effect.
    if (auto result = scene::RegisterPersistenceDefaults(typeRegistry_); result.IsErr()) {
        return result;
    }
    if (auto result =
            RegisterInspectorAccessors<scene::Transform>(inspectorRegistry_, editorRegistry_);
        result.IsErr()) {
        return result;
    }
    if (auto result =
            RegisterInspectorAccessors<scene::MeshRenderer>(inspectorRegistry_, editorRegistry_);
        result.IsErr()) {
        return result;
    }
    if (auto result = RegisterInspectorAccessors<scene::DirectionalLight>(inspectorRegistry_,
                                                                          editorRegistry_);
        result.IsErr()) {
        return result;
    }
    DUCT_TRY(RegisterInspectorAccessors<scene::PointLight>(inspectorRegistry_, editorRegistry_));
    DUCT_TRY(RegisterInspectorAccessors<scene::SpotLight>(inspectorRegistry_, editorRegistry_));
    DUCT_TRY(
        RegisterInspectorAccessors<scene::RectangleLight>(inspectorRegistry_, editorRegistry_));
    if (auto result = RegisterInspectorAccessors<scene::EnvironmentComponent>(inspectorRegistry_,
                                                                              editorRegistry_);
        result.IsErr()) {
        return result;
    }

    if (auto result =
            RegisterInspectorAccessors<scene::ReflectionProbe>(inspectorRegistry_, editorRegistry_);
        result.IsErr()) {
        return result;
    }

    if (auto result = RegisterInspectorAccessors<scene::IrradianceVolume>(inspectorRegistry_,
                                                                          editorRegistry_);
        result.IsErr()) {
        return result;
    }

    DUCT_TRY(
        RegisterInspectorAccessors<scene::OceanComponent>(inspectorRegistry_, editorRegistry_));

    // CameraComponent reflection + accessors; its scene persistence
    // classification is registered here too, so Save never sees an
    // unclassified reflected type.
    if (auto result =
            camera::RegisterReflection(typeRegistry_, inspectorRegistry_, editorRegistry_);
        result.IsErr()) {
        return result;
    }
    if (auto result = camera::RegisterScenePersistence(typeRegistry_); result.IsErr()) {
        return result;
    }

    return Result<void>::Ok();
}

} // namespace duct::editor_framework
