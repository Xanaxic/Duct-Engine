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

option(DUCT_ENABLE_PCH "Use a shared precompiled header for engine targets" ON)

function(duct_target_precompiled_headers target_name)
    if(NOT DUCT_ENABLE_PCH)
        return()
    endif()
    target_precompile_headers(${target_name} PRIVATE
        "${CMAKE_SOURCE_DIR}/cmake/duct_pch.h")
endfunction()
