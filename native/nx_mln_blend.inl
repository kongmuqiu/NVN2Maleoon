// Keep the mapping explicit. Defaults come from the layout selected at open.
static bool sameBlend(const NxMlnBlend& a,const NxMlnBlend& b) {
    return a.enabled==b.enabled && a.masked==b.masked && a.depth==b.depth &&
        a.compare==b.compare && a.srcColor==b.srcColor && a.srcAlpha==b.srcAlpha &&
        a.dstColor==b.dstColor && a.dstAlpha==b.dstAlpha && a.rgb==b.rgb && a.alpha==b.alpha;
}
static NxMlnStatus buildAttachments(RasterVariant& v,const Program& p,
                                    const NxMlnBlend& b,MlnFormat depthFormat) {
    constexpr MlnBlendFactor factors[]={
        MLN_BLEND_FACTOR_ZERO, MLN_BLEND_FACTOR_ONE,
        MLN_BLEND_FACTOR_SRC_ALPHA, MLN_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
        MLN_BLEND_FACTOR_DST_ALPHA, MLN_BLEND_FACTOR_ONE_MINUS_DST_ALPHA,
        MLN_BLEND_FACTOR_SRC_COLOR, MLN_BLEND_FACTOR_ONE_MINUS_SRC_COLOR,
        MLN_BLEND_FACTOR_DST_COLOR, MLN_BLEND_FACTOR_ONE_MINUS_DST_COLOR,
        MLN_BLEND_FACTOR_CONSTANT_COLOR, MLN_BLEND_FACTOR_ONE_MINUS_CONSTANT_COLOR,
        MLN_BLEND_FACTOR_CONSTANT_ALPHA, MLN_BLEND_FACTOR_ONE_MINUS_CONSTANT_ALPHA};
    constexpr MlnBlendOp equations[]={MLN_BLEND_OP_ADD,MLN_BLEND_OP_MIN,MLN_BLEND_OP_MAX,
        MLN_BLEND_OP_SUBTRACT,MLN_BLEND_OP_REVERSE_SUBTRACT};
    constexpr MlnCompareOp comparisons[]={MLN_COMPARE_OP_LESS,MLN_COMPARE_OP_LESS_OR_EQUAL,
        MLN_COMPARE_OP_GREATER,MLN_COMPARE_OP_GREATER_OR_EQUAL,MLN_COMPARE_OP_EQUAL,
        MLN_COMPARE_OP_NOT_EQUAL,MLN_COMPARE_OP_ALWAYS,MLN_COMPARE_OP_NEVER};
    if (b.enabled>1 || b.masked>15 || unsigned(b.depth)>NX_DEPTH_READ_WRITE ||
        unsigned(b.compare)>NX_TEST_NEVER) return NX_MLN_BAD_ARGUMENT;
    v.paint=p.paint;
    v.blend=p.blend;
    v.blend.attachments=&v.paint;
    v.paint.colorWriteMask=15u&~b.masked;
    v.paint.blendEnable=b.enabled;
    if (b.enabled) {
        for (auto factor:{b.srcColor,b.dstColor,b.srcAlpha,b.dstAlpha})
            if (unsigned(factor)>NX_FACTOR_INV_CONSTANT_ALPHA) return NX_MLN_BAD_ARGUMENT;
        if (unsigned(b.rgb)>NX_BLEND_REVERSE_SUB || unsigned(b.alpha)>NX_BLEND_REVERSE_SUB)
            return NX_MLN_BAD_ARGUMENT;
        v.paint.srcColorBlendFactor=factors[b.srcColor];
        v.paint.dstColorBlendFactor=factors[b.dstColor];
        v.paint.srcAlphaBlendFactor=factors[b.srcAlpha];
        v.paint.dstAlphaBlendFactor=factors[b.dstAlpha];
        v.paint.colorBlendOp=equations[b.rgb];
        v.paint.alphaBlendOp=equations[b.alpha];
    }
    v.depth=p.depth;
    if (b.depth!=NX_DEPTH_INHERIT && depthFormat!=MLN_FORMAT_UNDEFINED) {
        v.depth.depthTestEnable=b.depth!=NX_DEPTH_DISABLED;
        v.depth.depthWriteEnable=b.depth==NX_DEPTH_READ_WRITE;
        v.depth.depthCompareOp=comparisons[b.compare];
    }
    return NX_MLN_OK;
}
