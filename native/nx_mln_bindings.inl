// Private implementation of immutable native bindings. Each recorded packet
// owns its writable descriptors and a packed, aligned copy of its uniforms.
// The layout survives through the last draw using the corresponding program.
template<class F>
static NxMlnStatus guardBindings(F f) {
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
    try {return f();}
    catch (const std::bad_alloc&) {return NX_MLN_NO_MEMORY;}
    catch (...) {return NX_MLN_BAD_ARGUMENT;}
#else
    return f();
#endif
}

static MlnBindingType mappedType(uint32_t kind) {
    switch (kind) {
    case NX_SEED_SAMPLER: return MLN_BINDING_TYPE_SAMPLER;
    case NX_SEED_COMBINED: return MLN_BINDING_TYPE_COMBINED_IMAGE_SAMPLER;
    case NX_SEED_TEXTURE: return MLN_BINDING_TYPE_SAMPLED_IMAGE;
    case NX_SEED_IMAGE: return MLN_BINDING_TYPE_STORAGE_IMAGE;
    case NX_SEED_UNIFORM_TEXEL: return MLN_BINDING_TYPE_UNIFORM_TEXEL_BUFFER;
    case NX_SEED_STORAGE_TEXEL: return MLN_BINDING_TYPE_STORAGE_TEXEL_BUFFER;
    case NX_SEED_UNIFORM: return MLN_BINDING_TYPE_UNIFORM_BUFFER;
    case NX_SEED_STORAGE: return MLN_BINDING_TYPE_STORAGE_BUFFER;
    default: return MLN_BINDING_TYPE_MAX_ENUM;
    }
}

static bool equalSlot(const NxMlnSeedSlot& a,const NxMlnSeedSlot& b) {
    return a.set==b.set && a.binding==b.binding && a.type==b.type && a.count==b.count &&
           a.stageMask==b.stageMask && a.minBytes==b.minBytes && a.write==b.write;
}
NxMlnStatus BindingLimits::load(NxMlnRenderer& r) {
    if (ready) return NX_MLN_OK;
    auto query=reinterpret_cast<PFN_MlnGetGpuProperties>(r.cfg.getDeviceProcAddr(r.cfg.device,"MlnGetGpuProperties"));
    if (!query || !r.api.loadUniform(r.cfg)) return NX_MLN_MISSING_API;
    auto rc=status(query(r.cfg.device,&gpu));
    if (rc!=NX_MLN_OK) return rc;
    if (!gpu.limits.maxBoundBindingSets || !gpu.limits.maxUniformBufferRange) return NX_MLN_UNSUPPORTED;
    ready=true;
    return NX_MLN_OK;
}

NxMlnStatus BindingLimits::check(const NxMlnSeedBatch& b,size_t& elements) const {
    elements=0;
    if (!b.slotCount) return b.valueCount ? NX_MLN_BAD_ARGUMENT : NX_MLN_OK;
    if (!ready || !b.slots || b.slotCount>8192) return NX_MLN_BAD_ARGUMENT;
    const auto& l=gpu.limits;
    // Combined samplers count against both sampler and sampled image budgets.
    const uint32_t maxStage[5]={l.maxPerStageBindingSamplers,l.maxPerStageBindingUniformBuffers,
        l.maxPerStageBindingStorageBuffers,l.maxPerStageBindingSampledImages,l.maxPerStageBindingStorageImages};
    const uint32_t maxAll[5]={l.maxBindingSetSamplers,l.maxBindingSetUniformBuffers,
        l.maxBindingSetStorageBuffers,l.maxBindingSetSampledImages,l.maxBindingSetStorageImages};
    unsigned perStage[2][5]{}, all[5]{};
    for (size_t i=0;i<b.slotCount;++i) {
        const auto& x=b.slots[i];
        if (!x.count || x.count>8192-elements || !x.stageMask || (x.stageMask&~3u) ||
            x.binding==UINT32_MAX || x.write>1 || x.set>=l.maxBoundBindingSets ||
            mappedType(x.type)==MLN_BINDING_TYPE_MAX_ENUM) return NX_MLN_UNSUPPORTED;
        if (x.write && x.type!=NX_SEED_STORAGE && x.type!=NX_SEED_IMAGE &&
            x.type!=NX_SEED_STORAGE_TEXEL) return NX_MLN_BAD_ARGUMENT;
        if (i) {
            const auto& prev=b.slots[i-1];
            if (x.set<prev.set || (x.set==prev.set && x.binding<=prev.binding)) return NX_MLN_BAD_ARGUMENT;
        }
        if ((x.type==NX_SEED_UNIFORM && x.minBytes>l.maxUniformBufferRange) ||
            (x.type==NX_SEED_STORAGE && x.minBytes>l.maxStorageBufferRange)) return NX_MLN_UNSUPPORTED;
        const bool facets[5]={x.type==NX_SEED_SAMPLER || x.type==NX_SEED_COMBINED,
            x.type==NX_SEED_UNIFORM,x.type==NX_SEED_STORAGE,
            x.type==NX_SEED_COMBINED || x.type==NX_SEED_TEXTURE || x.type==NX_SEED_UNIFORM_TEXEL,
            x.type==NX_SEED_IMAGE || x.type==NX_SEED_STORAGE_TEXEL};
        for (unsigned k=0;k<5;++k) if (facets[k]) {
            all[k]+=x.count;
            if (all[k]>maxAll[k]) return NX_MLN_UNSUPPORTED;
            for (unsigned s=0;s<2;++s) if (x.stageMask&(1u<<s)) {
                perStage[s][k]+=x.count;
                if (perStage[s][k]>maxStage[k]) return NX_MLN_UNSUPPORTED;
            }
        }
        elements+=x.count;
    }
    return NX_MLN_OK;
}

NxMlnStatus NativeLayout::create(NxMlnRenderer& r,const NxMlnSeedBatch& input) {
    renderer=&r;
    if (input.slotCount) {
        auto rc=r.bindingLimits.load(r);
        if (rc!=NX_MLN_OK) return rc;
    }
    size_t elements{};
    if (auto rc=r.bindingLimits.check(input,elements);rc!=NX_MLN_OK) return rc;
    if (input.slotCount) slots.assign(input.slots,input.slots+input.slotCount);
    if (!slots.empty()) sets.resize(size_t(slots.back().set)+1);
    size_t i=0;
    for (size_t set=0;set<sets.size();++set) {
        std::vector<MlnBindingSlot> entries;
        while (i<slots.size() && slots[i].set==set) {
            const auto& x=slots[i++];
            MlnShaderStageFlags mask{};
            if (x.stageMask&1) mask|=MLN_SHADER_STAGE_VERTEX_BIT;
            if (x.stageMask&2) mask|=MLN_SHADER_STAGE_FRAGMENT_BIT;
            entries.push_back({x.binding,mappedType(x.type),x.count,mask,nullptr});
        }
        std::vector<MlnBindingSlotFlags> flags(entries.size(),0);
        MlnBindingLayoutDescriptor desc{};
        desc.bindingCount=uint32_t(entries.size());
        desc.bindings=entries.empty()?nullptr:entries.data();
        desc.bindingFlags=flags.empty()?nullptr:flags.data();
        sets[set]=r.api.createLayout(r.cfg.device,&desc);
        if (!sets[set]) return NX_MLN_DRIVER_ERROR;
    }
    MlnProgramInterfaceDescriptor pi{};
    pi.bindingLayoutCount=uint32_t(sets.size());
    pi.bindingLayouts=sets.empty()?nullptr:sets.data();
    handle=r.api.CreateProgramInterface(r.cfg.device,&pi);
    return handle?NX_MLN_OK:NX_MLN_DRIVER_ERROR;
}
NativeLayout::~NativeLayout() {
    if (!renderer) return;
    if (handle) renderer->api.DestroyProgramInterface(renderer->cfg.device,handle);
    for (auto h:sets) if (h) renderer->api.destroyLayout(renderer->cfg.device,h);
}

NxMlnStatus NativeValues::freeze(NxMlnRenderer& r,const NxMlnSeedBatch& b) {
    if (b.slotCount) {
        auto rc=r.bindingLimits.load(r);
        if (rc!=NX_MLN_OK) return rc;
    }
    size_t count{};
    if (auto rc=r.bindingLimits.check(b,count);rc!=NX_MLN_OK) return rc;
    if (count!=b.valueCount || (count && !b.values)) return NX_MLN_BAD_ARGUMENT;
    if (!count) return NX_MLN_OK;
    slots.assign(b.slots,b.slots+b.slotCount);
    info.reserve(count); offsets.reserve(count);
    const auto& lim=r.bindingLimits.gpu.limits;
    const size_t alignment=std::max<size_t>(lim.minUniformBufferOffsetAlignment,1);
    constexpr size_t maximum=64u*1024u*1024u;
    for (const auto& slot:slots) {
        for (uint32_t element=0;element<slot.count;++element) {
            auto value=b.values[info.size()];
            if (value.type!=slot.type || value.binding!=slot.binding || value.set!=slot.set ||
                value.stageMask!=slot.stageMask || value.write!=slot.write ||
                value.element!=element) return NX_MLN_BAD_ARGUMENT;
            size_t offset=0;
            if (value.type==NX_SEED_UNIFORM) {
                const size_t n=value.byteCount;
                if (!value.bytes || !n || n<slot.minBytes || n>lim.maxUniformBufferRange) return NX_MLN_BAD_ARGUMENT;
                const size_t pad=(alignment-uniforms.size()%alignment)%alignment;
                if (pad>maximum-uniforms.size() || n>maximum-uniforms.size()-pad) return NX_MLN_NO_MEMORY;
                offset=uniforms.size()+pad;
                uniforms.resize(offset+n);
                std::memcpy(uniforms.data()+offset,value.bytes,n);
                value.bytes=nullptr;
            } else {
                if (!r.provider.acquire || !r.provider.release) return NX_MLN_UNSUPPORTED;
                if (value.bytes || value.byteCount) return NX_MLN_BAD_ARGUMENT;
                if (value.type==NX_SEED_STORAGE) {
                    if (value.write && !r.provider.finish) return NX_MLN_UNSUPPORTED;
                    NxMlnStorageSpan span{};
                    if (value.range<slot.minBytes ||
                        nx_mln_storage_span(&value,lim.maxStorageBufferRange,&span)!=NX_MLN_OK)
                        return NX_MLN_BAD_ARGUMENT;
                }
            }
            offsets.push_back(offset);
            info.push_back(value);
        }
    }
    return NX_MLN_OK;
}

NxMlnStatus DrawBindings::bind(NxMlnRenderer& r,const NativeLayout& layout,const NativeValues& values) {
    renderer=&r;
    if (values.slots.size()!=layout.slots.size() ||
        !std::equal(layout.slots.begin(),layout.slots.end(),values.slots.begin(),equalSlot)) return NX_MLN_BAD_STATE;
    const auto size=values.info.size();
    sets.resize(layout.sets.size());
    for (size_t i=0;i<sets.size();++i) {
        sets[i]=r.api.createSet(r.cfg.device,layout.sets[i],0);
        if (!sets[i]) return NX_MLN_DRIVER_ERROR;
    }
    if (!values.uniforms.empty()) {
        MlnBufferDescriptor desc{};
        desc.usage=MLN_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
        desc.size=values.uniforms.size();
        uniform.resource=r.api.CreateBufferResource(r.cfg.device,&desc);
        if (!uniform.resource) return NX_MLN_DRIVER_ERROR;
        if (auto rc=uniform.bind(r,values.uniforms.size());rc!=NX_MLN_OK) return rc;
        std::memcpy(uniform.address,values.uniforms.data(),values.uniforms.size());
        auto rc=status(r.api.FlushMappedMemoryRanges(r.cfg.device,1,&uniform.mapped));
        if (rc!=NX_MLN_OK) return rc;
    }
    buffers.resize(size); images.resize(size); writes.resize(size); leases.reserve(size);
    for (size_t i=0;i<size;++i) {
        const auto& x=values.info[i];
        auto& w=writes[i];
        w.dstSet=sets[x.set];
        w.dstBinding=x.binding; w.dstArrayElement=x.element;
        w.bindingCount=1;
        w.bindingType=mappedType(x.type);
        if (x.type==NX_SEED_UNIFORM) {
            buffers[i]={uniform.resource,values.offsets[i],x.byteCount};
            w.bufferDescriptor=&buffers[i];
            continue;
        }
        if (!r.provider.acquire || !r.provider.release) return NX_MLN_UNSUPPORTED;
        NxMlnResourceLease result{};
        // Only this call receives permission to borrow an earlier graphics
        // pass. Compute providers, storage writes and general API callers
        // must wait for a completed target.
        struct SampleScope {
            bool& flag;
            explicit SampleScope(bool& value,bool enable):flag(value) {flag=enable;}
            ~SampleScope() {flag=false;}
        };
        auto acquire=[&]() {
            SampleScope scope(r.targets.bindingSample,!x.write &&
                (x.type==NX_SEED_COMBINED || x.type==NX_SEED_TEXTURE));
            return r.provider.acquire(r.provider.user,&x,&result);
        };
        auto rc=acquire();
        if (rc!=NX_MLN_OK) return rc;
        leases.push_back(result);
        auto& ref=leases.back();
        if (x.type==NX_SEED_STORAGE) {
            storageWrites|=x.write!=0;
            const auto minAlign=std::max<uint64_t>(1,r.bindingLimits.gpu.limits.minStorageBufferOffsetAlignment);
            NxMlnStorageSpan span{};
            if (nx_mln_storage_span(&x,r.bindingLimits.gpu.limits.maxStorageBufferRange,&span)!=NX_MLN_OK ||
                !ref.buffer || ref.range!=span.allocation || ref.offset>UINT64_MAX-ref.range ||
                ref.offset%minAlign) return NX_MLN_BAD_ARGUMENT;
            buffers[i]={ref.buffer,ref.offset,ref.range};
            w.bufferDescriptor=&buffers[i];
        } else if (x.type==NX_SEED_UNIFORM_TEXEL || x.type==NX_SEED_STORAGE_TEXEL) {
            if (!ref.view) return NX_MLN_BAD_ARGUMENT;
            w.texelBufferResourceView=&ref.view;
        } else {
            const bool sampler=x.type==NX_SEED_SAMPLER || x.type==NX_SEED_COMBINED;
            const bool image=x.type!=NX_SEED_SAMPLER;
            if (bool(ref.sampler)!=sampler || bool(ref.view)!=image ||
                (x.type==NX_SEED_IMAGE && !ref.generalLayout)) return NX_MLN_BAD_ARGUMENT;
            images[i]={ref.sampler,ref.view,!image?MLN_IMAGE_LAYOUT_UNDEFINED:
                (ref.generalLayout?MLN_IMAGE_LAYOUT_GENERAL:MLN_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)};
            w.imageDescriptor=&images[i];
        }
    }
    if (!writes.empty()) r.api.update(r.cfg.device,uint32_t(writes.size()),writes.data(),0,nullptr);
    return NX_MLN_OK;
}
DrawBindings::~DrawBindings() {
    if (!renderer) return;
    for (auto h:sets) if (h) renderer->api.destroySet(renderer->cfg.device,h);
    uniform.clear(*renderer);
    for (auto& lease:leases) renderer->provider.release(renderer->provider.user,&lease,int(completed));
}
static NxMlnStatus allocateBindings(NxMlnRenderer& r,const NativeLayout& layout,const NativeValues& data,
    std::unique_ptr<DrawBindings>& owner,MlnResourceBindingSets& out) {
    return guardBindings([&]() -> NxMlnStatus {
        owner.reset(new(std::nothrow) DrawBindings);
        if (!owner) return NX_MLN_NO_MEMORY;
        auto rc=owner->bind(r,layout,data);
        if (rc!=NX_MLN_OK) return rc;
        out.bindingSetCount=uint32_t(owner->sets.size());
        out.bindingSets=owner->sets.empty()?nullptr:owner->sets.data();
        return NX_MLN_OK;
    });
}
} // namespace nx_mln

extern "C" NxMlnStatus nx_mln_stage_layout(NxMlnRenderer* r,const NxMlnSeedBatch* batch) {
    if (!r) return NX_MLN_BAD_ARGUMENT;
    r->nextLayout.reset();
    if (!batch || batch->valueCount) return NX_MLN_BAD_ARGUMENT;
    if (auto rc=r->editable();rc!=NX_MLN_OK && r->state!=State::Recording) return rc;
    return guardBindings([&]() -> NxMlnStatus {
        auto temp=std::unique_ptr<NativeLayout>(new(std::nothrow) NativeLayout);
        if (!temp) return NX_MLN_NO_MEMORY;
        auto rc=temp->create(*r,*batch);
        if (rc==NX_MLN_OK) r->nextLayout=std::move(temp);
        return rc;
    });
}
extern "C" NxMlnStatus nx_mln_stage_values(NxMlnRenderer* r,const NxMlnSeedBatch* batch) {
    if (!r) return NX_MLN_BAD_ARGUMENT;
    r->nextValues.reset();
    if (!batch) return NX_MLN_BAD_ARGUMENT;
    if (auto rc=r->editable();rc!=NX_MLN_OK && r->state!=State::Recording) return rc;
    return guardBindings([&]() -> NxMlnStatus {
        auto temp=std::unique_ptr<NativeValues>(new(std::nothrow) NativeValues);
        if (!temp) return NX_MLN_NO_MEMORY;
        auto rc=temp->freeze(*r,*batch);
        if (rc==NX_MLN_OK) r->nextValues=std::move(temp);
        return rc;
    });
}
extern "C" NxMlnStatus nx_mln_set_resource_provider(NxMlnRenderer* r,const NxMlnResourceProvider* provider) {
    if (!r || (provider && (!provider->acquire || !provider->release))) return NX_MLN_BAD_ARGUMENT;
    if (auto rc=r->editable();rc!=NX_MLN_OK) return rc;
    if (r->nextValues) return NX_MLN_BUSY;
    r->provider=provider?*provider:NxMlnResourceProvider{};
    return NX_MLN_OK;
}

namespace nx_mln {
