#pragma once
#include <stdint.h>

// Typed host state, independent of command encodings.
typedef enum NxMlnFactor {
    NX_FACTOR_ZERO, NX_FACTOR_ONE,
    NX_FACTOR_SRC_ALPHA, NX_FACTOR_INV_SRC_ALPHA,
    NX_FACTOR_DST_ALPHA, NX_FACTOR_INV_DST_ALPHA,
    NX_FACTOR_SRC_COLOR, NX_FACTOR_INV_SRC_COLOR,
    NX_FACTOR_DST_COLOR, NX_FACTOR_INV_DST_COLOR,
    NX_FACTOR_CONSTANT_COLOR, NX_FACTOR_INV_CONSTANT_COLOR,
    NX_FACTOR_CONSTANT_ALPHA, NX_FACTOR_INV_CONSTANT_ALPHA
} NxMlnFactor;
typedef enum NxMlnEquation {
    NX_BLEND_ADD, NX_BLEND_MIN, NX_BLEND_MAX, NX_BLEND_SUB, NX_BLEND_REVERSE_SUB
} NxMlnEquation;
typedef enum NxMlnDepthMode {
    NX_DEPTH_INHERIT, NX_DEPTH_DISABLED, NX_DEPTH_READ, NX_DEPTH_READ_WRITE
} NxMlnDepthMode;
typedef enum NxMlnComparison {
    NX_TEST_LESS, NX_TEST_LEQUAL, NX_TEST_GREATER, NX_TEST_GEQUAL,
    NX_TEST_EQUAL, NX_TEST_NOT_EQUAL, NX_TEST_ALWAYS, NX_TEST_NEVER
} NxMlnComparison;
typedef struct NxMlnBlend {
    uint32_t enabled, masked; // disabled channels use R=1, G=2, B=4, A=8
    NxMlnFactor srcColor, dstColor, srcAlpha, dstAlpha;
    NxMlnEquation rgb, alpha;
    NxMlnDepthMode depth;
    NxMlnComparison compare;
} NxMlnBlend;
