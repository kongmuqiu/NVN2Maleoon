// SPDX-License-Identifier: MIT
#include <nvn2maleoon/sampler.hpp>
#include <atomic>
#include <cmath>

namespace nvn2maleoon::api {
namespace {

bool validFilters(SamplerMinFilter minFilter, SamplerMagFilter magFilter) noexcept {
    return minFilter <= SamplerMinFilter::linearMipmapLinear && magFilter <= SamplerMagFilter::linear;
}
bool validWrap(SamplerWrapMode s, SamplerWrapMode t, SamplerWrapMode r) noexcept {
    constexpr auto last = SamplerWrapMode::mirrorClampToEdge;
    return s <= last && t <= last && r <= last;
}
bool validClamp(float low, float high) noexcept {
    return std::isfinite(low) && std::isfinite(high) && low <= high;
}
bool validCompare(SamplerCompareMode mode, CompareFunc func) noexcept {
    return mode <= SamplerCompareMode::reference && func <= CompareFunc::never;
}
bool validBorder(const SamplerColor& color) noexcept {
    for (auto component : color) if (!std::isfinite(component)) return false;
    return true;
}
bool validAnisotropy(float value) noexcept { return std::isfinite(value) && value >= 1; }
bool validSnap(float value) noexcept { return std::isfinite(value) && value >= 0; }

bool valid(const SamplerDescriptor& d) noexcept {
    if (!validFilters(d.minFilter, d.magFilter) || !validWrap(d.wrapS, d.wrapT, d.wrapR) ||
        !validClamp(d.minLod, d.maxLod) || !std::isfinite(d.lodBias) ||
        !validCompare(d.compareMode, d.compareFunc) || !validAnisotropy(d.maxAnisotropy) ||
        d.reduction > SamplerReductionFilter::maximum || !validSnap(d.lodSnap) ||
        d.border.valueless_by_exception()) return false;
    const auto* color = std::get_if<SamplerColor>(&d.border);
    return !color || validBorder(*color);
}

bool sameDescriptor(const SamplerDescriptor& a, const SamplerDescriptor& b) noexcept {
    return a.minFilter == b.minFilter && a.magFilter == b.magFilter &&
           a.wrapS == b.wrapS && a.wrapT == b.wrapT && a.wrapR == b.wrapR &&
           a.minLod == b.minLod && a.maxLod == b.maxLod && a.lodBias == b.lodBias &&
           a.compareMode == b.compareMode && a.compareFunc == b.compareFunc &&
           a.border == b.border && a.maxAnisotropy == b.maxAnisotropy &&
           a.reduction == b.reduction && a.lodSnap == b.lodSnap;
}

const SamplerDescriptor* source(const Sampler& s) noexcept {
    return s && s->device && s->id ? &s->descriptor : nullptr;
}

template<class Color>
Status getBorder(const SamplerDescriptor* d, Color& out) noexcept {
    if (!d) return NX_MLN_BAD_STATE;
    if (!valid(*d)) return NX_MLN_BAD_ARGUMENT;
    const auto* value = std::get_if<Color>(&d->border);
    if (!value) return NX_MLN_BAD_STATE;
    out = *value;
    return NX_MLN_OK;
}

Status getMinMagFilter(const SamplerDescriptor* d, SamplerMinFilter& minFilter, SamplerMagFilter& magFilter) {
    if (!d) return NX_MLN_BAD_STATE;
    if (!valid(*d)) return NX_MLN_BAD_ARGUMENT;
    minFilter = d->minFilter;
    magFilter = d->magFilter;
    return NX_MLN_OK;
}
Status getWrapMode(const SamplerDescriptor* d, SamplerWrapMode& s, SamplerWrapMode& t, SamplerWrapMode& r) {
    if (!d) return NX_MLN_BAD_STATE;
    if (!valid(*d)) return NX_MLN_BAD_ARGUMENT;
    s = d->wrapS;
    t = d->wrapT;
    r = d->wrapR;
    return NX_MLN_OK;
}
Status getLodClamp(const SamplerDescriptor* d, float& minimum, float& maximum) {
    if (!d) return NX_MLN_BAD_STATE;
    if (!valid(*d)) return NX_MLN_BAD_ARGUMENT;
    minimum = d->minLod;
    maximum = d->maxLod;
    return NX_MLN_OK;
}
Status getCompare(const SamplerDescriptor* d, SamplerCompareMode& mode, CompareFunc& func) {
    if (!d) return NX_MLN_BAD_STATE;
    if (!valid(*d)) return NX_MLN_BAD_ARGUMENT;
    mode = d->compareMode;
    func = d->compareFunc;
    return NX_MLN_OK;
}

template<class T>
Status getField(const SamplerDescriptor* d, T SamplerDescriptor::* field, T& out) noexcept {
    if (!d) return NX_MLN_BAD_STATE;
    if (!valid(*d)) return NX_MLN_BAD_ARGUMENT;
    out = d->*field;
    return NX_MLN_OK;
}

std::uint64_t nextSamplerId() noexcept {
    static std::atomic<std::uint64_t> next{1};
    auto id = next.load(std::memory_order_relaxed);
    // Zero is the terminal exhausted state. Never recycle an old ID.
    while (id && !next.compare_exchange_weak(id, id + 1, std::memory_order_relaxed)) {}
    return id;
}
} // namespace

Status nvnSamplerBuilderSetDefaults(SamplerBuilder& b) {
    b = {};
    return NX_MLN_OK;
}
Status nvnSamplerBuilderSetDevice(SamplerBuilder& b, const Device& device) {
    if (!device) return NX_MLN_BAD_ARGUMENT;
    b.device = device;
    return NX_MLN_OK;
}
Status nvnSamplerBuilderSetMinMagFilter(SamplerBuilder& b, SamplerMinFilter minFilter,
                                       SamplerMagFilter magFilter) {
    if (!validFilters(minFilter, magFilter)) return NX_MLN_BAD_ARGUMENT;
    b.descriptor.minFilter = minFilter;
    b.descriptor.magFilter = magFilter;
    return NX_MLN_OK;
}
Status nvnSamplerBuilderSetWrapMode(SamplerBuilder& b, SamplerWrapMode s,
                                    SamplerWrapMode t, SamplerWrapMode r) {
    if (!validWrap(s, t, r)) return NX_MLN_BAD_ARGUMENT;
    b.descriptor.wrapS = s;
    b.descriptor.wrapT = t;
    b.descriptor.wrapR = r;
    return NX_MLN_OK;
}
Status nvnSamplerBuilderSetLodClamp(SamplerBuilder& b, float minimum, float maximum) {
    if (!validClamp(minimum, maximum)) return NX_MLN_BAD_ARGUMENT;
    b.descriptor.minLod = minimum;
    b.descriptor.maxLod = maximum;
    return NX_MLN_OK;
}
Status nvnSamplerBuilderSetLodBias(SamplerBuilder& b, float value) {
    if (!std::isfinite(value)) return NX_MLN_BAD_ARGUMENT;
    b.descriptor.lodBias = value;
    return NX_MLN_OK;
}
Status nvnSamplerBuilderSetCompare(SamplerBuilder& b, SamplerCompareMode mode, CompareFunc func) {
    if (!validCompare(mode, func)) return NX_MLN_BAD_ARGUMENT;
    b.descriptor.compareMode = mode;
    b.descriptor.compareFunc = func;
    return NX_MLN_OK;
}
Status nvnSamplerBuilderSetBorderColor(SamplerBuilder& b, const SamplerColor& color) {
    if (!validBorder(color)) return NX_MLN_BAD_ARGUMENT;
    b.descriptor.border = color;
    return NX_MLN_OK;
}
Status nvnSamplerBuilderSetBorderColori(SamplerBuilder& b, const SamplerColori& color) {
    b.descriptor.border = color;
    return NX_MLN_OK;
}
Status nvnSamplerBuilderSetBorderColorui(SamplerBuilder& b, const SamplerColorui& color) {
    b.descriptor.border = color;
    return NX_MLN_OK;
}
Status nvnSamplerBuilderSetMaxAnisotropy(SamplerBuilder& b, float value) {
    if (!validAnisotropy(value)) return NX_MLN_BAD_ARGUMENT;
    b.descriptor.maxAnisotropy = value;
    return NX_MLN_OK;
}
Status nvnSamplerBuilderSetReductionFilter(SamplerBuilder& b, SamplerReductionFilter value) {
    if (value > SamplerReductionFilter::maximum) return NX_MLN_BAD_ARGUMENT;
    b.descriptor.reduction = value;
    return NX_MLN_OK;
}
Status nvnSamplerBuilderSetLodSnap(SamplerBuilder& b, float value) {
    if (!validSnap(value)) return NX_MLN_BAD_ARGUMENT;
    b.descriptor.lodSnap = value;
    return NX_MLN_OK;
}

Status nvnSamplerBuilderGetDevice(const SamplerBuilder& b, Device& out) {
    auto device = b.device.lock();
    if (!device) return NX_MLN_BAD_STATE;
    out = std::move(device);
    return NX_MLN_OK;
}
Status nvnSamplerBuilderGetMinMagFilter(const SamplerBuilder& b, SamplerMinFilter& minFilter,
                                        SamplerMagFilter& magFilter) {
    return getMinMagFilter(&b.descriptor, minFilter, magFilter);
}
Status nvnSamplerBuilderGetWrapMode(const SamplerBuilder& b, SamplerWrapMode& s,
                                    SamplerWrapMode& t, SamplerWrapMode& r) {
    return getWrapMode(&b.descriptor, s, t, r);
}
Status nvnSamplerBuilderGetLodClamp(const SamplerBuilder& b, float& minimum, float& maximum) {
    return getLodClamp(&b.descriptor, minimum, maximum);
}
Status nvnSamplerBuilderGetLodBias(const SamplerBuilder& b, float& out) {
    return getField(&b.descriptor, &SamplerDescriptor::lodBias, out);
}
Status nvnSamplerBuilderGetCompare(const SamplerBuilder& b, SamplerCompareMode& mode, CompareFunc& func) {
    return getCompare(&b.descriptor, mode, func);
}
Status nvnSamplerBuilderGetBorderColor(const SamplerBuilder& b, SamplerColor& out) {
    return getBorder(&b.descriptor, out);
}
Status nvnSamplerBuilderGetBorderColori(const SamplerBuilder& b, SamplerColori& out) {
    return getBorder(&b.descriptor, out);
}
Status nvnSamplerBuilderGetBorderColorui(const SamplerBuilder& b, SamplerColorui& out) {
    return getBorder(&b.descriptor, out);
}
Status nvnSamplerBuilderGetMaxAnisotropy(const SamplerBuilder& b, float& out) {
    return getField(&b.descriptor, &SamplerDescriptor::maxAnisotropy, out);
}
Status nvnSamplerBuilderGetReductionFilter(const SamplerBuilder& b, SamplerReductionFilter& out) {
    return getField(&b.descriptor, &SamplerDescriptor::reduction, out);
}
Status nvnSamplerBuilderGetLodSnap(const SamplerBuilder& b, float& out) {
    return getField(&b.descriptor, &SamplerDescriptor::lodSnap, out);
}

Status nvnSamplerInitialize(Sampler& out, const SamplerBuilder& b) {
    if (out) return NX_MLN_BAD_STATE;
    auto device = b.device.lock();
    if (!device) return NX_MLN_BAD_STATE;
    if (!valid(b.descriptor)) return NX_MLN_BAD_ARGUMENT;
    const auto id = nextSamplerId();
    if (!id) return NX_MLN_NO_MEMORY;
    return detail::create(out, std::move(device), b.descriptor, id);
}
Status nvnSamplerFinalize(Sampler& handle) { return detail::release(handle); }
Status nvnSamplerSetDebugLabel(const Sampler& handle, std::string_view text) {
    if (!source(handle)) return NX_MLN_BAD_STATE;
    return detail::label(handle, text);
}
Status nvnSamplerGetMinMagFilter(const Sampler& handle, SamplerMinFilter& minFilter,
                                        SamplerMagFilter& magFilter) {
    return getMinMagFilter(source(handle), minFilter, magFilter);
}
Status nvnSamplerGetWrapMode(const Sampler& handle, SamplerWrapMode& s,
                                    SamplerWrapMode& t, SamplerWrapMode& r) {
    return getWrapMode(source(handle), s, t, r);
}
Status nvnSamplerGetLodClamp(const Sampler& handle, float& minimum, float& maximum) {
    return getLodClamp(source(handle), minimum, maximum);
}
Status nvnSamplerGetLodBias(const Sampler& handle, float& out) {
    return getField(source(handle), &SamplerDescriptor::lodBias, out);
}
Status nvnSamplerGetCompare(const Sampler& handle, SamplerCompareMode& mode, CompareFunc& func) {
    return getCompare(source(handle), mode, func);
}
Status nvnSamplerGetBorderColor(const Sampler& handle, SamplerColor& out) {
    return getBorder(source(handle), out);
}
Status nvnSamplerGetBorderColori(const Sampler& handle, SamplerColori& out) {
    return getBorder(source(handle), out);
}
Status nvnSamplerGetBorderColorui(const Sampler& handle, SamplerColorui& out) {
    return getBorder(source(handle), out);
}
Status nvnSamplerGetMaxAnisotropy(const Sampler& handle, float& out) {
    return getField(source(handle), &SamplerDescriptor::maxAnisotropy, out);
}
Status nvnSamplerGetReductionFilter(const Sampler& handle, SamplerReductionFilter& out) {
    return getField(source(handle), &SamplerDescriptor::reduction, out);
}
Status nvnSamplerCompare(const Sampler& a, const Sampler& b, bool& equal) {
    const auto* left = source(a);
    const auto* right = source(b);
    if (!left || !right) return NX_MLN_BAD_STATE;
    if (!valid(*left) || !valid(*right)) return NX_MLN_BAD_ARGUMENT;
    equal = a->device == b->device && sameDescriptor(*left, *right);
    return NX_MLN_OK;
}
Status nvnSamplerGetDebugID(const Sampler& handle, std::uint64_t& out) {
    if (!source(handle)) return NX_MLN_BAD_STATE;
    out = handle->id;
    return NX_MLN_OK;
}
} // namespace nvn2maleoon::api
