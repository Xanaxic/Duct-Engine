# labs/ — Duct Engine 实验沙盒(experimentation labs)
#
# 隔离的实验性可执行程序,用于在接进产品面之前先把某个引擎子系统做对、测过。
# 规则见 labs/README.md 和仓库根 AGENTS.md 的「labs/ 沙盒规则」一节。
#
# labs 默认不参与构建,避免拖慢生产 + 测试流程。显式开启:
#   cmake --preset debug-msvc-vcpkg-ninja -DDUCT_BUILD_LABS=ON
#
# 边界由 tools/check_include_boundaries.py 强制(扫全仓,与本开关无关):
#   - labs/** 不许 include editor-app/ 或 runtime-app/(lab 只向下依赖 engine/)
#   - engine/、editor-app/、runtime-app/、tests/ 不许 include labs/**(生产不依赖 lab)

# 每个 lab 是独立子目录,各自声明 add_executable + 它要验证的 engine 库。
add_subdirectory(rendering_lab)
add_subdirectory(native_chrome_lab)
add_subdirectory(multi_window_lab)

if(WIN32)
    add_subdirectory(startup_handoff_probe)
    add_subdirectory(multi_window_presentation_probe)
endif()
