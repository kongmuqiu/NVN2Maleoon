#ifndef NX_MLN_BINDINGS_H
#define NX_MLN_BINDINGS_H
#include "nx_mln_seed_bindings.h"
#include "nx_mln_storage.h"
#ifdef __cplusplus
extern "C" {
#endif

/* Same graphics owner as nx_mln_draw. A layout is consumed by the next
 * program creation. Values are frozen and consumed by the next draw. Failed
 * staging clears previous pending input so stale resources cannot be reused. */
NxMlnStatus nx_mln_stage_layout(NxMlnRenderer*,const NxMlnSeedBatch*);
NxMlnStatus nx_mln_stage_values(NxMlnRenderer*,const NxMlnSeedBatch*);

/* Uniform bytes are copied by the renderer. All other resource types need
 * a native resource provider with verified ownership and generation. The
 * provider retains its references through the completion call to release.
 * Never infer GPU objects from application addresses or descriptor indices. */
struct OotMlnPoolWrite;
/* A compute-only writable lease owns a private one-level 2D image. The
 * queue exports its texels at the end of the same submission. pack must
 * prepare, but never publish, one logical write valid until release. */
typedef struct NxMlnImageExport {
    struct MlnResource_T* image;
    uint32_t width,height,pixelBytes;
    NxMlnStatus (*pack)(void*,const void*,size_t,struct OotMlnPoolWrite*);
    uint32_t nativeFormat;
    /* Optional for a full transfer destination with a sampled view.
     * The provider owns this zero-initialized field until release. A nonzero
     * stamp means the shader layout, host write and movie step all completed. */
#ifdef __cplusplus
    uint64_t* samplePublication=nullptr;
#else
    uint64_t* samplePublication;
#endif
} NxMlnImageExport;
typedef struct NxMlnResourceLease {
    struct MlnResource_T* buffer;
    struct MlnResourceView_T* view;
    struct MlnSampler_T* sampler;
    uint64_t offset,range;
    uint32_t generalLayout;
    void* token;
    const NxMlnImageExport* imageExport;
} NxMlnResourceLease;
typedef NxMlnStatus (*NxMlnAcquireResource)(void*,const NxMlnSeedValue*,NxMlnResourceLease*);
typedef void (*NxMlnReleaseResource)(void*,NxMlnResourceLease*,int completed);
/* Called with all frame leases live, only after checking the real queue
 * counter. Publish every storage write as one transaction or none. */
typedef NxMlnStatus (*NxMlnFinishResources)(void*);
typedef struct NxMlnResourceProvider {
    void* user;
    NxMlnAcquireResource acquire;
    NxMlnReleaseResource release;
    NxMlnFinishResources finish;
    /* Optional compute-provider entry for a full, one-level movie blit.
     * A successful lease is private, initially UNDEFINED. It can only be
     * published for sampling after successful export and completion. */
#ifdef __cplusplus
    NxMlnAcquireResource acquireBlitTarget=nullptr;
#else
    NxMlnAcquireResource acquireBlitTarget;
#endif
} NxMlnResourceProvider;
/* Passing NULL clears a provider. Change only after all work has completed. */
NxMlnStatus nx_mln_set_resource_provider(NxMlnRenderer*,const NxMlnResourceProvider*);
#ifdef __cplusplus
}
#endif
#endif
