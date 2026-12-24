#include "cachesim/metrics.hpp"

namespace cachesim {

Metrics computeMetrics(const HierarchyConfig& config, const HierarchyStats& stats) {
    Metrics m;
    const double l1_accesses = static_cast<double>(stats.l1.accesses);

    m.l1_hit_rate = stats.l1.hitRate();
    m.l1_miss_rate = stats.l1.missRate();
    m.l2_hit_rate = stats.l2.hitRate();
    m.l2_miss_rate = stats.l2.missRate();
    m.l2_global_miss_rate = l1_accesses == 0.0
                                ? 0.0
                                : static_cast<double>(stats.l2.misses) / l1_accesses;
    m.l1_miss_penalty =
        static_cast<double>(config.l2_latency) + m.l2_miss_rate * static_cast<double>(config.memory_latency);
    // The penalty is still meaningful (l2_latency) if L1 has no accesses, but
    // AMAT is reported as 0 for an empty run.
    m.amat_cycles = l1_accesses == 0.0
                        ? 0.0
                        : static_cast<double>(config.l1_latency) + m.l1_miss_rate * m.l1_miss_penalty;
    return m;
}

}  // namespace cachesim
