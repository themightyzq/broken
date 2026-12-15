#pragma once
// Zipper / click gauges for automated parameters (AT-74), shared by the unit tests
// (src/tests/test_automation_smooth.cpp) and the Broken FX plugin-level gate
// (src/cli/fx_automation_check.cpp). Header-only, JUCE-free.
#include <algorithm>
#include <cmath>
#include <vector>

namespace broken::automation
{
// mean |second difference| at block-boundary samples over the mean elsewhere. `phase` is
// the output delay in samples (a plugin that reports latency shifts every boundary by it).
inline double boundaryRatio (const std::vector<float>& x, int block, int skip, int phase = 0)
{
    double sb = 0, se = 0; long nb = 0, ne = 0;
    for (int i = std::max (skip, 1); i + 1 < (int) x.size(); ++i)
    {
        const double d2 = std::abs ((double) x[(size_t) i + 1] - 2.0 * x[(size_t) i] + x[(size_t) i - 1]);
        if ((i - phase) % block == 0) { sb += d2; ++nb; } else { se += d2; ++ne; }
    }
    return (sb / (double) nb) / std::max (1e-12, se / (double) ne);
}

// samples whose jump exceeds 6x the 99th percentile of jumps in the surrounding 2048
inline int isolatedClicks (const std::vector<float>& x, int skip)
{
    const int n = (int) x.size();
    std::vector<float> jump ((size_t) n, 0.0f);
    for (int i = 1; i < n; ++i) jump[(size_t) i] = std::abs (x[(size_t) i] - x[(size_t) i - 1]);
    int clicks = 0;
    std::vector<float> win;
    float p99 = 0.0f; int base = -1000000;
    for (int i = std::max (skip, 1024); i < n - 1024; i += 1)
    {
        // evaluate the percentile once per 64 samples, test every sample against it
        if (i - base >= 64)
        {
            win.assign (jump.begin() + (i - 1024), jump.begin() + (i + 1024));
            const size_t k = (size_t) ((double) win.size() * 0.99);
            std::nth_element (win.begin(), win.begin() + (long) k, win.end());
            p99 = win[k]; base = i;
        }
        if (jump[(size_t) i] > 6.0f * std::max (p99, 1e-6f)) ++clicks;
    }
    return clicks;
}

} // namespace broken::automation
