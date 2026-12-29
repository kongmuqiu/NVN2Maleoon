#pragma once
#include <nvn2maleoon/api.hpp>
#include <optional>
#include "nx_mln_adapter.h"
#include "nx_mln_bindings.h"
#include "nx_mln_raster.h"
#include "nx_mln_targets.h"
#include "shaders/bindings_spv.h"
#include <array>
#include <cstring>

namespace nvnm_engine_pass_probe {
namespace api = nvn2maleoon::api;
// Two graphics tickets share an RGBA8 and a D32 image. No CPU copy is
// requested until both drawings are complete. The renderer owns every
// resource except the device and queue in the caller's config.
struct Run {
    static constexpr uint32_t width=16,height=8;
    static constexpr uint64_t color=1,depth=2;
    static constexpr NxMlnSeedSlot slots[]={
        {0,3,NX_SEED_UNIFORM,1,1,16,0}, // vertex transform
        {1,1,NX_SEED_UNIFORM,1,2,16,0}, // material
        {1,5,NX_SEED_UNIFORM,1,2,16,0}  // channel mask
    };
    NxMlnRenderer* renderer{};
    NxMlnDraw draw{};
    uint64_t ticket{},tickets[2]{},versions[2][2]{};
    uint32_t step{},frames{},draws{},pixels{},depthPixels{},mismatches{},guardErrors{};
    uint32_t formats[2]{};
    bool ready{};
    std::optional<nvn2maleoon::MaleoonBackend> backend;
    api::Device device;
    api::ProgramHost programs;
    api::Program program;
    api::ProgramBinding binding;
    api::Recorder recorder;
    api::Queue queue;
    api::Sync fence;
    nvn2maleoon::CommandBuffer commands;
    Run()=default;
    Run(const Run&)=delete;
    Run& operator=(const Run&)=delete;

    NxMlnStatus start(NxMlnConfig cfg) {
        if (renderer || step) return NX_MLN_BAD_STATE;
        cfg.width=width;cfg.height=height;
        const NxMlnLayout layout{sizeof(NxMlnVertex),2,
            {{0,0,NX_MLN_FLOAT2},{1,offsetof(NxMlnVertex,r),NX_MLN_FLOAT4}},0,1};
        step=1;
        auto rc=nx_mln_open_ex(&cfg,&layout,&renderer);
        if (rc!=NX_MLN_OK) return rc;
        if ((rc=nx_mln_defer_readback(renderer,1,nullptr,nullptr))!=NX_MLN_OK) return rc;
        step=2;
        const NxMlnSeedBatch bindings{slots,3,nullptr,0};
        const NxMlnProgramDesc shaders{bindings_vert,sizeof(bindings_vert),bindings_frag,sizeof(bindings_frag)};
        backend.emplace(renderer);
        api::ProgramOperations operations;
        api::ProgramBuilder programBuilder;
        if ((rc=api::nvnDeviceInitialize(device,{},*backend))!=NX_MLN_OK ||
            (rc=api::nativeProgramOperations(renderer,operations))!=NX_MLN_OK ||
            (rc=api::openProgramHost(programs,device,operations))!=NX_MLN_OK ||
            (rc=api::nvnProgramBuilderSetDefaults(programBuilder))!=NX_MLN_OK ||
            (rc=api::nvnProgramBuilderSetDevice(programBuilder,device))!=NX_MLN_OK ||
            (rc=api::nvnProgramBuilderSetShaders(programBuilder,shaders))!=NX_MLN_OK ||
            (rc=nx_mln_stage_layout(renderer,&bindings))!=NX_MLN_OK ||
            (rc=api::nvnProgramInitializeFromBuilder(program,programBuilder,programs))!=NX_MLN_OK ||
            (rc=api::retainProgram(program,device,binding))!=NX_MLN_OK) return rc;
        draw.program=binding.handle();
        step=3;
        constexpr NxMlnVertex vertices[]={{-1,-1,1,1,1,1},{3,-1,1,1,1,1},{-1,3,1,1,1,1}};
        draw.count=3;draw.instanceCount=1;
        if ((rc=nx_mln_buffer(renderer,NX_MLN_VERTEX,sizeof(vertices),&draw.vertexBuffer))!=NX_MLN_OK ||
            (rc=nx_mln_upload(renderer,draw.vertexBuffer,0,vertices,sizeof(vertices)))!=NX_MLN_OK) return rc;
        api::QueueBuilder builder;
        if ((rc=api::nvnQueueBuilderSetDefaults(builder))!=NX_MLN_OK ||
            (rc=api::nvnQueueBuilderSetDevice(builder,device))!=NX_MLN_OK ||
            (rc=api::nvnQueueInitialize(queue,builder))!=NX_MLN_OK ||
            (rc=api::nvnSyncInitialize(fence,device))!=NX_MLN_OK ||
            (rc=api::nvnCommandBufferInitialize(recorder,device))!=NX_MLN_OK) return rc;
        ready=true;
        return NX_MLN_OK;
    }

    NxMlnStatus stripe(int x,int w,float z,float red,float green) {
        step=5;
        const float data[3][4]={{0,0,0,0},{red,green,0,1},{1,1,1,1}};
        NxMlnSeedValue values[3]{};
        for (unsigned i=0;i<3;++i) {
            auto& v=values[i];
            v.set=slots[i].set;v.binding=slots[i].binding;v.type=slots[i].type;
            v.stageMask=slots[i].stageMask;v.bytes=data[i];v.byteCount=sizeof(data[i]);
            v.texture=v.sampler=UINT32_MAX;
        }
        const NxMlnSeedBatch batch{slots,3,values,3};
        auto rc=api::nvnCommandBufferSetScissor(recorder,x,0,w,height);
        if (rc!=NX_MLN_OK ||
            (rc=api::nvnCommandBufferSetDepthRange(recorder,z,z))!=NX_MLN_OK ||
            (rc=api::nvnCommandBufferBindUniformBuffers(recorder,batch))!=NX_MLN_OK ||
            (rc=api::nvnCommandBufferDrawArrays(recorder,NX_MLN_TRIANGLES,0,draw.count))!=NX_MLN_OK)
            return rc;
        ++draws;
        return NX_MLN_OK;
    }

    NxMlnStatus record() {
        if (!ready || ticket || frames>=2 || tickets[frames]) return NX_MLN_BAD_STATE;
        step=4;
        NxMlnTargetPass pass{};
        pass.color=color;pass.depth=depth;pass.width=width;pass.height=height;
        pass.clear[2]=pass.clear[3]=pass.clearDepth=1;
        if (!frames) pass.flags=NX_MLN_TARGET_CLEAR|NX_MLN_TARGET_CLEAR_DEPTH;
        else pass.clear[0]=1; // A mistaken color clear would turn the blue band magenta.
        commands.reset();
        auto rc=api::nvnCommandBufferBeginRecording(recorder);
        if (rc!=NX_MLN_OK ||
            (rc=api::nvnCommandBufferSetRenderTargets(recorder,pass))!=NX_MLN_OK ||
            (rc=api::nvnCommandBufferBindProgram(recorder,draw.program))!=NX_MLN_OK ||
            (rc=api::nvnCommandBufferBindVertexBuffer(recorder,draw.vertexBuffer))!=NX_MLN_OK)
            return rc;
        if (!frames) rc=stripe(0,8,.25f,1,0);
        else {
            // Green must fail LESS at x=4..7 but pass at x=8..11.
            rc=stripe(4,8,.75f,0,1);
            if (rc==NX_MLN_OK) rc=stripe(0,2,.125f,1,1);
        }
        if (rc!=NX_MLN_OK) return rc;
        step=6;
        if ((rc=api::nvnCommandBufferEndRecording(recorder,commands))!=NX_MLN_OK) return rc;
        rc=api::nvnQueueSubmitCommands(queue,commands,ticket);
        commands.reset();
        if (rc!=NX_MLN_OK) return rc;
        if (!ticket || (frames && ticket<=tickets[0])) return NX_MLN_BAD_STATE;
        if ((rc=api::nvnQueueFenceSync(queue,fence))!=NX_MLN_OK) return rc;
        tickets[frames]=ticket;
        step=7;
        for (auto serial:{color,depth}) {
            NxMlnTargetImage image{};
            rc=nx_mln_target_acquire(renderer,serial,&image);
            if (rc==NX_MLN_OK) nx_mln_target_release(&image);
            if (rc!=NX_MLN_BUSY) return NX_MLN_BAD_STATE;
        }
        return NX_MLN_OK;
    }

    NxMlnStatus inspect() {
        step=9;
        for (unsigned i=0;i<2;++i) {
            NxMlnTargetImage image{};
            const auto id=i?depth:color;
            auto rc=nx_mln_target_acquire(renderer,id,&image);
            if (rc!=NX_MLN_OK) return rc;
            const bool valid=image.serial==id && image.width==width && image.height==height &&
                image.depth==i && image.view && image.image && image.version &&
                (!frames || (image.version>versions[0][i] && image.format==formats[i]));
            formats[i]=image.format;
            versions[frames][i]=image.version;
            nx_mln_target_release(&image);
            if (!valid) return NX_MLN_BAD_STATE;
        }
        NxMlnReadbackStats stats{};
        auto rc=nx_mln_readback_stats(renderer,&stats);
        if (rc!=NX_MLN_OK) return rc;
        return stats.deferred==frames+1 && !stats.downloads && !stats.eager ? NX_MLN_OK:NX_MLN_BAD_STATE;
    }

    NxMlnStatus check(unsigned i) {
        step=10+i;
        constexpr size_t pad=16,pitch=width*4+13;
        std::array<uint8_t,2*pad+height*pitch> bytes;
        bytes.fill(0xa5);
        auto* dst=bytes.data()+pad;
        const auto id=i?depth:color;
        if (nx_mln_target_read_raw(renderer,id,versions[0][i],formats[i],dst,height*pitch,pitch)!=NX_MLN_BAD_STATE)
            return NX_MLN_BAD_STATE;
        auto rc=i?nx_mln_target_read_raw(renderer,id,versions[1][i],formats[i],dst,height*pitch,pitch):
                  nx_mln_target_read_rgba8(renderer,id,versions[1][i],dst,height*pitch,pitch);
        if (rc!=NX_MLN_OK) return rc;
        for (size_t k=0;k<bytes.size();++k)
            if ((k<pad || k>=pad+height*pitch || (k-pad)%pitch>=width*4) && bytes[k]!=0xa5) ++guardErrors;
        for (unsigned y=0;y<height;++y) for (unsigned x=0;x<width;++x) {
            const auto* p=dst+y*pitch+x*4;
            if (i) {
                const float wanted=x<2?.125f:x<8?.25f:x<12?.75f:1.f;
                mismatches+=std::memcmp(p,&wanted,sizeof(wanted))!=0;
                ++depthPixels;
            } else {
                mismatches+=p[0]!=(x<8?255:0) || p[1]!=((x<2 || (x>=8 && x<12))?255:0) ||
                    p[2]!=(x>=12?255:0) || p[3]!=255;
                ++pixels;
            }
        }
        return NX_MLN_OK;
    }

    // A timeout retains the exact ticket or readback transition. Re-enter
    // with the same Run to resume without replaying a completed draw.
    NxMlnStatus advance(uint64_t timeoutNs) {
        if (!renderer || !ready) return NX_MLN_BAD_STATE;
        NxMlnStatus rc=NX_MLN_OK;
        if (nx_mln_target_transition_pending(renderer) &&
            (rc=nx_mln_target_transition_wait(renderer,timeoutNs))!=NX_MLN_OK) return rc;
        while (frames<2) {
            if (!tickets[frames] && (rc=record())!=NX_MLN_OK) return rc;
            if (ticket) {
                step=8;
                if ((rc=api::nvnSyncWait(fence,timeoutNs))!=NX_MLN_OK) return rc;
                ticket=0;
            }
            if ((rc=inspect())!=NX_MLN_OK) return rc;
            ++frames;
        }
        if (!pixels && (rc=check(0))!=NX_MLN_OK) return rc;
        if (!depthPixels && (rc=check(1))!=NX_MLN_OK) return rc;
        step=12;
        return mismatches || guardErrors ? NX_MLN_PIXEL_MISMATCH:NX_MLN_OK;
    }
    NxMlnStatus close() {
        if (!renderer) return NX_MLN_OK;
        if (ticket) {
            auto rc=api::nvnQueueFinish(queue,5000000000ull);
            if (rc!=NX_MLN_OK && rc!=NX_MLN_DEVICE_LOST && rc!=NX_MLN_WRITEBACK_FAILED) return rc;
            ticket=0;
        }
        if (nx_mln_target_transition_pending(renderer)) {
            auto rc=nx_mln_target_transition_wait(renderer,5000000000ull);
            if (rc!=NX_MLN_OK && rc!=NX_MLN_DEVICE_LOST) return rc;
        }
        auto rc=releaseHost();
        return rc==NX_MLN_OK ? nx_mln_close(&renderer) : rc;
    }

    NxMlnStatus releaseHost() {
        NxMlnStatus rc=NX_MLN_OK;
        if (recorder) {
            bool open{};
            if ((rc=api::nvnCommandBufferIsRecording(recorder,open))!=NX_MLN_OK) return rc;
            if (open && (rc=api::cancelRecording(recorder))!=NX_MLN_OK) return rc;
            if ((rc=api::nvnCommandBufferFinalize(recorder))!=NX_MLN_OK) return rc;
        }
        if (fence && (rc=api::nvnSyncFinalize(fence))!=NX_MLN_OK) return rc;
        if (queue && (rc=api::nvnQueueFinalize(queue))!=NX_MLN_OK) return rc;
        commands.reset();
        binding={};
        if (program && (rc=api::nvnProgramFinalize(program))!=NX_MLN_OK) return rc;
        if (programs && (rc=api::closeProgramHost(programs))!=NX_MLN_OK) return rc;
        if (device && (rc=api::nvnDeviceFinalize(device))!=NX_MLN_OK) return rc;
        backend.reset();
        return NX_MLN_OK;
    }
};
} // namespace nvnm_engine_pass_probe
