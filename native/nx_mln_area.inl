// Every draw owns the values consumed by its native object group. Program
// selection depends only on using dynamic state, never on a particular clip.
static NxMlnStatus setArea(Packet& packet,const NxMlnArea& a,const MlnViewportState& initial) {
    if (!a.flags) return NX_MLN_OK;
    if (!initial.scissors || !initial.scissorCount || !initial.viewports || !initial.viewportCount ||
        (a.flags&~15u)) return NX_MLN_BAD_ARGUMENT;
    const auto& extent=initial.scissors[0].size;
    MlnViewport v=initial.viewports[0];
    MlnRect2D sc=initial.scissors[0];
    if (a.flags&NX_MLN_VIEWPORT) {
        for (float x:a.viewport) if (!std::isfinite(x)) return NX_MLN_BAD_ARGUMENT;
        v.x=a.viewport[0];v.y=a.viewport[1];v.width=a.viewport[2];v.height=a.viewport[3];
        if (!(v.width>0) || !(v.height>0) || !std::isfinite(v.x+v.width) || !std::isfinite(v.y+v.height))
            return NX_MLN_BAD_ARGUMENT;
    }
    if (a.flags&NX_MLN_DEPTH_RANGE) {
        if (!std::isfinite(a.depth[0]) || !std::isfinite(a.depth[1])) return NX_MLN_BAD_ARGUMENT;
        v.minDepth=std::clamp(a.depth[0],0.f,1.f);
        v.maxDepth=std::clamp(a.depth[1],0.f,1.f);
    }
    if (a.flags&NX_MLN_FLIP_Y) {v.y+=v.height; v.height=-v.height;}
    if (a.flags&NX_MLN_SCISSOR) {
        const auto* box=a.scissor;
        if (box[2]<0 || box[3]<0) return NX_MLN_BAD_ARGUMENT;
        const auto clip=[](int64_t k,uint32_t limit) {return std::clamp<int64_t>(k,0,limit);};
        const int64_t x=clip(box[0],extent.width),y=clip(box[1],extent.height);
        const auto w=clip(int64_t(box[0])+box[2],extent.width)-x;
        const auto h=clip(int64_t(box[1])+box[3],extent.height)-y;
        sc={{int32_t(x),int32_t(y)},{uint32_t(w),uint32_t(h)}};
    }
    packet.viewArea=v;packet.scissorArea=sc;
    packet.vp={0,1,&packet.viewArea};
    packet.clip={0,1,&packet.scissorArea};
    packet.state.viewportCount=packet.state.scissorCount=1;
    return NX_MLN_OK;
}
