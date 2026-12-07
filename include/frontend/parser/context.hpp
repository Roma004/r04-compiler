#pragma once

#include <frontend/ast/ast.hpp>
#include <frontend/parser/source_map.hpp>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <ctpg/parse-table.hpp>

namespace frontend::parser {

struct ParserContext {
    std::string source; // Owns the source text
    std::vector<ErrorMessage> errors;
    SourceMap src_map;
    std::unique_ptr<ast::Ast> ast;

    ParserContext(std::string_view input) :
        source(input), src_map(source), ast(std::make_unique<ast::Ast>()) {}

    void insert_error(const std::string &msg, std::string_view locate) {
        errors.emplace_back(msg, src_map.locate(locate));
    }

    bool parse();
};

ctpg::parse_table &get_parse_table() noexcept;

} // namespace frontend::parser
