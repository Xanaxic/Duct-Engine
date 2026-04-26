#pragma once

#if defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
#include <intrin.h>
#elif (defined(__GNUC__) || defined(__clang__)) && (defined(__x86_64__) || defined(__i386__))
#include <cpuid.h>
#endif

namespace duct {
namespace math::simd {

enum class Backend {
    Scalar,
    SSE4_1,
    AVX2,
    NEON,
};

[[nodiscard]] constexpr const char* BackendName(Backend backend) {
    switch (backend) {
    case Backend::Scalar:
        return "Scalar";
    case Backend::SSE4_1:
        return "SSE4_1";
    case Backend::AVX2:
        return "AVX2";
    case Backend::NEON:
        return "NEON";
    }
    return "Unknown";
}

namespace detail {

#if defined(_M_X64) || defined(_M_IX86) || defined(__x86_64__) || defined(__i386__)

#if defined(_MSC_VER)
[[nodiscard]] inline bool HasSse41() {
    int cpuInfo[4] = {};
    __cpuidex(cpuInfo, 1, 0);
    return (cpuInfo[2] & (1 << 19)) != 0;
}

[[nodiscard]] inline bool HasAvx2() {
    int cpuInfo[4] = {};
    __cpuidex(cpuInfo, 7, 0);
    return (cpuInfo[1] & (1 << 5)) != 0;
}

#elif defined(__GNUC__) || defined(__clang__)
[[nodiscard]] inline bool HasSse41() {
    unsigned int eax = 0;
    unsigned int ebx = 0;
    unsigned int ecx = 0;
    unsigned int edx = 0;
    if (!__get_cpuid(1, &eax, &ebx, &ecx, &edx)) {
        return false;
    }
    return (ecx & bit_SSE4_1) != 0;
}

[[nodiscard]] inline bool HasAvx2() {
    unsigned int eax = 0;
    unsigned int ebx = 0;
    unsigned int ecx = 0;
    unsigned int edx = 0;
    if (!__get_cpuid_count(7, 0, &eax, &ebx, &ecx, &edx)) {
        return false;
    }
    return (ebx & bit_AVX2) != 0;
}

#else

[[nodiscard]] inline bool HasSse41() {
    return false;
}

[[nodiscard]] inline bool HasAvx2() {
    return false;
}

#endif

#else

[[nodiscard]] inline bool HasSse41() {
    return false;
}

[[nodiscard]] inline bool HasAvx2() {
    return false;
}

#endif

} // namespace detail

[[nodiscard]] inline Backend DetectBackend() {
#if defined(_M_ARM64) || defined(__aarch64__) || defined(__ARM_NEON)
    return Backend::NEON;
#else
    if (detail::HasAvx2()) {
        return Backend::AVX2;
    }
    if (detail::HasSse41()) {
        return Backend::SSE4_1;
    }
    return Backend::Scalar;
#endif
}

} // namespace math::simd
} // namespace duct
