#include "cachesim/workload.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <limits>
#include <random>
#include <sstream>
#include <stdexcept>

namespace cachesim {

namespace {

constexpr std::uint64_t kKiB = 1024;
constexpr std::uint64_t kMiB = 1024 * kKiB;

std::string humanBytes(std::uint64_t bytes) {
    std::ostringstream out;
    if (bytes >= kMiB && bytes % kMiB == 0) {
        out << (bytes / kMiB) << " MiB";
    } else if (bytes >= kKiB && bytes % kKiB == 0) {
        out << (bytes / kKiB) << " KiB";
    } else {
        out << bytes << " B";
    }
    return out.str();
}

std::string percent(double ratio) {
    std::ostringstream out;
    out.setf(std::ios::fixed);
    out.precision(ratio * 100.0 == std::round(ratio * 100.0) ? 0 : 1);
    out << (ratio * 100.0) << "%";
    return out.str();
}

struct ResolvedOptions {
    std::uint64_t count = 0;
    std::uint64_t seed = 0;
    std::uint64_t working_set = 0;
    std::uint64_t stride = 0;
    double write_ratio = 0.0;
    std::uint64_t write_threshold = 0;  // out of 1'000'000'000
    std::uint64_t hot_bytes = 0;        // hot region used by the mixed workload
    std::uint64_t stream_cursor = 0;
};

ResolvedOptions resolve(const WorkloadOptions& options) {
    const auto fail = [](const std::string& message) -> void {
        throw std::invalid_argument("workload: " + message);
    };

    if (options.count == 0) {
        fail("operation count must be greater than zero");
    }
    if (!std::isfinite(options.write_ratio) || options.write_ratio < 0.0 ||
        options.write_ratio > 1.0) {
        fail("write ratio must be between 0 and 1 (inclusive)");
    }

    ResolvedOptions r;
    r.count = options.count;
    r.seed = options.seed;
    r.write_ratio = options.write_ratio;
    r.write_threshold = static_cast<std::uint64_t>(
        std::llround(options.write_ratio * 1'000'000'000.0));

    constexpr std::uint64_t kMaxWorkingSet = std::numeric_limits<std::uint64_t>::max() - 7;
    switch (options.kind) {
        case WorkloadKind::Sequential:
            r.working_set = options.working_set.value_or(64 * kKiB);
            r.stride = options.stride.value_or(8);
            break;
        case WorkloadKind::Strided:
            r.working_set = options.working_set.value_or(1024 * kKiB);
            r.stride = options.stride.value_or(256);
            break;
        case WorkloadKind::Random:
            if (options.stride.has_value()) {
                fail("the random workload does not use --stride");
            }
            r.working_set = options.working_set.value_or(4 * kMiB);
            break;
        case WorkloadKind::Mixed:
            if (options.stride.has_value()) {
                fail("the mixed workload does not use --stride");
            }
            r.working_set = options.working_set.value_or(2 * kMiB);
            break;
    }

    if (r.working_set == 0) {
        fail("working set must be greater than zero");
    }
    if (r.working_set > kMaxWorkingSet) {
        fail("working set is too large (must leave room for an 8-byte access)");
    }
    if (options.kind == WorkloadKind::Mixed) {
        r.hot_bytes = std::min<std::uint64_t>(64 * kKiB, r.working_set);
    }
    if ((options.kind == WorkloadKind::Sequential || options.kind == WorkloadKind::Strided)) {
        if (r.stride == 0) {
            fail("stride must be greater than zero");
        }
        if (r.working_set < r.stride) {
            fail("working set (" + std::to_string(r.working_set) +
                 " bytes) must be at least as large as the stride (" +
                 std::to_string(r.stride) + " bytes)");
        }
    }
    return r;
}

std::string describe(WorkloadKind kind, const ResolvedOptions& r) {
    std::ostringstream out;
    out << r.count << " ops, seed " << r.seed << ", ";
    switch (kind) {
        case WorkloadKind::Sequential:
            out << "cyclic scan of " << humanBytes(r.working_set) << ", stride "
                << humanBytes(r.stride);
            break;
        case WorkloadKind::Strided:
            out << "stride " << humanBytes(r.stride) << " across "
                << humanBytes(r.working_set);
            break;
        case WorkloadKind::Random:
            out << "uniform random over " << humanBytes(r.working_set);
            break;
        case WorkloadKind::Mixed:
            out << "80% hot (" << humanBytes(r.hot_bytes) << ") + 20% streaming ("
                << humanBytes(r.working_set) << ", sequential)";
            break;
    }
    out << ", write ratio " << percent(r.write_ratio) << ", 8 B accesses";
    return out.str();
}

}  // namespace

WorkloadKind parseWorkloadKind(std::string_view text) {
    std::string lower;
    lower.reserve(text.size());
    for (const char ch : text) {
        lower.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
    }
    if (lower == "sequential" || lower == "seq") return WorkloadKind::Sequential;
    if (lower == "strided" || lower == "stride") return WorkloadKind::Strided;
    if (lower == "random" || lower == "rand") return WorkloadKind::Random;
    if (lower == "mixed" || lower == "mix") return WorkloadKind::Mixed;
    throw std::invalid_argument("unknown workload '" + std::string(text) +
                                "' (expected sequential, strided, random, or mixed)");
}

std::string_view toString(WorkloadKind kind) {
    switch (kind) {
        case WorkloadKind::Sequential: return "sequential";
        case WorkloadKind::Strided: return "strided";
        case WorkloadKind::Random: return "random";
        case WorkloadKind::Mixed: return "mixed";
    }
    return "unknown";
}

Workload generateWorkload(const WorkloadOptions& options) {
    ResolvedOptions r = resolve(options);
    Workload workload;
    workload.trace.ops.reserve(static_cast<std::size_t>(std::min<std::uint64_t>(
        r.count, 2'000'000)));

    std::mt19937_64 rng(r.seed);
    constexpr std::uint64_t kWriteDenominator = 1'000'000'000;
    const std::uint64_t hot_slots = std::max<std::uint64_t>(1, r.hot_bytes / 8);

    // (a + b) mod m for a, b < m, without overflowing 64-bit arithmetic.
    const auto addMod = [](std::uint64_t a, std::uint64_t b, std::uint64_t m) {
        return a >= m - b ? a - (m - b) : a + b;
    };
    // (i * stride) mod m without overflow (binary modular multiplication).
    const auto mulMod = [&addMod](std::uint64_t i, std::uint64_t stride, std::uint64_t m) {
        std::uint64_t result = 0;
        std::uint64_t base = stride % m;
        std::uint64_t n = i;
        while (n > 0) {
            if ((n & 1U) != 0U) {
                result = addMod(result, base, m);
            }
            base = addMod(base, base, m);
            n >>= 1U;
        }
        return result;
    };

    for (std::uint64_t i = 0; i < r.count; ++i) {
        const bool is_write = (rng() % kWriteDenominator) < r.write_threshold;
        std::uint64_t address = 0;

        switch (options.kind) {
            case WorkloadKind::Sequential:
            case WorkloadKind::Strided: {
                address = mulMod(i, r.stride, r.working_set);
                break;
            }
            case WorkloadKind::Random: {
                const std::uint64_t slots = std::max<std::uint64_t>(1, r.working_set / 8);
                address = (rng() % slots) * 8;
                break;
            }
            case WorkloadKind::Mixed: {
                if ((rng() % 100) < 80) {
                    address = (rng() % hot_slots) * 8;
                } else {
                    address = r.stream_cursor;
                    r.stream_cursor = addMod(r.stream_cursor, 8 % r.working_set, r.working_set);
                }
                break;
            }
        }

        TraceOp op;
        op.address = address;
        op.size = 8;
        op.type = is_write ? OpType::Write : OpType::Read;
        if (is_write) {
            ++workload.trace.writes;
        } else {
            ++workload.trace.reads;
        }
        workload.trace.ops.push_back(op);
    }

    workload.info.kind = std::string(toString(options.kind));
    workload.info.detail = describe(options.kind, r);
    workload.info.operations = workload.trace.ops.size();
    workload.info.reads = workload.trace.reads;
    workload.info.writes = workload.trace.writes;
    return workload;
}

}  // namespace cachesim
