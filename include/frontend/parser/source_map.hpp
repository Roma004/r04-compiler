#pragma once

#include <algorithm>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "tools/tree.hpp"

namespace frontend::parser {

struct SourceLocation {
    unsigned line;
    unsigned column;
    // Name of the file this location belongs to. It is a view into a string
    // owned by `ParserContext`, so it stays valid for the whole compilation.
    std::string_view filename;
};

struct SourceMap {
    std::string_view source;
    std::string_view filename;
    std::vector<unsigned> line_starts;

    SourceMap(std::string_view src, std::string_view file = {}) :
        source(src), filename(file) {
        line_starts.push_back(0);
        for (size_t i = 0; i < src.size(); ++i)
            if (src[i] == '\n') line_starts.push_back(i + 1);
    }

    SourceLocation locate(std::string_view s) const {
        const char *ptr = s.data();
        unsigned idx = ptr - source.data();
        auto it = std::upper_bound(line_starts.begin(), line_starts.end(), idx);
        unsigned line = it - line_starts.begin();
        unsigned col = idx - line_starts[line - 1] + 1;
        return {line, col, filename};
    }

    // Location not attached to any source token (it is used for synthetic AST
    // nodes); it still names the file whose parse created the node.
    SourceLocation current_location() const { return {0, 0, filename}; }
};

struct ErrorMessage {
    std::string msg;
    SourceLocation loc;
};

}; // namespace frontend::parser
