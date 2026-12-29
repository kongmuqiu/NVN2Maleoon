#ifndef NX_MLN_RASTER_H
#define NX_MLN_RASTER_H
#include "nx_mln_adapter.h"
#include "nx_mln_blend.h"
#include "nx_mln_area.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef enum NxMlnTopology {
    NX_MLN_TRIANGLES=0, NX_MLN_POINTS, NX_MLN_LINES, NX_MLN_LINE_STRIP,
    NX_MLN_TRIANGLE_STRIP, NX_MLN_TRIANGLE_FAN
} NxMlnTopology;
static inline int nx_mln_valid_count(uint32_t topology,uint32_t count) {
    switch (topology) {
    case NX_MLN_POINTS: return count!=0;
    case NX_MLN_LINES: return count!=0 && !(count%2);
    case NX_MLN_LINE_STRIP: return count>=2;
    case NX_MLN_TRIANGLES: return count!=0 && !(count%3);
    case NX_MLN_TRIANGLE_STRIP: case NX_MLN_TRIANGLE_FAN: return count>=3;
    default: return 0;
    }
}
/* The zero initializer matches the native triangle-fill default. The
 * polygon-offset enable mask is the engine point/line/fill bit set. */
typedef struct NxMlnRasterState {
    float factor,units,clamp,blend[4];
    uint32_t depthClamp,offsetMask,cull,clockwise;
    uint32_t alphaCoverage;
    NxMlnBlend attachments;
    NxMlnArea area;
    uint32_t topology; /* NxMlnTopology */
} NxMlnRasterState;
/* Consume on the next draw during this frame only. */
NxMlnStatus nx_mln_stage_raster(NxMlnRenderer*,const NxMlnRasterState*);
#ifdef __cplusplus
}
#endif
#endif
