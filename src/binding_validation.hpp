#pragma once
#include "nx_mln_storage.h"

namespace nvn2maleoon::detail {
// Scalar read-only bindings use the host provider for acquisition.
inline NxMlnStatus validateBinding(const NxMlnSeedSlot& slot, const NxMlnSeedValue& v) {
    if (slot.count != 1 || slot.write || slot.set > 1 || slot.binding == UINT32_MAX ||
        !slot.stageMask || (slot.stageMask & ~3u)) return NX_MLN_UNSUPPORTED;
    if (v.type != slot.type || v.write || v.set != slot.set || v.binding != slot.binding ||
        v.element || v.stageMask != slot.stageMask || v.globalKind) return NX_MLN_BAD_ARGUMENT;
    if (slot.type == NX_SEED_UNIFORM)
        return v.bytes && v.byteCount && v.byteCount <= 65536 && v.byteCount >= slot.minBytes
            ? NX_MLN_OK : NX_MLN_BAD_ARGUMENT;
    if (v.bytes || v.byteCount) return NX_MLN_BAD_ARGUMENT;
    if (slot.type == NX_SEED_STORAGE) {
        NxMlnStorageSpan span{};
        if (v.range < slot.minBytes) return NX_MLN_BAD_ARGUMENT;
        return nx_mln_storage_span(&v,SIZE_MAX,&span);
    }
    const bool image = slot.type == NX_SEED_COMBINED || slot.type == NX_SEED_TEXTURE ||
                       slot.type == NX_SEED_IMAGE;
    const bool sampler = slot.type == NX_SEED_COMBINED || slot.type == NX_SEED_SAMPLER;
    if (!image && !sampler) return NX_MLN_UNSUPPORTED;
    if (slot.minBytes || v.address || v.range || v.storageAlignment) return NX_MLN_BAD_ARGUMENT;
    if (image && (v.texture == UINT32_MAX || !v.textureGeneration)) return NX_MLN_BAD_ARGUMENT;
    if (sampler && (v.sampler == UINT32_MAX || !v.samplerGeneration)) return NX_MLN_BAD_ARGUMENT;
    return NX_MLN_OK;
}
} // namespace nvn2maleoon::detail
