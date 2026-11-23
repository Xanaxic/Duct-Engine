# duct_asset_importer_core — static library for the backend-neutral import logic
# Import dependencies are private: cgltf, Assimp (non-glTF), stb_image, and xatlas.
add_library(duct_asset_importer_core STATIC
    mesh_import.h
    mesh_import.cpp
    assimp_mesh_import.h
    assimp_mesh_import.cpp
    gltf_mesh_import.h
    gltf_mesh_import.cpp
    gltf_preflight.h
    gltf_preflight.cpp
    texture_decode.h
    texture_decode.cpp
    texture_mips.h
    texture_mips.cpp
    environment_import.h
    environment_import.cpp
    environment_compression.h
    environment_compression.cpp
    material_asset_output.h
    material_asset_output.cpp
    source_package.h
    source_path_internal.h
    source_package.cpp
    project_asset_import.h
    project_asset_import.cpp
    project_asset_cache.cpp
    project_asset_files.h
    project_asset_files.cpp
)

add_subdirectory(xatlas)
target_link_libraries(duct_asset_importer_core PRIVATE duct_xatlas)

target_include_directories(duct_asset_importer_core PUBLIC
    ${PROJECT_SOURCE_DIR}
)

# stb_image — importer-private, never link or expose to runtime targets
find_package(Stb REQUIRED)
target_include_directories(duct_asset_importer_core PRIVATE ${Stb_INCLUDE_DIR})
find_path(CGLTF_INCLUDE_DIR NAMES cgltf.h REQUIRED)
target_include_directories(duct_asset_importer_core SYSTEM PRIVATE ${CGLTF_INCLUDE_DIR})

target_link_libraries(duct_asset_importer_core PUBLIC
    duct_core
    duct_resource
    duct_asset_database
)

target_compile_features(duct_asset_importer_core PUBLIC cxx_std_20)

target_compile_definitions(duct_asset_importer_core PUBLIC
    $<$<CONFIG:Debug>:DUCT_DEBUG>
    $<$<CONFIG:RelWithDebInfo>:DUCT_DEVELOPMENT>
    $<$<CONFIG:Release>:DUCT_RELEASE>
)

if(WIN32)
    target_compile_definitions(duct_asset_importer_core PUBLIC DUCT_PLATFORM_WINDOWS)
elseif(UNIX AND NOT APPLE)
    target_compile_definitions(duct_asset_importer_core PUBLIC DUCT_PLATFORM_LINUX)
endif()

duct_set_target_warnings(duct_asset_importer_core)

# Link Assimp privately so public headers don't leak Assimp types
find_package(assimp CONFIG REQUIRED)
target_link_libraries(duct_asset_importer_core PRIVATE assimp::assimp)
target_link_libraries(duct_asset_importer_core PRIVATE duct_asset_manifest_io)
target_link_libraries(duct_asset_importer_core PRIVATE duct_texture_codec duct_render_assets)
target_link_libraries(duct_asset_importer_core PRIVATE duct_jobs)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    mesh_import.h
    mesh_import.cpp
    assimp_mesh_import.h
    assimp_mesh_import.cpp
    gltf_mesh_import.h
    gltf_mesh_import.cpp
    gltf_preflight.h
    gltf_preflight.cpp
    texture_decode.h
    texture_decode.cpp
    texture_mips.h
    texture_mips.cpp
    environment_import.h
    environment_import.cpp
    environment_compression.h
    environment_compression.cpp
    material_asset_output.h
    material_asset_output.cpp
    source_package.h
    source_path_internal.h
    source_package.cpp
    project_asset_import.h
    project_asset_import.cpp
    project_asset_cache.cpp
    project_asset_files.h
    project_asset_files.cpp
)

# duct_asset_importer — CLI executable
add_executable(duct_asset_importer
    main.cpp
)

target_include_directories(duct_asset_importer PRIVATE
    ${PROJECT_SOURCE_DIR}
)

target_link_libraries(duct_asset_importer PRIVATE
    duct_asset_importer_core
    duct_asset_manifest_io
)

target_compile_features(duct_asset_importer PRIVATE cxx_std_20)

target_compile_definitions(duct_asset_importer PRIVATE
    $<$<CONFIG:Debug>:DUCT_DEBUG>
    $<$<CONFIG:RelWithDebInfo>:DUCT_DEVELOPMENT>
    $<$<CONFIG:Release>:DUCT_RELEASE>
)

if(WIN32)
    target_compile_definitions(duct_asset_importer PRIVATE DUCT_PLATFORM_WINDOWS)
elseif(UNIX AND NOT APPLE)
    target_compile_definitions(duct_asset_importer PRIVATE DUCT_PLATFORM_LINUX)
endif()

duct_set_target_warnings(duct_asset_importer)

duct_copy_runtime_dlls(duct_asset_importer)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    main.cpp
)
