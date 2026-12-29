namespace {
// A zero-binding draw is valid only when the provided vertex module has
// no application-supplied inputs. Accept a single main entry point and
// directly decorated VertexIndex / InstanceIndex variables only.
bool vertexIsProcedural(const uint32_t* words,size_t bytes) {
    if (!words || bytes<24 || bytes%4 || words[0]!=0x07230203u ||
        words[1]<0x00010000u || words[1]>0x00010600u || words[4]) return false;
    uint32_t mainId=0,builtins[2]{};
    bool function=false;
    const size_t count=bytes/4;
    for (size_t at=5;at<count;) {
        const auto* p=words+at;
        const uint32_t op=p[0]&0xffffu,n=p[0]>>16;
        if (!n || n>count-at) return false;
        if (op==15) { // OpEntryPoint Vertex ... "main"
            if (mainId || n<5 || p[1]!=0 || !p[2] || p[3]!=0x6e69616du || p[4]) return false;
            mainId=p[2];
        } else if (op==71 && n==4 && p[2]==11 && (p[3]==42 || p[3]==43)) {
            const auto k=p[3]-42;
            if (builtins[k] || !p[1]) return false;
            builtins[k]=p[1];
        } else if (op==59) { // OpVariable
            if (n<4) return false;
            if (p[3]==1 && (!p[2] || (p[2]!=builtins[0] && p[2]!=builtins[1]))) return false;
        } else if (op==54 && n>=5 && p[2]==mainId) function=true;
        at+=n;
    }
    return mainId && function;
}

struct AttributeInfo { MlnFormat format; uint32_t bytes,alignment; };
AttributeInfo attributeInfo(uint32_t code) {
    switch (code) {
        case NX_MLN_FLOAT2: return {MLN_FORMAT_R32G32_SFLOAT,8,4};
        case NX_MLN_FLOAT3: return {MLN_FORMAT_R32G32B32_SFLOAT,12,4};
        case NX_MLN_FLOAT4: return {MLN_FORMAT_R32G32B32A32_SFLOAT,16,4};
        case NX_MLN_RGBA8_UNORM: return {MLN_FORMAT_R8G8B8A8_UNORM,4,1};
        case NX_MLN_HALF2: return {MLN_FORMAT_R16G16_SFLOAT,4,2};
        default: return {MLN_FORMAT_UNDEFINED,0,0};
    }
}
}
extern "C" uint32_t nx_mln_vertex_bytes(uint32_t format) {return attributeInfo(format).bytes;}

extern "C" NxMlnStatus nx_mln_base_layout(const NxMlnRenderer* r,NxMlnLayout* out) {
    if (!r || !out) return NX_MLN_BAD_ARGUMENT;
    *out=r->layout;
    return NX_MLN_OK;
}

bool NativeVertices::same(const NxMlnVertexLayout& b) const {
    if (layout.attributes!=b.attributes || layout.streams!=b.streams) return false;
    for (unsigned i=0;i<NX_MLN_VERTEX_SLOTS;++i) {
        if (b.attributes&(1u<<i)) {
            const auto& a=layout.attribute[i];const auto& v=b.attribute[i];
            if (a.format!=v.format || a.stream!=v.stream || a.offset!=v.offset) return false;
        }
        if (b.streams&(1u<<i)) {
            const auto& a=layout.step[i];const auto& v=b.step[i];
            if (a.stride!=v.stride || a.divisor!=v.divisor) return false;
        }
    }
    return true;
}

NxMlnStatus NativeVertices::configure(NxMlnRenderer& r,const NxMlnVertexLayout& raw) {
    if ((raw.streams|raw.attributes)>>NX_MLN_VERTEX_SLOTS) return NX_MLN_BAD_ARGUMENT;
    if (!raw.attributes) return raw.streams?NX_MLN_BAD_ARGUMENT:NX_MLN_OK;
    const auto d=r.cfg.device;
    const auto gpa=r.cfg.getDeviceProcAddr;
    auto gpu=reinterpret_cast<PFN_MlnGetGpuProperties>(gpa(d,"MlnGetGpuProperties"));
    auto format=reinterpret_cast<PFN_MlnGetGpuFormatProperties>(gpa(d,"MlnGetGpuFormatProperties"));
    if (!gpu || !format) return NX_MLN_MISSING_API;
    MlnGpuProperties props{};
    auto rc=status(gpu(d,&props)); if (rc!=NX_MLN_OK) return rc;
    const auto& l=props.limits;
    uint32_t used=0;
    for (uint32_t i=0;i<NX_MLN_VERTEX_SLOTS;++i) if (raw.attributes&(1u<<i)) {
        const auto& e=raw.attribute[i];
        if (i>=l.maxVertexInputAttributes || e.stream>=NX_MLN_VERTEX_SLOTS ||
            !(raw.streams&(1u<<e.stream)) || e.offset>l.maxVertexInputAttributeOffset)
            return NX_MLN_UNSUPPORTED;
        used|=1u<<e.stream;
    }
    uint32_t dense[NX_MLN_VERTEX_SLOTS]{};
    for (uint32_t i=0;i<NX_MLN_VERTEX_SLOTS;++i) if (used&(1u<<i)) {
        const auto& s=raw.step[i];
        const auto slot=input.vertexBindingStateCount++;
        if (slot>=l.maxVertexInputBindings || s.stride>l.maxVertexInputBindingStride) return NX_MLN_UNSUPPORTED;
        dense[i]=slot;stream[slot]=i;
        bindings[slot]={slot,s.stride,s.divisor?MLN_VERTEX_INPUT_RATE_INSTANCE:MLN_VERTEX_INPUT_RATE_VERTEX,
                        s.divisor?s.divisor:1u};
    }
    for (uint32_t i=0;i<NX_MLN_VERTEX_SLOTS;++i) if (raw.attributes&(1u<<i)) {
        const auto& e=raw.attribute[i];
        const auto f=attributeInfo(e.format);
        if (!f.bytes) return NX_MLN_UNSUPPORTED;
        MlnGpuFormatProperties flags{};
        rc=status(format(d,f.format,&flags));if (rc!=NX_MLN_OK) return rc;
        if (!(flags.bufferFeatures&MLN_FORMAT_FEATURE_VERTEX_BUFFER_BIT)) return NX_MLN_UNSUPPORTED;
        const auto slot=dense[e.stream];
        if (e.offset%f.alignment || raw.step[e.stream].stride%f.alignment) return NX_MLN_UNSUPPORTED;
        lastByte[slot]=std::max(lastByte[slot],uint64_t(e.offset)+f.bytes);
        alignment[slot]=std::max(alignment[slot],f.alignment);
        attributes[input.vertexAttributeStateCount++]={i,slot,f.format,e.offset};
    }
    input.vertexBindingStates=bindings;input.vertexAttributeStates=attributes;
    layout=raw;
    return NX_MLN_OK;
}

namespace {
NxMlnStatus selectVertices(NxMlnRenderer& r,Program& p,const NxMlnVertexLayout& layout,
                           VertexPacket& packet,const NativeVertices*& active,MlnProgram& program) {
    if (!layout.attributes && (layout.streams ||
        !vertexIsProcedural(p.owned[0].get(),p.shader[0].sourceSize))) return NX_MLN_UNSUPPORTED;
    if (p.primary && p.primary->same(layout)) {
        active=p.primary.get(); program=p.handle;return NX_MLN_OK;
    }
    unsigned count=0;
    for (auto* n=p.variants.get();n;n=n->next.get(),++count) {
        if (n->format.same(layout)) {active=&n->format;program=n->program;return NX_MLN_OK;}
    }
    auto v=std::unique_ptr<VertexVariant>(new(std::nothrow) VertexVariant);
    if (!v) return NX_MLN_NO_MEMORY;
    const auto rc=v->format.configure(r,layout);
    if (rc!=NX_MLN_OK) return rc;
    v->state=p.state;
    v->state.vertexInputState=&v->format.input;
    v->device=r.cfg.device;v->destroy=r.api.DestroyProgram;
    v->program=r.api.CreateGraphicsProgram(r.cfg.device,r.cache,&v->state);
    if (!v->program) return NX_MLN_DRIVER_ERROR;
    active=&v->format;program=v->program;
    // Retain a bounded number per base program. A less common layout still
    // works, with lifetime tied to its actual native packet.
    if (count<16) {v->next=std::move(p.variants);p.variants=std::move(v);}
    else packet.transient=std::move(v);
    return NX_MLN_OK;
}

NxMlnStatus bindVertices(NxMlnRenderer& r,const NxMlnDraw& d,const NativeVertices& input,
                         const NxMlnVertexBindings& sources,VertexPacket& packet,
                         MlnResourceVertexBuffers& vertices,uint64_t& capacity) {
    if (sources.mask>>NX_MLN_VERTEX_SLOTS) return NX_MLN_BAD_ARGUMENT;
    const auto n=input.input.vertexBindingStateCount;
    capacity=UINT64_MAX;
    if (!n) {
        if (sources.mask || d.vertexBuffer || d.vertexOffset) return NX_MLN_BAD_ARGUMENT;
        vertices={};
        return NX_MLN_OK;
    }
    for (uint32_t slot=0;slot<n;++slot) {
        const auto stream=input.stream[slot];
        const auto& step=input.layout.step[stream];
        const auto& range=sources.range[stream];
        if (!(sources.mask&(1u<<stream))) return NX_MLN_BAD_ARGUMENT;
        auto* b=find(r.buffers,range.buffer);
        if (!b || b->kind!=NX_MLN_VERTEX || range.offset>b->bytes ||
            range.bytes>b->bytes-range.offset || range.bytes<input.lastByte[slot] ||
            range.offset%input.alignment[slot]) return NX_MLN_BAD_ARGUMENT;
        const auto available=step.stride?1+(range.bytes-input.lastByte[slot])/step.stride:UINT64_MAX;
        if (step.divisor) {
            if (step.divisor>1 && d.firstInstance) return NX_MLN_UNSUPPORTED;
            const uint64_t final=uint64_t(d.firstInstance)+(d.instanceCount-1)/step.divisor;
            if (final>=available) return NX_MLN_BAD_ARGUMENT;
        } else capacity=std::min(capacity,available);
        packet.resources[slot]=b->storage.resource;
        packet.starts[slot]=range.offset;packet.sizes[slot]=range.bytes;packet.strides[slot]=step.stride;
    }
    vertices={0,n,packet.resources,packet.starts,packet.sizes,packet.strides};
    return NX_MLN_OK;
}
}
