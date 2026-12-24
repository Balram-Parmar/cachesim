#pragma once

#include <cstdint>
#include <string>

#include "cachesim/cache.hpp"

namespace cachesim {

struct TraceOp;

struct HierarchyConfig {
    CacheConfig l1;
    CacheConfig l2;
    std::uint64_t l1_latency = 1;        // cycles
    std::uint64_t l2_latency = 10;       // cycles
    std::uint64_t memory_latency = 100;  // cycles

    [[nodiscard]] std::string validate() const;
    bool operator==(const HierarchyConfig&) const = default;
};

struct HierarchyStats {
    CacheStats l1;
    CacheStats l2;  // demand accesses to L2 only

    std::uint64_t operations = 0;     // trace records processed
    std::uint64_t line_requests = 0;  // cache-line requests after splitting boundary-crossing ops

    std::uint64_t l1_writebacks = 0;          // dirty L1 victims
    std::uint64_t l1_writebacks_l2_hits = 0;  // of which found a copy in L2

    std::uint64_t memory_reads = 0;
    std::uint64_t memory_writes = 0;  // all writes reaching memory
};

// A two-level cache hierarchy for single-threaded traces.
//
// Model summary (the README has the complete protocol):
//  * L1 and L2 share a block size; capacity, associativity, replacement, write
//    policy and write-allocate behavior are configured independently.
//  * L2 demand statistics count only requests originating from CPU accesses
//    (L1 misses plus write-through writes from L1).
//  * Read misses always allocate. Write misses allocate when write_allocate is
//    true; otherwise they bypass that level.
//  * L2 is non-inclusive and does not back-invalidate L1. A dirty L1 victim is
//    written back to L2 (marking it dirty when L2 is write-back) or directly to
//    memory when L2 is write-through or no longer holds the block.
//  * An operation spanning multiple blocks is split into one request per block
//    in ascending address order.
class CacheHierarchy {
public:
    explicit CacheHierarchy(HierarchyConfig config);

    // Process one CPU access covering size bytes. size must be >= 1.
    void access(std::uint64_t address, std::uint64_t size, bool is_write);
    void accessOperation(const TraceOp& op);

    [[nodiscard]] const HierarchyConfig& config() const noexcept { return config_; }
    [[nodiscard]] const HierarchyStats& stats() const noexcept { return stats_; }
    [[nodiscard]] const Cache& l1() const noexcept { return l1_; }
    [[nodiscard]] const Cache& l2() const noexcept { return l2_; }

private:
    void accessL1Block(std::uint64_t byte_address, bool is_write);
    void accessL2Demand(std::uint64_t byte_address, bool is_write);
    void writebackL1Block(std::uint64_t byte_address);

    HierarchyConfig config_;
    Cache l1_;
    Cache l2_;
    HierarchyStats stats_;
};

}  // namespace cachesim
