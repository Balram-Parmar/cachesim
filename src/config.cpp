#include "cachesim/config.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <limits>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace cachesim {

namespace {

constexpr std::uint64_t kKiB = 1024;
constexpr std::uint64_t kMiB = 1024 * kKiB;

std::string trim(std::string_view text) {
    std::size_t begin = 0;
    while (begin < text.size() && std::isspace(static_cast<unsigned char>(text[begin])) != 0) {
        ++begin;
    }
    std::size_t end = text.size();
    while (end > begin && std::isspace(static_cast<unsigned char>(text[end - 1])) != 0) {
        --end;
    }
    return std::string(text.substr(begin, end - begin));
}

std::string lower(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (char c : text) {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    return out;
}

std::uint64_t parseDigits(std::string_view raw, const std::string& context, bool allow_zero) {
    const std::string text = trim(raw);
    if (text.empty()) {
        throw std::invalid_argument(context + ": expected a non-negative integer");
    }
    std::uint64_t value = 0;
    for (char c : text) {
        if (c < '0' || c > '9') {
            throw std::invalid_argument(context + ": invalid integer '" + text + "'");
        }
        const std::uint64_t digit = static_cast<std::uint64_t>(c - '0');
        if (value > (std::numeric_limits<std::uint64_t>::max() - digit) / 10) {
            throw std::invalid_argument(context + ": integer '" + text + "' is too large");
        }
        value = value * 10 + digit;
    }
    if (!allow_zero && value == 0) {
        throw std::invalid_argument(context + ": value must be greater than zero");
    }
    return value;
}

std::string formatBytes(std::uint64_t bytes) {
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

void configFail(const std::string& context, const std::string& message) {
    throw std::invalid_argument(context + ": " + message);
}

void applyCacheValue(CacheConfig& cache, const std::string& level, const std::string& field,
                     const std::string& value, const std::string& context) {
    const std::string where = context + " (" + level + "." + field + ")";
    if (field == "capacity" || field == "size") {
        cache.capacity_bytes = parseByteSize(value, where);
    } else if (field == "block_size" || field == "block") {
        cache.block_size = parseByteSize(value, where);
    } else if (field == "associativity" || field == "assoc") {
        setAssociativity(cache, value, where);
    } else if (field == "replacement" || field == "policy") {
        cache.replacement = parseReplacement(value, where);
    } else if (field == "write_policy") {
        cache.write_policy = parseWritePolicy(value, where);
    } else if (field == "write_allocate") {
        cache.write_allocate = parseBool(value, where);
    } else {
        configFail(context, "unknown configuration key '" + level + "." + field + "'");
    }
}

struct RawSection {
    std::string name;
    std::map<std::string, std::string> values;
};

std::string unquote(std::string text) {
    text = trim(text);
    if (text.size() >= 2 && ((text.front() == '"' && text.back() == '"') ||
                             (text.front() == '\'' && text.back() == '\''))) {
        return text.substr(1, text.size() - 2);
    }
    return text;
}

}  // namespace

HierarchyConfig defaultHierarchyConfig() {
    HierarchyConfig config;
    config.l1.capacity_bytes = 32 * kKiB;
    config.l1.block_size = 64;
    config.l1.associativity = AssociativityMode::SetAssociative;
    config.l1.ways = 8;
    config.l1.replacement = ReplacementPolicy::Lru;
    config.l1.write_policy = WritePolicy::WriteBack;
    config.l1.write_allocate = true;

    config.l2.capacity_bytes = 256 * kKiB;
    config.l2.block_size = 64;
    config.l2.associativity = AssociativityMode::SetAssociative;
    config.l2.ways = 8;
    config.l2.replacement = ReplacementPolicy::Lru;
    config.l2.write_policy = WritePolicy::WriteBack;
    config.l2.write_allocate = true;

    config.l1_latency = 1;
    config.l2_latency = 10;
    config.memory_latency = 100;
    return config;
}

std::uint64_t parsePositiveU64(std::string_view text, const std::string& context) {
    return parseDigits(text, context, false);
}

std::uint64_t parseUnsignedU64(std::string_view text, const std::string& context) {
    return parseDigits(text, context, true);
}

std::uint64_t parseByteSize(std::string_view raw, const std::string& context) {
    const std::string text = lower(trim(raw));
    if (text.empty()) {
        throw std::invalid_argument(context + ": empty byte size");
    }

    std::size_t split = 0;
    while (split < text.size() && std::isdigit(static_cast<unsigned char>(text[split])) != 0) {
        ++split;
    }
    if (split == 0) {
        throw std::invalid_argument(context + ": byte size must start with digits ('" + text + "')");
    }
    const std::uint64_t number = parseDigits(text.substr(0, split), context, false);
    const std::string unit = trim(text.substr(split));

    std::uint64_t multiplier = 0;
    if (unit.empty() || unit == "b" || unit == "byte" || unit == "bytes") {
        multiplier = 1;
    } else if (unit == "k" || unit == "kb" || unit == "kib") {
        multiplier = kKiB;
    } else if (unit == "m" || unit == "mb" || unit == "mib") {
        multiplier = kMiB;
    } else if (unit == "g" || unit == "gb" || unit == "gib") {
        multiplier = kMiB * kKiB;
    } else {
        throw std::invalid_argument(context + ": unknown size unit '" + unit +
                                    "' (use B, KB/KiB, MB/MiB, or GB/GiB)");
    }
    if (number > std::numeric_limits<std::uint64_t>::max() / multiplier) {
        throw std::invalid_argument(context + ": byte size '" + text + "' is too large");
    }
    return number * multiplier;
}

bool parseBool(std::string_view raw, const std::string& context) {
    const std::string text = lower(trim(raw));
    if (text == "true" || text == "yes" || text == "on" || text == "1") {
        return true;
    }
    if (text == "false" || text == "no" || text == "off" || text == "0") {
        return false;
    }
    throw std::invalid_argument(context + ": invalid boolean '" + std::string(raw) +
                                "' (use true/false)");
}

ReplacementPolicy parseReplacement(std::string_view raw, const std::string& context) {
    const std::string text = lower(trim(raw));
    if (text == "lru" || text == "least-recently-used" || text == "least_recently_used") {
        return ReplacementPolicy::Lru;
    }
    if (text == "fifo" || text == "first-in-first-out" || text == "first_in_first_out") {
        return ReplacementPolicy::Fifo;
    }
    throw std::invalid_argument(context + ": unknown replacement policy '" + std::string(raw) +
                                "' (use LRU or FIFO)");
}

WritePolicy parseWritePolicy(std::string_view raw, const std::string& context) {
    const std::string text = lower(trim(raw));
    if (text == "write-back" || text == "writeback" || text == "write_back" || text == "wb") {
        return WritePolicy::WriteBack;
    }
    if (text == "write-through" || text == "writethrough" || text == "write_through" ||
        text == "wt") {
        return WritePolicy::WriteThrough;
    }
    throw std::invalid_argument(context + ": unknown write policy '" + std::string(raw) +
                                "' (use write-back or write-through)");
}

void setAssociativity(CacheConfig& cache, std::string_view raw, const std::string& context) {
    const std::string text = lower(trim(raw));
    if (text == "direct" || text == "direct-mapped" || text == "direct_mapped" || text == "dm") {
        cache.associativity = AssociativityMode::Direct;
        return;
    }
    if (text == "full" || text == "fully" || text == "fully-associative" ||
        text == "fully_associative" || text == "fa") {
        cache.associativity = AssociativityMode::FullyAssociative;
        return;
    }
    const std::uint64_t ways = parsePositiveU64(text, context + ": associativity");
    if (ways == 1) {
        cache.associativity = AssociativityMode::Direct;
        return;
    }
    cache.associativity = AssociativityMode::SetAssociative;
    cache.ways = ways;
}

void applyConfigValue(HierarchyConfig& config, std::string_view raw_key, std::string_view raw_value,
                      const std::string& context) {
    const std::string key = lower(trim(raw_key));
    const std::string value = trim(raw_value);
    if (key.empty()) {
        configFail(context, "empty configuration key");
    }
    if (value.empty()) {
        configFail(context, "missing value for '" + key + "'");
    }

    const std::size_t dot = key.find('.');
    if (dot == std::string::npos) {
        configFail(context, "unknown configuration key '" + key + "' (expected l1.*, l2.*, or memory.latency)");
    }
    const std::string scope = key.substr(0, dot);
    const std::string field = key.substr(dot + 1);

    if (scope == "l1") {
        if (field == "latency" || field == "hit_latency") {
            config.l1_latency = parsePositiveU64(value, context + " (l1.latency)");
        } else {
            applyCacheValue(config.l1, "l1", field, value, context);
        }
    } else if (scope == "l2") {
        if (field == "latency" || field == "hit_latency") {
            config.l2_latency = parsePositiveU64(value, context + " (l2.latency)");
        } else {
            applyCacheValue(config.l2, "l2", field, value, context);
        }
    } else if (scope == "memory") {
        if (field == "latency" || field == "hit_latency") {
            config.memory_latency = parsePositiveU64(value, context + " (memory.latency)");
        } else {
            configFail(context, "unknown configuration key '" + key + "'");
        }
    } else {
        configFail(context, "unknown configuration key '" + key + "'");
    }
}

ConfigFile loadConfigFile(const std::string& path) {
    std::ifstream input(path);
    if (!input) {
        throw std::runtime_error("cannot open configuration file '" + path + "'");
    }

    std::map<std::string, std::string> defaults;
    std::vector<RawSection> sections;
    bool in_section = false;
    int current_section = -1;  // -1 means top-level / defaults

    std::string raw_line;
    std::size_t line_number = 0;
    while (std::getline(input, raw_line)) {
        ++line_number;
        if (line_number == 1 && raw_line.size() >= 3 &&
            static_cast<unsigned char>(raw_line[0]) == 0xEF &&
            static_cast<unsigned char>(raw_line[1]) == 0xBB &&
            static_cast<unsigned char>(raw_line[2]) == 0xBF) {
            raw_line.erase(0, 3);
        }
        const std::string context = path + ":" + std::to_string(line_number);
        std::string line = raw_line;
        const std::size_t hash = line.find('#');
        if (hash != std::string::npos) {
            line.erase(hash);
        }
        line = trim(line);
        if (line.empty() || line[0] == ';') {
            continue;
        }

        if (line.front() == '[') {
            if (line.back() != ']') {
                throw std::invalid_argument(context + ": unterminated section header");
            }
            const std::string inner = trim(line.substr(1, line.size() - 2));
            const std::string inner_lower = lower(inner);
            if (inner_lower == "defaults" || inner_lower == "default") {
                in_section = false;
                current_section = -1;
            } else if (inner_lower == "config" || inner_lower.rfind("config ", 0) == 0 ||
                       inner_lower.rfind("config\t", 0) == 0) {
                const std::string name = unquote(inner.size() > 6 ? inner.substr(6) : "");
                if (name.empty()) {
                    throw std::invalid_argument(context + ": [config ...] needs a name");
                }
                for (const auto& existing : sections) {
                    if (existing.name == name) {
                        throw std::invalid_argument(context + ": duplicate config name '" + name + "'");
                    }
                }
                sections.push_back(RawSection{name, {}});
                in_section = true;
                current_section = static_cast<int>(sections.size()) - 1;
            } else {
                throw std::invalid_argument(context +
                                            ": unknown section '" + inner +
                                            "' (expected [defaults] or [config NAME])");
            }
            continue;
        }

        const std::size_t eq = line.find('=');
        if (eq == std::string::npos) {
            throw std::invalid_argument(context + ": expected 'key = value'");
        }
        const std::string key = lower(trim(line.substr(0, eq)));
        const std::string value = trim(line.substr(eq + 1));
        if (key.empty() || value.empty()) {
            throw std::invalid_argument(context + ": expected 'key = value'");
        }
        if (!in_section) {
            defaults[key] = value;
        } else {
            sections[static_cast<std::size_t>(current_section)].values[key] = value;
        }
    }
    if (input.bad()) {
        throw std::runtime_error("failed while reading configuration file '" + path + "'");
    }

    ConfigFile file;
    file.base = defaultHierarchyConfig();
    for (const auto& [key, value] : defaults) {
        applyConfigValue(file.base, key, value, path);
    }
    if (const std::string error = file.base.validate(); !error.empty()) {
        configFail(path, error);
    }
    for (const RawSection& section : sections) {
        HierarchyConfig config = file.base;
        const std::string context = path + " [config " + section.name + "]";
        for (const auto& [key, value] : section.values) {
            applyConfigValue(config, key, value, context);
        }
        if (const std::string error = config.validate(); !error.empty()) {
            configFail(context, error);
        }
        file.configs.push_back(NamedConfig{section.name, config});
    }
    return file;
}

ComparePreset parseComparePreset(std::string_view raw) {
    const std::string text = lower(trim(raw));
    if (text == "associativity" || text == "assoc") return ComparePreset::Associativity;
    if (text == "replacement" || text == "policy" || text == "policies") return ComparePreset::Replacement;
    if (text == "block-size" || text == "block" || text == "blocksize" || text == "block_size")
        return ComparePreset::BlockSize;
    if (text == "l1-size" || text == "l1" || text == "l1_size") return ComparePreset::L1Size;
    if (text == "l2-size" || text == "l2" || text == "l2_size") return ComparePreset::L2Size;
    if (text == "all" || text == "everything") return ComparePreset::All;
    throw std::invalid_argument("unknown preset '" + std::string(raw) +
                                "' (expected associativity, replacement, block-size, l1-size, l2-size, or all)");
}

std::string_view toString(ComparePreset preset) {
    switch (preset) {
        case ComparePreset::Associativity: return "associativity";
        case ComparePreset::Replacement: return "replacement";
        case ComparePreset::BlockSize: return "block-size";
        case ComparePreset::L1Size: return "l1-size";
        case ComparePreset::L2Size: return "l2-size";
        case ComparePreset::All: return "all";
    }
    return "unknown";
}

std::string_view presetDescription(ComparePreset preset) {
    switch (preset) {
        case ComparePreset::Associativity:
            return "Direct-mapped, 2/4/8-way set associative, and fully associative L1+L2";
        case ComparePreset::Replacement:
            return "All four L1/L2 combinations of LRU and FIFO";
        case ComparePreset::BlockSize:
            return "16, 32, 64, 128, and 256 byte blocks for L1+L2";
        case ComparePreset::L1Size:
            return "L1 capacities from 4 KiB to 128 KiB (up to L2 size)";
        case ComparePreset::L2Size:
            return "L2 capacities from 64 KiB to 2 MiB (at least L1 size)";
        case ComparePreset::All:
            return "Union of the associativity, replacement, block-size, L1-size, and L2-size suites";
    }
    return "";
}

std::string configKey(const HierarchyConfig& config) {
    const CacheGeometry g1 = config.l1.geometry();
    const CacheGeometry g2 = config.l2.geometry();
    std::ostringstream out;
    const auto appendCache = [&out](const CacheGeometry& g, const CacheConfig& c) {
        out << g.capacity_bytes << '/' << g.block_size << '/' << g.ways << '/' << g.num_sets
            << '/' << static_cast<int>(c.replacement) << '/'
            << static_cast<int>(c.write_policy) << '/' << (c.write_allocate ? 1 : 0);
    };
    appendCache(g1, config.l1);
    out << '|';
    appendCache(g2, config.l2);
    out << '|' << config.l1_latency << '/' << config.l2_latency << '/' << config.memory_latency;
    return out.str();
}

std::vector<LabeledConfig> buildPreset(ComparePreset preset, const HierarchyConfig& base) {
    const std::string base_error = base.validate();
    if (!base_error.empty()) {
        throw std::invalid_argument("invalid base configuration: " + base_error);
    }

    std::set<std::string> seen_keys;
    std::vector<LabeledConfig> result;

    const auto tryAdd = [&](const std::string& category, const std::string& label,
                            const HierarchyConfig& config) -> bool {
        if (!config.validate().empty()) {
            return false;
        }
        const std::string key = configKey(config);
        if (!seen_keys.insert(key).second) {
            return false;
        }
        result.push_back(LabeledConfig{label, category, config});
        return true;
    };

    const auto addAssociativity = [&]() {
        const std::vector<std::pair<std::string, std::pair<AssociativityMode, std::uint64_t>>> modes = {
            {"Direct-mapped", {AssociativityMode::Direct, 1}},
            {"2-way set associative", {AssociativityMode::SetAssociative, 2}},
            {"4-way set associative", {AssociativityMode::SetAssociative, 4}},
            {"8-way set associative", {AssociativityMode::SetAssociative, 8}},
            {"Fully associative", {AssociativityMode::FullyAssociative, 0}},
        };
        for (const auto& [label, mode] : modes) {
            HierarchyConfig config = base;
            config.l1.associativity = mode.first;
            config.l1.ways = mode.second;
            config.l2.associativity = mode.first;
            config.l2.ways = mode.second;
            tryAdd("Associativity", label, config);
        }
    };

    const auto addReplacement = [&]() {
        const std::pair<const char*, ReplacementPolicy> policies[] = {
            {"LRU", ReplacementPolicy::Lru},
            {"FIFO", ReplacementPolicy::Fifo},
        };
        for (const auto& [name1, p1] : policies) {
            for (const auto& [name2, p2] : policies) {
                HierarchyConfig config = base;
                config.l1.replacement = p1;
                config.l2.replacement = p2;
                tryAdd("Replacement", std::string("L1 ") + name1 + " / L2 " + name2, config);
            }
        }
    };

    const auto addBlockSizes = [&]() {
        for (const std::uint64_t block_size : {16ULL, 32ULL, 64ULL, 128ULL, 256ULL}) {
            HierarchyConfig config = base;
            config.l1.block_size = block_size;
            config.l2.block_size = block_size;
            tryAdd("Block size", std::to_string(block_size) + " B blocks", config);
        }
    };

    const auto addL1Sizes = [&]() {
        for (const std::uint64_t kib : {4ULL, 8ULL, 16ULL, 32ULL, 64ULL, 128ULL}) {
            const std::uint64_t capacity = kib * kKiB;
            if (capacity > base.l2.capacity_bytes) {
                continue;
            }
            HierarchyConfig config = base;
            config.l1.capacity_bytes = capacity;
            tryAdd("L1 size", formatBytes(capacity) + " L1", config);
        }
    };

    const auto addL2Sizes = [&]() {
        for (const std::uint64_t kib : {64ULL, 128ULL, 256ULL, 512ULL, 1024ULL, 2048ULL}) {
            const std::uint64_t capacity = kib * kKiB;
            if (capacity < base.l1.capacity_bytes) {
                continue;
            }
            HierarchyConfig config = base;
            config.l2.capacity_bytes = capacity;
            tryAdd("L2 size", formatBytes(capacity) + " L2", config);
        }
    };

    switch (preset) {
        case ComparePreset::Associativity: addAssociativity(); break;
        case ComparePreset::Replacement: addReplacement(); break;
        case ComparePreset::BlockSize: addBlockSizes(); break;
        case ComparePreset::L1Size: addL1Sizes(); break;
        case ComparePreset::L2Size: addL2Sizes(); break;
        case ComparePreset::All:
            addAssociativity();
            addReplacement();
            addBlockSizes();
            addL1Sizes();
            addL2Sizes();
            break;
    }

    if (result.empty()) {
        throw std::invalid_argument("preset '" + std::string(toString(preset)) +
                                    "' produced no valid configurations for the base hierarchy; "
                                    "adjust L1/L2 capacity, block size, or associativity");
    }
    return result;
}

}  // namespace cachesim
