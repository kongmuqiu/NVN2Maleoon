#ifndef NX_MLN_VERTICES_H
#define NX_MLN_VERTICES_H
#include "nx_mln_adapter.h"
#ifdef __cplusplus
extern "C" {
#endif

/* Each element's format is one of the NxMlnFormat constants. */
enum { NX_MLN_VERTEX_SLOTS=16 };
typedef struct NxMlnVertexElement { uint32_t format,stream,offset; } NxMlnVertexElement;
typedef struct NxMlnVertexStep { uint32_t stride,divisor; } NxMlnVertexStep;
typedef struct NxMlnVertexLayout {
    uint32_t attributes,streams;
    NxMlnVertexElement attribute[NX_MLN_VERTEX_SLOTS]; /* indexed by shader location */
    NxMlnVertexStep step[NX_MLN_VERTEX_SLOTS];        /* indexed by original stream */
} NxMlnVertexLayout;
typedef struct NxMlnVertexRange {
    NxMlnId buffer;
    uint64_t offset,bytes;
} NxMlnVertexRange;
typedef struct NxMlnVertexBindings {
    uint32_t mask;
    NxMlnVertexRange range[NX_MLN_VERTEX_SLOTS];
} NxMlnVertexBindings;

/* Width of one encoded attribute. This reports encoding size only. */
uint32_t nx_mln_vertex_bytes(uint32_t format);
NxMlnStatus nx_mln_base_layout(const NxMlnRenderer*,NxMlnLayout* out);
NxMlnStatus nx_mln_program_vertices(NxMlnRenderer*,const NxMlnProgramDesc*,
                                   const NxMlnVertexLayout*,NxMlnId* out);
NxMlnStatus nx_mln_draw_vertices(NxMlnRenderer*,const NxMlnDraw*,
                                const NxMlnVertexLayout*,const NxMlnVertexBindings*);
#ifdef __cplusplus
}
#endif
#endif
