// SPDX-License-Identifier: MIT
#pragma once

#include <nvn2maleoon/device.hpp>
#include <nvn2maleoon/state.hpp>
#include <array>
#include <cstdint>
#include <variant>

namespace nvn2maleoon::api {

// Immutable host descriptors. A native sampler must be supplied separately
// by the host before image/sampler bindings are submitted to the renderer.
enum class SamplerMinFilter : std::uint32_t {
    nearest, linear, nearestMipmapNearest, linearMipmapNearest,
    nearestMipmapLinear, linearMipmapLinear
};
enum class SamplerMagFilter : std::uint32_t { nearest, linear };
enum class SamplerWrapMode : std::uint32_t {
    repeat, mirroredRepeat, clampToEdge, clampToBorder, mirrorClampToEdge
};
enum class SamplerCompareMode : std::uint32_t { disabled, reference };
enum class SamplerReductionFilter : std::uint32_t { weightedAverage, minimum, maximum };

using SamplerColor = std::array<float, 4>;
using SamplerColori = std::array<std::int32_t, 4>;
using SamplerColorui = std::array<std::uint32_t, 4>;
using SamplerBorderColor = std::variant<SamplerColor, SamplerColori, SamplerColorui>;

struct SamplerDescriptor {
    SamplerMinFilter minFilter{SamplerMinFilter::nearest};
    SamplerMagFilter magFilter{SamplerMagFilter::nearest};
    SamplerWrapMode wrapS{SamplerWrapMode::repeat}, wrapT{SamplerWrapMode::repeat},
                    wrapR{SamplerWrapMode::repeat};
    float minLod{}, maxLod{1000.0f}, lodBias{};
    SamplerCompareMode compareMode{SamplerCompareMode::disabled};
    CompareFunc compareFunc{CompareFunc::lessEqual};
    SamplerBorderColor border{SamplerColor{}};
    float maxAnisotropy{1.0f};
    SamplerReductionFilter reduction{SamplerReductionFilter::weightedAverage};
    float lodSnap{};
};
struct SamplerBuilder {
    std::weak_ptr<const DeviceContext> device;
    SamplerDescriptor descriptor{};
};
struct SamplerInfo {
    const Device device;
    const SamplerDescriptor descriptor;
    const std::uint64_t id;
    mutable std::string label;
    SamplerInfo(Device owner, const SamplerDescriptor& value, std::uint64_t debugId) :
        device(std::move(owner)), descriptor(value), id(debugId) {}
};
using Sampler = std::shared_ptr<const SamplerInfo>;

Status nvnSamplerBuilderSetDefaults(SamplerBuilder&);
Status nvnSamplerBuilderSetDevice(SamplerBuilder&, const Device&);
Status nvnSamplerBuilderSetMinMagFilter(SamplerBuilder&, SamplerMinFilter, SamplerMagFilter);
Status nvnSamplerBuilderSetWrapMode(SamplerBuilder&, SamplerWrapMode s,
                                    SamplerWrapMode t, SamplerWrapMode r);
Status nvnSamplerBuilderSetLodClamp(SamplerBuilder&, float minimum, float maximum);
Status nvnSamplerBuilderSetLodBias(SamplerBuilder&, float);
Status nvnSamplerBuilderSetCompare(SamplerBuilder&, SamplerCompareMode, CompareFunc);
Status nvnSamplerBuilderSetBorderColor(SamplerBuilder&, const SamplerColor&);
Status nvnSamplerBuilderSetBorderColori(SamplerBuilder&, const SamplerColori&);
Status nvnSamplerBuilderSetBorderColorui(SamplerBuilder&, const SamplerColorui&);
Status nvnSamplerBuilderSetMaxAnisotropy(SamplerBuilder&, float);
Status nvnSamplerBuilderSetReductionFilter(SamplerBuilder&, SamplerReductionFilter);
Status nvnSamplerBuilderSetLodSnap(SamplerBuilder&, float);

Status nvnSamplerBuilderGetDevice(const SamplerBuilder&, Device& out);
Status nvnSamplerBuilderGetMinMagFilter(const SamplerBuilder&, SamplerMinFilter&, SamplerMagFilter&);
Status nvnSamplerBuilderGetWrapMode(const SamplerBuilder&, SamplerWrapMode& s,
                                    SamplerWrapMode& t, SamplerWrapMode& r);
Status nvnSamplerBuilderGetLodClamp(const SamplerBuilder&, float& minimum, float& maximum);
Status nvnSamplerBuilderGetLodBias(const SamplerBuilder&, float&);
Status nvnSamplerBuilderGetCompare(const SamplerBuilder&, SamplerCompareMode&, CompareFunc&);
Status nvnSamplerBuilderGetBorderColor(const SamplerBuilder&, SamplerColor&);
Status nvnSamplerBuilderGetBorderColori(const SamplerBuilder&, SamplerColori&);
Status nvnSamplerBuilderGetBorderColorui(const SamplerBuilder&, SamplerColorui&);
Status nvnSamplerBuilderGetMaxAnisotropy(const SamplerBuilder&, float&);
Status nvnSamplerBuilderGetReductionFilter(const SamplerBuilder&, SamplerReductionFilter&);
Status nvnSamplerBuilderGetLodSnap(const SamplerBuilder&, float&);

Status nvnSamplerInitialize(Sampler&, const SamplerBuilder&);
Status nvnSamplerFinalize(Sampler&);
Status nvnSamplerSetDebugLabel(const Sampler&, std::string_view);
Status nvnSamplerGetMinMagFilter(const Sampler&, SamplerMinFilter&, SamplerMagFilter&);
Status nvnSamplerGetWrapMode(const Sampler&, SamplerWrapMode& s, SamplerWrapMode& t, SamplerWrapMode& r);
Status nvnSamplerGetLodClamp(const Sampler&, float& minimum, float& maximum);
Status nvnSamplerGetLodBias(const Sampler&, float&);
Status nvnSamplerGetCompare(const Sampler&, SamplerCompareMode&, CompareFunc&);
Status nvnSamplerGetBorderColor(const Sampler&, SamplerColor&);
Status nvnSamplerGetBorderColori(const Sampler&, SamplerColori&);
Status nvnSamplerGetBorderColorui(const Sampler&, SamplerColorui&);
Status nvnSamplerGetMaxAnisotropy(const Sampler&, float&);
Status nvnSamplerGetReductionFilter(const Sampler&, SamplerReductionFilter&);
// Compare the device and all descriptor values, including LOD snap and border
// color type. Debug IDs and labels are metadata and do not affect equality.
Status nvnSamplerCompare(const Sampler&, const Sampler&, bool& equal);
Status nvnSamplerGetDebugID(const Sampler&, std::uint64_t& out);

} // namespace nvn2maleoon::api
