#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace cachesim {

enum class AssociativityMode { Direct, SetAssociative, FullyAssociative };
enum class ReplacementPolicy { Lru, Fifo };
enum class WritePolicy { WriteBack, WriteThrough };

std::string_view toString(AssociativityMode mode);
std::string_view toString(ReplacementPolicy policy);
std::string_view toString(WritePolicy policy);
std::string_view shortName(ReplacementPolicy policy);
std::string_view shortName(WritePolicy policy);

struct CacheGeometry {
    std::uint64_t capacity_bytes = 0;
    std::uint64_t block_size = 0;
    std::uint64_t ways = 0;
    std::uint64_t num_sets = 0;
    std::uint64_t num_lines = 0;
};

struct CacheConfig {
    std::uint64_t capacity_bytes = 32768;
    std::uint64_t block_size = 64;
    AssociativityMode associativity = AssociativityMode::SetAssociative;
    std::uint64_t ways = 8;  // used only in SetAssociative mode
    ReplacementPolicy replacement = ReplacementPolicy::Lru;
    WritePolicy write_policy = WritePolicy::WriteBack;
    bool write_allocate = true;

    // Number of data ways after resolving direct / full associativity.
    [[nodiscard]] std::uint64_t resolvedWays() const;
    // Builds geometry. Call validate() first; throws std::invalid_argument on invalid configs.
    [[nodiscard]] CacheGeometry geometry() const;
    // Returns an empty string when valid, otherwise a human-readable explanation.
    [[nodiscard]] std::string validate() const;
    // "Direct-mapped", "8-way set associative", or "Fully associative".
    [[nodiscard]] std::string associativityLabel() const;
    // Dense, human-readable geometry, e.g. "32 KiB / 64 B / 8-way / 64 sets".
    [[nodiscard]] std::string geometryLabel() const;

    bool operator==(const CacheConfig&) const = default;
};

struct CacheStats {
    std::uint64_t accesses = 0;
    std::uint64_t reads = 0;
    std::uint64_t writes = 0;
    std::uint64_t hits = 0;
    std::uint64_t misses = 0;
    std::uint64_t read_hits = 0;
    std::uint64_t write_hits = 0;
    std::uint64_t evictions = 0;
    std::uint64_t dirty_evictions = 0;

    [[nodiscard]] double hitRate() const;
    [[nodiscard]] double missRate() const;
};

struct EvictionInfo {
    bool occurred = false;
    std::uint64_t block_address = 0;
    bool dirty = false;
};

struct CacheLine {
    std::uint64_t tag = 0;
    std::uint64_t inserted_at = 0;
    std::uint64_t last_used_at = 0;
    bool valid = false;
    bool dirty = false;
};

// A single cache level. Lookup and install are deliberately separate so the
// hierarchy can decide *when* to allocate (write-allocate vs. write-no-allocate).
class Cache {
public:
    explicit Cache(CacheConfig config);

    // Counts a demand access. On a hit, updates replacement state and (for a
    // write-back cache) marks the line dirty on writes. On a miss, only counts
    // the miss; call install() to allocate the requested block.
    bool lookup(std::uint64_t block_address, bool is_write);

    // Inserts a block that is not currently present. Prefers invalid ways. If
    // all ways are valid, evicts the LRU or FIFO victim. Returns eviction info.
    EvictionInfo install(std::uint64_t block_address, bool dirty);

    // Applies a dirty writeback from the upper cache. Updates LRU recency and
    // marks the line dirty if this cache is write-back; FIFO order is unchanged.
    // Does not touch demand-access statistics. Returns true if the line exists.
    bool applyWriteback(std::uint64_t block_address);

    [[nodiscard]] bool contains(std::uint64_t block_address) const;
    [[nodiscard]] const CacheConfig& config() const noexcept { return config_; }
    [[nodiscard]] const CacheGeometry& geometry() const noexcept { return geometry_; }
    [[nodiscard]] const CacheStats& stats() const noexcept { return stats_; }
    [[nodiscard]] const std::vector<std::vector<CacheLine>>& sets() const noexcept { return sets_; }

private:
    struct Location {
        std::uint64_t set_index = 0;
        std::uint64_t tag = 0;
    };

    [[nodiscard]] Location locate(std::uint64_t block_address) const;
    [[nodiscard]] CacheLine* findLine(std::uint64_t block_address);
    [[nodiscard]] const CacheLine* findLine(std::uint64_t block_address) const;
    [[nodiscard]] std::size_t chooseVictim(const std::vector<CacheLine>& set) const;
    [[nodiscard]] std::uint64_t nextTick() noexcept { return ++tick_; }

    CacheConfig config_;
    CacheGeometry geometry_;
    std::vector<std::vector<CacheLine>> sets_;
    CacheStats stats_;
    std::uint64_t tick_ = 0;
};

}  // namespace cachesim
