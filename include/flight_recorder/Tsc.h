#pragma once

#include <cstdint>
#include "flight_recorder/Config.h"

#if defined(FLIGHT_RECORDER_X86) && defined(_MSC_VER)
#include <intrin.h>
#elif defined(FLIGHT_RECORDER_X86)
#include <x86intrin.h>
#include <cpuid.h>
#endif
#if defined(_WIN32) && !defined(FLIGHT_RECORDER_X86)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif !defined(FLIGHT_RECORDER_X86)
#include <ctime>
#endif

namespace flight_recorder {

// Read the timestamp counter. Ordering is guaranteed within a thread, which is
// all the write path needs (same-thread start/end). Cross-core absolute ordering
// assumes invariant + synchronized TSC (documented; true on modern single-socket).
inline uint64_t rdtscp() noexcept {
#if defined(FLIGHT_RECORDER_X86) && defined(_MSC_VER)
    unsigned aux;
    return __rdtscp(&aux);
#elif defined(FLIGHT_RECORDER_X86)
    unsigned aux;
    return __builtin_ia32_rdtscp(&aux);
#elif defined(FLIGHT_RECORDER_ARM)
    uint64_t v;
    asm volatile("mrs %0, cntvct_el0" : "=r"(v));
    return v;
#elif defined(_WIN32)
    // QueryPerformanceCounter, scaled to nanoseconds (the frequency is fixed at boot).
    static const uint64_t freq = [] {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        return static_cast<uint64_t>(f.QuadPart);
    }();
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    const uint64_t ticks = static_cast<uint64_t>(c.QuadPart);
    // Split to avoid overflowing ticks * 1e9.
    return (ticks / freq) * 1'000'000'000ull + (ticks % freq) * 1'000'000'000ull / freq;
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC_RAW, &ts);
    return static_cast<uint64_t>(ts.tv_sec) * 1'000'000'000ull +
           static_cast<uint64_t>(ts.tv_nsec);
#endif
}

// Nominal counter frequency in Hz for the non-x86 counters, when known.
// On ARM, cntfrq_el0 gives the cntvct_el0 tick rate directly.
inline uint64_t counterFrequencyHz() noexcept {
#if defined(FLIGHT_RECORDER_ARM)
    uint64_t f;
    asm volatile("mrs %0, cntfrq_el0" : "=r"(f));
    return f;
#else
    return 0; // unknown / measured by calibration
#endif
}

inline bool hasInvariantTsc() noexcept {
#if defined(FLIGHT_RECORDER_X86) && defined(_MSC_VER)
    int regs[4]; // eax, ebx, ecx, edx
    __cpuid(regs, static_cast<int>(0x80000000u));
    if (static_cast<unsigned>(regs[0]) < 0x80000007u) return false; // leaf absent
    __cpuid(regs, static_cast<int>(0x80000007u));
    return (static_cast<unsigned>(regs[3]) & (1u << 8)) != 0; // invariant TSC bit
#elif defined(FLIGHT_RECORDER_X86)
    unsigned eax, ebx, ecx, edx;
    if (!__get_cpuid(0x80000007u, &eax, &ebx, &ecx, &edx)) return false;
    return (edx & (1u << 8)) != 0; // invariant TSC bit
#else
    return true; // ARM cntvct and the ns fallback are inherently stable
#endif
}

} // namespace flight_recorder
