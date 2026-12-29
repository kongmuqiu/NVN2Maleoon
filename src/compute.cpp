// SPDX-License-Identifier: MIT
#include <nvn2maleoon/compute.hpp>
#include <cstring>
#include <limits>
#include <memory>
#include <new>

namespace nvn2maleoon {
namespace compute_detail {
using Status = ComputeStatus;
using Word = std::uint32_t;
using Size = std::uint64_t;

constexpr std::size_t maxSlots = 32;
constexpr std::size_t maxWords = 4u << 20;
constexpr Word maxIds = 1u << 20;

// Every entry is resolved on the device supplied by the caller.
#define COMPUTE_PROCS(X) \
    X(GetGpuProperties) X(CreateBindingLayout) X(DestroyBindingLayout) \
    X(CreateProgramInterface) X(DestroyProgramInterface) \
    X(CreateComputeProgram) X(DestroyProgram) \
    X(CreateBindingSet) X(DestroyBindingSet) X(UpdateBindingSets) \
    X(CreateComputeObjectGroup) X(CreateBarrierObjectGroup) X(DestroyObjectGroup) \
    X(CreateComputeDataGraph) X(CreateTransferDataGraph) X(DestroyDataGraph) \
    X(CreateSchedulingGraph) X(DestroySchedulingGraph) X(QueueSubmit) \
    X(CreateTimeline) X(DestroyTimeline) X(WaitForTimelines) X(GetTimelineValue)

struct Api {
#define FIELD(name) PFN_Mln##name name{};
    COMPUTE_PROCS(FIELD)
#undef FIELD

    bool load(const ComputeConfig& c) {
#define FETCH(name) \
        name = reinterpret_cast<PFN_Mln##name>(c.getDeviceProcAddr(c.device, "Mln" #name)); \
        if (!name) return false;
        COMPUTE_PROCS(FETCH)
#undef FETCH
        return true;
    }
};
#undef COMPUTE_PROCS

static Status translate(MlnStatus status) {
    switch (status) {
    case MLN_STATUS_SUCCESS: return Status::ok;
    case MLN_STATUS_TIMEOUT:
    case MLN_STATUS_NOT_READY: return Status::timeout;
    case MLN_STATUS_DEVICE_LOST: return Status::deviceLost;
    case MLN_STATUS_OUT_OF_HOST_MEMORY:
    case MLN_STATUS_OUT_OF_DEVICE_MEMORY: return Status::outOfMemory;
    case MLN_STATUS_UNSUPPORTED:
    case MLN_STATUS_FEATURE_NOT_PRESENT: return Status::unsupported;
    case MLN_STATUS_INVALID_ARGUMENT: return Status::invalidArgument;
    default: return Status::driverError;
    }
}

static Status checkBuffers(const StorageBinding* data, std::size_t count,
                           const MlnGpuLimits& limits) {
    if (!limits.maxBoundBindingSets || count > limits.maxPerStageBindingStorageBuffers ||
        count > limits.maxBindingSetStorageBuffers || count > limits.maxPerStageResources)
        return Status::unsupported;
    for (std::size_t i = 0; i < count; ++i) {
        const auto& b = data[i];
        if (!b.buffer || !b.bytes || b.offset > b.bufferBytes || b.bytes > b.bufferBytes - b.offset ||
            ((b.offset | b.bytes) & 3) || (i && b.binding <= data[i-1].binding))
            return Status::invalidArgument;
        if (b.bytes > limits.maxStorageBufferRange ||
            (limits.minStorageBufferOffsetAlignment && b.offset % limits.minStorageBufferOffsetAlignment))
            return Status::unsupported;
        for (std::size_t j = 0; j < i; ++j) {
            const auto& a = data[j];
            if (a.buffer != b.buffer) continue;
            if (a.bufferBytes != b.bufferBytes) return Status::invalidArgument;
            if (a.offset < b.offset + b.bytes && b.offset < a.offset + a.bytes)
                return Status::unsupported;
        }
    }
    return Status::ok;
}

// A narrow interface check on already validated SPIR-V. All types,
// decorations and variables used here precede the first function.
// The owner still validates the shader and its access bounds.
struct Id {
    const Word* definition{};
    Word binding{}, set{};
    bool hasBinding{}, hasSet{}, block{};
};

static Status checkShader(const Word* w, std::size_t size, const StorageBinding* data,
                          std::size_t count, const MlnGpuLimits& limits) {
    if (size < 5 || w[0] != 0x07230203 || !w[3] || w[4]) return Status::invalidShader;
    if (size > maxWords || w[3] > maxIds || w[1] < 0x10300 ||
        w[1] > 0x10500 || (w[1] & 255)) return Status::unsupported;
    std::unique_ptr<Id[]> ids(new(std::nothrow) Id[w[3]]);
    if (!ids) return Status::outOfMemory;
    const auto valid = [w](Word v) { return v != 0 && v < w[3]; };
    const auto define = [&](Word v, const Word* p) {
        if (!valid(v) || ids[v].definition) return false;
        ids[v].definition = p;
        return true;
    };
    Word entry = 0, local[3]{}, workgroup = 0;
    bool shader = false, memory = false, main = false, body = false;
    bool inFunction = false, label = false;
    Size bound = 0;
    for (std::size_t i = 5; i < size;) {
        const Word* p = w+i;
        const Word n = p[0] >> 16;
        const Word op = p[0] & 65535u;
        if (!n || n > size-i) return Status::invalidShader;
        i += n;
        switch (op) {
        case 17: // OpCapability Shader
            if (n != 2 || p[1] != 1) return Status::unsupported;
            shader = true;
            break;
        case 14: // Logical, GLSL450
            if (n != 3 || memory || p[1] || p[2] != 1) return Status::unsupported;
            memory = true;
            break;
        case 15: // OpEntryPoint GLCompute ... main
            if (n < 5 || entry || p[1] != 5 || !valid(p[2]) ||
                p[3] != 0x6e69616d || p[4]) return Status::unsupported;
            entry = p[2];
            break;
        case 16: // OpExecutionMode LocalSize
            if (n != 6 || !entry || p[1] != entry || p[2] != 17 || local[0])
                return Status::unsupported;
            for (unsigned k = 0; k < 3; ++k) {
                if (!p[3+k]) return Status::invalidShader;
                local[k] = p[3+k];
            }
            break;
        case 10: // extensions, specialization, decoration groups, mode IDs
        case 48: case 49: case 50: case 51: case 52:
        case 73: case 74: case 75: case 331: case 332:
            return Status::unsupported;
        case 71: { // Direct Block, BuiltIn, Binding, DescriptorSet decorations
            if (n < 3 || !valid(p[1])) return Status::invalidShader;
            auto& id = ids[p[1]];
            if (p[2] == 2) {
                if (n != 3 || id.block) return Status::invalidShader;
                id.block = true;
            } else if (p[2] == 11) {
                if (n != 4) return Status::invalidShader;
                if (p[3] == 25) {
                    if (workgroup) return Status::invalidShader;
                    workgroup = p[1];
                }
            } else if (p[2] == 33 || p[2] == 34) {
                const bool binding = p[2] == 33;
                bool& present = binding ? id.hasBinding : id.hasSet;
                if (n != 4 || present) return Status::invalidShader;
                (binding ? id.binding : id.set) = p[3];
                present = true;
            }
            break;
        }
        case 30: // OpTypeStruct
            if (n < 3 || !define(p[1],p)) return Status::invalidShader;
            break;
        case 32: // OpTypePointer
            if (n != 4 || !valid(p[3]) || !define(p[1],p)) return Status::invalidShader;
            break;
        case 43: case 44: // literals used by the optional WorkgroupSize built-in
            if (n < 4 || !define(p[2],p)) return Status::invalidShader;
            break;
        case 59: { // OpVariable
            if (n < 4 || !valid(p[1]) || !define(p[2],p)) return Status::invalidShader;
            if (p[3] == 1 || p[3] == 4 || p[3] == 6 || p[3] == 7) break;
            if (body || p[3] != 12 || n != 4) return Status::unsupported;
            const auto& id = ids[p[2]];
            if (!id.hasBinding || !id.hasSet || id.set) return Status::unsupported;
            const auto* type = ids[p[1]].definition;
            if (!type || type[0] != ((4u<<16)|32u) || type[2] != 12) return Status::invalidShader;
            const auto& structure = ids[type[3]];
            if (!structure.block || !structure.definition || (structure.definition[0] & 65535u) != 30)
                return Status::unsupported;
            std::size_t j = 0;
            while (j < count && data[j].binding != id.binding) ++j;
            if (j == count || (bound & (Size{1} << j))) return Status::invalidArgument;
            bound |= Size{1} << j;
            break;
        }
        case 54: // OpFunction
            if (n != 5 || inFunction || !define(p[2],p)) return Status::invalidShader;
            body = inFunction = true;
            label = false;
            if (p[2] == entry) main = true;
            break;
        case 248: // OpLabel
            if (!inFunction || n != 2 || !define(p[1],p)) return Status::invalidShader;
            label = true;
            break;
        case 56: // OpFunctionEnd
            if (!inFunction || !label || n != 1) return Status::invalidShader;
            inFunction = false;
            break;
        default: break;
        }
    }
    if (!main || !memory || !shader || !local[0] || inFunction) return Status::invalidShader;
    if (bound != (Size{1} << count)-1) return Status::invalidArgument;
    if (workgroup) {
        const Word* xyz = ids[workgroup].definition;
        if (!xyz || xyz[0] != ((6u<<16)|44u)) return Status::unsupported;
        for (unsigned i = 0; i < 3; ++i) {
            if (!valid(xyz[i+3])) return Status::invalidShader;
            const Word* v = ids[xyz[i+3]].definition;
            if (!v || v[0] != ((4u<<16)|43u) || v[3] != local[i]) return Status::unsupported;
        }
    }
    Word limit = limits.maxComputeWorkGroupInvocations;
    for (auto n : local) {
        if (n > limit) return Status::unsupported;
        limit /= n;
    }
    return Status::ok;
}

// All descriptor backing remains stable until the signaled counter is
// observed. Graph 1 performs a direct dispatch. Its explicit dependent
// transfer graph makes shader writes visible to host and device readers.
struct Flight {
    MlnComputeGroupCount groups{};
    MlnComputeCommand command{};
    MlnComputeCommandDescriptor item{};
    MlnResourceProgramConstants constants{};
    MlnResourceBindingSets bindings{};
    MlnComputeObjectGroupDescriptor work{};
    MlnMemoryBarrier barrier{};
    MlnBarrierObjectGroupDescriptor visibility{};
    MlnObjectGroup objects[2]{};
    MlnComputeDataGraphDescriptor gpu{};
    MlnTransferDataGraphDescriptor publish{};
    MlnDataGraph graphs[2]{};
    MlnPassNodeDependencyDescriptor edge{};
    MlnPassNodeDescriptor nodes[2]{};
    MlnSchedulingGraphDescriptor plan{};
    MlnSchedulingGraph schedule{};
    MlnDataGraphSubmitDescriptor passes[2]{};
    MlnSchedulingGraphSubmitDescriptor submission{};
    MlnTimelineSubmitDescriptor signal{};
    MlnSubmitDescriptor submit{};
};

} // namespace compute_detail

// The caller never owns or mutates individual native objects in the session.
struct Compute {
    using Status = ComputeStatus;
    using U = std::uint32_t;
    using Ticket = std::uint64_t;

    ComputeConfig config;
    compute_detail::Api api;
    std::unique_ptr<U[]> source;
    U maximum[3]{};
    MlnBindingSlot slots[compute_detail::maxSlots]{};
    MlnBindingSlotFlags flags[compute_detail::maxSlots]{};
    MlnBindingBufferDescriptor buffers[compute_detail::maxSlots]{};
    MlnWriteBindingSet writes[compute_detail::maxSlots]{};
    MlnBindingLayoutDescriptor layoutInfo{};
    MlnBindingLayout layout{};
    MlnProgramInterfaceDescriptor interfaceInfo{};
    MlnProgramInterface interfaceHandle{};
    MlnShaderDescriptor shader{};
    MlnComputeProgramState state{};
    MlnProgram program{};
    MlnBindingSet set{};
    MlnTimelineDescriptor timelineInfo{};
    MlnTimeline timeline{};
    compute_detail::Flight flight{};
    Ticket latest{};
    bool pending{}, lost{};

    explicit Compute(const ComputeConfig& c) : config(c) {}
    Compute(const Compute&) = delete;
    Compute& operator=(const Compute&) = delete;

    void releaseFlight() {
        const auto device = config.device;
        if (flight.schedule) api.DestroySchedulingGraph(device,flight.schedule);
        for (auto graph : flight.graphs) if (graph) api.DestroyDataGraph(device,graph);
        for (auto group : flight.objects) if (group) api.DestroyObjectGroup(device,group);
        flight = {};
        pending = false;
    }

    ~Compute() {
        releaseFlight();
        const auto device = config.device;
        if (timeline) api.DestroyTimeline(device,timeline);
        if (set) api.DestroyBindingSet(device,set);
        if (program) api.DestroyProgram(device,program);
        if (interfaceHandle) api.DestroyProgramInterface(device,interfaceHandle);
        if (layout) api.DestroyBindingLayout(device,layout);
    }

    Status init(const U* words, std::size_t length, const StorageBinding* data, U count) {
        const auto device = config.device;
        if (!api.load(config)) return Status::missingApi;
        MlnGpuProperties properties{};
        auto status = compute_detail::translate(api.GetGpuProperties(device,&properties));
        if (status != Status::ok) return status;
        const auto& limits = properties.limits;
        for (unsigned i = 0; i < 3; ++i) {
            maximum[i] = limits.maxComputeWorkGroupCount[i];
            if (!maximum[i]) return Status::unsupported;
        }
        status = compute_detail::checkBuffers(data,count,limits);
        if (status != Status::ok) return status;
        status = compute_detail::checkShader(words,length,data,count,limits);
        if (status != Status::ok) return status;

        source.reset(new(std::nothrow) U[length]);
        if (!source) return Status::outOfMemory;
        shader.sourceSize = length*sizeof(U);
        std::memcpy(source.get(),words,shader.sourceSize);
        shader.source = source.get();
        for (U i = 0; i < count; ++i) {
            slots[i] = {data[i].binding,MLN_BINDING_TYPE_STORAGE_BUFFER,1,
                        MLN_SHADER_STAGE_COMPUTE_BIT,nullptr};
            buffers[i] = {data[i].buffer,data[i].offset,data[i].bytes};
        }
        layoutInfo.bindingCount = count;
        layoutInfo.bindings = slots;
        layoutInfo.bindingFlags = flags;
        layout = api.CreateBindingLayout(device,&layoutInfo);
        if (!layout) return Status::driverError;
        interfaceInfo.bindingLayoutCount = 1;
        interfaceInfo.bindingLayouts = &layout;
        interfaceHandle = api.CreateProgramInterface(device,&interfaceInfo);
        if (!interfaceHandle) return Status::driverError;
        state.stage.stage = MLN_SHADER_STAGE_COMPUTE_BIT;
        state.stage.name = "main";
        state.stage.shaderDescriptor = &shader;
        state.programInterface = interfaceHandle;
        program = api.CreateComputeProgram(device,MlnProgramCache{},&state);
        if (!program) return Status::driverError;
        set = api.CreateBindingSet(device,layout,0);
        if (!set) return Status::driverError;
        for (U i = 0; i < count; ++i) {
            auto& write = writes[i];
            write.dstSet = set;
            write.dstBinding = slots[i].slot;
            write.bindingType = slots[i].type;
            write.bindingCount = 1;
            write.bufferDescriptor = &buffers[i];
        }
        api.UpdateBindingSets(device,count,writes,0,nullptr);
        timelineInfo.type = MLN_TIMELINE_TYPE_COUNTER;
        timeline = api.CreateTimeline(device,&timelineInfo);
        return timeline ? Status::ok : Status::driverError;
    }

    Status issue(WorkgroupCount groups) {
        const auto device = config.device;
        auto& f = flight;
        f.groups = {groups.x,groups.y,groups.z};
        f.command.type = MLN_COMPUTE_COMMAND_TYPE_GROUP_COUNT;
        f.command.data.groupCount = &f.groups;
        f.bindings.bindingSetCount = 1;
        f.bindings.bindingSets = &set;
        f.item.command = &f.command;
        f.item.bindingSet = &f.bindings;
        f.item.programConstant = &f.constants;
        f.work.program = program;
        f.work.bindingSet = &f.bindings;
        f.work.programConstant = &f.constants;
        f.work.commandCount = 1;
        f.work.commands = &f.item;
        f.objects[0] = api.CreateComputeObjectGroup(device,&f.work);
        if (!f.objects[0]) return Status::driverError;
        f.barrier.srcStageMask = MLN_PROGRAM_STAGE_COMPUTE_SHADER_BIT;
        f.barrier.srcAccessMask = MLN_ACCESS_SHADER_WRITE_BIT;
        f.barrier.dstStageMask = MLN_PROGRAM_STAGE_HOST_BIT | MLN_PROGRAM_STAGE_ALL_COMMANDS_BIT;
        f.barrier.dstAccessMask = MLN_ACCESS_MEMORY_READ_BIT | MLN_ACCESS_MEMORY_WRITE_BIT;
        f.visibility.memoryBarrierCount = 1;
        f.visibility.memoryBarriers = &f.barrier;
        f.objects[1] = api.CreateBarrierObjectGroup(device,&f.visibility);
        if (!f.objects[1]) return Status::driverError;
        f.gpu.objectGroupCount = 1;
        f.gpu.objectGroups = f.objects;
        f.graphs[0] = api.CreateComputeDataGraph(device,&f.gpu);
        if (!f.graphs[0]) return Status::driverError;
        f.publish.objectGroupCount = 1;
        f.publish.objectGroups = f.objects+1;
        f.graphs[1] = api.CreateTransferDataGraph(device,&f.publish);
        if (!f.graphs[1]) return Status::driverError;
        for (U i = 0; i < 2; ++i) {
            f.nodes[i].passId = f.passes[i].passId = i+1;
            f.passes[i].dataGraph = f.graphs[i];
        }
        f.edge.passId = f.nodes[0].passId;
        f.edge.srcStage = f.edge.dstStage = MLN_PROGRAM_STAGE_ALL_COMMANDS_BIT;
        f.nodes[1].depCount = 1;
        f.nodes[1].depPasses = &f.edge;
        f.plan.passNodeCount = 2;
        f.plan.passNodes = f.nodes;
        f.schedule = api.CreateSchedulingGraph(device,&f.plan);
        if (!f.schedule) return Status::driverError;
        f.submission.schedulingGraph = f.schedule;
        f.submission.dataGraphCount = 2;
        f.submission.dataGraphs = f.passes;
        f.signal.timeline = timeline;
        f.signal.value = latest+1;
        f.submit.schedulingGraphCount = 1;
        f.submit.schedulingGraphs = &f.submission;
        f.submit.signalTimelineCount = 1;
        f.submit.signalTimelines = &f.signal;
        return compute_detail::translate(api.QueueSubmit(config.queue,&f.submit));
    }
};

ComputeStatus openCompute(Compute*& out, const ComputeConfig& config,
                          const std::uint32_t* words, std::size_t wordCount,
                          const StorageBinding* bindings, std::size_t count) noexcept {
    if (out || !config.device || !config.queue || !config.getDeviceProcAddr ||
        !words || !wordCount || !bindings || !count) return ComputeStatus::invalidArgument;
    if (count > compute_detail::maxSlots || wordCount > compute_detail::maxWords)
        return ComputeStatus::unsupported;
    std::unique_ptr<Compute> session(new(std::nothrow) Compute(config));
    if (!session) return ComputeStatus::outOfMemory;
    const auto status = session->init(words,wordCount,bindings,static_cast<std::uint32_t>(count));
    if (status == ComputeStatus::ok) out = session.release();
    return status;
}

ComputeStatus dispatchCompute(Compute* c, WorkgroupCount groups, std::uint64_t& ticket) noexcept {
    if (!c) return ComputeStatus::invalidArgument;
    if (c->lost) return ComputeStatus::deviceLost;
    if (c->pending) return ComputeStatus::busy;
    if (!groups.x || !groups.y || !groups.z) return ComputeStatus::invalidArgument;
    if (groups.x > c->maximum[0] || groups.y > c->maximum[1] || groups.z > c->maximum[2] ||
        c->latest == std::numeric_limits<std::uint64_t>::max()) return ComputeStatus::unsupported;
    const auto status = c->issue(groups);
    if (status != ComputeStatus::ok) {
        c->lost = status == ComputeStatus::deviceLost;
        c->releaseFlight();
        return status;
    }
    c->pending = true;
    ticket = ++c->latest;
    return ComputeStatus::ok;
}

std::uint64_t pendingCompute(const Compute* c) noexcept {
    return c && c->pending ? c->latest : 0;
}

ComputeStatus waitCompute(Compute* c, std::uint64_t ticket, std::uint64_t timeoutNs) noexcept {
    if (!c || !ticket || ticket != c->latest) return ComputeStatus::invalidArgument;
    if (c->lost) return ComputeStatus::deviceLost;
    if (!c->pending) return ComputeStatus::ok;
    const auto device = c->config.device;
    auto status = ComputeStatus::ok;
    if (timeoutNs) {
        MlnTimelineWaitDescriptor wait{};
        wait.timelineCount = 1;
        wait.timelines = &c->timeline;
        wait.values = &ticket;
        status = compute_detail::translate(c->api.WaitForTimelines(device,&wait,timeoutNs));
    }
    if (status == ComputeStatus::ok) {
        std::uint64_t value = 0;
        status = compute_detail::translate(c->api.GetTimelineValue(device,c->timeline,&value));
        if (status == ComputeStatus::ok && value < ticket) return ComputeStatus::timeout;
    }
    if (status == ComputeStatus::ok || status == ComputeStatus::deviceLost) {
        c->lost = status == ComputeStatus::deviceLost;
        c->releaseFlight();
    }
    return status;
}

ComputeStatus closeCompute(Compute*& c) noexcept {
    if (c && c->pending) return ComputeStatus::busy;
    delete c;
    c = nullptr;
    return ComputeStatus::ok;
}
} // namespace nvn2maleoon
