// Named attachments are published after timeline completion. An image is
// sampled in its own view, never via a texture index cast to a native handle.
void TargetPlane::destroy(NxMlnRenderer& r) {
    if (view) r.api.DestroyResourceView(r.cfg.device,view);
    view={};
    storage.clear(r);
    pixels.clear(r);
}
TargetPlane* TargetStore::find(uint64_t serial) const {
    for (auto* p=first.get();p;p=p->next.get()) if (p->serial==serial) return p;
    return nullptr;
}
void TargetStore::erase(NxMlnRenderer& r,uint64_t serial) {
    for (auto* p=&first;*p;p=&(*p)->next) {
        if ((*p)->serial!=serial) continue;
        auto old=std::move(*p);
        *p=std::move(old->next);
        old->destroy(r);
        return;
    }
}
void TargetStore::clear(NxMlnRenderer& r) {
    while (first) erase(r,first->serial);
}
void TargetStore::Transition::clear(NxMlnRenderer& r) {
    const auto d=r.cfg.device;
    if (done) r.api.DestroyTimeline(d,done);
    if (schedule) r.api.DestroySchedulingGraph(d,schedule);
    if (graph) r.api.DestroyDataGraph(d,graph);
    if (group) r.api.DestroyObjectGroup(d,group);
    if (read) r.api.DestroyObjectGroup(d,read);
    if (visible) r.api.DestroyObjectGroup(d,visible);
    pixels.clear(r);
    *this={};
}
NxMlnStatus TargetStore::Transition::finish(NxMlnRenderer& r,uint64_t timeout) {
    if (!plane) return NX_MLN_OK;
    const uint64_t value=1;
    MlnTimelineWaitDescriptor wait{};
    wait.timelineCount=1;wait.timelines=&done;wait.values=&value;
    auto rc=status(r.api.WaitForTimelines(r.cfg.device,&wait,timeout));
    if (rc==NX_MLN_OK) {
        uint64_t actual=0;
        rc=status(r.api.GetTimelineValue(r.cfg.device,done,&actual));
        if (rc==NX_MLN_OK && actual<value) return NX_MLN_TIMEOUT;
    }
    if (rc==NX_MLN_OK) {
        plane->layout=layout;
        if (pixels.resource) {
            if (!plane->depth) {
                ++r.targets.stats.downloads;
                r.targets.stats.downloadBytes+=uint64_t(plane->width)*plane->height*plane->pixelBytes;
            }
            plane->cpuVisible=false;
            plane->pixels.clear(r);plane->pixels=pixels;pixels={};
        } else ++r.targets.stats.transitions;
    }
    else if (rc==NX_MLN_DEVICE_LOST) r.state=State::Lost;
    else return rc; // retain the graph while the driver might still use it
    clear(r);
    return rc;
}

NxMlnStatus TargetStore::move(NxMlnRenderer& r,TargetPlane& plane,MlnImageLayout required,bool download) {
    constexpr uint64_t timeout=3000000000ull;
    if (r.state==State::Lost) return NX_MLN_DEVICE_LOST;
    if (auto rc=transition.finish(r,timeout);rc!=NX_MLN_OK) return rc;
    if (download) {
        if (required!=MLN_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL) return NX_MLN_BAD_ARGUMENT;
        if (plane.pixels.address) return NX_MLN_OK;
    } else if (plane.layout==required) return NX_MLN_OK;
    if (plane.references || (plane.exposed && !(download && plane.layout==required)) ||
        r.state==State::Pending) return NX_MLN_BUSY;
    auto& t=transition;
    const auto& api=r.api;
    const auto d=r.cfg.device;
    auto stop=[&](NxMlnStatus why) {
        t.clear(r);
        if (why==NX_MLN_DEVICE_LOST) r.state=State::Lost;
        return why;
    };
    MlnMemoryBarrier mem{};
    mem.srcStageMask=mem.dstStageMask=MLN_PROGRAM_STAGE_ALL_COMMANDS_BIT;
    mem.srcAccessMask=mem.dstAccessMask=MLN_ACCESS_MEMORY_READ_BIT|MLN_ACCESS_MEMORY_WRITE_BIT;
    MlnImageMemoryBarrier barrier{};
    barrier.imageResource=plane.storage.resource;
    barrier.subresourceRange={plane.depth?MLN_IMAGE_ASPECT_DEPTH_BIT:MLN_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
    barrier.oldLayout=plane.layout;barrier.newLayout=required;
    barrier.srcStageMask=barrier.dstStageMask=MLN_PROGRAM_STAGE_ALL_COMMANDS_BIT;
    barrier.srcAccessMask=mem.srcAccessMask;
    switch (required) {
        case MLN_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL: barrier.dstAccessMask=MLN_ACCESS_SHADER_READ_BIT; break;
        case MLN_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL: barrier.dstAccessMask=MLN_ACCESS_TRANSFER_READ_BIT; break;
        case MLN_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL:
            barrier.dstAccessMask=MLN_ACCESS_COLOR_ATTACHMENT_READ_BIT|MLN_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;break;
        case MLN_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL:
            barrier.dstAccessMask=MLN_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT|MLN_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;break;
        default: return NX_MLN_BAD_ARGUMENT;
    }
    MlnBarrierObjectGroupDescriptor sync{};
    sync.memoryBarrierCount=1;sync.memoryBarriers=&mem;
    sync.imageMemoryBarrierCount=1;sync.imageMemoryBarriers=&barrier;
    t.group=api.CreateBarrierObjectGroup(d,&sync);
    if (!t.group) return stop(NX_MLN_DRIVER_ERROR);
    MlnObjectGroup groups[3]{t.group,nullptr,nullptr};
    if (download) {
        // Depth is downloaded only when a CPU consumer actually requests it.
        // The three groups share a single transfer graph and completion.
        if (plane.width>SIZE_MAX/plane.pixelBytes/plane.height) return stop(NX_MLN_BAD_ARGUMENT);
        const size_t total=size_t(plane.width)*plane.height*plane.pixelBytes;
        MlnBufferDescriptor desc{};
        desc.size=total;desc.usage=MLN_BUFFER_USAGE_TRANSFER_DST_BIT;
        t.pixels.resource=api.CreateBufferResource(d,&desc);
        if (auto rc=t.pixels.bind(r,total);rc!=NX_MLN_OK) return stop(rc);
        MlnBufferImageCopyRegion region{};
        region.imageSubresource={plane.depth?MLN_IMAGE_ASPECT_DEPTH_BIT:MLN_IMAGE_ASPECT_COLOR_BIT,0,0,1};
        region.imageSize={plane.width,plane.height,1};
        MlnCopyImageToBufferDescriptor copy{};
        copy.srcImageResource=plane.storage.resource;copy.dstBufferResource=t.pixels.resource;
        copy.regionCount=1;copy.regions=&region;
        MlnTransferCommandDescriptor command{};
        command.type=MLN_TRANSFER_COMMAND_TYPE_COPY_IMAGE_TO_BUFFER;
        command.data.copyImageToBufferDesc=&copy;
        MlnTransferObjectGroupDescriptor group{};
        group.commandCount=1;group.commands=&command;
        t.read=api.CreateTransferObjectGroup(d,&group);
        if (!t.read) return stop(NX_MLN_DRIVER_ERROR);
        MlnMemoryBarrier host{};
        host.srcStageMask=MLN_PROGRAM_STAGE_ALL_TRANSFER_BIT;host.srcAccessMask=MLN_ACCESS_TRANSFER_WRITE_BIT;
        host.dstStageMask=MLN_PROGRAM_STAGE_HOST_BIT;host.dstAccessMask=MLN_ACCESS_MEMORY_READ_BIT;
        MlnBarrierObjectGroupDescriptor ready{};
        ready.memoryBarrierCount=1;ready.memoryBarriers=&host;
        t.visible=api.CreateBarrierObjectGroup(d,&ready);
        if (!t.visible) return stop(NX_MLN_DRIVER_ERROR);
        groups[1]=t.read;groups[2]=t.visible;
    }
    MlnTransferDataGraphDescriptor transfer{};
    transfer.objectGroupCount=download?3:1;transfer.objectGroups=groups;
    t.graph=api.CreateTransferDataGraph(d,&transfer);
    if (!t.graph) return stop(NX_MLN_DRIVER_ERROR);
    MlnPassNodeDescriptor node{};node.passId=1;
    MlnSchedulingGraphDescriptor plan{};plan.passNodeCount=1;plan.passNodes=&node;
    t.schedule=api.CreateSchedulingGraph(d,&plan);
    if (!t.schedule) return stop(NX_MLN_DRIVER_ERROR);
    MlnTimelineDescriptor timeline{};timeline.type=MLN_TIMELINE_TYPE_COUNTER;
    t.done=api.CreateTimeline(d,&timeline);
    if (!t.done) return stop(NX_MLN_DRIVER_ERROR);
    MlnDataGraphSubmitDescriptor data{};data.passId=1;data.dataGraph=t.graph;
    MlnSchedulingGraphSubmitDescriptor work{};
    work.schedulingGraph=t.schedule;work.dataGraphCount=1;work.dataGraphs=&data;
    MlnTimelineSubmitDescriptor signal{};signal.timeline=t.done;signal.value=1;
    MlnSubmitDescriptor submit{};
    submit.schedulingGraphCount=1;submit.schedulingGraphs=&work;
    submit.signalTimelineCount=1;submit.signalTimelines=&signal;
    if (const auto rc=status(api.QueueSubmit(r.cfg.queue,&submit));rc!=NX_MLN_OK) return stop(rc);
    t.plane=&plane;t.layout=required;
    return t.finish(r,timeout);
}

#include "nx_mln_initial_target.inl"
NxMlnStatus TargetStore::prepare(NxMlnRenderer& r,TargetWrite& dst,uint64_t serial,bool depth,bool clear,
                                 MlnFormat format,uint32_t pixelBytes,uint32_t width,uint32_t height,Frame* prior) {
    if (!serial) return NX_MLN_BAD_ARGUMENT;
    if (prior) {
        auto* pending=depth?prior->depthWrite.plane():prior->colorWrite.plane();
        if (!pending || pending->serial!=serial || pending->depth!=depth || pending->format!=format ||
            pending->width!=width || pending->height!=height) return NX_MLN_BAD_STATE;
        if (!clear) {
            dst.load=pending;
            dst.prior=prior;
            return NX_MLN_OK;
        }
    }
    auto* p=find(serial);
    if (p && (p->format!=format || p->depth!=depth || p->width!=width || p->height!=height))
        return NX_MLN_BAD_STATE;
    if (p && (p->references || p->exposed || transition.plane==p)) return NX_MLN_BUSY;
    if (clear && !prior && p && recycle && defer && window && !window(windowUser,serial)) {
        // The published record stays intact until a successful signal.
        // The next pass restores layout in its GPU dependency, preserving
        // prior contents on cancel, failed creation and rejected submission.
        dst.load=p;
        dst.reuseClear=true;
        return NX_MLN_OK;
    }
    if (!clear && p) {
        if (defer) {
            // The prior submit is complete. Restore its layout in a GPU
            // dependency of the new frame, not a separate queue roundtrip.
            dst.load=p;
            return NX_MLN_OK;
        }
        const auto rc=move(r,*p,depth?MLN_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL:
                                             MLN_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        if (rc==NX_MLN_OK) dst.load=p;
        return rc;
    }
    auto query=reinterpret_cast<PFN_MlnGetGpuFormatProperties>(r.cfg.getDeviceProcAddr(
        r.cfg.device,"MlnGetGpuFormatProperties"));
    if (!query) return NX_MLN_MISSING_API;
    MlnGpuFormatProperties props{};
    if (auto rc=status(query(r.cfg.device,format,&props));rc!=NX_MLN_OK)
        return rc;
    const auto needed=MLN_FORMAT_FEATURE_TRANSFER_SRC_BIT|MLN_FORMAT_FEATURE_SAMPLED_IMAGE_BIT|(depth?
        MLN_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT:MLN_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT);
    if ((props.optimalTilingFeatures&needed)!=MlnFormatFeatureFlags(needed)) return NX_MLN_UNSUPPORTED;
    if (!clear) {
        if (!source) return NX_MLN_BAD_STATE;
        if (!(props.optimalTilingFeatures&MLN_FORMAT_FEATURE_TRANSFER_DST_BIT)) return NX_MLN_UNSUPPORTED;
        dst.upload.reset(new(std::nothrow) InitialTarget);
        if (!dst.upload) return NX_MLN_NO_MEMORY;
    }
    dst.fresh.reset(new(std::nothrow) TargetPlane);
    if (!dst.fresh) return NX_MLN_NO_MEMORY;
    auto& made=*dst.fresh;
    made.serial=serial;made.depth=depth;made.width=width;made.height=height;made.owner=&r;
    made.format=format;made.pixelBytes=pixelBytes;
    return NX_MLN_OK;
}
void TargetStore::finish(NxMlnRenderer& r,TargetWrite& dst,Storage& storage,MlnResourceView& view,
                         Storage* pixels,bool keep) {
    if (!dst.plane()) return;
    if (keep) {
        switch (dst.store) {
        case TargetWrite::Read:++stores.keptRead;break;
        case TargetWrite::Reload:++stores.keptLoad;break;
        case TargetWrite::Window:++stores.keptWindow;break;
        case TargetWrite::Effect:++stores.keptSideEffects;break;
        case TargetWrite::Segment:++stores.keptSegment;break;
        case TargetWrite::Discard: {
            auto* p=dst.plane();
            const uint64_t n=uint64_t(p->width)*p->height*p->pixelBytes;
            stores.discardedBytes+=n;
            if (p->depth) ++stores.discardedDepth;
            else {
                ++stores.discardedColor;
                ++stats.deferred;stats.skippedBytes+=n;
            }
            // Retain version ordering for all later consumers, but never
            // publish this unobservable generation or expose its view.
            ++version;
            if (view) r.api.DestroyResourceView(r.cfg.device,view);
            view={};storage.clear(r);
            if (pixels) pixels->clear(r);
            dst=TargetWrite{};
            return;
        }
        default:break;
        }
    }
    if (keep) {
        auto* p=dst.plane();
        if (dst.fresh) {
            if (p->depth) ++reused.createdDepth; else ++reused.createdColor;
            erase(r,p->serial);
            dst.fresh->next=std::move(first);
            first=std::move(dst.fresh);
            p->storage=storage;
            p->view=view;
        } else if (dst.reuseClear) {
            if (p->depth) ++reused.depth; else ++reused.color;
            reused.bytes+=uint64_t(p->width)*p->height*p->pixelBytes;
        }
        p->version=++version;
        p->layout=dst.sampled?MLN_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL:
            (p->depth?MLN_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL:MLN_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        p->pixels.clear(r);
        p->cpuVisible=false;
        if (!p->depth) {
            if (pixels && pixels->address) ++stats.eager;
            else {
                ++stats.deferred;
                stats.skippedBytes+=uint64_t(p->width)*p->height*p->pixelBytes;
            }
        }
        if (pixels) {
            p->pixels=*pixels;
            *pixels={};
        }
    }
    // LOAD borrowed a completed attachment, so cancellation does not own it.
    if (keep || dst.load) {storage={};view={};}
    dst.load=nullptr;
    dst.prior=nullptr;
    dst.sampled=false;dst.observed=false;dst.store=TargetWrite::Preserve;
    dst.reuseClear=false;
    dst.consumers=0;dst.futureVersion=0;
    dst.fresh.reset();
}
} // namespace nx_mln

namespace {
bool writingTarget(const NxMlnRenderer& r,uint64_t serial) {
    for (auto* f=&r.frame;f;f=f->next.get())
        if (f->colorWrite.matches(serial) || f->depthWrite.matches(serial)) return true;
    return false;
}
}
extern "C" int nx_mln_target_transition_pending(const NxMlnRenderer* r) {
    return r && r->targets.transition.plane;
}
extern "C" NxMlnStatus nx_mln_target_transition_wait(NxMlnRenderer* r,uint64_t ns) {
    if (!r) return NX_MLN_BAD_ARGUMENT;
    if (r->state==State::Lost) return NX_MLN_DEVICE_LOST;
    return r->targets.transition.finish(*r,ns);
}
extern "C" NxMlnStatus nx_mln_target_acquire(NxMlnRenderer* r,uint64_t serial,NxMlnTargetImage* out) {
    if (!out) return NX_MLN_BAD_ARGUMENT;
    *out={};
    if (!r || !serial) return NX_MLN_BAD_ARGUMENT;
    if (r->state==State::Lost) return NX_MLN_DEVICE_LOST;
    if (writingTarget(*r,serial)) return NX_MLN_BUSY;
    auto* p=r->targets.find(serial);
    if (!p) return NX_MLN_BAD_ARGUMENT;
    if (p->exposed || p->references==UINT32_MAX) return NX_MLN_BUSY;
    auto rc=r->targets.move(*r,*p,MLN_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    if (rc!=NX_MLN_OK) return rc;
    ++p->references;++r->targets.leases;
    out->serial=serial;out->version=p->version;out->depth=p->depth;
    out->width=p->width;out->height=p->height;out->image=p->storage.resource;
    out->view=p->view;out->imageLayout=p->layout;out->lease=p;
    out->format=p->format;
    return NX_MLN_OK;
}

extern "C" NxMlnStatus nx_mln_target_acquire_sample(NxMlnRenderer* r,uint64_t serial,NxMlnTargetImage* out) {
    if (!out) return NX_MLN_BAD_ARGUMENT;
    *out={};
    if (!r || !serial) return NX_MLN_BAD_ARGUMENT;
    if (r->state!=State::Recording || !r->targets.bindingSample)
        return nx_mln_target_acquire(r,serial,out);
    auto* active=r->recording;
    if (active->colorWrite.matches(serial) || active->depthWrite.matches(serial)) return NX_MLN_BUSY;
    Frame* producer=nullptr;
    TargetWrite* write=nullptr;
    uint64_t version=r->targets.version;
    for (auto* f=&r->frame;f && f!=active;f=f->next.get()) {
        for (auto* candidate:{&f->colorWrite,&f->depthWrite}) {
            if (!candidate->plane()) continue;
            ++version;
            if (candidate->matches(serial)) {
                // A later LOAD or clear supersedes any earlier writer.
                producer=f;write=candidate;write->futureVersion=version;
            }
        }
    }
    if (!write) return nx_mln_target_acquire(r,serial,out);
    if (!producer->target || (!producer->draws && !producer->createClear) ||
        write->consumers==UINT32_MAX || !write->futureVersion) return NX_MLN_BAD_STATE;
    auto* p=write->plane();
    const auto image=p->depth?producer->depth.resource:producer->image.resource;
    const auto view=p->depth?producer->depthView:producer->view;
    if (!image || !view) return NX_MLN_BAD_STATE;
    write->sampled=true;
    write->observed=true;
    ++write->consumers;
    out->serial=serial;out->version=write->futureVersion;out->depth=p->depth;
    out->format=p->format;out->width=p->width;out->height=p->height;
    out->image=image;out->view=view;out->imageLayout=MLN_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    out->lease=write;out->ordered=1;
    return NX_MLN_OK;
}
extern "C" void nx_mln_target_release(NxMlnTargetImage* ref) {
    if (!ref || !ref->lease) return;
    if (ref->ordered) {
        auto* w=static_cast<TargetWrite*>(ref->lease);
        if (w->consumers && w->matches(ref->serial) && w->futureVersion==ref->version) --w->consumers;
        *ref={};
        return;
    }
    auto* p=static_cast<TargetPlane*>(ref->lease);
    if (p->references && ref->version==p->version && ref->serial==p->serial) {
        --p->references;--p->owner->targets.leases;
    }
    *ref={};
}

extern "C" NxMlnStatus nx_mln_target_forget(NxMlnRenderer* r,uint64_t serial) {
    if (!r || !serial) return NX_MLN_BAD_ARGUMENT;
    if (writingTarget(*r,serial)) return NX_MLN_BUSY;
    auto* p=r->targets.find(serial);
    if (!p) return NX_MLN_BAD_ARGUMENT;
    if (p->references || p->exposed || r->targets.transition.plane==p) return NX_MLN_BUSY;
    if (r->frame.completedColor==serial) r->frame.completedColor=0;
    r->targets.erase(*r,serial);
    return NX_MLN_OK;
}

extern "C" NxMlnStatus nx_mln_target_read_rgba8(NxMlnRenderer* r,uint64_t serial,uint64_t version,
    void* dst,size_t cap,size_t pitch) {
    return nx_mln_target_read_raw(r,serial,version,uint32_t(MLN_FORMAT_R8G8B8A8_UNORM),dst,cap,pitch);
}
extern "C" NxMlnStatus nx_mln_target_read_raw(NxMlnRenderer* r,uint64_t serial,uint64_t version,uint32_t format,
    void* dst,size_t cap,size_t pitch) {
    if (!r || !serial || !dst) return NX_MLN_BAD_ARGUMENT;
    if (r->state==State::Lost) return NX_MLN_DEVICE_LOST;
    if (writingTarget(*r,serial)) return NX_MLN_BUSY;
    auto* p=r->targets.find(serial);
    if (!p || (version && version!=p->version)) return NX_MLN_BAD_STATE;
    if (uint32_t(p->format)!=format) return NX_MLN_UNSUPPORTED;
    const size_t row=size_t(p->width)*p->pixelBytes;
    if (pitch<row || cap<row || p->height-1>(cap-row)/pitch) return NX_MLN_BAD_ARGUMENT;
    if (!p->pixels.address) {
        const auto rc=r->targets.move(*r,*p,MLN_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,true);
        if (rc!=NX_MLN_OK) return rc;
    }
    if (!p->pixels.address) return NX_MLN_BAD_STATE;
    if (!p->cpuVisible) {
        const auto rc=status(r->api.InvalidateMappedMemoryRanges(r->cfg.device,1,&p->pixels.mapped));
        if (rc!=NX_MLN_OK) return rc;
        p->cpuVisible=true;
    }
    for (unsigned y=0;y<p->height;++y)
        std::memcpy(static_cast<uint8_t*>(dst)+y*pitch,static_cast<const uint8_t*>(p->pixels.address)+y*row,row);
    return NX_MLN_OK;
}

extern "C" NxMlnStatus nx_mln_completed_format(NxMlnRenderer* r,uint64_t ticket,uint32_t* out) {
    if (!out) return NX_MLN_BAD_ARGUMENT;
    *out=0;
    if (!r || !ticket) return NX_MLN_BAD_ARGUMENT;
    if (r->state!=State::Complete || r->submitted!=ticket) return NX_MLN_BAD_STATE;
    if (r->frame.completedColor) {
        const auto* p=r->targets.find(r->frame.completedColor);
        if (!p) return NX_MLN_BAD_STATE;
        *out=uint32_t(p->format);
    } else {
        if (!r->frame.image.resource) return NX_MLN_BAD_STATE;
        *out=uint32_t(colorFormat);
    }
    return NX_MLN_OK;
}

extern "C" NxMlnStatus nx_mln_target_format(uint32_t source,uint32_t* native,uint32_t* bytes) {
    if (!native || !bytes) return NX_MLN_BAD_ARGUMENT;
    *native=0;*bytes=0;
    // The color clear ABI supplies floats. Integer attachments need a
    // separate typed clear path and must not be treated as normalized colors.
    switch (source) {
    case MLN_FORMAT_R8_UNORM:*native=source;*bytes=1;break;
    case MLN_FORMAT_R8_SNORM:*native=source;*bytes=1;break;
    case MLN_FORMAT_R16_SFLOAT:*native=source;*bytes=2;break;
    case MLN_FORMAT_R16_UNORM:*native=source;*bytes=2;break;
    case MLN_FORMAT_R32_SFLOAT:*native=source;*bytes=4;break;
    case MLN_FORMAT_R8G8_UNORM:*native=source;*bytes=2;break;
    case MLN_FORMAT_R8G8_SNORM:*native=source;*bytes=2;break;
    case MLN_FORMAT_R16G16_SFLOAT:*native=source;*bytes=4;break;
    case MLN_FORMAT_R16G16_UNORM:*native=source;*bytes=4;break;
    case MLN_FORMAT_R16G16_SNORM:*native=source;*bytes=4;break;
    case MLN_FORMAT_R32G32_SFLOAT:*native=source;*bytes=8;break;
    case MLN_FORMAT_R8G8B8A8_UNORM:*native=source;*bytes=4;break;
    case MLN_FORMAT_R8G8B8A8_SNORM:*native=source;*bytes=4;break;
    case MLN_FORMAT_R16G16B16A16_SFLOAT:*native=source;*bytes=8;break;
    case MLN_FORMAT_R16G16B16A16_UNORM:*native=source;*bytes=8;break;
    case MLN_FORMAT_R16G16B16A16_SNORM:*native=source;*bytes=8;break;
    case MLN_FORMAT_R32G32B32A32_SFLOAT:*native=source;*bytes=16;break;
    case MLN_FORMAT_D32_SFLOAT:*native=source;*bytes=4;break;
    case MLN_FORMAT_R8G8B8A8_SRGB:*native=source;*bytes=4;break;
    case MLN_FORMAT_A2B10G10R10_UNORM_PACK32:*native=source;*bytes=4;break;
    case MLN_FORMAT_B10G11R11_UFLOAT_PACK32:*native=source;*bytes=4;break;
    case MLN_FORMAT_B8G8R8A8_UNORM:*native=source;*bytes=4;break;
    case MLN_FORMAT_B8G8R8A8_SRGB:*native=source;*bytes=4;break;
    default:return NX_MLN_UNSUPPORTED;
    }
    return NX_MLN_OK;
}
extern "C" NxMlnStatus nx_mln_defer_readback(NxMlnRenderer* r,int enabled,NxMlnWindowTarget fn,void* user) {
    if (!r || (enabled!=0 && enabled!=1)) return NX_MLN_BAD_ARGUMENT;
    if (auto rc=r->editable();rc!=NX_MLN_OK) return rc;
    if (r->targets.transition.plane || r->targets.leases) return NX_MLN_BUSY;
    r->targets.defer=enabled!=0;
    r->targets.window=enabled?fn:nullptr;r->targets.windowUser=enabled?user:nullptr;
    if (!enabled || !fn) {r->targets.safeStores=false;r->targets.recycle=false;}
    return NX_MLN_OK;
}
extern "C" NxMlnStatus nx_mln_readback_stats(NxMlnRenderer* r,NxMlnReadbackStats* stats) {
    if (!r || !stats) return NX_MLN_BAD_ARGUMENT;
    *stats=r->targets.stats;
    return NX_MLN_OK;
}
extern "C" NxMlnStatus nx_mln_safe_stores(NxMlnRenderer* r,int enabled) {
    if (!r || (enabled!=0 && enabled!=1)) return NX_MLN_BAD_ARGUMENT;
    if (auto rc=r->editable();rc!=NX_MLN_OK) return rc;
    if (enabled && (!r->targets.defer || !r->targets.window)) return NX_MLN_BAD_STATE;
    r->targets.safeStores=enabled!=0;
    return NX_MLN_OK;
}
extern "C" NxMlnStatus nx_mln_store_stats(NxMlnRenderer* r,NxMlnStoreStats* out) {
    if (!r || !out) return NX_MLN_BAD_ARGUMENT;
    *out=r->targets.stores;
    return NX_MLN_OK;
}
extern "C" NxMlnStatus nx_mln_reuse_targets(NxMlnRenderer* r,int enabled) {
    if (!r || (enabled!=0 && enabled!=1)) return NX_MLN_BAD_ARGUMENT;
    if (auto rc=r->editable();rc!=NX_MLN_OK) return rc;
    if (enabled && (!r->targets.defer || !r->targets.window)) return NX_MLN_BAD_STATE;
    r->targets.recycle=enabled!=0;
    return NX_MLN_OK;
}
extern "C" NxMlnStatus nx_mln_reuse_stats(NxMlnRenderer* r,NxMlnReuseStats* out) {
    if (!r || !out) return NX_MLN_BAD_ARGUMENT;
    *out=r->targets.reused;
    return NX_MLN_OK;
}
extern "C" NxMlnStatus nx_mln_set_target_source(NxMlnRenderer* r,NxMlnTargetSource fn,void* user) {
    if (!r) return NX_MLN_BAD_ARGUMENT;
    if (auto rc=r->editable();rc!=NX_MLN_OK) return rc;
    r->targets.source=fn;r->targets.user=fn?user:nullptr;
    return NX_MLN_OK;
}
extern "C" NxMlnStatus nx_mln_begin_target(NxMlnRenderer* r,const NxMlnTargetPass* desc) {
    return nx_mln_begin_target_format(r,desc,MLN_FORMAT_R8G8B8A8_UNORM);
}
extern "C" NxMlnStatus nx_mln_begin_target_format(NxMlnRenderer* r,const NxMlnTargetPass* desc,uint32_t code) {
    constexpr uint32_t accepted=NX_MLN_TARGET_CLEAR|NX_MLN_TARGET_CLEAR_DEPTH|NX_MLN_TARGET_BARRIER|
                                NX_MLN_TARGET_EXPLICIT_CLEAR|NX_MLN_TARGET_NEXT|
                                NX_MLN_TARGET_RELOAD|NX_MLN_TARGET_RELOAD_DEPTH;
    if (!r || !desc || !desc->color || desc->color==desc->depth || !desc->width || !desc->height ||
        (desc->flags&~accepted) || ((desc->flags&NX_MLN_TARGET_EXPLICIT_CLEAR) && !(desc->flags&NX_MLN_TARGET_CLEAR)) ||
        ((desc->flags&(NX_MLN_TARGET_CLEAR_DEPTH|NX_MLN_TARGET_RELOAD_DEPTH)) && !desc->depth) ||
        ((desc->flags&NX_MLN_TARGET_CLEAR_DEPTH) && (desc->flags&NX_MLN_TARGET_RELOAD_DEPTH)) ||
        ((desc->flags&NX_MLN_TARGET_CLEAR) && (desc->flags&NX_MLN_TARGET_RELOAD))) return NX_MLN_BAD_ARGUMENT;
    const bool append=(desc->flags&NX_MLN_TARGET_NEXT)!=0;
    if (append) {
        if (r->state!=State::Recording || !r->recording->colorWrite.plane() ||
            (!r->recording->draws && !r->recording->createClear)) return NX_MLN_BAD_STATE;
    } else if (auto rc=r->editable();rc!=NX_MLN_OK) return rc;
    uint32_t format{},pixelBytes{};
    if (nx_mln_target_format(code,&format,&pixelBytes)!=NX_MLN_OK || code==MLN_FORMAT_D32_SFLOAT) return NX_MLN_UNSUPPORTED;
    if (desc->width>SIZE_MAX/pixelBytes/desc->height) return NX_MLN_BAD_ARGUMENT;
    uint64_t writes=desc->depth?2:1;
    Frame* previousColor=nullptr;
    Frame* previousDepth=nullptr;
    if (append) for (auto* previous=&r->frame;previous;previous=previous->next.get()) {
        if (previous->colorWrite.matches(desc->color)) previousColor=previous;
        if (desc->depth && previous->depthWrite.matches(desc->depth)) previousDepth=previous;
        if (previous->depthWrite.matches(desc->color) || (desc->depth && previous->colorWrite.matches(desc->depth)))
            return NX_MLN_BAD_ARGUMENT;
        writes+=previous->depthWrite.plane()?2:1;
    }
    if (r->targets.version>UINT64_MAX-writes) return NX_MLN_BAD_STATE;
    if (auto rc=r->targets.transition.finish(*r,3000000000ull);rc!=NX_MLN_OK) return rc;
    for (float c:desc->clear) if (!std::isfinite(c)) return NX_MLN_BAD_ARGUMENT;
    if (desc->depth && (!std::isfinite(desc->clearDepth) || desc->clearDepth<0 || desc->clearDepth>1))
        return NX_MLN_BAD_ARGUMENT;
    for (uint64_t id:{desc->color,desc->depth}) if (id) {
        auto* old=r->targets.find(id);
        if (old && old->references) return NX_MLN_BUSY;
        const auto flag=id==desc->color?NX_MLN_TARGET_CLEAR:NX_MLN_TARGET_CLEAR_DEPTH;
        auto* prior=id==desc->color?previousColor:previousDepth;
        const auto reload=id==desc->color?NX_MLN_TARGET_RELOAD:NX_MLN_TARGET_RELOAD_DEPTH;
        if ((desc->flags&reload) && (prior || !r->targets.source)) return NX_MLN_BAD_STATE;
        if (!old && !prior && !(desc->flags&flag) && !r->targets.source) return NX_MLN_BAD_STATE;
    }
    PFN_MlnCreateClearObjectGroup create{};
    if (desc->flags&NX_MLN_TARGET_EXPLICIT_CLEAR) {
        create=reinterpret_cast<PFN_MlnCreateClearObjectGroup>(r->cfg.getDeviceProcAddr(r->cfg.device,"MlnCreateClearObjectGroup"));
        if (!create) return NX_MLN_MISSING_API;
    }
    std::unique_ptr<Frame> extra;
    if (append) {
        extra.reset(new(std::nothrow) Frame);
        if (!extra) return NX_MLN_NO_MEMORY;
    } else {
        r->frame.retire(*r,false);
        r->state=State::Idle;
    }
    // Never release a completed presentation early. The preceding retire
    // call relinquishes it. A recording still using the plane is rejected.
    for (uint64_t id:{desc->color,desc->depth}) if (id) {
        const auto reload=id==desc->color?NX_MLN_TARGET_RELOAD:NX_MLN_TARGET_RELOAD_DEPTH;
        if (!(desc->flags&reload) || !r->targets.find(id)) continue;
        const auto rc=nx_mln_target_forget(r,id);
        if (rc!=NX_MLN_OK) return rc;
    }
    auto& f=append?*extra:r->frame;
    f.width=desc->width;f.height=desc->height;
    f.createClear=create;f.barrierBefore=append || (desc->flags&NX_MLN_TARGET_BARRIER)!=0;
    f.depthValue=desc->depth?desc->clearDepth:1.f;
    r->nextRaster={};
    auto rc=r->targets.prepare(*r,f.colorWrite,desc->color,false,(desc->flags&NX_MLN_TARGET_CLEAR)!=0,
                               MlnFormat(format),pixelBytes,f.width,f.height,previousColor);
    if (rc==NX_MLN_OK && desc->depth)
        rc=r->targets.prepare(*r,f.depthWrite,desc->depth,true,(desc->flags&NX_MLN_TARGET_CLEAR_DEPTH)!=0,
                              MLN_FORMAT_D32_SFLOAT,4,f.width,f.height,previousDepth);
    if (rc==NX_MLN_OK && r->targets.defer) {
        f.deferred=true;
        f.colorWrite.sampled=!r->targets.window || !r->targets.window(r->targets.windowUser,desc->color);
        f.depthWrite.sampled=desc->depth!=0;
        if (f.colorWrite.load || f.depthWrite.load) f.barrierBefore=true;
    }
    if (rc==NX_MLN_OK) rc=f.begin(*r,desc->clear);
    if (rc!=NX_MLN_OK) {f.retire(*r,false);return rc;}
    if (append) {
        r->recording->next=std::move(extra);
        r->recording=r->recording->next.get();
    }
    r->state=State::Recording;
    return NX_MLN_OK;
}

namespace nx_mln {
