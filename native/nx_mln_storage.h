#pragma once
#include "nx_mln_seed_bindings.h"

/* The translated shader adds the low address bits relative to the aligned
 * origin. Never read those preceding bytes from application memory. The
 * resident allocation is prefixed with zeros and the descriptor exposes
 * the entire allocation. Only length bytes at offset prefix are live. */
typedef struct NxMlnStorageSpan {
    size_t prefix,length,allocation;
} NxMlnStorageSpan;

static inline NxMlnStatus nx_mln_storage_span(const NxMlnSeedValue* v,uint64_t limit,NxMlnStorageSpan* out) {
    if (!out) return NX_MLN_BAD_ARGUMENT;
    out->prefix=out->length=out->allocation=0;
    if (!v || v->type!=NX_SEED_STORAGE || !v->address || !v->range ||
        v->address>UINT64_MAX-v->range || v->range>SIZE_MAX) return NX_MLN_BAD_ARGUMENT;
    const uint32_t align=v->storageAlignment;
    if (align>4096 || (align&(align-1u))) return NX_MLN_BAD_ARGUMENT;
    const size_t prefix=align?(size_t)(v->address&(align-1u)):0;
    if (v->range>limit || prefix>limit-v->range || prefix>SIZE_MAX-v->range) return NX_MLN_BAD_ARGUMENT;
    out->prefix=prefix;
    out->length=(size_t)v->range;
    out->allocation=out->length+prefix;
    return NX_MLN_OK;
}
