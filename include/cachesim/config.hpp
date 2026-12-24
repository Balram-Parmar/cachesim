#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "cachesim/hierarchy.hpp"

namespace cachesim {

// L1: 32 KiB, 64 B blocks, 8-way, LRU, write-back, write-allocate, 1 cycle.
// L2: 256 KiB, 64 B blocks, 8-way, LRU, write-back, write-allocate, 10 cycles.
// Memory latency: 100 cycles.
HierarchyConfig defaultHierarchyConfig();

// Parses a positive byte size with an optional binary unit suffix:
// B, K/KB/KiB, M/MB/MiB, G/GB/GiB (case-insensitive, 1024-based).
std::uint64_t parseByteSize(std::string_view text, const std::string& context = "size");
std::uint64_t parsePositiveU64(std::string_view text, const std::string& context = "number");
std::uint64_t parseUnsignedU64(std::string_view text, const std::string& context = "number");
bool parseBool(std::string_view text, const std::string& context = "boolean");
ReplacementPolicy parseReplacement(std::string_view text, const std::string& context = "replacement policy");
WritePolicy parseWritePolicy(std::string_view text, const std::string& context = "write policy");

// spec: "direct", "full", or a positive way count (1 means direct-mapped).
void setAssociativity(CacheConfig& cache, std::string_view spec, const std::string& context);

// Applies one key/value pair to a hierarchy config. Recognized keys:
//   l1.capacity, l1.block_size, l1.associativity, l1.replacement,
//   l1.write_policy, l1.write_allocate, l1.latency  (and the same with l2.)
//   memory.latency
// Aliases: .size for .capacity, .block for .block_size, .policy for .replacement.
void applyConfigValue(HierarchyConfig& config, std::string_view key, std::string_view value,
                      const std::string& context);

struct NamedConfig {
    std::string name;
    HierarchyConfig config;
};

struct ConfigFile {
    HierarchyConfig base;  // built-in defaults + top-level/[defaults] keys
    std::vector<NamedConfig> configs;  // one entry per [config NAME] section
};

// INI-style configuration file:
//   l1.capacity = 32KB                    # top-level keys are defaults
//   [config "Direct mapped"]              # inherits top-level defaults
//   l1.associativity = direct
//   l2.associativity = direct
// Loads and validates the base and every [config ...] section.
ConfigFile loadConfigFile(const std::string& path);

struct LabeledConfig {
    std::string label;
    std::string category;
    HierarchyConfig config;
};

enum class ComparePreset { Associativity, Replacement, BlockSize, L1Size, L2Size, All };

ComparePreset parseComparePreset(std::string_view text);
std::string_view toString(ComparePreset preset);
std::string_view presetDescription(ComparePreset preset);

// Builds a comparison suite around base. Invalid geometry combinations are
// skipped and duplicate configurations are removed. Throws std::invalid_argument
// if no valid configuration can be produced.
std::vector<LabeledConfig> buildPreset(ComparePreset preset, const HierarchyConfig& base);

// Canonical serialization of the effective hierarchy configuration, used to
// de-duplicate comparison candidates.
std::string configKey(const HierarchyConfig& config);

}  // namespace cachesim
