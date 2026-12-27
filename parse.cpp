#include <cstdint>
#include <cstdlib>
#include <format>
#include <fstream>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "backend/vm64_16/backend.hpp"
#include "contract/builders.hpp"
#include "contract/hir/hir.hpp"
#include "contract/mir/mir.hpp"
#include "frontend/ast/ast.hpp"
#include "frontend/parser/context.hpp"
#include "optimize/generic.hpp"
#include "tools/macro_template.hpp"

enum class Stage { Syntax, Semantic, HIR, MIR, Target, Complete };

// Name of the file the target program is generated into unless `-o` is given.
constexpr const char *DEFAULT_TARGET_FILE = "target.cpp";

// Paths the intermediate representations are written to. An empty path means
// that no diagnostics are emitted for the corresponding stage.
struct parse_args_context {
    std::string source_file = "";
    std::string target_file = DEFAULT_TARGET_FILE;

    std::string syntax_ast;
    std::string semantic_ast;
    std::string hir;
    std::string mir;
    std::string hir_cfg;
    std::string hir_ssa;
    std::string hir_ssa_cfg;

    std::vector<std::string> include_dirs;

    bool optimize = false;

    void print_usage(std::string_view prog) {
        std::cout << "usage: " << prog
                  << " [--syntax|--semantic|--hir|--mir|--target] "
                     "[-o <target file>] [-I <include dir>]... "
                     "[--dump-syntax-ast <file>] [--dump-semantic-ast <file>] "
                     "[--dump-hir-cfg <file>] "
                     "[--dump-hir-ssa <file>] [--dump-hir-ssa-cfg <file>] "
                     "[--dump-hir <file>] [--dump-mir <file>] <filename>"
                  << std::endl;
    }

    const char *
    take_argument(int argc, char **argv, int &i, std::string_view option) {
        if (i + 1 >= argc) {
            std::cerr << "missing argument for " << option << std::endl;
            print_usage(argv[0]);
            std::exit(2);
        }
        return argv[++i];
    }

    Stage parse_args(int argc, char **argv) {
        Stage stage = Stage::Complete;

        for (int i = 1; i < argc; ++i) {
            std::string_view arg = argv[i];

            if (arg == "--syntax") {
                stage = Stage::Syntax;
            } else if (arg == "--semantic") {
                stage = Stage::Semantic;
            } else if (arg == "--hir") {
                stage = Stage::HIR;
            } else if (arg == "--mir" || arg == "--lir") {
                stage = Stage::MIR;
            } else if (arg == "--target") {
                stage = Stage::Target;
            } else if (arg == "--optimize") {
                optimize = true;
            } else if (arg == "--dump-syntax-ast") {
                syntax_ast = take_argument(argc, argv, i, arg);
            } else if (arg == "--dump-semantic-ast") {
                semantic_ast = take_argument(argc, argv, i, arg);
            } else if (arg == "--dump-hir") {
                hir = take_argument(argc, argv, i, arg);
            } else if (arg == "--dump-mir") {
                mir = take_argument(argc, argv, i, arg);
            } else if (arg == "--dump-hir-cfg") {
                hir_cfg = take_argument(argc, argv, i, arg);
            } else if (arg == "--dump-hir-ssa") {
                hir_ssa = take_argument(argc, argv, i, arg);
            } else if (arg == "--dump-hir-ssa-cfg") {
                hir_ssa_cfg = take_argument(argc, argv, i, arg);
            } else if (arg == "-o" || arg == "--output") {
                if (i + 1 >= argc) {
                    std::cerr << "missing argument for " << arg << std::endl;
                    print_usage(argv[0]);
                    std::exit(2);
                }
                target_file = argv[++i];
            } else if (arg == "-I" || arg == "--include") {
                if (i + 1 >= argc) {
                    std::cerr << "missing argument for " << arg << std::endl;
                    print_usage(argv[0]);
                    std::exit(2);
                }
                include_dirs.emplace_back(argv[++i]);
            } else if (arg.starts_with("-I") && arg.size() > 2) {
                include_dirs.emplace_back(arg.substr(2));
            } else if (arg == "--help" || arg == "-h") {
                print_usage(argv[0]);
                std::exit(0);
            } else if (!arg.empty() && arg[0] == '-') {
                std::cerr << "unknown option: " << arg << std::endl;
                print_usage(argv[0]);
                std::exit(3);
            } else if (source_file.empty()) {
                source_file = argv[i];
            } else {
                std::cerr << "unexpected argument: " << arg << std::endl;
                print_usage(argv[0]);
                std::exit(4);
            }
        }

        if (source_file.empty()) {
            print_usage(argv[0]);
            std::exit(5);
        }

        return stage;
    }
};

void write_ast(frontend::ast::Ast &ast, const std::string &filename) {
    std::fstream fout;
    fout.open(filename, std::ios_base::out);
    ast.to_dot(
        fout,
        /* node attrs */ {{"shape", "record"}},
        /* node conv  */
        [&ast](const auto &n) -> helpers::DOTList {
            return {
                {"label", ast.repr_node(n)},
            };
        },
        /* edge conv  */
        [&ast](const auto &e) -> helpers::DOTList {
            return {{"label", ast.repr_edge(e)}};
        }
    );
    fout.close();
}

void write_hir_cfg(
    contract::hir::TranslationUnit &unit, const std::string &filename
) {
    std::fstream fout;
    fout.open(filename, std::ios_base::out);
    auto cfg = unit.make_cfg();
    auto dot = cfg->make_dot();
    for (auto &fn : unit.functions) {
        auto &cfg_fn = cfg->get_function(fn.get_id());
        contract::hir::Diff diff;
        optimize::generic::remove_unreachable(cfg_fn, diff);
        optimize::generic::strip_labels(cfg_fn, diff);
        cfg_fn.make_subgraph(dot, diff);
    }
    dot.output(fout);
    fout.close();
}

void write_hir(
    contract::hir::TranslationUnit &unit, const std::string &filename
) {
    using namespace contract::hir;
    std::fstream fout;
    fout.open(filename, std::ios_base::out);
    for (auto &c : unit.content) {
        if (auto *cst = std::get_if<Constant>(&c)) {
            fout << "  c" << cst->id << " = ";
            if (auto *i = std::get_if<uint64_t>(&cst->value)) {
                fout << *i;
            } else if (auto *i = std::get_if<std::string>(&cst->value)) {
                fout << "\"" << *i << "\"";
            } else if (
                auto *i = std::get_if<Constant::GlobalAddr>(&cst->value)
            ) {
                fout << "ptr to " << i->global.strkind(i->global.kind)
                     << i->global.id;
            }
            fout << std::endl;
        }
    }
    for (auto &func : unit.functions) fout << func.repr() << std::endl;
    fout.close();
}

std::string global_repr(const contract::mir::GlobalObject &global) {
    std::string init;
    if (std::holds_alternative<std::monostate>(global.initializer)) {
        init = "zero";
    } else if (std::holds_alternative<uint64_t>(global.initializer)) {
        init = std::format("{}", std::get<uint64_t>(global.initializer));
    } else if (std::holds_alternative<std::string>(global.initializer)) {
        init = std::format("\"{}\"", std::get<std::string>(global.initializer));
    } else {
        init = "bytes";
    }
    return std::format("  g{}: {} bytes = {}", global.id, global.size, init);
}

void write_mir(
    contract::mir::TranslationUnit &unit, const std::string &filename
) {
    std::fstream fout;
    fout.open(filename, std::ios_base::out);

    // initialized objects are listed separately from zero-initialized ones
    auto section = [&fout, &unit](const char *name, bool initialized) {
        fout << name << ':' << std::endl;
        for (auto &symbol : unit.symbols) {
            const auto *global =
                std::get_if<contract::mir::GlobalObject>(&symbol);
            if (global == nullptr) continue;
            const bool is_data =
                !std::holds_alternative<std::monostate>(global->initializer);
            if (is_data != initialized) continue;
            fout << global_repr(*global) << std::endl;
        }
    };

    section(".data", true);
    section(".bss", false);
    fout << ".text:" << std::endl;
    for (auto &symbol : unit.symbols) {
        if (const auto *func = std::get_if<contract::mir::Function>(&symbol))
            fout << func->repr() << std::endl;
    }
    fout.close();
}

int do_compile(Stage stage, parse_args_context &parse_ctx) {
#define STAGE(st) \
    if (stage < Stage::st) return 0;

    STAGE(Syntax);
    auto ctx = contract::parse(parse_ctx.source_file, parse_ctx.include_dirs);
    if (!ctx) return 1;
    if (!parse_ctx.syntax_ast.empty())
        write_ast(*(ctx->ast), parse_ctx.syntax_ast);

    STAGE(Semantic);
    auto ast = contract::make_ast(*ctx);
    if (!ast) return 1;
    if (!parse_ctx.semantic_ast.empty())
        write_ast(*ast, parse_ctx.semantic_ast);

    STAGE(HIR);
    auto hir_unit = contract::make_hir(*ast);
    if (!hir_unit) return 1;
    if (parse_ctx.optimize) { contract::optimize_hir(*hir_unit); }
    contract::transform_ssa(*hir_unit);
    if (parse_ctx.optimize) {
        contract::optimize_hir(*hir_unit);
        contract::hoist_loop_invariants(*hir_unit);
        // contract::propagate_const_ssa(*hir_unit);
        // contract::fold_const_branch_ssa(*hir_unit);
        contract::remove_unreachable_ssa(*hir_unit);
        contract::strip_const_obj_ssa(*hir_unit);
    }
    if (!parse_ctx.hir_ssa.empty()) write_hir(*hir_unit, parse_ctx.hir_ssa);
    if (!parse_ctx.hir_ssa_cfg.empty())
        write_hir_cfg(*hir_unit, parse_ctx.hir_ssa_cfg);
    contract::destroy_ssa(*hir_unit);
    if (parse_ctx.optimize) { contract::optimize_hir(*hir_unit); }
    if (!parse_ctx.hir.empty()) write_hir(*hir_unit, parse_ctx.hir);
    if (!parse_ctx.hir_cfg.empty()) write_hir_cfg(*hir_unit, parse_ctx.hir_cfg);

    STAGE(MIR);
    auto mir_unit = contract::make_mir(*hir_unit);
    if (!mir_unit) return 1;
    if (!parse_ctx.mir.empty()) write_mir(*mir_unit, parse_ctx.mir);

    STAGE(Target);
    std::ofstream target(parse_ctx.target_file);
    if (!target)
        throw std::runtime_error(
            std::format("cannot open `{}` for writing", parse_ctx.target_file)
        );

    // The target platform is selected by the concrete backend class.
    backend::vm64_16::Vm64_16 vm64_16;
    vm64_16.load(*mir_unit);
    vm64_16.allocate_registers();
    vm64_16.generate(target);

    STAGE(Complete);
    return 0;
#undef STAGE
}

int main(int argc, char **argv) {
    const char *filename = nullptr;
    const char *target_file = nullptr;
    std::vector<std::string> include_dirs;
    parse_args_context parse_ctx;

    Stage stage = parse_ctx.parse_args(argc, argv);

    try {
        return do_compile(stage, parse_ctx);
    } catch (const helpers::assertion_error &e) {
        std::cerr << e.message() << std::endl;
        e.trace().print(std::cerr);
        return 1;
    }
}
