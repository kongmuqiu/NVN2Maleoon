// Host-only function table. Model the public contracts exercised by the adapter
// and rasterize its actual indexed/non-indexed geometry. No native GPU claims.
#include "nx_mln_adapter.h"
#define MLN_NO_PROTOTYPES
#include <maleoon/maleoon.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <type_traits>
#include <vector>
#define CHECK(x) do { if (!(x)) {std::fprintf(stderr,"FAIL line %d %s\n",__LINE__,#x); std::abort();} } while (0)

struct MlnDevice_T {} dev;
struct MlnQueue_T {} queue;
struct Mock {
    unsigned live{}, creates{}, failAt{}, submits{}, waits{}, invalidates{}, lookups{}, plain{}, indexed{};
    bool timeout{}, pending{}, corrupt{}, failSubmit{}, failMap{}, hostUnavailable{}, lost{}, badMemory{};
    const char* omitted{};
} g;
struct Object { unsigned refs{}; };
struct MlnDeviceMemory_T : Object { std::vector<uint8_t> data; bool mapped{}; };
struct MlnResource_T : Object { size_t bytes{}; uint32_t w{},h{},usage{}; MlnDeviceMemory memory{}; };
struct MlnResourceView_T : Object { MlnResource image{}; };
struct MlnProgramInterface_T : Object {};
struct MlnProgramCache_T : Object {};
struct MlnProgram_T : Object { const MlnGraphicsProgramState* state{}; };
struct MlnRenderTarget_T : Object { MlnResourceView view{}; std::array<uint8_t,4> clear{}; };
struct MlnObjectGroup_T : Object {
    enum Kind { Draw, Transition, Copy, Host } kind{};
    const MlnGraphicsObjectGroupDescriptor* draw{};
    MlnResource image{},buffer{};
};
struct MlnDataGraph_T : Object { MlnRenderTarget rt{}; std::vector<MlnObjectGroup> groups; };
struct MlnSchedulingGraph_T : Object {};
struct MlnTimeline_T : Object { uint64_t signaled{}; };
namespace {
template<typename T> T make() {
    if (++g.creates==g.failAt) return nullptr;
    ++g.live;
    return new std::remove_pointer_t<T>{};
}
template<typename T> void destroy(MlnDevice d,T v) {
    CHECK(d==&dev && v && !v->refs && !g.pending && g.live);
    --g.live;
    delete v;
}
MlnStatus GetGpuMemoryProperties(MlnDevice d,MlnGpuMemoryProperties* p) {
    CHECK(d==&dev);
    p->memoryTypeCount=g.badMemory?33:2;
    p->memoryTypes[0].propertyFlags=MLN_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
    p->memoryTypes[1].propertyFlags=g.hostUnavailable?0:(MLN_MEMORY_PROPERTY_HOST_VISIBLE_BIT|MLN_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    return MLN_STATUS_SUCCESS;
}
MlnResource CreateBufferResource(MlnDevice,const MlnBufferDescriptor* ci) {
    auto r=make<MlnResource>();
    if (r) { r->usage=ci->usage; r->bytes=ci->size; }
    return r;
}
MlnResource CreateImageResource(MlnDevice,const MlnImageDescriptor* ci) {
    CHECK(ci && ci->format==MLN_FORMAT_R8G8B8A8_UNORM && ci->imageType==MLN_IMAGE_TYPE_2D &&
          ci->arrayLayers==1 && ci->mipLevels==1 && ci->tiling==MLN_IMAGE_TILING_OPTIMAL);
    CHECK((ci->usage&MLN_IMAGE_USAGE_COLOR_ATTACHMENT_BIT) && (ci->usage&MLN_IMAGE_USAGE_TRANSFER_SRC_BIT));
    auto r=make<MlnResource>();
    if (r) {
        r->w=ci->size.width; r->h=ci->size.height;
        r->bytes=4*r->w*r->h; r->usage=ci->usage;
    }
    return r;
}
void GetResourceMemoryRequirements(MlnDevice,const MlnResourceMemoryRequirementsDescriptor* q,MlnMemoryRequirements* req) {
    CHECK(q->resource);
    req->size=(q->resource->bytes+255)&~size_t(255); req->alignment=256;
    req->memoryTypeBits=q->resource->w?1:2;
}
MlnDeviceMemory AllocateMemory(MlnDevice,const MlnMemoryAllocateDescriptor* ci) {
    CHECK(ci->dedicatedResource && ci->dedicatedResource->bytes<=ci->allocationSize);
    CHECK(ci->memoryTypeIndex==(ci->dedicatedResource->w?0u:1u));
    auto m=make<MlnDeviceMemory>();
    if (m) m->data.resize(ci->allocationSize);
    return m;
}
MlnStatus BindResourceMemory(MlnDevice,const MlnBindResourceMemoryDescriptor* ci) {
    CHECK(ci->resource && ci->memory && !ci->resource->memory);
    ci->resource->memory=ci->memory; ++ci->memory->refs;
    return MLN_STATUS_SUCCESS;
}
MlnStatus MapMemory(MlnDevice,const MlnMemoryMapDescriptor* ci,void** out) {
    CHECK(ci->memory && !ci->memory->mapped && ci->size==ci->memory->data.size());
    if (g.failMap) return MLN_STATUS_OUT_OF_HOST_MEMORY;
    ci->memory->mapped=true; *out=ci->memory->data.data(); return MLN_STATUS_SUCCESS;
}
MlnStatus UnmapMemory(MlnDevice,const MlnMemoryUnmapDescriptor* ci) {
    CHECK(!g.pending && ci->memory->mapped);
    ci->memory->mapped=false; return MLN_STATUS_SUCCESS;
}
MlnStatus FlushMappedMemoryRanges(MlnDevice,u32 n,const MlnMappedMemoryRangeDescriptor* r) {
    CHECK(n==1 && r->memory->mapped && r->memory->data.size()==r->size);
    return MLN_STATUS_SUCCESS;
}
MlnStatus InvalidateMappedMemoryRanges(MlnDevice d,u32 n,const MlnMappedMemoryRangeDescriptor* r) {
    CHECK(!g.pending); ++g.invalidates;
    return FlushMappedMemoryRanges(d,n,r);
}
void DestroyResource(MlnDevice d,MlnResource r) {
    if (r->memory) { CHECK(r->memory->refs); --r->memory->refs; }
    destroy(d,r);
}
void FreeMemory(MlnDevice d,MlnDeviceMemory mem) { CHECK(!mem->mapped); destroy(d,mem); }
MlnResourceView CreateImageResourceView(MlnDevice,const MlnImageViewDescriptor* ci) {
    CHECK(ci->imageResource->w && ci->format==MLN_FORMAT_R8G8B8A8_UNORM);
    auto v=make<MlnResourceView>();
    if (v) { v->image=ci->imageResource; ++v->image->refs; }
    return v;
}
void DestroyResourceView(MlnDevice d,MlnResourceView v) { --v->image->refs; destroy(d,v); }
uint8_t byte(float f) { return uint8_t(std::lround(std::clamp(f,0.f,1.f)*255.f)); }
MlnRenderTarget CreateRenderTarget(MlnDevice,const MlnRenderTargetDescriptor* ci) {
    CHECK(ci->colorCount==1 && ci->layerCount==1 && ci->colors->storeOp==MLN_ATTACHMENT_STORE_OP_STORE &&
          ci->colors->loadOp==MLN_ATTACHMENT_LOAD_OP_CLEAR);
    auto rt=make<MlnRenderTarget>();
    if (rt) {
        rt->view=ci->colors->imageResourceView; ++rt->view->refs;
        for (unsigned i=0;i<4;++i) rt->clear[i]=byte(ci->colors->clearValue.color.f[i]);
    }
    return rt;
}
void DestroyRenderTarget(MlnDevice d,MlnRenderTarget t) { --t->view->refs; destroy(d,t); }
MlnProgramCache CreateProgramCache(MlnDevice,const MlnProgramCacheDescriptor*) { return make<MlnProgramCache>(); }
MlnProgramInterface CreateProgramInterface(MlnDevice,const MlnProgramInterfaceDescriptor* ci) {
    CHECK(!ci->bindingLayoutCount);
    return make<MlnProgramInterface>();
}
MlnProgram CreateGraphicsProgram(MlnDevice,MlnProgramCache cache,const MlnGraphicsProgramState* s) {
    CHECK(s->programInterface && cache && s->stageCount==2 && s->vertexInputState->vertexAttributeStateCount==2);
    CHECK(s->vertexInputState->vertexBindingStates->stride==sizeof(NxMlnVertex));
    CHECK(s->inputAssemblyState->topology==MLN_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST);
    auto p=make<MlnProgram>();
    if (p) { p->state=s; ++s->programInterface->refs; }
    return p;
}
void DestroyProgram(MlnDevice d,MlnProgram p) { --p->state->programInterface->refs; destroy(d,p); }
MlnObjectGroup CreateGraphicsObjectGroup(MlnDevice,const MlnGraphicsObjectGroupDescriptor* ci) {
    CHECK(ci->program && ci->commandCount==1 && ci->stateSet && ci->resourceSet);
    CHECK(ci->commands->resourceSet==ci->resourceSet && ci->commands->stateSet==ci->stateSet);
    auto og=make<MlnObjectGroup>();
    if (og) {
        og->kind=MlnObjectGroup_T::Draw; og->draw=ci;
        ++ci->program->refs;
        ++ci->resourceSet->resourceVertexBuffers->bufferResources[0]->refs;
        auto ib=ci->resourceSet->resourceIndexBuffer->bufferResource;
        if (ib) ++ib->refs;
    }
    return og;
}
MlnObjectGroup CreateBarrierObjectGroup(MlnDevice,const MlnBarrierObjectGroupDescriptor* ci) {
    CHECK(ci->memoryBarrierCount==1);
    auto og=make<MlnObjectGroup>();
    if (ci->imageMemoryBarrierCount) {
        CHECK(ci->imageMemoryBarrierCount==1 && ci->imageMemoryBarriers->newLayout==MLN_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        CHECK(ci->imageMemoryBarriers->oldLayout==MLN_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        if (og) { og->kind=MlnObjectGroup_T::Transition; og->image=ci->imageMemoryBarriers->imageResource; ++og->image->refs; }
    } else {
        CHECK(ci->memoryBarriers->dstStageMask==MLN_PROGRAM_STAGE_HOST_BIT);
        if (og) og->kind=MlnObjectGroup_T::Host;
    }
    return og;
}
MlnObjectGroup CreateTransferObjectGroup(MlnDevice,const MlnTransferObjectGroupDescriptor* ci) {
    CHECK(ci->commandCount==1 && ci->commands->type==MLN_TRANSFER_COMMAND_TYPE_COPY_IMAGE_TO_BUFFER);
    const auto& copy=*ci->commands->data.copyImageToBufferDesc;
    CHECK(copy.regionCount==1 && copy.regions->imageSize.width==copy.srcImageResource->w);
    auto og=make<MlnObjectGroup>();
    if (og) {
        og->kind=MlnObjectGroup_T::Copy; og->image=copy.srcImageResource; og->buffer=copy.dstBufferResource;
        ++og->image->refs; ++og->buffer->refs;
    }
    return og;
}
void DestroyObjectGroup(MlnDevice d,MlnObjectGroup group) {
    if (group->draw) {
        --group->draw->program->refs;
        --group->draw->resourceSet->resourceVertexBuffers->bufferResources[0]->refs;
        auto ib=group->draw->resourceSet->resourceIndexBuffer->bufferResource;
        if (ib) --ib->refs;
    }
    if (group->image) --group->image->refs;
    if (group->buffer) --group->buffer->refs;
    destroy(d,group);
}
MlnDataGraph graph(MlnRenderTarget rt,uint32_t count,const MlnObjectGroup* groups) {
    auto data=make<MlnDataGraph>();
    if (!data) return nullptr;
    if (rt) {data->rt=rt; ++rt->refs;}
    for (uint32_t i=0;i<count;++i) {
        data->groups.push_back(groups[i]); ++groups[i]->refs;
    }
    return data;
}
MlnDataGraph CreateGraphicsDataGraph(MlnDevice,const MlnGraphicsDataGraphDescriptor* ci) {
    CHECK(ci->renderTarget && ci->objectGroupCount);
    return graph(ci->renderTarget,ci->objectGroupCount,ci->objectGroups);
}
MlnDataGraph CreateTransferDataGraph(MlnDevice,const MlnTransferDataGraphDescriptor* ci) {
    CHECK(ci->objectGroupCount);
    return graph(nullptr,ci->objectGroupCount,ci->objectGroups);
}
void DestroyDataGraph(MlnDevice d,MlnDataGraph x) {
    for (auto* og:x->groups) --og->refs;
    if (x->rt) --x->rt->refs;
    destroy(d,x);
}
MlnSchedulingGraph CreateSchedulingGraph(MlnDevice,const MlnSchedulingGraphDescriptor* ci) {
    CHECK(ci->passNodeCount==3);
    for (uint32_t i=0;i<3;++i) {
        const auto& n=ci->passNodes[i];
        CHECK(n.passId==i+1 && n.depCount==(i?1u:0u));
        if (i) CHECK(n.depPasses[0].passId==i);
    }
    return make<MlnSchedulingGraph>();
}
MlnTimeline CreateTimeline(MlnDevice,const MlnTimelineDescriptor* ci) {
    CHECK(ci->type==MLN_TIMELINE_TYPE_COUNTER && !ci->initialValue);
    return make<MlnTimeline>();
}

// A flat-color software oracle consumes the uploaded bytes and the exact
// draw arguments, including offsets, firstIndex and baseVertex.
float edge(const NxMlnVertex& a,const NxMlnVertex& b,float x,float y) {
    return (b.x-a.x)*(y-a.y)-(b.y-a.y)*(x-a.x);
}
void raster(MlnResource image,const MlnGraphicsObjectGroupDescriptor& group) {
    const auto* state=group.program->state;
    for (uint32_t i=0;i<state->stageCount;++i) {
        auto* shader=state->stages[i].shaderDescriptor;
        CHECK(shader->sourceSize>=20 && static_cast<const uint32_t*>(shader->source)[0]==0x07230203u);
    }
    const auto& vb=*group.resourceSet->resourceVertexBuffers;
    const auto& ib=*group.resourceSet->resourceIndexBuffer;
    const auto& cmd=*group.commands->command;
    CHECK(vb.bindingCount==1 && vb.strides[0]==sizeof(NxMlnVertex) && vb.bufferResources[0]->memory);
    const uint8_t* bytes=vb.bufferResources[0]->memory->data.data()+vb.offsets[0];
    bool indexed=cmd.type==MLN_GRAPHICS_COMMAND_TYPE_DRAW_INDEXED;
    if (indexed) ++g.indexed; else ++g.plain;
    uint32_t count=indexed?cmd.data.drawIndexed->indexCount:cmd.data.draw->vertexCount;
    uint32_t first=indexed?cmd.data.drawIndexed->firstIndex:cmd.data.draw->firstVertex;
    CHECK(count%3==0);
    for (uint32_t j=0;j<count;j+=3) {
        NxMlnVertex v[3]{};
        for (uint32_t k=0;k<3;++k) {
            uint32_t n=first+j+k;
            if (indexed) {
                CHECK(ib.bufferResource);
                unsigned width=ib.indexType==MLN_INDEX_TYPE_UINT16?2:4;
                CHECK((uint64_t(n)+1)*width<=ib.size);
                auto* ptr=ib.bufferResource->memory->data.data()+ib.offset+width*n;
                n=0; std::memcpy(&n,ptr,width);
                n+=cmd.data.drawIndexed->vertexOffset;
            }
            CHECK((uint64_t(n)+1)*vb.strides[0]<=vb.sizes[0]);
            std::memcpy(&v[k],bytes+n*vb.strides[0],sizeof(v[k]));
        }
        for (uint32_t y=0;y<image->h;++y) for (uint32_t x=0;x<image->w;++x) {
            const float px=(x+.5f)*2/image->w-1, py=(y+.5f)*2/image->h-1;
            float e[3]{};
            for (unsigned k=0;k<3;++k) e[k]=edge(v[k],v[(k+1)%3],px,py);
            if ((e[0]<0 || e[1]<0 || e[2]<0) && (e[0]>0 || e[1]>0 || e[2]>0)) continue;
            const uint8_t rgba[]={byte(v[0].r),byte(v[0].g),byte(v[0].b),byte(v[0].a)};
            std::memcpy(image->memory->data.data()+4*(y*image->w+x),rgba,4);
        }
    }
}
MlnStatus QueueSubmit(MlnQueue q,const MlnSubmitDescriptor* ci) {
    CHECK(q==&queue && !g.pending && ci->schedulingGraphCount==1 && ci->signalTimelineCount==1);
    const auto& sg=ci->schedulingGraphs[0];
    CHECK(sg.schedulingGraph && sg.dataGraphCount==3);
    for (unsigned i=0;i<3;++i) CHECK(sg.dataGraphs[i].passId==i+1);
    auto render=sg.dataGraphs[0].dataGraph;
    auto transfer=sg.dataGraphs[1].dataGraph;
    auto host=sg.dataGraphs[2].dataGraph;
    CHECK(transfer->groups.size()==2 && host->groups.size()==1);
    CHECK(transfer->groups[0]->kind==MlnObjectGroup_T::Transition &&
          transfer->groups[1]->kind==MlnObjectGroup_T::Copy && host->groups[0]->kind==MlnObjectGroup_T::Host);
    if (g.failSubmit) return MLN_STATUS_OUT_OF_DEVICE_MEMORY;
    auto image=render->rt->view->image;
    CHECK(image==transfer->groups[0]->image && image==transfer->groups[1]->image);
    auto* pixels=image->memory->data.data();
    for (unsigned i=0;i<image->w*image->h;++i) std::memcpy(pixels+i*4,render->rt->clear.data(),4);
    for (auto* og:render->groups) raster(image,*og->draw);
    auto dst=transfer->groups[1]->buffer;
    CHECK(dst->bytes==image->bytes);
    std::memcpy(dst->memory->data.data(),pixels,image->bytes);
    if (g.corrupt) dst->memory->data[0]^=1;
    CHECK(ci->signalTimelines->value==ci->signalTimelines->timeline->signaled+1);
    ci->signalTimelines->timeline->signaled=ci->signalTimelines->value;
    ++g.submits; g.pending=true;
    return MLN_STATUS_SUCCESS;
}
MlnStatus WaitForTimelines(MlnDevice d,const MlnTimelineWaitDescriptor* ci,u64) {
    CHECK(ci->timelineCount==1 && ci->timelines[0]); // never a handle that is gone
    CHECK(d==&dev && g.pending && ci->timelineCount==1 && ci->timelines[0]->signaled==ci->values[0]);
    ++g.waits;
    if (g.timeout) return MLN_STATUS_TIMEOUT;
    g.pending=false;
    return g.lost?MLN_STATUS_DEVICE_LOST:MLN_STATUS_SUCCESS;
}
NxMlnProc lookup(NxMlnDevice d,const char* name) {
    CHECK(d==&dev && name && !std::strncmp(name,"Mln",3));
    ++g.lookups;
    if (g.omitted && !std::strcmp(name,g.omitted)) return nullptr;
#define BIND(n) if (!std::strcmp(name,"Mln" #n)) { PFN_Mln##n typed=n; return reinterpret_cast<NxMlnProc>(typed); }
    BIND(GetGpuMemoryProperties) BIND(GetResourceMemoryRequirements)
    BIND(CreateBufferResource) BIND(CreateImageResource) BIND(DestroyResource)
    BIND(AllocateMemory) BIND(BindResourceMemory) BIND(FreeMemory)
    BIND(MapMemory) BIND(UnmapMemory) BIND(FlushMappedMemoryRanges) BIND(InvalidateMappedMemoryRanges)
    BIND(CreateImageResourceView) BIND(DestroyResourceView) BIND(CreateRenderTarget) BIND(DestroyRenderTarget)
    BIND(CreateProgramCache) BIND(CreateProgramInterface) BIND(CreateGraphicsProgram) BIND(DestroyProgram)
    BIND(CreateGraphicsObjectGroup) BIND(CreateTransferObjectGroup) BIND(CreateBarrierObjectGroup) BIND(DestroyObjectGroup)
    BIND(CreateGraphicsDataGraph) BIND(CreateTransferDataGraph) BIND(DestroyDataGraph)
    BIND(CreateSchedulingGraph) BIND(CreateTimeline) BIND(QueueSubmit) BIND(WaitForTimelines)
#undef BIND
#define FREE(n) if (!std::strcmp(name,"MlnDestroy" #n)) { PFN_MlnDestroy##n typed=destroy<Mln##n>; return reinterpret_cast<NxMlnProc>(typed); }
    FREE(ProgramInterface) FREE(ProgramCache) FREE(SchedulingGraph) FREE(Timeline)
#undef FREE
    CHECK(false);
    return nullptr;
}
} // namespace
#include "engine_pass_model.inl"
