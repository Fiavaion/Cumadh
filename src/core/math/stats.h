#pragma once

// Summary statistics of a list of measurements (frame times in the viewport
// benchmark, `cumadh --bench-render`).

#include <cstddef>
#include <vector>

namespace cumadh {

struct Summary {
    std::size_t count = 0;
    double mean = 0.0;
    double min = 0.0;
    double max = 0.0;
    double p50 = 0.0; // median
    double p95 = 0.0;
};

// The p-th percentile (0..100) of `values` by linear interpolation between the closest
// ranks (the method of NumPy's default and Excel's PERCENTILE.INC). 0 for no values.
double percentile(std::vector<double> values, double p);

// All zeros for no values.
Summary summarize(const std::vector<double>& values);

} // namespace cumadh
