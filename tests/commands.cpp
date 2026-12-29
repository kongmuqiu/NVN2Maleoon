#include <nvn2maleoon/commands.hpp>
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#define REQUIRE(condition) do { if (!(condition)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #condition); std::abort(); } } while (0)

using namespace nvn2maleoon;
struct Recorder final : Backend {
    unsigned draws = 0, commits = 0, cancels = 0, barriers = 0;
    bool failSecond = false;
    Status begin(const NxMlnTargetPass& pass) override {
        REQUIRE(pass.color==8 && pass.depth==9 && pass.width==64 && pass.height==64);
        REQUIRE(pass.clearDepth==1.f && (pass.flags & NX_MLN_TARGET_BARRIER));
        draws = barriers = 0;
        return NX_MLN_OK;
    }
    Status draw(const NxMlnDraw& d, const NxMlnRasterState& rs, const NxMlnSeedBatch& batch) override {
        REQUIRE(d.vertexBuffer==2 && d.vertexOffset==16 && d.count==3 && d.first==1);
        REQUIRE(d.firstInstance==7 && d.instanceCount==2);
        REQUIRE(batch.slotCount==1 && batch.valueCount==1 && batch.values->byteCount==4);
        uint32_t value=0;
        std::memcpy(&value,batch.values->bytes,4);
        if (!draws) {
            REQUIRE(value==42 && d.program==1 && !d.indexBuffer && !d.indexOffset && !d.baseVertex);
            REQUIRE(rs.topology==NX_MLN_TRIANGLES && !barriers);
        } else {
            REQUIRE(value==71 && d.program==8 && d.indexBuffer==3 && d.indexOffset==2 && d.baseVertex==-1);
            REQUIRE(rs.topology==NX_MLN_TRIANGLE_STRIP && barriers==1);
            if (failSecond) return NX_MLN_DRIVER_ERROR;
        }
        ++draws;
        return NX_MLN_OK;
    }
    Status commit(uint64_t& out) override { REQUIRE(draws==2); out=++commits; return NX_MLN_OK; }
    void cancel() noexcept override { ++cancels; }
    Status barrier() override { ++barriers; return NX_MLN_OK; }
    Status wait(uint64_t ticket,uint64_t) override { return ticket==commits ? NX_MLN_OK : NX_MLN_BAD_STATE; }
};
int main() {
    CommandBuffer b;
    NullBackend mock;
    NxMlnTargetPass pass{};
    pass.color=8;pass.depth=9;pass.width=pass.height=64;
    pass.flags=NX_MLN_TARGET_CLEAR|NX_MLN_TARGET_CLEAR_DEPTH;
    pass.clearDepth=1.f;
    uint64_t ticket=42;
    REQUIRE(b.submit(mock,ticket)==NX_MLN_BAD_STATE && !ticket);
    REQUIRE(b.beginRecording(pass)==NX_MLN_OK && b.barrier()==NX_MLN_OK);
    REQUIRE(b.bindProgram(1)==NX_MLN_OK && b.bindVertexBuffer(2,16)==NX_MLN_OK);
    REQUIRE(b.bindIndexBuffer(3,2)==NX_MLN_OK);
    NxMlnSeedSlot slot{0,2,NX_SEED_UNIFORM,1,1,4,0};
    uint32_t scalar=42;
    NxMlnSeedValue value{};
    value.type=NX_SEED_UNIFORM;value.binding=2;value.stageMask=1;
    value.bytes=&scalar;value.byteCount=4;
    NxMlnSeedBatch data{&slot,1,&value,1};
    REQUIRE(b.drawArrays(1,3,2,7,data)==NX_MLN_OK);
    scalar=71;
    NxMlnRasterState raster{};
    raster.topology=NX_MLN_TRIANGLE_STRIP;
    REQUIRE(b.setRasterState(raster)==NX_MLN_OK && b.barrier()==NX_MLN_OK);
    REQUIRE(b.bindProgram(8)==NX_MLN_OK && b.drawElements(1,3,-1,2,7,data)==NX_MLN_OK);
    scalar=99;
    REQUIRE(b.endRecording()==NX_MLN_OK && b.drawCount()==2);
    REQUIRE(b.submit(mock,ticket)==NX_MLN_OK && ticket==1 && mock.wait(ticket,0)==NX_MLN_OK);
    REQUIRE(mock.wait(2,0)==NX_MLN_BAD_STATE);
    auto stats=mock.lastSubmission();
    REQUIRE(stats.draws==2 && stats.indexed==1 && stats.uniformBytes==8 && stats.barriers==1);
    Recorder inspect;
    inspect.failSecond=true;
    REQUIRE(b.submit(inspect,ticket)==NX_MLN_DRIVER_ERROR && !ticket && !inspect.commits && inspect.cancels==1);
    inspect.failSecond=false;
    REQUIRE(b.submit(inspect,ticket)==NX_MLN_OK && ticket==1 && inspect.cancels==1);
    REQUIRE(b.submit(inspect,ticket)==NX_MLN_OK && ticket==2);
    for (int i=0; i!=5; ++i) {
        b.reset();
        REQUIRE(b.beginRecording(pass)==NX_MLN_OK && b.bindProgram(4)==NX_MLN_OK && b.bindVertexBuffer(2)==NX_MLN_OK);
        switch (i) {
        case 0: REQUIRE(b.drawElements(0,3)==NX_MLN_BAD_STATE);break;
        case 1: REQUIRE(b.drawArrays(0,4)==NX_MLN_BAD_ARGUMENT);break;
        case 2: REQUIRE(b.drawArrays(UINT32_MAX,3)==NX_MLN_BAD_ARGUMENT);break;
        case 3: REQUIRE(b.drawArrays(0,3,2,UINT32_MAX)==NX_MLN_BAD_ARGUMENT);break;
        case 4: value.byteCount=3;REQUIRE(b.drawArrays(0,3,1,0,data)==NX_MLN_BAD_ARGUMENT);break;
        }
        REQUIRE(b.endRecording()==NX_MLN_BAD_STATE && b.submit(mock,ticket)==NX_MLN_BAD_STATE && !ticket);
    }
    std::puts("PASS frozen uniforms, indexed and non-indexed draws, cancellation, replay, and invalid input");
}
