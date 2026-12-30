// C recording interface for an existing native Maleoon device and graphics queue.
// One recording owner. All resources and completion points belong to this instance.
#include "nx_mln_adapter.h"
#include "nx_mln_bindings.h"
#include "nx_mln_vertices.h"
#include "nx_mln_raster.h"
#include "nx_mln_targets.h"
#include "nx_mln_cache.h"
#include <algorithm>
#include <vector>
#ifndef MLN_NO_PROTOTYPES
#define MLN_NO_PROTOTYPES
#endif
#include <maleoon/maleoon.h>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <new>
#include <type_traits>

static_assert(std::is_same<NxMlnDevice,MlnDevice>::value, "device ABI");
static_assert(std::is_same<NxMlnQueue,MlnQueue>::value, "queue ABI");
static_assert(std::is_same<NxMlnImage,MlnResource>::value, "image ABI");
static_assert(std::is_same<NxMlnGetDeviceProcAddr,PFN_MlnGetDeviceProcAddr>::value, "GPA ABI");
static_assert(sizeof(NxMlnVertex)==24 && offsetof(NxMlnVertex,r)==8, "vertex ABI");

namespace nx_mln {
constexpr MlnFormat colorFormat=MLN_FORMAT_R8G8B8A8_UNORM;
std::atomic<uint64_t> ids{1};
NxMlnStatus status(MlnStatus s) {
    switch (s) {
    case MLN_STATUS_SUCCESS: return NX_MLN_OK;
    case MLN_STATUS_TIMEOUT:
    case MLN_STATUS_NOT_READY: return NX_MLN_TIMEOUT;
    case MLN_STATUS_DEVICE_LOST: return NX_MLN_DEVICE_LOST;
    case MLN_STATUS_OUT_OF_HOST_MEMORY:
    case MLN_STATUS_OUT_OF_DEVICE_MEMORY: return NX_MLN_NO_MEMORY;
    default: return NX_MLN_DRIVER_ERROR;
    }
}

#define NX_MLN_REQUIRED(X) \
    X(GetGpuMemoryProperties) X(GetResourceMemoryRequirements) \
    X(CreateBufferResource) X(CreateImageResource) X(DestroyResource) \
    X(AllocateMemory) X(BindResourceMemory) X(FreeMemory) \
    X(MapMemory) X(UnmapMemory) X(FlushMappedMemoryRanges) X(InvalidateMappedMemoryRanges) \
    X(CreateImageResourceView) X(DestroyResourceView) X(CreateRenderTarget) X(DestroyRenderTarget) \
    X(CreateProgramCache) X(DestroyProgramCache) X(CreateProgramInterface) X(DestroyProgramInterface) \
    X(CreateGraphicsProgram) X(DestroyProgram) \
    X(CreateGraphicsObjectGroup) X(CreateTransferObjectGroup) X(CreateBarrierObjectGroup) X(DestroyObjectGroup) \
    X(CreateGraphicsDataGraph) X(CreateTransferDataGraph) X(DestroyDataGraph) \
    X(CreateSchedulingGraph) X(DestroySchedulingGraph) \
    X(CreateTimeline) X(DestroyTimeline) X(QueueSubmit) X(WaitForTimelines) X(GetTimelineValue)

struct Api {
    PFN_MlnCreateBindingLayout createLayout{};
    PFN_MlnDestroyBindingLayout destroyLayout{};
    PFN_MlnCreateBindingSet createSet{};
    PFN_MlnDestroyBindingSet destroySet{};
    PFN_MlnUpdateBindingSets update{};
    bool loadUniform(const NxMlnConfig& c) {
        auto gpa=c.getDeviceProcAddr;
        createLayout=reinterpret_cast<PFN_MlnCreateBindingLayout>(gpa(c.device,"MlnCreateBindingLayout"));
        destroyLayout=reinterpret_cast<PFN_MlnDestroyBindingLayout>(gpa(c.device,"MlnDestroyBindingLayout"));
        createSet=reinterpret_cast<PFN_MlnCreateBindingSet>(gpa(c.device,"MlnCreateBindingSet"));
        destroySet=reinterpret_cast<PFN_MlnDestroyBindingSet>(gpa(c.device,"MlnDestroyBindingSet"));
        update=reinterpret_cast<PFN_MlnUpdateBindingSets>(gpa(c.device,"MlnUpdateBindingSets"));
        return createLayout && destroyLayout && createSet && destroySet && update;
    }
#define NX_MEMBER(name) PFN_Mln##name name{};
    NX_MLN_REQUIRED(NX_MEMBER)
#undef NX_MEMBER
    bool load(const NxMlnConfig& cfg) {
#define NX_RESOLVE(name) \
        name=reinterpret_cast<PFN_Mln##name>(cfg.getDeviceProcAddr(cfg.device,"Mln" #name)); \
        if (!name) return false;
        NX_MLN_REQUIRED(NX_RESOLVE)
#undef NX_RESOLVE
        return true;
    }
};
#undef NX_MLN_REQUIRED

struct Storage {
    MlnResource resource{};
    MlnDeviceMemory memory{};
    MlnMappedMemoryRangeDescriptor mapped{};
    void* address{};
    NxMlnStatus bind(NxMlnRenderer&,size_t hostBytes,uint64_t maxBytes=UINT64_MAX);
    void clear(NxMlnRenderer&);
};
#include "nx_mln_binding_state.h"
#include "nx_mln_target_state.h"
struct Buffer {
    Buffer* next{};
    NxMlnId id{};
    NxMlnBufferKind kind{};
    size_t bytes{};
    Storage storage{};
};
#include "nx_mln_vertex_state.h"
struct RasterVariant {
    NxMlnRasterState key{};
    MlnInputAssemblyState assembly{};
    MlnViewport viewport{};
    MlnRect2D bounds{};
    MlnViewportState viewportState{};
    MlnFormat color{};
    MlnRenderingState output{};
    MlnRasterizationState raster{};
    MlnColorBlendState blend{};
    MlnColorBlendAttachmentState paint{};
    MlnDepthStencilState depth{};
    MlnMultisampleState multisample{};
    MlnDynamicState dynamicArea{};
    MlnGraphicsProgramState state{};
    MlnProgram program{};
    MlnDevice device{};
    PFN_MlnDestroyProgram destroy{};
    std::unique_ptr<RasterVariant> next;
    ~RasterVariant() {if (program) destroy(device,program);}
};
struct Program {
    Program* next{};
    std::unique_ptr<NativeLayout> layout;
    NxMlnId id{};
    std::unique_ptr<uint32_t[]> owned[2];
    MlnShaderDescriptor shader[2]{};
    MlnShaderStageState stages[2]{};
    MlnVertexInputBindingState slot{0,sizeof(NxMlnVertex),MLN_VERTEX_INPUT_RATE_VERTEX,1};
    MlnVertexInputAttributeState attributes[16]{
        {0,0,MLN_FORMAT_R32G32_SFLOAT,0},
        {1,0,MLN_FORMAT_R32G32B32A32_SFLOAT,offsetof(NxMlnVertex,r)}};
    MlnVertexInputState vertex{};
    MlnInputAssemblyState assembly{};
    MlnViewport viewport{};
    MlnRect2D bounds{};
    MlnViewportState viewportState{};
    MlnRasterizationState raster{};
    MlnMultisampleState ms{};
    MlnDepthStencilState depth{};
    MlnColorBlendAttachmentState paint{};
    MlnColorBlendState blend{};
    MlnRenderingState output{};
    MlnDynamicState dynamic{};
    MlnGraphicsProgramState state{};
    MlnProgram handle{};
    std::unique_ptr<NativeVertices> primary;
    std::unique_ptr<VertexVariant> variants;
    std::unique_ptr<RasterVariant> rasterVariants;
    NxMlnStatus create(NxMlnRenderer&,const NxMlnProgramDesc&,uint32_t width,uint32_t height,
                       MlnProgramInterface original=MLN_NULL_HANDLE);
};
struct Packet {
    Packet* next{};
    bool barrierAfter{};
    std::unique_ptr<DrawBindings> bindingOwner;
    std::unique_ptr<VertexPacket> streams;
    std::unique_ptr<RasterVariant> transientRaster;
    MlnDepthBiasDynamicState depthBias{};
    MlnObjectGroup group{};
    MlnResourceVertexBuffers vertices{};
    MlnResourceIndexBuffer indices{};
    MlnDeviceSize offset{}, bytes{}, stride{sizeof(NxMlnVertex)};
    MlnResourceBindingSets sets{};
    MlnResourceProgramConstants constants{};
    MlnResourceSetDescriptor resources{};
    MlnViewport viewArea{};
    MlnRect2D scissorArea{};
    MlnViewportDynamicState vp{};
    MlnScissorDynamicState clip{};
    MlnStateSetDescriptor state{};
    MlnDrawCommand draw{};
    MlnDrawIndexedCommand indexed{};
    MlnGraphicsCommand native{};
    MlnGraphicsCommandDescriptor command{};
    MlnGraphicsObjectGroupDescriptor descriptor{};
    NxMlnStatus create(NxMlnRenderer&,const NxMlnDraw&,Program&,Buffer*,Buffer*,
                       const NxMlnVertexLayout*,const NxMlnVertexBindings*);
};
struct Frame {
    std::unique_ptr<Frame> next;
    bool deferred{};
    uint32_t width{},height{};
    TargetWrite colorWrite,depthWrite;
    uint64_t completedColor{};
    float depthValue{1.f};
    bool barrierBefore{},barrierAfterClear{};
    uint32_t splits{},barriers{};
    std::unique_ptr<MlnDataGraph[]> splitGraphs;
    std::unique_ptr<MlnObjectGroup[]> globalGroups;
    MlnRenderTarget resumeTarget{};
    MlnAttachmentDescriptor resumeColor{},resumeDepth{};
    MlnRenderTargetDescriptor resumeRender{};
    Storage image{}, readback{};
    Storage depth{};
    MlnResourceView depthView{};
    MlnAttachmentDescriptor depthAttachment{};
    MlnResourceView view{};
    MlnRenderTarget target{};
    Packet* first{};
    Packet* last{};
    uint32_t draws{};
    PFN_MlnCreateClearObjectGroup createClear{};
    MlnObjectGroup clearGroup{};
    MlnClearAttachment colorClear{};
    MlnClearRect clearArea{};
    MlnObjectGroup copies[3]{};
    MlnDataGraph graphs[3]{};
    MlnSchedulingGraph schedule{};
    MlnAttachmentDescriptor attachment{};
    MlnRenderTargetDescriptor render{};
    std::unique_ptr<MlnObjectGroup[]> groups;
    NxMlnStatus begin(NxMlnRenderer&,const float*);
    NxMlnStatus split(NxMlnRenderer&,uint32_t count,uint32_t markers);
    NxMlnStatus encode(NxMlnRenderer&);
    NxMlnStatus finishNativePass(NxMlnRenderer&,bool publishes);
    NxMlnStatus submit(NxMlnRenderer&,uint64_t);
    void releaseCommands(NxMlnRenderer&,bool completed);
    void releaseAttachments(NxMlnRenderer&,bool retainPixels);
    void retire(NxMlnRenderer&,bool retainPixels);
};
enum class State { Idle, Recording, Pending, Complete, Lost };
template<class T> T* find(T* entry,NxMlnId id) {
    for (;entry;entry=entry->next) if (entry->id==id) return entry;
    return nullptr;
}
} // namespace nx_mln

using namespace nx_mln;
struct NxMlnRenderer {
    NxMlnConfig cfg{};
    BindingLimits bindingLimits;
    NxMlnResourceProvider provider{};
    std::vector<uint64_t> failedPublications;
    std::vector<uint64_t> overwrittenTargets;
    PFN_MlnGetTimelineValue storageCounter{};
    bool publishingStorage{};
    NxMlnRasterState nextRaster{};
    std::unique_ptr<NativeLayout> nextLayout;
    std::unique_ptr<NativeValues> nextValues;
    NxMlnLayout layout{};
    Storage uniform{};
    MlnBindingLayout bindingLayout{};
    MlnBindingSet set{};
    Api api{};
    MlnGpuMemoryProperties properties{};
    MlnProgramInterface interfaceHandle{};
    MlnProgramCache cache{};
    bool borrowedCache{};
    size_t liveResidents{};
    MlnTimeline timeline{};
    State state{State::Idle};
    uint64_t submitted{};
    size_t pixelBytes{};
    Frame frame{};
    Frame* recording=&frame;
    TargetStore targets;
    Buffer* buffers{};
    Program* programs{};
    NxMlnStatus editable() const {
        if (state==State::Lost) return NX_MLN_DEVICE_LOST;
        return state==State::Recording || state==State::Pending ? NX_MLN_BUSY : NX_MLN_OK;
    }
    ~NxMlnRenderer();
};

namespace nx_mln {
struct VertexType {
    MlnFormat native;
    unsigned length;
};
static VertexType translate(NxMlnFormat format) {
    switch (format) {
        case NX_MLN_FLOAT2:return {MLN_FORMAT_R32G32_SFLOAT,8};
        case NX_MLN_FLOAT3:return {MLN_FORMAT_R32G32B32_SFLOAT,12};
        case NX_MLN_FLOAT4:return {MLN_FORMAT_R32G32B32A32_SFLOAT,16};
        case NX_MLN_RGBA8_UNORM:return {MLN_FORMAT_R8G8B8A8_UNORM,4};
        case NX_MLN_HALF2:return {MLN_FORMAT_R16G16_SFLOAT,4};
        default:return {MLN_FORMAT_UNDEFINED,0};
    }
}
static bool validLayout(const NxMlnLayout& input) {
    if (!input.stride || !input.count || input.count>16 || input.uniformBytes>65536 ||
        input.depth>1 || input.stride>2048) return false;
    uint32_t used=0;
    for (unsigned i=0;i<input.count;++i) {
        const auto& a=input.attributes[i];
        const auto type=translate(a.format);
        if (a.location>=16 || (used & (1u<<a.location)) || !type.length ||
            a.offset>=input.stride || type.length>input.stride-a.offset) return false;
        used|=1u<<a.location;
    }
    return true;
}
NxMlnStatus Storage::bind(NxMlnRenderer& r,size_t hostBytes,uint64_t maxBytes) {
    if (!resource) return NX_MLN_DRIVER_ERROR;
    const auto& api=r.api;
    const auto device=r.cfg.device;
    MlnResourceMemoryRequirementsDescriptor query{};
    query.resource=resource;
    MlnMemoryRequirements req{};
    api.GetResourceMemoryRequirements(device,&query,&req);
    if (!req.size || req.size<hostBytes) return NX_MLN_DRIVER_ERROR;
    // The allocation can include padding beyond the logical pixel size.
    if (req.size>maxBytes) return NX_MLN_UNSUPPORTED;
    const uint32_t needed=hostBytes?uint32_t(MLN_MEMORY_PROPERTY_HOST_VISIBLE_BIT|MLN_MEMORY_PROPERTY_HOST_COHERENT_BIT):
                                      uint32_t(MLN_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    bool compatible=false;
    for (uint32_t i=0;i<r.properties.memoryTypeCount && !memory;++i) {
        if (!(req.memoryTypeBits&(1u<<i)) || (r.properties.memoryTypes[i].propertyFlags&needed)!=needed) continue;
        compatible=true;
        MlnMemoryAllocateDescriptor a{};
        a.memoryTypeIndex=i; a.dedicatedResource=resource; a.allocationSize=req.size;
        memory=api.AllocateMemory(device,&a);
    }
    if (!memory) return compatible?NX_MLN_NO_MEMORY:NX_MLN_UNSUPPORTED;
    MlnBindResourceMemoryDescriptor b{};
    b.resource=resource; b.memory=memory;
    auto rc=status(api.BindResourceMemory(device,&b));
    if (rc!=NX_MLN_OK || !hostBytes) return rc;
    MlnMemoryMapDescriptor map{};
    map.memory=memory; map.size=req.size;
    mapped.memory=memory; mapped.size=req.size;
    rc=status(api.MapMemory(device,&map,&address));
    if (rc==NX_MLN_OK && !address) return NX_MLN_DRIVER_ERROR;
    return rc;
}
void Storage::clear(NxMlnRenderer& r) {
    if (address) {
        MlnMemoryUnmapDescriptor u{}; u.memory=memory;
        r.api.UnmapMemory(r.cfg.device,&u);
    }
    if (resource) r.api.DestroyResource(r.cfg.device,resource);
    if (memory) r.api.FreeMemory(r.cfg.device,memory);
    *this={};
}

#include "nx_mln_bindings.inl"
#include "nx_mln_vertices.inl"
#include "nx_mln_raster.inl"
#include "nx_mln_targets.inl"
NxMlnStatus Program::create(NxMlnRenderer& r,const NxMlnProgramDesc& src,uint32_t width,uint32_t height,
                             MlnProgramInterface original) {
    for (unsigned i=0;i<2;++i) {
        const auto* code=i?src.fragment:src.vertex;
        const auto bytes=i?src.fragmentBytes:src.vertexBytes;
        if (!code || bytes<20 || bytes%4 || code[0]!=0x07230203u || bytes>UINT32_MAX)
            return NX_MLN_BAD_ARGUMENT;
        owned[i].reset(new(std::nothrow) uint32_t[bytes/4]);
        if (!owned[i]) return NX_MLN_NO_MEMORY;
        std::memcpy(owned[i].get(),code,bytes);
        shader[i].source=owned[i].get(); shader[i].sourceSize=bytes;
        stages[i].stage=i?MLN_SHADER_STAGE_FRAGMENT_BIT:MLN_SHADER_STAGE_VERTEX_BIT;
        stages[i].shaderDescriptor=shader+i;
        stages[i].name="main";
    }
    slot.stride=r.layout.stride;
    for (unsigned i=0;i<r.layout.count;++i) {
        const auto& a=r.layout.attributes[i];
        attributes[i]={a.location,0,translate(a.format).native,a.offset};
    }
    vertex.vertexBindingStateCount=1; vertex.vertexBindingStates=&slot;
    vertex.vertexAttributeStateCount=r.layout.count; vertex.vertexAttributeStates=attributes;
    assembly.topology=MLN_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    viewport={0,0,float(width),float(height),0,1};
    bounds={{0,0},{width,height}};
    viewportState.viewportCount=viewportState.scissorCount=1;
    viewportState.viewports=&viewport; viewportState.scissors=&bounds;
    raster.polygonMode=MLN_POLYGON_MODE_FILL; raster.cullMode=MLN_CULL_MODE_NONE_BIT;
    raster.frontFace=MLN_FRONT_FACE_COUNTER_CLOCKWISE; raster.depthClipEnable=MLN_TRUE; raster.lineWidth=1;
    ms.rasterizationSamples=MLN_SAMPLE_COUNT_1_BIT;
    depth.depthCompareOp=MLN_COMPARE_OP_ALWAYS;
    if (r.layout.depth) {
        depth.depthWriteEnable=depth.depthTestEnable=MLN_TRUE;
        depth.depthCompareOp=MLN_COMPARE_OP_LESS;
        output.depthAttachmentFormat=MLN_FORMAT_D32_SFLOAT;
    }
    paint.srcColorBlendFactor=paint.srcAlphaBlendFactor=MLN_BLEND_FACTOR_ONE;
    paint.colorWriteMask=MLN_COLOR_COMPONENT_R_BIT|MLN_COLOR_COMPONENT_G_BIT|
                         MLN_COLOR_COMPONENT_B_BIT|MLN_COLOR_COMPONENT_A_BIT;
    blend.attachmentCount=1; blend.attachments=&paint;
    output.colorAttachmentCount=1; output.colorAttachmentFormats=&colorFormat;
    state.stageCount=2; state.stages=stages;
    state.vertexInputState=primary?&primary->input:&vertex; state.inputAssemblyState=&assembly;
    state.viewportState=&viewportState; state.rasterizationState=&raster;
    state.multisampleState=&ms; state.depthStencilState=&depth;
    state.colorBlendState=&blend; state.renderState=&output;
    state.dynamicState=&dynamic; state.programInterface=original?original:(layout?layout->handle:r.interfaceHandle);
    handle=r.api.CreateGraphicsProgram(r.cfg.device,r.cache,&state);
    return handle?NX_MLN_OK:NX_MLN_DRIVER_ERROR;
}

NxMlnStatus Packet::create(NxMlnRenderer& r,const NxMlnDraw& d,Program& p,Buffer* vb,Buffer* ib,
                            const NxMlnVertexLayout* layout,const NxMlnVertexBindings* bound) {
    auto staged=std::move(r.nextValues);
    if (!nx_mln_valid_count(r.nextRaster.topology,d.count) || !d.instanceCount) return NX_MLN_BAD_ARGUMENT;
    uint64_t vertexCount{};
    MlnProgram program=p.handle;
    const MlnVertexInputState* input=p.state.vertexInputState;
    const auto raster=r.nextRaster;
    r.nextRaster={};
    if (layout && bound) {
        streams.reset(new(std::nothrow) VertexPacket);
        if (!streams) return NX_MLN_NO_MEMORY;
        const NativeVertices* format=nullptr;
        auto rc=selectVertices(r,p,*layout,*streams,format,program);
        if (rc!=NX_MLN_OK) return rc;
        input=&format->input;
        rc=bindVertices(r,d,*format,*bound,*streams,vertices,vertexCount);
        if (rc!=NX_MLN_OK) return rc;
    } else {
        if (p.primary || !vb || vb->kind!=NX_MLN_VERTEX ||
            d.vertexOffset%4 || d.vertexOffset>=vb->bytes) return NX_MLN_BAD_ARGUMENT;
        offset=d.vertexOffset; bytes=vb->bytes-offset;
        stride=r.layout.stride;
        vertices={0,1,&vb->storage.resource,&offset,&bytes,&stride};
        vertexCount=bytes/stride;
    }
    if (p.layout) {
        if (!staged) return NX_MLN_BAD_STATE;
        auto rc=allocateBindings(r,*p.layout,*staged,bindingOwner,sets);
        if (rc!=NX_MLN_OK) return rc;
    } else {
        if (staged && (!staged->slots.empty() || !staged->info.empty())) return NX_MLN_BAD_STATE;
        if (r.set) {sets.bindingSetCount=1;sets.bindingSets=&r.set;}
    }
    const uint64_t end=uint64_t(d.first)+d.count;
    if (ib) {
        if (ib->kind!=NX_MLN_INDEX8 && ib->kind!=NX_MLN_INDEX16 && ib->kind!=NX_MLN_INDEX32)
            return NX_MLN_BAD_ARGUMENT;
        const uint32_t width=ib->kind==NX_MLN_INDEX32?4:2;
        const uint32_t scale=ib->kind==NX_MLN_INDEX8?2:1;
        const uint32_t sourceWidth=width/scale;
        if (d.indexOffset%sourceWidth || d.indexOffset>=ib->bytes || end>(ib->bytes-d.indexOffset)/sourceWidth)
            return NX_MLN_BAD_ARGUMENT;
        const uint64_t nativeOffset=d.indexOffset*scale;
        // CPU-uploaded indices are immutable during recording. Validate the
        // actual referenced vertices, including negative base-vertex offsets.
        const auto* data=static_cast<const uint8_t*>(ib->storage.address)+nativeOffset;
        for (uint64_t k=d.first;k<end;++k) {
            uint32_t element=0;
            std::memcpy(&element,data+k*width,width);
            const int64_t at=int64_t(element)+d.baseVertex;
            if (at<0 || uint64_t(at)>=vertexCount) return NX_MLN_BAD_ARGUMENT;
        }
        indices={ib->storage.resource,nativeOffset,(ib->bytes-d.indexOffset)*scale,
                 width==2?MLN_INDEX_TYPE_UINT16:MLN_INDEX_TYPE_UINT32};
        indexed={d.count,d.instanceCount,d.first,uint32_t(d.baseVertex),d.firstInstance};
        native.type=MLN_GRAPHICS_COMMAND_TYPE_DRAW_INDEXED;
        native.data.drawIndexed=&indexed;
    } else {
        if (d.indexOffset || d.baseVertex || end>vertexCount) return NX_MLN_BAD_ARGUMENT;
        draw={d.count,d.instanceCount,d.first,d.firstInstance};
        native.type=MLN_GRAPHICS_COMMAND_TYPE_DRAW;
        native.data.draw=&draw;
    }
    resources.resourceVertexBuffers=&vertices; resources.resourceIndexBuffer=&indices;
    resources.resourceBindingSets=&sets; resources.resourceProgramConstants=&constants;
    state.viewport=&vp; state.scissor=&clip; state.dynamicState=&p.dynamic;
    state.topology=p.assembly.topology; state.lineWidth=p.raster.lineWidth;
    state.cullMode=p.raster.cullMode; state.frontFace=p.raster.frontFace;
    state.depthTestEnable=p.depth.depthTestEnable;
    state.depthWriteEnable=p.depth.depthWriteEnable;
    state.depthCompareOp=p.depth.depthCompareOp;
    if (const auto rc=selectRaster(r,p,input,*this,raster,program);rc!=NX_MLN_OK) return rc;
    command.command=&native; command.resourceSet=&resources; command.stateSet=&state;
    descriptor.program=program; descriptor.resourceSet=&resources; descriptor.stateSet=&state;
    descriptor.commandCount=1; descriptor.commands=&command;
    group=r.api.CreateGraphicsObjectGroup(r.cfg.device,&descriptor);
    return group?NX_MLN_OK:NX_MLN_DRIVER_ERROR;
}

NxMlnStatus Frame::begin(NxMlnRenderer& r,const float* color) {
    if (!width) width=r.cfg.width;
    if (!height) height=r.cfg.height;
    const auto& api=r.api;
    const auto d=r.cfg.device;
    MlnImageDescriptor ci{};
    const MlnFormat format=colorWrite.plane()?colorWrite.plane()->format:colorFormat;
    const size_t pixelBytes=colorWrite.plane()?colorWrite.plane()->pixelBytes:4;
    const size_t totalBytes=size_t(width)*height*pixelBytes;
    ci.imageType=MLN_IMAGE_TYPE_2D; ci.format=format;
    ci.size={width,height,1}; ci.arrayLayers=ci.mipLevels=1;
    ci.samples=MLN_SAMPLE_COUNT_1_BIT; ci.tiling=MLN_IMAGE_TILING_OPTIMAL;
    ci.usage=MLN_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|MLN_IMAGE_USAGE_TRANSFER_SRC_BIT;
    if (colorWrite.plane()) ci.usage|=MLN_IMAGE_USAGE_SAMPLED_BIT;
    if (colorWrite.upload) ci.usage|=MLN_IMAGE_USAGE_TRANSFER_DST_BIT;
    NxMlnStatus rc=NX_MLN_OK;
    if (colorWrite.load) {
        image=colorWrite.prior?colorWrite.prior->image:colorWrite.load->storage;
        view=colorWrite.prior?colorWrite.prior->view:colorWrite.load->view;
    } else {
        image.resource=api.CreateImageResource(d,&ci);
        rc=image.bind(r,0);
        if (rc!=NX_MLN_OK) return rc;
    }
    if (!deferred) {
        MlnBufferDescriptor desc{};
        desc.size=totalBytes; desc.usage=MLN_BUFFER_USAGE_TRANSFER_DST_BIT;
        readback.resource=api.CreateBufferResource(d,&desc);
        if ((rc=readback.bind(r,totalBytes))!=NX_MLN_OK) return rc;
        std::memset(readback.address,0xc3,totalBytes);
        if ((rc=status(api.FlushMappedMemoryRanges(d,1,&readback.mapped)))!=NX_MLN_OK) return rc;
    }
    MlnImageViewDescriptor vi{};
    vi.imageResource=image.resource; vi.viewType=MLN_IMAGE_VIEW_TYPE_2D; vi.format=format;
    vi.subresourceRange={MLN_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
    if (!view) view=api.CreateImageResourceView(d,&vi);
    if (!view) return NX_MLN_DRIVER_ERROR;
    attachment.imageResourceView=view; attachment.imageLayout=MLN_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    if (colorWrite.upload) {
        rc=colorWrite.upload->build(r,*colorWrite.plane(),image.resource);
        if (rc!=NX_MLN_OK) return rc;
    }
    attachment.loadOp=((colorWrite.load && !colorWrite.reuseClear) || colorWrite.upload)?MLN_ATTACHMENT_LOAD_OP_LOAD:
        (createClear?MLN_ATTACHMENT_LOAD_OP_DONT_CARE:MLN_ATTACHMENT_LOAD_OP_CLEAR);
    attachment.storeOp=MLN_ATTACHMENT_STORE_OP_STORE;
    std::memcpy(attachment.clearValue.color.f,color,4*sizeof(float));
    render.renderArea={{0,0},{width,height}}; render.layerCount=1;
    render.colorCount=1; render.colors=&attachment;
    if (r.layout.depth || depthWrite.plane()) {
        ci.format=MLN_FORMAT_D32_SFLOAT;
        ci.usage=MLN_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
        if (depthWrite.plane()) ci.usage|=MLN_IMAGE_USAGE_SAMPLED_BIT|MLN_IMAGE_USAGE_TRANSFER_SRC_BIT;
        if (depthWrite.upload) ci.usage|=MLN_IMAGE_USAGE_TRANSFER_DST_BIT;
        if (depthWrite.load) {
            depth=depthWrite.prior?depthWrite.prior->depth:depthWrite.load->storage;
            depthView=depthWrite.prior?depthWrite.prior->depthView:depthWrite.load->view;
        } else {
            depth.resource=api.CreateImageResource(d,&ci);
            if ((rc=depth.bind(r,0))!=NX_MLN_OK) return rc;
        }
        vi.imageResource=depth.resource;
        vi.format=ci.format;
        vi.subresourceRange.aspectMask=MLN_IMAGE_ASPECT_DEPTH_BIT;
        if (!depthView) depthView=api.CreateImageResourceView(d,&vi);
        if (!depthView) return NX_MLN_DRIVER_ERROR;
        depthAttachment.imageResourceView=depthView;
        depthAttachment.imageLayout=MLN_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        if (depthWrite.upload) {
            rc=depthWrite.upload->build(r,*depthWrite.plane(),depth.resource);
            if (rc!=NX_MLN_OK) return rc;
        }
        depthAttachment.loadOp=((depthWrite.load && !depthWrite.reuseClear) || depthWrite.upload)?
            MLN_ATTACHMENT_LOAD_OP_LOAD:MLN_ATTACHMENT_LOAD_OP_CLEAR;
        depthAttachment.storeOp=depthWrite.plane()?MLN_ATTACHMENT_STORE_OP_STORE:MLN_ATTACHMENT_STORE_OP_DONT_CARE;
        depthAttachment.clearValue.depthStencil.depth=depthValue;
        render.depth=&depthAttachment;
    }
    target=api.CreateRenderTarget(d,&render);
    return target?NX_MLN_OK:NX_MLN_DRIVER_ERROR;
}

// Keep global barriers outside graphics passes. Each resume graph loads
// the exact same attachment views, while an ALL_COMMANDS scheduling edge
// orders every adjacent pair. No additional CPU wait or public ticket.
NxMlnStatus Frame::split(NxMlnRenderer& r,uint32_t count,uint32_t markers) {
    if (!count || !markers || markers>(UINT32_MAX-3u)/2u) return NX_MLN_BAD_ARGUMENT;
    const auto& api=r.api;
    const auto d=r.cfg.device;
    splitGraphs.reset(new(std::nothrow) MlnDataGraph[2*markers+1]{});
    globalGroups.reset(new(std::nothrow) MlnObjectGroup[markers]{});
    if (!splitGraphs || !globalGroups) return NX_MLN_NO_MEMORY;
    const bool resume=markers>uint32_t(barrierBefore)+uint32_t(last?last->barrierAfter:barrierAfterClear);
    if (resume) {
        if (render.depth && depthAttachment.storeOp!=MLN_ATTACHMENT_STORE_OP_STORE) {
            // Preserve depth only when a later graphics graph will read it.
            depthAttachment.storeOp=MLN_ATTACHMENT_STORE_OP_STORE;
            auto stored=api.CreateRenderTarget(d,&render);
            if (!stored) return NX_MLN_DRIVER_ERROR;
            api.DestroyRenderTarget(d,target);
            target=stored;
        }
        resumeRender=render;
        resumeColor=attachment;
        resumeColor.loadOp=MLN_ATTACHMENT_LOAD_OP_LOAD;
        resumeRender.colors=&resumeColor;
        if (render.depth) {
            resumeDepth=depthAttachment;
            resumeDepth.loadOp=MLN_ATTACHMENT_LOAD_OP_LOAD;
            resumeRender.depth=&resumeDepth;
        }
        resumeTarget=api.CreateRenderTarget(d,&resumeRender);
        if (!resumeTarget) return NX_MLN_DRIVER_ERROR;
    }
    uint32_t firstGroup=0;
    auto renderTo=[&](uint32_t end)->bool {
        if (end==firstGroup) return true;
        MlnGraphicsDataGraphDescriptor g{};
        g.renderTarget=firstGroup?resumeTarget:target;
        if (!g.renderTarget || end>count || firstGroup>end) return false;
        g.objectGroupCount=end-firstGroup;
        g.objectGroups=groups.get()+firstGroup;
        auto created=api.CreateGraphicsDataGraph(d,&g);
        if (!created) return false;
        splitGraphs[splits++]=created;
        firstGroup=end;return true;
    };
    auto order=[&](uint32_t end)->bool {
        if (!renderTo(end)) return false;
        MlnMemoryBarrier memory{};
        memory.srcStageMask=memory.dstStageMask=MLN_PROGRAM_STAGE_ALL_COMMANDS_BIT;
        memory.srcAccessMask=memory.dstAccessMask=MLN_ACCESS_MEMORY_READ_BIT|MLN_ACCESS_MEMORY_WRITE_BIT;
        MlnBarrierObjectGroupDescriptor desc{};
        desc.memoryBarrierCount=1;desc.memoryBarriers=&memory;
        // A prior LOAD may follow an intervening shader read. Restore the
        // view's actual last layout, never the layout of an unrelated pass.
        MlnImageMemoryBarrier restore[2]{};
        uint32_t restoring=0;
        for (unsigned i=0;!end && i<2;++i) {
            const auto& dst=i?depthWrite:colorWrite;
            const auto* prior=dst.prior;
            MlnImageLayout old{};
            if (prior) {
                const auto& writer=i?prior->depthWrite:prior->colorWrite;
                old=writer.sampled?MLN_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL:
                    (i?MLN_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL:MLN_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
            } else if (dst.load) old=dst.load->layout;
            else continue;
            const auto nextLayout=i?MLN_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL:MLN_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            if (old==nextLayout) continue;
            auto& tr=restore[restoring++];
            tr.imageResource=i?depth.resource:image.resource;
            tr.subresourceRange={i?MLN_IMAGE_ASPECT_DEPTH_BIT:MLN_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
            tr.oldLayout=old;
            tr.newLayout=nextLayout;
            tr.srcStageMask=tr.dstStageMask=MLN_PROGRAM_STAGE_ALL_COMMANDS_BIT;
            tr.srcAccessMask=MLN_ACCESS_MEMORY_READ_BIT|MLN_ACCESS_MEMORY_WRITE_BIT;
            tr.dstAccessMask=i?MlnAccessFlags(MLN_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT|MLN_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT):
                MlnAccessFlags(MLN_ACCESS_COLOR_ATTACHMENT_READ_BIT|MLN_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
        }
        if (restoring) {desc.imageMemoryBarrierCount=restoring;desc.imageMemoryBarriers=restore;}
        auto fence=api.CreateBarrierObjectGroup(d,&desc);
        if (!fence) return false;
        globalGroups[barriers++]=fence;
        MlnTransferDataGraphDescriptor graph{};
        graph.objectGroupCount=1;graph.objectGroups=globalGroups.get()+barriers-1;
        auto created=api.CreateTransferDataGraph(d,&graph);
        if (!created) return false;
        splitGraphs[splits++]=created;
        return true;
    };
    if (barrierBefore && !order(0)) return NX_MLN_DRIVER_ERROR;
    uint32_t i=clearGroup?1u:0u;
    if (barrierAfterClear && !order(i)) return NX_MLN_DRIVER_ERROR;
    for (auto* p=first;p;p=p->next) {
        ++i;
        if (p->barrierAfter && !order(i)) return NX_MLN_DRIVER_ERROR;
    }
    return renderTo(count)?NX_MLN_OK:NX_MLN_DRIVER_ERROR;
}

NxMlnStatus Frame::finishNativePass(NxMlnRenderer& r,bool publishes) {
    // The attachment itself is the authoritative storage. This path creates
    // no staging allocation, host mapping or image-to-buffer copy. Both the
    // consumer and presentation layouts are established by the producer.
    const auto& api=r.api;
    const auto d=r.cfg.device;
    MlnImageMemoryBarrier images[2]{};
    MlnMemoryBarrier memory{};
    memory.srcStageMask=memory.dstStageMask=MLN_PROGRAM_STAGE_ALL_COMMANDS_BIT;
    memory.srcAccessMask=MLN_ACCESS_MEMORY_READ_BIT|MLN_ACCESS_MEMORY_WRITE_BIT;
    uint32_t count=0;
    for (uint32_t i=0;i<2;++i) {
        const auto& dst=i?depthWrite:colorWrite;
        if (!dst.plane() || dst.store==TargetWrite::Discard) continue;
        auto& b=images[count++];
        b.imageResource=i?depth.resource:image.resource;
        b.subresourceRange={i?MLN_IMAGE_ASPECT_DEPTH_BIT:MLN_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
        b.oldLayout=i?MLN_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL:MLN_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        b.newLayout=dst.sampled?MLN_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL:MLN_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        b.srcStageMask=b.dstStageMask=MLN_PROGRAM_STAGE_ALL_COMMANDS_BIT;
        b.srcAccessMask=memory.srcAccessMask;
        b.dstAccessMask=dst.sampled?MLN_ACCESS_SHADER_READ_BIT:MLN_ACCESS_TRANSFER_READ_BIT;
        memory.dstAccessMask|=b.dstAccessMask;
    }
    MlnBarrierObjectGroupDescriptor end{};
    // Even if both stores are omitted, keep the ordering and visibility
    // of other memory operations in this pass.
    if (!count) memory.dstAccessMask=MLN_ACCESS_MEMORY_READ_BIT;
    end.memoryBarrierCount=1;end.memoryBarriers=&memory;
    end.imageMemoryBarrierCount=count;end.imageMemoryBarriers=count?images:nullptr;
    copies[0]=api.CreateBarrierObjectGroup(d,&end);
    if (!copies[0]) return NX_MLN_DRIVER_ERROR;
    MlnTransferDataGraphDescriptor transfer{};
    transfer.objectGroupCount=1;transfer.objectGroups=copies;
    graphs[1]=api.CreateTransferDataGraph(d,&transfer);
    if (!graphs[1]) return NX_MLN_DRIVER_ERROR;
    // Graphics SSBO writes may still have CPU consumers. Preserve their
    // memory visibility even when the color plane is never downloaded.
    if (publishes) {
        MlnMemoryBarrier host{};
        host.srcStageMask=MLN_PROGRAM_STAGE_ALL_COMMANDS_BIT;host.srcAccessMask=MLN_ACCESS_MEMORY_WRITE_BIT;
        host.dstStageMask=MLN_PROGRAM_STAGE_HOST_BIT;host.dstAccessMask=MLN_ACCESS_MEMORY_READ_BIT;
        MlnBarrierObjectGroupDescriptor visible{};
        visible.memoryBarrierCount=1;visible.memoryBarriers=&host;
        copies[2]=api.CreateBarrierObjectGroup(d,&visible);
        if (!copies[2]) return NX_MLN_DRIVER_ERROR;
        transfer.objectGroups=copies+2;
        graphs[2]=api.CreateTransferDataGraph(d,&transfer);
        if (!graphs[2]) return NX_MLN_DRIVER_ERROR;
    }
    return NX_MLN_OK;
}

#include "nx_mln_store_policy.inl"
NxMlnStatus Frame::encode(NxMlnRenderer& r) {
    if (auto rc=selectStores(r,*this);rc!=NX_MLN_OK) return rc;
    const auto& api=r.api;
    const auto d=r.cfg.device;
    if (createClear && draws==UINT32_MAX) return NX_MLN_NO_MEMORY;
    groups.reset(new(std::nothrow) MlnObjectGroup[draws+(createClear?1u:0u)]);
    if (!groups) return NX_MLN_NO_MEMORY;
    uint32_t n=0;
    if (createClear) {
        colorClear.aspectMask=MLN_IMAGE_ASPECT_COLOR_BIT;
        colorClear.colorAttachment=0;
        colorClear.clearValue=attachment.clearValue;
        clearArea={render.renderArea,0,1};
        MlnClearObjectGroupDescriptor ci{};
        ci.attachmentCount=1;ci.attachments=&colorClear;
        ci.rectCount=1;ci.rects=&clearArea;
        clearGroup=createClear(d,&ci);
        if (!clearGroup) return NX_MLN_DRIVER_ERROR;
        groups[n++]=clearGroup;
    }
    uint64_t markers=uint32_t(barrierBefore)+uint32_t(barrierAfterClear);
    bool publishes=false;
    for (auto* p=first;p;p=p->next) {
        groups[n++]=p->group;
        markers+=p->barrierAfter;
        publishes|=p->bindingOwner && p->bindingOwner->storageWrites;
    }
    if (publishes && !r.storageCounter) {
        if (!r.provider.finish) return NX_MLN_UNSUPPORTED;
        r.storageCounter=reinterpret_cast<PFN_MlnGetTimelineValue>(
            r.cfg.getDeviceProcAddr(r.cfg.device,"MlnGetTimelineValue"));
        if (!r.storageCounter) return NX_MLN_MISSING_API;
        // No allocation may be needed to remember a failed writeback once
        // the driver has consumed this submission.
        const auto rc=guardBindings([&]()->NxMlnStatus {
            r.failedPublications.reserve(r.failedPublications.size()+1);
            return NX_MLN_OK;
        });
        if (rc!=NX_MLN_OK) return rc;
    }
    if (markers) {
        if (markers>(UINT32_MAX-3u)/2u) return NX_MLN_NO_MEMORY;
        if (const auto rc=split(r,n,uint32_t(markers));rc!=NX_MLN_OK) return rc;
    } else {
        MlnGraphicsDataGraphDescriptor graphics{};
        graphics.renderTarget=target; graphics.objectGroupCount=n; graphics.objectGroups=groups.get();
        graphs[0]=api.CreateGraphicsDataGraph(d,&graphics);
        if (!graphs[0]) return NX_MLN_DRIVER_ERROR;
    }

    if (deferred) return finishNativePass(r,publishes);
    MlnImageMemoryBarrier transition{};
    transition.imageResource=image.resource;
    transition.subresourceRange={MLN_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
    transition.oldLayout=MLN_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    transition.newLayout=MLN_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    transition.srcStageMask=transition.dstStageMask=MLN_PROGRAM_STAGE_ALL_COMMANDS_BIT;
    transition.srcAccessMask=MLN_ACCESS_MEMORY_READ_BIT|MLN_ACCESS_MEMORY_WRITE_BIT;
    transition.dstAccessMask=MLN_ACCESS_TRANSFER_READ_BIT;
    MlnMemoryBarrier mem{};
    mem.srcStageMask=transition.srcStageMask; mem.srcAccessMask=transition.srcAccessMask;
    mem.dstStageMask=transition.dstStageMask; mem.dstAccessMask=transition.dstAccessMask;
    MlnBarrierObjectGroupDescriptor barrier{};
    barrier.memoryBarrierCount=1; barrier.memoryBarriers=&mem;
    barrier.imageMemoryBarrierCount=1; barrier.imageMemoryBarriers=&transition;
    copies[0]=api.CreateBarrierObjectGroup(d,&barrier);
    if (!copies[0]) return NX_MLN_DRIVER_ERROR;

    MlnBufferImageCopyRegion region{};
    region.imageSubresource={MLN_IMAGE_ASPECT_COLOR_BIT,0,0,1};
    region.imageSize={width,height,1};
    MlnCopyImageToBufferDescriptor copy{};
    copy.srcImageResource=image.resource; copy.dstBufferResource=readback.resource;
    copy.regionCount=1; copy.regions=&region;
    MlnTransferCommandDescriptor command{};
    command.type=MLN_TRANSFER_COMMAND_TYPE_COPY_IMAGE_TO_BUFFER;
    command.data.copyImageToBufferDesc=&copy;
    MlnTransferObjectGroupDescriptor transfer{};
    transfer.commandCount=1; transfer.commands=&command;
    copies[1]=api.CreateTransferObjectGroup(d,&transfer);
    if (!copies[1]) return NX_MLN_DRIVER_ERROR;
    MlnTransferDataGraphDescriptor data{};
    data.objectGroupCount=2; data.objectGroups=copies;
    graphs[1]=api.CreateTransferDataGraph(d,&data);
    if (!graphs[1]) return NX_MLN_DRIVER_ERROR;

    MlnMemoryBarrier host{};
    host.srcStageMask=MLN_PROGRAM_STAGE_ALL_TRANSFER_BIT; host.srcAccessMask=MLN_ACCESS_TRANSFER_WRITE_BIT;
    if (publishes) {
        host.srcStageMask=MLN_PROGRAM_STAGE_ALL_COMMANDS_BIT;
        host.srcAccessMask=MLN_ACCESS_MEMORY_WRITE_BIT|MLN_ACCESS_TRANSFER_WRITE_BIT;
    }
    host.dstStageMask=MLN_PROGRAM_STAGE_HOST_BIT; host.dstAccessMask=MLN_ACCESS_MEMORY_READ_BIT;
    MlnBarrierObjectGroupDescriptor visibility{};
    visibility.memoryBarrierCount=1; visibility.memoryBarriers=&host;
    // The producer's last graph runs before the consuming pass through
    // the ALL_COMMANDS edges in Frame::submit. Give sampled views their
    // declared read-only layouts before any consumer can execute.
    MlnImageMemoryBarrier sampled[2]{};
    uint32_t reads=0;
    for (unsigned i=0;i<2;++i) {
        if (!(i?depthWrite.sampled:colorWrite.sampled)) continue;
        auto& b=sampled[reads++];
        b.imageResource=i?depth.resource:image.resource;
        b.subresourceRange={i?MLN_IMAGE_ASPECT_DEPTH_BIT:MLN_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
        b.oldLayout=i?MLN_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL:MLN_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        b.newLayout=MLN_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        b.srcStageMask=b.dstStageMask=MLN_PROGRAM_STAGE_ALL_COMMANDS_BIT;
        b.srcAccessMask=MLN_ACCESS_MEMORY_READ_BIT|MLN_ACCESS_MEMORY_WRITE_BIT;
        b.dstAccessMask=MLN_ACCESS_SHADER_READ_BIT;
    }
    if (reads) {visibility.imageMemoryBarrierCount=reads;visibility.imageMemoryBarriers=sampled;}
    copies[2]=api.CreateBarrierObjectGroup(d,&visibility);
    if (!copies[2]) return NX_MLN_DRIVER_ERROR;
    data.objectGroupCount=1; data.objectGroups=copies+2;
    graphs[2]=api.CreateTransferDataGraph(d,&data);
    if (!graphs[2]) return NX_MLN_DRIVER_ERROR;

    return NX_MLN_OK;
}

NxMlnStatus Frame::submit(NxMlnRenderer& r,uint64_t ticket) {
    const auto& api=r.api;
    const auto d=r.cfg.device;
    r.storageCounter=nullptr;
    r.overwrittenTargets.clear();
    // Compile all graphs before the only queue submit. No earlier color
    // or depth write can escape if a later pass fails validation.
    uint32_t total=0;
    for (Frame* f=this;f;f=f->next.get()) {
        if (!f->draws && !f->createClear) return NX_MLN_BAD_STATE;
        if (auto rc=f->encode(r);rc!=NX_MLN_OK) return rc;
        const uint64_t count=uint64_t(f->splits?f->splits:1)+1+(f->graphs[2]?1u:0u)+
            (f->colorWrite.upload?1u:0u)+(f->depthWrite.upload?1u:0u);
        if (count>UINT32_MAX-total) return NX_MLN_NO_MEMORY;
        total+=uint32_t(count);
    }
    if (r.storageCounter) {
        const auto rc=guardBindings([&]()->NxMlnStatus {
            for (Frame* f=this;f;f=f->next.get()) {
                for (auto* write:{&f->colorWrite,&f->depthWrite})
                    if (write->load && !write->prior)
                        r.overwrittenTargets.push_back(write->load->serial);
            }
            return NX_MLN_OK;
        });
        if (rc!=NX_MLN_OK) return rc;
    }
    MlnPassNodeDescriptor fixedNodes[3]{};
    MlnPassNodeDependencyDescriptor fixedEdges[2]{};
    MlnDataGraphSubmitDescriptor fixedPasses[3]{};
    std::unique_ptr<MlnPassNodeDescriptor[]> extraNodes;
    std::unique_ptr<MlnPassNodeDependencyDescriptor[]> extraEdges;
    std::unique_ptr<MlnDataGraphSubmitDescriptor[]> extraPasses;
    if (total>3) {
        extraNodes.reset(new(std::nothrow) MlnPassNodeDescriptor[total]{});
        extraEdges.reset(new(std::nothrow) MlnPassNodeDependencyDescriptor[total-1]{});
        extraPasses.reset(new(std::nothrow) MlnDataGraphSubmitDescriptor[total]{});
        if (!extraNodes || !extraEdges || !extraPasses) return NX_MLN_NO_MEMORY;
    }
    auto* nodes=total>3?extraNodes.get():fixedNodes;
    auto* edges=total>3?extraEdges.get():fixedEdges;
    auto* passes=total>3?extraPasses.get():fixedPasses;
    uint32_t cursor=0;
    for (Frame* f=this;f;f=f->next.get()) {
        if (f->colorWrite.upload) passes[cursor++].dataGraph=f->colorWrite.upload->graph;
        if (f->depthWrite.upload) passes[cursor++].dataGraph=f->depthWrite.upload->graph;
        if (f->splits) {
            for (uint32_t i=0;i<f->splits;++i) passes[cursor++].dataGraph=f->splitGraphs[i];
        } else passes[cursor++].dataGraph=f->graphs[0];
        passes[cursor++].dataGraph=f->graphs[1];
        if (f->graphs[2]) passes[cursor++].dataGraph=f->graphs[2];
    }
    for (uint32_t i=0;i<total;++i) {
        nodes[i].passId=i+1;
        if (i) {
            auto& edge=edges[i-1];
            edge.passId=nodes[i-1].passId;
            edge.srcStage=edge.dstStage=MLN_PROGRAM_STAGE_ALL_COMMANDS_BIT;
            nodes[i].depCount=1; nodes[i].depPasses=&edge;
        }
        passes[i].passId=i+1;
    }
    MlnSchedulingGraphDescriptor plan{};
    plan.passNodeCount=total; plan.passNodes=nodes;
    schedule=api.CreateSchedulingGraph(d,&plan);
    if (!schedule) return NX_MLN_DRIVER_ERROR;
    MlnSchedulingGraphSubmitDescriptor work{};
    work.schedulingGraph=schedule; work.dataGraphCount=total; work.dataGraphs=passes;
    MlnTimelineSubmitDescriptor signal{};
    signal.timeline=r.timeline; signal.value=ticket;
    MlnSubmitDescriptor submit{};
    submit.schedulingGraphCount=1; submit.schedulingGraphs=&work;
    submit.signalTimelineCount=1; submit.signalTimelines=&signal;
    return status(api.QueueSubmit(r.cfg.queue,&submit));
}

void Frame::releaseCommands(NxMlnRenderer& r,bool retainPixels) {
    const auto& api=r.api;
    const auto d=r.cfg.device;
    if (schedule) api.DestroySchedulingGraph(d,schedule);
    schedule={};
    for (auto* binding:{&colorWrite,&depthWrite}) if (binding->upload) {
        binding->upload->release(r);
        binding->upload.reset();
    }
    for (auto& graph:graphs) { if (graph) api.DestroyDataGraph(d,graph); graph={}; }
    for (uint32_t i=0;i<splits;++i) api.DestroyDataGraph(d,splitGraphs[i]);
    for (uint32_t i=0;i<barriers;++i) api.DestroyObjectGroup(d,globalGroups[i]);
    splitGraphs.reset();globalGroups.reset();splits=barriers=0;
    barrierBefore=barrierAfterClear=false;
    if (resumeTarget) api.DestroyRenderTarget(d,resumeTarget);
    resumeTarget={};resumeRender={};resumeColor={};resumeDepth={};
    for (auto& copy:copies) { if (copy) api.DestroyObjectGroup(d,copy); copy={}; }
    while (first) {
        Packet* item=first; first=item->next;
        if (item->group) api.DestroyObjectGroup(d,item->group);
        if (item->bindingOwner) item->bindingOwner->completed=retainPixels;
        delete item;
    }
    if (clearGroup) api.DestroyObjectGroup(d,clearGroup);
    clearGroup={};createClear=nullptr;
    last=nullptr; draws=0; groups.reset();
    if (target) api.DestroyRenderTarget(d,target);
    target={};
}

void Frame::releaseAttachments(NxMlnRenderer& r,bool retainPixels) {
    const auto& api=r.api;
    const auto d=r.cfg.device;
    if (completedColor) {
        auto* plane=r.targets.find(completedColor);
        if (plane) plane->exposed=false;
    }
    completedColor=retainPixels && colorWrite.plane()?colorWrite.plane()->serial:0;
    r.targets.finish(r,colorWrite,image,view,&readback,retainPixels);
    r.targets.finish(r,depthWrite,depth,depthView,nullptr,retainPixels);
    depthValue=1.f;
    if (view) api.DestroyResourceView(d,view);
    if (depthView) api.DestroyResourceView(d,depthView);
    depthView={};
    depth.clear(r);
    target={}; view={};attachment={};depthAttachment={};render={};
    if (!retainPixels) image.clear(r);
    if (!retainPixels) readback.clear(r);
    width=height=0;
    deferred=false;
}

void Frame::retire(NxMlnRenderer& r,bool retainPixels) {
    // A later target can borrow an earlier view. Retire all graphs and draw
    // leases before destroying any image or recycling its logical serial.
    for (Frame* f=this;f;f=f->next.get()) f->releaseCommands(r,retainPixels);
    uint64_t color=0;
    for (Frame* f=this;f;f=f->next.get()) {
        f->releaseAttachments(r,retainPixels);
        color=f->completedColor;
    }
    completedColor=color;
    while (next) {
        auto old=std::move(next);
        next=std::move(old->next);
    }
    if (this==&r.frame) r.recording=this;
}
} // namespace nx_mln

NxMlnRenderer::~NxMlnRenderer() {
    nextLayout.reset();
    nextValues.reset();
    frame.retire(*this,false);
    targets.clear(*this);
    while (buffers) {
        Buffer* b=buffers; buffers=b->next;
        b->storage.clear(*this);
        delete b;
    }
    while (programs) {
        Program* p=programs; programs=p->next;
        api.DestroyProgram(cfg.device,p->handle);
        delete p;
    }
    if (cache && !borrowedCache) api.DestroyProgramCache(cfg.device,cache);
    if (interfaceHandle) api.DestroyProgramInterface(cfg.device,interfaceHandle);
    if (set) api.destroySet(cfg.device,set);
    if (bindingLayout) api.destroyLayout(cfg.device,bindingLayout);
    uniform.clear(*this);
    if (timeline) api.DestroyTimeline(cfg.device,timeline);
}

extern "C" {
NxMlnStatus nx_mln_renderer_cache(NxMlnRenderer* r,NxMlnDevice device,NxMlnNativeCache cache) {
    if (!r || !device || !cache || device!=r->cfg.device) return NX_MLN_BAD_ARGUMENT;
    if (r->state!=State::Idle || r->programs || r->nextLayout || r->submitted) return NX_MLN_BUSY;
    if (r->cache==cache) return r->borrowedCache?NX_MLN_OK:NX_MLN_BAD_ARGUMENT;
    if (r->cache && !r->borrowedCache) r->api.DestroyProgramCache(device,r->cache);
    r->cache=cache;
    r->borrowedCache=true;
    return NX_MLN_OK;
}
NxMlnStatus nx_mln_open(const NxMlnConfig* cfg,NxMlnRenderer** out) {
    const NxMlnLayout input{sizeof(NxMlnVertex),2,
        {{0,0,NX_MLN_FLOAT2},{1,offsetof(NxMlnVertex,r),NX_MLN_FLOAT4}},0,0};
    return nx_mln_open_ex(cfg,&input,out);
}
NxMlnStatus nx_mln_open_ex(const NxMlnConfig* cfg,const NxMlnLayout* layout,NxMlnRenderer** out) {
    if (!out) return NX_MLN_BAD_ARGUMENT;
    *out=nullptr;
    if (!layout || !validLayout(*layout)) return NX_MLN_BAD_ARGUMENT;
    if (!cfg || !cfg->device || !cfg->queue || !cfg->getDeviceProcAddr || !cfg->width || !cfg->height ||
        cfg->width>SIZE_MAX/4/cfg->height) return NX_MLN_BAD_ARGUMENT;
    std::unique_ptr<NxMlnRenderer> r(new(std::nothrow) NxMlnRenderer);
    if (!r) return NX_MLN_NO_MEMORY;
    r->cfg=*cfg; r->pixelBytes=size_t(cfg->width)*cfg->height*4;
    r->layout=*layout;
    if (!r->api.load(*cfg)) return NX_MLN_MISSING_API;
    auto rc=status(r->api.GetGpuMemoryProperties(cfg->device,&r->properties));
    if (rc!=NX_MLN_OK) return rc;
    const auto n=r->properties.memoryTypeCount;
    if (!n || n>32 || n>MLN_MAX_GPU_MEMORY_TYPES) return NX_MLN_UNSUPPORTED;
    MlnTimelineDescriptor td{};
    td.type=MLN_TIMELINE_TYPE_COUNTER;
    r->timeline=r->api.CreateTimeline(cfg->device,&td);
    if (!r->timeline) return NX_MLN_DRIVER_ERROR;
    MlnProgramInterfaceDescriptor pi{};
    if (layout->uniformBytes) {
        if (!r->api.loadUniform(*cfg)) return NX_MLN_MISSING_API;
        MlnBindingSlot slot{};
        slot.slotCount=1; slot.type=MLN_BINDING_TYPE_UNIFORM_BUFFER;
        slot.stageFlags=MLN_SHADER_STAGE_VERTEX_BIT|MLN_SHADER_STAGE_FRAGMENT_BIT;
        MlnBindingLayoutDescriptor ld{};
        ld.bindings=&slot; ld.bindingCount=1;
        r->bindingLayout=r->api.createLayout(cfg->device,&ld);
        if (!r->bindingLayout) return NX_MLN_DRIVER_ERROR;
        r->set=r->api.createSet(cfg->device,r->bindingLayout,0);
        if (!r->set) return NX_MLN_DRIVER_ERROR;
        MlnBufferDescriptor desc{};
        desc.size=layout->uniformBytes;
        desc.usage=MLN_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
        r->uniform.resource=r->api.CreateBufferResource(cfg->device,&desc);
        if ((rc=r->uniform.bind(*r,layout->uniformBytes))!=NX_MLN_OK) return rc;
        std::memset(r->uniform.address,0,layout->uniformBytes);
        if ((rc=status(r->api.FlushMappedMemoryRanges(cfg->device,1,&r->uniform.mapped)))!=NX_MLN_OK) return rc;
        MlnBindingBufferDescriptor buf{r->uniform.resource,0,layout->uniformBytes};
        MlnWriteBindingSet update{};
        update.dstSet=r->set; update.bindingType=slot.type;
        update.bindingCount=1; update.bufferDescriptor=&buf;
        r->api.update(cfg->device,1,&update,0,nullptr);
        pi.bindingLayoutCount=1; pi.bindingLayouts=&r->bindingLayout;
    }
    r->interfaceHandle=r->api.CreateProgramInterface(cfg->device,&pi);
    if (!r->interfaceHandle) return NX_MLN_DRIVER_ERROR;
    MlnProgramCacheDescriptor pc{};
    r->cache=r->api.CreateProgramCache(cfg->device,&pc);
    if (!r->cache) return NX_MLN_DRIVER_ERROR;
    *out=r.release();
    return NX_MLN_OK;
}
NxMlnStatus nx_mln_uniform(NxMlnRenderer* r,size_t offset,const void* src,size_t bytes) {
    if (!r || !src || !bytes || !r->uniform.address || offset>r->layout.uniformBytes ||
        bytes>r->layout.uniformBytes-offset) return NX_MLN_BAD_ARGUMENT;
    if (auto rc=r->editable();rc!=NX_MLN_OK) return rc;
    std::memcpy(static_cast<uint8_t*>(r->uniform.address)+offset,src,bytes);
    return status(r->api.FlushMappedMemoryRanges(r->cfg.device,1,&r->uniform.mapped));
}
NxMlnStatus nx_mln_completed_image(NxMlnRenderer* r,uint64_t ticket,NxMlnImage* image) {
    if (!image) return NX_MLN_BAD_ARGUMENT;
    *image=nullptr;
    if (!r || !ticket) return NX_MLN_BAD_ARGUMENT;
    if (r->state!=State::Complete || r->submitted!=ticket)
        return NX_MLN_BAD_STATE;
    if (r->frame.completedColor) {
        auto* plane=r->targets.find(r->frame.completedColor);
        if (!plane) return NX_MLN_BAD_STATE;
        if (plane->references) return NX_MLN_BUSY;
        const auto rc=r->targets.move(*r,*plane,MLN_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        if (rc!=NX_MLN_OK) return rc;
        plane->exposed=true;
        *image=plane->storage.resource;
        return NX_MLN_OK;
    }
    if (!r->frame.image.resource) return NX_MLN_BAD_STATE;
    *image=r->frame.image.resource;
    return NX_MLN_OK;
}
NxMlnStatus nx_mln_close(NxMlnRenderer** handle) {
    if (!handle) return NX_MLN_BAD_ARGUMENT;
    if (*handle && (*handle)->state==State::Pending) return NX_MLN_BUSY;
    if (*handle && (*handle)->targets.transition.plane) {
        const auto rc=(*handle)->targets.transition.finish(**handle,0);
        if (rc!=NX_MLN_OK && rc!=NX_MLN_DEVICE_LOST) return NX_MLN_BUSY;
    }
    if (*handle && ((*handle)->targets.leases || (*handle)->liveResidents)) return NX_MLN_BUSY;
    delete *handle; *handle=nullptr;
    return NX_MLN_OK;
}
NxMlnStatus nx_mln_program(NxMlnRenderer* r,const NxMlnProgramDesc* src,NxMlnId* out) {
    return nx_mln_program_vertices(r,src,nullptr,out);
}
NxMlnStatus nx_mln_program_vertices(NxMlnRenderer* r,const NxMlnProgramDesc* src,
                                   const NxMlnVertexLayout* vertices,NxMlnId* out) {
    auto layout=r?std::move(r->nextLayout):nullptr;
    if (!out) return NX_MLN_BAD_ARGUMENT;
    *out=0;
    if (!r || !src) return NX_MLN_BAD_ARGUMENT;
    if (auto rc=r->editable();rc!=NX_MLN_OK && !(r->state==State::Recording && layout)) return rc;
    std::unique_ptr<Program> p(new(std::nothrow) Program);
    if (!p) return NX_MLN_NO_MEMORY;
    p->layout=std::move(layout);
    if (vertices) {
        if (!vertices->attributes && !vertexIsProcedural(src->vertex,src->vertexBytes))
            return NX_MLN_UNSUPPORTED;
        p->primary.reset(new(std::nothrow) NativeVertices);
        if (!p->primary) return NX_MLN_NO_MEMORY;
        auto rc=p->primary->configure(*r,*vertices);
        if (rc!=NX_MLN_OK) return rc;
    }
    if (auto rc=p->create(*r,*src,r->cfg.width,r->cfg.height);rc!=NX_MLN_OK) return rc;
    p->next=r->programs;
    *out=p->id=ids.fetch_add(1,std::memory_order_relaxed);
    r->programs=p.release();
    return NX_MLN_OK;
}
NxMlnStatus nx_mln_buffer(NxMlnRenderer* r,NxMlnBufferKind kind,size_t bytes,NxMlnId* out) {
    if (!out) return NX_MLN_BAD_ARGUMENT;
    *out=0;
    if (!r || !bytes || (kind!=NX_MLN_VERTEX && kind!=NX_MLN_INDEX8 && kind!=NX_MLN_INDEX16 && kind!=NX_MLN_INDEX32))
        return NX_MLN_BAD_ARGUMENT;
    if (kind==NX_MLN_INDEX8 && bytes>SIZE_MAX/2) return NX_MLN_BAD_ARGUMENT;
    const size_t nativeBytes=kind==NX_MLN_INDEX8?bytes*2:bytes;
    if (auto rc=r->editable();rc!=NX_MLN_OK) return rc;
    std::unique_ptr<Buffer> b(new(std::nothrow) Buffer);
    if (!b) return NX_MLN_NO_MEMORY;
    MlnBufferDescriptor desc{};
    desc.size=nativeBytes; desc.usage=kind==NX_MLN_VERTEX?MLN_BUFFER_USAGE_VERTEX_BUFFER_BIT:MLN_BUFFER_USAGE_INDEX_BUFFER_BIT;
    b->storage.resource=r->api.CreateBufferResource(r->cfg.device,&desc);
    auto rc=b->storage.bind(*r,nativeBytes);
    if (rc==NX_MLN_OK) {
        std::memset(b->storage.address,0,nativeBytes);
        rc=status(r->api.FlushMappedMemoryRanges(r->cfg.device,1,&b->storage.mapped));
    }
    if (rc!=NX_MLN_OK) { b->storage.clear(*r); return rc; }
    b->bytes=bytes; b->kind=kind; b->next=r->buffers;
    *out=b->id=ids.fetch_add(1,std::memory_order_relaxed);
    r->buffers=b.release();
    return NX_MLN_OK;
}
NxMlnStatus nx_mln_upload(NxMlnRenderer* r,NxMlnId id,size_t offset,const void* data,size_t bytes) {
    if (!r || !data || !bytes) return NX_MLN_BAD_ARGUMENT;
    if (auto rc=r->editable();rc!=NX_MLN_OK) return rc;
    auto* b=find(r->buffers,id);
    if (!b || offset>b->bytes || bytes>b->bytes-offset) return NX_MLN_BAD_ARGUMENT;
    if (b->kind==NX_MLN_INDEX8) {
        const auto* src=static_cast<const uint8_t*>(data);
        auto* dst=static_cast<uint8_t*>(b->storage.address)+offset*2;
        for (size_t i=0;i<bytes;++i) {
            const uint16_t element=src[i];
            std::memcpy(dst+i*2,&element,sizeof(element));
        }
    } else std::memcpy(static_cast<uint8_t*>(b->storage.address)+offset,data,bytes);
    return status(r->api.FlushMappedMemoryRanges(r->cfg.device,1,&b->storage.mapped));
}
NxMlnStatus nx_mln_release(NxMlnRenderer* r,NxMlnId id) {
    if (!r || !id) return NX_MLN_BAD_ARGUMENT;
    if (auto rc=r->editable();rc!=NX_MLN_OK) return rc;
    for (Buffer** link=&r->buffers;*link;link=&(*link)->next) {
        if ((*link)->id!=id) continue;
        auto* b=*link; *link=b->next; b->storage.clear(*r); delete b; return NX_MLN_OK;
    }
    for (Program** link=&r->programs;*link;link=&(*link)->next) {
        if ((*link)->id!=id) continue;
        auto* p=*link; *link=p->next; r->api.DestroyProgram(r->cfg.device,p->handle); delete p; return NX_MLN_OK;
    }
    return NX_MLN_BAD_ARGUMENT;
}
NxMlnStatus nx_mln_resize(NxMlnRenderer* r,uint32_t width,uint32_t height) {
    if (!r || !width || !height || width>SIZE_MAX/4/height) return NX_MLN_BAD_ARGUMENT;
    if (auto rc=r->editable();rc!=NX_MLN_OK) return rc;
    if (r->cfg.width==width && r->cfg.height==height) return NX_MLN_OK;
    // The viewport and scissor are baked into MlnGraphicsProgramState.
    // Build replacements from the renderer-owned SPIR-V before swapping
    // anything. A failed compilation must leave the old frame usable.
    auto destroy=[&](Program* p) {
        while (p) {
            auto* next=p->next;
            r->api.DestroyProgram(r->cfg.device,p->handle);
            delete p;
            p=next;
        }
    };
    Program* replacement=nullptr;
    Program** tail=&replacement;
    for (auto* p=r->programs;p;p=p->next) {
        const NxMlnProgramDesc desc{p->owned[0].get(),p->shader[0].sourceSize,
                                    p->owned[1].get(),p->shader[1].sourceSize};
        std::unique_ptr<Program> candidate(new(std::nothrow) Program);
        if (!candidate) {destroy(replacement);return NX_MLN_NO_MEMORY;}
        if (p->primary) {
            candidate->primary.reset(new(std::nothrow) NativeVertices);
            if (!candidate->primary) {destroy(replacement);return NX_MLN_NO_MEMORY;}
            auto rc=candidate->primary->configure(*r,p->primary->layout);
            if (rc!=NX_MLN_OK) {destroy(replacement);return rc;}
        }
        auto rc=candidate->create(*r,desc,width,height,p->state.programInterface);
        if (rc!=NX_MLN_OK) {destroy(replacement);return rc;}
        candidate->id=p->id;
        *tail=candidate.release();
        tail=&(*tail)->next;
    }
    // Preserve exact pipeline interfaces and descriptor layouts. Candidates
    // borrowed them until the entire replacement list was compiled.
    auto* old=r->programs;
    for (auto* p=replacement;p;p=p->next) {
        p->layout=std::move(old->layout);
        old=old->next;
    }
    r->frame.retire(*r,false);
    r->state=State::Idle;
    destroy(r->programs);
    r->programs=replacement;
    r->cfg.width=width;r->cfg.height=height;
    r->pixelBytes=size_t(width)*height*4;
    return NX_MLN_OK;
}
NxMlnStatus nx_mln_begin(NxMlnRenderer* r,const float clear[4]) {
    return nx_mln_begin_flags(r,clear,0);
}
NxMlnStatus nx_mln_begin_flags(NxMlnRenderer* r,const float clear[4],uint32_t flags) {
    if (!r || !clear || (flags&~uint32_t(NX_MLN_BEGIN_CLEAR_COLOR|NX_MLN_BEGIN_GLOBAL_BARRIER))) return NX_MLN_BAD_ARGUMENT;
    if (auto rc=r->editable();rc!=NX_MLN_OK) return rc;
    for (unsigned k=0;k<4;++k) if (!std::isfinite(clear[k])) return NX_MLN_BAD_ARGUMENT;
    PFN_MlnCreateClearObjectGroup createClear{};
    if (flags&NX_MLN_BEGIN_CLEAR_COLOR) {
        createClear=reinterpret_cast<PFN_MlnCreateClearObjectGroup>(
            r->cfg.getDeviceProcAddr(r->cfg.device,"MlnCreateClearObjectGroup"));
        if (!createClear) return NX_MLN_MISSING_API;
    }
    r->frame.retire(*r,false);
    r->state=State::Idle;
    r->frame.createClear=createClear;
    r->nextRaster={};
    r->frame.barrierBefore=(flags&NX_MLN_BEGIN_GLOBAL_BARRIER)!=0;
    auto rc=r->frame.begin(*r,clear);
    if (rc!=NX_MLN_OK) { r->frame.retire(*r,false); return rc; }
    r->state=State::Recording;
    return NX_MLN_OK;
}
NxMlnStatus nx_mln_stage_raster(NxMlnRenderer* r,const NxMlnRasterState* state) {
    if (!r) return NX_MLN_BAD_ARGUMENT;
    if (r->state!=State::Recording) return NX_MLN_BAD_STATE;
    r->nextRaster={};
    if (!state || state->cull>3 || state->depthClamp>1 || state->clockwise>1 || state->offsetMask>7 ||
        state->alphaCoverage>1 || state->topology>NX_MLN_TRIANGLE_FAN ||
        !std::isfinite(state->factor) || !std::isfinite(state->units) || !std::isfinite(state->clamp))
        return NX_MLN_BAD_ARGUMENT;
    for (float channel:state->blend) if (!std::isfinite(channel)) return NX_MLN_BAD_ARGUMENT;
    r->nextRaster=*state;
    return NX_MLN_OK;
}
NxMlnStatus nx_mln_draw(NxMlnRenderer* r,const NxMlnDraw* d) {
    return nx_mln_draw_vertices(r,d,nullptr,nullptr);
}
NxMlnStatus nx_mln_draw_vertices(NxMlnRenderer* r,const NxMlnDraw* d,const NxMlnVertexLayout* layout,
                                const NxMlnVertexBindings* bound) {
    if (!r || !d || (!!layout!=!!bound)) return NX_MLN_BAD_ARGUMENT;
    if (r->state!=State::Recording) return NX_MLN_BAD_STATE;
    auto* program=find(r->programs,d->program);
    auto* vertex=find(r->buffers,d->vertexBuffer);
    auto* index=find(r->buffers,d->indexBuffer);
    if (!program || (!vertex && !layout) || (d->indexBuffer && !index)) return NX_MLN_BAD_ARGUMENT;
    auto& f=*r->recording;
    if (f.draws==UINT32_MAX) return NX_MLN_NO_MEMORY;
    std::unique_ptr<Packet> packet(new(std::nothrow) Packet);
    if (!packet) return NX_MLN_NO_MEMORY;
    if (auto rc=packet->create(*r,*d,*program,vertex,index,layout,bound);rc!=NX_MLN_OK) return rc;
    if (f.last) f.last->next=packet.get();
    else f.first=packet.get();
    f.last=packet.release(); ++f.draws;
    return NX_MLN_OK;
}
NxMlnStatus nx_mln_graphics_barrier(NxMlnRenderer* r) {
    if (!r) return NX_MLN_BAD_ARGUMENT;
    if (r->state!=State::Recording) return NX_MLN_BAD_STATE;
    auto& f=*r->recording;
    if (f.last) f.last->barrierAfter=true;
    else if (f.createClear) f.barrierAfterClear=true;
    else return NX_MLN_BAD_STATE;
    return NX_MLN_OK;
}
NxMlnStatus nx_mln_cancel(NxMlnRenderer* r) {
    if (!r) return NX_MLN_BAD_ARGUMENT;
    if (r->state!=State::Recording) return NX_MLN_BAD_STATE;
    r->nextLayout.reset();
    r->nextValues.reset();
    r->frame.retire(*r,false);
    r->state=State::Idle;
    return NX_MLN_OK;
}
NxMlnStatus nx_mln_commit(NxMlnRenderer* r,uint64_t* ticket) {
    if (!ticket) return NX_MLN_BAD_ARGUMENT;
    *ticket=0;
    if (!r) return NX_MLN_BAD_ARGUMENT;
    if (r->state!=State::Recording || (!r->recording->draws && !r->recording->createClear) || r->submitted==UINT64_MAX) return NX_MLN_BAD_STATE;
    auto rc=r->frame.submit(*r,r->submitted+1);
    if (rc!=NX_MLN_OK) {
        r->frame.retire(*r,false);
        r->state=rc==NX_MLN_DEVICE_LOST?State::Lost:State::Idle;
        return rc;
    }
    *ticket=++r->submitted;
    r->state=State::Pending;
    return NX_MLN_OK;
}
NxMlnStatus nx_mln_wait(NxMlnRenderer* r,uint64_t ticket,uint64_t timeoutNs) {
    if (!r || !ticket || ticket>r->submitted) return NX_MLN_BAD_ARGUMENT;
    if (std::binary_search(r->failedPublications.begin(),r->failedPublications.end(),ticket))
        return NX_MLN_WRITEBACK_FAILED;
    if (r->state==State::Lost) return NX_MLN_DEVICE_LOST;
    if (ticket<r->submitted || r->state!=State::Pending) return NX_MLN_OK;
    MlnTimelineWaitDescriptor wait{};
    wait.timelineCount=1; wait.timelines=&r->timeline; wait.values=&ticket;
    auto rc=status(r->api.WaitForTimelines(r->cfg.device,&wait,timeoutNs));
    if (rc==NX_MLN_OK) {
        uint64_t actual=0;
        rc=status(r->api.GetTimelineValue(r->cfg.device,r->timeline,&actual));
        if (rc==NX_MLN_OK && actual<ticket) return NX_MLN_TIMEOUT;
    }
    if (rc==NX_MLN_DEVICE_LOST) {
        r->state=State::Lost;
        r->frame.retire(*r,false);
    }
    if (rc!=NX_MLN_OK) return rc;
    if (r->storageCounter) {
        r->publishingStorage=true;
        rc=guardBindings([&] {return r->provider.finish(r->provider.user);});
        r->publishingStorage=false;
        r->storageCounter=nullptr;
        if (rc!=NX_MLN_OK) {
            // A previous attachment reused with LOAD may already have been
            // written by this frame. Do not re-expose its old pixel cache.
            r->frame.retire(*r,false);
            for (auto serial:r->overwrittenTargets) r->targets.erase(*r,serial);
            r->failedPublications.push_back(ticket);
            r->state=rc==NX_MLN_DEVICE_LOST?State::Lost:State::Idle;
            return rc==NX_MLN_DEVICE_LOST?rc:NX_MLN_WRITEBACK_FAILED;
        }
    }
    r->frame.retire(*r,true);
    r->state=State::Complete;
    return NX_MLN_OK;
}
NxMlnStatus nx_mln_read_rgba8(NxMlnRenderer* r,uint64_t ticket,void* dst,size_t capacity,size_t rowPitch) {
    if (!r || !ticket || !dst) return NX_MLN_BAD_ARGUMENT;
    if (r->state!=State::Complete || ticket!=r->submitted) return NX_MLN_BAD_STATE;
    if (r->frame.completedColor)
        return nx_mln_target_read_rgba8(r,r->frame.completedColor,0,dst,capacity,rowPitch);
    const size_t row=size_t(r->cfg.width)*4;
    if (rowPitch<row || capacity<row || (r->cfg.height-1)>(capacity-row)/rowPitch) return NX_MLN_BAD_ARGUMENT;
    auto& buffer=r->frame.readback;
    auto rc=status(r->api.InvalidateMappedMemoryRanges(r->cfg.device,1,&buffer.mapped));
    if (rc!=NX_MLN_OK) return rc;
    for (uint32_t y=0;y<r->cfg.height;++y)
        std::memcpy(static_cast<uint8_t*>(dst)+y*rowPitch,static_cast<uint8_t*>(buffer.address)+y*row,row);
    return NX_MLN_OK;
}
} // extern "C"

// Inspect only a readback that is already visible. The diagnostic never
// allocates a new copy or requests processing of an unfinished frame.
extern "C" NxMlnStatus nx_mln_resident_sample(const NxMlnRenderer* r,uint64_t ticket,
    uint32_t* lit,uint32_t* contrast) {
    if (!r || !ticket || !lit || !contrast) return NX_MLN_BAD_ARGUMENT;
    *lit=*contrast=0;
    if (r->state!=State::Complete || ticket!=r->submitted || !r->frame.completedColor)
        return NX_MLN_BAD_STATE;
    auto* p=const_cast<NxMlnRenderer*>(r)->targets.find(r->frame.completedColor);
    if (!p || p->depth || !p->pixels.address || p->pixelBytes!=4 || !p->width || !p->height ||
        (p->format!=MLN_FORMAT_R8G8B8A8_UNORM && p->format!=MLN_FORMAT_R8G8B8A8_SRGB &&
         p->format!=MLN_FORMAT_B8G8R8A8_UNORM && p->format!=MLN_FORMAT_B8G8R8A8_SRGB &&
         p->format!=MLN_FORMAT_A2B10G10R10_UNORM_PACK32))
        return NX_MLN_UNSUPPORTED;
    auto rc=status(r->api.InvalidateMappedMemoryRanges(r->cfg.device,1,&p->pixels.mapped));
    if (rc!=NX_MLN_OK) return rc;
    const auto* bytes=static_cast<const uint8_t*>(p->pixels.address);
    uint32_t minimum=255,maximum=0;
    for (uint32_t y=0;y<36;++y) for (uint32_t x=0;x<64;++x) {
        const size_t py=(uint64_t(2*y+1)*p->height)/72;
        const size_t px=(uint64_t(2*x+1)*p->width)/128;
        const auto* rgb=bytes+(py*p->width+px)*4;
        auto v=uint32_t(std::max({rgb[0],rgb[1],rgb[2]}));
        if (p->format==MLN_FORMAT_A2B10G10R10_UNORM_PACK32) {
            uint32_t pixel{};
            std::memcpy(&pixel,rgb,4);
            v=std::max({pixel&1023u,(pixel>>10)&1023u,(pixel>>20)&1023u})>>2;
        }
        minimum=std::min(minimum,v);
        maximum=std::max(maximum,v);
        *lit+=v>8;
    }
    *contrast=maximum-minimum;
    return NX_MLN_OK;
}
extern "C" NxMlnStatus nx_mln_present_sample(NxMlnRenderer* r,uint64_t ticket,uint64_t serial,
        uint32_t* lit,uint32_t* contrast) {
    if (!r || !ticket || !serial || !lit || !contrast) return NX_MLN_BAD_ARGUMENT;
    *lit=*contrast=0;
    if (r->state!=State::Complete || r->submitted!=ticket || r->frame.completedColor!=serial)
        return NX_MLN_BAD_STATE;
    auto* plane=r->targets.find(serial);
    if (!plane || !plane->exposed || plane->depth || plane->references ||
        plane->layout!=MLN_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL) return NX_MLN_BAD_STATE;
    if (plane->pixelBytes!=4) return NX_MLN_UNSUPPORTED;
    if (!plane->pixels.address) {
        const auto rc=r->targets.move(*r,*plane,MLN_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,true);
        if (rc!=NX_MLN_OK) return rc;
    }
    return nx_mln_resident_sample(r,ticket,lit,contrast);
}
namespace nx_mln {
// BEGIN GENERATED PAIR
static constexpr uint32_t vert[] = {
    0x07230203u,0x00010000u,0x0008000bu,0x0000001fu,0x00000000u,0x00020011u,0x00000001u,0x0006000bu,
    0x00000001u,0x4c534c47u,0x6474732eu,0x3035342eu,0x00000000u,0x0003000eu,0x00000000u,0x00000001u,
    0x0009000fu,0x00000000u,0x00000004u,0x6e69616du,0x00000000u,0x0000000du,0x00000012u,0x0000001bu,
    0x0000001du,0x00030047u,0x0000000bu,0x00000002u,0x00050048u,0x0000000bu,0x00000000u,0x0000000bu,
    0x00000000u,0x00050048u,0x0000000bu,0x00000001u,0x0000000bu,0x00000001u,0x00050048u,0x0000000bu,
    0x00000002u,0x0000000bu,0x00000003u,0x00050048u,0x0000000bu,0x00000003u,0x0000000bu,0x00000004u,
    0x00040047u,0x00000012u,0x0000001eu,0x00000000u,0x00040047u,0x0000001bu,0x0000001eu,0x00000000u,
    0x00040047u,0x0000001du,0x0000001eu,0x00000001u,0x00020013u,0x00000002u,0x00030021u,0x00000003u,
    0x00000002u,0x00030016u,0x00000006u,0x00000020u,0x00040017u,0x00000007u,0x00000006u,0x00000004u,
    0x00040015u,0x00000008u,0x00000020u,0x00000000u,0x0004002bu,0x00000008u,0x00000009u,0x00000001u,
    0x0004001cu,0x0000000au,0x00000006u,0x00000009u,0x0006001eu,0x0000000bu,0x00000007u,0x00000006u,
    0x0000000au,0x0000000au,0x00040020u,0x0000000cu,0x00000003u,0x0000000bu,0x0004003bu,0x0000000cu,
    0x0000000du,0x00000003u,0x00040015u,0x0000000eu,0x00000020u,0x00000001u,0x0004002bu,0x0000000eu,
    0x0000000fu,0x00000000u,0x00040017u,0x00000010u,0x00000006u,0x00000002u,0x00040020u,0x00000011u,
    0x00000001u,0x00000010u,0x0004003bu,0x00000011u,0x00000012u,0x00000001u,0x0004002bu,0x00000006u,
    0x00000014u,0x00000000u,0x0004002bu,0x00000006u,0x00000015u,0x3f800000u,0x00040020u,0x00000019u,
    0x00000003u,0x00000007u,0x0004003bu,0x00000019u,0x0000001bu,0x00000003u,0x00040020u,0x0000001cu,
    0x00000001u,0x00000007u,0x0004003bu,0x0000001cu,0x0000001du,0x00000001u,0x00050036u,0x00000002u,
    0x00000004u,0x00000000u,0x00000003u,0x000200f8u,0x00000005u,0x0004003du,0x00000010u,0x00000013u,
    0x00000012u,0x00050051u,0x00000006u,0x00000016u,0x00000013u,0x00000000u,0x00050051u,0x00000006u,
    0x00000017u,0x00000013u,0x00000001u,0x00070050u,0x00000007u,0x00000018u,0x00000016u,0x00000017u,
    0x00000014u,0x00000015u,0x00050041u,0x00000019u,0x0000001au,0x0000000du,0x0000000fu,0x0003003eu,
    0x0000001au,0x00000018u,0x0004003du,0x00000007u,0x0000001eu,0x0000001du,0x0003003eu,0x0000001bu,
    0x0000001eu,0x000100fdu,0x00010038u,
};
static constexpr uint32_t frag[] = {
    0x07230203u,0x00010000u,0x0008000bu,0x0000000du,0x00000000u,0x00020011u,0x00000001u,0x0006000bu,
    0x00000001u,0x4c534c47u,0x6474732eu,0x3035342eu,0x00000000u,0x0003000eu,0x00000000u,0x00000001u,
    0x0007000fu,0x00000004u,0x00000004u,0x6e69616du,0x00000000u,0x00000009u,0x0000000bu,0x00030010u,
    0x00000004u,0x00000007u,0x00040047u,0x00000009u,0x0000001eu,0x00000000u,0x00040047u,0x0000000bu,
    0x0000001eu,0x00000000u,0x00020013u,0x00000002u,0x00030021u,0x00000003u,0x00000002u,0x00030016u,
    0x00000006u,0x00000020u,0x00040017u,0x00000007u,0x00000006u,0x00000004u,0x00040020u,0x00000008u,
    0x00000003u,0x00000007u,0x0004003bu,0x00000008u,0x00000009u,0x00000003u,0x00040020u,0x0000000au,
    0x00000001u,0x00000007u,0x0004003bu,0x0000000au,0x0000000bu,0x00000001u,0x00050036u,0x00000002u,
    0x00000004u,0x00000000u,0x00000003u,0x000200f8u,0x00000005u,0x0004003du,0x00000007u,0x0000000cu,
    0x0000000bu,0x0003003eu,0x00000009u,0x0000000cu,0x000100fdu,0x00010038u,
};
// END GENERATED PAIR

constexpr uint32_t side=64;
constexpr uint32_t strideBytes=side*4+16;
NxMlnStatus recordCheck(NxMlnRenderer& r,NxMlnCheck& result) {
    const bool indexed=result.frames==1;
    const auto* vb=r.buffers;
    while (vb && vb->kind!=NX_MLN_VERTEX) vb=vb->next;
    const auto* ib=r.buffers;
    while (ib && ib->kind!=NX_MLN_INDEX16) ib=ib->next;
    if (!r.programs || !vb || !ib) return NX_MLN_BAD_STATE;
    const float corners[][2]={{-.5f,-.5f},{.5f,-.5f},{.5f,.5f},{-.5f,.5f}};
    const uint16_t order[]{0,1,2,0,2,3};
    NxMlnVertex vertices[6]{};
    const uint32_t count=indexed?4:6;
    for (uint32_t k=0;k<count;++k) {
        const auto& xy=corners[indexed?k:order[k]];
        vertices[k]={xy[0],xy[1],indexed?0.f:1.f,indexed?1.f:0.f,0,1};
    }
    result.step=5;
    auto rc=nx_mln_upload(&r,vb->id,sizeof(NxMlnVertex),vertices,count*sizeof(NxMlnVertex));
    if (rc!=NX_MLN_OK) return rc;
    if (indexed) {
        result.step=6;
        rc=nx_mln_upload(&r,ib->id,4,order,sizeof(order));
        if (rc!=NX_MLN_OK) return rc;
    }
    result.step=7;
    const float clear[]{indexed?1.f:0.f,0,1,1};
    if ((rc=nx_mln_begin(&r,clear))!=NX_MLN_OK) return rc;
    result.step=8;
    NxMlnDraw draw{};
    draw.program=r.programs->id; draw.vertexBuffer=vb->id; draw.vertexOffset=sizeof(NxMlnVertex);
    if (indexed) { draw.indexBuffer=ib->id; draw.indexOffset=4; }
    draw.count=3; draw.instanceCount=1;
    if ((rc=nx_mln_draw(&r,&draw))!=NX_MLN_OK) return rc;
    draw.first=3;
    if ((rc=nx_mln_draw(&r,&draw))!=NX_MLN_OK) return rc;
    result.step=9;
    return nx_mln_commit(&r,&result.ticket);
}

NxMlnStatus checkPixels(NxMlnRenderer& r,NxMlnCheck& result) {
    constexpr uint32_t prefix=16;
    uint8_t bytes[prefix+strideBytes*side+prefix];
    std::memset(bytes,0x5a,sizeof(bytes));
    result.step=11;
    auto rc=nx_mln_read_rgba8(&r,result.ticket,bytes+prefix,strideBytes*side,strideBytes);
    if (rc!=NX_MLN_OK) return rc;
    result.step=12;
    for (unsigned i=0;i<prefix;++i) {
        if (bytes[i]!=0x5a || bytes[sizeof(bytes)-1-i]!=0x5a) ++result.guardErrors;
    }
    const uint8_t bg[]{uint8_t(result.frames?255:0),0,255,255};
    const uint8_t fg[]{uint8_t(result.frames?0:255),uint8_t(result.frames?255:0),0,255};
    for (uint32_t y=0;y<side;++y) {
        const auto* row=bytes+prefix+y*strideBytes;
        for (uint32_t x=0;x<side;++x) {
            const bool inside=x>=16 && x<48 && y>=16 && y<48;
            ++result.pixels;
            if (std::memcmp(row+x*4,inside?fg:bg,4)) ++result.mismatches;
        }
        for (uint32_t i=side*4;i<strideBytes;++i)
            if (row[i]!=0x5a) ++result.guardErrors;
    }
    ++result.frames;
    return NX_MLN_OK;
}
} // namespace nx_mln

extern "C" NxMlnStatus nx_mln_finish_check(NxMlnCheck* result,uint64_t timeoutNs) {
    if (!result || !result->pending) return NX_MLN_BAD_ARGUMENT;
    auto* r=result->pending;
    NxMlnStatus rc=NX_MLN_OK;
    while (result->frames<2) {
        if (r->state!=State::Pending && (rc=recordCheck(*r,*result))!=NX_MLN_OK) break;
        result->step=10;
        rc=nx_mln_wait(r,result->ticket,timeoutNs);
        if (rc!=NX_MLN_OK || (rc=checkPixels(*r,*result))!=NX_MLN_OK) break;
    }
    if (r->state==State::Pending) return rc;
    nx_mln_close(&result->pending);
    if (rc!=NX_MLN_OK) return rc;
    if (result->mismatches || result->guardErrors || result->pixels!=2*side*side)
        return NX_MLN_PIXEL_MISMATCH;
    result->step=13;
    return NX_MLN_OK;
}

extern "C" NxMlnStatus nx_mln_verify(NxMlnDevice device,NxMlnQueue queue,
                                     NxMlnGetDeviceProcAddr gpa,NxMlnCheck* result) {
    if (!result) return NX_MLN_BAD_ARGUMENT;
    *result={};
    result->step=1;
    const NxMlnConfig cfg{device,queue,gpa,side,side};
    auto rc=nx_mln_open(&cfg,&result->pending);
    if (rc!=NX_MLN_OK) return rc;
    auto* r=result->pending;
    const NxMlnProgramDesc code{vert,sizeof(vert),frag,sizeof(frag)};
    NxMlnId object{};
    result->step=2;
    rc=nx_mln_program(r,&code,&object);
    if (rc==NX_MLN_OK) {
        result->step=3;
        rc=nx_mln_buffer(r,NX_MLN_VERTEX,7*sizeof(NxMlnVertex),&object);
    }
    if (rc==NX_MLN_OK) {
        result->step=4;
        rc=nx_mln_buffer(r,NX_MLN_INDEX16,16,&object);
    }
    if (rc!=NX_MLN_OK) { nx_mln_close(&result->pending); return rc; }
    return nx_mln_finish_check(result,5000000000ull);
}

#include "nx_mln_resources.inl"
