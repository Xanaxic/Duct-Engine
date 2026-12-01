add_subdirectory(resource_types)

add_library(duct_resource STATIC
    asset_manifest.h
    asset_manifest.cpp
    internal/asset_manifest_internal.h
    manifest_dependency_usage.cpp
    asset_kind_registry.h
    asset_kind_registry.cpp
    asset_manifest_mount.cpp
    asset_registry.h
    asset_registry.cpp
    load_plan.h
    load_plan.cpp
    material_texture_source.h
    material_texture_source.cpp
    resource.cpp
    resource_base.h
    resource_base.cpp
    resource_handle.h
    resource_load_queue.cpp
    resource_load_queue.h
    resource_load_request.h
    resource_load_status.h
    resource_ref.h
    resource_ref_resolve.h
    resource_file_extensions.h
    resource_registry.h
    resource_registry.cpp
    resource_traits.h
    resource_types/resource_binary_io.h
    resource_types/material_resource.h
    resource_types/material_resource.cpp
    resource_types/environment_resource.h
    resource_types/environment_resource.cpp
    resource_types/reflection_probe_resource.h
    resource_types/reflection_probe_resource.cpp
    resource_types/irradiance_volume_resource.h
    resource_types/irradiance_volume_resource.cpp
    resource_types/lightmap_codec.h
    resource_types/lightmap_codec.cpp
    resource_types/lightmap_resource.h
    resource_types/lightmap_resource.cpp
    resource_types/mesh_resource.h
    resource_types/raw_data.h
    resource_types/raw_data.cpp
    resource_types/texture_resource.h
    resource_types/texture_resource.cpp
)

target_sources(duct_resource PRIVATE $<TARGET_OBJECTS:duct_mesh_resource_kernel>)

target_include_directories(duct_resource PUBLIC
    ${PROJECT_SOURCE_DIR}
)

target_link_libraries(duct_resource PUBLIC
    duct_core
)

target_compile_features(duct_resource PUBLIC cxx_std_20)

target_compile_definitions(duct_resource PUBLIC
    $<$<CONFIG:Debug>:DUCT_DEBUG>
    $<$<CONFIG:RelWithDebInfo>:DUCT_DEVELOPMENT>
    $<$<CONFIG:Release>:DUCT_RELEASE>
)

if(WIN32)
    target_compile_definitions(duct_resource PUBLIC DUCT_PLATFORM_WINDOWS)
elseif(UNIX AND NOT APPLE)
    target_compile_definitions(duct_resource PUBLIC DUCT_PLATFORM_LINUX)
endif()

duct_set_target_warnings(duct_resource)
duct_target_precompiled_headers(duct_resource)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    asset_manifest.h
    asset_manifest.cpp
    internal/asset_manifest_internal.h
    manifest_dependency_usage.cpp
    asset_kind_registry.h
    asset_kind_registry.cpp
    asset_manifest_mount.cpp
    asset_registry.h
    asset_registry.cpp
    load_plan.h
    load_plan.cpp
    material_texture_source.h
    material_texture_source.cpp
    resource.cpp
    resource_base.h
    resource_base.cpp
    resource_handle.h
    resource_load_queue.cpp
    resource_load_queue.h
    resource_load_request.h
    resource_load_status.h
    resource_ref.h
    resource_ref_resolve.h
    resource_file_extensions.h
    resource_registry.h
    resource_registry.cpp
    resource_traits.h
    resource_types/resource_binary_io.h
    resource_types/material_resource.h
    resource_types/material_resource.cpp
    resource_types/environment_resource.h
    resource_types/environment_resource.cpp
    resource_types/reflection_probe_resource.h
    resource_types/reflection_probe_resource.cpp
    resource_types/irradiance_volume_resource.h
    resource_types/irradiance_volume_resource.cpp
    resource_types/lightmap_codec.h
    resource_types/lightmap_codec.cpp
    resource_types/lightmap_resource.h
    resource_types/lightmap_resource.cpp
    resource_types/mesh_resource.h
    resource_types/mesh_resource.cpp
    resource_types/raw_data.h
    resource_types/raw_data.cpp
    resource_types/texture_resource.h
    resource_types/texture_resource.cpp
)
