#include <nvn2maleoon/device.hpp>
namespace nvn2maleoon::api {
Status nvnDeviceBuilderSetDefaults(DeviceBuilder& b) {
    b = {};
    return NX_MLN_OK;
}
Status nvnDeviceBuilderSetFlags(DeviceBuilder& b, uint32_t flags) {
    if (flags) return NX_MLN_UNSUPPORTED;
    b.flags = flags;
    return NX_MLN_OK;
}
Status nvnDeviceBuilderGetFlags(const DeviceBuilder& b, uint32_t& out) {
    out = b.flags;
    return NX_MLN_OK;
}
Status nvnDeviceInitialize(Device& d, const DeviceBuilder& b, Backend& backend) {
    if (b.flags) return NX_MLN_UNSUPPORTED;
    return detail::create(d,backend,b.flags);
}
Status nvnDeviceGetFlags(const Device& d, uint32_t& out) {
    if (!d) return NX_MLN_BAD_STATE;
    out = d->flags;
    return NX_MLN_OK;
}
Status nvnDeviceGetInteger(const Device& d, DeviceLimit name, uint32_t& out) {
    if (!d) return NX_MLN_BAD_STATE;
    switch (name) {
    case DeviceLimit::ColorAttachments:
    case DeviceLimit::InFlightPasses: out = 1; break;
    case DeviceLimit::VertexAttributes: out = 16; break;
    default: return NX_MLN_UNSUPPORTED;
    }
    return NX_MLN_OK;
}
Status nvnDeviceFinalize(Device& d) { return detail::release(d); }
} // namespace nvn2maleoon::api
