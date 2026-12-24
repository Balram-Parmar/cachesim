#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "cachesim/config.hpp"
#include "cachesim/hierarchy.hpp"
#include "cachesim/metrics.hpp"
#include "cachesim/trace.hpp"
#include "cachesim/workload.hpp"

namespace cachesim {

struct RunResult {
    std::string name;
    std::string category;
    HierarchyConfig config;
    WorkloadInfo workload;
    HierarchyStats stats;
    Metrics metrics;
};

struct CompareResult {
    WorkloadInfo workload;
    std::vector<RunResult> entries;  // ranked best first; rank = index + 1
};

// Simulates one hierarchy configuration over a trace.
RunResult simulateConfiguration(const std::string& name, const std::string& category,
                                const HierarchyConfig& config, const Trace& trace,
                                const WorkloadInfo& workload);

// Simulates every configuration on the same trace and ranks them by:
//   1. lowest AMAT (cycles)
//   2. fewest memory transactions (reads + writes)
//   3. configuration name (lexicographic, for deterministic ties)
CompareResult compareConfigurations(const std::vector<LabeledConfig>& configs, const Trace& trace,
                                    const WorkloadInfo& workload);

enum class ReportFormat { Console, Markdown };

ReportFormat parseReportFormat(std::string_view text);
std::string_view toString(ReportFormat format);
std::string_view reportExtension(ReportFormat format);

// Renders a single-run report in console or Markdown format.
std::string renderSingleReport(const RunResult& result, ReportFormat format);

// Renders a comparison report. Console hides the category column unless
// showCategory is true (useful for the "all" preset).
std::string renderComparisonReport(const CompareResult& result, ReportFormat format,
                                   bool showCategory = false);

// Individual renderers (also used by tests).
std::string renderSingleConsole(const RunResult& result);
std::string renderSingleMarkdown(const RunResult& result);
std::string renderComparisonConsole(const CompareResult& result, bool showCategory);
std::string renderComparisonMarkdown(const CompareResult& result, bool showCategory);

}  // namespace cachesim
