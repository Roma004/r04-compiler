#pragma once

#include <cstddef>
#include <cstdint>
#include <ostream>
#include <string>
#include <vector>

#include "backend/backend.hpp"

namespace backend {

namespace detail {

// Physical frame location assigned to every virtual register of a function.
// The virtual register with id `r` lives at `slots[r - FIRST_VREG]`.
struct function_layout {
    int32_t slot_base = 0;
    int32_t frame_size = 0;
    // Frame slot holding the address the caller allocated for a result that
    // does not fit into a register.
    int32_t sret_slot = 0;
    std::vector<int32_t> slots;
};

// Backend-specific intermediate representation of a single function.
struct function_state {
    std::string prefix;
    std::string fn_symbol;
    // Number of virtual registers used by the function.
    unsigned used = 0;
    // Result of the register-allocation stage.
    function_layout layout;
};

}; // namespace detail

// Backend for the vm64_16 virtual machine; see lib/vm/include/vm/vm64_16.hpp
// for the instruction set and the calling convention.
class Vm64_16 final : public TargetBackend {
  public:
    // Stage 1: initialize the per-function IR and the data/bss layout.
    void load(const contract::lir::TranslationUnit &unit) override;

    // Stage 2: assign a frame slot to every virtual register of every
    // function, following the vm64_16 calling convention.
    void allocate_registers() override;

    // Stage 3: lower the per-function IR to vm64_16 instructions and write the
    // target C++ source.
    void generate(std::ostream &out) override;

  private:
    void layout_globals();
    void
    assign_initializer(const contract::lir::GlobalObject &global, size_t base);
    void emit_sections(std::ostream &out) const;
    void emit_entry_point(std::ostream &out);
    void emit_driver(std::ostream &out) const;

    const contract::lir::TranslationUnit *unit = nullptr;
    std::vector<detail::function_state> functions;
    std::vector<uint8_t> data;
    size_t bss_size = 0;
    bool has_main = false;
};

}; // namespace backend
