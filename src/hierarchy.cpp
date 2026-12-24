#include "cachesim/hierarchy.hpp"

#include <limits>
#include <stdexcept>

#include "cachesim/trace.hpp"

namespace cachesim {

std::string HierarchyConfig::validate() const {
    if (const std::string error = l1.validate(); !error.empty()) {
        return "L1: " + error;
    }
    if (const std::string error = l2.validate(); !error.empty()) {
        return "L2: " + error;
    }
    if (l1.block_size != l2.block_size) {
        return "L1 and L2 must use the same block size (L1 has " +
               std::to_string(l1.block_size) + " B, L2 has " +
               std::to_string(l2.block_size) + " B)";
    }
    if (l1_latency == 0) {
        return "L1 hit latency must be greater than zero";
    }
    if (l2_latency == 0) {
        return "L2 hit latency must be greater than zero";
    }
    if (memory_latency == 0) {
        return "memory latency must be greater than zero";
    }
    return {};
}

CacheHierarchy::CacheHierarchy(HierarchyConfig config)
    : config_(config), l1_(config.l1), l2_(config.l2) {
    if (const std::string error = config_.validate(); !error.empty()) {
        throw std::invalid_argument("invalid hierarchy configuration: " + error);
    }
}

void CacheHierarchy::accessOperation(const TraceOp& op) {
    access(op.address, op.size, op.type == OpType::Write);
}

void CacheHierarchy::access(std::uint64_t address, std::uint64_t size, bool is_write) {
    if (size == 0) {
        throw std::invalid_argument("access size must be greater than zero");
    }
    const std::uint64_t block_size = config_.l1.block_size;
    const std::uint64_t last_byte = address + (size - 1);
    if (last_byte < address) {
        throw std::overflow_error("access range overflows the 64-bit address space");
    }

    ++stats_.operations;
    const std::uint64_t first_block = address / block_size;
    const std::uint64_t last_block = last_byte / block_size;
    for (std::uint64_t block = first_block; block <= last_block; ++block) {
        accessL1Block(block * block_size, is_write);
        if (block == std::numeric_limits<std::uint64_t>::max() / block_size) {
            break;  // defensive; last_byte cannot overflow, so this is unreachable in practice
        }
    }
    // Cache-level counters live in each Cache; mirror them into the hierarchy
    // snapshot after all block requests for this operation have been processed.
    stats_.l1 = l1_.stats();
    stats_.l2 = l2_.stats();
}

void CacheHierarchy::accessL1Block(std::uint64_t byte_address, bool is_write) {
    const std::uint64_t block_size = config_.l1.block_size;
    const std::uint64_t block = byte_address / block_size;
    ++stats_.line_requests;

    const CacheConfig& c1 = config_.l1;
    const bool l1_write_back = c1.write_policy == WritePolicy::WriteBack;

    if (!is_write) {
        if (l1_.lookup(block, false)) {
            return;
        }
        accessL2Demand(byte_address, false);
        const EvictionInfo eviction = l1_.install(block, false);
        if (eviction.dirty) {
            writebackL1Block(eviction.block_address * block_size);
        }
        return;
    }

    // Writes.
    if (l1_.lookup(block, true)) {
        if (!l1_write_back) {
            accessL2Demand(byte_address, true);  // write-through on a hit
        }
        return;
    }

    // L1 write miss.
    if (c1.write_allocate) {
        if (l1_write_back) {
            // Fetch a clean copy for ownership; the L1 copy becomes dirty.
            accessL2Demand(byte_address, false);
            const EvictionInfo eviction = l1_.install(block, true);
            if (eviction.dirty) {
                writebackL1Block(eviction.block_address * block_size);
            }
        } else {
            // Write-through + write-allocate: fetch/update at L2, keep L1 clean.
            accessL2Demand(byte_address, true);
            const EvictionInfo eviction = l1_.install(block, false);
            if (eviction.dirty) {
                writebackL1Block(eviction.block_address * block_size);
            }
        }
    } else {
        // No-write-allocate: the write bypasses L1 and goes to L2.
        accessL2Demand(byte_address, true);
    }
}

void CacheHierarchy::accessL2Demand(std::uint64_t byte_address, bool is_write) {
    const std::uint64_t block_size = config_.l2.block_size;
    const std::uint64_t block = byte_address / block_size;
    const CacheConfig& c2 = config_.l2;
    const bool l2_write_back = c2.write_policy == WritePolicy::WriteBack;

    if (!is_write) {
        if (l2_.lookup(block, false)) {
            return;
        }
        ++stats_.memory_reads;
        const EvictionInfo eviction = l2_.install(block, false);
        if (eviction.dirty) {
            ++stats_.memory_writes;
        }
        return;
    }

    // Write demand from L1 (L1 write-through or L1 write miss bypass).
    if (l2_.lookup(block, true)) {
        if (!l2_write_back) {
            ++stats_.memory_writes;
        }
        return;
    }

    // L2 write miss.
    if (c2.write_allocate) {
        ++stats_.memory_reads;  // fetch the block before modifying it
        if (l2_write_back) {
            const EvictionInfo eviction = l2_.install(block, true);
            if (eviction.dirty) {
                ++stats_.memory_writes;
            }
        } else {
            const EvictionInfo eviction = l2_.install(block, false);
            ++stats_.memory_writes;  // write-through sends this write to memory
            if (eviction.dirty) {
                ++stats_.memory_writes;
            }
        }
    } else {
        ++stats_.memory_writes;  // write-no-allocate bypasses L2
    }
}

void CacheHierarchy::writebackL1Block(std::uint64_t byte_address) {
    const std::uint64_t block_size = config_.l2.block_size;
    const std::uint64_t block = byte_address / block_size;
    const CacheConfig& c2 = config_.l2;

    ++stats_.l1_writebacks;
    const bool hit_l2 = l2_.applyWriteback(block);
    if (hit_l2) {
        ++stats_.l1_writebacks_l2_hits;
    }
    // A writeback reaches memory unless L2 accepts and absorbs it as a dirty
    // write-back line. A write-through L2 immediately forwards it.
    if (!hit_l2 || c2.write_policy == WritePolicy::WriteThrough) {
        ++stats_.memory_writes;
    }
}

}  // namespace cachesim
