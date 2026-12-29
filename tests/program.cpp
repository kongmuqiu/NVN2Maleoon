// SPDX-License-Identifier: MIT
#include <nvn2maleoon/program.hpp>
#include "api_check.hpp"
#include "shaders/bindings_spv.h"
#include <array>
#include <cstring>
#include <iterator>
#include <vector>

namespace {
using namespace nvn2maleoon;
using namespace nvn2maleoon::api;
constexpr NxMlnProgramDesc firstPair{bindings_vert,sizeof(bindings_vert),bindings_frag,sizeof(bindings_frag)};
constexpr NxMlnProgramDesc secondPair{sampled_vert,sizeof(sampled_vert),sampled_frag,sizeof(sampled_frag)};

bool same(const NxMlnProgramDesc& a, const NxMlnProgramDesc& b) {
    return a.vertexBytes == b.vertexBytes && a.fragmentBytes == b.fragmentBytes &&
           !std::memcmp(a.vertex,b.vertex,a.vertexBytes) && !std::memcmp(a.fragment,b.fragment,a.fragmentBytes);
}

// The model supplies IDs and checks the actual command buffer's selected
// program. A successful commit retains the ID until the host joins it.
struct Model final : Backend {
    std::array<bool,64> live{};
    std::array<unsigned,64> releases{};
    Handle next{1}, duplicate{}, recorded{}, pending{};
    unsigned creates{}, releaseCalls{}, rejectReleases{}, draws{}, submits{}, waits{};
    Status createResult{NX_MLN_OK}, releaseResult{NX_MLN_BUSY};
    bool partial{}, zero{}, open{}, signaled{};
    Program* reenter{};
    Program copiedDuringRelease;
    bool copyOnRelease{};

    static Status create(void* user, const NxMlnProgramDesc& code, Handle& id) noexcept {
        auto& m = *static_cast<Model*>(user);
        CHECK(!id && (same(code,firstPair) || same(code,secondPair)));
        ++m.creates;
        if (m.pending || m.open) return NX_MLN_BUSY;
        if (m.createResult != NX_MLN_OK && !m.partial) return m.createResult;
        if (m.zero) return NX_MLN_OK;
        if (m.duplicate) { id = m.duplicate; return NX_MLN_OK; }
        CHECK(m.next < m.live.size() && !m.live[m.next]);
        id = m.next++;
        m.live[id] = true;
        return m.createResult;
    }
    static Status release(void* user, Handle id) noexcept {
        auto& m = *static_cast<Model*>(user);
        CHECK(id && id < m.live.size() && m.live[id] && !m.releases[id]);
        ++m.releaseCalls;
        if (m.reenter) {
            ProgramSummary summary;
            CHECK(nvnProgramFinalize(*m.reenter) == NX_MLN_BUSY);
            CHECK(nvnProgramSetShaders(*m.reenter,secondPair) == NX_MLN_BUSY);
            CHECK(inspectProgram(*m.reenter,summary) == NX_MLN_BUSY);
            if (m.copyOnRelease) m.copiedDuringRelease = *m.reenter;
        }
        if (m.pending || m.open) return NX_MLN_BUSY;
        if (m.rejectReleases) { --m.rejectReleases; return m.releaseResult; }
        ++m.releases[id];
        m.live[id] = false;
        return NX_MLN_OK;
    }
    ProgramOperations operations() { return {this,create,release}; }
    Status begin(const NxMlnTargetPass& p) override {
        CHECK(p.color == 5 && p.width == 16 && p.height == 8 && !open && !pending);
        recorded = 0;
        open = true;
        return NX_MLN_OK;
    }
    Status draw(const NxMlnDraw& d, const NxMlnRasterState&, const NxMlnSeedBatch&) override {
        CHECK(open && d.program && d.program < live.size() && live[d.program]);
        CHECK(d.vertexBuffer == 87 && d.count == 3 && d.instanceCount == 1);
        recorded = d.program;
        ++draws;
        return NX_MLN_OK;
    }
    Status barrier() override { return NX_MLN_BAD_STATE; }
    Status commit(uint64_t& ticket) override {
        CHECK(open && recorded && !pending);
        open = false;
        pending = recorded;
        ticket = ++submits;
        return NX_MLN_OK;
    }
    void cancel() noexcept override { open = false; recorded = 0; }
    Status wait(uint64_t ticket, uint64_t) override {
        CHECK(pending && live[pending] && ticket == submits);
        ++waits;
        if (!signaled) return NX_MLN_TIMEOUT;
        pending = 0;
        return NX_MLN_OK;
    }
};

struct Fixture {
    Model model;
    Device device;
    ProgramHost host;
    Fixture() {
        CHECK(nvnDeviceInitialize(device,{},model) == NX_MLN_OK);
        CHECK(openProgramHost(host,device,{}) == NX_MLN_BAD_ARGUMENT && !host);
        CHECK(openProgramHost(host,device,model.operations()) == NX_MLN_OK && host);
        CHECK(openProgramHost(host,device,model.operations()) == NX_MLN_BAD_STATE);
    }
    ~Fixture() {
        if (host) CHECK(closeProgramHost(host) == NX_MLN_OK && !host);
        if (device) CHECK(nvnDeviceFinalize(device) == NX_MLN_OK && !device);
        for (Handle id = 1; id < model.next; ++id)
            CHECK(!model.live[id] && model.releases[id] == 1);
    }
    Handle id(const Program& p) {
        ProgramBinding use;
        CHECK(retainProgram(p,device,use) == NX_MLN_OK && use.handle());
        return use.handle();
    }
};

void builderAndSubmit() {
    Fixture f;
    auto& m = f.model;
    ProgramBuilder b;
    Device d;
    Program p;
    uint32_t count = 45;
    NxMlnProgramDesc got{};
    OK(nvnProgramBuilderSetDefaults(b));
    OK(nvnProgramBuilderGetShaderCount(b,count));
    CHECK(!count);
    CHECK(nvnProgramBuilderGetDevice(b,d) == NX_MLN_BAD_STATE && !d);
    CHECK(nvnProgramBuilderGetShaders(b,got) == NX_MLN_BAD_STATE && !got.vertex);
    CHECK(nvnProgramBuilderSetDevice(b,{}) == NX_MLN_BAD_ARGUMENT);
    OK(nvnProgramBuilderSetDevice(b,f.device));
    OK(nvnProgramBuilderGetDevice(b,d));
    CHECK(d == f.device);
    CHECK(nvnProgramInitializeFromBuilder(p,b,f.host) == NX_MLN_BAD_STATE && !p);
    std::vector<uint32_t> vertex(std::begin(bindings_vert),std::end(bindings_vert));
    std::vector<uint32_t> fragment(std::begin(bindings_frag),std::end(bindings_frag));
    OK(nvnProgramBuilderSetShaders(b,{vertex.data(),sizeof(bindings_vert),
                                      fragment.data(),sizeof(bindings_frag)}));
    vertex[0] = fragment[0] = 0;
    OK(nvnProgramBuilderGetShaderCount(b,count));
    CHECK(count == 2);
    OK(nvnProgramBuilderGetShaders(b,got));
    CHECK(same(got,firstPair) && got.vertex != vertex.data() && got.fragment != fragment.data());
    auto saved = b;
    OK(nvnProgramBuilderSetDefaults(b));
    CHECK(!b.source && b.device.expired());
    Device other;
    CHECK(nvnDeviceInitialize(other,{},m) == NX_MLN_OK);
    OK(nvnProgramBuilderSetDevice(saved,other));
    CHECK(nvnProgramInitializeFromBuilder(p,saved,f.host) == NX_MLN_BAD_STATE && !p && !m.creates);
    OK(nvnProgramBuilderSetDevice(saved,f.device));
    OK(nvnProgramInitializeFromBuilder(p,saved,f.host));
    CHECK(p && m.live[1] && m.creates == 1);
    CHECK(nvnProgramInitializeFromBuilder(p,saved,f.host) == NX_MLN_BAD_STATE);
    OK(nvnProgramBuilderSetDefaults(saved));
    OK(nvnProgramSetDebugLabel(p,"first synthetic pass"));
    ProgramSummary summary;
    CHECK(inspectProgram(p,summary) == NX_MLN_OK && summary.ready && !summary.cleanupPending &&
          summary.label == "first synthetic pass");
    ProgramBinding pin;
    CHECK(retainProgram(p,other,pin) == NX_MLN_BAD_STATE && !pin.handle());
    CHECK(retainProgram(p,d,pin) == NX_MLN_OK && pin.handle() == 1);
    CHECK(retainProgram(p,d,pin) == NX_MLN_BAD_STATE && pin.handle() == 1);
    CHECK(nvnProgramSetShaders(p,secondPair) == NX_MLN_BUSY && m.creates == 1);
    CHECK(nvnProgramFinalize(p) == NX_MLN_BUSY && p && !m.releaseCalls);
    CHECK(closeProgramHost(f.host) == NX_MLN_BUSY && f.host);
    CommandBuffer commands;
    NxMlnTargetPass target{};
    target.color = 5; target.width = 16; target.height = 8; target.flags = NX_MLN_TARGET_CLEAR;
    CHECK(commands.beginRecording(target) == NX_MLN_OK);
    CHECK(commands.bindProgram(pin.handle()) == NX_MLN_OK);
    CHECK(commands.bindVertexBuffer(87) == NX_MLN_OK);
    CHECK(commands.drawArrays(0,3) == NX_MLN_OK);
    CHECK(commands.endRecording() == NX_MLN_OK);
    uint64_t ticket{};
    CHECK(commands.submit(d->backend,ticket) == NX_MLN_OK && ticket == 1);
    commands.reset();
    CHECK(m.draws == 1 && m.pending == pin.handle());
    CHECK(d->backend.wait(ticket,0) == NX_MLN_TIMEOUT);
    CHECK(nvnProgramFinalize(p) == NX_MLN_BUSY && !m.releaseCalls);
    CHECK(nvnProgramSetShaders(p,secondPair) == NX_MLN_BUSY && m.creates == 1);
    m.signaled = true;
    CHECK(d->backend.wait(ticket,10) == NX_MLN_OK && m.waits == 2 && m.submits == 1);
    CHECK(nvnProgramFinalize(p) == NX_MLN_BUSY && !m.releaseCalls);
    pin = {};
    OK(nvnProgramSetShaders(p,secondPair));
    CHECK(m.releases[1] == 1 && f.id(p) == 2);
    OK(nvnProgramFinalize(p));
    CHECK(!p && m.releases[2] == 1);
    CHECK(nvnProgramFinalize(p) == NX_MLN_BAD_STATE);
    CHECK(nvnDeviceFinalize(other) == NX_MLN_OK);
}

void rollbackAndRetry() {
    Fixture f;
    auto& m = f.model;
    Program p;
    ProgramSummary state;
    ProgramBinding empty;
    OK(nvnProgramInitialize(p,f.host));
    CHECK(p && !m.creates && inspectProgram(p,state) == NX_MLN_OK && !state.ready);
    CHECK(nvnProgramInitialize(p,f.host) == NX_MLN_BAD_STATE);
    CHECK(retainProgram(p,f.device,empty) == NX_MLN_BAD_STATE && !empty.handle());
    OK(nvnProgramSetShaders(p,firstPair));
    CHECK(f.id(p) == 1);
    auto alias = p;
    CHECK(nvnProgramSetShaders(p,secondPair) == NX_MLN_BUSY && m.creates == 1);
    alias.reset();
    m.createResult = NX_MLN_NO_MEMORY;
    CHECK(nvnProgramSetShaders(p,secondPair) == NX_MLN_NO_MEMORY && f.id(p) == 1);
    CHECK(!m.releaseCalls && m.live[1]);
    m.createResult = NX_MLN_OK;
    m.zero = true;
    CHECK(nvnProgramSetShaders(p,secondPair) == NX_MLN_DRIVER_ERROR && f.id(p) == 1);
    m.zero = false;
    m.duplicate = 1;
    CHECK(nvnProgramSetShaders(p,secondPair) == NX_MLN_DRIVER_ERROR && !m.releaseCalls);
    Program other;
    OK(nvnProgramInitialize(other,f.host));
    CHECK(nvnProgramSetShaders(other,firstPair) == NX_MLN_DRIVER_ERROR && !m.releaseCalls);
    OK(nvnProgramFinalize(other));
    CHECK(m.live[1]);
    m.duplicate = 0;

    m.rejectReleases = 1;
    CHECK(nvnProgramSetShaders(p,secondPair) == NX_MLN_BUSY);
    CHECK(m.live[1] && !m.live[2] && m.releases[2] == 1 && f.id(p) == 1);
    CHECK(inspectProgram(p,state) == NX_MLN_OK && !state.cleanupPending && state.ready);
    m.releaseResult = NX_MLN_DRIVER_ERROR;
    m.rejectReleases = 2;
    CHECK(nvnProgramSetShaders(p,secondPair) == NX_MLN_DRIVER_ERROR);
    CHECK(inspectProgram(p,state) == NX_MLN_OK && state.cleanupPending && state.ready);
    CHECK(m.live[1] && m.live[3] && f.id(p) == 1);
    const auto before = m.creates;
    m.rejectReleases = 2;
    CHECK(nvnProgramSetShaders(p,secondPair) == NX_MLN_DRIVER_ERROR && m.creates == before);
    CHECK(nvnProgramFinalize(p) == NX_MLN_DRIVER_ERROR && f.id(p) == 1);
    CHECK(m.live[3] && m.live[1]);
    CHECK(collectPrograms(f.host) == NX_MLN_OK && !m.live[3] && m.live[1]);
    CHECK(inspectProgram(p,state) == NX_MLN_OK && !state.cleanupPending && state.ready);
    m.reenter = &p;
    OK(nvnProgramSetShaders(p,secondPair));
    CHECK(f.id(p) == 4 && !m.live[1] && m.releases[1] == 1);
    m.rejectReleases = 1;
    CHECK(nvnProgramFinalize(p) == NX_MLN_DRIVER_ERROR && p && f.id(p) == 4 && m.live[4]);
    m.copyOnRelease = true;
    OK(nvnProgramFinalize(p));
    CHECK(!p && m.releases[4] == 1);
    CHECK(inspectProgram(m.copiedDuringRelease,state) == NX_MLN_BAD_STATE);
    CHECK(retainProgram(m.copiedDuringRelease,f.device,empty) == NX_MLN_BAD_STATE);
    m.copiedDuringRelease.reset();
}

void orphaned() {
    Fixture f;
    auto& m = f.model;
    Program p;
    ProgramBuilder b;
    OK(nvnProgramBuilderSetDevice(b,f.device));
    OK(nvnProgramBuilderSetShaders(b,firstPair));
    m.partial = true;
    m.createResult = NX_MLN_DRIVER_ERROR;
    m.rejectReleases = 2;
    CHECK(nvnProgramInitializeFromBuilder(p,b,f.host) == NX_MLN_DRIVER_ERROR && !p && m.live[1]);
    CHECK(closeProgramHost(f.host) == NX_MLN_BUSY && f.host && m.live[1]);
    CHECK(collectPrograms(f.host) == NX_MLN_OK && !m.live[1]);
    m.partial = false;
    m.createResult = NX_MLN_OK;
    OK(nvnProgramInitializeFromBuilder(p,b,f.host));
    ProgramBinding pin;
    CHECK(retainProgram(p,f.device,pin) == NX_MLN_OK && pin.handle() == 2);
    p.reset();
    CHECK(collectPrograms(f.host) == NX_MLN_OK && m.live[2] && !m.releases[2]);
    CHECK(closeProgramHost(f.host) == NX_MLN_BUSY && f.host);
    pin = {};
    m.releaseResult = NX_MLN_BUSY;
    m.rejectReleases = 1;
    CHECK(collectPrograms(f.host) == NX_MLN_BUSY && m.live[2]);
    CHECK(closeProgramHost(f.host) == NX_MLN_OK && !f.host && !m.live[2]);
    CHECK(nvnProgramInitialize(p,f.host) == NX_MLN_BAD_STATE);
    CHECK(nvnDeviceFinalize(f.device) == NX_MLN_OK);
    Device expired;
    CHECK(nvnProgramBuilderGetDevice(b,expired) == NX_MLN_BAD_STATE && !expired);
}

// Return a reference only into the known-good synthetic test module.
uint32_t* instruction(std::vector<uint32_t>& words, uint32_t op) {
    for (size_t i = 5; i < words.size(); i += words[i]>>16)
        if ((words[i]&65535u) == op) return &words[i];
    std::abort();
}

void badSources() {
    Fixture f;
    Program p;
    OK(nvnProgramInitialize(p,f.host));
    OK(nvnProgramSetShaders(p,firstPair));
    ProgramBuilder b;
    OK(nvnProgramBuilderSetShaders(b,firstPair));
    auto reject = [&](NxMlnProgramDesc code, Status status) {
        CHECK(nvnProgramBuilderSetShaders(b,code) == status);
        CHECK(nvnProgramSetShaders(p,code) == status);
        NxMlnProgramDesc saved{};
        OK(nvnProgramBuilderGetShaders(b,saved));
        CHECK(same(saved,firstPair) && f.id(p) == 1 && f.model.creates == 1 && !f.model.releaseCalls);
    };
    auto desc = firstPair;
    desc.vertex = nullptr;
    reject(desc,NX_MLN_BAD_ARGUMENT);
    desc = firstPair;
    desc.fragmentBytes -= 1;
    reject(desc,NX_MLN_BAD_ARGUMENT);
    desc.fragmentBytes = 16;
    reject(desc,NX_MLN_BAD_ARGUMENT);
    desc.fragmentBytes = (16u<<20)+4u;
    reject(desc,NX_MLN_UNSUPPORTED);
    desc = firstPair;
    desc.vertexBytes -= 4;
    reject(desc,NX_MLN_BAD_ARGUMENT);
    reject({bindings_frag,sizeof(bindings_frag),bindings_vert,sizeof(bindings_vert)},NX_MLN_UNSUPPORTED);
    auto mutate = [&](auto change, Status expected) {
        std::vector<uint32_t> words(std::begin(bindings_frag),std::end(bindings_frag));
        change(words);
        auto code = firstPair;
        code.fragment = words.data();
        reject(code,expected);
    };
    mutate([](auto& w) { w[0] = 0; },NX_MLN_BAD_ARGUMENT);
    mutate([](auto& w) { w[1] = 0x00020000; },NX_MLN_UNSUPPORTED);
    mutate([](auto& w) { w[3] = 0; },NX_MLN_BAD_ARGUMENT);
    mutate([](auto& w) { w[4] = 1; },NX_MLN_BAD_ARGUMENT);
    mutate([](auto& w) { w[5] = 0; },NX_MLN_BAD_ARGUMENT);
    mutate([](auto& w) { w[5] |= 0xffff0000u; },NX_MLN_BAD_ARGUMENT);
    mutate([](auto& w) { instruction(w,17)[1] = 2; },NX_MLN_UNSUPPORTED);
    mutate([](auto& w) { instruction(w,14)[2] = 3; },NX_MLN_UNSUPPORTED);
    mutate([](auto& w) { instruction(w,15)[3] = 0; },NX_MLN_UNSUPPORTED);
    mutate([](auto& w) { instruction(w,15)[2] = w[3]; },NX_MLN_BAD_ARGUMENT);
    mutate([](auto& w) { instruction(w,15)[5] = 0; },NX_MLN_BAD_ARGUMENT);
    mutate([](auto& w) { instruction(w,16)[2] = 8; },NX_MLN_UNSUPPORTED);
    mutate([](auto& w) { instruction(w,54)[4] = 0; },NX_MLN_BAD_ARGUMENT);
    mutate([](auto& w) { instruction(w,248)[1] = 0; },NX_MLN_BAD_ARGUMENT);
    mutate([](auto& w) { instruction(w,253)[0] = 1u<<16; },NX_MLN_BAD_ARGUMENT);
    OK(nvnProgramFinalize(p));
}
} // namespace

int main(int argc, char** argv) {
    builderAndSubmit();
    rollbackAndRetry();
    orphaned();
    badSources();
    CHECK(check_api::passed.size() == 11);
    return check_api::finish(argc,argv);
}
