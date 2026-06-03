// duct_pch.h — shared precompiled header for engine static libraries.
//
// This file is included implicitly by the build system (target_precompile_headers),
// NOT by source files. Do not #include it directly.
//
// Selection criteria (see cmake/DuctPrecompiledHeaders.cmake): heavy, stable,
// and widely included across the engine. Counts below are the number of distinct
// engine files that #include each header, measured 2026-06-04.
//
// WARNING: every header listed here, when changed, invalidates the PCH and forces
// a rebuild of all targets using it. Only list headers that effectively never
// change (standard library, and the project's most stable foundation headers).

#pragma once

// --- Standard library (broadest include footprint, all heavy to parse) ---
#include <algorithm>     // 27 files
#include <array>         // 17 files
#include <cstddef>       // 45 files
#include <cstdint>       // 91 files
#include <functional>    // 19 files
#include <memory>        // 22 files
#include <optional>      // 10 files
#include <span>          // 31 files
#include <string>        // 65 files
#include <string_view>   // 26 files
#include <type_traits>   //  6 files
#include <unordered_map> // 14 files
#include <utility>       // 41 files
#include <vector>        // 48 files

// --- Stable engine foundation (L1 core; rarely changes, very widely included) ---
#include "engine/core/error/error_code.h"
#include "engine/core/error/result.h"
