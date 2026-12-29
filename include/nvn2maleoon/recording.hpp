#pragma once
#include <nvn2maleoon/device.hpp>
#include <nvn2maleoon/state.hpp>
#include <array>

namespace nvn2maleoon::api {
// A single-pass source adapter. The output is the same CommandBuffer used
// by both backends. Handles come from the device's external resource owner.
struct Recording;
using Recorder = std::shared_ptr<Recording>;
using Color = std::array<float,4>;

Status nvnCommandBufferInitialize(Recorder&, const Device&);
Status nvnCommandBufferFinalize(Recorder&);
Status nvnCommandBufferSetDebugLabel(const Recorder&, std::string_view);
Status nvnCommandBufferBeginRecording(const Recorder&);
Status nvnCommandBufferIsRecording(const Recorder&, bool& out);
Status nvnCommandBufferSetRenderTargets(const Recorder&, const NxMlnTargetPass&);
Status nvnCommandBufferClearColor(const Recorder&, const Color&);
Status nvnCommandBufferClearDepthStencil(const Recorder&, float depth, uint32_t stencilMask = 0);

Status nvnCommandBufferBindProgram(const Recorder&, Handle);
Status nvnCommandBufferBindVertexBuffer(const Recorder&, Handle, uint64_t offset = 0);
Status nvnCommandBufferBindBlendState(const Recorder&, const BlendState&);
Status nvnCommandBufferBindColorState(const Recorder&, const ColorState&);
Status nvnCommandBufferBindChannelMaskState(const Recorder&, const ChannelMaskState&);
Status nvnCommandBufferBindPolygonState(const Recorder&, const PolygonState&);
Status nvnCommandBufferBindDepthStencilState(const Recorder&, const DepthStencilState&);
Status nvnCommandBufferBindMultisampleState(const Recorder&, const MultisampleState&);
Status nvnCommandBufferSetBlendColor(const Recorder&, const Color&);
Status nvnCommandBufferSetDepthClamp(const Recorder&, bool);
Status nvnCommandBufferSetDepthRange(const Recorder&, float nearValue, float farValue);
Status nvnCommandBufferSetPolygonOffsetClamp(const Recorder&, float factor, float units, float clamp);
Status nvnCommandBufferSetViewport(const Recorder&, float x, float y, float width, float height);
Status nvnCommandBufferSetScissor(const Recorder&, int32_t x, int32_t y, int32_t width, int32_t height);

// The host resolves these logical identities via its NxMlnResourceProvider.
// A pool slot alone never proves that an image or sampler is still current.
struct ResourceKey { uint32_t index{}; uint64_t generation{}; };
struct StorageRange { uint64_t address{}, size{}; uint32_t alignment{}; };
Status nvnCommandBufferBindTexture(const Recorder&, const NxMlnSeedSlot&, ResourceKey texture,
                                    ResourceKey sampler);
Status nvnCommandBufferBindSeparateTexture(const Recorder&, const NxMlnSeedSlot&, ResourceKey);
Status nvnCommandBufferBindSeparateSampler(const Recorder&, const NxMlnSeedSlot&, ResourceKey);
Status nvnCommandBufferBindImage(const Recorder&, const NxMlnSeedSlot&, ResourceKey);
Status nvnCommandBufferBindStorageBuffer(const Recorder&, const NxMlnSeedSlot&, StorageRange);

// Uniform bytes are copied on bind. Updates affect future draws and
// never write to host memory. BindUniformBuffers replaces all uniforms.
Status nvnCommandBufferBindUniformBuffer(const Recorder&, const NxMlnSeedSlot&,
                                         const void* bytes, size_t count);
Status nvnCommandBufferBindUniformBuffers(const Recorder&, const NxMlnSeedBatch&);
Status nvnCommandBufferUpdateUniformBuffer(const Recorder&, uint32_t set, uint32_t binding,
                                           size_t offset, const void* bytes, size_t count);
Status nvnCommandBufferBarrier(const Recorder&);
Status nvnCommandBufferDrawArrays(const Recorder&, NxMlnTopology, uint32_t first, uint32_t count);
Status nvnCommandBufferDrawArraysInstanced(const Recorder&, NxMlnTopology, uint32_t first, uint32_t count,
                                           uint32_t instances, uint32_t firstInstance);
struct Indices {
    Handle resource{};
    uint64_t byteOffset{};
    uint32_t first{}, count{};
};
Status nvnCommandBufferDrawElements(const Recorder&, NxMlnTopology, Indices);
Status nvnCommandBufferDrawElementsBaseVertex(const Recorder&, NxMlnTopology, Indices, int32_t base);
Status nvnCommandBufferDrawElementsInstanced(const Recorder&, NxMlnTopology, Indices, int32_t base,
                                             uint32_t instances, uint32_t firstInstance);
Status nvnCommandBufferEndRecording(const Recorder&, CommandBuffer& out);
Status cancelRecording(const Recorder&);
} // namespace nvn2maleoon::api
