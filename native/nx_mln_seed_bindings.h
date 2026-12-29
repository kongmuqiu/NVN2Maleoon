#ifndef NX_MLN_SEED_BINDINGS_H
#define NX_MLN_SEED_BINDINGS_H
#include "nx_mln_adapter.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Numeric types are offline descriptor codes. Convert them explicitly at
 * the native API boundary, never by casting an unvalidated enum value. */
typedef enum NxMlnSeedType {
    NX_SEED_SAMPLER=0, NX_SEED_COMBINED=1, NX_SEED_TEXTURE=2, NX_SEED_IMAGE=3,
    NX_SEED_UNIFORM_TEXEL=4, NX_SEED_STORAGE_TEXEL=5, NX_SEED_UNIFORM=6, NX_SEED_STORAGE=7
} NxMlnSeedType;
typedef struct NxMlnSeedSlot {
    uint32_t set,binding,type,count,stageMask,minBytes,write;
} NxMlnSeedSlot;
typedef struct NxMlnSeedValue {
    uint32_t set,binding,element,type,stageMask,write;
    const void* bytes;
    size_t byteCount;
    uint64_t address,range;
    uint32_t texture,sampler;
    uint64_t textureGeneration,samplerGeneration;
    int32_t target,integer;
    /* Translation convention, not a device buffer alignment. The address
     * and range always denote the original, bounded logical interval. */
    uint32_t storageAlignment;
    uint32_t globalKind; /* driver-owned range table or write log, zero for ordinary resources */
} NxMlnSeedValue;
typedef struct NxMlnSeedBatch {
    const NxMlnSeedSlot* slots;
    size_t slotCount;
    const NxMlnSeedValue* values;
    size_t valueCount;
} NxMlnSeedBatch;
#ifdef __cplusplus
}
#endif
#endif
