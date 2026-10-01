find_package(imgui CONFIG REQUIRED)
find_package(Stb REQUIRED)

add_library(duct_imgui_backend STATIC
    imgui_backend.h
    imgui_backend.cpp
    imgui_backend_fault_injection_internal.h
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
    imgui_input_event.h
    imgui_platform_input.cpp
    imgui_platform_backend_state.h
    imgui_viewport_callbacks_internal.h
    imgui_viewport_callbacks_internal.cpp
    imgui_viewport_owner_internal.h
    imgui_viewport_owner_internal.cpp
    imgui_viewport_pointer_state_internal.h
    imgui_viewport_backend.h
    imgui_viewport_backend.cpp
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
    PUBLIC  duct_ui_theme
            duct_platform
            duct_rhi
    PRIVATE imgui::imgui
            duct_core
            duct_frame_graph
            duct_shader_system
)

duct_set_target_warnings(duct_imgui_backend)
duct_target_precompiled_headers(duct_imgui_backend)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    imgui_backend.h
    imgui_backend.cpp
    imgui_backend_fault_injection_internal.h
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
    imgui_input_event.h
    imgui_platform_input.cpp
    imgui_platform_backend_state.h
    imgui_viewport_callbacks_internal.h
    imgui_viewport_callbacks_internal.cpp
    imgui_viewport_owner_internal.h
    imgui_viewport_owner_internal.cpp
    imgui_viewport_pointer_state_internal.h
    imgui_viewport_backend.h
    imgui_viewport_backend.cpp
)
