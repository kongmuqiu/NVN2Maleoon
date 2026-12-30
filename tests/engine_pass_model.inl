// PC oracle for the application-owned two-pass Mln probe. It interprets
// its exact synthetic shaders, vertex data, scissor, viewport and depth
// comparison. The real adapter creates every graph and descriptor.
// The real recorder and graph builder run against synthetic device functions.
#include "engine_pass_probe.h"
#include "nx_mln_resources.h"
#include <map>
struct MlnBindingLayout_T : Object { unsigned set{}; };
struct MlnBindingSet_T : Object {
    MlnBindingLayout layout{};
    MlnBindingBufferDescriptor values[6]{};
};

namespace {
namespace direct_model {
using Probe=nvnm_engine_pass_probe::Run;
struct Image {
    MlnFormat format{};
    MlnImageLayout layout{};
};
struct Pair {MlnAttachmentDescriptor color{},depth{};};
enum class Fault { None, ForgetColor, ForgetDepth, CorruptRead };
struct State {
    std::map<MlnResource,Image> images;
    std::map<MlnRenderTarget,Pair> targets;
    std::map<MlnObjectGroup,std::vector<MlnImageMemoryBarrier>> barriers;
    std::vector<MlnDataGraph> pending;
    MlnTimelineSubmitDescriptor signal{};
    Fault fault{};
    unsigned block{},passes{},draws{},loads{},copies{},shaded{},occluded{},updates{},visible{};
} m;
MlnStatus properties(MlnDevice,MlnGpuProperties* p) {
    *p={};
    auto& l=p->limits;
    l.maxBoundBindingSets=4;
    l.maxUniformBufferRange=65536;
    l.minUniformBufferOffsetAlignment=256;
    l.maxPerStageBindingUniformBuffers=l.maxBindingSetUniformBuffers=8;
    l.maxImageDimension2D=l.maxRenderTargetWidth=l.maxRenderTargetHeight=64;
    l.maxRenderTargetLayers=1;
    return MLN_STATUS_SUCCESS;
}
MlnStatus format(MlnDevice,MlnFormat f,MlnGpuFormatProperties* p) {
    CHECK(f==MLN_FORMAT_D32_SFLOAT || f==MLN_FORMAT_R8G8B8A8_UNORM);
    *p={};
    p->optimalTilingFeatures=MLN_FORMAT_FEATURE_TRANSFER_SRC_BIT|MLN_FORMAT_FEATURE_SAMPLED_IMAGE_BIT|
        (f==MLN_FORMAT_D32_SFLOAT?MLN_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT:MLN_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT);
    return MLN_STATUS_SUCCESS;
}
MlnBindingLayout layout(MlnDevice,const MlnBindingLayoutDescriptor* d) {
    CHECK(d->bindingCount==1 || d->bindingCount==2);
    const bool fragment=d->bindingCount==2;
    for (unsigned i=0;i<d->bindingCount;++i) {
        const auto& b=d->bindings[i];
        CHECK(b.type==MLN_BINDING_TYPE_UNIFORM_BUFFER && b.slotCount==1);
        CHECK(b.slot==(fragment?(i?5u:1u):3u));
        CHECK(b.stageFlags==(fragment?MLN_SHADER_STAGE_FRAGMENT_BIT:MLN_SHADER_STAGE_VERTEX_BIT));
    }
    auto result=make<MlnBindingLayout>();
    if (result) result->set=unsigned(fragment);
    return result;
}
MlnProgramInterface interfaceFor(MlnDevice,const MlnProgramInterfaceDescriptor* d) {
    if (d->bindingLayoutCount) {
        CHECK(d->bindingLayoutCount==2);
        for (unsigned i=0;i<2;++i) CHECK(d->bindingLayouts[i]->set==i);
    }
    return make<MlnProgramInterface>();
}
MlnBindingSet set(MlnDevice,MlnBindingLayout l,u32 count) {
    CHECK(l && !count);
    auto s=make<MlnBindingSet>();
    if (s) {s->layout=l;++l->refs;}
    return s;
}
void dropSet(MlnDevice d,MlnBindingSet s) {
    for (auto& item:s->values) if (item.bufferResource) --item.bufferResource->refs;
    --s->layout->refs;
    destroy(d,s);
}
void update(MlnDevice,u32 count,const MlnWriteBindingSet* writes,u32 copies,const MlnCopyBindingSet*) {
    CHECK(count==3 && !copies);
    for (unsigned i=0;i<count;++i) {
        const auto& w=writes[i];
        CHECK(w.dstSet && w.bindingType==MLN_BINDING_TYPE_UNIFORM_BUFFER && w.bufferDescriptor);
        CHECK(w.bindingCount==1 && !w.dstArrayElement && w.dstBinding<6);
        CHECK(w.dstSet->layout->set==(w.dstBinding==3?0u:1u));
        const auto& v=*w.bufferDescriptor;
        CHECK(v.bufferResource && v.range==16 && v.offset+v.range<=v.bufferResource->bytes && !(v.offset%256));
        CHECK(!w.dstSet->values[w.dstBinding].bufferResource);
        w.dstSet->values[w.dstBinding]=v;
        ++v.bufferResource->refs;
    }
    ++m.updates;
}
MlnResource image(MlnDevice d,const MlnImageDescriptor* ci) {
    CHECK(ci->size.width==Probe::width && ci->size.height==Probe::height && ci->size.depth==1);
    CHECK(ci->arrayLayers==1 && ci->mipLevels==1 && ci->samples==MLN_SAMPLE_COUNT_1_BIT);
    CHECK((ci->usage&MLN_IMAGE_USAGE_SAMPLED_BIT) && (ci->usage&MLN_IMAGE_USAGE_TRANSFER_SRC_BIT));
    MlnResource r{};
    if (ci->format==MLN_FORMAT_R8G8B8A8_UNORM) r=CreateImageResource(d,ci);
    else {
        CHECK(ci->format==MLN_FORMAT_D32_SFLOAT && (ci->usage&MLN_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT));
        r=make<MlnResource>();
        if (r) {
            r->w=ci->size.width;r->h=ci->size.height;r->bytes=4*r->w*r->h;r->usage=ci->usage;
        }
    }
    if (r) CHECK(m.images.emplace(r,Image{ci->format}).second);
    return r;
}
void dropImage(MlnDevice d,MlnResource r) {
    if (r->w) CHECK(m.images.erase(r));
    DestroyResource(d,r);
}
MlnResourceView view(MlnDevice,const MlnImageViewDescriptor* ci) {
    CHECK(m.images.at(ci->imageResource).format==ci->format && ci->viewType==MLN_IMAGE_VIEW_TYPE_2D);
    const auto& x=ci->subresourceRange;
    CHECK(x.aspectMask==(ci->format==MLN_FORMAT_D32_SFLOAT?MLN_IMAGE_ASPECT_DEPTH_BIT:MLN_IMAGE_ASPECT_COLOR_BIT));
    CHECK(!x.baseMipLevel && !x.baseArrayLayer && x.levelCount==1 && x.layerCount==1);
    auto v=make<MlnResourceView>();
    if (v) {v->image=ci->imageResource;++v->image->refs;}
    return v;
}
MlnRenderTarget target(MlnDevice,const MlnRenderTargetDescriptor* ci) {
    CHECK(ci->layerCount==1 && ci->colorCount==1 && ci->colors && ci->depth && !ci->stencil);
    auto t=make<MlnRenderTarget>();
    if (t) {
        auto& pair=m.targets[t];
        pair={ci->colors[0],*ci->depth};
        for (auto a:{pair.color,pair.depth}) {
            CHECK(a.imageResourceView && a.storeOp==MLN_ATTACHMENT_STORE_OP_STORE);
            ++a.imageResourceView->refs;
        }
    }
    return t;
}
void dropTarget(MlnDevice d,MlnRenderTarget t) {
    const auto& pair=m.targets.at(t);
    --pair.color.imageResourceView->refs;
    --pair.depth.imageResourceView->refs;
    m.targets.erase(t);
    destroy(d,t);
}
MlnObjectGroup barrier(MlnDevice,const MlnBarrierObjectGroupDescriptor* d) {
    CHECK(d->memoryBarrierCount==1);
    auto group=make<MlnObjectGroup>();
    if (group) {
        auto& list=m.barriers[group];
        for (unsigned i=0;i<d->imageMemoryBarrierCount;++i) {
            list.push_back(d->imageMemoryBarriers[i]);
            ++list.back().imageResource->refs;
        }
        if (list.empty()) {
            CHECK(d->memoryBarriers->dstStageMask==MLN_PROGRAM_STAGE_HOST_BIT);
            CHECK(d->memoryBarriers->dstAccessMask&MLN_ACCESS_MEMORY_READ_BIT);
        }
    }
    return group;
}
void dropGroup(MlnDevice d,MlnObjectGroup group) {
    auto entry=m.barriers.find(group);
    if (entry!=m.barriers.end()) {
        for (auto& b:entry->second) --b.imageResource->refs;
        m.barriers.erase(entry);
    }
    DestroyObjectGroup(d,group);
}
MlnSchedulingGraph schedule(MlnDevice,const MlnSchedulingGraphDescriptor* ci) {
    CHECK(ci->passNodeCount>=1 && ci->passNodeCount<=3);
    for (unsigned i=0;i<ci->passNodeCount;++i) {
        const auto& node=ci->passNodes[i];
        CHECK(node.passId==i+1 && node.depCount==unsigned(i!=0));
        if (i) CHECK(node.depPasses->passId==i &&
            node.depPasses->srcStage==MLN_PROGRAM_STAGE_ALL_COMMANDS_BIT &&
            node.depPasses->dstStage==MLN_PROGRAM_STAGE_ALL_COMMANDS_BIT);
    }
    return make<MlnSchedulingGraph>();
}
void load(MlnAttachmentDescriptor a,bool depth) {
    auto* image=a.imageResourceView->image;
    auto& tracker=m.images.at(image);
    CHECK(tracker.format==(depth?MLN_FORMAT_D32_SFLOAT:MLN_FORMAT_R8G8B8A8_UNORM));
    CHECK(a.imageLayout==(depth?MLN_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL:
                               MLN_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL));
    if (m.passes) {
        CHECK(a.loadOp==MLN_ATTACHMENT_LOAD_OP_LOAD && tracker.layout==a.imageLayout);
        ++m.loads;
        if (m.fault!=(depth?Fault::ForgetDepth:Fault::ForgetColor)) return;
    } else {
        CHECK(a.loadOp==MLN_ATTACHMENT_LOAD_OP_CLEAR && tracker.layout==MLN_IMAGE_LAYOUT_UNDEFINED);
        tracker.layout=a.imageLayout;
    }
    auto& bytes=image->memory->data;
    for (size_t k=0;k<image->bytes;k+=4) {
        if (depth) std::memcpy(bytes.data()+k,&a.clearValue.depthStencil.depth,4);
        else for (unsigned i=0;i<4;++i) bytes[k+i]=byte(a.clearValue.color.f[i]);
    }
}
using Float4=std::array<float,4>;
Float4 uniform(MlnBindingSet set,unsigned binding) {
    const auto& b=set->values[binding];
    CHECK(b.bufferResource && b.range==sizeof(Float4));
    Float4 color{};
    std::memcpy(color.data(),b.bufferResource->memory->data.data()+b.offset,sizeof(color));
    return color;
}
void draw(const Pair& rt,const MlnGraphicsObjectGroupDescriptor& group) {
    const auto& program=*group.program->state;
    const auto& vs=*program.stages[0].shaderDescriptor;
    const auto& fs=*program.stages[1].shaderDescriptor;
    CHECK(vs.sourceSize==sizeof(bindings_vert) && !std::memcmp(vs.source,bindings_vert,sizeof(bindings_vert)));
    CHECK(fs.sourceSize==sizeof(bindings_frag) && !std::memcmp(fs.source,bindings_frag,sizeof(bindings_frag)));
    CHECK(program.renderState->colorAttachmentCount==1 &&
          program.renderState->colorAttachmentFormats[0]==MLN_FORMAT_R8G8B8A8_UNORM &&
          program.renderState->depthAttachmentFormat==MLN_FORMAT_D32_SFLOAT);
    CHECK(!program.colorBlendState->attachments[0].blendEnable &&
          program.colorBlendState->attachments[0].colorWriteMask==15);
    const auto& state=*group.stateSet;
    CHECK(state.depthTestEnable && state.depthWriteEnable && state.depthCompareOp==MLN_COMPARE_OP_LESS);
    CHECK(!state.stencilTestEnable && state.cullMode==MLN_CULL_MODE_NONE_BIT);
    CHECK(state.viewportCount==1 && state.scissorCount==1);
    const auto& vp=state.viewport->viewports[0];
    const auto& clip=state.scissor->scissors[0];
    CHECK(vp.width>0 && vp.height>0 && clip.origin.x>=0 && clip.origin.y>=0);
    CHECK(unsigned(clip.origin.x)+clip.size.width<=Probe::width && unsigned(clip.origin.y)+clip.size.height<=Probe::height);
    const auto& sets=*group.resourceSet->resourceBindingSets;
    CHECK(sets.bindingSetCount==2);
    const auto offset=uniform(sets.bindingSets[0],3);
    const auto material=uniform(sets.bindingSets[1],1);
    const auto mask=uniform(sets.bindingSets[1],5);
    const auto& cmd=*group.commands->command;
    CHECK(cmd.type==MLN_GRAPHICS_COMMAND_TYPE_DRAW && cmd.data.draw->vertexCount==3 &&
          cmd.data.draw->instanceCount==1);
    const auto& vb=*group.resourceSet->resourceVertexBuffers;
    CHECK(vb.bindingCount==1 && vb.strides[0]==sizeof(NxMlnVertex) && vb.bufferResources[0]->memory);
    NxMlnVertex vertices[3]{};
    for (unsigned i=0;i<3;++i) {
        const auto at=cmd.data.draw->firstVertex+i;
        CHECK((at+1)*vb.strides[0]<=vb.sizes[0]);
        auto& v=vertices[i];
        std::memcpy(&v,vb.bufferResources[0]->memory->data.data()+vb.offsets[0]+at*vb.strides[0],sizeof(v));
        v.x+=offset[0];v.y+=offset[1];
        CHECK(v.r==1 && v.g==1 && v.b==1 && v.a==1);
    }
    auto& color=rt.color.imageResourceView->image->memory->data;
    auto& depth=rt.depth.imageResourceView->image->memory->data;
    // bindings.vert emits clip-space Z=0, hence viewport minDepth.
    const float incoming=vp.minDepth;
    for (unsigned row=0;row<clip.size.height;++row) for (unsigned col=0;col<clip.size.width;++col) {
        const auto x=unsigned(clip.origin.x)+col,y=unsigned(clip.origin.y)+row;
        const auto px=(x+.5f-vp.x)*2/vp.width-1,py=(y+.5f-vp.y)*2/vp.height-1;
        bool covered=true;
        for (unsigned i=0;i<3;++i) if (edge(vertices[i],vertices[(i+1)%3],px,py)<0) covered=false;
        if (!covered) continue;
        const auto at=4*(y*Probe::width+x);
        float current{};
        std::memcpy(&current,depth.data()+at,sizeof(current));
        if (!(incoming<current)) {++m.occluded;continue;}
        std::memcpy(depth.data()+at,&incoming,sizeof(incoming));
        for (unsigned i=0;i<4;++i) color[at+i]=byte(material[i]*mask[i]);
        ++m.shaded;
    }
    ++m.draws;
}
void execute(MlnDataGraph data) {
    if (data->rt) {
        auto& pair=m.targets.at(data->rt);
        load(pair.color,false);
        load(pair.depth,true);
        for (auto* h:data->groups) {
            CHECK(h->draw);
            draw(pair,*h->draw);
        }
        ++m.passes;
        return;
    }
    for (auto* h:data->groups) {
        if (h->buffer) {
            CHECK(m.passes==2 && h->image && h->image->bytes==h->buffer->bytes);
            const auto& src=m.images.at(h->image);
            CHECK(src.layout==MLN_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
            CHECK(src.format==(m.copies?MLN_FORMAT_D32_SFLOAT:MLN_FORMAT_R8G8B8A8_UNORM));
            auto& bytes=h->buffer->memory->data;
            std::memcpy(bytes.data(),h->image->memory->data.data(),h->image->bytes);
            if (m.fault==Fault::CorruptRead) bytes[0]^=1;
            ++m.copies;
        } else {
            const auto& list=m.barriers.at(h);
            if (list.empty()) {CHECK(m.visible+1==m.copies);++m.visible;}
            for (const auto& b:list) {
                auto& image=m.images.at(b.imageResource);
                const bool z=image.format==MLN_FORMAT_D32_SFLOAT;
                CHECK(b.subresourceRange.aspectMask==(z?MLN_IMAGE_ASPECT_DEPTH_BIT:MLN_IMAGE_ASPECT_COLOR_BIT));
                CHECK(image.layout==b.oldLayout);
                image.layout=b.newLayout;
            }
        }
    }
}
MlnStatus submit(MlnQueue q,const MlnSubmitDescriptor* ci) {
    CHECK(q==&queue && !g.pending && ci->schedulingGraphCount==1 && ci->signalTimelineCount==1);
    CHECK(m.pending.empty());
    if (g.failSubmit) return MLN_STATUS_OUT_OF_DEVICE_MEMORY;
    const auto& schedule=*ci->schedulingGraphs;
    CHECK(schedule.schedulingGraph && schedule.dataGraphCount);
    for (unsigned i=0;i<schedule.dataGraphCount;++i) {
        CHECK(schedule.dataGraphs[i].passId==i+1);
        m.pending.push_back(schedule.dataGraphs[i].dataGraph);
    }
    m.signal=*ci->signalTimelines;
    CHECK(m.signal.value==m.signal.timeline->signaled+1);
    ++g.submits;
    g.pending=true;
    return MLN_STATUS_SUCCESS;
}
MlnStatus wait(MlnDevice d,const MlnTimelineWaitDescriptor* request,u64) {
    CHECK(d==&dev && g.pending && request->timelineCount==1 && !m.pending.empty());
    CHECK(request->timelines[0]==m.signal.timeline && request->values[0]==m.signal.value);
    ++g.waits;
    if (g.submits==m.block) return g.timeout?MLN_STATUS_TIMEOUT:MLN_STATUS_SUCCESS;
    for (auto* graph:m.pending) execute(graph);
    m.pending.clear();
    m.signal.timeline->signaled=m.signal.value;
    g.pending=false;
    return MLN_STATUS_SUCCESS;
}
MlnStatus value(MlnDevice d,MlnTimeline timeline,u64* out) {
    CHECK(d==&dev && timeline==m.signal.timeline);
    *out=timeline->signaled;
    return MLN_STATUS_SUCCESS;
}
NxMlnProc resolve(MlnDevice d,const char* name) {
#define ENGINE_HOOK(n,f) if (!std::strcmp(name,"Mln" #n)) { PFN_Mln##n proc=f;return reinterpret_cast<NxMlnProc>(proc); }
    ENGINE_HOOK(GetGpuProperties,properties)
    ENGINE_HOOK(GetGpuFormatProperties,format)
    ENGINE_HOOK(CreateBindingLayout,layout) ENGINE_HOOK(DestroyBindingLayout,destroy<MlnBindingLayout>)
    ENGINE_HOOK(CreateBindingSet,set) ENGINE_HOOK(DestroyBindingSet,dropSet)
    ENGINE_HOOK(UpdateBindingSets,update) ENGINE_HOOK(CreateProgramInterface,interfaceFor)
    ENGINE_HOOK(CreateImageResource,image) ENGINE_HOOK(DestroyResource,dropImage)
    ENGINE_HOOK(CreateImageResourceView,view) ENGINE_HOOK(CreateRenderTarget,target)
    ENGINE_HOOK(DestroyRenderTarget,dropTarget) ENGINE_HOOK(CreateBarrierObjectGroup,barrier)
    ENGINE_HOOK(DestroyObjectGroup,dropGroup) ENGINE_HOOK(CreateSchedulingGraph,schedule)
    ENGINE_HOOK(QueueSubmit,submit) ENGINE_HOOK(WaitForTimelines,wait)
    ENGINE_HOOK(GetTimelineValue,value)
#undef ENGINE_HOOK
    return lookup(d,name);
}
// The format limit applies to the allocation requested by this backend.
// The synthetic device rounds a 9 x 7 RGBA8 image from 252 to 256 bytes.
namespace blit_limit {
struct Bill {
    uint64_t limit{};
    unsigned images{},allocations{},views{};
    bool failSecondView{};
} bill;
MlnStatus features(MlnDevice,MlnFormat f,MlnGpuFormatProperties* props) {
    CHECK(f==MLN_FORMAT_R8G8B8A8_UNORM || f==MLN_FORMAT_R8G8B8A8_SRGB);
    *props={};
    props->optimalTilingFeatures=MLN_FORMAT_FEATURE_TRANSFER_SRC_BIT|MLN_FORMAT_FEATURE_TRANSFER_DST_BIT|
        MLN_FORMAT_FEATURE_BLIT_DST_BIT|MLN_FORMAT_FEATURE_SAMPLED_IMAGE_BIT|
        MLN_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
    return MLN_STATUS_SUCCESS;
}
MlnStatus limits(MlnDevice,MlnFormat f,MlnImageType type,MlnImageTiling tiling,
                 MlnImageUsageFlags usage,MlnImageDescriptorFlags flags,MlnGpuImageFormatProperties* p) {
    CHECK(f==MLN_FORMAT_R8G8B8A8_UNORM && type==MLN_IMAGE_TYPE_2D && tiling==MLN_IMAGE_TILING_OPTIMAL);
    CHECK(flags==MLN_IMAGE_DESCRIPTOR_MUTABLE_FORMAT_BIT && (usage&MLN_IMAGE_USAGE_SAMPLED_BIT));
    *p={};
    p->maxWidth=p->maxHeight=64;
    p->maxDepth=p->maxArrayLayers=1;
    p->sampleCounts=MLN_SAMPLE_COUNT_1_BIT;
    p->maxResourceSize=bill.limit;
    return MLN_STATUS_SUCCESS;
}
MlnResource create(MlnDevice,const MlnImageDescriptor* d) {
    CHECK(d->formatList && d->flags==MLN_IMAGE_DESCRIPTOR_MUTABLE_FORMAT_BIT);
    ++bill.images;
    auto r=make<MlnResource>();
    CHECK(r);
    r->w=d->size.width;r->h=d->size.height;r->bytes=4*r->w*r->h;
    return r;
}
MlnDeviceMemory allocate(MlnDevice d,const MlnMemoryAllocateDescriptor* a) {
    ++bill.allocations;
    CHECK(a->allocationSize==256);
    return AllocateMemory(d,a);
}
MlnResourceView createView(MlnDevice,const MlnImageViewDescriptor* d) {
    CHECK(d->imageResource && d->imageResource->memory);
    CHECK(d->format==(bill.views?MLN_FORMAT_R8G8B8A8_SRGB:MLN_FORMAT_R8G8B8A8_UNORM));
    if (++bill.views==2 && bill.failSecondView) return nullptr;
    auto v=make<MlnResourceView>();
    CHECK(v);
    v->image=d->imageResource;++v->image->refs;
    return v;
}
NxMlnProc resolver(MlnDevice d,const char* name) {
#define BLIT_HOOK(n,f) if (!std::strcmp(name,"Mln" #n)) { PFN_Mln##n proc=f;return reinterpret_cast<NxMlnProc>(proc); }
    BLIT_HOOK(GetGpuFormatProperties,features)
    BLIT_HOOK(GetGpuImageFormatProperties,limits)
    BLIT_HOOK(CreateImageResource,create)
    BLIT_HOOK(DestroyResource,DestroyResource)
    BLIT_HOOK(AllocateMemory,allocate)
    BLIT_HOOK(CreateImageResourceView,createView)
#undef BLIT_HOOK
    return resolve(d,name);
}
void run() {
    g={};m={};
    const NxMlnConfig cfg{&dev,&queue,resolver,64,64};
    NxMlnRenderer* owner{};
    CHECK(nx_mln_open(&cfg,&owner)==NX_MLN_OK);
    const unsigned original=g.live;
    NxResidentSource src{};
    auto& d=src.image;
    d.imageType=MLN_IMAGE_TYPE_2D;d.format=MLN_FORMAT_R8G8B8A8_UNORM;
    d.size={9,7,1};d.arrayLayers=d.mipLevels=1;d.samples=MLN_SAMPLE_COUNT_1_BIT;
    d.tiling=MLN_IMAGE_TILING_OPTIMAL;d.initialLayout=MLN_IMAGE_LAYOUT_UNDEFINED;
    d.usage=MLN_IMAGE_USAGE_TRANSFER_SRC_BIT|MLN_IMAGE_USAGE_TRANSFER_DST_BIT|MLN_IMAGE_USAGE_SAMPLED_BIT;
    src.writable=true;src.view.format=d.format;src.view.viewType=MLN_IMAGE_VIEW_TYPE_2D;
    src.view.subresourceRange={MLN_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
    for (unsigned cap:{251u,252u,255u,256u,257u}) {
        bill={cap};
        NxResident* out=nullptr;
        auto status=nx_mln_create_sampleable_blit(owner,src,MLN_FORMAT_R8G8B8A8_SRGB,&out);
        CHECK(bill.images==unsigned(cap>=252));
        CHECK(bill.allocations==unsigned(cap>=256));
        if (cap<256) {
            CHECK(status==NX_MLN_UNSUPPORTED && !out && !bill.views);
        } else {
            CHECK(status==NX_MLN_OK && out && bill.views==2);
            CHECK(nx_mln_sampled_blit_view(out)!=nx_mln_resident_view(out));
            nx_mln_destroy_resident(out);
        }
        CHECK(g.live==original && !g.submits);
    }
    bill={256,0,0,0,true};
    NxResident* out=nullptr;
    CHECK(nx_mln_create_sampleable_blit(owner,src,MLN_FORMAT_R8G8B8A8_SRGB,&out)==NX_MLN_DRIVER_ERROR);
    CHECK(!out && g.live==original && bill.views==2 && bill.allocations==1);
    CHECK(nx_mln_close(&owner)==NX_MLN_OK && !owner && !g.live);
    std::puts("PASS padded blit allocation boundary and cleanup on view failure");
}
} // namespace blit_limit
void exercise(unsigned block,Fault fault) {
    g={};m={};m.fault=fault;m.block=block;
    const NxMlnConfig cfg{&dev,&queue,resolve,64,64};
    Probe probe;
    CHECK(probe.start(cfg)==NX_MLN_OK);
    if (block) {
        g.timeout=true;
        CHECK(probe.advance(0)==NX_MLN_TIMEOUT && g.pending && g.submits==block);
        const auto live=g.live,draws=probe.draws,frames=probe.frames;
        const auto ticket=probe.ticket;
        const auto transitions=nx_mln_target_transition_pending(probe.renderer);
        CHECK((block<=2 && ticket==block && !transitions) || (block>2 && !ticket && transitions));
        CHECK(m.passes==std::min(block-1,2u) && m.copies==unsigned(block==4));
        CHECK(g.invalidates==m.copies && !probe.depthPixels && probe.pixels==(block==4?128u:0u));
        CHECK(probe.advance(0)==NX_MLN_TIMEOUT);
        CHECK(probe.close()==NX_MLN_TIMEOUT && g.live==live && probe.renderer);
        // Completed waits must still be checked against the actual counter.
        g.timeout=false;
        CHECK(probe.advance(1)==NX_MLN_TIMEOUT);
        CHECK(g.pending && g.submits==block && g.live==live && probe.draws==draws && probe.frames==frames);
        CHECK(probe.ticket==ticket && nx_mln_target_transition_pending(probe.renderer)==transitions);
        CHECK(g.invalidates==m.copies);
        m.block=0;
    }
    const auto result=probe.advance(1000000);
    if (result!=NX_MLN_OK && fault==Fault::None)
        std::fprintf(stderr,"direct run failed at %u rc=%d mismatches=%u\n",probe.step,int(result),probe.mismatches);
    CHECK(result==(fault==Fault::None?NX_MLN_OK:NX_MLN_PIXEL_MISMATCH));
    CHECK(probe.step==12 && probe.frames==2 && probe.draws==3);
    CHECK(probe.pixels==128 && probe.depthPixels==128 && !probe.guardErrors);
    CHECK(!probe.ticket && probe.tickets[0]==1 && probe.tickets[1]==2);
    CHECK(probe.versions[0][0]==1 && probe.versions[0][1]==2 &&
          probe.versions[1][0]==3 && probe.versions[1][1]==4);
    CHECK(m.passes==2 && m.draws==3 && m.loads==2 && m.updates==3);
    CHECK(m.copies==2 && m.visible==2 && g.invalidates==2 && g.submits==4 && !g.pending);
    if (fault==Fault::None) {
        CHECK(m.occluded==32 && m.shaded==112 && !probe.mismatches);
        CHECK(probe.advance(0)==NX_MLN_OK && g.submits==4 && probe.draws==3);
        if (!block) std::printf("PASS direct Mln model tickets=1/2 passes=%u draws=%u pixels=%u depth=%u rejected=%u mismatches=%u guards=%u\n",
            m.passes,m.draws,probe.pixels,probe.depthPixels,m.occluded,probe.mismatches,probe.guardErrors);
    } else if (fault==Fault::CorruptRead) CHECK(probe.mismatches==2);
    else CHECK(probe.mismatches==80);
    CHECK(probe.close()==NX_MLN_OK && !probe.renderer && probe.close()==NX_MLN_OK);
    CHECK(!g.live && !g.pending && m.images.empty() && m.targets.empty() && m.pending.empty() && m.barriers.empty());
}
void allocationFailures(unsigned count) {
    const NxMlnConfig cfg{&dev,&queue,resolve,64,64};
    for (unsigned failure=1;failure<=count;++failure) {
        g={};m={};g.failAt=failure;
        Probe probe;
        auto rc=probe.start(cfg);
        if (rc==NX_MLN_OK) rc=probe.advance(1000000);
        CHECK(rc!=NX_MLN_OK && g.creates>=failure && !g.pending);
        CHECK(probe.close()==NX_MLN_OK && !probe.renderer && !g.live);
        CHECK(m.images.empty() && m.targets.empty() && m.pending.empty() && m.barriers.empty());
    }
    std::printf("PASS direct adapter releases at %u allocation failures\n",count);
}
} // namespace direct_model
} // namespace
int main() {
    using namespace direct_model;
    blit_limit::run();
    for (unsigned stop=0;stop<=4;++stop) exercise(stop,Fault::None);
    std::puts("PASS both graphics tickets and both readbacks resist repeated timeouts and early wake");
    for (auto fault:{Fault::ForgetColor,Fault::ForgetDepth,Fault::CorruptRead}) exercise(0,fault);
    std::puts("PASS independent color/depth LOAD negative controls and corrupt readback detected");
    allocationFailures(g.creates);
}
