#include <nvn2maleoon/api.hpp>
#include <algorithm>
#include <iterator>

namespace nvn2maleoon::api {
struct RegisteredEntry {
    std::string_view name;
    EntryPoint entry;
    template<auto Function>
    static RegisteredEntry make(std::string_view name) {
        static constexpr auto pointer = Function;
        return {name,EntryPoint(&pointer)};
    }
};

namespace {
const auto& entries() {
    static const RegisteredEntry list[] = {
#define NVN2M_ENTRY(fn) RegisteredEntry::make<&fn>(#fn),
#include "entries.inl"
#undef NVN2M_ENTRY
    };
    return list;
}
} // namespace

size_t entryCount() noexcept { return std::size(entries()); }

std::string_view entryName(size_t index) noexcept {
    return index < entryCount() ? entries()[index].name : std::string_view{};
}

Status nvnDeviceGetProcAddress(const Device& d, std::string_view name, EntryPoint& out) {
    out = {};
    if (!d) return NX_MLN_BAD_STATE;
    if (name.empty() || name.find('\0') != std::string_view::npos) return NX_MLN_BAD_ARGUMENT;
    const auto& list = entries();
    const auto* it = std::lower_bound(std::begin(list),std::end(list),name,
        [](const RegisteredEntry& value, std::string_view key){ return value.name < key; });
    if (it == std::end(list) || it->name != name) return NX_MLN_UNSUPPORTED;
    out = it->entry;
    return NX_MLN_OK;
}
} // namespace nvn2maleoon::api
