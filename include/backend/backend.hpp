#pragma once

#include <ostream>

#include "contract/lir/lir.hpp"

namespace backend {

// Interface of a target-platform code generator.
//
// Generation is split into consecutive stages so that a backend may keep the
// result of one stage as its own intermediate representation and inspect or
// rework it before the next stage runs:
//
//   1. `load`               - read the platform-independent LIR;
//   2. `allocate_registers` - assign physical locations according to the ABI;
//   3. `generate`           - emit the target code from the backend-specific
//                             intermediate representation.
//
// A concrete backend is selected where the code is generated, for instance:
//
//    backend::Vm64_16 target;
//    target.load(unit);
//    target.allocate_registers();
//    target.generate(out);
class TargetBackend {
  public:
    virtual ~TargetBackend() = default;

    // Stage 1: initialize the backend from the LIR translation unit.
    virtual void load(const contract::lir::TranslationUnit &unit) = 0;

    // Stage 2: allocate registers and stack slots in compliance with the
    // target ABI.
    virtual void allocate_registers() = 0;

    // Stage 3: generate the target code from the backend-specific IR.
    virtual void generate(std::ostream &out) = 0;
};

}; // namespace backend
