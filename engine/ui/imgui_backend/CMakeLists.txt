find_package(imgui CONFIG REQUIRED)
find_package(Stb REQUIRED)

add_library(duct_imgui_backend STATIC
    imgui_backend.h
    imgui_backend.cpp
    imgui_context.h
    imgui_context.cpp
    imgui_font_assets.h
    imgui_font_assets.cpp
    imgui_font_atlas.h
    imgui_font_atlas.cpp
    imgui_font_registry.h
    imgui_font_registry.cpp
    imgui_icon_atlas.h
    imgui_icon_atlas.cpp
    imgui_texture_asset.h
    imgui_texture_asset.cpp
    imgui_platform_cursor_detail.h
    imgui_texture_registry.h
    imgui_texture_registry.cpp
    imgui_rhi_renderer.h
    imgui_rhi_renderer.cpp
    imgui_platform_input.h
    imgui_platform_input.cpp
)

target_include_directories(duct_imgui_backend PUBLIC
    ${PROJECT_SOURCE_DIR}
)

target_include_directories(duct_imgui_backend PRIVATE
    ${Stb_INCLUDE_DIR}
)

target_compile_features(duct_imgui_backend PUBLIC cxx_std_20)

# imgui::imgui is the vcpkg-provided target; it transitively exports Dear ImGui
# headers.  No SDL3 or Vulkan bindings are pulled in — those are off in vcpkg.json.
#
# duct_platform and duct_rhi are the abstraction layers the backend uses for
# event/window input and rendering respectively.  The backend never includes SDL3
# or Vulkan headers directly — only the platform and RHI abstractions.  This is
# enforced by tools/check_include_boundaries.py.
target_link_libraries(duct_imgui_backend
    PUBLIC  imgui::imgui
            duct_imgui_theme
            duct_platform
            duct_rhi
    PRIVATE duct_core
)

duct_set_target_warnings(duct_imgui_backend)
duct_target_precompiled_headers(duct_imgui_backend)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    imgui_backend.h
    imgui_backend.cpp
    imgui_context.h
    imgui_context.cpp
    imgui_font_assets.h
    imgui_font_assets.cpp
    imgui_font_atlas.h
    imgui_font_atlas.cpp
    imgui_font_registry.h
    imgui_font_registry.cpp
    imgui_icon_atlas.h
    imgui_icon_atlas.cpp
    imgui_texture_asset.h
    imgui_texture_asset.cpp
    imgui_platform_cursor_detail.h
    imgui_texture_registry.h
    imgui_texture_registry.cpp
    imgui_rhi_renderer.h
    imgui_rhi_renderer.cpp
    imgui_platform_input.h
    imgui_platform_input.cpp
)
