#include <iostream>
#include <memory>
#include <string>

#include "contract/builders.hpp"
#include "frontend/ast/ast.hpp"
#include "frontend/parser/context.hpp"

namespace contract {

using namespace frontend;

std::unique_ptr<ast::Ast> make_ast(parser::ParserContext &ctx) {
    if (!ctx.ast->check_semantics(ctx)) {
        for (auto &msg : ctx.errors) {
            const std::string where =
                msg.loc.filename.empty()
                    ? std::format("{}:{}", msg.loc.line, msg.loc.column)
                    : std::format(
                          "{}:{}:{}",
                          msg.loc.filename,
                          msg.loc.line,
                          msg.loc.column
                      );
            std::cerr << std::format(
                "Semantic Error: `{}` at: {}", msg.msg, where
            ) << std::endl;
        }
        return nullptr;
    }
    auto ast = std::move(ctx.ast);
    ctx.ast = nullptr;
    return ast;
}

}; // namespace contract