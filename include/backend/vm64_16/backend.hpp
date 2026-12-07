#pragma once

#include <cstdint>
#include <ostream>
#include <string>
#include <unordered_map>
#include <vector>

#include "backend/backend.hpp"

namespace backend::vm64_16 {

namespace detail {

// Physical frame location assigned to every virtual register of a function.
struct function_layout {
    std::unordered_map<unsigned, int32_t> slots;
    int32_t slot_base = 0;
    int32_t frame_size = 0;

    // Frame slot holding the address the caller allocated for a result that
    // does not fit into a register.
    int32_t sret_slot = 0;
};

// intermediate representation of a single function.
struct function_state {
    std::string prefix;
    std::string fn_symbol;

    // the function the state belongs to
    const contract::mir::Function *fn = nullptr;

    // result of register-allocation
    function_layout layout;
};

}; // namespace detail

using namespace contract;

class Vm64_16 final : public TargetBackend {
  public:
    void load(const mir::TranslationUnit &unit) override;
    void allocate_registers() override;
    void generate(std::ostream &out) override;

  private:
    void emit_globals(std::ostream &out) const;
    void
    emit_initializer(std::ostream &out, const mir::GlobalObject &global) const;
    void emit_entry_point(std::ostream &out);
    void emit_driver(std::ostream &out) const;

    const mir::TranslationUnit *unit = nullptr;
    std::vector<detail::function_state> functions;
    std::string entry_symbol;
    bool has_main = false;
};

}; // namespace backend::vm64_16
