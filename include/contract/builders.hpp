#pragma once

#include "contract/hir/hir.hpp"
#include "contract/mir/mir.hpp"
#include "frontend/ast/ast.hpp"
#include "frontend/parser/context.hpp"
#include <memory>

namespace contract {

std::unique_ptr<frontend::parser::ParserContext> parse(
    const std::string &filename,
    const std::vector<std::string> &include_dirs = {}
);

std::unique_ptr<frontend::ast::Ast> make_ast(frontend::parser::ParserContext &);
std::unique_ptr<hir::TranslationUnit> make_hir(const frontend::ast::Ast &);
std::unique_ptr<mir::TranslationUnit>
make_mir(const hir::TranslationUnit &unit);

void optimize_hir(hir::TranslationUnit &unit);
void hoist_loop_invariants(hir::TranslationUnit &unit);
void propagate_const_ssa(hir::TranslationUnit &unit);
void fold_const_branch_ssa(hir::TranslationUnit &unit);
void remove_unreachable_ssa(hir::TranslationUnit &unit);
void strip_const_obj_ssa(hir::TranslationUnit &unit);
void optimize_hir_ssa(hir::TranslationUnit &unit);

void transform_ssa(hir::TranslationUnit &unit);
void destroy_ssa(hir::TranslationUnit &unit);

}; // namespace contract