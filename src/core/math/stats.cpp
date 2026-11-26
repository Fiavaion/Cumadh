#include "core/math/stats.h"

#include <algorithm>
#include <cmath>
#include <numeric>

namespace cumadh {

double percentile(std::vector<double> values, double p) {
    if (values.empty()) {
        return 0.0;
    }
    std::sort(values.begin(), values.end());
    const double rank = std::clamp(p, 0.0, 100.0) / 100.0 * static_cast<double>(values.size() - 1);
    const std::size_t below = static_cast<std::size_t>(std::floor(rank));
    const std::size_t above = std::min(below + 1, values.size() - 1);
    const double fraction = rank - static_cast<double>(below);
    return values[below] + (values[above] - values[below]) * fraction;
}

Summary summarize(const std::vector<double>& values) {
    Summary summary;
    if (values.empty()) {
        return summary;
    }
    summary.count = values.size();
    summary.mean = std::accumulate(values.begin(), values.end(), 0.0) / static_cast<double>(values.size());
    const auto [lowest, highest] = std::minmax_element(values.begin(), values.end());
    summary.min = *lowest;
    summary.max = *highest;
    summary.p50 = percentile(values, 50.0);
    summary.p95 = percentile(values, 95.0);
    return summary;
}

} // namespace cumadh
