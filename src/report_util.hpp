#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace cachesim::detail {

std::string formatCount(std::uint64_t value);
std::string formatBytes(std::uint64_t bytes);
std::string formatFixed(double value, int precision);
std::string formatPercent(double rate, int precision);
inline std::string formatPercent(double rate) { return formatPercent(rate, 2); }
std::string markdownEscape(std::string_view text);

}  // namespace cachesim::detail
