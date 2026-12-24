#pragma once

#include <cstdint>

#include "cachesim/hierarchy.hpp"

namespace cachesim {

struct Metrics {
    double l1_hit_rate = 0.0;
    double l1_miss_rate = 0.0;
    double l2_hit_rate = 0.0;          // local: L2 hits / L2 demand accesses
    double l2_miss_rate = 0.0;         // local: L2 misses / L2 demand accesses
    double l2_global_miss_rate = 0.0;  // L2 misses / L1 accesses
    double l1_miss_penalty = 0.0;      // l2_latency + l2_miss_rate * memory_latency
    double amat_cycles = 0.0;          // textbook AMAT; 0 when no accesses occurred
};

// Textbook average memory access time:
//   AMAT = L1_latency + L1_local_miss_rate * (L2_latency + L2_local_miss_rate * memory_latency)
// Rates are in [0, 1]. When there are no accesses, AMAT is 0.
Metrics computeMetrics(const HierarchyConfig& config, const HierarchyStats& stats);

}  // namespace cachesim
