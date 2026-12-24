#include "cachesim/report.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>

#include "report_util.hpp"

namespace cachesim {

namespace detail {

std::string formatCount(std::uint64_t value) {
    std::string digits = std::to_string(value);
    std::string out;
    out.reserve(digits.size() + digits.size() / 3);
    const std::size_t first = digits.size() % 3 == 0 ? 3 : digits.size() % 3;
    for (std::size_t i = 0; i < digits.size(); ++i) {
        if (i == first && i != 0) {
            out.push_back(',');
        } else if (i > first && (i - first) % 3 == 0) {
            out.push_back(',');
        }
        out.push_back(digits[i]);
    }
    return out;
}

std::string formatBytes(std::uint64_t bytes) {
    constexpr std::uint64_t kKiB = 1024;
    constexpr std::uint64_t kMiB = kKiB * 1024;
    constexpr std::uint64_t kGiB = kMiB * 1024;
    std::ostringstream out;
    if (bytes >= kGiB && bytes % kGiB == 0) {
        out << (bytes / kGiB) << " GiB";
    } else if (bytes >= kMiB && bytes % kMiB == 0) {
        out << (bytes / kMiB) << " MiB";
    } else if (bytes >= kKiB && bytes % kKiB == 0) {
        out << (bytes / kKiB) << " KiB";
    } else {
        out << bytes << " B";
    }
    return out.str();
}

std::string formatFixed(double value, int precision) {
    std::ostringstream out;
    out.setf(std::ios::fixed);
    out.precision(precision);
    out << (std::abs(value) < 1e-15 ? 0.0 : value);
    return out.str();
}

std::string formatPercent(double rate, int precision) {
    return formatFixed(rate * 100.0, precision) + "%";
}

std::string markdownEscape(std::string_view text) {
    std::string out;
    out.reserve(text.size() + 8);
    for (char c : text) {
        if (c == '|') {
            out += "\\|";
        } else if (c == '\n' || c == '\r') {
            out += ' ';
        } else {
            out.push_back(c);
        }
    }
    return out;
}

}  // namespace detail

namespace {

using detail::formatBytes;
using detail::formatCount;
using detail::formatFixed;
using detail::formatPercent;
using detail::markdownEscape;

std::string l2HitText(const RunResult& r) {
    return r.stats.l2.accesses == 0 ? "n/a" : formatPercent(r.metrics.l2_hit_rate);
}

std::string l2MissText(const RunResult& r) {
    return r.stats.l2.accesses == 0 ? "n/a" : formatPercent(r.metrics.l2_miss_rate);
}

std::uint64_t memoryTransactions(const RunResult& r) {
    return r.stats.memory_reads + r.stats.memory_writes;
}

std::string cacheConsoleLine(const CacheConfig& cache, std::uint64_t latency) {
    std::ostringstream out;
    out << formatBytes(cache.capacity_bytes) << ", " << formatBytes(cache.block_size)
        << " blocks, " << cache.associativityLabel() << " (" << cache.geometry().num_sets
        << (cache.geometry().num_sets == 1 ? " set" : " sets") << "), "
        << toString(cache.replacement) << ", " << toString(cache.write_policy) << ", "
        << (cache.write_allocate ? "write-allocate" : "no-write-allocate") << ", "
        << latency << "-cycle hit";
    return out.str();
}

struct Column {
    std::string header;
    bool right_align = false;
};

std::string renderPlainTable(const std::vector<Column>& columns,
                             const std::vector<std::vector<std::string>>& rows) {
    std::vector<std::size_t> widths(columns.size(), 0);
    for (std::size_t c = 0; c < columns.size(); ++c) {
        widths[c] = columns[c].header.size();
    }
    for (const auto& row : rows) {
        for (std::size_t c = 0; c < columns.size() && c < row.size(); ++c) {
            widths[c] = std::max(widths[c], row[c].size());
        }
    }

    const auto formatRow = [&](const std::vector<std::string>& cells, bool header) {
        std::ostringstream line;
        for (std::size_t c = 0; c < columns.size(); ++c) {
            const std::string cell = c < cells.size() ? cells[c] : std::string();
            const std::size_t pad = widths[c] > cell.size() ? widths[c] - cell.size() : 0;
            if (c == 0) {
                line << "  ";
            } else {
                line << "  ";
            }
            if (columns[c].right_align && !header) {
                line << std::string(pad, ' ') << cell;
            } else {
                line << cell << std::string(pad, ' ');
            }
        }
        return line.str();
    };

    std::ostringstream out;
    std::vector<std::string> headers;
    headers.reserve(columns.size());
    for (const auto& column : columns) {
        headers.push_back(column.header);
    }
    out << formatRow(headers, true) << '\n';
    for (std::size_t c = 0; c < columns.size(); ++c) {
        out << (c == 0 ? "  " : "  ") << std::string(widths[c], '-');
    }
    out << '\n';
    for (const auto& row : rows) {
        out << formatRow(row, false) << '\n';
    }
    return out.str();
}

std::string markdownTable(const std::vector<std::string>& headers,
                          const std::vector<bool>& right_align,
                          const std::vector<std::vector<std::string>>& rows) {
    std::ostringstream out;
    out << '|';
    for (std::size_t c = 0; c < headers.size(); ++c) {
        out << ' ' << headers[c] << " |";
    }
    out << "\n|";
    for (std::size_t c = 0; c < headers.size(); ++c) {
        out << (right_align[c] ? " ---: |" : " --- |");
    }
    out << '\n';
    for (const auto& row : rows) {
        out << '|';
        for (std::size_t c = 0; c < row.size(); ++c) {
            out << ' ' << row[c] << " |";
        }
        out << '\n';
    }
    return out.str();
}

std::string protocolNotes(const std::string& prefix) {
    std::ostringstream out;
    out << prefix << "Rates are computed per cache-line request (operations spanning two blocks count as two requests).\n";
    out << prefix << "L2 hit and miss rates shown as \"local\" use L2 demand accesses as the denominator (L1 misses plus L1 write-through writes).\n";
    out << prefix << "Global miss rate = L2 misses / L1 accesses.\n";
    out << prefix << "AMAT = L1 hit latency + L1 miss rate x (L2 hit latency + L2 local miss rate x memory latency).\n";
    out << prefix << "L1 and L2 latency defaults: 1 and 10 cycles; memory latency default: 100 cycles. All values are configurable.\n";
    return out.str();
}

}  // namespace

RunResult simulateConfiguration(const std::string& name, const std::string& category,
                                const HierarchyConfig& config, const Trace& trace,
                                const WorkloadInfo& workload) {
    CacheHierarchy hierarchy(config);
    for (const TraceOp& op : trace.ops) {
        hierarchy.accessOperation(op);
    }
    RunResult result;
    result.name = name;
    result.category = category;
    result.config = config;
    result.workload = workload;
    result.stats = hierarchy.stats();
    result.metrics = computeMetrics(config, result.stats);
    return result;
}

CompareResult compareConfigurations(const std::vector<LabeledConfig>& configs, const Trace& trace,
                                    const WorkloadInfo& workload) {
    if (configs.empty()) {
        throw std::invalid_argument("comparison requires at least one configuration");
    }
    CompareResult result;
    result.workload = workload;
    result.entries.reserve(configs.size());
    for (const LabeledConfig& labeled : configs) {
        result.entries.push_back(
            simulateConfiguration(labeled.label, labeled.category, labeled.config, trace, workload));
    }
    std::stable_sort(result.entries.begin(), result.entries.end(),
                     [](const RunResult& a, const RunResult& b) {
                         if (a.metrics.amat_cycles != b.metrics.amat_cycles) {
                             return a.metrics.amat_cycles < b.metrics.amat_cycles;
                         }
                         const std::uint64_t traffic_a = memoryTransactions(a);
                         const std::uint64_t traffic_b = memoryTransactions(b);
                         if (traffic_a != traffic_b) {
                             return traffic_a < traffic_b;
                         }
                         return a.name < b.name;
                     });
    return result;
}

ReportFormat parseReportFormat(std::string_view raw) {
    std::string text(raw);
    std::transform(text.begin(), text.end(), text.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (text == "console" || text == "text") return ReportFormat::Console;
    if (text == "markdown" || text == "md") return ReportFormat::Markdown;
    throw std::invalid_argument("unknown report format '" + std::string(raw) +
                                "' (expected console or markdown)");
}

std::string_view toString(ReportFormat format) {
    switch (format) {
        case ReportFormat::Console: return "console";
        case ReportFormat::Markdown: return "markdown";
    }
    return "unknown";
}

std::string_view reportExtension(ReportFormat format) {
    switch (format) {
        case ReportFormat::Console: return "txt";
        case ReportFormat::Markdown: return "md";
    }
    return "txt";
}

std::string renderSingleConsole(const RunResult& r) {
    std::ostringstream out;
    out << "Cache Hierarchy Simulation Report\n";
    out << "=================================\n\n";
    out << "Workload\n";
    out << "  Pattern        " << r.workload.kind << "\n";
    out << "  Detail         " << r.workload.detail << "\n";
    out << "  Operations     " << formatCount(r.workload.operations) << " ("
        << formatCount(r.workload.reads) << " reads, " << formatCount(r.workload.writes)
        << " writes)\n";
    out << "  Line requests  " << formatCount(r.stats.line_requests) << "\n\n";

    out << "Configuration";
    if (!r.name.empty()) {
        out << ": " << r.name;
    }
    out << "\n";
    out << "  L1             " << cacheConsoleLine(r.config.l1, r.config.l1_latency) << "\n";
    out << "  L2             " << cacheConsoleLine(r.config.l2, r.config.l2_latency) << "\n";
    out << "  Memory         " << r.config.memory_latency << "-cycle access latency\n\n";

    out << "Hit and Miss Rates\n";
    const auto row = [&out](const std::string& label, const std::string& value) {
        out << "  " << std::left << std::setw(24) << label << value << "\n";
    };
    row("L1 accesses", formatCount(r.stats.l1.accesses));
    row("L1 hits", formatCount(r.stats.l1.hits));
    row("L1 misses", formatCount(r.stats.l1.misses));
    row("L1 hit rate", formatPercent(r.metrics.l1_hit_rate));
    row("L1 miss rate", formatPercent(r.metrics.l1_miss_rate));
    row("L2 demand accesses", formatCount(r.stats.l2.accesses));
    row("L2 hits", formatCount(r.stats.l2.hits));
    row("L2 misses", formatCount(r.stats.l2.misses));
    row("L2 hit rate (local)", l2HitText(r));
    row("L2 miss rate (local)", l2MissText(r));
    row("Global miss rate", formatPercent(r.metrics.l2_global_miss_rate));
    out << "\n";

    out << "Estimated Latency\n";
    row("L1 miss penalty", formatFixed(r.metrics.l1_miss_penalty, 2) + " cycles");
    row("AMAT", formatFixed(r.metrics.amat_cycles, 2) + " cycles");
    out << "  AMAT formula             L1 latency + L1 miss rate x (L2 latency + L2 local miss rate x memory latency)\n\n";

    out << "Traffic and Replacement\n";
    row("Memory reads", formatCount(r.stats.memory_reads));
    row("Memory writes", formatCount(r.stats.memory_writes));
    row("L1 evictions", formatCount(r.stats.l1.evictions) + " (" +
                              formatCount(r.stats.l1.dirty_evictions) + " dirty)");
    row("L1 writebacks", formatCount(r.stats.l1_writebacks) + " (" +
                               formatCount(r.stats.l1_writebacks_l2_hits) + " hit L2)");
    row("L2 evictions", formatCount(r.stats.l2.evictions) + " (" +
                              formatCount(r.stats.l2.dirty_evictions) + " dirty)");
    out << "\n";

    out << "Notes\n";
    out << "  - L1 accesses count cache-line requests; an unaligned operation may produce several.\n";
    out << "  - Writebacks from L1 are tracked separately from L2 demand accesses.\n";
    out << "  - L2 misses are served by memory. AMAT is a textbook estimate from configured latencies.\n";
    return out.str();
}

std::string renderSingleMarkdown(const RunResult& r) {
    std::ostringstream out;
    out << "# Cache Simulation Report\n\n";
    out << "## Workload\n\n";
    out << markdownTable({"Field", "Value"}, {false, false},
                         {
                             {"Pattern", markdownEscape(r.workload.kind)},
                             {"Detail", markdownEscape(r.workload.detail)},
                             {"Operations", markdownEscape(
                                                std::to_string(r.workload.operations) + " (" +
                                                std::to_string(r.workload.reads) + " reads, " +
                                                std::to_string(r.workload.writes) + " writes)")},
                             {"Line requests", std::to_string(r.stats.line_requests)},
                         });
    out << "\n## Configuration\n\n";
    const auto cacheRow = [](const std::string& level, const CacheConfig& c, std::uint64_t latency) {
        const CacheGeometry g = c.geometry();
        return std::vector<std::string>{
            level,
            formatBytes(g.capacity_bytes),
            formatBytes(g.block_size),
            c.associativityLabel(),
            std::to_string(g.num_sets),
            std::string(toString(c.replacement)),
            std::string(toString(c.write_policy)),
            c.write_allocate ? "yes" : "no",
            std::to_string(latency) + (latency == 1 ? " cycle" : " cycles"),
        };
    };
    out << markdownTable(
        {"Level", "Capacity", "Block", "Associativity", "Sets", "Replacement", "Write policy",
         "Write allocate", "Hit latency"},
        {false, true, true, false, true, false, false, false, true},
        {cacheRow("L1", r.config.l1, r.config.l1_latency),
         cacheRow("L2", r.config.l2, r.config.l2_latency),
         {"Memory", "-", "-", "-", "-", "-", "-", "-",
          std::to_string(r.config.memory_latency) +
              (r.config.memory_latency == 1 ? " cycle" : " cycles")}});
    out << "\n## Results\n\n";
    out << markdownTable(
        {"Metric", "Value"}, {false, true},
        {
            {"L1 accesses", formatCount(r.stats.l1.accesses)},
            {"L1 hits", formatCount(r.stats.l1.hits)},
            {"L1 misses", formatCount(r.stats.l1.misses)},
            {"L1 hit rate", formatPercent(r.metrics.l1_hit_rate)},
            {"L1 miss rate", formatPercent(r.metrics.l1_miss_rate)},
            {"L2 demand accesses", formatCount(r.stats.l2.accesses)},
            {"L2 hits", formatCount(r.stats.l2.hits)},
            {"L2 misses", formatCount(r.stats.l2.misses)},
            {"L2 hit rate (local)", l2HitText(r)},
            {"L2 miss rate (local)", l2MissText(r)},
            {"Global miss rate", formatPercent(r.metrics.l2_global_miss_rate)},
            {"L1 miss penalty", formatFixed(r.metrics.l1_miss_penalty, 2) + " cycles"},
            {"AMAT", formatFixed(r.metrics.amat_cycles, 2) + " cycles"},
            {"Memory reads", formatCount(r.stats.memory_reads)},
            {"Memory writes", formatCount(r.stats.memory_writes)},
            {"L1 evictions", formatCount(r.stats.l1.evictions) + " (" +
                                 formatCount(r.stats.l1.dirty_evictions) + " dirty)"},
            {"L1 writebacks", formatCount(r.stats.l1_writebacks) + " (" +
                                  formatCount(r.stats.l1_writebacks_l2_hits) + " hit L2)"},
            {"L2 evictions", formatCount(r.stats.l2.evictions) + " (" +
                                 formatCount(r.stats.l2.dirty_evictions) + " dirty)"},
        });
    out << "\n## Notes\n\n";
    out << protocolNotes("- ");
    return out.str();
}

std::string renderComparisonConsole(const CompareResult& result, bool showCategory) {
    std::ostringstream out;
    out << "Cache Configuration Comparison\n";
    out << "==============================\n\n";
    out << "  Workload    " << result.workload.kind << " - " << result.workload.detail << "\n";
    out << "  Operations  " << formatCount(result.workload.operations) << " ("
        << formatCount(result.workload.reads) << " reads, " << formatCount(result.workload.writes)
        << " writes)\n";
    out << "  Configs     " << result.entries.size() << "\n";
    out << "  Ranking     lowest AMAT, then fewest memory reads+writes, then name\n\n";

    std::vector<Column> columns = {
        {"Rank", true},
        {"Configuration", false},
    };
    if (showCategory) {
        columns.push_back({"Category", false});
    }
    columns.push_back({"L1 hit%", true});
    columns.push_back({"L1 miss%", true});
    columns.push_back({"L2 hit%", true});
    columns.push_back({"L2 miss%", true});
    columns.push_back({"Global miss%", true});
    columns.push_back({"AMAT", true});
    columns.push_back({"Mem rd", true});
    columns.push_back({"Mem wr", true});

    std::vector<std::vector<std::string>> rows;
    for (std::size_t i = 0; i < result.entries.size(); ++i) {
        const RunResult& r = result.entries[i];
        std::vector<std::string> row = {std::to_string(i + 1), r.name};
        if (showCategory) {
            row.push_back(r.category);
        }
        row.push_back(formatPercent(r.metrics.l1_hit_rate));
        row.push_back(formatPercent(r.metrics.l1_miss_rate));
        row.push_back(l2HitText(r));
        row.push_back(l2MissText(r));
        row.push_back(formatPercent(r.metrics.l2_global_miss_rate));
        row.push_back(formatFixed(r.metrics.amat_cycles, 2));
        row.push_back(formatCount(r.stats.memory_reads));
        row.push_back(formatCount(r.stats.memory_writes));
        rows.push_back(std::move(row));
    }
    out << renderPlainTable(columns, rows) << '\n';

    if (!result.entries.empty()) {
        const RunResult& best = result.entries.front();
        out << "Best AMAT   " << best.name << " - " << formatFixed(best.metrics.amat_cycles, 2)
            << " cycles  (L1 hit " << formatPercent(best.metrics.l1_hit_rate) << ", L2 hit "
            << l2HitText(best) << ", memory transactions "
            << formatCount(memoryTransactions(best)) << ")\n\n";
    }

    out << "Notes\n";
    out << "  - Percentages refer to cache-line requests; \"n/a\" means L2 had no demand accesses.\n";
    out << "  - L2 hit/miss percentages are local to L2 demand accesses; global miss = L2 misses / L1 accesses.\n";
    out << "  - AMAT (cycles) = L1 latency + L1 miss rate x (L2 latency + L2 local miss rate x memory latency).\n";
    out << "  - Memory rd/wr count all reads and writes that reach memory, including dirty writebacks.\n";
    return out.str();
}

std::string renderComparisonMarkdown(const CompareResult& result, bool showCategory) {
    std::ostringstream out;
    out << "# Cache Configuration Comparison\n\n";
    out << "**Workload:** " << markdownEscape(result.workload.kind) << " - "
        << markdownEscape(result.workload.detail) << "\n\n";
    out << "**Configurations evaluated:** " << result.entries.size() << "\n\n";
    if (!result.entries.empty()) {
        out << "**Best configuration:** " << markdownEscape(result.entries.front().name) << " ("
            << formatFixed(result.entries.front().metrics.amat_cycles, 2) << " cycles AMAT)\n\n";
    }

    std::vector<std::string> headers = {"Rank", "Configuration"};
    std::vector<bool> align = {true, false};
    if (showCategory) {
        headers.push_back("Category");
        align.push_back(false);
    }
    const std::vector<std::string> metric_headers = {
        "L1 hit", "L1 miss", "L2 hit", "L2 miss", "Global miss", "AMAT (cycles)",
        "Memory reads", "Memory writes",
    };
    headers.insert(headers.end(), metric_headers.begin(), metric_headers.end());
    for (std::size_t i = 0; i < metric_headers.size(); ++i) {
        align.push_back(true);
    }

    std::vector<std::vector<std::string>> rows;
    for (std::size_t i = 0; i < result.entries.size(); ++i) {
        const RunResult& r = result.entries[i];
        std::vector<std::string> row = {std::to_string(i + 1), markdownEscape(r.name)};
        if (showCategory) {
            row.push_back(markdownEscape(r.category));
        }
        row.push_back(formatPercent(r.metrics.l1_hit_rate));
        row.push_back(formatPercent(r.metrics.l1_miss_rate));
        row.push_back(l2HitText(r));
        row.push_back(l2MissText(r));
        row.push_back(formatPercent(r.metrics.l2_global_miss_rate));
        row.push_back(formatFixed(r.metrics.amat_cycles, 2));
        row.push_back(formatCount(r.stats.memory_reads));
        row.push_back(formatCount(r.stats.memory_writes));
        rows.push_back(std::move(row));
    }
    out << markdownTable(headers, align, rows);
    out << "\n## Ranking\n\n";
    out << "Configurations are ranked by lowest AMAT, then fewest memory transactions (reads + writes), then name.\n\n";
    out << "## Notes\n\n";
    out << protocolNotes("- ");
    return out.str();
}

std::string renderSingleReport(const RunResult& result, ReportFormat format) {
    switch (format) {
        case ReportFormat::Console: return renderSingleConsole(result);
        case ReportFormat::Markdown: return renderSingleMarkdown(result);
    }
    return {};
}

std::string renderComparisonReport(const CompareResult& result, ReportFormat format,
                                   bool showCategory) {
    switch (format) {
        case ReportFormat::Console: return renderComparisonConsole(result, showCategory);
        case ReportFormat::Markdown: return renderComparisonMarkdown(result, showCategory);
    }
    return {};
}

}  // namespace cachesim
