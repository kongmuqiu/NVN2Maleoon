#pragma once
#include <nvn2maleoon/commands.hpp>

#include <memory>
#include <new>
#include <string>
#include <string_view>
#include <utility>

// The source interface uses C++ types owned by the host. Its names can be
// looked up at run time, but its values never overlay an external ABI.
namespace nvn2maleoon::api {
struct DeviceBuilder {
    uint32_t flags{};
};
struct DeviceContext {
    Backend& backend;
    const uint32_t flags;
    explicit DeviceContext(Backend& backend, uint32_t flags) : backend(backend), flags(flags) {}
};
using Device = std::shared_ptr<const DeviceContext>;

namespace detail {
template<class T, class... Args>
Status create(std::shared_ptr<T>& out, Args&&... args) {
    if (out) return NX_MLN_BAD_STATE;
    try {
        out = std::make_shared<T>(std::forward<Args>(args)...);
    } catch (const std::bad_alloc&) { return NX_MLN_NO_MEMORY; }
    return NX_MLN_OK;
}
template<class T>
Status release(std::shared_ptr<T>& h) {
    if (!h) return NX_MLN_BAD_STATE;
    if (h.use_count() != 1) return NX_MLN_BUSY;
    h.reset();
    return NX_MLN_OK;
}
template<class T>
Status label(const std::shared_ptr<T>& h, std::string_view text) {
    if (!h) return NX_MLN_BAD_STATE;
    if (text.size() > h->label.max_size()) return NX_MLN_BAD_ARGUMENT;
    try { h->label = text; }
    catch (const std::bad_alloc&) { return NX_MLN_NO_MEMORY; }
    return NX_MLN_OK;
}
inline bool inside(size_t total, size_t offset, size_t size) {
    return size != 0 && offset <= total && size <= total - offset;
}
} // namespace detail

enum class DeviceLimit { ColorAttachments, VertexAttributes, InFlightPasses };
Status nvnDeviceBuilderSetDefaults(DeviceBuilder&);
Status nvnDeviceBuilderSetFlags(DeviceBuilder&, uint32_t);
Status nvnDeviceBuilderGetFlags(const DeviceBuilder&, uint32_t& out);
Status nvnDeviceInitialize(Device&, const DeviceBuilder&, Backend&);
Status nvnDeviceGetFlags(const Device&, uint32_t& out);
Status nvnDeviceGetInteger(const Device&, DeviceLimit, uint32_t& out);
Status nvnDeviceFinalize(Device&);

// Lookups retain a pointer to a typed, immutable function pointer. A wrong
// requested signature never causes a call or a conversion between ABIs.
class EntryPoint {
    const void* storage_{};
    const void* type_{};
    template<class F> inline static unsigned char identity_{};
    friend struct RegisteredEntry;
    template<class F> explicit EntryPoint(F* const* address) :
        storage_(address), type_(&identity_<F>) {}
public:
    EntryPoint() = default;
    template<class F> F* get() const noexcept {
        if (type_ != &identity_<F>) return nullptr;
        return *static_cast<F* const*>(storage_);
    }
    explicit operator bool() const noexcept { return storage_ != nullptr; }
};
Status nvnDeviceGetProcAddress(const Device&, std::string_view name, EntryPoint& out);
size_t entryCount() noexcept;
std::string_view entryName(size_t index) noexcept;
} // namespace nvn2maleoon::api
