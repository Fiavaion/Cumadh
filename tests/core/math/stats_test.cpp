// Summary statistics for the viewport benchmark.

#include "core/math/stats.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

using Catch::Matchers::WithinAbs;
using namespace cumadh;

TEST_CASE("Percentiles interpolate between closest ranks", "[stats]") {
    const std::vector<double> values = {4.0, 1.0, 3.0, 2.0, 5.0}; // unsorted on purpose
    CHECK(percentile(values, 0.0) == 1.0);
    CHECK(percentile(values, 50.0) == 3.0);
    CHECK(percentile(values, 100.0) == 5.0);
    CHECK_THAT(percentile(values, 95.0), WithinAbs(4.8, 1e-12));
    CHECK_THAT(percentile({10.0, 20.0}, 50.0), WithinAbs(15.0, 1e-12));
    CHECK(percentile({}, 50.0) == 0.0);
    CHECK(percentile({7.0}, 95.0) == 7.0);
}

TEST_CASE("summarize reports mean, extremes and percentiles", "[stats]") {
    std::vector<double> values;
    for (int i = 1; i <= 100; ++i) {
        values.push_back(i);
    }
    const Summary s = summarize(values);
    CHECK(s.count == 100);
    CHECK_THAT(s.mean, WithinAbs(50.5, 1e-12));
    CHECK(s.min == 1.0);
    CHECK(s.max == 100.0);
    CHECK_THAT(s.p50, WithinAbs(50.5, 1e-12));
    CHECK_THAT(s.p95, WithinAbs(95.05, 1e-12));

    const Summary empty = summarize({});
    CHECK(empty.count == 0);
    CHECK(empty.mean == 0.0);
}
