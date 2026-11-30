#include <gtest/gtest.h>
#include <bit>
#include <cmath>
#include <cstdint>
#include "flight_recorder/Histogram.h"

using flight_recorder::Histogram;

TEST(Histogram, EmptyIsSafe) {
    Histogram h;
    EXPECT_EQ(h.count(), 0u);
    EXPECT_EQ(h.valueAtPercentile(50.0), 0u);
    EXPECT_EQ(h.min(), 0u);
    EXPECT_EQ(h.mean(), 0.0);
}

TEST(Histogram, AcceptsZeroDurationSample) {
    // Review Focus: mark/instant events record duration 0.
    Histogram h;
    h.record(0);
    EXPECT_EQ(h.count(), 1u);
    EXPECT_EQ(h.min(), 0u);
    EXPECT_EQ(h.valueAtPercentile(50.0), 0u);
}

TEST(Histogram, UniformDistributionPercentilesWithinOnePercent) {
    Histogram h;
    for (uint64_t v = 1; v <= 100000; ++v) h.record(v);
    EXPECT_EQ(h.count(), 100000u);
    auto near = [](uint64_t got, double expected) {
        return std::fabs(static_cast<double>(got) - expected) / expected < 0.01;
    };
    EXPECT_TRUE(near(h.valueAtPercentile(50.0), 50000.0));
    EXPECT_TRUE(near(h.valueAtPercentile(90.0), 90000.0));
    EXPECT_TRUE(near(h.valueAtPercentile(99.0), 99000.0));
    EXPECT_TRUE(near(h.valueAtPercentile(99.9), 99900.0));
    EXPECT_GE(h.max(), 100000u * 99 / 100); // max bucket lower-bound near 100000
}

TEST(Histogram, IndexLowerBoundRoundTripBoundsError) {
    for (uint64_t v : {1ull, 255ull, 256ull, 300ull, 1000ull, 1ull<<20, 1ull<<40}) {
        uint64_t lb = Histogram::lowerBound(Histogram::index(v));
        EXPECT_LE(lb, v);
        if (v >= Histogram::kSub) {
            EXPECT_LT(static_cast<double>(v - lb) / v, 0.008); // < 0.8%
        }
    }
}

// Histogram::index() takes its most significant bit from std::countl_zero. Check that
// against an independent shift loop (and the compiler builtin where there is one) at
// every power of two, its neighbours, and a pseudo-random spread, then check index().
TEST(HistogramRegression, CountlZeroMatchesBuiltinRegression) {
    auto refClz = [](uint64_t v) {
        unsigned n = 0;
        for (uint64_t bit = 1ull << 63; bit != 0 && (v & bit) == 0; bit >>= 1) ++n;
        return n;
    };
    auto check = [&](uint64_t v) {
        ASSERT_NE(v, 0u);
        const unsigned clz = static_cast<unsigned>(std::countl_zero(v));
        EXPECT_EQ(clz, refClz(v)) << "v=" << v;
#if defined(__GNUC__) || defined(__clang__)
        EXPECT_EQ(clz, static_cast<unsigned>(__builtin_clzll(v))) << "v=" << v;
#endif
        if (v >= Histogram::kSub) {
            const unsigned msb = 63u - clz;
            const unsigned exp = msb - (Histogram::kP - 1);
            const unsigned mant = static_cast<unsigned>((v >> exp) & (Histogram::kSub - 1));
            EXPECT_EQ(Histogram::index(v), exp * Histogram::kSub + mant) << "v=" << v;
        } else {
            EXPECT_EQ(Histogram::index(v), static_cast<unsigned>(v)) << "v=" << v;
        }
    };
    for (unsigned b = 0; b < 64; ++b) {
        const uint64_t p = 1ull << b;
        check(p);
        check(p | 1u);
        if (b > 0) check(p - 1);
        check(p + (p >> 1));
    }
    check(UINT64_MAX);
    uint64_t x = 0x9E3779B97F4A7C15ull; // xorshift64: deterministic spread
    for (int i = 0; i < 100000; ++i) {
        x ^= x << 13; x ^= x >> 7; x ^= x << 17;
        check(x >> (i % 64) | 1u);
    }
}
