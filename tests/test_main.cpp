#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "cachesim/cache.hpp"
#include "cachesim/config.hpp"
#include "cachesim/hierarchy.hpp"
#include "cachesim/metrics.hpp"
#include "cachesim/report.hpp"
#include "cachesim/trace.hpp"
#include "cachesim/workload.hpp"

using namespace cachesim;

namespace {

int g_checks = 0;
int g_failures = 0;

void reportFailure(const char* file, int line, const std::string& message) {
    ++g_failures;
    std::cerr << "  FAIL " << file << ":" << line << ": " << message << "\n";
}

#define CHECK(cond)                                                              \
    do {                                                                         \
        ++g_checks;                                                              \
        if (!(cond)) {                                                           \
            reportFailure(__FILE__, __LINE__, "expected: " #cond);               \
        }                                                                        \
    } while (false)

#define CHECK_EQ(actual, expected)                                               \
    do {                                                                         \
        ++g_checks;                                                              \
        const auto& a_ = (actual);                                               \
        const auto& e_ = (expected);                                             \
        if (!(a_ == e_)) {                                                       \
            std::ostringstream os_;                                              \
            os_ << "expected " #actual " == " #expected " (got " << a_           \
                << ", expected " << e_ << ")";                                  \
            reportFailure(__FILE__, __LINE__, os_.str());                       \
        }                                                                        \
    } while (false)

#define CHECK_NEAR(actual, expected, eps)                                        \
    do {                                                                         \
        ++g_checks;                                                              \
        const double a_ = static_cast<double>(actual);                           \
        const double e_ = static_cast<double>(expected);                         \
        if (std::abs(a_ - e_) > (eps)) {                                         \
            std::ostringstream os_;                                              \
            os_ << "expected " #actual " ~= " #expected " (got " << a_           \
                << ", expected " << e_ << ")";                                  \
            reportFailure(__FILE__, __LINE__, os_.str());                       \
        }                                                                        \
    } while (false)

#define CHECK_THROWS(expr)                                                       \
    do {                                                                         \
        ++g_checks;                                                              \
        bool threw_ = false;                                                     \
        try {                                                                    \
            (void)(expr);                                                        \
        } catch (const std::exception&) {                                        \
            threw_ = true;                                                       \
        }                                                                        \
        if (!threw_) {                                                           \
            reportFailure(__FILE__, __LINE__, "expected exception from: " #expr); \
        }                                                                        \
    } while (false)

class TempFile {
public:
    TempFile(const std::string& extension, const std::string& content) {
        static int counter = 0;
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        path_ = std::filesystem::temp_directory_path() /
                ("cachesim_test_" + std::to_string(stamp) + "_" + std::to_string(counter++) + extension);
        std::ofstream out(path_);
        out << content;
    }
    ~TempFile() {
        std::error_code ec;
        std::filesystem::remove(path_, ec);
    }
    TempFile(const TempFile&) = delete;
    TempFile& operator=(const TempFile&) = delete;
    [[nodiscard]] const std::filesystem::path& path() const { return path_; }
    [[nodiscard]] std::string string() const { return path_.string(); }

private:
    std::filesystem::path path_;
};

CacheConfig makeCache(std::uint64_t capacity, std::uint64_t block_size,
                      AssociativityMode assoc, std::uint64_t ways,
                      ReplacementPolicy replacement = ReplacementPolicy::Lru,
                      WritePolicy write_policy = WritePolicy::WriteBack,
                      bool write_allocate = true) {
    CacheConfig c;
    c.capacity_bytes = capacity;
    c.block_size = block_size;
    c.associativity = assoc;
    c.ways = ways;
    c.replacement = replacement;
    c.write_policy = write_policy;
    c.write_allocate = write_allocate;
    return c;
}

HierarchyConfig makeHierarchy(const CacheConfig& l1, const CacheConfig& l2,
                              std::uint64_t l1_latency = 1, std::uint64_t l2_latency = 10,
                              std::uint64_t memory_latency = 100) {
    HierarchyConfig h;
    h.l1 = l1;
    h.l2 = l2;
    h.l1_latency = l1_latency;
    h.l2_latency = l2_latency;
    h.memory_latency = memory_latency;
    return h;
}

void accessBlock(Cache& cache, std::uint64_t block, bool is_write = false) {
    if (!cache.lookup(block, is_write)) {
        (void)cache.install(block, is_write && cache.config().write_policy == WritePolicy::WriteBack);
    }
}

std::vector<RunResult> runsFrom(const CompareResult& result) { return result.entries; }

// ---------------------------------------------------------------------------

void testCacheGeometryAndValidation() {
    const CacheConfig direct = makeCache(1024, 64, AssociativityMode::Direct, 0);
    CHECK(direct.validate().empty());
    CacheGeometry g = direct.geometry();
    CHECK_EQ(g.num_lines, 16ULL);
    CHECK_EQ(g.ways, 1ULL);
    CHECK_EQ(g.num_sets, 16ULL);
    CHECK_EQ(direct.associativityLabel(), std::string("Direct-mapped"));

    const CacheConfig set_assoc = makeCache(1024, 64, AssociativityMode::SetAssociative, 4);
    CHECK(set_assoc.validate().empty());
    g = set_assoc.geometry();
    CHECK_EQ(g.ways, 4ULL);
    CHECK_EQ(g.num_sets, 4ULL);
    CHECK_EQ(set_assoc.associativityLabel(), std::string("4-way set associative"));
    CHECK_EQ(set_assoc.geometryLabel(), std::string("1 KiB / 64 B / 4-way / 4 sets"));

    const CacheConfig full = makeCache(1024, 64, AssociativityMode::FullyAssociative, 0);
    CHECK(full.validate().empty());
    g = full.geometry();
    CHECK_EQ(g.ways, 16ULL);
    CHECK_EQ(g.num_sets, 1ULL);
    CHECK_EQ(full.associativityLabel(), std::string("Fully associative"));

    // One-way set associative resolves to the same geometry as direct-mapped.
    const CacheConfig one_way = makeCache(1024, 64, AssociativityMode::SetAssociative, 1);
    CHECK_EQ(one_way.geometry().ways, 1ULL);
    CHECK_EQ(one_way.geometry().num_sets, 16ULL);

    // Non-power-of-two geometries are supported as long as they divide evenly.
    const CacheConfig odd = makeCache(3 * 1024, 64, AssociativityMode::SetAssociative, 6);
    CHECK(odd.validate().empty());
    CHECK_EQ(odd.geometry().num_lines, 48ULL);
    CHECK_EQ(odd.geometry().num_sets, 8ULL);

    // Invalid configurations.
    CHECK(!makeCache(0, 64, AssociativityMode::Direct, 1).validate().empty());
    CHECK(!makeCache(1024, 0, AssociativityMode::Direct, 1).validate().empty());
    CHECK(!makeCache(1000, 64, AssociativityMode::Direct, 1).validate().empty());
    CHECK(!makeCache(1024, 64, AssociativityMode::SetAssociative, 0).validate().empty());
    CHECK(!makeCache(1024, 64, AssociativityMode::SetAssociative, 3).validate().empty());
    CHECK(!makeCache(1024, 64, AssociativityMode::SetAssociative, 17).validate().empty());
    CHECK_THROWS(makeCache(1000, 64, AssociativityMode::Direct, 1).geometry());

    // Hierarchy validation.
    HierarchyConfig h = defaultHierarchyConfig();
    CHECK(h.validate().empty());
    h.l2.block_size = 32;
    CHECK(!h.validate().empty());
    h = defaultHierarchyConfig();
    h.l1_latency = 0;
    CHECK(!h.validate().empty());
    h = defaultHierarchyConfig();
    h.l2_latency = 0;
    CHECK(!h.validate().empty());
    h = defaultHierarchyConfig();
    h.memory_latency = 0;
    CHECK(!h.validate().empty());
    CHECK_THROWS(CacheHierarchy(makeHierarchy(
        makeCache(64, 64, AssociativityMode::Direct, 1),
        makeCache(128, 32, AssociativityMode::Direct, 1))));
}

void testCacheDirectMapped() {
    Cache cache(makeCache(128, 64, AssociativityMode::Direct, 1));  // 2 sets, 1 way
    CHECK(!cache.lookup(0, false));
    CHECK_EQ(cache.install(0, false).occurred, false);
    CHECK(cache.lookup(0, false));

    CHECK(!cache.lookup(1, false));  // set 1, no eviction
    CHECK_EQ(cache.install(1, false).occurred, false);
    CHECK(cache.lookup(0, false));
    CHECK(cache.lookup(1, false));

    // Block 2 maps to set 0 and evicts block 0 only.
    CHECK(!cache.lookup(2, false));
    const EvictionInfo ev = cache.install(2, false);
    CHECK(ev.occurred);
    CHECK_EQ(ev.block_address, 0ULL);
    CHECK(!ev.dirty);
    CHECK(!cache.contains(0));
    CHECK(cache.contains(1));
    CHECK(cache.contains(2));
    CHECK(!cache.lookup(0, false));
    CHECK_EQ(cache.install(0, false).block_address, 2ULL);
    CHECK(cache.lookup(1, false));

    const CacheStats& s = cache.stats();
    CHECK_EQ(s.accesses, 8ULL);
    CHECK_EQ(s.hits, 4ULL);
    CHECK_EQ(s.misses, 4ULL);
    CHECK_EQ(s.evictions, 2ULL);
    CHECK_NEAR(s.hitRate(), 0.5, 1e-12);
    CHECK_NEAR(s.missRate(), 0.5, 1e-12);
}

void testCacheLruVsFifo() {
    // Four-way fully associative with one set.
    Cache lru(makeCache(256, 64, AssociativityMode::FullyAssociative, 0, ReplacementPolicy::Lru));
    Cache fifo(makeCache(256, 64, AssociativityMode::FullyAssociative, 0, ReplacementPolicy::Fifo));
    for (std::uint64_t b = 1; b <= 4; ++b) {
        CHECK(!lru.lookup(b, false));
        CHECK_EQ(lru.install(b, false).occurred, false);
        CHECK(!fifo.lookup(b, false));
        CHECK_EQ(fifo.install(b, false).occurred, false);
    }
    CHECK(lru.lookup(1, false));   // refresh block 1 under LRU; FIFO ignores hits
    CHECK(fifo.lookup(1, false));

    CHECK(!lru.lookup(5, false));
    const EvictionInfo lru_ev = lru.install(5, false);
    CHECK_EQ(lru_ev.block_address, 2ULL);
    CHECK(lru.contains(1));
    CHECK(!lru.contains(2));

    CHECK(!fifo.lookup(5, false));
    const EvictionInfo fifo_ev = fifo.install(5, false);
    CHECK_EQ(fifo_ev.block_address, 1ULL);
    CHECK(!fifo.contains(1));
    CHECK(fifo.contains(2));
    CHECK(fifo.contains(3));
    CHECK(fifo.contains(4));
    CHECK(fifo.contains(5));

    // Fully associative replacement works across arbitrary block numbers.
    CHECK(!fifo.lookup(100, false));
    CHECK_EQ(fifo.install(100, false).block_address, 2ULL);
    CHECK(fifo.contains(100));

    // Set associative: blocks 0,2,4,6,8 all share set 0 in a 2-way, 2-set cache.
    Cache set_cache(makeCache(256, 64, AssociativityMode::SetAssociative, 2, ReplacementPolicy::Lru));
    CHECK_EQ(set_cache.geometry().num_sets, 2ULL);
    accessBlock(set_cache, 0);
    accessBlock(set_cache, 2);
    accessBlock(set_cache, 4);  // evicts 0
    CHECK(set_cache.contains(2));
    CHECK(set_cache.contains(4));
    CHECK(!set_cache.contains(0));
    // Block 1 uses set 1 and does not disturb set 0.
    accessBlock(set_cache, 1);
    CHECK(set_cache.contains(1));
    CHECK(set_cache.contains(2));
    CHECK(set_cache.contains(4));
    CHECK(!set_cache.lookup(0, false));
}

void testCacheDirtyAndWritePolicyFlags() {
    Cache wb(makeCache(64, 64, AssociativityMode::Direct, 1, ReplacementPolicy::Lru,
                       WritePolicy::WriteBack));
    accessBlock(wb, 0, false);
    CHECK(wb.lookup(0, false));
    CHECK(wb.lookup(0, true));  // dirty
    accessBlock(wb, 1, false);  // evicts 0
    CHECK_EQ(wb.stats().dirty_evictions, 1ULL);
    CHECK_EQ(wb.stats().write_hits, 1ULL);
    CHECK_EQ(wb.stats().read_hits, 1ULL);

    Cache wt(makeCache(64, 64, AssociativityMode::Direct, 1, ReplacementPolicy::Lru,
                       WritePolicy::WriteThrough));
    accessBlock(wt, 0, false);
    CHECK(wt.lookup(0, true));
    accessBlock(wt, 1, false);
    CHECK_EQ(wt.stats().dirty_evictions, 0ULL);
    CHECK_EQ(wt.stats().evictions, 1ULL);

    Cache empty(makeCache(64, 64, AssociativityMode::Direct, 1));
    CHECK_NEAR(empty.stats().hitRate(), 0.0, 1e-15);
    CHECK_NEAR(empty.stats().missRate(), 0.0, 1e-15);
}

void testCacheHitMissRates() {
    Cache cache(makeCache(64, 64, AssociativityMode::Direct, 1));
    CHECK(cache.stats().accesses == 0);
    accessBlock(cache, 0, false);
    accessBlock(cache, 0, true);
    accessBlock(cache, 0, false);
    accessBlock(cache, 1, false);
    const CacheStats& s = cache.stats();
    CHECK_EQ(s.accesses, 4ULL);
    CHECK_EQ(s.reads, 3ULL);
    CHECK_EQ(s.writes, 1ULL);
    CHECK_EQ(s.hits, 2ULL);
    CHECK_EQ(s.misses, 2ULL);
    CHECK_EQ(s.read_hits, 1ULL);
    CHECK_EQ(s.write_hits, 1ULL);
    CHECK_NEAR(s.hitRate(), 0.5, 1e-12);
    CHECK_NEAR(s.missRate(), 0.5, 1e-12);
}

void testHierarchyWritebackProtocol() {
    // L1: 64 B direct (1 line). L2: 128 B direct (2 lines). Both write-back + write-allocate.
    CacheHierarchy h(makeHierarchy(makeCache(64, 64, AssociativityMode::Direct, 1),
                                   makeCache(128, 64, AssociativityMode::Direct, 1)));
    h.access(0, 1, false);    // R b0: L1 miss, L2 miss, memory read
    h.access(0, 1, true);     // W b0: L1 hit, dirty, no L2 access
    h.access(64, 1, false);   // R b1: L1 evicts dirty b0 -> writeback hits L2
    h.access(0, 1, false);    // R b0: L1 miss, L2 hit
    h.access(0, 1, true);     // W b0: L1 hit, dirty
    h.access(128, 1, false);  // R b2: L2 evicts dirty b0; L1 writeback misses L2 -> memory
    h.access(0, 1, false);    // R b0: L1 miss, L2 miss, memory read

    const HierarchyStats& s = h.stats();
    CHECK_EQ(s.operations, 7ULL);
    CHECK_EQ(s.line_requests, 7ULL);

    CHECK_EQ(s.l1.accesses, 7ULL);
    CHECK_EQ(s.l1.reads, 5ULL);
    CHECK_EQ(s.l1.writes, 2ULL);
    CHECK_EQ(s.l1.hits, 2ULL);
    CHECK_EQ(s.l1.misses, 5ULL);
    CHECK_EQ(s.l1.read_hits, 0ULL);
    CHECK_EQ(s.l1.write_hits, 2ULL);
    CHECK_EQ(s.l1.evictions, 4ULL);
    CHECK_EQ(s.l1.dirty_evictions, 2ULL);

    CHECK_EQ(s.l2.accesses, 5ULL);
    CHECK_EQ(s.l2.reads, 5ULL);
    CHECK_EQ(s.l2.writes, 0ULL);
    CHECK_EQ(s.l2.hits, 1ULL);
    CHECK_EQ(s.l2.misses, 4ULL);
    CHECK_EQ(s.l2.read_hits, 1ULL);
    CHECK_EQ(s.l2.evictions, 2ULL);
    CHECK_EQ(s.l2.dirty_evictions, 1ULL);

    CHECK_EQ(s.l1_writebacks, 2ULL);
    CHECK_EQ(s.l1_writebacks_l2_hits, 1ULL);
    CHECK_EQ(s.memory_reads, 4ULL);
    CHECK_EQ(s.memory_writes, 2ULL);
}

void testHierarchyWriteThrough() {
    // Write-through + write-allocate L1, write-back + write-allocate L2.
    CacheHierarchy h(makeHierarchy(
        makeCache(64, 64, AssociativityMode::Direct, 1, ReplacementPolicy::Lru,
                  WritePolicy::WriteThrough, true),
        makeCache(128, 64, AssociativityMode::Direct, 1, ReplacementPolicy::Lru,
                  WritePolicy::WriteBack, true)));
    h.access(0, 1, true);   // L1 miss: L2 write miss allocates dirty line, one memory read
    h.access(0, 1, true);   // L1 hit: write-through hits L2
    h.access(0, 1, false);  // L1 hit: no L2 traffic

    const HierarchyStats& s = h.stats();
    CHECK_EQ(s.l1.accesses, 3ULL);
    CHECK_EQ(s.l1.hits, 2ULL);
    CHECK_EQ(s.l1.misses, 1ULL);
    CHECK_EQ(s.l1.read_hits, 1ULL);
    CHECK_EQ(s.l1.write_hits, 1ULL);
    CHECK_EQ(s.l1.evictions, 0ULL);
    CHECK_EQ(s.l2.accesses, 2ULL);
    CHECK_EQ(s.l2.writes, 2ULL);
    CHECK_EQ(s.l2.hits, 1ULL);
    CHECK_EQ(s.l2.misses, 1ULL);
    CHECK_EQ(s.l2.write_hits, 1ULL);
    CHECK_EQ(s.memory_reads, 1ULL);
    CHECK_EQ(s.memory_writes, 0ULL);
    CHECK_EQ(s.l1_writebacks, 0ULL);
    CHECK(h.l2().contains(0));

    // Write-through L1 + write-through L2 with no write-allocate at L2.
    CacheHierarchy bypass(makeHierarchy(
        makeCache(64, 64, AssociativityMode::Direct, 1, ReplacementPolicy::Lru,
                  WritePolicy::WriteThrough, true),
        makeCache(128, 64, AssociativityMode::Direct, 1, ReplacementPolicy::Lru,
                  WritePolicy::WriteThrough, false)));
    bypass.access(0, 1, true);
    bypass.access(0, 1, true);
    bypass.access(0, 1, false);
    const HierarchyStats& b = bypass.stats();
    CHECK_EQ(b.l1.accesses, 3ULL);
    CHECK_EQ(b.l1.hits, 2ULL);
    CHECK_EQ(b.l1.misses, 1ULL);
    CHECK_EQ(b.l2.accesses, 2ULL);
    CHECK_EQ(b.l2.hits, 0ULL);
    CHECK_EQ(b.l2.misses, 2ULL);
    CHECK_EQ(b.l2.evictions, 0ULL);
    CHECK_EQ(b.memory_reads, 0ULL);
    CHECK_EQ(b.memory_writes, 2ULL);
    CHECK(!bypass.l2().contains(0));
    CHECK(bypass.l1().contains(0));
}

void testHierarchyNoWriteAllocate() {
    // L1 write-back + no-write-allocate: writes bypass L1 and go to L2.
    CacheHierarchy h(makeHierarchy(
        makeCache(64, 64, AssociativityMode::Direct, 1, ReplacementPolicy::Lru,
                  WritePolicy::WriteBack, false),
        makeCache(128, 64, AssociativityMode::Direct, 1, ReplacementPolicy::Lru,
                  WritePolicy::WriteBack, true)));
    h.access(0, 1, true);   // L1 miss (no install); L2 write miss: read-from-memory + allocate dirty
    CHECK(!h.l1().contains(0));  // first write did not allocate in L1
    CHECK(h.l2().contains(0));
    h.access(0, 1, true);   // L1 miss; L2 write hit
    CHECK(!h.l1().contains(0));
    h.access(0, 1, false);  // L1 miss, L2 read hit, now L1 allocates clean copy

    const HierarchyStats& s = h.stats();
    CHECK_EQ(s.l1.accesses, 3ULL);
    CHECK_EQ(s.l1.hits, 0ULL);
    CHECK_EQ(s.l1.misses, 3ULL);
    CHECK_EQ(s.l1.evictions, 0ULL);
    CHECK_EQ(s.l2.accesses, 3ULL);
    CHECK_EQ(s.l2.reads, 1ULL);
    CHECK_EQ(s.l2.writes, 2ULL);
    CHECK_EQ(s.l2.hits, 2ULL);
    CHECK_EQ(s.l2.misses, 1ULL);
    CHECK_EQ(s.l2.read_hits, 1ULL);
    CHECK_EQ(s.l2.write_hits, 1ULL);
    CHECK_EQ(s.memory_reads, 1ULL);
    CHECK_EQ(s.memory_writes, 0ULL);
    CHECK(h.l1().contains(0));  // the later read allocated a clean copy

    // L2 write-back + no-write-allocate: a write demand that misses L2 is
    // forwarded to memory without allocating an L2 line. Write-through L1
    // ensures L2 actually sees the write demand.
    CacheHierarchy bypass(makeHierarchy(
        makeCache(64, 64, AssociativityMode::Direct, 1, ReplacementPolicy::Lru,
                  WritePolicy::WriteThrough, true),
        makeCache(128, 64, AssociativityMode::Direct, 1, ReplacementPolicy::Lru,
                  WritePolicy::WriteBack, false)));
    bypass.access(0, 1, true);   // L1 write miss -> L2 write miss, no allocate -> memory write
    bypass.access(0, 1, true);   // L1 hit, write-through -> L2 write miss -> memory write
    bypass.access(0, 1, false);  // L1 hit; no L2 traffic
    const HierarchyStats& b = bypass.stats();
    CHECK_EQ(b.l1.misses, 1ULL);
    CHECK_EQ(b.l1.hits, 2ULL);
    CHECK_EQ(b.l2.accesses, 2ULL);
    CHECK_EQ(b.l2.misses, 2ULL);
    CHECK_EQ(b.l2.writes, 2ULL);
    CHECK_EQ(b.l2.hits, 0ULL);
    CHECK_EQ(b.memory_reads, 0ULL);
    CHECK_EQ(b.memory_writes, 2ULL);
    CHECK(!bypass.l2().contains(0));
    CHECK(bypass.l1().contains(0));
}

void testHierarchyWritebackAbsorption() {
    // L1: one 64 B line. L2: four 64 B lines, fully associative, write-back.
    CacheHierarchy h(makeHierarchy(makeCache(64, 64, AssociativityMode::Direct, 1),
                                   makeCache(256, 64, AssociativityMode::FullyAssociative, 0)));
    h.access(0, 1, false);    // R b0 -> L1 miss, L2 miss (mem read 1)
    h.access(0, 1, true);     // W b0 -> L1 hit (dirty)
    h.access(64, 1, false);   // R b1 -> L2 miss (mem read 2); dirty b0 written back and absorbed by L2
    {
        const HierarchyStats& s = h.stats();
        CHECK_EQ(s.l2.accesses, 2ULL);
        CHECK_EQ(s.l2.misses, 2ULL);
        CHECK_EQ(s.l2.hits, 0ULL);
        CHECK_EQ(s.l1_writebacks, 1ULL);
        CHECK_EQ(s.l1_writebacks_l2_hits, 1ULL);
        CHECK_EQ(s.memory_reads, 2ULL);
        CHECK_EQ(s.memory_writes, 0ULL);
        CHECK_EQ(s.l2.dirty_evictions, 0ULL);
        CHECK(h.l2().contains(0));
        CHECK(h.l2().contains(1));
        CHECK(!h.l1().contains(0));
        CHECK(h.l1().contains(1));

        // The absorbed line is now dirty in L2.
        bool l2_block0_dirty = false;
        for (const auto& set : h.l2().sets()) {
            for (const auto& line : set) {
                if (line.valid && line.tag == 0) {
                    l2_block0_dirty = line.dirty;
                }
            }
        }
        CHECK(l2_block0_dirty);
    }

    h.access(128, 1, false);  // b2
    h.access(192, 1, false);  // b3
    h.access(256, 1, false);  // b4: evicts LRU b1 (clean), not dirty b0
    CHECK_EQ(h.stats().memory_writes, 0ULL);
    CHECK_EQ(h.stats().l2.evictions, 1ULL);
    h.access(320, 1, false);  // b5: evicts dirty b0 -> memory write
    CHECK_EQ(h.stats().l2.dirty_evictions, 1ULL);
    CHECK_EQ(h.stats().memory_writes, 1ULL);
    CHECK_EQ(h.stats().l2.evictions, 2ULL);

    // L1 writeback arriving at a write-through L2 is forwarded to memory.
    CacheHierarchy wt(makeHierarchy(
        makeCache(64, 64, AssociativityMode::Direct, 1, ReplacementPolicy::Lru,
                  WritePolicy::WriteBack, true),
        makeCache(256, 64, AssociativityMode::FullyAssociative, 0, ReplacementPolicy::Lru,
                  WritePolicy::WriteThrough, true)));
    wt.access(0, 1, false);
    wt.access(0, 1, true);
    wt.access(64, 1, false);
    CHECK_EQ(wt.stats().l1_writebacks, 1ULL);
    CHECK_EQ(wt.stats().l1_writebacks_l2_hits, 1ULL);
    CHECK_EQ(wt.stats().memory_writes, 1ULL);
}

void testHierarchySplitAndErrors() {
    CacheHierarchy h(makeHierarchy(
        makeCache(128, 64, AssociativityMode::Direct, 1),
        makeCache(256, 64, AssociativityMode::FullyAssociative, 0)));
    h.access(60, 8, false);  // spans block 0 and block 1
    CHECK_EQ(h.stats().operations, 1ULL);
    CHECK_EQ(h.stats().line_requests, 2ULL);
    CHECK_EQ(h.stats().l1.accesses, 2ULL);
    CHECK_EQ(h.stats().l1.misses, 2ULL);
    CHECK_EQ(h.stats().l2.accesses, 2ULL);
    CHECK_EQ(h.stats().l2.misses, 2ULL);
    CHECK_EQ(h.stats().memory_reads, 2ULL);
    CHECK(h.l1().contains(0));
    CHECK(h.l1().contains(1));

    h.access(64, 1, false);
    CHECK_EQ(h.stats().operations, 2ULL);
    CHECK_EQ(h.stats().line_requests, 3ULL);
    CHECK_EQ(h.stats().l1.accesses, 3ULL);
    CHECK_EQ(h.stats().l1.hits, 1ULL);
    CHECK_EQ(h.stats().l2.accesses, 2ULL);

    CHECK_THROWS(h.access(0, 0, false));
    CHECK_THROWS(h.access(std::numeric_limits<std::uint64_t>::max(), 2, false));

    // A one-byte access at the very top of the address space is representable.
    // Use a fresh hierarchy so geometry arithmetic stays simple.
    CacheHierarchy top(makeHierarchy(
        makeCache(128, 64, AssociativityMode::Direct, 1),
        makeCache(256, 64, AssociativityMode::FullyAssociative, 0)));
    top.access(std::numeric_limits<std::uint64_t>::max(), 1, false);
    CHECK_EQ(top.stats().l1.accesses, 1ULL);
    CHECK_EQ(top.stats().line_requests, 1ULL);
}

void testMetrics() {
    HierarchyConfig config = defaultHierarchyConfig();
    config.l1_latency = 1;
    config.l2_latency = 10;
    config.memory_latency = 100;

    HierarchyStats stats;
    stats.l1.accesses = 100;
    stats.l1.hits = 90;
    stats.l1.misses = 10;
    stats.l2.accesses = 10;
    stats.l2.hits = 8;
    stats.l2.misses = 2;

    const Metrics m = computeMetrics(config, stats);
    CHECK_NEAR(m.l1_hit_rate, 0.90, 1e-12);
    CHECK_NEAR(m.l1_miss_rate, 0.10, 1e-12);
    CHECK_NEAR(m.l2_hit_rate, 0.80, 1e-12);
    CHECK_NEAR(m.l2_miss_rate, 0.20, 1e-12);
    CHECK_NEAR(m.l2_global_miss_rate, 0.02, 1e-12);
    CHECK_NEAR(m.l1_miss_penalty, 30.0, 1e-12);
    CHECK_NEAR(m.amat_cycles, 4.0, 1e-12);

    // All L1 hits: L2 has no accesses, so its local miss rate is zero.
    HierarchyStats all_hits;
    all_hits.l1.accesses = 50;
    all_hits.l1.hits = 50;
    const Metrics m2 = computeMetrics(config, all_hits);
    CHECK_NEAR(m2.l2_miss_rate, 0.0, 1e-12);
    CHECK_NEAR(m2.l2_global_miss_rate, 0.0, 1e-12);
    CHECK_NEAR(m2.l1_miss_penalty, 10.0, 1e-12);
    CHECK_NEAR(m2.amat_cycles, 1.0, 1e-12);

    // Empty run.
    HierarchyStats empty;
    const Metrics m3 = computeMetrics(config, empty);
    CHECK_NEAR(m3.amat_cycles, 0.0, 1e-12);
    CHECK_NEAR(m3.l1_hit_rate, 0.0, 1e-12);
    CHECK_NEAR(m3.l2_hit_rate, 0.0, 1e-12);
}

void testTraceParser() {
    std::istringstream input(
        "# comment line\n"
        "// another comment\n"
        "\n"
        "R 0x1000\n"
        "W 0x1040 8\n"
        "L 0x2000, 4   # inline comment\n"
        "S 4096 2\n"
        "0x3000\n"
        "2048\n"
        "load 0X4000\n"
        "STORE 0x5000 16\n"
        "read 0x6000 1\n");
    const Trace trace = parseTrace(input, "test.trace");
    CHECK_EQ(trace.ops.size(), 9ULL);
    CHECK_EQ(trace.reads, 6ULL);
    CHECK_EQ(trace.writes, 3ULL);

    CHECK(trace.ops[0].type == OpType::Read);
    CHECK_EQ(trace.ops[0].address, 0x1000ULL);
    CHECK_EQ(trace.ops[0].size, 1U);
    CHECK(trace.ops[1].type == OpType::Write);
    CHECK_EQ(trace.ops[1].address, 0x1040ULL);
    CHECK_EQ(trace.ops[1].size, 8U);
    CHECK(trace.ops[2].type == OpType::Read);
    CHECK_EQ(trace.ops[2].address, 0x2000ULL);
    CHECK_EQ(trace.ops[2].size, 4U);
    CHECK(trace.ops[3].type == OpType::Write);
    CHECK_EQ(trace.ops[3].address, 4096ULL);
    CHECK_EQ(trace.ops[3].size, 2U);
    CHECK(trace.ops[4].type == OpType::Read);
    CHECK_EQ(trace.ops[4].address, 0x3000ULL);
    CHECK_EQ(trace.ops[4].size, 1U);
    CHECK_EQ(trace.ops[5].address, 2048ULL);
    CHECK_EQ(trace.ops[6].address, 0x4000ULL);
    CHECK(trace.ops[7].type == OpType::Write);
    CHECK_EQ(trace.ops[7].size, 16U);
    CHECK_EQ(trace.ops[8].size, 1U);
    CHECK_EQ(trace.ops[8].address, 0x6000ULL);

    {
        std::istringstream comments_only("  # only comments\n\n");
        CHECK(parseTrace(comments_only).empty());
    }
    CHECK_EQ(parseAddress("0x10"), 16ULL);
    CHECK_EQ(parseAddress("16"), 16ULL);
    CHECK_EQ(parseAddress("0"), 0ULL);

    const auto parse_error = [](const std::string& text) {
        try {
            std::istringstream input(text);
            (void)parseTrace(input, "bad.trace");
            return false;
        } catch (const std::exception&) {
            return true;
        }
    };
    CHECK(parse_error("X 0x1000\n"));
    CHECK(parse_error("R\n"));
    CHECK(parse_error("R 0x1000 0\n"));
    CHECK(parse_error("R 0x1000 8 9\n"));
    CHECK(parse_error("0x1000 8 9\n"));
    CHECK(parse_error("R 0xZZ\n"));
    CHECK(parse_error("R -4\n"));
    CHECK(parse_error("R 0xFFFFFFFFFFFFFFFF 2\n"));
    CHECK(parse_error("W 0x1000 4294967296\n"));

    // Errors include the source and 1-based line number.
    try {
        std::istringstream bad_input("R 0x0\nQ 0x10\n");
        (void)parseTrace(bad_input, "sample.trace");
        CHECK(false);
    } catch (const std::exception& e) {
        const std::string message = e.what();
        CHECK(message.find("sample.trace:2") != std::string::npos);
    }

    CHECK_THROWS(loadTraceFile("/tmp/opencode/cachesim_definitely_missing_trace_file.txt"));

    const TempFile trace_file(".trace", "R 0x10\nW 0x20 4\n");
    const Trace loaded = loadTraceFile(trace_file.string());
    CHECK_EQ(loaded.ops.size(), 2ULL);
    CHECK_EQ(loaded.reads, 1ULL);
    CHECK_EQ(loaded.writes, 1ULL);
}

void testWorkloadGeneration() {
    CHECK(parseWorkloadKind("sequential") == WorkloadKind::Sequential);
    CHECK(parseWorkloadKind("seq") == WorkloadKind::Sequential);
    CHECK(parseWorkloadKind("STRIDED") == WorkloadKind::Strided);
    CHECK(parseWorkloadKind("rand") == WorkloadKind::Random);
    CHECK(parseWorkloadKind("mix") == WorkloadKind::Mixed);
    CHECK_THROWS(parseWorkloadKind("matrix"));
    CHECK_EQ(std::string(toString(WorkloadKind::Mixed)), std::string("mixed"));

    WorkloadOptions options;
    options.kind = WorkloadKind::Mixed;
    options.count = 5000;
    options.seed = 7;
    const Workload a = generateWorkload(options);
    const Workload b = generateWorkload(options);
    CHECK_EQ(a.trace.ops.size(), 5000ULL);
    CHECK_EQ(a.info.operations, 5000ULL);
    CHECK_EQ(a.info.reads + a.info.writes, 5000ULL);
    CHECK_EQ(a.trace.reads, a.info.reads);
    CHECK_EQ(a.trace.writes, a.info.writes);
    CHECK_EQ(a.info.kind, std::string("mixed"));
    CHECK(a.trace.ops == b.trace.ops);  // deterministic
    CHECK(a.info.detail == b.info.detail);
    CHECK(a.info.detail.find("64 KiB") != std::string::npos);
    CHECK(a.info.detail.find("25%") != std::string::npos);

    options.seed = 8;
    const Workload c = generateWorkload(options);
    CHECK(!(a.trace.ops == c.trace.ops));

    // Write ratio 0 and 1.
    WorkloadOptions no_writes;
    no_writes.kind = WorkloadKind::Random;
    no_writes.count = 1000;
    no_writes.write_ratio = 0.0;
    const Workload r0 = generateWorkload(no_writes);
    CHECK_EQ(r0.trace.writes, 0ULL);
    CHECK_EQ(r0.trace.reads, 1000ULL);
    no_writes.write_ratio = 1.0;
    const Workload r1 = generateWorkload(no_writes);
    CHECK_EQ(r1.trace.writes, 1000ULL);

    // Random accesses stay inside the working set and are 8-byte aligned.
    WorkloadOptions random_opts;
    random_opts.kind = WorkloadKind::Random;
    random_opts.count = 2000;
    random_opts.working_set = 4096;
    const Workload random = generateWorkload(random_opts);
    bool aligned = true;
    bool in_range = true;
    for (const TraceOp& op : random.trace.ops) {
        aligned = aligned && (op.address % 8 == 0);
        in_range = in_range && (op.address < 4096) && (op.size == 8);
    }
    CHECK(aligned);
    CHECK(in_range);

    // Sequential scan repeats with the working set.
    WorkloadOptions seq;
    seq.kind = WorkloadKind::Sequential;
    seq.count = 6;
    seq.stride = 64;
    seq.working_set = 256;
    seq.write_ratio = 0.0;
    const Workload s = generateWorkload(seq);
    const std::vector<std::uint64_t> expected_seq = {0, 64, 128, 192, 0, 64};
    for (std::size_t i = 0; i < expected_seq.size(); ++i) {
        CHECK_EQ(s.trace.ops[i].address, expected_seq[i]);
    }

    // Strided scan.
    WorkloadOptions strided;
    strided.kind = WorkloadKind::Strided;
    strided.count = 5;
    strided.stride = 128;
    strided.working_set = 512;
    strided.write_ratio = 0.0;
    const Workload st = generateWorkload(strided);
    const std::vector<std::uint64_t> expected_strided = {0, 128, 256, 384, 0};
    for (std::size_t i = 0; i < expected_strided.size(); ++i) {
        CHECK_EQ(st.trace.ops[i].address, expected_strided[i]);
    }
    CHECK(st.info.detail.find("stride 128 B") != std::string::npos);

    // A mixed workload whose working set is smaller than the default 64 KiB
    // hot region keeps every access inside the requested working set.
    WorkloadOptions tiny_mixed;
    tiny_mixed.kind = WorkloadKind::Mixed;
    tiny_mixed.count = 3000;
    tiny_mixed.working_set = 8 * 1024;
    const Workload tiny = generateWorkload(tiny_mixed);
    bool tiny_in_range = true;
    for (const TraceOp& op : tiny.trace.ops) {
        tiny_in_range = tiny_in_range && (op.address + op.size <= 8 * 1024);
    }
    CHECK(tiny_in_range);
    CHECK(tiny.info.detail.find("hot (8 KiB)") != std::string::npos);

    // Large modular multiplication does not overflow.
    WorkloadOptions large;
    large.kind = WorkloadKind::Sequential;
    large.count = 500;
    large.stride = 1000000007ULL;
    large.working_set = 1000000007ULL * 3ULL;
    large.write_ratio = 0.0;
    const Workload lg = generateWorkload(large);
    for (std::size_t i = 0; i < lg.trace.ops.size(); ++i) {
        const std::uint64_t expected =
            (static_cast<std::uint64_t>(i) * 1000000007ULL) % (1000000007ULL * 3ULL);
        CHECK_EQ(lg.trace.ops[i].address, expected);
    }

    // Invalid options.
    auto invalid = [](const WorkloadOptions& o) {
        try {
            (void)generateWorkload(o);
            return false;
        } catch (const std::invalid_argument&) {
            return true;
        }
    };
    WorkloadOptions bad;
    bad.count = 0;
    CHECK(invalid(bad));
    bad = WorkloadOptions{};
    bad.write_ratio = 1.5;
    CHECK(invalid(bad));
    bad = WorkloadOptions{};
    bad.write_ratio = -0.1;
    CHECK(invalid(bad));
    bad = WorkloadOptions{};
    bad.working_set = 0;
    CHECK(invalid(bad));
    bad = WorkloadOptions{};
    bad.kind = WorkloadKind::Sequential;
    bad.stride = 128;
    bad.working_set = 64;
    CHECK(invalid(bad));
    bad = WorkloadOptions{};
    bad.kind = WorkloadKind::Strided;
    bad.stride = 0;
    CHECK(invalid(bad));
    bad = WorkloadOptions{};
    bad.kind = WorkloadKind::Random;
    bad.stride = 8;
    CHECK(invalid(bad));
    bad = WorkloadOptions{};
    bad.kind = WorkloadKind::Mixed;
    bad.stride = 8;
    CHECK(invalid(bad));
    bad = WorkloadOptions{};
    bad.working_set = std::numeric_limits<std::uint64_t>::max();
    CHECK(invalid(bad));
}

void testConfigParsing() {
    CHECK_EQ(parseByteSize("64"), 64ULL);
    CHECK_EQ(parseByteSize("64B"), 64ULL);
    CHECK_EQ(parseByteSize("64 b"), 64ULL);
    CHECK_EQ(parseByteSize("32KB"), 32768ULL);
    CHECK_EQ(parseByteSize("32 KiB"), 32768ULL);
    CHECK_EQ(parseByteSize("32k"), 32768ULL);
    CHECK_EQ(parseByteSize("2MB"), 2ULL * 1024 * 1024);
    CHECK_EQ(parseByteSize("2MiB"), 2ULL * 1024 * 1024);
    CHECK_EQ(parseByteSize("1g"), 1024ULL * 1024 * 1024);
    CHECK_THROWS(parseByteSize(""));
    CHECK_THROWS(parseByteSize("MB"));
    CHECK_THROWS(parseByteSize("0KB"));
    CHECK_THROWS(parseByteSize("1.5MB"));
    CHECK_THROWS(parseByteSize("32XB"));
    CHECK_THROWS(parseByteSize("999999999999999999999999999999GB"));
    CHECK_THROWS(parseByteSize("18446744073709551615GB"));

    CHECK_EQ(parsePositiveU64("42"), 42ULL);
    CHECK_EQ(parseUnsignedU64("0"), 0ULL);
    CHECK_THROWS(parsePositiveU64("0"));
    CHECK_THROWS(parsePositiveU64("-1"));
    CHECK_THROWS(parsePositiveU64("12x"));

    CHECK(parseBool("true"));
    CHECK(parseBool("YES"));
    CHECK(parseBool("1"));
    CHECK(!parseBool("false"));
    CHECK(!parseBool("off"));
    CHECK_THROWS(parseBool("maybe"));

    CHECK(parseReplacement("lru") == ReplacementPolicy::Lru);
    CHECK(parseReplacement("FIFO") == ReplacementPolicy::Fifo);
    CHECK_THROWS(parseReplacement("LFU"));
    CHECK(parseWritePolicy("write-back") == WritePolicy::WriteBack);
    CHECK(parseWritePolicy("wb") == WritePolicy::WriteBack);
    CHECK(parseWritePolicy("write_through") == WritePolicy::WriteThrough);
    CHECK(parseWritePolicy("WT") == WritePolicy::WriteThrough);
    CHECK_THROWS(parseWritePolicy("write-only"));

    CacheConfig cache = defaultHierarchyConfig().l1;
    setAssociativity(cache, "direct", "test");
    CHECK(cache.associativity == AssociativityMode::Direct);
    setAssociativity(cache, "FULL", "test");
    CHECK(cache.associativity == AssociativityMode::FullyAssociative);
    setAssociativity(cache, "1", "test");
    CHECK(cache.associativity == AssociativityMode::Direct);
    setAssociativity(cache, "16", "test");
    CHECK(cache.associativity == AssociativityMode::SetAssociative);
    CHECK_EQ(cache.ways, 16ULL);
    CHECK_THROWS(setAssociativity(cache, "0", "test"));
    CHECK_THROWS(setAssociativity(cache, "three", "test"));

    HierarchyConfig config = defaultHierarchyConfig();
    applyConfigValue(config, "l1.capacity", "16KB", "test");
    applyConfigValue(config, "l1.block_size", "32", "test");
    applyConfigValue(config, "l1.assoc", "direct", "test");
    applyConfigValue(config, "l1.policy", "fifo", "test");
    applyConfigValue(config, "l1.write_policy", "write-through", "test");
    applyConfigValue(config, "l1.write_allocate", "no", "test");
    applyConfigValue(config, "l1.latency", "2", "test");
    applyConfigValue(config, "l2.size", "64KiB", "test");
    applyConfigValue(config, "l2.block", "32B", "test");
    applyConfigValue(config, "l2.associativity", "full", "test");
    applyConfigValue(config, "l2.replacement", "LRU", "test");
    applyConfigValue(config, "l2.write_policy", "wt", "test");
    applyConfigValue(config, "l2.write_allocate", "false", "test");
    applyConfigValue(config, "l2.hit_latency", "5", "test");
    applyConfigValue(config, "memory.latency", "80", "test");
    CHECK(config.validate().empty());
    CHECK_EQ(config.l1.capacity_bytes, 16384ULL);
    CHECK_EQ(config.l1.block_size, 32ULL);
    CHECK(config.l1.associativity == AssociativityMode::Direct);
    CHECK(config.l1.replacement == ReplacementPolicy::Fifo);
    CHECK(config.l1.write_policy == WritePolicy::WriteThrough);
    CHECK(!config.l1.write_allocate);
    CHECK_EQ(config.l1_latency, 2ULL);
    CHECK_EQ(config.l2.capacity_bytes, 65536ULL);
    CHECK_EQ(config.l2.resolvedWays(), 2048ULL);  // full associativity
    CHECK_EQ(config.l2_latency, 5ULL);
    CHECK_EQ(config.memory_latency, 80ULL);
    CHECK_THROWS(applyConfigValue(config, "l3.capacity", "1KB", "test"));
    CHECK_THROWS(applyConfigValue(config, "l1.colour", "blue", "test"));
    CHECK_THROWS(applyConfigValue(config, "l1.latency", "0", "test"));
}

void testConfigFile() {
    const TempFile file(".conf",
                        "# comment\n"
                        "; another comment style\n"
                        "l1.capacity = 16KB\n"
                        "l1.block_size = 32B\n"
                        "l1.associativity = direct\n"
                        "l1.replacement = FIFO\n"
                        "l1.write_policy = write-through\n"
                        "l1.write_allocate = false\n"
                        "l1.latency = 2\n"
                        "l2.capacity = 64KB\n"
                        "l2.block_size = 32B\n"
                        "l2.associativity = full\n"
                        "l2.replacement = LRU\n"
                        "l2.write_policy = write-back\n"
                        "l2.write_allocate = true\n"
                        "l2.latency = 12\n"
                        "memory.latency = 80\n"
                        "\n"
                        "[config \"Small L1\"]\n"
                        "l1.capacity = 8KB   # inline comment\n"
                        "\n"
                        "[config big-l2]\n"
                        "l2.capacity = 128KB\n"
                        "l2.associativity = 4\n");
    const ConfigFile parsed = loadConfigFile(file.string());
    CHECK(parsed.base.validate().empty());
    CHECK_EQ(parsed.base.l1.capacity_bytes, 16384ULL);
    CHECK_EQ(parsed.base.l1.block_size, 32ULL);
    CHECK(parsed.base.l1.replacement == ReplacementPolicy::Fifo);
    CHECK_EQ(parsed.base.l1_latency, 2ULL);
    CHECK_EQ(parsed.base.l2_latency, 12ULL);
    CHECK_EQ(parsed.base.memory_latency, 80ULL);
    CHECK_EQ(parsed.configs.size(), 2ULL);
    CHECK_EQ(parsed.configs[0].name, std::string("Small L1"));
    CHECK_EQ(parsed.configs[0].config.l1.capacity_bytes, 8192ULL);
    CHECK_EQ(parsed.configs[0].config.l2.capacity_bytes, 65536ULL);
    CHECK(parsed.configs[0].config.l1.replacement == ReplacementPolicy::Fifo);
    CHECK_EQ(parsed.configs[1].name, std::string("big-l2"));
    CHECK_EQ(parsed.configs[1].config.l2.capacity_bytes, 131072ULL);
    CHECK_EQ(parsed.configs[1].config.l2.ways, 4ULL);
    CHECK_EQ(parsed.configs[1].config.l2.geometry().num_sets, 1024ULL);

    // Defaults-only file; [defaults] section and UTF-8 BOM support.
    const TempFile defaults(".conf",
                            "\xEF\xBB\xBF[defaults]\n"
                            "l1.size = 4KB\n"
                            "l1.block_size = 32B\n"
                            "l2.size = 16KB\n"
                            "l2.block_size = 32B\n");
    const ConfigFile base_only = loadConfigFile(defaults.string());
    CHECK_EQ(base_only.base.l1.capacity_bytes, 4096ULL);
    CHECK_EQ(base_only.base.l2.capacity_bytes, 16384ULL);
    CHECK(base_only.configs.empty());

    // Empty file yields built-in defaults.
    const TempFile empty(".conf", "\n# nothing\n");
    const ConfigFile empty_file = loadConfigFile(empty.string());
    CHECK_EQ(configKey(empty_file.base), configKey(defaultHierarchyConfig()));
    CHECK(empty_file.configs.empty());

    auto invalid_file = [](const std::string& content) {
        const TempFile bad(".conf", content);
        try {
            (void)loadConfigFile(bad.string());
            return false;
        } catch (const std::exception&) {
            return true;
        }
    };
    CHECK(invalid_file("l1.capacity 16KB\n"));
    CHECK(invalid_file("l1.unknown = 4\n"));
    CHECK(invalid_file("l1.capacity = 0\n"));
    CHECK(invalid_file("l1.capacity = 100B\n"));
    CHECK(invalid_file("l1.capacity = 16KB\nl2.block_size = 32B\n"));
    CHECK(invalid_file("[widget]\nfoo = bar\n"));
    CHECK(invalid_file("[config]\nl1.capacity = 8KB\n"));
    CHECK(invalid_file("[config \"same\"]\nl1.capacity = 8KB\n[config \"same\"]\nl1.capacity = 16KB\n"));
    CHECK(invalid_file("[config a]\nl1.associativity = 3\n"));
    CHECK_THROWS(loadConfigFile("/tmp/opencode/cachesim_definitely_missing_config_file.conf"));
}

void testPresets() {
    const HierarchyConfig base = defaultHierarchyConfig();

    const auto assoc = buildPreset(ComparePreset::Associativity, base);
    CHECK_EQ(assoc.size(), 5ULL);
    CHECK_EQ(assoc[0].label, std::string("Direct-mapped"));
    CHECK_EQ(assoc[1].label, std::string("2-way set associative"));
    CHECK_EQ(assoc[2].label, std::string("4-way set associative"));
    CHECK_EQ(assoc[3].label, std::string("8-way set associative"));
    CHECK_EQ(assoc[4].label, std::string("Fully associative"));
    CHECK(assoc[0].config.l1.associativity == AssociativityMode::Direct);
    CHECK_EQ(assoc[0].config.l1.geometry().num_sets, 512ULL);
    CHECK(assoc[1].config.l2.associativity == AssociativityMode::SetAssociative);
    CHECK_EQ(assoc[1].config.l2.geometry().num_sets, 2048ULL);
    CHECK(assoc[4].config.l1.associativity == AssociativityMode::FullyAssociative);
    CHECK_EQ(assoc[4].config.l1.geometry().ways, 512ULL);
    CHECK_EQ(assoc[4].config.l1.geometry().num_sets, 1ULL);
    for (const auto& entry : assoc) {
        CHECK(entry.config.validate().empty());
        CHECK_EQ(entry.category, std::string("Associativity"));
    }

    const auto replacement = buildPreset(ComparePreset::Replacement, base);
    CHECK_EQ(replacement.size(), 4ULL);
    CHECK(replacement[0].config.l1.replacement == ReplacementPolicy::Lru);
    CHECK(replacement[0].config.l2.replacement == ReplacementPolicy::Lru);
    CHECK(replacement[1].config.l1.replacement == ReplacementPolicy::Lru);
    CHECK(replacement[1].config.l2.replacement == ReplacementPolicy::Fifo);
    CHECK(replacement[2].config.l1.replacement == ReplacementPolicy::Fifo);
    CHECK(replacement[2].config.l2.replacement == ReplacementPolicy::Lru);
    CHECK(replacement[3].config.l1.replacement == ReplacementPolicy::Fifo);
    CHECK(replacement[3].config.l2.replacement == ReplacementPolicy::Fifo);
    CHECK_EQ(replacement[0].label, std::string("L1 LRU / L2 LRU"));
    CHECK_EQ(replacement[3].label, std::string("L1 FIFO / L2 FIFO"));

    const auto blocks = buildPreset(ComparePreset::BlockSize, base);
    CHECK_EQ(blocks.size(), 5ULL);
    const std::vector<std::uint64_t> expected_blocks = {16, 32, 64, 128, 256};
    for (std::size_t i = 0; i < blocks.size(); ++i) {
        CHECK_EQ(blocks[i].config.l1.block_size, expected_blocks[i]);
        CHECK_EQ(blocks[i].config.l2.block_size, expected_blocks[i]);
        CHECK(blocks[i].config.validate().empty());
    }
    CHECK_EQ(blocks[2].label, std::string("64 B blocks"));
    CHECK_EQ(blocks[2].category, std::string("Block size"));

    const auto l1sizes = buildPreset(ComparePreset::L1Size, base);
    CHECK_EQ(l1sizes.size(), 6ULL);
    CHECK_EQ(l1sizes.front().config.l1.capacity_bytes, 4096ULL);
    CHECK_EQ(l1sizes.back().config.l1.capacity_bytes, 131072ULL);

    const auto l2sizes = buildPreset(ComparePreset::L2Size, base);
    CHECK_EQ(l2sizes.size(), 6ULL);
    CHECK_EQ(l2sizes.front().config.l2.capacity_bytes, 65536ULL);
    CHECK_EQ(l2sizes.back().config.l2.capacity_bytes, 2ULL * 1024 * 1024);

    const auto all = buildPreset(ComparePreset::All, base);
    CHECK_EQ(all.size(), 22ULL);
    std::vector<std::string> keys;
    for (const auto& entry : all) {
        CHECK(entry.config.validate().empty());
        CHECK(!entry.label.empty());
        CHECK(!entry.category.empty());
        keys.push_back(configKey(entry.config));
    }
    std::sort(keys.begin(), keys.end());
    CHECK(std::adjacent_find(keys.begin(), keys.end()) == keys.end());

    // L1 size preset respects L2 capacity; base fully associative keeps its mode.
    HierarchyConfig small_l2 = base;
    small_l2.l2.capacity_bytes = 64 * 1024;
    small_l2.l1.associativity = AssociativityMode::FullyAssociative;
    const auto limited_l1 = buildPreset(ComparePreset::L1Size, small_l2);
    CHECK_EQ(limited_l1.size(), 5ULL);  // 4, 8, 16, 32, 64 KiB (128 KiB > L2)
    for (const auto& entry : limited_l1) {
        CHECK(entry.config.l1.capacity_bytes <= small_l2.l2.capacity_bytes);
        CHECK(entry.config.l1.associativity == AssociativityMode::FullyAssociative);
        CHECK_EQ(entry.config.l1.resolvedWays(), entry.config.l1.capacity_bytes / 64);
    }

    // L2 size preset skips sizes below the L1 capacity.
    HierarchyConfig large_l1 = base;
    large_l1.l1.capacity_bytes = 128 * 1024;
    const auto limited_l2 = buildPreset(ComparePreset::L2Size, large_l1);
    CHECK_EQ(limited_l2.size(), 5ULL);  // 64 KiB skipped
    for (const auto& entry : limited_l2) {
        CHECK(entry.config.l2.capacity_bytes >= large_l1.l1.capacity_bytes);
    }

    // Invalid block/associativity combinations are skipped instead of failing.
    HierarchyConfig odd = base;
    odd.l1.capacity_bytes = 3 * 1024;
    odd.l2.capacity_bytes = 64 * 1024;
    odd.l1.block_size = 64;
    odd.l2.block_size = 64;
    const auto odd_blocks = buildPreset(ComparePreset::BlockSize, odd);
    // 3 KiB is divisible by 16, 32, 64, 128 and 256, but 12 lines at 256 B
    // is not divisible by 8 ways, so 256 B blocks are skipped.
    CHECK_EQ(odd_blocks.size(), 4ULL);
    for (const auto& entry : odd_blocks) {
        CHECK(entry.config.l1.block_size != 256);
    }

    // A hierarchy whose L1 exceeds every L2 candidate yields an error.
    HierarchyConfig huge_l1 = base;
    huge_l1.l1.capacity_bytes = 4ULL * 1024 * 1024;
    huge_l1.l2.capacity_bytes = 8ULL * 1024 * 1024;
    CHECK_THROWS(buildPreset(ComparePreset::L2Size, huge_l1));

    CHECK(parseComparePreset("assoc") == ComparePreset::Associativity);
    CHECK(parseComparePreset("policy") == ComparePreset::Replacement);
    CHECK(parseComparePreset("blocksize") == ComparePreset::BlockSize);
    CHECK(parseComparePreset("l1") == ComparePreset::L1Size);
    CHECK(parseComparePreset("l2-size") == ComparePreset::L2Size);
    CHECK(parseComparePreset("EVERYTHING") == ComparePreset::All);
    CHECK_THROWS(parseComparePreset("nonsense"));
    CHECK_EQ(std::string(toString(ComparePreset::BlockSize)), std::string("block-size"));
    CHECK(!presetDescription(ComparePreset::All).empty());
}

void testReportsTextFormats() {
    std::istringstream trace_input("R 0x0\nR 0x0\nR 0x40\nR 0x0\nW 0x40 8\nR 0x80\n");
    const Trace trace = parseTrace(trace_input);
    WorkloadInfo info;
    info.kind = "trace";
    info.detail = "inline test trace (6 ops, 5 reads, 1 writes)";
    info.operations = trace.ops.size();
    info.reads = trace.reads;
    info.writes = trace.writes;

    HierarchyConfig small = makeHierarchy(makeCache(64, 64, AssociativityMode::Direct, 1),
                                          makeCache(64, 64, AssociativityMode::Direct, 1));
    HierarchyConfig larger = makeHierarchy(makeCache(128, 64, AssociativityMode::Direct, 1),
                                           makeCache(256, 64, AssociativityMode::FullyAssociative, 0));
    HierarchyConfig tie_a = larger;
    HierarchyConfig tie_b = larger;

    const RunResult small_result = simulateConfiguration("Small", "Custom", small, trace, info);
    const RunResult larger_result = simulateConfiguration("Larger", "Custom", larger, trace, info);
    CHECK_EQ(small_result.stats.l1.accesses, 6ULL);
    CHECK_EQ(small_result.stats.l1.hits, 1ULL);
    CHECK_EQ(small_result.stats.l1.misses, 5ULL);
    CHECK_EQ(larger_result.stats.l1.hits, 3ULL);
    CHECK_EQ(larger_result.stats.l1.misses, 3ULL);
    CHECK(small_result.metrics.amat_cycles > larger_result.metrics.amat_cycles);

    const std::vector<LabeledConfig> candidates = {
        {"Small", "Custom", small},
        {"Larger", "Custom", larger},
        {"Alpha", "Tie", tie_a},
        {"Zeta", "Tie", tie_b},
    };
    const CompareResult comparison = compareConfigurations(candidates, trace, info);
    CHECK_EQ(comparison.entries.size(), 4ULL);
    // Alpha and Zeta use the same configuration as Larger, so all three tie
    // on AMAT and memory traffic; the tie is broken by configuration name.
    CHECK_EQ(comparison.entries[0].name, std::string("Alpha"));
    CHECK_EQ(comparison.entries[1].name, std::string("Larger"));
    CHECK_EQ(comparison.entries[2].name, std::string("Zeta"));
    CHECK_EQ(comparison.entries[3].name, std::string("Small"));
    for (std::size_t i = 1; i < comparison.entries.size(); ++i) {
        CHECK(comparison.entries[i - 1].metrics.amat_cycles <=
              comparison.entries[i].metrics.amat_cycles + 1e-12);
    }
    CHECK_EQ(comparison.workload.kind, std::string("trace"));
    CHECK_THROWS(compareConfigurations({}, trace, info));

    // Console single.
    const std::string single_console = renderSingleReport(larger_result, ReportFormat::Console);
    CHECK(single_console.find("Cache Hierarchy Simulation Report") != std::string::npos);
    CHECK(single_console.find("L1 hit rate") != std::string::npos);
    CHECK(single_console.find("L1 miss rate") != std::string::npos);
    CHECK(single_console.find("L2 hit rate (local)") != std::string::npos);
    CHECK(single_console.find("AMAT") != std::string::npos);
    CHECK(single_console.find("50.00%") != std::string::npos);  // 3/6 L1 hits

    // Console comparison.
    const std::string compare_console = renderComparisonReport(comparison, ReportFormat::Console, false);
    CHECK(compare_console.find("Cache Configuration Comparison") != std::string::npos);
    CHECK(compare_console.find("Best AMAT   Alpha") != std::string::npos);
    CHECK(compare_console.find("Category") == std::string::npos);
    const std::string compare_console_cat =
        renderComparisonReport(comparison, ReportFormat::Console, true);
    CHECK(compare_console_cat.find("Category") != std::string::npos);
    CHECK(compare_console_cat.find("Tie") != std::string::npos);

    // Markdown single and comparison.
    const std::string single_md = renderSingleReport(larger_result, ReportFormat::Markdown);
    CHECK(single_md.find("# Cache Simulation Report") != std::string::npos);
    CHECK(single_md.find("| Level |") != std::string::npos);
    CHECK(single_md.find("## Results") != std::string::npos);
    const std::string compare_md = renderComparisonReport(comparison, ReportFormat::Markdown, true);
    CHECK(compare_md.find("# Cache Configuration Comparison") != std::string::npos);
    CHECK(compare_md.find("| Rank | Configuration | Category |") != std::string::npos);
    CHECK(compare_md.find("| 1 | Alpha | Tie |") != std::string::npos);

    // Markdown escaping in names, categories, and workload details.
    const std::vector<LabeledConfig> odd_configs = {
        {"A | pipe", "Cat | X", larger},
        {"B\nnewline", "Other", small},
    };
    WorkloadInfo odd_info = info;
    odd_info.detail = "line1\nline2 | pipe";
    const CompareResult odd_comparison = compareConfigurations(odd_configs, trace, odd_info);
    const std::string odd_md =
        renderComparisonReport(odd_comparison, ReportFormat::Markdown, true);
    CHECK(odd_md.find("A \\| pipe") != std::string::npos);
    CHECK(odd_md.find("Cat \\| X") != std::string::npos);
    CHECK(odd_md.find("B newline") != std::string::npos);
    CHECK(odd_md.find("line1 line2 \\| pipe") != std::string::npos);

    // Console single report includes the configuration name.
    const RunResult escaped =
        simulateConfiguration("Name \"X\" <tag>", "Cat, \"quoted\"", larger, trace, info);
    const std::string named_console = renderSingleConsole(escaped);
    CHECK(named_console.find("Configuration: Name \"X\" <tag>") != std::string::npos);

    // Format parsing.
    CHECK(parseReportFormat("console") == ReportFormat::Console);
    CHECK(parseReportFormat("TEXT") == ReportFormat::Console);
    CHECK(parseReportFormat("md") == ReportFormat::Markdown);
    CHECK(parseReportFormat("Markdown") == ReportFormat::Markdown);
    CHECK_THROWS(parseReportFormat("json"));
    CHECK_THROWS(parseReportFormat("csv"));
    CHECK_THROWS(parseReportFormat("html"));
    CHECK_THROWS(parseReportFormat("htm"));
    CHECK_THROWS(parseReportFormat("pdf"));
    CHECK_EQ(std::string(reportExtension(ReportFormat::Markdown)), std::string("md"));
    CHECK_EQ(std::string(reportExtension(ReportFormat::Console)), std::string("txt"));
    CHECK_EQ(std::string(toString(ReportFormat::Console)), std::string("console"));
    CHECK_EQ(std::string(toString(ReportFormat::Markdown)), std::string("markdown"));
}

void testEmptyReports() {
    // Empty trace: L2 has no demand accesses, so local rates display n/a.
    const Trace empty_trace;
    WorkloadInfo info;
    info.kind = "trace";
    info.detail = "empty trace";
    const RunResult empty =
        simulateConfiguration("Empty", "", defaultHierarchyConfig(), empty_trace, info);
    const std::string console = renderSingleReport(empty, ReportFormat::Console);
    CHECK(console.find("n/a") != std::string::npos);
    CHECK(console.find("AMAT                    0.00 cycles") != std::string::npos);
    const std::string markup = renderSingleReport(empty, ReportFormat::Markdown);
    CHECK(markup.find("n/a") != std::string::npos);
    CHECK(markup.find("| AMAT | 0.00 cycles |") != std::string::npos);

    // Empty trace in a comparison still ranks deterministic ties by name.
    const std::vector<LabeledConfig> configs = {
        {"Zeta", "Custom", defaultHierarchyConfig()},
        {"Alpha", "Custom", defaultHierarchyConfig()},
    };
    const CompareResult comparison = compareConfigurations(configs, empty_trace, info);
    CHECK_EQ(comparison.entries.size(), 2ULL);
    CHECK_EQ(comparison.entries[0].name, std::string("Alpha"));
    const std::string compare_console =
        renderComparisonReport(comparison, ReportFormat::Console, false);
    CHECK(compare_console.find("Best AMAT   Alpha - 0.00 cycles") != std::string::npos);
    const std::string compare_md =
        renderComparisonReport(comparison, ReportFormat::Markdown, false);
    CHECK(compare_md.find("| 1 | Alpha | 0.00% |") != std::string::npos);
}

void testCompareOrdering() {
    // Tie-break checks through compareConfigurations.
    Trace trace;
    trace.ops = {{0, 1, OpType::Read}, {0, 1, OpType::Read}};
    trace.reads = 2;
    WorkloadInfo info;
    info.kind = "inline";
    info.operations = 2;
    info.reads = 2;

    const HierarchyConfig base = defaultHierarchyConfig();
    const std::vector<LabeledConfig> configs = {
        {"zeta", "", base},
        {"alpha", "", base},
        {"beta", "", base},
    };
    const CompareResult result = compareConfigurations(configs, trace, info);
    CHECK_EQ(result.entries[0].name, std::string("alpha"));
    CHECK_EQ(result.entries[1].name, std::string("beta"));
    CHECK_EQ(result.entries[2].name, std::string("zeta"));
    CHECK_EQ(runsFrom(result).size(), 3ULL);
}

void runTest(const char* name, const std::function<void()>& fn) {
    const int before = g_failures;
    try {
        fn();
    } catch (const std::exception& e) {
        reportFailure(__FILE__, __LINE__, std::string("unexpected exception: ") + e.what());
    }
    std::cout << (g_failures == before ? "[ PASS ] " : "[ FAIL ] ") << name << "\n";
}

}  // namespace

int main() {
    runTest("cache geometry and validation", testCacheGeometryAndValidation);
    runTest("direct-mapped cache", testCacheDirectMapped);
    runTest("LRU vs FIFO and set associativity", testCacheLruVsFifo);
    runTest("dirty lines and write policy flags", testCacheDirtyAndWritePolicyFlags);
    runTest("cache hit and miss rates", testCacheHitMissRates);
    runTest("hierarchy write-back protocol", testHierarchyWritebackProtocol);
    runTest("hierarchy write-through", testHierarchyWriteThrough);
    runTest("hierarchy no-write-allocate", testHierarchyNoWriteAllocate);
    runTest("hierarchy writeback absorption", testHierarchyWritebackAbsorption);
    runTest("hierarchy split accesses and errors", testHierarchySplitAndErrors);
    runTest("metrics and AMAT", testMetrics);
    runTest("trace parser", testTraceParser);
    runTest("workload generation", testWorkloadGeneration);
    runTest("configuration parsing", testConfigParsing);
    runTest("configuration files", testConfigFile);
    runTest("comparison presets", testPresets);
    runTest("text report formats", testReportsTextFormats);
    runTest("empty trace reports", testEmptyReports);
    runTest("comparison ordering", testCompareOrdering);

    std::cout << "\n";
    if (g_failures == 0) {
        std::cout << "All tests passed (" << g_checks << " checks).\n";
        return 0;
    }
    std::cout << g_failures << " check(s) failed out of " << g_checks << ".\n";
    return 1;
}
