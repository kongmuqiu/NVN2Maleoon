#include <nvn2maleoon/commands.hpp>
#include "nx_mln_bindings.h"

namespace nvn2maleoon {
Status MaleoonBackend::begin(const NxMlnTargetPass& pass) {
    if (!renderer_) return NX_MLN_BAD_ARGUMENT;
    return nx_mln_begin_target(renderer_, &pass);
}
Status MaleoonBackend::barrier() {
    return nx_mln_graphics_barrier(renderer_);
}
Status MaleoonBackend::draw(const NxMlnDraw& draw, const NxMlnRasterState& raster,
                           const NxMlnSeedBatch& batch) {
    Status rc = NX_MLN_OK;
    if (batch.slotCount) rc = nx_mln_stage_values(renderer_, &batch);
    if (rc == NX_MLN_OK) rc = nx_mln_stage_raster(renderer_, &raster);
    return rc == NX_MLN_OK ? nx_mln_draw(renderer_, &draw) : rc;
}
Status MaleoonBackend::commit(uint64_t& ticket) {
    return nx_mln_commit(renderer_, &ticket);
}
void MaleoonBackend::cancel() noexcept {
    nx_mln_cancel(renderer_);
}
Status MaleoonBackend::wait(uint64_t ticket, uint64_t timeoutNs) {
    return nx_mln_wait(renderer_, ticket, timeoutNs);
}
} // namespace nvn2maleoon
