#pragma once
#include <stdint.h>

enum { NX_MLN_VIEWPORT=1u, NX_MLN_SCISSOR=2u, NX_MLN_DEPTH_RANGE=4u, NX_MLN_FLIP_Y=8u };
typedef struct NxMlnArea {
    uint32_t flags;
    float viewport[4], depth[2];
    int32_t scissor[4];
} NxMlnArea;
