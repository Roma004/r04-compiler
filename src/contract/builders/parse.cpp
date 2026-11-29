#include <fstream>
#include <iostream>
#include <memory>
#include <regex>
#include <stdexcept>

#include "contract/builders.hpp"
#include "frontend/parser/context.hpp"

namespace contract {

using namespace frontend;

std::unique_ptr<parser::ParserContext> parse(const std::string &filename) {
    std::ifstream fin;

    fin.open(filename);
    if (!fin) throw std::runtime_error("can not open file: " + filename);

    static const std::regex re(R"(//[^\n]*)");

    std::string input;
    std::string rd;
    while (std::getline(fin, rd))
        input += std::regex_replace(rd, re, "") + '\n';

    auto ctx = std::make_unique<parser::ParserContext>(input);
    if (!ctx->parse()) {
        std::cerr << "Invalid input!" << std::endl;
        return nullptr;
    }
    return ctx;
}

}; // namespace contract