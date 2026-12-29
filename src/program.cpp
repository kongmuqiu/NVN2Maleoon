// SPDX-License-Identifier: MIT
#include <nvn2maleoon/program.hpp>
#include <list>
#include <vector>

namespace nvn2maleoon::api {

struct ProgramSource {
    std::vector<uint32_t> vertex, fragment;
    NxMlnProgramDesc description() const noexcept {
        return {vertex.data(), vertex.size()*sizeof(uint32_t),
                fragment.data(), fragment.size()*sizeof(uint32_t)};
    }
};

struct ProgramHostState {
    struct Slot {
        std::weak_ptr<const ProgramState> owner;
        Handle active{}, candidate{};
    };
    const Device device;
    const ProgramOperations ops;
    std::list<Slot> slots;
    bool invoking{};
    ProgramHostState(Device d, ProgramOperations table) : device(std::move(d)), ops(table) {}
};

struct ProgramState {
    const ProgramHost host;
    const std::list<ProgramHostState::Slot>::iterator slot;
    mutable std::string label;
    mutable bool closed{};
    ProgramState(ProgramHost h, std::list<ProgramHostState::Slot>::iterator it)
        : host(std::move(h)), slot(it) {}
};

namespace {
constexpr size_t wordSize = sizeof(uint32_t);
constexpr size_t maxStageBytes = 16u*1024u*1024u;

// Interface guard for trusted, externally validated SPIR-V. This checks
// instruction boundaries, the execution model and the main function. The
// host still validates types, resource layouts and cross-stage interfaces.
Status stage(const uint32_t* words, size_t bytes, bool fragment) {
    if (!words || bytes < 5*wordSize || bytes%wordSize ||
        reinterpret_cast<uintptr_t>(words)%alignof(uint32_t)) return NX_MLN_BAD_ARGUMENT;
    if (bytes > maxStageBytes) return NX_MLN_UNSUPPORTED;
    const auto count = bytes/wordSize;
    if (words[0] != 0x07230203 || !words[3] || words[4]) return NX_MLN_BAD_ARGUMENT;
    if (words[1] < 0x10000 || words[1] > 0x10500 || (words[1]&255)) return NX_MLN_UNSUPPORTED;
    const auto valid = [bound=words[3]](uint32_t id) { return id && id < bound; };
    bool shader = false, memory = false, origin = false, found = false;
    bool block = false, terminated = false;
    uint32_t entry = 0, voidId = 0, signature = 0, function = 0;
    for (size_t pos = 5; pos < count;) {
        const uint32_t* p = words+pos;
        const auto n = p[0]>>16;
        const auto op = p[0]&65535u;
        if (!n || n > count-pos) return NX_MLN_BAD_ARGUMENT;
        pos += n;
        switch (op) {
        case 17: // OpCapability Shader
            if (n != 2) return NX_MLN_BAD_ARGUMENT;
            if (p[1] != 1) return NX_MLN_UNSUPPORTED;
            shader = true;
            break;
        case 14: // OpMemoryModel Logical GLSL450
            if (!shader || memory || n != 3) return NX_MLN_BAD_ARGUMENT;
            if (p[1] || p[2] != 1) return NX_MLN_UNSUPPORTED;
            memory = true;
            break;
        case 15: // OpEntryPoint Vertex / Fragment, "main"
            if (!memory || n < 5 || !valid(p[2])) return NX_MLN_BAD_ARGUMENT;
            if (entry || p[1] != (fragment ? 4u : 0u) || p[3] != 0x6e69616d || p[4])
                return NX_MLN_UNSUPPORTED;
            entry = p[2];
            for (uint32_t i = 5; i < n; ++i) if (!valid(p[i])) return NX_MLN_BAD_ARGUMENT;
            break;
        case 16: // OpExecutionMode OriginUpperLeft
            if (n < 3 || !entry || p[1] != entry) return NX_MLN_BAD_ARGUMENT;
            if (!fragment || p[2] != 7) return NX_MLN_UNSUPPORTED;
            if (n != 3 || origin) return NX_MLN_BAD_ARGUMENT;
            origin = true;
            break;
        case 10: case 331: // OpExtension, OpExecutionModeId
            return NX_MLN_UNSUPPORTED;
        case 19: // OpTypeVoid
            if (n != 2 || !valid(p[1]) || voidId) return NX_MLN_BAD_ARGUMENT;
            voidId = p[1];
            break;
        case 33: // OpTypeFunction
            if (n < 3 || !valid(p[1]) || !valid(p[2])) return NX_MLN_BAD_ARGUMENT;
            if (n == 3 && p[2] == voidId) signature = p[1];
            break;
        case 54: // OpFunction
            if (n != 5 || function || !entry || !valid(p[1]) || !valid(p[2]) || !valid(p[4]))
                return NX_MLN_BAD_ARGUMENT;
            function = p[2];
            block = terminated = false;
            if (function == entry) {
                if (found || p[1] != voidId || p[4] != signature) return NX_MLN_BAD_ARGUMENT;
                found = true;
            }
            break;
        case 55: // OpFunctionParameter
            if (!function || function == entry || block || n != 3) return NX_MLN_BAD_ARGUMENT;
            break;
        case 248: // OpLabel
            if (!function || n != 2 || !valid(p[1]) || (block && !terminated))
                return NX_MLN_BAD_ARGUMENT;
            block = true;
            terminated = false;
            break;
        case 249: case 250: case 251: // branch, conditional branch, switch
        case 252: case 253: case 254: case 255: // kill, return, return value, unreachable
            if (!function || !block || terminated ||
                (op == 249 && n != 2) || (op == 250 && n != 4 && n != 6) ||
                (op == 251 && n < 3) || (op == 252 && (!fragment || n != 1)) ||
                (op == 253 && n != 1) || (op == 254 && (n != 2 || function == entry)) ||
                (op == 255 && n != 1)) return NX_MLN_BAD_ARGUMENT;
            terminated = true;
            break;
        case 56: // OpFunctionEnd
            if (n != 1 || !function || !block || !terminated) return NX_MLN_BAD_ARGUMENT;
            function = 0;
            break;
        default:
            break;
        }
    }
    return found && !function && origin == fragment ? NX_MLN_OK : NX_MLN_BAD_ARGUMENT;
}

Status validate(const NxMlnProgramDesc& code) {
    const auto rc = stage(code.vertex,code.vertexBytes,false);
    return rc == NX_MLN_OK ? stage(code.fragment,code.fragmentBytes,true) : rc;
}

struct CallbackScope {
    ProgramHost keep;
    explicit CallbackScope(ProgramHost host) : keep(std::move(host)) { keep->invoking = true; }
    ~CallbackScope() { keep->invoking = false; }
};

Status retire(ProgramHostState& host, Handle& id) {
    if (!id) return NX_MLN_OK;
    const auto rc = host.ops.release(host.ops.user,id);
    if (rc == NX_MLN_OK) id = 0;
    return rc;
}

// The slot has room for the active resource and one rollback candidate.
// No allocation is needed after the host returns an ID. If both releasing
// the old ID and rolling back the new ID fail, both remain reachable.
Status install(Program pin, const NxMlnProgramDesc& code) {
    CallbackScope guard(pin->host);
    auto& host = *pin->host;
    auto& slot = *pin->slot;
    auto rc = retire(host,slot.candidate);
    if (rc != NX_MLN_OK) return rc;
    rc = host.ops.create(host.ops.user,code,slot.candidate);
    if (!slot.candidate) return rc == NX_MLN_OK ? NX_MLN_DRIVER_ERROR : rc;
    for (const auto& other : host.slots) {
        if (slot.candidate == other.active || (&other != &slot && slot.candidate == other.candidate)) {
            // A duplicated ID cannot be released as a separate object.
            slot.candidate = 0;
            return NX_MLN_DRIVER_ERROR;
        }
    }
    if (rc == NX_MLN_OK) rc = retire(host,slot.active);
    if (rc != NX_MLN_OK) {
        (void)retire(host,slot.candidate);
        return rc;
    }
    slot.active = std::exchange(slot.candidate,0);
    return NX_MLN_OK;
}
} // namespace

Status openProgramHost(ProgramHost& out, const Device& device, ProgramOperations ops) {
    if (!device || !ops.create || !ops.release) return NX_MLN_BAD_ARGUMENT;
    return detail::create(out,device,ops);
}

Status collectPrograms(const ProgramHost& store) {
    if (!store) return NX_MLN_BAD_STATE;
    if (store->invoking) return NX_MLN_BUSY;
    CallbackScope guard(store);
    auto& host = *guard.keep;
    for (auto it = host.slots.begin(); it != host.slots.end();) {
        auto rc = retire(host,it->candidate);
        if (rc != NX_MLN_OK) return rc;
        if (!it->owner.expired()) { ++it; continue; }
        rc = retire(host,it->active);
        if (rc != NX_MLN_OK) return rc;
        it = host.slots.erase(it);
    }
    return NX_MLN_OK;
}

Status closeProgramHost(ProgramHost& host) {
    const auto rc = collectPrograms(host);
    return rc == NX_MLN_OK ? detail::release(host) : rc;
}

Status nvnProgramBuilderSetDefaults(ProgramBuilder& b) {
    b = {};
    return NX_MLN_OK;
}
Status nvnProgramBuilderSetDevice(ProgramBuilder& b, const Device& device) {
    if (!device) return NX_MLN_BAD_ARGUMENT;
    b.device = device;
    return NX_MLN_OK;
}
Status nvnProgramBuilderGetDevice(const ProgramBuilder& b, Device& out) {
    auto device = b.device.lock();
    if (!device) return NX_MLN_BAD_STATE;
    out = std::move(device);
    return NX_MLN_OK;
}
Status nvnProgramBuilderSetShaders(ProgramBuilder& b, const NxMlnProgramDesc& code) {
    const auto rc = validate(code);
    if (rc != NX_MLN_OK) return rc;
    try {
        auto pair = std::make_shared<ProgramSource>();
        pair->vertex.assign(code.vertex,code.vertex+code.vertexBytes/wordSize);
        pair->fragment.assign(code.fragment,code.fragment+code.fragmentBytes/wordSize);
        b.source = std::move(pair);
    } catch (const std::bad_alloc&) { return NX_MLN_NO_MEMORY; }
    return NX_MLN_OK;
}
Status nvnProgramBuilderGetShaderCount(const ProgramBuilder& b, uint32_t& out) {
    out = b.source ? 2u : 0u;
    return NX_MLN_OK;
}
Status nvnProgramBuilderGetShaders(const ProgramBuilder& b, NxMlnProgramDesc& out) {
    if (!b.source) return NX_MLN_BAD_STATE;
    out = b.source->description();
    return NX_MLN_OK;
}

Status nvnProgramInitialize(Program& out, const ProgramHost& host) {
    if (out || !host) return NX_MLN_BAD_STATE;
    if (host->invoking) return NX_MLN_BUSY;
    try {
        auto it = host->slots.emplace(host->slots.end());
        const auto rc = detail::create(out,host,it);
        if (rc == NX_MLN_OK) it->owner = out;
        else host->slots.erase(it);
        return rc;
    } catch (const std::bad_alloc&) { return NX_MLN_NO_MEMORY; }
}

Status nvnProgramInitializeFromBuilder(Program& out, const ProgramBuilder& b, const ProgramHost& host) {
    if (out || !host || !b.source || b.device.lock() != host->device) return NX_MLN_BAD_STATE;
    auto source = b.source;
    Program p;
    auto rc = nvnProgramInitialize(p,host);
    if (rc != NX_MLN_OK) return rc;
    rc = install(p,source->description());
    if (rc == NX_MLN_OK) out = std::move(p);
    else if (!p->slot->candidate) p->host->slots.erase(p->slot);
    // An unreturned program with an unreleased candidate is recovered by
    // collectPrograms or closeProgramHost, even if no handle reached out.
    return rc;
}

Status nvnProgramSetShaders(const Program& program, const NxMlnProgramDesc& code) {
    if (!program || program->closed) return NX_MLN_BAD_STATE;
    if (program.use_count() != 1 || program->host->invoking) return NX_MLN_BUSY;
    const auto rc = validate(code);
    return rc == NX_MLN_OK ? install(program,code) : rc;
}

Status nvnProgramSetDebugLabel(const Program& p, std::string_view label) {
    if (!p || p->closed) return NX_MLN_BAD_STATE;
    if (p->host->invoking) return NX_MLN_BUSY;
    return detail::label(p,label);
}

Status nvnProgramFinalize(Program& program) {
    if (!program || program->closed) return NX_MLN_BAD_STATE;
    if (program.use_count() != 1 || program->host->invoking) return NX_MLN_BUSY;
    const auto pin = program;
    CallbackScope guard(pin->host);
    auto& host = *pin->host;
    auto rc = retire(host,pin->slot->candidate);
    if (rc == NX_MLN_OK) rc = retire(host,pin->slot->active);
    if (rc != NX_MLN_OK) return rc;
    pin->closed = true;
    host.slots.erase(pin->slot);
    program.reset();
    return NX_MLN_OK;
}

Status inspectProgram(const Program& p, ProgramSummary& out) {
    if (!p || p->closed) return NX_MLN_BAD_STATE;
    if (p->host->invoking) return NX_MLN_BUSY;
    out = {p->slot->active != 0,p->slot->candidate != 0,p->label};
    return NX_MLN_OK;
}

Handle ProgramBinding::handle() const noexcept {
    return owner_ && !owner_->closed ? owner_->slot->active : 0;
}

Status retainProgram(const Program& p, const Device& device, ProgramBinding& out) {
    if (!p || p->closed || out.owner_ || p->host->device != device) return NX_MLN_BAD_STATE;
    if (p->host->invoking) return NX_MLN_BUSY;
    if (!p->slot->active) return NX_MLN_BAD_STATE;
    out.owner_ = p;
    return NX_MLN_OK;
}
} // namespace nvn2maleoon::api
