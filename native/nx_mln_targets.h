#ifndef NX_MLN_TARGETS_H
#define NX_MLN_TARGETS_H
#include "nx_mln_adapter.h"

#ifdef __cplusplus
extern "C" {
#endif

/* A named attachment becomes readable only after the native timeline
 * completes. All calls use the renderer owner thread. The lease is unique,
 * is released exactly once, and must survive the consuming GPU submission. */
typedef struct NxMlnTargetImage {
    uint64_t serial,version;
    uint32_t format,width,height,imageLayout,depth;
    NxMlnImage image;
    struct MlnResourceView_T* view;
    void* lease;
    uint32_t ordered; /* dependency on an earlier, sealed pass in this submission */
} NxMlnTargetImage;

/* BAD_ARGUMENT means no such target is known (or invalid arguments).
 * BUSY means a conflicting write, presentation or outstanding transition.
 * Other errors never authorize reading older CPU memory. */
NxMlnStatus nx_mln_target_acquire(NxMlnRenderer*,uint64_t serial,NxMlnTargetImage* out);
/* Only a read-only graphics descriptor callback may borrow a sealed prior
 * pass. The ordinary acquire path remains completion-gated everywhere. */
NxMlnStatus nx_mln_target_acquire_sample(NxMlnRenderer*,uint64_t serial,NxMlnTargetImage* out);
void nx_mln_target_release(NxMlnTargetImage*);
NxMlnStatus nx_mln_target_forget(NxMlnRenderer*,uint64_t serial);
/* Invoked only for an initial LOAD with no earlier pass or completed image
 * for that serial. Fill the full tightly packed native-format plane. */
typedef NxMlnStatus (*NxMlnTargetSource)(void*,uint64_t serial,uint32_t nativeFormat,
    uint32_t width,uint32_t height,void* linear,size_t bytes);
NxMlnStatus nx_mln_set_target_source(NxMlnRenderer*,NxMlnTargetSource,void* user);
/* Named render targets only. Pixel conformance fixtures default to eager
 * readback. An enabled renderer keeps images on the GPU until a CPU read.
 * The predicate identifies window textures needing TRANSFER_SRC for blit. */
typedef int (*NxMlnWindowTarget)(void*,uint64_t serial);
typedef struct NxMlnReadbackStats {
    uint64_t deferred,skippedBytes,downloads,downloadBytes,transitions,eager;
} NxMlnReadbackStats;
NxMlnStatus nx_mln_defer_readback(NxMlnRenderer*,int enabled,NxMlnWindowTarget,void* user);
NxMlnStatus nx_mln_readback_stats(NxMlnRenderer*,NxMlnReadbackStats*);
/* Opt in only when the window classifier and all sampled-image leases are
 * managed by this renderer. No LOAD or final visible result is discarded. */
typedef struct NxMlnStoreStats {
    uint64_t discardedColor,discardedDepth,discardedBytes;
    uint64_t keptRead,keptLoad,keptWindow,keptSideEffects,keptSegment;
} NxMlnStoreStats;
NxMlnStatus nx_mln_safe_stores(NxMlnRenderer*,int enabled);
NxMlnStatus nx_mln_store_stats(NxMlnRenderer*,NxMlnStoreStats*);
/* Recycle a completed, unleased offscreen allocation on a later clear.
 * Window serials and same-frame versions are always excluded. */
typedef struct NxMlnReuseStats {
    uint64_t color,depth,bytes,createdColor,createdDepth;
} NxMlnReuseStats;
NxMlnStatus nx_mln_reuse_targets(NxMlnRenderer*,int enabled);
NxMlnStatus nx_mln_reuse_stats(NxMlnRenderer*,NxMlnReuseStats*);
/* Version zero selects the current completed contents. */
NxMlnStatus nx_mln_target_read_rgba8(NxMlnRenderer*,uint64_t serial,uint64_t version,
    void* dst,size_t capacity,size_t rowPitch);
/* Exact native texels. The output never expands, clamps or tone-maps HDR
 * values. Match expectedFormat to the queried native MlnFormat value. */
NxMlnStatus nx_mln_target_read_raw(NxMlnRenderer*,uint64_t serial,uint64_t version,uint32_t expectedFormat,
    void* dst,size_t capacity,size_t rowPitch);
// sourceFormat is a public MlnFormat value. RGBA8 is the default color format.
NxMlnStatus nx_mln_target_format(uint32_t sourceFormat,uint32_t* nativeFormat,uint32_t* pixelBytes);
NxMlnStatus nx_mln_completed_format(NxMlnRenderer*,uint64_t ticket,uint32_t* nativeFormat);

typedef struct NxMlnTargetPass {
    uint64_t color,depth;
    uint32_t width,height;
    uint32_t flags;
    float clear[4],clearDepth;
} NxMlnTargetPass;
enum {
    NX_MLN_TARGET_CLEAR=1u, NX_MLN_TARGET_CLEAR_DEPTH=2u,
    NX_MLN_TARGET_BARRIER=4u, NX_MLN_TARGET_EXPLICIT_CLEAR=8u,
    /* Append to a recording without submitting or publishing the old pass.
     * One timeline ticket covers the complete ordered sequence. */
    NX_MLN_TARGET_NEXT=16u,
    /* A later backing-store write superseded the retained image. Keep
     * presentation ownership until begin, then import the current bytes. */
    NX_MLN_TARGET_RELOAD=32u, NX_MLN_TARGET_RELOAD_DEPTH=64u
};
NxMlnStatus nx_mln_begin_target(NxMlnRenderer*,const NxMlnTargetPass*);
NxMlnStatus nx_mln_begin_target_format(NxMlnRenderer*,const NxMlnTargetPass*,uint32_t sourceFormat);
/* A LOAD or transfer-source read can own a standalone layout change. A poll
 * only joins its existing graph. It cannot issue or replay another one. */
int nx_mln_target_transition_pending(const NxMlnRenderer*);
NxMlnStatus nx_mln_target_transition_wait(NxMlnRenderer*,uint64_t timeoutNs);

#ifdef __cplusplus
}
#endif
#endif
