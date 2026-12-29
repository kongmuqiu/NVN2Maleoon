// SPDX-License-Identifier: MIT
// Synthetic host model. Every opaque handle points to a test-owned tag.
// The model checks object relationships and applies one simple uint kernel.
#include <nvn2maleoon/compute.hpp>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <vector>

#define REQUIRE(expr) do { if (!(expr)) { \
    std::fprintf(stderr, "compute check line %d: %s\n", __LINE__, #expr); std::abort(); \
} } while (false)

namespace {
using namespace nvn2maleoon;
using Result = ComputeStatus;
using U = std::uint32_t;
using Number = std::uint64_t;
using Words = std::vector<U>;

// Build a small SPIR-V 1.3 shader directly from its instructions.
// One x lane per group writes output[x] = input[x] + 1.
Words module() {
    enum : U {
        Void=1, Uint, Vector, InPointer, Invocation, Elements, Block,
        BlockPointer, WordPointer, Source, Dest, Zero, One, Signature,
        Main, Start, VectorId, X, ReadPtr, Value, Sum, WritePtr, Size, Bound
    };
    Words w{0x07230203u,0x10300u,0,Bound,0};
    auto emit = [&](U op, std::initializer_list<U> args) {
        w.push_back((U(args.size()+1)<<16) | op);
        w.insert(w.end(),args.begin(),args.end());
    };
    emit(17,{1});                            // Shader
    emit(14,{0,1});                          // Logical GLSL450
    emit(15,{5,Main,0x6e69616d,0,Invocation});
    emit(16,{Main,17,1,1,1});
    emit(71,{Invocation,11,28});             // GlobalInvocationId
    emit(71,{Size,11,25});                   // WorkgroupSize
    emit(71,{Elements,6,4});                 // ArrayStride
    emit(71,{Block,2});
    emit(72,{Block,0,35,0});                 // Offset
    emit(71,{Source,34,0});
    emit(71,{Source,33,2});
    emit(71,{Dest,34,0});
    emit(71,{Dest,33,7});
    emit(19,{Void});
    emit(21,{Uint,32,0});
    emit(23,{Vector,Uint,3});
    emit(32,{InPointer,1,Vector});
    emit(29,{Elements,Uint});
    emit(30,{Block,Elements});
    emit(32,{BlockPointer,12,Block});
    emit(32,{WordPointer,12,Uint});
    emit(33,{Signature,Void});
    emit(43,{Uint,Zero,0});
    emit(43,{Uint,One,1});
    emit(44,{Vector,Size,One,One,One});
    emit(59,{InPointer,Invocation,1});
    emit(59,{BlockPointer,Source,12});
    emit(59,{BlockPointer,Dest,12});
    emit(54,{Void,Main,0,Signature});
    emit(248,{Start});
    emit(61,{Vector,VectorId,Invocation});
    emit(81,{Uint,X,VectorId,0});
    emit(65,{WordPointer,ReadPtr,Source,Zero,X});
    emit(61,{Uint,Value,ReadPtr});
    emit(128,{Uint,Sum,Value,One});
    emit(65,{WordPointer,WritePtr,Dest,Zero,X});
    emit(62,{WritePtr,Sum});
    emit(253,{});
    emit(56,{});
    return w;
}

U* instruction(Words& w, U op, unsigned skip = 0) {
    for (std::size_t i=5; i<w.size(); i+=w[i]>>16)
        if ((w[i]&65535u)==op && !skip--) return &w[i];
    std::abort();
}

enum Type {Layout, Interface, Program, Set, Timeline, Kernel, Barrier, ComputeGraph,
           TransferGraph, Schedule, Total};
struct Tag { bool live{}; };
struct Model {
    Tag device,queue,object[Total];
    U bytes[24]{};
    unsigned calls{}, skip{}, creates{}, fail{}, live{}, writes{}, submitted{}, accepted{};
    unsigned waits{}, queries{}, executions{};
    Number current{}, requestedNs{};
    bool pending{}, lost{};
    MlnStatus waitResult{}, queryResult{}, submitResult{}, gpuResult{};
    MlnGpuLimits limits{};
    const MlnShaderDescriptor* source{};
    const MlnWriteBindingSet* sets{};
    const MlnComputeObjectGroupDescriptor* work{};
    const MlnSubmitDescriptor* queued{};
};
Model m;

MlnDevice device() { return reinterpret_cast<MlnDevice>(&m.device); }
MlnQueue queue() { return reinterpret_cast<MlnQueue>(&m.queue); }
MlnResource buffer() { return reinterpret_cast<MlnResource>(m.bytes); }
template<typename Handle> Handle tag(Type kind) {
    return reinterpret_cast<Handle>(&m.object[kind]);
}
template<typename Handle> void check(Handle h, Type kind) {
    REQUIRE(h == tag<Handle>(kind) && m.object[kind].live);
}
template<typename Handle> Handle create(Type kind) {
    REQUIRE(!m.pending && !m.object[kind].live && !m.lost);
    if (++m.creates == m.fail) return {};
    m.object[kind].live = true;
    ++m.live;
    return tag<Handle>(kind);
}
template<typename Handle> void drop(MlnDevice d, Handle h, Type kind) {
    REQUIRE(d == device() && !m.pending);
    check(h,kind);
    m.object[kind].live = false;
    --m.live;
}

void reset() {
    REQUIRE(!m.live && !m.pending);
    m = {};
    auto& limits = m.limits;
    limits.maxComputeWorkGroupCount[0] = 8;
    limits.maxComputeWorkGroupCount[1] = 4;
    limits.maxComputeWorkGroupCount[2] = 2;
    limits.maxComputeWorkGroupInvocations = 128;
    limits.maxBoundBindingSets = 1;
    limits.maxPerStageBindingStorageBuffers = 4;
    limits.maxBindingSetStorageBuffers = 4;
    limits.maxPerStageResources = 4;
    limits.maxStorageBufferRange = 64;
    limits.minStorageBufferOffsetAlignment = 16;
    for (auto& x : m.bytes) x = 0xabcdef01u;
    for (U i=0; i<8; ++i) m.bytes[4+i] = 3*i+1;
}

MlnStatus properties(MlnDevice d, MlnGpuProperties* p) {
    REQUIRE(d == device() && p);
    p->limits = m.limits;
    return m.gpuResult;
}
MlnBindingLayout layout(MlnDevice d, const MlnBindingLayoutDescriptor* x) {
    REQUIRE(d == device() && x && x->bindingCount == 2 && x->bindingFlags);
    for (U i=0; i<2; ++i) {
        const auto& b=x->bindings[i];
        REQUIRE(b.slot == (i?7u:2u) && b.slotCount == 1 && !x->bindingFlags[i]);
        REQUIRE(!b.immutableSamplers && b.stageFlags == MLN_SHADER_STAGE_COMPUTE_BIT);
        REQUIRE(b.type == MLN_BINDING_TYPE_STORAGE_BUFFER);
    }
    return create<MlnBindingLayout>(Layout);
}
void dropLayout(MlnDevice d, MlnBindingLayout h) {
    REQUIRE(!m.object[Interface].live && !m.object[Set].live);
    drop(d,h,Layout);
}
MlnProgramInterface programInterface(MlnDevice d, const MlnProgramInterfaceDescriptor* x) {
    REQUIRE(d == device() && x && x->bindingLayoutCount == 1 && x->bindingLayouts);
    check(x->bindingLayouts[0],Layout);
    return create<MlnProgramInterface>(Interface);
}
void dropInterface(MlnDevice d, MlnProgramInterface h) {
    REQUIRE(!m.object[Program].live);
    drop(d,h,Interface);
}
MlnProgram program(MlnDevice d, MlnProgramCache cache, const MlnComputeProgramState* x) {
    REQUIRE(d == device() && !cache && x);
    check(x->programInterface,Interface);
    REQUIRE(x->stage.stage == MLN_SHADER_STAGE_COMPUTE_BIT);
    REQUIRE(!std::strcmp(x->stage.name,"main") && !x->stage.compileTimeConstant);
    m.source=x->stage.shaderDescriptor;
    REQUIRE(m.source && m.source->sourceSize == module().size()*sizeof(U));
    return create<MlnProgram>(Program);
}
void dropProgram(MlnDevice d, MlnProgram h) {
    REQUIRE(!m.object[Kernel].live);
    drop(d,h,Program);
}
MlnBindingSet bindingSet(MlnDevice d, MlnBindingLayout l, U variable) {
    REQUIRE(d == device() && !variable);
    check(l,Layout);
    return create<MlnBindingSet>(Set);
}
void dropSet(MlnDevice d, MlnBindingSet h) {
    REQUIRE(!m.object[Kernel].live);
    drop(d,h,Set);
}
void bind(MlnDevice d, U n, const MlnWriteBindingSet* writes, U copies, const MlnCopyBindingSet* source) {
    REQUIRE(d == device() && n == 2 && writes && !copies && !source);
    m.sets = writes;
    for (U i=0;i<n;++i) {
        auto& w=writes[i];
        check(w.dstSet,Set);
        REQUIRE(w.dstBinding == (i?7u:2u) && w.bindingCount == 1 && !w.dstArrayElement);
        REQUIRE(w.bindingType == MLN_BINDING_TYPE_STORAGE_BUFFER && w.bufferDescriptor);
        REQUIRE(w.bufferDescriptor->bufferResource == buffer() && w.bufferDescriptor->range == 32);
        REQUIRE(w.bufferDescriptor->offset == (i?48u:16u));
    }
    ++m.writes;
}
MlnTimeline timeline(MlnDevice d, const MlnTimelineDescriptor* info) {
    REQUIRE(d == device() && info && info->type == MLN_TIMELINE_TYPE_COUNTER && !info->initialValue);
    return create<MlnTimeline>(Timeline);
}
void dropTimeline(MlnDevice d, MlnTimeline h) { drop(d,h,Timeline); }

MlnObjectGroup kernel(MlnDevice d, const MlnComputeObjectGroupDescriptor* info) {
    REQUIRE(d == device() && info && info->commandCount == 1);
    check(info->program,Program);
    REQUIRE(info->bindingSet && info->bindingSet->bindingSetCount == 1);
    REQUIRE(!info->bindingSet->firstSet && !info->bindingSet->dynamicOffsetCount);
    check(info->bindingSet->bindingSets[0],Set);
    REQUIRE(info->programConstant && !info->programConstant->programConstantCount);
    REQUIRE(info->commands && info->commands->bindingSet == info->bindingSet);
    REQUIRE(info->commands->programConstant == info->programConstant);
    const auto* op = info->commands->command;
    REQUIRE(op && op->type == MLN_COMPUTE_COMMAND_TYPE_GROUP_COUNT && !op->baseGroup);
    REQUIRE(op->data.groupCount);
    m.work = info;
    return create<MlnObjectGroup>(Kernel);
}
MlnObjectGroup barrier(MlnDevice d, const MlnBarrierObjectGroupDescriptor* info) {
    REQUIRE(d == device() && info && info->memoryBarrierCount == 1);
    const auto& b = info->memoryBarriers[0];
    REQUIRE(b.srcStageMask == MLN_PROGRAM_STAGE_COMPUTE_SHADER_BIT);
    REQUIRE(b.srcAccessMask & MLN_ACCESS_SHADER_WRITE_BIT);
    REQUIRE(b.dstStageMask & MLN_PROGRAM_STAGE_HOST_BIT);
    REQUIRE(b.dstAccessMask & MLN_ACCESS_MEMORY_READ_BIT);
    return create<MlnObjectGroup>(Barrier);
}
void dropObject(MlnDevice d, MlnObjectGroup h) {
    REQUIRE(!m.object[ComputeGraph].live && !m.object[TransferGraph].live);
    drop(d,h,h==tag<MlnObjectGroup>(Kernel)?Kernel:Barrier);
}
MlnDataGraph computeGraph(MlnDevice d, const MlnComputeDataGraphDescriptor* x) {
    REQUIRE(d == device() && x && x->objectGroupCount == 1);
    check(x->objectGroups[0],Kernel);
    return create<MlnDataGraph>(ComputeGraph);
}
MlnDataGraph transferGraph(MlnDevice d, const MlnTransferDataGraphDescriptor* x) {
    REQUIRE(d == device() && x && x->objectGroupCount == 1);
    check(x->objectGroups[0],Barrier);
    return create<MlnDataGraph>(TransferGraph);
}
void dropGraph(MlnDevice d, MlnDataGraph g) {
    REQUIRE(!m.object[Schedule].live);
    drop(d,g,g==tag<MlnDataGraph>(ComputeGraph)?ComputeGraph:TransferGraph);
}
MlnSchedulingGraph schedule(MlnDevice d, const MlnSchedulingGraphDescriptor* x) {
    REQUIRE(d == device() && x && x->passNodeCount == 2);
    REQUIRE(x->passNodes[0].passId == 1 && !x->passNodes[0].depCount);
    const auto& post = x->passNodes[1];
    REQUIRE(post.passId == 2 && post.depCount == 1 && post.depPasses[0].passId == 1);
    REQUIRE(post.depPasses[0].srcStage == MLN_PROGRAM_STAGE_ALL_COMMANDS_BIT);
    REQUIRE(post.depPasses[0].dstStage == MLN_PROGRAM_STAGE_ALL_COMMANDS_BIT);
    return create<MlnSchedulingGraph>(Schedule);
}
void dropSchedule(MlnDevice d, MlnSchedulingGraph h) { drop(d,h,Schedule); }

MlnStatus result(MlnStatus value) {
    if (value == MLN_STATUS_DEVICE_LOST) {
        m.pending = false;
        m.lost = true;
    }
    return value;
}
MlnStatus queueSubmit(MlnQueue q, const MlnSubmitDescriptor* info) {
    REQUIRE(q == queue() && info && !m.pending && !m.lost && m.live == Total);
    REQUIRE(info->schedulingGraphCount == 1 && !info->waitTimelineCount && info->signalTimelineCount == 1);
    const auto& graph = info->schedulingGraphs[0];
    check(graph.schedulingGraph,Schedule);
    REQUIRE(graph.dataGraphCount == 2);
    REQUIRE(graph.dataGraphs[0].passId == 1 && graph.dataGraphs[1].passId == 2);
    check(graph.dataGraphs[0].dataGraph,ComputeGraph);
    check(graph.dataGraphs[1].dataGraph,TransferGraph);
    const auto& signal = info->signalTimelines[0];
    check(signal.timeline,Timeline);
    REQUIRE(!signal.passCount && signal.value == m.current+1);
    ++m.submitted;
    if (m.submitResult == MLN_STATUS_SUCCESS) {
        ++m.accepted;
        m.pending = true;
        m.queued = info;
    }
    return result(m.submitResult);
}
MlnStatus waitFor(MlnDevice d, const MlnTimelineWaitDescriptor* info, Number ns) {
    REQUIRE(d == device() && info && ns && info->timelineCount == 1);
    check(info->timelines[0],Timeline);
    REQUIRE(info->values[0] == m.queued->signalTimelines[0].value);
    ++m.waits;
    m.requestedNs = ns;
    return result(m.waitResult);
}
MlnStatus getValue(MlnDevice d, MlnTimeline t, Number* value) {
    REQUIRE(d == device() && value && !m.lost);
    check(t,Timeline);
    ++m.queries;
    *value = m.current;
    return result(m.queryResult);
}

PFN_MlnVoidFunction resolve(MlnDevice d, const char* name) {
    REQUIRE(d == device());
    if (++m.calls == m.skip) return nullptr;
#define ENTRY(n, impl) if (!std::strcmp(name,"Mln" #n)) { \
    PFN_Mln##n fn = impl; return reinterpret_cast<PFN_MlnVoidFunction>(fn); }
    ENTRY(GetGpuProperties,properties)
    ENTRY(CreateBindingLayout,layout)
    ENTRY(DestroyBindingLayout,dropLayout)
    ENTRY(CreateProgramInterface,programInterface)
    ENTRY(DestroyProgramInterface,dropInterface)
    ENTRY(CreateComputeProgram,program)
    ENTRY(DestroyProgram,dropProgram)
    ENTRY(CreateBindingSet,bindingSet)
    ENTRY(DestroyBindingSet,dropSet)
    ENTRY(UpdateBindingSets,bind)
    ENTRY(CreateComputeObjectGroup,kernel)
    ENTRY(CreateBarrierObjectGroup,barrier)
    ENTRY(DestroyObjectGroup,dropObject)
    ENTRY(CreateComputeDataGraph,computeGraph)
    ENTRY(CreateTransferDataGraph,transferGraph)
    ENTRY(DestroyDataGraph,dropGraph)
    ENTRY(CreateSchedulingGraph,schedule)
    ENTRY(DestroySchedulingGraph,dropSchedule)
    ENTRY(CreateTimeline,timeline)
    ENTRY(DestroyTimeline,dropTimeline)
    ENTRY(QueueSubmit,queueSubmit)
    ENTRY(WaitForTimelines,waitFor)
    ENTRY(GetTimelineValue,getValue)
#undef ENTRY
    std::abort();
}

// Execute only the self-authored model kernel. A signal is explicit, and
// an early return from waitFor alone never authorizes object destruction.
void signal(U n) {
    REQUIRE(m.pending && !m.lost && m.live==Total);
    const auto& groups = *m.work->commands->command->data.groupCount;
    REQUIRE(groups.groupCountX == n && groups.groupCountY == 1 && groups.groupCountZ == 1);
    const auto original = module();
    REQUIRE(!std::memcmp(m.source->source,original.data(),original.size()*sizeof(U)));
    const auto& in = *m.sets[0].bufferDescriptor;
    const auto& out = *m.sets[1].bufferDescriptor;
    REQUIRE(in.bufferResource == buffer() && out.bufferResource == buffer());
    REQUIRE(n*4 <= in.range && n*4 <= out.range);
    for (U i=0; i<n; ++i) m.bytes[out.offset/4+i] = m.bytes[in.offset/4+i]+1;
    m.current = m.queued->signalTimelines[0].value;
    m.pending = false;
    ++m.executions;
}
struct Fixture {
    ComputeConfig cfg{device(),queue(),resolve};
    Words words = module();
    StorageBinding data[2]{{2,buffer(),sizeof(m.bytes),16,32},{7,buffer(),sizeof(m.bytes),48,32}};
    Result open(Compute*& c) {
        return openCompute(c,cfg,words.data(),words.size(),data,2);
    }
};

void lifecycle() {
    reset();
    Compute* c = nullptr;
    REQUIRE(Fixture().open(c)==Result::ok && m.live==5 && m.writes==1);
    REQUIRE(waitCompute(c,1,0)==Result::invalidArgument && !pendingCompute(c));
    Number ticket=0;
    REQUIRE(dispatchCompute(c,{8,1,1},ticket)==Result::ok && ticket==1 && m.pending);
    REQUIRE(dispatchCompute(c,{8,1,1},ticket)==Result::busy && ticket==1 && m.submitted==1);
    REQUIRE(waitCompute(c,2,11)==Result::invalidArgument);
    REQUIRE(waitCompute(c,ticket,0)==Result::timeout && !m.waits && m.queries==1);
    m.waitResult=MLN_STATUS_TIMEOUT;
    REQUIRE(waitCompute(c,ticket,17)==Result::timeout && m.requestedNs==17);
    m.waitResult=MLN_STATUS_OUT_OF_HOST_MEMORY;
    REQUIRE(waitCompute(c,ticket,23)==Result::outOfMemory);
    m.waitResult=MLN_STATUS_SUCCESS;
    REQUIRE(waitCompute(c,ticket,31)==Result::timeout); // Early wake
    m.queryResult=MLN_STATUS_NOT_READY;
    REQUIRE(waitCompute(c,ticket,0)==Result::timeout);
    m.queryResult=MLN_STATUS_OUT_OF_DEVICE_MEMORY;
    REQUIRE(waitCompute(c,ticket,0)==Result::outOfMemory);
    m.queryResult=MLN_STATUS_INITIALIZATION_FAILED;
    REQUIRE(waitCompute(c,ticket,0)==Result::driverError);
    m.queryResult=MLN_STATUS_SUCCESS;
    REQUIRE(m.live==Total && m.pending && m.accepted==1 && pendingCompute(c)==1);
    REQUIRE(closeCompute(c)==Result::busy && c && m.bytes[12]==0xabcdef01u);
    signal(8);
    REQUIRE(closeCompute(c)==Result::busy && c);
    REQUIRE(waitCompute(c,ticket,0)==Result::ok && m.live==5 && !pendingCompute(c));
    const auto polls=m.queries;
    REQUIRE(waitCompute(c,ticket,20)==Result::ok && polls==m.queries);
    for (U i=0;i<8;++i) REQUIRE(m.bytes[12+i]==3*i+2);
    for (U i=0;i<4;++i) REQUIRE(m.bytes[i]==0xabcdef01u && m.bytes[20+i]==0xabcdef01u);
    m.bytes[4]=44;
    REQUIRE(dispatchCompute(c,{1,1,1},ticket)==Result::ok && ticket==2 && pendingCompute(c)==2);
    REQUIRE(waitCompute(c,1,0)==Result::invalidArgument);
    REQUIRE(waitCompute(c,2,0)==Result::timeout && m.pending);
    signal(1);
    REQUIRE(waitCompute(c,ticket,19)==Result::ok && m.bytes[12]==45 && m.bytes[13]==5);
    REQUIRE(m.writes==1 && m.executions==2 && m.submitted==2 && m.accepted==2);
    REQUIRE(closeCompute(c)==Result::ok && !c && !m.live && closeCompute(c)==Result::ok);
    std::puts("PASS 2 dispatches, early wake, polling, retry, reuse, guards and caller lifetime");
}

void failures() {
    reset();
    Compute* c=nullptr;
    REQUIRE(Fixture().open(c)==Result::ok);
    const unsigned calls=m.calls;
    REQUIRE(closeCompute(c)==Result::ok && calls==23);
    for (unsigned i=1;i<=calls;++i) {
        reset();
        m.skip=i;
        REQUIRE(Fixture().open(c)==Result::missingApi && !c && !m.live && !m.creates);
    }
    for (unsigned i=1;i<=Total;++i) {
        reset();
        m.fail=i;
        auto status=Fixture().open(c);
        if (i<=5) {
            REQUIRE(status==Result::driverError && !c && !m.live);
        } else {
            REQUIRE(status==Result::ok);
            Number ticket=91;
            REQUIRE(dispatchCompute(c,{4,1,1},ticket)==Result::driverError);
            REQUIRE(ticket==91 && m.live==5 && !pendingCompute(c) && !m.submitted);
            REQUIRE(dispatchCompute(c,{4,1,1},ticket)==Result::ok && ticket==1);
            signal(4);
            REQUIRE(waitCompute(c,ticket,1)==Result::ok);
            REQUIRE(closeCompute(c)==Result::ok && !m.live);
        }
    }
    reset();
    m.gpuResult = MLN_STATUS_FEATURE_NOT_PRESENT;
    REQUIRE(Fixture().open(c)==Result::unsupported && !c && !m.live);
    reset();
    REQUIRE(Fixture().open(c)==Result::ok);
    Number ticket=57;
    m.submitResult=MLN_STATUS_OUT_OF_DEVICE_MEMORY;
    REQUIRE(dispatchCompute(c,{2,1,1},ticket)==Result::outOfMemory && !pendingCompute(c));
    REQUIRE(!m.accepted && m.live==5 && ticket==57);
    m.submitResult=MLN_STATUS_SUCCESS;
    REQUIRE(dispatchCompute(c,{2,1,1},ticket)==Result::ok && ticket==1);
    signal(2);
    REQUIRE(waitCompute(c,ticket,3)==Result::ok && m.accepted==1 && m.executions==1);
    REQUIRE(closeCompute(c)==Result::ok && !m.live);
    std::puts("PASS missing entry points, 10 native creation failures and rejected submission");
}

void losses() {
    for (unsigned where=0;where<3;++where) {
        reset();
        Compute* c=nullptr;
        REQUIRE(Fixture().open(c)==Result::ok);
        Number ticket=0;
        if (!where) m.submitResult=MLN_STATUS_DEVICE_LOST;
        const auto s=dispatchCompute(c,{1,1,1},ticket);
        if (!where) REQUIRE(s==Result::deviceLost && !ticket);
        else {
            REQUIRE(s==Result::ok && m.pending && ticket==1);
            if (where==1) m.waitResult=MLN_STATUS_DEVICE_LOST;
            else m.queryResult=MLN_STATUS_DEVICE_LOST;
            REQUIRE(waitCompute(c,ticket,10)==Result::deviceLost);
            REQUIRE(waitCompute(c,ticket,0)==Result::deviceLost);
        }
        REQUIRE(m.lost && !m.pending && !pendingCompute(c) && m.live==5);
        REQUIRE(dispatchCompute(c,{1,1,1},ticket)==Result::deviceLost && m.submitted==1);
        REQUIRE(closeCompute(c)==Result::ok && !m.live);
    }
    std::puts("PASS device loss during submission, wait and counter read");
}

template<class Change> void rejected(Change change) {
    reset();
    Fixture f;
    change(f);
    Compute* c=nullptr;
    REQUIRE(f.open(c)!=Result::ok && !c && !m.creates && !m.live);
}
void interfaces() {
    rejected([](Fixture& f){f.cfg.device={};});
    rejected([](Fixture& f){f.cfg.queue={};});
    rejected([](Fixture& f){f.cfg.getDeviceProcAddr=nullptr;});
    rejected([](Fixture& f){f.words[0]=0;});
    rejected([](Fixture& f){f.words[3]=0;});
    rejected([](Fixture& f){f.words[5]=0;});
    rejected([](Fixture& f){f.words.pop_back();});
    rejected([](Fixture& f){instruction(f.words,15)[1]=4;});
    rejected([](Fixture& f){instruction(f.words,16)[3]=256;});
    rejected([](Fixture& f){instruction(f.words,16)[3]=0;});
    rejected([](Fixture& f){instruction(f.words,44)[3]=12;});
    rejected([](Fixture& f){instruction(f.words,71,4)[3]=1;});
    rejected([](Fixture& f){instruction(f.words,71,5)[3]=7;});
    rejected([](Fixture& f){instruction(f.words,59,1)[3]=2;});
    rejected([](Fixture& f){instruction(f.words,32,1)[3]=6;});
    rejected([](Fixture& f){f.data[0].buffer={};});
    rejected([](Fixture& f){f.data[0].bytes=0;});
    rejected([](Fixture& f){f.data[0].binding=1;});
    rejected([](Fixture& f){f.data[1].binding=f.data[0].binding;});
    rejected([](Fixture& f){f.data[1].offset=32;});
    rejected([](Fixture& f){f.data[0].offset=8;});
    rejected([](Fixture& f){f.data[1].bufferBytes-=4;});
    rejected([](Fixture& f){f.data[1].offset=~Number{0}-15;f.data[1].bufferBytes=~Number{0};});
    rejected([](Fixture&){m.limits.maxBoundBindingSets=0;});
    rejected([](Fixture&){m.limits.maxStorageBufferRange=31;});
    rejected([](Fixture&){m.limits.maxPerStageResources=1;});
    rejected([](Fixture&){m.limits.maxComputeWorkGroupInvocations=0;});

    reset();
    Compute* c=nullptr;
    Fixture f;
    REQUIRE(openCompute(c,f.cfg,f.words.data(),f.words.size(),f.data,1)==Result::invalidArgument);
    REQUIRE(!c && !m.live);
    REQUIRE(f.open(c)==Result::ok);
    REQUIRE(f.open(c)==Result::invalidArgument);
    Number t=77;
    for (auto bad : {WorkgroupCount{0,1,1},WorkgroupCount{9,1,1},WorkgroupCount{1,5,1},
                     WorkgroupCount{1,1,3},WorkgroupCount{1,0,1},WorkgroupCount{1,1,0}}) {
        REQUIRE(dispatchCompute(c,bad,t)!=Result::ok && t==77 && !m.submitted && m.live==5);
    }
    REQUIRE(closeCompute(c)==Result::ok && !m.live);
    std::puts("PASS entry, binding, layout, byte range, local size and dispatch checks");
}
} // namespace

int main(int argc, char** argv) {
    if (argc == 3 && !std::strcmp(argv[1], "--emit-test-module")) {
        const auto code = module();
        auto* out = std::fopen(argv[2], "wb");
        REQUIRE(out && std::fwrite(code.data(), sizeof(U), code.size(), out)==code.size());
        REQUIRE(std::fclose(out)==0);
        return 0;
    }
    REQUIRE(argc==1);
    lifecycle();
    failures();
    losses();
    interfaces();
}
