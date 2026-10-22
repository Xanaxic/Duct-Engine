add_library(duct_asset_manifest_io STATIC
    asset_manifest_json.h
    asset_manifest_json.cpp
    environment_metadata.h
    environment_metadata.cpp
    asset_manifest_load_mount.cpp
    gltf_source_description.h
    gltf_source_description.cpp
)

target_include_directories(duct_asset_manifest_io PUBLIC
    ${PROJECT_SOURCE_DIR}
)

find_package(nlohmann_json CONFIG REQUIRED)

target_link_libraries(duct_asset_manifest_io PUBLIC
    duct_resource
)

target_link_libraries(duct_asset_manifest_io PRIVATE
    nlohmann_json::nlohmann_json
)

target_compile_features(duct_asset_manifest_io PUBLIC cxx_std_20)

target_compile_definitions(duct_asset_manifest_io PUBLIC
    $<$<CONFIG:Debug>:DUCT_DEBUG>
    $<$<CONFIG:RelWithDebInfo>:DUCT_DEVELOPMENT>
    $<$<CONFIG:Release>:DUCT_RELEASE>
)

if(WIN32)
    target_compile_definitions(duct_asset_manifest_io PUBLIC DUCT_PLATFORM_WINDOWS)
elseif(UNIX AND NOT APPLE)
    target_compile_definitions(duct_asset_manifest_io PUBLIC DUCT_PLATFORM_LINUX)
endif()

duct_set_target_warnings(duct_asset_manifest_io)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    asset_manifest_json.h
    asset_manifest_json.cpp
    environment_metadata.h
    environment_metadata.cpp
    asset_manifest_load_mount.cpp
    gltf_source_description.h
    gltf_source_description.cpp
)
