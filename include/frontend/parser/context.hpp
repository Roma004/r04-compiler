#pragma once

#include <cstddef>
#include <deque>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "frontend/ast/ast.hpp"
#include "frontend/parser/source_map.hpp"

#include <ctpg/parse-table.hpp>

namespace frontend::parser {

struct ParserContext {
    std::string source; // Owns the source text of the entry file
    std::vector<ErrorMessage> errors;
    SourceMap src_map;
    std::unique_ptr<ast::Ast> ast;

    // Full (absolute) names of the files whose parsing has already been
    // started. A repeated `#include` of such a file is skipped. A `std::deque`
    // keeps the elements stable so that the `SourceLocation::filename` views
    // may refer to them.
    std::deque<std::string> parsed_files;

    // Directory of the file being parsed. It is searched for a relative
    // `#include` first, before any of `include_dirs`.
    std::filesystem::path include_dir;

    // Extra directories (`-I`) searched for a relative `#include`, in the
    // order they were given on the command line.
    std::vector<std::filesystem::path> include_dirs;

    // Owns the source text of the files pulled in by `#include`. `std::deque`
    // keeps references (and therefore the `SourceMap` views) stable.
    std::deque<std::string> included_sources;

    // Number of nested `#include` parses currently in progress.
    std::size_t include_depth = 0;

    // Set once any (nested) parse fails, so the failure reaches the caller of
    // the top-level `parse`.
    bool parse_failed = false;

    ParserContext(std::string_view input) :
        source(input), src_map(source), ast(std::make_unique<ast::Ast>()),
        include_dir(std::filesystem::current_path()) {}

    void insert_error(const std::string &msg, std::string_view locate) {
        errors.emplace_back(msg, src_map.locate(locate));
    }

    // Start a nested parse of the file named by `name` unless its parsing has
    // already been started. The file is looked up in `include_dir` first and
    // then in every directory of `include_dirs`. Parsing of the current file is
    // suspended until the nested parse returns; the accumulated AST is shared
    // between all the files, so a chain of includes expands recursively.
    void include_file(std::string_view name);

    bool parse();
};

// Resolve `name` to a full (canonical, absolute) path. A relative `name` is
// taken against `base_dir`.
std::filesystem::path resolve_source(
    const std::filesystem::path &name, const std::filesystem::path &base_dir
);

// Read the file at `path` and strip `//` line comments from it. Returns
// `std::nullopt` if the file cannot be opened.
std::optional<std::string> read_source(const std::filesystem::path &path);

ctpg::parse_table &get_parse_table() noexcept;

} // namespace frontend::parser
