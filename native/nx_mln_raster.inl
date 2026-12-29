// The public Maleoon ABI exposes depth clamp in the immutable rasterization
// state. A selector must include the vertex stream layout as well as the
// render program; sharing only by shader key would corrupt subsequent draws.
namespace {
#include "nx_mln_blend.inl"
#include "nx_mln_area.inl"
bool equalRaster(const NxMlnRasterState& a,const NxMlnRasterState& b) {
    return bool(a.area.flags)==bool(b.area.flags) && a.factor==b.factor && a.units==b.units && a.clamp==b.clamp &&
        a.depthClamp==b.depthClamp && a.offsetMask==b.offsetMask && a.cull==b.cull &&
        a.alphaCoverage==b.alphaCoverage && a.topology==b.topology &&
        a.clockwise==b.clockwise && std::equal(a.blend,a.blend+4,b.blend) &&
        sameBlend(a.attachments,b.attachments);

}
NxMlnStatus selectRaster(NxMlnRenderer& r,Program& p,const MlnVertexInputState* input,
                         Packet& packet,const NxMlnRasterState& state,MlnProgram& native) {
    constexpr MlnPrimitiveTopology modes[]={MLN_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,
        MLN_PRIMITIVE_TOPOLOGY_POINT_LIST,MLN_PRIMITIVE_TOPOLOGY_LINE_LIST,
        MLN_PRIMITIVE_TOPOLOGY_LINE_STRIP,MLN_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP,
        MLN_PRIMITIVE_TOPOLOGY_TRIANGLE_FAN};
    if (state.topology>NX_MLN_TRIANGLE_FAN) return NX_MLN_BAD_ARGUMENT;
    const uint32_t biasBit=state.topology==NX_MLN_POINTS?1u:
        (state.topology==NX_MLN_LINES || state.topology==NX_MLN_LINE_STRIP)?2u:4u;
    const bool fillBias=(state.offsetMask&biasBit)!=0;
    NxMlnRasterState key=state;
    key.offsetMask=fillBias?biasBit:0u;
    if (!fillBias) key.units=key.clamp=key.factor=0;
    const auto& active=*r.recording;
    const auto depth=active.depthWrite.plane()?MLN_FORMAT_D32_SFLOAT:p.output.depthAttachmentFormat;
    if (key.attachments.enabled>1 || key.attachments.masked>15) return NX_MLN_BAD_ARGUMENT;
    if (depth==MLN_FORMAT_UNDEFINED && key.attachments.depth>NX_DEPTH_DISABLED)
        return NX_MLN_BAD_STATE;

    const auto color=active.colorWrite.plane()?active.colorWrite.plane()->format:colorFormat;
    if (active.width==r.cfg.width && active.height==r.cfg.height && color==colorFormat &&
        depth==p.output.depthAttachmentFormat && equalRaster(key,NxMlnRasterState{})) return NX_MLN_OK;
    unsigned count=0;
    RasterVariant* selected=nullptr;
    for (auto* item=p.rasterVariants.get();item;item=item->next.get(),++count) {
        if (item->state.vertexInputState==input && item->color==color && depth==item->output.depthAttachmentFormat &&
            item->bounds.size.width==active.width && item->bounds.size.height==active.height &&
            equalRaster(key,item->key)) {selected=item;break;}
    }
    if (!selected) {
        constexpr MlnCullModeFlags culls[]={MLN_CULL_MODE_NONE_BIT,MLN_CULL_MODE_FRONT_BIT,
            MLN_CULL_MODE_BACK_BIT,MLN_CULL_MODE_FRONT_AND_BACK_BIT};
        auto v=std::unique_ptr<RasterVariant>(new(std::nothrow) RasterVariant);
        if (!v) return NX_MLN_NO_MEMORY;
        v->key=key;
        v->raster=p.raster;
        v->raster.depthClampEnable=key.depthClamp?MLN_TRUE:MLN_FALSE;
        v->raster.depthClipEnable=key.depthClamp?MLN_FALSE:MLN_TRUE;
        v->raster.cullMode=culls[key.cull];
        v->raster.frontFace=key.clockwise?MLN_FRONT_FACE_CLOCKWISE:MLN_FRONT_FACE_COUNTER_CLOCKWISE;
        v->raster.depthBiasEnable=fillBias?MLN_TRUE:MLN_FALSE;
        v->raster.depthBiasConstantFactor=key.units;
        v->raster.depthBiasSlopeFactor=key.factor;
        v->raster.depthBiasClamp=key.clamp;
        if (auto rc=buildAttachments(*v,p,key.attachments,depth);rc!=NX_MLN_OK) return rc;
        std::copy_n(key.blend,4,v->blend.blendConstants);
        v->state=p.state;
        v->assembly=p.assembly;
        v->assembly.topology=modes[key.topology];
        v->state.inputAssemblyState=&v->assembly;
        v->viewport=p.viewport;
        v->viewport.width=float(active.width);v->viewport.height=float(active.height);
        v->bounds={{0,0},{active.width,active.height}};
        v->viewportState=p.viewportState;
        v->viewportState.viewports=&v->viewport;v->viewportState.scissors=&v->bounds;
        v->state.viewportState=&v->viewportState;
        v->output=p.output;
        v->color=color;v->output.colorAttachmentFormats=&v->color;
        v->output.depthAttachmentFormat=depth;
        v->state.renderState=&v->output;
        v->state.vertexInputState=input;
        v->state.rasterizationState=&v->raster;
        v->state.colorBlendState=&v->blend;
        v->state.depthStencilState=&v->depth;
        v->multisample=p.ms;
        v->multisample.alphaToCoverageEnable=key.alphaCoverage?MLN_TRUE:MLN_FALSE;
        v->state.multisampleState=&v->multisample;
        if (key.area.flags) {
            static constexpr MlnDynamicStateType dynamicKinds[]{
                MLN_DYNAMIC_STATE_TYPE_VIEWPORT, MLN_DYNAMIC_STATE_TYPE_SCISSOR};
            v->dynamicArea={0,nullptr,0,2,dynamicKinds};
            v->state.dynamicState=&v->dynamicArea;
        }
        v->device=r.cfg.device;v->destroy=r.api.DestroyProgram;
        v->program=r.api.CreateGraphicsProgram(v->device,r.cache,&v->state);
        if (!v->program) return NX_MLN_DRIVER_ERROR;
        selected=v.get();
        // A temporary vertex layout must never enter the persistent cache.
        if (count<16 && !(packet.streams && packet.streams->transient)) {
            v->next=std::move(p.rasterVariants);p.rasterVariants=std::move(v);
        } else packet.transientRaster=std::move(v);
    }
    native=selected->program;
    packet.state.topology=selected->assembly.topology;
    if (state.area.flags) {
        packet.state.dynamicState=selected->state.dynamicState;
        const auto rc=setArea(packet,state.area,*selected->state.viewportState);
        if (rc!=NX_MLN_OK) return rc;
    }
    const auto& raster=selected->raster;
    packet.state.cullMode=raster.cullMode;
    packet.state.frontFace=raster.frontFace;
    packet.state.depthBiasEnable=raster.depthBiasEnable;
    packet.state.depthTestEnable=selected->depth.depthTestEnable;
    packet.state.depthWriteEnable=selected->depth.depthWriteEnable;
    packet.state.depthCompareOp=selected->depth.depthCompareOp;
    packet.depthBias={raster.depthBiasConstantFactor,raster.depthBiasClamp,raster.depthBiasSlopeFactor};
    packet.state.depthBias=&packet.depthBias;
    std::copy_n(key.blend,4,packet.state.blendConstants);
    return NX_MLN_OK;
}
}
