#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "cachesim/config.hpp"
#include "cachesim/report.hpp"
#include "cachesim/trace.hpp"
#include "cachesim/workload.hpp"

#ifndef CACHESIM_VERSION
#define CACHESIM_VERSION "1.0.0"
#endif

namespace {

using namespace cachesim;

class UsageError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

struct CliOptions {
    std::string command;
    bool help = false;

    std::optional<std::string> trace;
    std::optional<WorkloadKind> workload;
    bool count_set = false;
    bool seed_set = false;
    bool write_ratio_set = false;
    bool working_set_set = false;
    bool stride_set = false;
    std::uint64_t count = 100000;
    std::uint64_t seed = 42;
    std::uint64_t working_set = 0;
    std::uint64_t stride = 0;
    double write_ratio = 0.25;

    std::optional<std::string> config_file;
    std::optional<std::string> configs_file;
    std::optional<std::string> preset;
    std::vector<std::pair<std::string, std::string>> cache_overrides;

    ReportFormat format = ReportFormat::Console;
    std::optional<std::string> output;
};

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

double parseRatio(const std::string& raw, const std::string& option) {
    const std::string text = trim(raw);
    if (text.empty()) {
        throw std::invalid_argument(option + ": expected a number between 0 and 1");
    }
    errno = 0;
    char* end = nullptr;
    const double value = std::strtod(text.c_str(), &end);
    if (errno == ERANGE || end == text.c_str() || *end != '\0' || !std::isfinite(value)) {
        throw std::invalid_argument(option + ": invalid number '" + raw + "'");
    }
    if (value < 0.0 || value > 1.0) {
        throw std::invalid_argument(option + ": value must be between 0 and 1 (inclusive)");
    }
    return value;
}

void printUsage(std::ostream& out) {
    out << R"(cachesim - two-level cache hierarchy simulator

Usage:
  cachesim run     [options]     simulate one L1 + L2 hierarchy
  cachesim compare [options]     compare configurations on the same workload
  cachesim help | --help | -h    show this help
  cachesim version | --version   show the version

With neither --trace nor --workload, the built-in "mixed" workload is used.

Workload options:
  --trace FILE             replay a text trace (one operation per line)
  --workload KIND          sequential | strided | random | mixed (default: mixed)
  --count N                synthetic operation count (default: 100000)
  --seed N                 synthetic RNG seed (default: 42)
  --write-ratio F          synthetic write fraction, 0..1 (default: 0.25)
  --working-set SIZE       region size (seq 64KB, strided 1MB, random 4MB, mixed 2MB)
  --stride SIZE            stride for sequential (8B) or strided (256B)
  Synthetic-only options cannot be combined with --trace; --stride is rejected
  by the random and mixed workloads.

Cache configuration (command-line flags override configuration files):
  --config FILE            single INI config (top-level keys or one [config NAME])
  --configs FILE           compare only: INI with one or more [config NAME] sections
  --l1-size SIZE           L1 capacity (default 32KB)
  --l1-block SIZE          L1 block size, must equal L2 block size (default 64B)
  --l1-assoc SPEC          direct | full | N ways (default 8)
  --l1-policy POLICY       LRU | FIFO (default LRU)
  --l1-write-policy P      write-back | write-through (default write-back)
  --l1-write-allocate B    true | false (default true)
  --l1-latency N           L1 hit latency in cycles (default 1)
  --l2-size SIZE           L2 capacity (default 256KB)
  --l2-block SIZE          L2 block size (default 64B)
  --l2-assoc SPEC          direct | full | N ways (default 8)
  --l2-policy POLICY       LRU | FIFO (default LRU)
  --l2-write-policy P      write-back | write-through (default write-back)
  --l2-write-allocate B    true | false (default true)
  --l2-latency N           L2 hit latency in cycles (default 10)
  --memory-latency N       memory latency in cycles (default 100)
  Sizes accept B, K/KB/KiB, M/MB/MiB, G/GB/GiB (1024-based).

Comparison options:
  --preset NAME            associativity (default) | replacement | block-size |
                           l1-size | l2-size | all (union of every suite)
  --configs FILE           compare exactly the named configurations in FILE;
                           cannot be combined with --preset, --config, or cache
                           override flags.

Report options:
  -f, --format FORMAT      console (default) | markdown (alias: md)
  -o, --output FILE        write the report to FILE instead of stdout
  -h, --help               show this help
  --version                show the version

Examples:
  cachesim run --workload mixed --count 200000
  cachesim compare --preset all --workload mixed --format markdown --output report.md
  cachesim compare --configs examples/compare.conf --trace examples/traces/sample.trace -f markdown
  cachesim run --l1-size 16KB --l1-assoc direct --l2-policy FIFO --trace trace.txt

Trace format:
  R 0x1000           read 1 byte        L 0x1000         alias for R
  W 0x1040 8         write 8 bytes      S 0x1040 4       alias for W
  0x2000             bare address = read 1 byte
  Blank lines and lines starting with # or // are ignored. Addresses may be
  decimal or 0x-prefixed hexadecimal.
)";
}

void recordCacheOverride(CliOptions& opts, const std::string& key, const std::string& value) {
    opts.cache_overrides.emplace_back(key, value);
}

void parseOptions(const std::vector<std::string>& args, CliOptions& opts) {
    const auto need_value = [&](std::size_t& i, const std::string& option,
                                const std::optional<std::string>& inline_value) -> std::string {
        if (inline_value.has_value()) {
            if (inline_value->empty()) {
                throw UsageError("option " + option + " requires a value");
            }
            return *inline_value;
        }
        if (i + 1 >= args.size()) {
            throw UsageError("option " + option + " requires a value");
        }
        ++i;
        return args[i];
    };

    for (std::size_t i = 0; i < args.size(); ++i) {
        const std::string arg = args[i];
        if (arg == "-h" || arg == "--help") {
            opts.help = true;
            return;
        }
        if (arg == "-f" || arg == "-o") {
            if (i + 1 >= args.size()) {
                throw UsageError("option " + arg + " requires a value");
            }
            const std::string value = args[++i];
            if (arg == "-f") {
                opts.format = parseReportFormat(value);
            } else {
                if (value.empty()) throw UsageError("option -o requires a non-empty path");
                opts.output = value;
            }
            continue;
        }

        std::string name = arg;
        std::optional<std::string> inline_value;
        if (arg.rfind("--", 0) == 0) {
            const std::size_t eq = arg.find('=');
            if (eq != std::string::npos) {
                name = arg.substr(0, eq);
                inline_value = arg.substr(eq + 1);
            }
        } else {
            throw UsageError("unknown argument '" + arg + "'");
        }

        auto value = [&]() { return need_value(i, name, inline_value); };

        if (name == "--trace") {
            opts.trace = value();
            if (opts.trace->empty()) throw UsageError("--trace requires a non-empty path");
        } else if (name == "--workload") {
            opts.workload = parseWorkloadKind(value());
        } else if (name == "--count") {
            opts.count = parsePositiveU64(value(), "--count");
            opts.count_set = true;
        } else if (name == "--seed") {
            opts.seed = parseUnsignedU64(value(), "--seed");
            opts.seed_set = true;
        } else if (name == "--write-ratio") {
            opts.write_ratio = parseRatio(value(), "--write-ratio");
            opts.write_ratio_set = true;
        } else if (name == "--working-set") {
            opts.working_set = parseByteSize(value(), "--working-set");
            opts.working_set_set = true;
        } else if (name == "--stride") {
            opts.stride = parseByteSize(value(), "--stride");
            opts.stride_set = true;
        } else if (name == "--config") {
            opts.config_file = value();
            if (opts.config_file->empty()) throw UsageError("--config requires a non-empty path");
        } else if (name == "--configs") {
            opts.configs_file = value();
            if (opts.configs_file->empty()) throw UsageError("--configs requires a non-empty path");
        } else if (name == "--preset") {
            opts.preset = value();
        } else if (name == "--format") {
            opts.format = parseReportFormat(value());
        } else if (name == "--output") {
            const std::string path = value();
            if (path.empty()) throw UsageError("--output requires a non-empty path");
            opts.output = path;
        } else if (name == "--l1-size" || name == "--l1-capacity" || name == "--l1-capacity-bytes") {
            recordCacheOverride(opts, "l1.capacity", value());
        } else if (name == "--l1-block" || name == "--l1-block-size") {
            recordCacheOverride(opts, "l1.block_size", value());
        } else if (name == "--l1-assoc" || name == "--l1-associativity") {
            recordCacheOverride(opts, "l1.associativity", value());
        } else if (name == "--l1-policy" || name == "--l1-replacement") {
            recordCacheOverride(opts, "l1.replacement", value());
        } else if (name == "--l1-write-policy") {
            recordCacheOverride(opts, "l1.write_policy", value());
        } else if (name == "--l1-write-allocate") {
            recordCacheOverride(opts, "l1.write_allocate", value());
        } else if (name == "--l1-latency") {
            recordCacheOverride(opts, "l1.latency", value());
        } else if (name == "--l2-size" || name == "--l2-capacity" || name == "--l2-capacity-bytes") {
            recordCacheOverride(opts, "l2.capacity", value());
        } else if (name == "--l2-block" || name == "--l2-block-size") {
            recordCacheOverride(opts, "l2.block_size", value());
        } else if (name == "--l2-assoc" || name == "--l2-associativity") {
            recordCacheOverride(opts, "l2.associativity", value());
        } else if (name == "--l2-policy" || name == "--l2-replacement") {
            recordCacheOverride(opts, "l2.replacement", value());
        } else if (name == "--l2-write-policy") {
            recordCacheOverride(opts, "l2.write_policy", value());
        } else if (name == "--l2-write-allocate") {
            recordCacheOverride(opts, "l2.write_allocate", value());
        } else if (name == "--l2-latency") {
            recordCacheOverride(opts, "l2.latency", value());
        } else if (name == "--memory-latency" || name == "--mem-latency") {
            recordCacheOverride(opts, "memory.latency", value());
        } else {
            throw UsageError("unknown option '" + name + "'");
        }
    }
}

struct InputData {
    Trace trace;
    WorkloadInfo info;
};

InputData loadInput(const CliOptions& opts) {
    const bool any_synthetic = opts.workload.has_value() || opts.count_set || opts.seed_set ||
                               opts.write_ratio_set || opts.working_set_set || opts.stride_set;
    if (opts.trace.has_value()) {
        if (any_synthetic) {
            throw std::invalid_argument(
                "--trace cannot be combined with --workload or synthetic workload options "
                "(--count, --seed, --write-ratio, --working-set, --stride)");
        }
        InputData input;
        input.trace = loadTraceFile(*opts.trace);
        input.info.kind = "trace";
        input.info.detail = *opts.trace + " (" + std::to_string(input.trace.ops.size()) + " ops, " +
                            std::to_string(input.trace.reads) + " reads, " +
                            std::to_string(input.trace.writes) + " writes)";
        input.info.operations = input.trace.ops.size();
        input.info.reads = input.trace.reads;
        input.info.writes = input.trace.writes;
        return input;
    }

    WorkloadOptions options;
    options.kind = opts.workload.value_or(WorkloadKind::Mixed);
    options.count = opts.count;
    options.seed = opts.seed;
    options.write_ratio = opts.write_ratio;
    if (opts.working_set_set) {
        options.working_set = opts.working_set;
    }
    if (opts.stride_set) {
        options.stride = opts.stride;
    }
    Workload workload = generateWorkload(options);
    InputData input;
    input.trace = std::move(workload.trace);
    input.info = std::move(workload.info);
    return input;
}

struct ResolvedBase {
    HierarchyConfig config;
    std::string name;
};

ResolvedBase resolveBase(const CliOptions& opts) {
    HierarchyConfig base = defaultHierarchyConfig();
    std::string name = "Effective configuration";

    if (opts.config_file.has_value()) {
        const ConfigFile file = loadConfigFile(*opts.config_file);
        if (file.configs.size() > 1) {
            throw std::invalid_argument(
                "configuration file '" + *opts.config_file + "' defines " +
                std::to_string(file.configs.size()) +
                " [config ...] sections; --config expects a single configuration. "
                "Use 'cachesim compare --configs " + *opts.config_file + "' for explicit lists, "
                "or keep one section.");
        }
        if (file.configs.size() == 1) {
            base = file.configs.front().config;
            name = file.configs.front().name;
        } else {
            base = file.base;
        }
    }

    for (const auto& [key, val] : opts.cache_overrides) {
        applyConfigValue(base, key, val, "command line");
    }
    if (const std::string error = base.validate(); !error.empty()) {
        throw std::invalid_argument("invalid hierarchy configuration: " + error);
    }
    return ResolvedBase{base, name};
}

void writeReport(const std::string& report, const CliOptions& opts) {
    if (!opts.output.has_value()) {
        std::cout << report;
        return;
    }
    std::ofstream out(*opts.output, std::ios::binary | std::ios::trunc);
    if (!out) {
        throw std::runtime_error("cannot open output file '" + *opts.output + "' for writing");
    }
    out << report;
    out.flush();
    if (!out) {
        throw std::runtime_error("failed while writing output file '" + *opts.output + "'");
    }
    std::cout << "Wrote " << toString(opts.format) << " report to " << *opts.output << " ("
              << report.size() << " bytes)\n";
}

int executeRun(const CliOptions& opts) {
    if (opts.preset.has_value()) {
        throw UsageError("--preset is only valid with the compare command");
    }
    if (opts.configs_file.has_value()) {
        throw UsageError("--configs is only valid with the compare command");
    }
    const InputData input = loadInput(opts);
    const ResolvedBase base = resolveBase(opts);
    const RunResult result =
        simulateConfiguration(base.name, "", base.config, input.trace, input.info);
    const std::string report = renderSingleReport(result, opts.format);
    writeReport(report, opts);
    return 0;
}

int executeCompare(const CliOptions& opts) {
    if (opts.configs_file.has_value()) {
        if (opts.preset.has_value()) {
            throw UsageError("--preset cannot be combined with --configs");
        }
        if (opts.config_file.has_value()) {
            throw UsageError("--config cannot be combined with --configs");
        }
        if (!opts.cache_overrides.empty()) {
            throw UsageError(
                "cache override flags cannot be combined with --configs; "
                "edit the configurations in the file instead");
        }
    }

    const InputData input = loadInput(opts);

    std::vector<LabeledConfig> candidates;
    bool show_category = false;
    if (opts.configs_file.has_value()) {
        const ConfigFile file = loadConfigFile(*opts.configs_file);
        if (file.configs.empty()) {
            throw std::invalid_argument("configuration file '" + *opts.configs_file +
                                        "' has no [config NAME] sections to compare");
        }
        for (const NamedConfig& named : file.configs) {
            candidates.push_back(LabeledConfig{named.name, "Custom", named.config});
        }
    } else {
        const ResolvedBase base = resolveBase(opts);
        const ComparePreset preset =
            opts.preset.has_value() ? parseComparePreset(*opts.preset) : ComparePreset::Associativity;
        candidates = buildPreset(preset, base.config);
        show_category = preset == ComparePreset::All;
    }

    const CompareResult result = compareConfigurations(candidates, input.trace, input.info);
    const std::string report = renderComparisonReport(result, opts.format, show_category);
    writeReport(report, opts);
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    try {
        std::vector<std::string> args;
        args.reserve(static_cast<std::size_t>(argc > 0 ? argc - 1 : 0));
        for (int i = 1; i < argc; ++i) {
            args.emplace_back(argv[i]);
        }

        if (args.empty()) {
            printUsage(std::cout);
            return 0;
        }
        if (args[0] == "help" || args[0] == "--help" || args[0] == "-h") {
            printUsage(std::cout);
            return 0;
        }
        if (args[0] == "version" || args[0] == "--version") {
            std::cout << "cachesim " << CACHESIM_VERSION << "\n";
            return 0;
        }

        CliOptions opts;
        opts.command = args[0];
        if (opts.command != "run" && opts.command != "compare") {
            throw UsageError("unknown command '" + opts.command + "'");
        }

        const std::vector<std::string> option_args(args.begin() + 1, args.end());
        parseOptions(option_args, opts);
        if (opts.help) {
            printUsage(std::cout);
            return 0;
        }

        if (opts.command == "run") {
            return executeRun(opts);
        }
        return executeCompare(opts);
    } catch (const UsageError& error) {
        std::cerr << "cachesim: " << error.what() << "\nTry 'cachesim --help' for usage.\n";
        return 2;
    } catch (const std::exception& error) {
        std::cerr << "cachesim: error: " << error.what() << "\n";
        return 1;
    }
}
