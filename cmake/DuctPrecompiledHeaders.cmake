# DuctPrecompiledHeaders.cmake
#
# Applies a shared precompiled header to engine static-library targets.
#
# Rationale: time-trace measurement (2026-06-04) showed ~92% of a representative
# translation unit's compile time was spent in the frontend parsing included
# headers (78% in <include> sources alone), vs ~7.5% in actual codegen. The PCH
# pre-parses the heavy, stable, widely-used standard headers once so every TU
# reuses them instead of re-parsing.
#
# Contents are intentionally limited to:
#   - heavy + stable + widely-included STL headers (measured by include breadth)
#   - the project's most-included stable foundation headers (Result/error/log)
# Do NOT add volatile headers here: a change to anything in the PCH invalidates
# the PCH and forces a full rebuild of every target that uses it.
#
# Opt-out: set DUCT_ENABLE_PCH=OFF to disable globally (useful for CI builds that
# want to catch missing per-file includes / IWYU regressions).
#
# Selective application (measured 2026-06-21, MSVC full clean build, 16 logical cores):
# Building a target's PCH costs a fixed ~3-4s of serial work on the critical path.
# That cost only pays off when enough TUs in the target reuse it. Per-library net
# benefit (saved compile time minus PCH build cost) is strongly positive for
# multi-TU libraries (duct_core +27.8s, duct_rhi_vulkan +10.9s, duct_scene +6.2s)
# but NEGATIVE for tiny 1-2 TU libraries (duct_frame_graph -2.6s, duct_gpu_runtime
# -2.4s, duct_rhi -2.0s) where the lone TU must wait on a PCH it barely amortizes.
# So we apply the PCH only to targets with at least DUCT_PCH_MIN_TU source files.
# This both recovers the wasted PCH-build time AND shortens the critical path,
# because those small libs no longer block on a PCH before their single TU starts.

option(DUCT_ENABLE_PCH "Use a shared precompiled header for engine targets" ON)

# Minimum number of compiled translation units a target must have before the
# shared PCH is worth building for it. Measured break-even sits between 3 and 4
# TUs; 4 keeps every clearly-positive library and drops every clearly-negative
# one. Lower it to widen PCH coverage, raise it to narrow.
set(DUCT_PCH_MIN_TU 4 CACHE STRING "Min TU count for a target to receive the shared PCH")

function(duct_target_precompiled_headers target_name)
    if(NOT DUCT_ENABLE_PCH)
        return()
    endif()

    # Count compiled translation units (.cpp/.cc/.cxx) in the target's sources.
    # Headers and other files don't compile, so they don't amortize a PCH.
    get_target_property(_duct_pch_sources ${target_name} SOURCES)
    set(_duct_pch_tu_count 0)
    if(_duct_pch_sources)
        foreach(_src IN LISTS _duct_pch_sources)
            if(_src MATCHES "\\.(cpp|cc|cxx)$")
                math(EXPR _duct_pch_tu_count "${_duct_pch_tu_count} + 1")
            endif()
        endforeach()
    endif()

    if(_duct_pch_tu_count LESS DUCT_PCH_MIN_TU)
        # Too few TUs to amortize the PCH build cost — skip (net loss otherwise).
        return()
    endif()

    target_precompile_headers(${target_name} PRIVATE
        "${CMAKE_SOURCE_DIR}/cmake/duct_pch.h")
endfunction()
