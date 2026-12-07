#include "contract/type_info.hpp"
#include "tools/macro_template.hpp"

#include <string>
#include <utility>

namespace contract {

void object_type::insert_pointer(bool is_const) {
    mods.push_back({.kind = modifier::Kind::Pointer, .is_const = is_const});
}

void object_type::insert_array(size_t count) {
    mods.push_back(
        {.kind = modifier::Kind::Array, .count = count, .is_const = false}
    );
}

const object_type &object_type::return_type(const TypeTable &tb) const {
    DEBUG_ASSERT(is_function(tb));
    return tb.get(type_id).return_type;
}

size_t object_type::size_of(const TypeTable &tb) const noexcept {
    size_t sz = tb.get(type_id).size;
    for (const auto &m : mods) {
        switch (m.kind) {
        case modifier::Kind::Pointer: sz = sizeof(void *); break;
        case modifier::Kind::Array: sz *= m.count; break;
        }
    }
    return sz;
}

size_t object_type::field_offset(
    const TypeTable &tb, size_t index
) const noexcept(!DEBUG_MODE) {
    DEBUG_ASSERT(is_struct(tb));
    const type_info &info = tb.get(type_id);
    DEBUG_ASSERT(index < info.fields.size());
    return info.fields[index].offset;
}

size_t object_type::align_of(const TypeTable &tb) const noexcept {
    size_t a = tb.get(type_id).align;
    for (const auto &m : mods) {
        switch (m.kind) {
        case modifier::Kind::Pointer: a = alignof(void *); break;
        case modifier::Kind::Array: break;
        }
    }
    return a;
}

bool type_info::add_field(
    const std::string &fname, const object_type &ftype, const TypeTable &tb
) {
    for (const auto &f : fields)
        if (f.name == fname) return false;

    size_t f_size = ftype.size_of(tb);
    size_t f_align = ftype.align_of(tb);

    size_t offset = size;
    if (!is_packed && f_align > 1) {
        size_t rem = offset % f_align;
        if (rem) offset += f_align - rem;
    }

    fields.push_back({
        .type = ftype,
        .name = fname,
        .offset = offset,
        .size = f_size,
    });

    size = offset + f_size;
    if (!is_packed && f_align > align) align = f_align;
    return true;
}

void type_info::update_size() {
    if (!is_packed && align > 1) {
        size_t rem = size % align;
        if (rem) size += align - rem;
    }
    if (size == 0) size = 1;
}

bool object_type::is_function(const TypeTable &tb) const noexcept {
    return mods.empty() && tb.get(type_id).is_function;
}

bool object_type::is_pointer(const TypeTable &tb) const noexcept {
    return !mods.empty() && mods.back().kind == modifier::Kind::Pointer;
}

bool object_type::is_array(const TypeTable &tb) const noexcept {
    return !mods.empty() && mods.back().kind == modifier::Kind::Array;
}

bool object_type::is_integer(const TypeTable &tb) const noexcept {
    return mods.empty() && tb.get(type_id).is_integral;
}

bool object_type::is_void(const TypeTable &tb) const noexcept {
    static const unsigned void_type_id = tb.get_id("void_t");
    return mods.empty() && type_id == void_type_id;
}

bool object_type::is_struct(const TypeTable &tb) const noexcept {
    return mods.empty() && tb.get(type_id).is_struct;
}

object_type type_info::make_type() const {
    return object_type{.type_id = this->type_id};
}

bool object_type::is_const(const TypeTable &tb) const noexcept {
    const type_info &ti = tb.get(type_id);
    if (is_struct(tb)) {
        for (auto &field : ti.fields)
            if (field.type.is_const(tb)) return true;
    }
    if (is_function(tb)) return true;
    if (mods.empty()) return _is_const;
    if (mods.back().kind == object_type::modifier::Kind::Array)
        return pointee_type(tb).is_const(tb);
    return mods.back().is_const;
}

object_type object_type::pointee_type(const TypeTable &tb) const {
    DEBUG_ASSERT(is_pointer(tb) || is_array(tb));
    object_type tp = *this;
    tp.mods.pop_back();
    return tp;
}

object_type object_type::as_const(const TypeTable &tb) const {
    object_type tp = *this;
    if (tp.mods.empty()) tp._is_const = true;
    else if (is_pointer(tb)) tp.mods.back().is_const = true;
    else {
        // if it is array, then add const to it's element
        auto arr_mod = tp.mods.back();
        tp = pointee_type(tb).as_const(tb);
        tp.mods.push_back(arr_mod);
    }
    return tp;
}

std::string type_info::repr(const TypeTable &tb) const {
    if (is_function) {
        std::string res = return_type.repr(tb) + "(";
        for (size_t i = 0; i < fields.size(); ++i) {
            if (i) res += ", ";
            res += fields[i].type.repr(tb);
        }
        res += ")";
        return res;
    }

    return std::string(name);
}

std::string object_type::repr(const TypeTable &tb) const {
    const type_info &ti = tb.get(type_id);
    std::string res = ti.repr(tb);

    if (_is_const) res += " const";

    for (auto mod : mods) {
        switch (mod.kind) {
        case modifier::Kind::Pointer: res += " *"; break;
        case modifier::Kind::Array:
            res += " [" + std::to_string(mod.count) + "]";
            break;
        }
        if (mod.is_const) res += " const";
    }

    return res;
}

TypeTable::TypeTable() noexcept {
    insert_basic_type("uint64_t", 8, false);
    insert_basic_type("uint32_t", 4, false);
    insert_basic_type("uint16_t", 2, false);
    insert_basic_type("uint8_t", 1, false);
    insert_basic_type("int64_t", 8, true);
    insert_basic_type("int32_t", 4, true);
    insert_basic_type("int16_t", 2, true);
    insert_basic_type("int8_t", 1, true);
    insert_basic_type("bool_t", 1, false);
    insert_basic_type("void_t", 1, false);
}

unsigned TypeTable::insert_type(type_info &&type) {
    unsigned idx = types.size();

    // first emplace name into mapping, type stores reference into it
    auto it = mapping.emplace(type.name, idx);
    const std::string &name = it.first->first;

    // then move the type and update it's fields
    types.push_back(std::move(type));
    types.back().type_id = idx;
    types.back().name = name;

    return idx;
}

bool TypeTable::has_type(std::string_view sv) const {
    return mapping.count(sv);
}

unsigned TypeTable::get_id(std::string_view sv) const {
    auto it = mapping.find(sv);
    if (it == mapping.end()) {
        throw std::runtime_error("type not found: " + std::string(sv));
    }
    return it->second;
}

type_info &TypeTable::get(std::string_view sv) { return types[get_id(sv)]; }

const type_info &TypeTable::get(std::string_view sv) const {
    return types[get_id(sv)];
}

type_info &TypeTable::get(unsigned idx) { return types[idx]; }

const type_info &TypeTable::get(unsigned idx) const { return types[idx]; }

void TypeTable::insert_basic_type(
    std::string_view name, size_t size, bool is_signed
) {
    insert_type(
        {.name = name,
         .size = size,
         .align = (uint8_t)size,
         .is_signed = is_signed,
         .is_integral = name != "void_t"}
    );
}

}; // namespace contract
