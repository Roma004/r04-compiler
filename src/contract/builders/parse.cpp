#include <filesystem>
#include <iostream>
#include <memory>
#include <stdexcept>

#include "contract/builders.hpp"
#include "frontend/parser/context.hpp"

namespace contract {

using namespace frontend;

std::unique_ptr<parser::ParserContext> parse(
    const std::string &filename, const std::vector<std::string> &include_dirs
) {
    // The entry file is the first one whose parsing has been started, and the
    // relative `#include` paths are resolved against its directory.
    auto entry =
        parser::resolve_source(filename, std::filesystem::current_path());
    auto input = parser::read_source(entry);
    if (!input) throw std::runtime_error("can not open file: " + filename);

    auto ctx = std::make_unique<parser::ParserContext>(*input);
    ctx->parsed_files.push_back(entry.string());
    ctx->src_map.filename = ctx->parsed_files.back();
    ctx->include_dir = entry.parent_path();

    // Store the `-I` directories as absolute paths so that they stay valid
    // while the parser descends into other directories.
    for (const auto &dir : include_dirs)
        ctx->include_dirs.push_back(
            parser::resolve_source(dir, std::filesystem::current_path())
        );
    if (!ctx->parse()) {
        std::cerr << "Invalid input!" << std::endl;
        return nullptr;
    }
    return ctx;
}

}; // namespace contract