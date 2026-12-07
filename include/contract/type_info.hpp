#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "tools/macro_template.hpp"

namespace contract {

class TypeTable;

/**
 * type of node with const, pointer and array extensions
 *
 * Modifiers are stored from the innermost one to the outermost one, so
 * `uint32_t *[5][3]` is an array of three arrays of five pointers to
 * `uint32_t`. `const` is stored on the level of the object it qualifies:
 * `is_const` for the base type, `modifier::is_const` for pointers and arrays.
 */
struct object_type {
    struct modifier {
        enum class Kind : uint8_t { Pointer, Array };
        Kind kind = Kind::Pointer;
        uint64_t count = 0;
        bool is_const = false;
    };

    std::vector<modifier> mods;
    unsigned type_id = 0;
    bool _is_const = false;

    /** put a pointer on top of the current type */
    void insert_pointer(bool is_const);

    /** put an array on top of the current type */
    void insert_array(size_t count);

    bool is_function(const TypeTable &tb) const noexcept;
    bool is_pointer(const TypeTable &tb) const noexcept;
    bool is_array(const TypeTable &tb) const noexcept;
    bool is_integer(const TypeTable &tb) const noexcept;
    bool is_void(const TypeTable &tb) const noexcept;
    bool is_struct(const TypeTable &tb) const noexcept;
    bool is_const(const TypeTable &tb) const noexcept;

    bool is_aggregate(const TypeTable &tb) const noexcept {
        return is_array(tb) || is_struct(tb);
    }

    const object_type &return_type(const TypeTable &tb) const;
    object_type pointee_type(const TypeTable &tb) const;
    object_type as_const(const TypeTable &tb) const;

    size_t size_of(const TypeTable &tb) const noexcept;
    size_t align_of(const TypeTable &tb) const noexcept;

    /** offset of the `index`-th field of a struct type */
    size_t
    field_offset(const TypeTable &tb, size_t index) const noexcept(!DEBUG_MODE);

    std::string repr(const TypeTable &tb) const;
    std::string typestr(const TypeTable &tb) const;
};

/** basic in-language type */
struct type_info {
    struct field {
        object_type type;
        std::string name;
        size_t offset = 0;
        size_t size = 0;
    };

    std::string_view name;
    std::vector<field> fields = {};
    object_type return_type;
    size_t size = 0;
    unsigned type_id = 0;
    uint8_t align = 1;
    struct {
        bool is_signed  : 1 = false;
        bool is_integral: 1 = false;
        bool is_packed  : 1 = false;
        bool is_function: 1 = false;
        bool is_struct  : 1 = false;
    };

    bool add_field(
        const std::string &name, const object_type &type, const TypeTable &tb
    );

    void update_size();

    object_type make_type() const;

    std::string repr(const TypeTable &tb) const;
};

class TypeTable {
  public:
    TypeTable() noexcept;

    unsigned insert_type(type_info &&type);

    bool has_type(std::string_view sv) const;

    unsigned get_id(std::string_view sv) const;

    type_info &get(std::string_view sv);
    const type_info &get(std::string_view sv) const;
    type_info &get(unsigned idx);
    const type_info &get(unsigned idx) const;

  private:
    std::vector<type_info> types;
    helpers::string_map<unsigned> mapping;

    void insert_basic_type(std::string_view name, size_t size, bool is_signed);
};

}; // namespace contract