#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "cachesim/trace.hpp"

namespace cachesim {

enum class WorkloadKind { Sequential, Strided, Random, Mixed };

WorkloadKind parseWorkloadKind(std::string_view text);
std::string_view toString(WorkloadKind kind);

struct WorkloadOptions {
    WorkloadKind kind = WorkloadKind::Mixed;
    std::uint64_t count = 100000;
    std::uint64_t seed = 42;
    std::optional<std::uint64_t> working_set;  // bytes; pattern-specific default when unset
    std::optional<std::uint64_t> stride;        // bytes; pattern-specific default when unset
    double write_ratio = 0.25;                  // fraction of writes, [0, 1]
};

struct WorkloadInfo {
    std::string kind;    // "trace", "sequential", "strided", "random", "mixed"
    std::string detail;  // human-readable, e.g. "100000 ops, seed 42, ..."
    std::uint64_t operations = 0;
    std::uint64_t reads = 0;
    std::uint64_t writes = 0;
};

struct Workload {
    Trace trace;
    WorkloadInfo info;
};

// Generates a deterministic synthetic workload. Throws std::invalid_argument
// for invalid options (zero count, working set too small, bad write ratio, ...).
Workload generateWorkload(const WorkloadOptions& options);

}  // namespace cachesim
