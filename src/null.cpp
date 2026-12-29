#include <nvn2maleoon/commands.hpp>

namespace nvn2maleoon {
Status NullBackend::begin(const NxMlnTargetPass&) {
    if (open_) return NX_MLN_BUSY;
    pending_ = {};
    open_ = true;
    return NX_MLN_OK;
}
Status NullBackend::barrier() {
    if (!open_ || !pending_.draws) return NX_MLN_BAD_STATE;
    ++pending_.barriers;
    return NX_MLN_OK;
}
Status NullBackend::draw(const NxMlnDraw& d, const NxMlnRasterState&, const NxMlnSeedBatch& b) {
    if (!open_) return NX_MLN_BAD_STATE;
    if (b.valueCount && !b.values) return NX_MLN_BAD_ARGUMENT;
    for (size_t i = 0; i < b.valueCount; ++i) pending_.uniformBytes += b.values[i].byteCount;
    ++pending_.draws;
    pending_.indexed += d.indexBuffer != 0;
    return NX_MLN_OK;
}
Status NullBackend::commit(uint64_t& ticket) {
    ticket = 0;
    if (!open_ || !pending_.draws || completed_ == UINT64_MAX) return NX_MLN_BAD_STATE;
    published_ = pending_;
    open_ = false;
    ticket = ++completed_;
    return NX_MLN_OK;
}
void NullBackend::cancel() noexcept {
    pending_ = {};
    open_ = false;
}
Status NullBackend::wait(uint64_t ticket, uint64_t) {
    return ticket && ticket <= completed_ ? NX_MLN_OK : NX_MLN_BAD_STATE;
}
} // namespace nvn2maleoon
