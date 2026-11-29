#include <gtest/gtest.h>
#include <thread>
#include <chrono>
#include <vector>
#if defined(__linux__)
#include <sched.h>
#elif defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include "flight_recorder/Tsc.h"
#include "flight_recorder/Calibration.h"

TEST(Calibration, TscPerNsIsPositive) {
    flight_recorder::calibrate();
    EXPECT_GT(flight_recorder::tscPerNs(), 0.0);
}

TEST(Calibration, RdtscpMonotonicWithinThread) {
    uint64_t a = flight_recorder::rdtscp();
    uint64_t b = flight_recorder::rdtscp();
    EXPECT_GE(b, a);
}

TEST(Calibration, KnownSleepMeasuresWithinTolerance) {
    flight_recorder::calibrate();
    uint64_t start = flight_recorder::rdtscp();
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    uint64_t end = flight_recorder::rdtscp();
    double measuredNs = flight_recorder::cyclesToNs(end - start);
    // 50 ms = 50e6 ns; allow generous scheduler slop (30%..300%).
    EXPECT_GT(measuredNs, 35'000'000.0);
    EXPECT_LT(measuredNs, 150'000'000.0);
}

TEST(Calibration, FallbackNeverCrashesAndStaysPositive) {
    // Whatever platform this runs on, calibrate + read must be safe and > 0.
    flight_recorder::calibrate();
    EXPECT_TRUE(flight_recorder::tscPerNs() > 0.0);
    (void)flight_recorder::hasInvariantTsc(); // must not crash on any target
}

// The counter must never run backwards for one thread that migrates between cores
// (the invariant-TSC assumption documented on rdtscp()). Where the OS lets us pin we
// hop across every allowed core; on macOS there is no pinning, so it is a plain
// repeated-sample monotonic check.
namespace {
// Pins the calling thread to each allowed core in turn, restoring the mask on destruction.
class CoreHopper {
public:
    CoreHopper() {
#if defined(__linux__)
        if (sched_getaffinity(0, sizeof(saved_), &saved_) == 0) {
            for (int c = 0; c < CPU_SETSIZE && cores_.size() < 16; ++c)
                if (CPU_ISSET(c, &saved_)) cores_.push_back(c);
            ok_ = !cores_.empty();
        }
#elif defined(_WIN32)
        DWORD_PTR proc = 0, sys = 0;
        if (GetProcessAffinityMask(GetCurrentProcess(), &proc, &sys)) {
            for (unsigned c = 0; c < sizeof(DWORD_PTR) * 8 && cores_.size() < 16; ++c)
                if (proc & (static_cast<DWORD_PTR>(1) << c)) cores_.push_back(static_cast<int>(c));
            ok_ = !cores_.empty();
        }
#endif
    }
    ~CoreHopper() {
#if defined(__linux__)
        if (ok_) sched_setaffinity(0, sizeof(saved_), &saved_);
#elif defined(_WIN32)
        if (prevMask_ != 0) SetThreadAffinityMask(GetCurrentThread(), prevMask_);
#endif
    }
    size_t cores() const { return ok_ ? cores_.size() : 0; }
    bool pin(size_t i) {
#if defined(__linux__)
        cpu_set_t one;
        CPU_ZERO(&one);
        CPU_SET(cores_[i], &one);
        return sched_setaffinity(0, sizeof(one), &one) == 0;
#elif defined(_WIN32)
        const DWORD_PTR prev = SetThreadAffinityMask(
            GetCurrentThread(), static_cast<DWORD_PTR>(1) << cores_[i]);
        if (prev == 0) return false;
        if (prevMask_ == 0) prevMask_ = prev; // the thread's mask before our first pin
        return true;
#else
        (void)i;
        return false;
#endif
    }
private:
    bool ok_ = false;
    std::vector<int> cores_;
#if defined(__linux__)
    cpu_set_t saved_{};
#elif defined(_WIN32)
    DWORD_PTR prevMask_ = 0;
#endif
};
} // namespace

TEST(TscRegression, MonotonicAcrossCoresRegression) {
    constexpr int kRounds = 50;
    constexpr int kSamplesPerStop = 2000;
    CoreHopper hopper;
    const size_t stops = hopper.cores() > 0 ? hopper.cores() : 1; // 1 = unpinned
    uint64_t prev = flight_recorder::rdtscp();
    for (int round = 0; round < kRounds; ++round) {
        for (size_t s = 0; s < stops; ++s) {
            if (hopper.cores() > 0) EXPECT_TRUE(hopper.pin(s)) << "pin to core index " << s;
            for (int i = 0; i < kSamplesPerStop; ++i) {
                const uint64_t now = flight_recorder::rdtscp();
                ASSERT_GE(now, prev) << "counter went backwards: round " << round
                                     << " stop " << s << " sample " << i;
                prev = now;
            }
        }
    }
}
