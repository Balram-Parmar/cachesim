#include "cachesim/cache.hpp"

#include <algorithm>
#include <limits>
#include <sstream>
#include <stdexcept>

namespace cachesim {

namespace {

std::string humanBytes(std::uint64_t bytes) {
    constexpr std::uint64_t kibi = 1024;
    constexpr std::uint64_t mebi = kibi * 1024;
    constexpr std::uint64_t gibi = mebi * 1024;
    std::ostringstream out;
    if (bytes >= gibi && bytes % gibi == 0) {
        out << (bytes / gibi) << " GiB";
    } else if (bytes >= mebi && bytes % mebi == 0) {
        out << (bytes / mebi) << " MiB";
    } else if (bytes >= kibi && bytes % kibi == 0) {
        out << (bytes / kibi) << " KiB";
    } else {
        out << bytes << " B";
    }
    return out.str();
}

}  // namespace

std::string_view toString(AssociativityMode mode) {
    switch (mode) {
        case AssociativityMode::Direct: return "direct";
        case AssociativityMode::SetAssociative: return "set-associative";
        case AssociativityMode::FullyAssociative: return "fully-associative";
    }
    return "unknown";
}

std::string_view toString(ReplacementPolicy policy) {
    switch (policy) {
        case ReplacementPolicy::Lru: return "LRU";
        case ReplacementPolicy::Fifo: return "FIFO";
    }
    return "unknown";
}

std::string_view toString(WritePolicy policy) {
    switch (policy) {
        case WritePolicy::WriteBack: return "write-back";
        case WritePolicy::WriteThrough: return "write-through";
    }
    return "unknown";
}

std::string_view shortName(ReplacementPolicy policy) {
    switch (policy) {
        case ReplacementPolicy::Lru: return "LRU";
        case ReplacementPolicy::Fifo: return "FIFO";
    }
    return "?";
}

std::string_view shortName(WritePolicy policy) {
    switch (policy) {
        case WritePolicy::WriteBack: return "WB";
        case WritePolicy::WriteThrough: return "WT";
    }
    return "?";
}

std::uint64_t CacheConfig::resolvedWays() const {
    switch (associativity) {
        case AssociativityMode::Direct: return 1;
        case AssociativityMode::FullyAssociative:
            if (block_size == 0) return 0;
            return capacity_bytes / block_size;
        case AssociativityMode::SetAssociative: return ways;
    }
    return 0;
}

std::string CacheConfig::validate() const {
    std::ostringstream out;
    if (capacity_bytes == 0) {
        return "capacity must be greater than zero";
    }
    if (block_size == 0) {
        return "block size must be greater than zero";
    }
    if (capacity_bytes % block_size != 0) {
        out << "capacity (" << capacity_bytes << " B) must be an exact multiple of block size ("
            << block_size << " B)";
        return out.str();
    }
    const std::uint64_t lines = capacity_bytes / block_size;
    if (associativity == AssociativityMode::SetAssociative) {
        if (ways == 0) {
            return "associativity (number of ways) must be greater than zero";
        }
        if (ways > lines) {
            out << associativityLabel() << " needs " << ways << " ways but only " << lines
                << " lines fit in " << humanBytes(capacity_bytes) << " at "
                << humanBytes(block_size) << " blocks";
            return out.str();
        }
        if (lines % ways != 0) {
            out << lines << " total lines is not divisible by associativity (" << ways
                << " ways); choose an associativity that evenly partitions the cache";
            return out.str();
        }
    }
    return {};
}

CacheGeometry CacheConfig::geometry() const {
    const std::string error = validate();
    if (!error.empty()) {
        throw std::invalid_argument("invalid cache configuration: " + error);
    }
    CacheGeometry g;
    g.capacity_bytes = capacity_bytes;
    g.block_size = block_size;
    g.num_lines = capacity_bytes / block_size;
    g.ways = resolvedWays();
    g.num_sets = g.num_lines / g.ways;
    return g;
}

std::string CacheConfig::associativityLabel() const {
    if (associativity == AssociativityMode::Direct || resolvedWays() == 1) {
        return "Direct-mapped";
    }
    if (associativity == AssociativityMode::FullyAssociative) {
        return "Fully associative";
    }
    return std::to_string(resolvedWays()) + "-way set associative";
}

std::string CacheConfig::geometryLabel() const {
    const CacheGeometry g = geometry();
    std::ostringstream out;
    out << humanBytes(g.capacity_bytes) << " / " << humanBytes(g.block_size) << " / ";
    if (g.ways == 1) {
        out << "direct-mapped";
    } else if (g.num_sets == 1) {
        out << "fully associative";
    } else {
        out << g.ways << "-way";
    }
    out << " / " << g.num_sets << (g.num_sets == 1 ? " set" : " sets");
    return out.str();
}

double CacheStats::hitRate() const {
    return accesses == 0 ? 0.0
                         : static_cast<double>(hits) / static_cast<double>(accesses);
}

double CacheStats::missRate() const {
    return accesses == 0 ? 0.0
                         : static_cast<double>(misses) / static_cast<double>(accesses);
}

Cache::Cache(CacheConfig config) : config_(config), geometry_(config.geometry()) {
    sets_.assign(static_cast<std::size_t>(geometry_.num_sets),
                 std::vector<CacheLine>(static_cast<std::size_t>(geometry_.ways)));
}

Cache::Location Cache::locate(std::uint64_t block_address) const {
    Location loc;
    loc.set_index = block_address % geometry_.num_sets;
    loc.tag = block_address / geometry_.num_sets;
    return loc;
}

CacheLine* Cache::findLine(std::uint64_t block_address) {
    const Location loc = locate(block_address);
    auto& set = sets_[static_cast<std::size_t>(loc.set_index)];
    for (auto& line : set) {
        if (line.valid && line.tag == loc.tag) {
            return &line;
        }
    }
    return nullptr;
}

const CacheLine* Cache::findLine(std::uint64_t block_address) const {
    const Location loc = locate(block_address);
    const auto& set = sets_[static_cast<std::size_t>(loc.set_index)];
    for (const auto& line : set) {
        if (line.valid && line.tag == loc.tag) {
            return &line;
        }
    }
    return nullptr;
}

bool Cache::contains(std::uint64_t block_address) const {
    return findLine(block_address) != nullptr;
}

std::size_t Cache::chooseVictim(const std::vector<CacheLine>& set) const {
    for (std::size_t i = 0; i < set.size(); ++i) {
        if (!set[i].valid) {
            return i;
        }
    }
    std::size_t victim = 0;
    for (std::size_t i = 1; i < set.size(); ++i) {
        const bool i_older = config_.replacement == ReplacementPolicy::Lru
                                 ? set[i].last_used_at < set[victim].last_used_at
                                 : set[i].inserted_at < set[victim].inserted_at;
        if (i_older) {
            victim = i;
        }
    }
    return victim;
}

bool Cache::lookup(std::uint64_t block_address, bool is_write) {
    ++stats_.accesses;
    if (is_write) {
        ++stats_.writes;
    } else {
        ++stats_.reads;
    }

    CacheLine* line = findLine(block_address);
    if (line == nullptr) {
        ++stats_.misses;
        return false;
    }

    ++stats_.hits;
    if (is_write) {
        ++stats_.write_hits;
        if (config_.write_policy == WritePolicy::WriteBack) {
            line->dirty = true;
        }
    } else {
        ++stats_.read_hits;
    }
    if (config_.replacement == ReplacementPolicy::Lru) {
        line->last_used_at = nextTick();
    }
    return true;
}

EvictionInfo Cache::install(std::uint64_t block_address, bool dirty) {
    const Location loc = locate(block_address);
    auto& set = sets_[static_cast<std::size_t>(loc.set_index)];
    const std::size_t victim_index = chooseVictim(set);
    CacheLine& victim = set[victim_index];

    EvictionInfo eviction;
    if (victim.valid) {
        eviction.occurred = true;
        eviction.block_address = victim.tag * geometry_.num_sets + loc.set_index;
        eviction.dirty = victim.dirty;
        ++stats_.evictions;
        if (victim.dirty) {
            ++stats_.dirty_evictions;
        }
    }

    const std::uint64_t now = nextTick();
    victim = CacheLine{};
    victim.valid = true;
    victim.tag = loc.tag;
    victim.dirty = dirty;
    victim.inserted_at = now;
    victim.last_used_at = now;
    return eviction;
}

bool Cache::applyWriteback(std::uint64_t block_address) {
    CacheLine* line = findLine(block_address);
    if (line == nullptr) {
        return false;
    }
    if (config_.replacement == ReplacementPolicy::Lru) {
        line->last_used_at = nextTick();
    }
    if (config_.write_policy == WritePolicy::WriteBack) {
        line->dirty = true;
    }
    return true;
}

}  // namespace cachesim
