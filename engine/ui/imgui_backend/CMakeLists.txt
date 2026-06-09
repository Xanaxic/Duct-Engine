find_package(imgui CONFIG REQUIRED)

add_library(duct_imgui_backend STATIC
    imgui_backend.h
    imgui_backend.cpp
)

target_include_directories(duct_imgui_backend PUBLIC
    ${PROJECT_SOURCE_DIR}
)

target_compile_features(duct_imgui_backend PUBLIC cxx_std_20)

# imgui::imgui is the vcpkg-provided target; it transitively exports Dear ImGui
# headers.  No SDL3 or Vulkan bindings are pulled in — those are off in vcpkg.json.
#
# duct_platform and duct_rhi are the abstraction layers that E1 will use for
# event/window input and rendering respectively.  The backend never includes SDL3
# or Vulkan headers directly — only the platform and RHI abstractions.
target_link_libraries(duct_imgui_backend
    PUBLIC  imgui::imgui
            duct_platform
            duct_rhi
    PRIVATE duct_core
)

duct_set_target_warnings(duct_imgui_backend)
duct_target_precompiled_headers(duct_imgui_backend)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    imgui_backend.h
    imgui_backend.cpp
)
