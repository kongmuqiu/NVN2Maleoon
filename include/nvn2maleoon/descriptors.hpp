// SPDX-License-Identifier: MIT
#pragma once
#include <nvn2maleoon/texture.hpp>
#include <nvn2maleoon/sampler.hpp>

namespace nvn2maleoon::api {
struct TexturePoolState;
struct SamplerPoolState;
using TexturePool = std::shared_ptr<TexturePoolState>;
using SamplerPool = std::shared_ptr<SamplerPoolState>;

// All dimensions except slots are bytes and must be specified by the host.
// Storage holds a host-defined export. Typed bindings remain authoritative.
struct DescriptorTableLayout {
    size_t slots{}, stride{}, payload{}, alignment{};
};

enum class DescriptorKind { Texture, Sampler, Combined, TexelFetch, Image };
enum class ImageAccess { ReadOnly, WriteOnly, ReadWrite };

namespace descriptor_detail {
struct Entry;
struct Reservation;
struct Access;
}

// A source-level lookup key. Each weak reference names exactly one
// registration, so overwriting a slot invalidates all its previous keys.
class DescriptorHandle {
    friend struct descriptor_detail::Access;
    DescriptorKind kind_{DescriptorKind::Texture};
    std::weak_ptr<const descriptor_detail::Entry> primary_, sampler_;
};

// Texture views in resolved descriptors have concrete format, target,
// permutation and ranges. Dimensions describe the first selected level.
// viewOffset is relative to the beginning of the texture's storage.
struct DescriptorBinding {
    DescriptorKind kind{DescriptorKind::Texture};
    Texture texture;
    TextureView view;
    Sampler sampler;
    ImageAccess access{ImageAccess::ReadOnly};
    uint32_t width{}, height{}, depth{};
    size_t viewOffset{};
private:
    friend struct descriptor_detail::Access;
    std::shared_ptr<const descriptor_detail::Reservation> storage_;
};
using DescriptorSnapshot = std::shared_ptr<const DescriptorBinding>;

// Encode one selected slot into scratch space. No SDK encoding is assumed.
// The destination is an unaligned byte span valid only during this call.
struct DescriptorEncoder {
    void* user{};
    Status (*encode)(void*, size_t slot, const DescriptorBinding&, void* dst, size_t bytes) noexcept {};
};

Status nvnTexturePoolInitialize(TexturePool&, const MemoryPool&, size_t offset, DescriptorTableLayout);
Status nvnTexturePoolSetDebugLabel(const TexturePool&, std::string_view);
Status nvnTexturePoolFinalize(TexturePool&);
Status nvnTexturePoolRegisterTexture(const TexturePool&, size_t slot, const Texture&,
                                     const TextureView& = {});
Status nvnTexturePoolRegisterImage(const TexturePool&, size_t slot, const Texture&,
                                   const TextureView&, ImageAccess);
Status nvnTexturePoolGetMemoryPool(const TexturePool&, MemoryPool& out);
Status nvnTexturePoolGetMemoryOffset(const TexturePool&, size_t& out);
Status nvnTexturePoolGetSize(const TexturePool&, size_t& slots);
Status nvnTexturePoolWriteDescriptorTableData(const TexturePool&, size_t first, size_t count,
                                               DescriptorEncoder);

Status nvnSamplerPoolInitialize(SamplerPool&, const MemoryPool&, size_t offset, DescriptorTableLayout);
Status nvnSamplerPoolSetDebugLabel(const SamplerPool&, std::string_view);
Status nvnSamplerPoolFinalize(SamplerPool&);
Status nvnSamplerPoolRegisterSampler(const SamplerPool&, size_t slot, const Sampler&);
Status nvnSamplerPoolRegisterSamplerBuilder(const SamplerPool&, size_t slot, const SamplerBuilder&);
Status nvnSamplerPoolGetMemoryPool(const SamplerPool&, MemoryPool& out);
Status nvnSamplerPoolGetMemoryOffset(const SamplerPool&, size_t& out);
Status nvnSamplerPoolGetSize(const SamplerPool&, size_t& slots);
Status nvnSamplerPoolWriteDescriptorTableData(const SamplerPool&, size_t first, size_t count,
                                               DescriptorEncoder);

Status nvnDeviceGetTextureHandle(const Device&, const TexturePool&, size_t textureSlot,
                                 const SamplerPool&, size_t samplerSlot, DescriptorHandle& out);
Status nvnDeviceGetSeparateTextureHandle(const Device&, const TexturePool&, size_t slot,
                                         DescriptorHandle& out);
Status nvnDeviceGetSeparateSamplerHandle(const Device&, const SamplerPool&, size_t slot,
                                         DescriptorHandle& out);
Status nvnDeviceGetTexelFetchHandle(const Device&, const TexturePool&, size_t slot,
                                    DescriptorHandle& out);
Status nvnDeviceGetImageHandle(const Device&, const TexturePool&, size_t slot, DescriptorHandle& out);

// Resolve before recording. Retain the immutable snapshot with the record
// through the final GPU completion. The snapshot owns its resource handles,
// not a copy of the texels or a lock on the mutable exported table bytes.
Status resolveDescriptor(const Device&, const DescriptorHandle&, DescriptorSnapshot& out);
Status readDescriptorTexel(const DescriptorSnapshot&, uint32_t x, uint32_t y, uint32_t z,
                           uint32_t level, void* dst, size_t capacity);
Status readDescriptorImage(const DescriptorSnapshot&, const TextureRegion&, void* dst, size_t capacity);
Status writeDescriptorImage(const DescriptorSnapshot&, const TextureRegion&, const void* src, size_t capacity);
} // namespace nvn2maleoon::api
