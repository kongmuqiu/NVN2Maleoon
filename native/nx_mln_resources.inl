// Included in nx_mln_adapter.cpp. Reuses its checked memory allocator.
// All submissions here run on the current serialized recording owner.
#include "nx_mln_resources.h"
struct NxResident {
    NxMlnRenderer* owner{};
    size_t bufferBytes{};
    Storage image{};
    MlnResourceView view{};
    MlnResourceView sampledBlit{};
    explicit NxResident(NxMlnRenderer* r):owner(r) { ++r->liveResidents; }
    ~NxResident() {
        if (sampledBlit) owner->api.DestroyResourceView(owner->cfg.device,sampledBlit);
        if (view) owner->api.DestroyResourceView(owner->cfg.device,view);
        image.clear(*owner);
        --owner->liveResidents;
    }
};
struct NxUpload {
    NxMlnRenderer* owner{};
    std::unique_ptr<NxResident> dest;
    Storage staging{};
    MlnObjectGroup groups[3]{};
    MlnDataGraph graph{};
    MlnSchedulingGraph schedule{};
    MlnTimeline done{};
    std::vector<MlnBufferImageCopyRegion> regions;
    MlnImageMemoryBarrier transition[2]{};
    MlnBarrierObjectGroupDescriptor barriers[2]{};
    MlnCopyBufferToImageDescriptor copy{};
    MlnTransferCommandDescriptor command{};
    MlnTransferObjectGroupDescriptor objects{};
    MlnTransferDataGraphDescriptor transfer{};
    MlnPassNodeDescriptor node{};
    MlnSchedulingGraphDescriptor plan{};
    MlnDataGraphSubmitDescriptor pass{};
    MlnSchedulingGraphSubmitDescriptor work{};
    MlnTimelineSubmitDescriptor signal{};
    MlnSubmitDescriptor submit{};
    explicit NxUpload(NxMlnRenderer* r):owner(r) {}
    ~NxUpload() {
        const auto& api=owner->api;
        const auto dev=owner->cfg.device;
        if (schedule) api.DestroySchedulingGraph(dev,schedule);
        if (graph) api.DestroyDataGraph(dev,graph);
        for (auto h:groups) if (h) api.DestroyObjectGroup(dev,h);
        if (done) api.DestroyTimeline(dev,done);
        staging.clear(*owner);
    }
};
static NxMlnStatus uploadBytes(NxMlnRenderer& r,Storage& storage,const void* src,size_t size,
                               uint32_t usage) {
    if (!src || !size || size>(512u<<20)) return NX_MLN_BAD_ARGUMENT;
    MlnBufferDescriptor desc{};
    desc.usage=usage;
    desc.size=size;
    storage.resource=r.api.CreateBufferResource(r.cfg.device,&desc);
    auto rc=storage.bind(r,size);
    if (rc!=NX_MLN_OK) return rc;
    std::memcpy(storage.address,src,size);
    return status(r.api.FlushMappedMemoryRanges(r.cfg.device,1,&storage.mapped));
}
NxMlnStatus nx_mln_resident_buffer(NxMlnRenderer* r,const void* src,size_t size,NxResident** out) {
    if (!out) return NX_MLN_BAD_ARGUMENT;
    *out=nullptr;
    if (!r || r->state==State::Lost || r->state==State::Pending) return NX_MLN_BAD_STATE;
    auto obj=std::unique_ptr<NxResident>(new(std::nothrow) NxResident(r));
    if (!obj) return NX_MLN_NO_MEMORY;
    auto rc=uploadBytes(*r,obj->image,src,size,MLN_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    if (rc!=NX_MLN_OK) return rc;
    obj->bufferBytes=size;
    *out=obj.release();
    return NX_MLN_OK;
}
NxMlnStatus nx_mln_image_features(NxMlnRenderer* r,MlnGpuFeatures* f,MlnGpuLimits* l) {
    if (!r || !f || !l) return NX_MLN_BAD_ARGUMENT;
    const auto query=reinterpret_cast<PFN_MlnGetGpuFeatures>(
        r->cfg.getDeviceProcAddr(r->cfg.device,"MlnGetGpuFeatures"));
    if (!query) return NX_MLN_MISSING_API;
    auto rc=r->bindingLimits.load(*r);
    if (rc!=NX_MLN_OK) return rc;
    *l=r->bindingLimits.gpu.limits;
    return status(query(r->cfg.device,f));
}
NxMlnStatus nx_mln_format_features(NxMlnRenderer* r,MlnFormat format,MlnFormatFeatureFlags* out) {
    if (!r || !out || format==MLN_FORMAT_UNDEFINED) return NX_MLN_BAD_ARGUMENT;
    const auto query=reinterpret_cast<PFN_MlnGetGpuFormatProperties>(
        r->cfg.getDeviceProcAddr(r->cfg.device,"MlnGetGpuFormatProperties"));
    if (!query) return NX_MLN_MISSING_API;
    MlnGpuFormatProperties info{};
    auto rc=status(query(r->cfg.device,format,&info));
    *out=info.optimalTilingFeatures;
    return rc;
}
static NxMlnStatus createNativeImage(NxMlnRenderer& r,const NxResidentSource& src,
                                     std::unique_ptr<NxResident>& dest,uint64_t maxBytes=UINT64_MAX) {
    const auto& api=r.api;
    const auto dev=r.cfg.device;
    dest.reset(new(std::nothrow) NxResident(&r));
    if (!dest) return NX_MLN_NO_MEMORY;
    auto& image=dest->image;
    image.resource=api.CreateImageResource(dev,&src.image);
    auto rc=image.bind(r,0,maxBytes);
    if (rc!=NX_MLN_OK) return rc;
    MlnImageViewDescriptor vi=src.view;
    vi.imageResource=image.resource;
    dest->view=api.CreateImageResourceView(dev,&vi);
    return dest->view?NX_MLN_OK:NX_MLN_DRIVER_ERROR;
}
NxMlnStatus nx_mln_create_blit_target(NxMlnRenderer* r,const NxResidentSource& src,NxResident** out) {
    if (!out) return NX_MLN_BAD_ARGUMENT;
    *out=nullptr;
    const auto& d=src.image;
    const auto& s=src.view.subresourceRange;
    constexpr auto usage=MLN_IMAGE_USAGE_TRANSFER_DST_BIT|MLN_IMAGE_USAGE_TRANSFER_SRC_BIT|MLN_IMAGE_USAGE_STORAGE_BIT;
    if (!r || src.bytes || src.length || src.copies || src.count || !src.storage || !src.writable ||
        d.usage!=usage || d.flags || d.externalMemory || d.extensionCount || src.view.extensionCount ||
        d.initialLayout!=MLN_IMAGE_LAYOUT_UNDEFINED || d.tiling!=MLN_IMAGE_TILING_OPTIMAL ||
        d.imageType!=MLN_IMAGE_TYPE_2D || !d.size.width || !d.size.height || d.size.depth!=1 ||
        d.arrayLayers!=1 || d.mipLevels!=1 || d.samples!=MLN_SAMPLE_COUNT_1_BIT ||
        d.format==MLN_FORMAT_UNDEFINED || d.format!=src.view.format || src.view.imageResource ||
        src.view.viewType!=MLN_IMAGE_VIEW_TYPE_2D || s.aspectMask!=MLN_IMAGE_ASPECT_COLOR_BIT ||
        s.baseMipLevel || s.levelCount!=1 || s.baseArrayLayer || s.layerCount!=1) return NX_MLN_BAD_ARGUMENT;
    if (r->state==State::Pending || r->state==State::Lost) return NX_MLN_BAD_STATE;
    std::unique_ptr<NxResident> dest;
    auto rc=guardBindings([&]{return createNativeImage(*r,src,dest);});
    if (rc==NX_MLN_OK) *out=dest.release();
    return rc;
}
MlnResourceView nx_mln_sampled_blit_view(const NxResident* image) {
    return image?image->sampledBlit:nullptr;
}
NxMlnStatus nx_mln_create_sampleable_blit(NxMlnRenderer* r,const NxResidentSource& src,
                                          MlnFormat sampleFmt,NxResident** out) {
    if (!out) return NX_MLN_BAD_ARGUMENT;
    *out=nullptr;
    const auto& d=src.image;
    const auto& v=src.view;
    const auto& s=v.subresourceRange;
    constexpr auto transfer=MLN_IMAGE_USAGE_TRANSFER_DST_BIT|MLN_IMAGE_USAGE_TRANSFER_SRC_BIT;
    constexpr auto usage=transfer|MLN_IMAGE_USAGE_SAMPLED_BIT;
    if (!r || src.bytes || src.length || src.copies || src.count || !src.writable ||
        (d.usage!=(transfer|MLN_IMAGE_USAGE_STORAGE_BIT) && d.usage!=usage) ||
        d.flags || d.extensionCount || d.formatList || d.stencilUsage || d.externalMemory ||
        d.externalMemType!=MLN_EXTERNAL_MEMORY_HANDLE_TYPE_NONE ||
        d.initialLayout!=MLN_IMAGE_LAYOUT_UNDEFINED || d.tiling!=MLN_IMAGE_TILING_OPTIMAL ||
        d.imageType!=MLN_IMAGE_TYPE_2D || !d.size.width || !d.size.height || d.size.depth!=1 ||
        d.arrayLayers!=1 || d.mipLevels!=1 || d.samples!=MLN_SAMPLE_COUNT_1_BIT ||
        v.format!=d.format || v.flags || v.extensionCount || v.imageResource || v.conversion ||
        v.decodeMode!=MLN_FORMAT_UNDEFINED || v.minLod!=0.f || v.viewType!=MLN_IMAGE_VIEW_TYPE_2D ||
        s.aspectMask!=MLN_IMAGE_ASPECT_COLOR_BIT || s.baseMipLevel || s.levelCount!=1 ||
        s.baseArrayLayer || s.layerCount!=1) return NX_MLN_BAD_ARGUMENT;
    if (r->state==State::Pending || r->state==State::Lost) return NX_MLN_BAD_STATE;
    const auto& c=v.components;
    if (d.format!=MLN_FORMAT_R8G8B8A8_UNORM || sampleFmt!=MLN_FORMAT_R8G8B8A8_SRGB ||
        (c.r!=MLN_COMPONENT_SWIZZLE_IDENTITY && c.r!=MLN_COMPONENT_SWIZZLE_R) ||
        (c.g!=MLN_COMPONENT_SWIZZLE_IDENTITY && c.g!=MLN_COMPONENT_SWIZZLE_G) ||
        (c.b!=MLN_COMPONENT_SWIZZLE_IDENTITY && c.b!=MLN_COMPONENT_SWIZZLE_B) ||
        (c.a!=MLN_COMPONENT_SWIZZLE_IDENTITY && c.a!=MLN_COMPONENT_SWIZZLE_A))
        return NX_MLN_UNSUPPORTED;

    // BLIT_DST is a format feature. The blit writes the base UNORM image
    // with a transfer, so neither view requires storage-image support.
    MlnFormatFeatureFlags base{},sample{};
    auto rc=nx_mln_format_features(r,d.format,&base);
    if (rc==NX_MLN_OK) rc=nx_mln_format_features(r,sampleFmt,&sample);
    if (rc!=NX_MLN_OK) return rc;
    constexpr MlnFormatFeatureFlags baseNeed=MLN_FORMAT_FEATURE_TRANSFER_SRC_BIT|
        MLN_FORMAT_FEATURE_TRANSFER_DST_BIT|MLN_FORMAT_FEATURE_BLIT_DST_BIT|MLN_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
    constexpr MlnFormatFeatureFlags sampleNeed=MLN_FORMAT_FEATURE_SAMPLED_IMAGE_BIT|
        MLN_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
    if ((base&baseNeed)!=baseNeed || (sample&sampleNeed)!=sampleNeed) return NX_MLN_UNSUPPORTED;
    const auto query=reinterpret_cast<PFN_MlnGetGpuImageFormatProperties>(
        r->cfg.getDeviceProcAddr(r->cfg.device,"MlnGetGpuImageFormatProperties"));
    if (!query) return NX_MLN_MISSING_API;
    constexpr auto flags=MLN_IMAGE_DESCRIPTOR_MUTABLE_FORMAT_BIT;
    MlnGpuImageFormatProperties limits{};
    const auto result=query(r->cfg.device,d.format,d.imageType,d.tiling,usage,flags,&limits);
    if (result==MLN_STATUS_FORMAT_NOT_SUPPORTED || result==MLN_STATUS_UNSUPPORTED ||
        result==MLN_STATUS_FEATURE_NOT_PRESENT) return NX_MLN_UNSUPPORTED;
    if (result!=MLN_STATUS_SUCCESS) return status(result);
    if (d.size.width>limits.maxWidth || d.size.height>limits.maxHeight || !limits.maxDepth ||
        !limits.maxArrayLayers || !(limits.sampleCounts&MLN_SAMPLE_COUNT_1_BIT) ||
        uint64_t(d.size.width)*d.size.height>limits.maxResourceSize/4) return NX_MLN_UNSUPPORTED;

    // The query cannot express the view format list. Require successful
    // creation of both views before handing ownership to the caller.
    const MlnFormat formats[]{d.format,sampleFmt};
    const MlnImageFormatList list{2,formats};
    auto request=src;
    request.image.flags=flags;
    request.image.usage=usage;
    request.image.formatList=&list;
    std::unique_ptr<NxResident> item;
    rc=guardBindings([&]{return createNativeImage(*r,request,item,limits.maxResourceSize);});
    if (rc!=NX_MLN_OK) return rc;
    auto read=v;
    read.imageResource=item->image.resource;
    read.format=sampleFmt;
    const auto view=r->api.CreateImageResourceView(r->cfg.device,&read);
    if (!view || view==item->view) return NX_MLN_DRIVER_ERROR;
    item->sampledBlit=view;
    *out=item.release();
    return NX_MLN_OK;
}
static NxMlnStatus setupNativeUpload(NxMlnRenderer& r,NxUpload& u,const NxResidentSource& src) {
    const auto& api=r.api;
    const auto dev=r.cfg.device;
    u.regions.assign(src.copies,src.copies+src.count);
    auto rc=createNativeImage(r,src,u.dest);
    if (rc!=NX_MLN_OK) return rc;
    auto& image=u.dest->image;
    rc=uploadBytes(r,u.staging,src.bytes,src.length,MLN_BUFFER_USAGE_TRANSFER_SRC_BIT);
    if (rc!=NX_MLN_OK) return rc;
    auto& initial=u.transition[0];
    initial.imageResource=image.resource;
    initial.subresourceRange=src.view.subresourceRange;
    initial.oldLayout=MLN_IMAGE_LAYOUT_UNDEFINED;
    initial.newLayout=MLN_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    initial.srcStageMask=MLN_PROGRAM_STAGE_ALL_COMMANDS_BIT;
    initial.dstStageMask=MLN_PROGRAM_STAGE_ALL_TRANSFER_BIT;
    initial.dstAccessMask=MLN_ACCESS_TRANSFER_WRITE_BIT;
    auto& final=u.transition[1];
    final.imageResource=image.resource;
    final.subresourceRange=initial.subresourceRange;
    final.oldLayout=MLN_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    final.newLayout=src.storage?MLN_IMAGE_LAYOUT_GENERAL:MLN_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    final.srcStageMask=MLN_PROGRAM_STAGE_ALL_TRANSFER_BIT;
    final.srcAccessMask=MLN_ACCESS_TRANSFER_WRITE_BIT;
    final.dstStageMask=MLN_PROGRAM_STAGE_ALL_COMMANDS_BIT;
    final.dstAccessMask=MLN_ACCESS_SHADER_READ_BIT;
    if (src.writable) final.dstAccessMask|=MLN_ACCESS_SHADER_WRITE_BIT;
    for (unsigned k=0;k<2;++k) {
        u.barriers[k].imageMemoryBarrierCount=1;
        u.barriers[k].imageMemoryBarriers=&u.transition[k];
        u.groups[2*k]=api.CreateBarrierObjectGroup(dev,&u.barriers[k]);
        if (!u.groups[2*k]) return NX_MLN_DRIVER_ERROR;
    }
    u.copy.srcBufferResource=u.staging.resource;
    u.copy.dstImageResource=image.resource;
    u.copy.regions=u.regions.data();u.copy.regionCount=src.count;
    u.command.type=MLN_TRANSFER_COMMAND_TYPE_COPY_BUFFER_TO_IMAGE;
    u.command.data.copyBufferToImageDesc=&u.copy;
    u.objects.commandCount=1;u.objects.commands=&u.command;
    u.groups[1]=api.CreateTransferObjectGroup(dev,&u.objects);
    if (!u.groups[1]) return NX_MLN_DRIVER_ERROR;
    u.transfer.objectGroupCount=3;u.transfer.objectGroups=u.groups;
    u.graph=api.CreateTransferDataGraph(dev,&u.transfer);
    if (!u.graph) return NX_MLN_DRIVER_ERROR;
    u.node.passId=1;
    u.plan.passNodeCount=1;u.plan.passNodes=&u.node;
    u.schedule=api.CreateSchedulingGraph(dev,&u.plan);
    if (!u.schedule) return NX_MLN_DRIVER_ERROR;
    MlnTimelineDescriptor td{};
    td.type=MLN_TIMELINE_TYPE_COUNTER;
    u.done=api.CreateTimeline(dev,&td);
    if (!u.done) return NX_MLN_DRIVER_ERROR;
    u.pass.passId=1;u.pass.dataGraph=u.graph;
    u.work.schedulingGraph=u.schedule;u.work.dataGraphCount=1;u.work.dataGraphs=&u.pass;
    u.signal.timeline=u.done;u.signal.value=1;
    u.submit.schedulingGraphCount=1;u.submit.schedulingGraphs=&u.work;
    u.submit.signalTimelineCount=1;u.submit.signalTimelines=&u.signal;
    return status(api.QueueSubmit(r.cfg.queue,&u.submit));
}
NxMlnStatus nx_mln_upload_image(NxMlnRenderer* r,const NxResidentSource& src,NxUpload** pending,
                                 NxResident** out,uint64_t timeout) {
    if (!out || !pending) return NX_MLN_BAD_ARGUMENT;
    *out=nullptr;
    if (!r || *pending || !src.bytes || !src.length || !src.copies || !src.count ||
        (src.writable && (!src.storage || !(src.image.usage&MLN_IMAGE_USAGE_TRANSFER_SRC_BIT))) ||
        !src.image.mipLevels || !src.image.arrayLayers || src.image.format!=src.view.format ||
        uint64_t(src.image.mipLevels)*src.image.arrayLayers!=src.count) return NX_MLN_BAD_ARGUMENT;
    if (r->state==State::Pending || r->state==State::Lost) return NX_MLN_BAD_STATE;
    auto job=std::unique_ptr<NxUpload>(new(std::nothrow) NxUpload(r));
    if (!job) return NX_MLN_NO_MEMORY;
    auto rc=guardBindings([&] {return setupNativeUpload(*r,*job,src);});
    if (rc!=NX_MLN_OK) return rc;
    *pending=job.release();
    return nx_mln_finish_upload(pending,out,timeout);
}
NxMlnStatus nx_mln_finish_upload(NxUpload** pending,NxResident** out,uint64_t timeout) {
    if (!pending || !*pending || !out) return NX_MLN_BAD_ARGUMENT;
    *out=nullptr;
    auto& job=**pending;
    const uint64_t value=1;
    MlnTimelineWaitDescriptor wait{};
    wait.timelineCount=1;wait.timelines=&job.done;wait.values=&value;
    auto rc=status(job.owner->api.WaitForTimelines(job.owner->cfg.device,&wait,timeout));
    if (rc==NX_MLN_OK) {
        uint64_t actual=0;
        rc=status(job.owner->api.GetTimelineValue(job.owner->cfg.device,job.done,&actual));
        if (rc==NX_MLN_OK && actual<value) return NX_MLN_TIMEOUT;
    }
    if (rc==NX_MLN_OK) *out=job.dest.release();
    else if (rc==NX_MLN_DEVICE_LOST) job.owner->state=State::Lost;
    else return rc;
    delete *pending;
    *pending=nullptr;
    return rc;
}
MlnResourceView nx_mln_resident_view(const NxResident* image) {return image?image->view:nullptr;}
MlnResource nx_mln_resident_handle(const NxResident* image) {return image?image->image.resource:nullptr;}
NxMlnStatus nx_mln_resident_readback(NxResident* item,size_t size,const uint8_t** data) {
    if (!data) return NX_MLN_BAD_ARGUMENT;
    *data=nullptr;
    if (!item || !size || item->bufferBytes!=size || !item->image.address) return NX_MLN_BAD_ARGUMENT;
    auto& r=*item->owner;
    if (!r.publishingStorage || r.state!=State::Pending) return NX_MLN_BAD_STATE;
    const auto rc=status(r.api.InvalidateMappedMemoryRanges(r.cfg.device,1,&item->image.mapped));
    if (rc==NX_MLN_OK) *data=static_cast<const uint8_t*>(item->image.address);
    return rc;
}
void nx_mln_destroy_resident(NxResident* image) {delete image;}
