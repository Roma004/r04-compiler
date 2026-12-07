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
#include "tools/macro_template.hpp"

enum class Stage { Syntax, Semantic, HIR, MIR, Target, Complete };

// Paths the intermediate representations are written to. An empty path means
// that no diagnostics are emitted for the corresponding stage.
struct DiagnosticFiles {
    std::string syntax_ast;
    std::string semantic_ast;
    std::string hir;
    std::string mir;
};

// Name of the file the target program is generated into unless `-o` is given.
constexpr const char *DEFAULT_TARGET_FILE = "target.cpp";

void print_usage(std::string_view prog) {
    std::cout << "usage: " << prog
              << " [--syntax|--semantic|--hir|--mir|--target] "
                 "[-o <target file>] [-I <include dir>]... "
                 "[--dump-syntax-ast <file>] [--dump-semantic-ast <file>] "
                 "[--dump-hir <file>] [--dump-mir <file>] <filename>"
              << std::endl;
}

// Returns the value that follows option `option` on the command line, advancing
// `i` past it. Exits with a usage error when the value is missing.
const char *
take_argument(int argc, char **argv, int &i, std::string_view option) {
    if (i + 1 >= argc) {
        std::cerr << "missing argument for " << option << std::endl;
        print_usage(argv[0]);
        std::exit(2);
    }
    return argv[++i];
}

Stage parse_args(
    int argc,
    char **argv,
    const char *&filename,
    const char *&target_file,
    std::vector<std::string> &include_dirs,
    DiagnosticFiles &diagnostic_files
) {
    Stage stage = Stage::Complete;
    filename = nullptr;
    target_file = DEFAULT_TARGET_FILE;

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
        } else if (arg == "--dump-syntax-ast") {
            diagnostic_files.syntax_ast = take_argument(argc, argv, i, arg);
        } else if (arg == "--dump-semantic-ast") {
            diagnostic_files.semantic_ast = take_argument(argc, argv, i, arg);
        } else if (arg == "--dump-hir") {
            diagnostic_files.hir = take_argument(argc, argv, i, arg);
        } else if (arg == "--dump-mir") {
            diagnostic_files.mir = take_argument(argc, argv, i, arg);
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
        } else if (filename == nullptr) {
            filename = argv[i];
        } else {
            std::cerr << "unexpected argument: " << arg << std::endl;
            print_usage(argv[0]);
            std::exit(4);
        }
    }

    if (filename == nullptr) {
        print_usage(argv[0]);
        std::exit(5);
    }

    return stage;
}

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

int do_compile(
    Stage stage,
    const std::string &filename,
    const std::string &target_file,
    const std::vector<std::string> &include_dirs,
    const DiagnosticFiles &diagnostic_files
) {
#define STAGE(st) \
    if (stage < Stage::st) return 0;

    STAGE(Syntax);
    auto ctx = contract::parse(filename, include_dirs);
    if (!ctx) return 1;
    if (!diagnostic_files.syntax_ast.empty())
        write_ast(*(ctx->ast), diagnostic_files.syntax_ast);

    STAGE(Semantic);
    auto ast = contract::make_ast(*ctx);
    if (!ast) return 1;
    if (!diagnostic_files.semantic_ast.empty())
        write_ast(*ast, diagnostic_files.semantic_ast);

    STAGE(HIR);
    auto hir_unit = contract::make_hir(*ast);
    if (!hir_unit) return 1;
    if (!diagnostic_files.hir.empty())
        write_hir(*hir_unit, diagnostic_files.hir);

    STAGE(MIR);
    auto mir_unit = contract::make_mir(*hir_unit);
    if (!mir_unit) return 1;
    if (!diagnostic_files.mir.empty())
        write_mir(*mir_unit, diagnostic_files.mir);

    STAGE(Target);
    std::ofstream target(target_file);
    if (!target)
        throw std::runtime_error(
            std::format("cannot open `{}` for writing", target_file)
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
    DiagnosticFiles diagnostic_files;
    Stage stage = parse_args(
        argc, argv, filename, target_file, include_dirs, diagnostic_files
    );

    try {
        return do_compile(
            stage, filename, target_file, include_dirs, diagnostic_files
        );
    } catch (const helpers::assertion_error &e) {
        std::cerr << e.what() << std::endl;
        e.trace().print(std::cerr);
        return 1;
    }
}
