#pragma once

#include <ostream>

#include "contract/mir/mir.hpp"

namespace backend {

// Interface of a target-platform code generator.
class TargetBackend {
  public:
    virtual ~TargetBackend() = default;

    // initialize the backend from the MIR translation unit.
    virtual void load(const contract::mir::TranslationUnit &unit) = 0;

    // allocate registers and stack slots in compliance with the target ABI.
    virtual void allocate_registers() = 0;

    // generate the target code from the backend-specific IR.
    virtual void generate(std::ostream &out) = 0;
};

}; // namespace backend
