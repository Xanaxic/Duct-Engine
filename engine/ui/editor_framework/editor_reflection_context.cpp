#include "engine/ui/editor_framework/editor_reflection_context.h"

#include "engine/camera/camera_component.h"
#include "engine/scene/components/transform.h"
#include "engine/serialization/reflection_registry.h"

#include <utility>

namespace duct::editor_framework {

auto EditorReflectionContext::Create() -> Result<EditorReflectionContext> {
    EditorReflectionContext context;
    if (auto result = context.RegisterBuiltinComponents(); result.IsErr()) {
        return Result<EditorReflectionContext>::Err(result.GetError(),
                                                    std::string(result.GetMessage()));
    }
    return Result<EditorReflectionContext>::Ok(std::move(context));
}

auto EditorReflectionContext::RegisterBuiltinComponents() -> Result<void> {
    // Transform: reflection metadata + read-only and mutable inspector accessors.
    {
        serial::ReflectionRegistry reflection(typeRegistry_);
        if (auto result = scene::Transform::RegisterReflection(reflection); result.IsErr()) {
            return result;
        }
        if (auto result = inspectorRegistry_.RegisterComponent<scene::Transform>(
                scene::Transform::StaticTypeHash());
            result.IsErr() && result.GetError() != ErrorCode::AlreadyExists) {
            return result;
        }
        if (auto result = editorRegistry_.RegisterComponent<scene::Transform>(
                scene::Transform::StaticTypeHash());
            result.IsErr() && result.GetError() != ErrorCode::AlreadyExists) {
            return result;
        }
    }

    // CameraComponent (incl. the ProjectionType enum) via its own helper, which
    // registers reflection metadata plus read-only and mutable accessors.
    if (auto result =
            camera::RegisterCameraReflection(typeRegistry_, inspectorRegistry_, editorRegistry_);
        result.IsErr()) {
        return result;
    }

    return Result<void>::Ok();
}

} // namespace duct::editor_framework
