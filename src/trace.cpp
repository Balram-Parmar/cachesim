#include "cachesim/trace.hpp"

#include <cctype>
#include <fstream>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace cachesim {

namespace {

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

std::string lower(std::string text) {
    for (char& c : text) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return text;
}

std::uint64_t parseUnsigned(std::string_view raw, int base, const std::string& context) {
    const std::string text = trim(raw);
    if (text.empty()) {
        throw std::runtime_error(context + ": expected a number");
    }
    std::size_t pos = 0;
    if (base == 16 && text.size() >= 2 && text[0] == '0' && (text[1] == 'x' || text[1] == 'X')) {
        pos = 2;
    }
    if (pos >= text.size()) {
        throw std::runtime_error(context + ": malformed hexadecimal number '" + text + "'");
    }

    std::uint64_t value = 0;
    for (; pos < text.size(); ++pos) {
        const unsigned char ch = static_cast<unsigned char>(text[pos]);
        int digit = -1;
        if (ch >= '0' && ch <= '9') {
            digit = ch - '0';
        } else if (base == 16 && ch >= 'a' && ch <= 'f') {
            digit = 10 + (ch - 'a');
        } else if (base == 16 && ch >= 'A' && ch <= 'F') {
            digit = 10 + (ch - 'A');
        }
        if (digit < 0 || digit >= base) {
            throw std::runtime_error(context + ": invalid digit in number '" + text + "'");
        }
        if (value > (std::numeric_limits<std::uint64_t>::max() - static_cast<std::uint64_t>(digit)) /
                        static_cast<std::uint64_t>(base)) {
            throw std::runtime_error(context + ": number '" + text + "' does not fit in 64 bits");
        }
        value = value * static_cast<std::uint64_t>(base) + static_cast<std::uint64_t>(digit);
    }
    return value;
}

bool looksNumeric(const std::string& token) {
    if (token.empty()) {
        return false;
    }
    const char c = token[0];
    return std::isdigit(static_cast<unsigned char>(c)) != 0;
}

std::vector<std::string> tokenize(const std::string& line) {
    std::vector<std::string> tokens;
    std::string current;
    for (char c : line) {
        if (std::isspace(static_cast<unsigned char>(c)) != 0 || c == ',') {
            if (!current.empty()) {
                tokens.push_back(current);
                current.clear();
            }
        } else {
            current.push_back(c);
        }
    }
    if (!current.empty()) {
        tokens.push_back(current);
    }
    return tokens;
}

std::uint32_t parseSize(const std::string& token, const std::string& context) {
    const std::uint64_t value = parseUnsigned(token, 10, context);
    if (value == 0) {
        throw std::runtime_error(context + ": access size must be at least 1 byte");
    }
    if (value > std::numeric_limits<std::uint32_t>::max()) {
        throw std::runtime_error(context + ": access size is too large");
    }
    return static_cast<std::uint32_t>(value);
}

}  // namespace

std::uint64_t parseAddress(std::string_view text, const std::string& context) {
    const std::string trimmed = trim(text);
    const bool hex = trimmed.size() >= 2 && trimmed[0] == '0' &&
                     (trimmed[1] == 'x' || trimmed[1] == 'X');
    return parseUnsigned(trimmed, hex ? 16 : 10, context);
}

Trace parseTrace(std::istream& input, const std::string& source_name) {
    Trace trace;
    std::string raw_line;
    std::size_t line_number = 0;

    while (std::getline(input, raw_line)) {
        ++line_number;
        const std::string context = source_name + ":" + std::to_string(line_number);
        std::string line = trim(raw_line);
        if (line.empty() || line[0] == '#' || line.rfind("//", 0) == 0) {
            continue;
        }
        // Allow trailing comments.
        const std::size_t hash = line.find('#');
        if (hash != std::string::npos) {
            line = trim(line.substr(0, hash));
            if (line.empty()) {
                continue;
            }
        }

        const std::vector<std::string> tokens = tokenize(line);
        if (tokens.empty() || tokens.size() > 3) {
            throw std::runtime_error(context + ": expected '<R|W> <address> [size]'");
        }

        TraceOp op;
        std::size_t address_index = 1;
        if (looksNumeric(tokens[0])) {
            // Bare address means a one-byte read; an optional second token is a size.
            op.type = OpType::Read;
            address_index = 0;
        } else {
            const std::string mnemonic = lower(tokens[0]);
            if (mnemonic == "r" || mnemonic == "read" || mnemonic == "l" || mnemonic == "load") {
                op.type = OpType::Read;
            } else if (mnemonic == "w" || mnemonic == "write" || mnemonic == "s" ||
                       mnemonic == "st" || mnemonic == "store") {
                op.type = OpType::Write;
            } else {
                throw std::runtime_error(context + ": unknown operation '" + tokens[0] +
                                         "' (expected R/W/L/S)");
            }
        }

        if (address_index >= tokens.size()) {
            throw std::runtime_error(context + ": missing address");
        }
        if (tokens.size() > address_index + 2) {
            throw std::runtime_error(context + ": too many fields (expected '<R|W> <address> [size]')");
        }
        op.address = parseAddress(tokens[address_index], context);
        if (address_index + 1 < tokens.size()) {
            op.size = parseSize(tokens[address_index + 1], context);
        } else {
            op.size = 1;
        }

        if (op.address > std::numeric_limits<std::uint64_t>::max() - (op.size - 1)) {
            throw std::runtime_error(context + ": access range overflows the 64-bit address space");
        }

        if (op.type == OpType::Write) {
            ++trace.writes;
        } else {
            ++trace.reads;
        }
        trace.ops.push_back(op);
    }

    if (input.bad()) {
        throw std::runtime_error("failed while reading trace '" + source_name + "'");
    }
    return trace;
}

Trace loadTraceFile(const std::string& path) {
    std::ifstream input(path);
    if (!input) {
        throw std::runtime_error("cannot open trace file '" + path + "'");
    }
    return parseTrace(input, path);
}

}  // namespace cachesim
