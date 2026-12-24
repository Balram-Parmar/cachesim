#pragma once

#include <cstdint>
#include <istream>
#include <string>
#include <string_view>
#include <vector>

namespace cachesim {

enum class OpType { Read, Write };

struct TraceOp {
    std::uint64_t address = 0;
    std::uint32_t size = 1;
    OpType type = OpType::Read;

    bool operator==(const TraceOp&) const = default;
};

struct Trace {
    std::vector<TraceOp> ops;
    std::uint64_t reads = 0;
    std::uint64_t writes = 0;

    [[nodiscard]] std::uint64_t size() const noexcept { return ops.size(); }
    [[nodiscard]] bool empty() const noexcept { return ops.empty(); }
};

// Trace text format, one operation per line:
//   R 0x1000          read one byte
//   W 0x1040 8        write 8 bytes
//   L 0x2000          "load" is an alias for R
//   S 0x2000 4        "store" is an alias for W
//   0x3000            bare address means R with size 1
// Blank lines and lines starting with '#' or '//' are ignored.
// Addresses accept decimal or 0x-prefixed hexadecimal.
Trace parseTrace(std::istream& input, const std::string& source_name = "<input>");
Trace loadTraceFile(const std::string& path);

// Parses an unsigned 64-bit integer in decimal or 0x-prefixed hexadecimal.
// Throws std::runtime_error on malformed input.
std::uint64_t parseAddress(std::string_view text, const std::string& context = "address");

}  // namespace cachesim
