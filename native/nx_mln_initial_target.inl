// Include the source upload in the same scheduling graph as its consumer.
// An aborted command list cannot submit or publish this initial attachment.
NxMlnStatus InitialTarget::build(NxMlnRenderer& r,TargetPlane& plane,MlnResource dest) {
    if (!r.targets.source || !dest || !plane.pixelBytes ||
        plane.width>SIZE_MAX/plane.pixelBytes/plane.height) return NX_MLN_BAD_ARGUMENT;
    const size_t n=size_t(plane.width)*plane.height*plane.pixelBytes;
    if (n>(512u<<20)) return NX_MLN_NO_MEMORY;
    const auto d=r.cfg.device;
    auto& api=r.api;
    MlnBufferDescriptor b{};
    b.size=n;b.usage=MLN_BUFFER_USAGE_TRANSFER_SRC_BIT;
    staging.resource=api.CreateBufferResource(d,&b);
    auto rc=staging.bind(r,n);
    if (rc!=NX_MLN_OK) return rc;
    rc=r.targets.source(r.targets.user,plane.serial,plane.format,plane.width,plane.height,staging.address,n);
    if (rc!=NX_MLN_OK) return rc;
    rc=status(api.FlushMappedMemoryRanges(d,1,&staging.mapped));
    if (rc!=NX_MLN_OK) return rc;
    const auto aspect=plane.depth?MLN_IMAGE_ASPECT_DEPTH_BIT:MLN_IMAGE_ASPECT_COLOR_BIT;
    auto& a=transition[0];auto& z=transition[1];
    a.imageResource=dest;
    a.subresourceRange={aspect,0,1,0,1};
    a.oldLayout=MLN_IMAGE_LAYOUT_UNDEFINED;a.newLayout=MLN_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    a.srcStageMask=MLN_PROGRAM_STAGE_ALL_COMMANDS_BIT;a.dstStageMask=MLN_PROGRAM_STAGE_ALL_TRANSFER_BIT;
    a.dstAccessMask=MLN_ACCESS_TRANSFER_WRITE_BIT;
    z.imageResource=dest;z.subresourceRange=a.subresourceRange;
    z.oldLayout=a.newLayout;
    z.newLayout=plane.depth?MLN_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL:MLN_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    z.srcStageMask=MLN_PROGRAM_STAGE_ALL_TRANSFER_BIT;z.srcAccessMask=MLN_ACCESS_TRANSFER_WRITE_BIT;
    z.dstStageMask=MLN_PROGRAM_STAGE_ALL_COMMANDS_BIT;
    z.dstAccessMask=plane.depth?
        MlnAccessFlags(MLN_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT|MLN_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT):
        MlnAccessFlags(MLN_ACCESS_COLOR_ATTACHMENT_READ_BIT|MLN_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
    for (unsigned i=0;i<2;++i) {
        MlnBarrierObjectGroupDescriptor barrier{};
        barrier.imageMemoryBarrierCount=1;barrier.imageMemoryBarriers=transition+i;
        groups[2*i]=api.CreateBarrierObjectGroup(d,&barrier);
        if (!groups[2*i]) return NX_MLN_DRIVER_ERROR;
    }
    region.imageSubresource={aspect,0,0,1};
    region.imageSize={plane.width,plane.height,1};
    copy.srcBufferResource=staging.resource;copy.dstImageResource=dest;
    copy.regionCount=1;copy.regions=&region;
    command.type=MLN_TRANSFER_COMMAND_TYPE_COPY_BUFFER_TO_IMAGE;command.data.copyBufferToImageDesc=&copy;
    MlnTransferObjectGroupDescriptor op{};
    op.commandCount=1;op.commands=&command;
    groups[1]=api.CreateTransferObjectGroup(d,&op);
    if (!groups[1]) return NX_MLN_DRIVER_ERROR;
    MlnTransferDataGraphDescriptor transfer{};
    transfer.objectGroupCount=3;transfer.objectGroups=groups;
    graph=api.CreateTransferDataGraph(d,&transfer);
    return graph?NX_MLN_OK:NX_MLN_DRIVER_ERROR;
}
void InitialTarget::release(NxMlnRenderer& r) {
    if (graph) r.api.DestroyDataGraph(r.cfg.device,graph);
    for (auto h:groups) if (h) r.api.DestroyObjectGroup(r.cfg.device,h);
    staging.clear(r);
}
