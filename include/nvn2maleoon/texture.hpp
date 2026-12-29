// SPDX-License-Identifier: MIT
#pragma once
#include <nvn2maleoon/memory.hpp>
#include <array>
#include <optional>

namespace nvn2maleoon::api {
// Host-defined layout and access modes. None of the enumerators encode
// platform format numbers or native object layouts.
enum class TextureTarget { OneD, TwoD, TwoDArray, ThreeD };
enum class TextureFormat { R8, RG8, RGBA8, RGBA8Srgb, D32 };
enum class TextureFlags { Linear, LinearReadOnly };
enum class TextureChannel { Red, Green, Blue, Alpha };
using TextureSwizzle = std::array<TextureChannel, 4>;
inline constexpr TextureSwizzle identitySwizzle{
    TextureChannel::Red, TextureChannel::Green, TextureChannel::Blue, TextureChannel::Alpha
};

struct TextureLayout {
    TextureTarget target{TextureTarget::TwoD};
    TextureFormat format{TextureFormat::RGBA8};
    TextureFlags flags{TextureFlags::Linear};
    uint32_t width{}, height{1}, depth{1}, levels{1}, samples{1};
    TextureSwizzle swizzle{identitySwizzle};
    size_t stride{}; // base level row pitch in bytes, zero requests tight rows
};
struct TextureBuilder {
    std::weak_ptr<const DeviceContext> device;
    std::weak_ptr<const PoolInfo> pool;
    size_t offset{};
    TextureLayout layout{};
};

// A view is a value. A zero count in a default view selects all remaining
// levels/layers. Its range is validated against each texture at use time.
struct TextureView {
    uint32_t firstLevel{}, levels{}, firstLayer{}, layers{};
    std::optional<TextureTarget> target;
    std::optional<TextureFormat> format;
    std::optional<TextureSwizzle> swizzle;
};
struct TextureRegion {
    uint32_t x{}, y{}, z{}, width{}, height{1}, depth{1};
    uint32_t level{}; // local mip within the view, z is a local layer or a 3D slice
};
struct TextureInfo;
using Texture = std::shared_ptr<const TextureInfo>;

Status nvnTextureBuilderSetDefaults(TextureBuilder&);
Status nvnTextureBuilderSetDevice(TextureBuilder&, const Device&);
Status nvnTextureBuilderSetStorage(TextureBuilder&, const MemoryPool&, size_t offset);
Status nvnTextureBuilderSetFlags(TextureBuilder&, TextureFlags flags);
Status nvnTextureBuilderSetTarget(TextureBuilder&, TextureTarget target);
Status nvnTextureBuilderSetWidth(TextureBuilder&, uint32_t width);
Status nvnTextureBuilderSetHeight(TextureBuilder&, uint32_t height);
Status nvnTextureBuilderSetDepth(TextureBuilder&, uint32_t depth);
Status nvnTextureBuilderSetLevels(TextureBuilder&, uint32_t levels);
Status nvnTextureBuilderSetFormat(TextureBuilder&, TextureFormat format);
Status nvnTextureBuilderSetSamples(TextureBuilder&, uint32_t samples);
Status nvnTextureBuilderSetSwizzle(TextureBuilder&, TextureSwizzle swizzle);
Status nvnTextureBuilderSetStride(TextureBuilder&, size_t stride);
Status nvnTextureBuilderSetSize1D(TextureBuilder&, uint32_t width);
Status nvnTextureBuilderSetSize2D(TextureBuilder&, uint32_t width, uint32_t height);
Status nvnTextureBuilderSetSize3D(TextureBuilder&, uint32_t width, uint32_t height, uint32_t depth);
Status nvnTextureBuilderGetDevice(const TextureBuilder&, Device& out);
Status nvnTextureBuilderGetMemoryPool(const TextureBuilder&, MemoryPool& out);
Status nvnTextureBuilderGetMemoryOffset(const TextureBuilder&, size_t& out);
Status nvnTextureBuilderGetFlags(const TextureBuilder&, TextureFlags& out);
Status nvnTextureBuilderGetTarget(const TextureBuilder&, TextureTarget& out);
Status nvnTextureBuilderGetWidth(const TextureBuilder&, uint32_t& out);
Status nvnTextureBuilderGetHeight(const TextureBuilder&, uint32_t& out);
Status nvnTextureBuilderGetDepth(const TextureBuilder&, uint32_t& out);
Status nvnTextureBuilderGetLevels(const TextureBuilder&, uint32_t& out);
Status nvnTextureBuilderGetFormat(const TextureBuilder&, TextureFormat& out);
Status nvnTextureBuilderGetSamples(const TextureBuilder&, uint32_t& out);
Status nvnTextureBuilderGetSwizzle(const TextureBuilder&, TextureSwizzle& out);
Status nvnTextureBuilderGetStride(const TextureBuilder&, size_t& out);
Status nvnTextureBuilderGetStorageAlignment(const TextureBuilder&, size_t& out);
Status nvnTextureBuilderGetStorageSize(const TextureBuilder&, size_t& out);
Status nvnTextureBuilderGetViewOffset(const TextureBuilder&, const TextureView&, size_t& out);

Status nvnTextureViewSetDefaults(TextureView&);
Status nvnTextureViewSetLevels(TextureView&, uint32_t first, uint32_t count);
Status nvnTextureViewSetLayers(TextureView&, uint32_t first, uint32_t count);
Status nvnTextureViewSetTarget(TextureView&, TextureTarget);
Status nvnTextureViewSetFormat(TextureView&, TextureFormat);
Status nvnTextureViewSetSwizzle(TextureView&, TextureSwizzle);
Status nvnTextureViewGetLevels(const TextureView&, uint32_t& first, uint32_t& count);
Status nvnTextureViewGetLayers(const TextureView&, uint32_t& first, uint32_t& count);
Status nvnTextureViewGetTarget(const TextureView&, std::optional<TextureTarget>& out);
Status nvnTextureViewGetFormat(const TextureView&, std::optional<TextureFormat>& out);
Status nvnTextureViewGetSwizzle(const TextureView&, std::optional<TextureSwizzle>& out);
Status nvnTextureViewCompare(const TextureView&, const TextureView&, bool& equal);

Status nvnTextureInitialize(Texture&, const TextureBuilder&);
Status nvnTextureFinalize(Texture&);
Status nvnTextureSetDebugLabel(const Texture&, std::string_view);
Status nvnTextureGetDebugID(const Texture&, uint64_t& out);
Status nvnTextureGetMemoryPool(const Texture&, MemoryPool& out);
Status nvnTextureGetMemoryOffset(const Texture&, size_t& out);
Status nvnTextureGetStorageSize(const Texture&, size_t& out);
Status nvnTextureGetTextureAddress(const Texture&, Address& out);
Status nvnTextureGetViewOffset(const Texture&, const TextureView&, size_t& out);
Status nvnTextureGetFlags(const Texture&, TextureFlags& out);
Status nvnTextureGetTarget(const Texture&, TextureTarget& out);
Status nvnTextureGetWidth(const Texture&, uint32_t& out);
Status nvnTextureGetHeight(const Texture&, uint32_t& out);
Status nvnTextureGetDepth(const Texture&, uint32_t& out);
Status nvnTextureGetLevels(const Texture&, uint32_t& out);
Status nvnTextureGetFormat(const Texture&, TextureFormat& out);
Status nvnTextureGetSamples(const Texture&, uint32_t& out);
Status nvnTextureGetSwizzle(const Texture&, TextureSwizzle& out);
Status nvnTextureGetStride(const Texture&, size_t& out);
Status nvnTextureCompare(const Texture&, const Texture&, bool& equal);

// Pitches are bytes. Zero picks a tight pitch. Supply the host capacity,
// including any gaps between the first and last addressed texels.
Status nvnTextureWriteTexels(const Texture&, const TextureView&, const TextureRegion&,
                             const void* src, size_t capacity);
Status nvnTextureWriteTexelsStrided(const Texture&, const TextureView&, const TextureRegion&,
                                    const void* src, size_t capacity, size_t rowPitch, size_t slicePitch);
Status nvnTextureReadTexels(const Texture&, const TextureView&, const TextureRegion&,
                            void* dst, size_t capacity);
Status nvnTextureReadTexelsStrided(const Texture&, const TextureView&, const TextureRegion&,
                                   void* dst, size_t capacity, size_t rowPitch, size_t slicePitch);
Status nvnTextureFlushTexels(const Texture&, const TextureView&, const TextureRegion&);
Status nvnTextureInvalidateTexels(const Texture&, const TextureView&, const TextureRegion&);
} // namespace nvn2maleoon::api
