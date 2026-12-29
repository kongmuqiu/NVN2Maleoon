#include <nvn2maleoon/recording.hpp>
#include <nvn2maleoon/queue.hpp>
#include "api_check.hpp"
#include <cstring>
#include <limits>

namespace {
using namespace nvn2maleoon;
using namespace nvn2maleoon::api;

struct Inspector final : Backend {
    unsigned draws{}, barriers{};
    Status begin(const NxMlnTargetPass& p) override {
        CHECK(p.color == 10 && p.depth == 11 && p.width == 80 && p.height == 60);
        CHECK(p.clear[0] == .5f && p.clearDepth == 1.f);
        CHECK(p.flags == (NX_MLN_TARGET_CLEAR|NX_MLN_TARGET_CLEAR_DEPTH|NX_MLN_TARGET_BARRIER));
        return NX_MLN_OK;
    }
    Status barrier() override {
        CHECK(draws == 1);
        ++barriers;
        return NX_MLN_OK;
    }
    Status draw(const NxMlnDraw& cmd, const NxMlnRasterState& s, const NxMlnSeedBatch& b) override {
        CHECK(cmd.program == 2 && cmd.vertexBuffer == 3 && cmd.vertexOffset == 4);
        CHECK(cmd.count == 3 && cmd.first == 2 && s.topology == NX_MLN_TRIANGLES);
        CHECK(s.area.flags == (NX_MLN_SCISSOR|NX_MLN_VIEWPORT|NX_MLN_DEPTH_RANGE));
        CHECK(s.area.viewport[2] == 16 && s.area.scissor[1] == -1 && s.area.depth[1] == .75f);
        CHECK(s.attachments.depth == NX_DEPTH_READ_WRITE && s.attachments.compare == NX_TEST_LEQUAL);
        CHECK(s.attachments.masked == 8 && s.attachments.enabled == 1);
        CHECK(s.offsetMask == 4 && s.factor == .25f && s.units == .5f && s.clamp == 1.f);
        CHECK(s.blend[1] == .25f && s.depthClamp);
        CHECK(b.slotCount == 1 && b.valueCount == 1 && b.slots[0].binding == 2);
        CHECK(b.values[0].byteCount == 4);
        uint32_t value = 0;
        std::memcpy(&value,b.values[0].bytes,4);
        CHECK(value == (draws ? (draws == 1 ? 8u : 9u) : 7u));
        CHECK(cmd.indexBuffer == (draws >= 2 ? 9u : 0u));
        CHECK(cmd.indexOffset == (draws >= 2 ? 12u : 0u));
        CHECK(cmd.baseVertex == (draws >= 3 ? -1 : 0));
        CHECK(cmd.instanceCount == (draws == 1 || draws == 4 ? 4u : 1u));
        CHECK(cmd.firstInstance == (draws == 1 || draws == 4 ? 5u : 0u));
        ++draws;
        return NX_MLN_OK;
    }
    Status commit(uint64_t& out) override { out = 3; return NX_MLN_OK; }
    void cancel() noexcept override { CHECK(false); }
    Status wait(uint64_t, uint64_t) override { return NX_MLN_OK; }
};

void test() {
    Inspector backend;
    Device d;
    OK(nvnDeviceInitialize(d,{},backend));
    Recorder r;
    CommandBuffer result;
    bool recording = true;
    const auto nan = std::numeric_limits<float>::quiet_NaN();
    OK(nvnCommandBufferInitialize(r,d));
    OK(nvnCommandBufferSetDebugLabel(r,"typed recording"));
    OK(nvnCommandBufferIsRecording(r,recording));
    CHECK(!recording);
    CHECK(nvnCommandBufferBindProgram(r,2) == NX_MLN_BAD_STATE);
    OK(nvnCommandBufferBeginRecording(r));
    CHECK(nvnCommandBufferBeginRecording(r) == NX_MLN_BAD_STATE);
    CHECK(nvnCommandBufferFinalize(r) == NX_MLN_BUSY);
    OK(nvnCommandBufferIsRecording(r,recording));
    CHECK(recording);
    CHECK(nvnCommandBufferClearColor(r,{}) == NX_MLN_BAD_STATE);
    NxMlnTargetPass target{};
    target.color = 10;
    target.depth = 11;
    target.width = 80;
    target.height = 60;
    OK(nvnCommandBufferSetRenderTargets(r,target));
    CHECK(nvnCommandBufferClearDepthStencil(r,0,1) == NX_MLN_UNSUPPORTED);
    CHECK(nvnCommandBufferClearColor(r,{0,nan,1,0}) == NX_MLN_BAD_ARGUMENT);
    OK(nvnCommandBufferClearColor(r,{.5f,.25f,0,1}));
    OK(nvnCommandBufferClearDepthStencil(r,1.f));
    OK(nvnCommandBufferBarrier(r));
    OK(nvnCommandBufferBindProgram(r,2));
    OK(nvnCommandBufferBindVertexBuffer(r,3,4));
    BlendState blend;
    ColorState color;
    PolygonState polygon;
    DepthStencilState depth;
    ChannelMaskState mask;
    OK(nvnColorStateSetBlendEnable(color,0,true));
    OK(nvnPolygonStateSetPolygonOffsetEnables(polygon,4));
    OK(nvnDepthStencilStateSetDepthTestEnable(depth,true));
    OK(nvnDepthStencilStateSetDepthWriteEnable(depth,true));
    OK(nvnDepthStencilStateSetDepthFunc(depth,CompareFunc::lessEqual));
    OK(nvnChannelMaskStateSetChannelMask(mask,0,true,true,true,false));
    OK(nvnCommandBufferBindBlendState(r,blend));
    OK(nvnCommandBufferBindColorState(r,color));
    OK(nvnCommandBufferBindPolygonState(r,polygon));
    OK(nvnCommandBufferBindMultisampleState(r,{}));
    OK(nvnCommandBufferBindDepthStencilState(r,depth));
    OK(nvnCommandBufferBindChannelMaskState(r,mask));
    mask = {};
    OK(nvnCommandBufferSetBlendColor(r,{.5f,.25f,0,1}));
    OK(nvnCommandBufferSetPolygonOffsetClamp(r,.25f,.5f,1.f));
    OK(nvnCommandBufferSetDepthClamp(r,true));
    OK(nvnCommandBufferSetDepthRange(r,0,.75f));
    OK(nvnCommandBufferSetViewport(r,0,2,16,18));
    OK(nvnCommandBufferSetScissor(r,2,-1,16,16));
    CHECK(nvnCommandBufferSetScissor(r,0,0,-1,1) == NX_MLN_BAD_ARGUMENT);
    CHECK(nvnCommandBufferSetViewport(r,0,0,nan,1) == NX_MLN_BAD_ARGUMENT);
    CHECK(nvnCommandBufferSetDepthRange(r,-1,1) == NX_MLN_BAD_ARGUMENT);
    const NxMlnSeedSlot u{0,2,NX_SEED_UNIFORM,1,1,4,0};
    uint32_t value = 7;
    OK(nvnCommandBufferBindUniformBuffer(r,u,&value,4));
    value = 8;
    CHECK(nvnCommandBufferDrawArrays(r,NX_MLN_TRIANGLES,2,2) == NX_MLN_BAD_ARGUMENT);
    OK(nvnCommandBufferDrawArrays(r,NX_MLN_TRIANGLES,2,3));
    CHECK(nvnCommandBufferSetRenderTargets(r,target) == NX_MLN_UNSUPPORTED);
    CHECK(nvnCommandBufferClearColor(r,{}) == NX_MLN_UNSUPPORTED);
    OK(nvnCommandBufferBarrier(r));
    CHECK(nvnCommandBufferUpdateUniformBuffer(r,0,2,SIZE_MAX,&value,4) == NX_MLN_BAD_ARGUMENT);
    CHECK(nvnCommandBufferUpdateUniformBuffer(r,0,3,0,&value,4) == NX_MLN_BAD_STATE);
    OK(nvnCommandBufferUpdateUniformBuffer(r,0,2,0,&value,4));
    OK(nvnCommandBufferDrawArraysInstanced(r,NX_MLN_TRIANGLES,2,3,4,5));
    value = 9;
    NxMlnSeedValue v{};
    v.binding = 2;
    v.type = NX_SEED_UNIFORM;
    v.stageMask = 1;
    v.bytes = &value;
    v.byteCount = 4;
    OK(nvnCommandBufferBindUniformBuffers(r,{&u,1,&v,1}));
    value = 42;
    const NxMlnSeedSlot dup[]{u,u};
    const NxMlnSeedValue wrong[]{v,v};
    CHECK(nvnCommandBufferBindUniformBuffers(r,{dup,2,wrong,2}) == NX_MLN_BAD_ARGUMENT);
    const Indices indices{9,12,2,3};
    OK(nvnCommandBufferDrawElements(r,NX_MLN_TRIANGLES,indices));
    OK(nvnCommandBufferDrawElementsBaseVertex(r,NX_MLN_TRIANGLES,indices,-1));
    OK(nvnCommandBufferDrawElementsInstanced(r,NX_MLN_TRIANGLES,indices,-1,4,5));
    OK(nvnCommandBufferEndRecording(r,result));
    OK(nvnCommandBufferBeginRecording(r));
    CHECK(nvnCommandBufferEndRecording(r,result) == NX_MLN_BAD_STATE);
    OK(cancelRecording(r));
    OK(nvnCommandBufferFinalize(r));
    uint64_t ticket{};
    OK(result.submit(backend,ticket));
    CHECK(ticket == 3 && backend.draws == 5 && backend.barriers == 1);
    NullBackend different;
    CHECK(result.submit(different,ticket) == NX_MLN_BAD_ARGUMENT && !ticket);
    Device alias;
    Queue foreignQueue;
    QueueBuilder qb;
    OK(nvnDeviceInitialize(alias,{},backend));
    OK(nvnQueueBuilderSetDevice(qb,alias));
    OK(nvnQueueInitialize(foreignQueue,qb));
    CHECK(nvnQueueSubmitCommands(foreignQueue,result,ticket) == NX_MLN_BAD_ARGUMENT);
    CHECK(backend.draws == 5 && !ticket);
    OK(nvnQueueFinalize(foreignQueue));
    OK(nvnDeviceFinalize(alias));
    CHECK(nvnDeviceFinalize(d) == NX_MLN_BUSY);
    result.reset();
    OK(nvnDeviceFinalize(d));
}
struct Resources final : Backend {
    uint32_t seen{};
    Status begin(const NxMlnTargetPass&) override { return NX_MLN_OK; }
    Status barrier() override { return NX_MLN_BAD_STATE; }
    Status draw(const NxMlnDraw&, const NxMlnRasterState&, const NxMlnSeedBatch& b) override {
        CHECK(b.slotCount == 6 && b.valueCount == 6);
        const auto* v = b.values;
        for (unsigned i = 0; i < 6; ++i) {
            CHECK(v[i].binding == i && v[i].type == b.slots[i].type && !v[i].write);
            if (i) CHECK(!v[i].bytes && !v[i].byteCount);
        }
        CHECK(v[0].type == NX_SEED_UNIFORM && v[0].byteCount == 1);
        CHECK(*static_cast<const uint8_t*>(v[0].bytes) == 19);
        CHECK(v[1].type == NX_SEED_COMBINED && v[1].texture == 6 && v[1].sampler == 3);
        CHECK(v[1].textureGeneration == (seen%2 ? 10u : 9u) && v[1].samplerGeneration == 4);
        CHECK(v[2].type == NX_SEED_TEXTURE && v[2].texture == 11 && v[2].sampler == UINT32_MAX);
        CHECK(v[3].type == NX_SEED_SAMPLER && v[3].texture == UINT32_MAX && v[3].sampler == 8);
        CHECK(v[4].type == NX_SEED_IMAGE && v[4].texture == 15 && v[4].textureGeneration == 27);
        CHECK(v[5].type == NX_SEED_STORAGE && v[5].range == 96 && v[5].address == 513 &&
              v[5].storageAlignment == 16);
        ++seen;
        return NX_MLN_OK;
    }
    Status commit(uint64_t& ticket) override { ticket=seen; return NX_MLN_OK; }
    void cancel() noexcept override { CHECK(false); }
    Status wait(uint64_t, uint64_t) override { return NX_MLN_OK; }
};
void references() {
    Resources backend;
    Device device;
    Recorder r;
    CommandBuffer list;
    OK(nvnDeviceInitialize(device,{},backend));
    OK(nvnCommandBufferInitialize(r,device));
    OK(nvnCommandBufferBeginRecording(r));
    NxMlnTargetPass pass{};
    pass.color = 8;
    pass.width = pass.height = 1;
    OK(nvnCommandBufferSetRenderTargets(r,pass));
    OK(nvnCommandBufferBindProgram(r,1));
    OK(nvnCommandBufferBindVertexBuffer(r,3));
    const NxMlnSeedSlot slot{0,1,NX_SEED_COMBINED,1,2,0,0};
    const NxMlnSeedSlot buffer{0,5,NX_SEED_STORAGE,1,2,16,0};
    CHECK(nvnCommandBufferBindTexture(r,slot,{6,0},{3,4}) == NX_MLN_BAD_ARGUMENT);
    CHECK(nvnCommandBufferBindSeparateSampler(r,slot,{8,1}) == NX_MLN_BAD_ARGUMENT);
    CHECK(nvnCommandBufferBindStorageBuffer(r,buffer,{513,96,3}) == NX_MLN_BAD_ARGUMENT);
    CHECK(nvnCommandBufferBindStorageBuffer(r,buffer,{UINT64_MAX,96,16}) == NX_MLN_BAD_ARGUMENT);
    auto write = buffer;
    write.write = 1;
    CHECK(nvnCommandBufferBindStorageBuffer(r,write,{513,96,16}) == NX_MLN_UNSUPPORTED);
    OK(nvnCommandBufferBindStorageBuffer(r,buffer,{513,96,16}));
    OK(nvnCommandBufferBindTexture(r,slot,{6,9},{3,4}));
    OK(nvnCommandBufferBindSeparateTexture(r,{0,2,NX_SEED_TEXTURE,1,2,0,0},{11,1}));
    OK(nvnCommandBufferBindSeparateSampler(r,{0,3,NX_SEED_SAMPLER,1,2,0,0},{8,2}));
    OK(nvnCommandBufferBindImage(r,{0,4,NX_SEED_IMAGE,1,2,0,0},{15,27}));
    uint8_t k = 19;
    const NxMlnSeedSlot u{0,0,NX_SEED_UNIFORM,1,2,1,0};
    NxMlnSeedValue v{};
    v.type = NX_SEED_UNIFORM;
    v.stageMask = 2;
    v.bytes = &k;
    v.byteCount = 1;
    OK(nvnCommandBufferBindUniformBuffers(r,{&u,1,&v,1}));
    k = 4;
    CHECK(nvnCommandBufferUpdateUniformBuffer(r,0,1,0,&k,1) == NX_MLN_BAD_STATE);
    OK(nvnCommandBufferDrawArrays(r,NX_MLN_TRIANGLES,0,3));
    OK(nvnCommandBufferBindTexture(r,slot,{6,10},{3,4}));
    OK(nvnCommandBufferDrawArrays(r,NX_MLN_TRIANGLES,0,3));
    OK(nvnCommandBufferEndRecording(r,list));
    OK(nvnCommandBufferFinalize(r));
    uint64_t ticket{};
    OK(list.submit(backend,ticket));
    CHECK(ticket == 2);
    OK(list.submit(backend,ticket));
    CHECK(ticket == 4);
    list.reset();
    OK(nvnDeviceFinalize(device));
}
} // namespace
int main(int argc, char** argv) {
    test();
    references();
    return check_api::finish(argc,argv);
}
