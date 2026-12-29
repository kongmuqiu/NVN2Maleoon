// A store is redundant only if the next use of the same named plane is a
// verified whole-attachment clear in the same indivisible queue submission.
// This proof is intentionally local. Uncertain, externally visible, sampled,
// loaded, aliased and split-pass results all keep their store.
namespace {
static bool externalResources(const Frame& pass) {
    for (auto* p=pass.first;p;p=p->next)
        if (p->bindingOwner && (!p->bindingOwner->leases.empty() || p->bindingOwner->storageWrites))
            return true;
    return false;
}
static TargetWrite::Store classifyStore(const NxMlnRenderer& r,const Frame& pass,bool depth) {
    const auto& write=depth?pass.depthWrite:pass.colorWrite;
    const auto* plane=write.plane();
    if (!plane || !write.fresh || write.load || write.upload || !pass.next || !pass.deferred)
        return TargetWrite::Preserve;
    if (!r.targets.window || r.targets.window(r.targets.windowUser,plane->serial)) return TargetWrite::Window;
    if (write.observed || write.consumers || plane->references || plane->exposed) return TargetWrite::Read;
    if (pass.barrierAfterClear) return TargetWrite::Segment;
    for (auto* p=pass.first;p;p=p->next) if (p->barrierAfter) return TargetWrite::Segment;
    if (externalResources(pass)) return TargetWrite::Effect;
    // Limit work to the nearest eight passes. A more distant overwrite is
    // deliberately not used as proof. This also bounds work for long lists.
    unsigned scanned=0;
    for (auto* p=pass.next.get();p && scanned<8;p=p->next.get(),++scanned) {
        if (!p->deferred) return TargetWrite::Preserve;
        const auto& later=depth?p->depthWrite:p->colorWrite;
        if (later.matches(plane->serial)) {
            const auto* target=later.plane();
            if (!later.fresh || later.load || later.upload) return TargetWrite::Reload;
            if (target->format!=plane->format || target->depth!=plane->depth ||
                target->width!=plane->width || target->height!=plane->height ||
                p->render.renderArea.origin.x || p->render.renderArea.origin.y ||
                p->render.renderArea.size.width!=plane->width || p->render.renderArea.size.height!=plane->height ||
                p->render.layerCount!=1) return TargetWrite::Preserve;
            // Match the only two clear encodings produced by Frame::begin.
            if (depth) {
                if (!p->render.depth || p->depthAttachment.loadOp!=MLN_ATTACHMENT_LOAD_OP_CLEAR)
                    return TargetWrite::Preserve;
            } else if (p->attachment.loadOp!=MLN_ATTACHMENT_LOAD_OP_CLEAR &&
                       !(p->attachment.loadOp==MLN_ATTACHMENT_LOAD_OP_DONT_CARE && p->createClear)) {
                return TargetWrite::Preserve;
            }
            return TargetWrite::Discard;
        }
        if (externalResources(*p)) return TargetWrite::Effect;
    }
    return TargetWrite::Preserve;
}
static NxMlnStatus selectStores(NxMlnRenderer& r,Frame& pass) {
    if (!r.targets.safeStores || !pass.deferred || !pass.next) return NX_MLN_OK;
    pass.colorWrite.store=classifyStore(r,pass,false);
    pass.depthWrite.store=classifyStore(r,pass,true);
    const bool color=pass.colorWrite.store==TargetWrite::Discard;
    const bool depth=pass.depthWrite.store==TargetWrite::Discard;
    if (!color && !depth) return NX_MLN_OK;
    if (color) pass.attachment.storeOp=MLN_ATTACHMENT_STORE_OP_DONT_CARE;
    if (depth) pass.depthAttachment.storeOp=MLN_ATTACHMENT_STORE_OP_DONT_CARE;
    auto replacement=r.api.CreateRenderTarget(r.cfg.device,&pass.render);
    if (!replacement) return NX_MLN_DRIVER_ERROR;
    r.api.DestroyRenderTarget(r.cfg.device,pass.target);
    pass.target=replacement;
    return NX_MLN_OK;
}
}
