// SPDX-License-Identifier: MIT
#include <nvn2maleoon/texture.hpp>
#include <algorithm>
#include <atomic>
#include <cstring>
#include <limits>

namespace nvn2maleoon::api {
namespace texture_detail {
struct Mip {
    uint32_t width{}, height{}, depth{};
    size_t offset{}, row{}, slice{};
};
struct Chain {
    Mip mip[32]{};
    size_t size{}, texel{};
};
} // namespace texture_detail

struct TextureInfo {
    const Address region;
    const TextureLayout layout;
    const texture_detail::Chain chain;
    const uint64_t id;
    mutable std::string label;
    TextureInfo(Address a, TextureLayout l, const texture_detail::Chain& c, uint64_t i)
        : region(std::move(a)), layout(l), chain(c), id(i) {}
};

namespace {
using texture_detail::Chain;
using texture_detail::Mip;
constexpr size_t maxSpan = static_cast<size_t>(std::numeric_limits<ptrdiff_t>::max());

bool multiply(size_t a, size_t b, size_t& out) {
    if (a && b > maxSpan / a) return false;
    out = a * b;
    return true;
}
bool add(size_t& a, size_t b) {
    if (a > maxSpan || b > maxSpan - a) return false;
    a += b;
    return true;
}
bool spanFits(const void* p, size_t size) {
    return p && size && size <= maxSpan &&
           size - 1 <= UINTPTR_MAX - reinterpret_cast<uintptr_t>(p);
}
size_t texelBytes(TextureFormat f) {
    switch (f) {
    case TextureFormat::R8: return 1;
    case TextureFormat::RG8: return 2;
    case TextureFormat::RGBA8:
    case TextureFormat::RGBA8Srgb:
    case TextureFormat::D32: return 4;
    default: return 0;
    }
}
bool rgba(TextureFormat f) {
    return f == TextureFormat::RGBA8 || f == TextureFormat::RGBA8Srgb;
}
bool validTarget(TextureTarget t) {
    return t == TextureTarget::OneD || t == TextureTarget::TwoD ||
           t == TextureTarget::ThreeD || t == TextureTarget::TwoDArray;
}
bool validFlags(TextureFlags f) {
    return f == TextureFlags::Linear || f == TextureFlags::LinearReadOnly;
}
bool permutation(const TextureSwizzle& order) {
    unsigned mask = 0;
    for (auto c : order) {
        unsigned slot = static_cast<unsigned>(c);
        if (slot >= 4) return false;
        mask |= 1u << slot;
    }
    return mask == 15;
}

bool supported(const TextureLayout& l) {
    return validTarget(l.target) && validFlags(l.flags) && texelBytes(l.format) &&
           l.samples == 1 && permutation(l.swizzle) && (rgba(l.format) || l.swizzle == identitySwizzle);
}

// Mips are stored level first, then slice, then row. Only the base level
// may have explicit row padding. Array layers never shrink with the mip.
Status buildChain(const TextureLayout& l, Chain& chain) {
    if (!supported(l)) return NX_MLN_UNSUPPORTED;
    chain.texel = texelBytes(l.format);
    if (!l.width || !l.height || !l.depth || !l.levels || l.levels > 32 ||
        (l.target == TextureTarget::OneD && (l.height != 1 || l.depth != 1)) ||
        (l.target == TextureTarget::TwoD && l.depth != 1)) return NX_MLN_BAD_ARGUMENT;
    uint32_t w = l.width, h = l.height, d = l.depth;
    const bool volume = l.target == TextureTarget::ThreeD;
    for (uint32_t i = 0; i < l.levels; ++i) {
        auto& m = chain.mip[i];
        m = {w,h,d,chain.size,0,0};
        if (!multiply(w,chain.texel,m.row)) return NX_MLN_BAD_ARGUMENT;
        if (!i && l.stride) {
            if (l.stride < m.row || l.stride % chain.texel) return NX_MLN_BAD_ARGUMENT;
            m.row = l.stride;
        }
        size_t bytes;
        if (!multiply(h,m.row,m.slice) || !multiply(d,m.slice,bytes) ||
            !add(chain.size,bytes)) return NX_MLN_BAD_ARGUMENT;
        if (w == 1 && h == 1 && (!volume || d == 1) && i+1 < l.levels) return NX_MLN_BAD_ARGUMENT;
        w = std::max(1u,w/2);
        h = std::max(1u,h/2);
        if (volume) d = std::max(1u,d/2);
    }
    return NX_MLN_OK;
}

struct Selection {
    Mip mip;
    TextureSwizzle order{};
};
Status select(const TextureLayout& l, const Chain& chain, const TextureView& v,
              uint32_t relativeLevel, Selection& out) {
    const bool array = l.target == TextureTarget::TwoDArray;
    const uint32_t layerCount = array ? l.depth : 1;
    if (v.firstLevel >= l.levels || v.firstLayer >= layerCount) return NX_MLN_BAD_ARGUMENT;
    const auto levels = v.levels ? v.levels : l.levels-v.firstLevel;
    const auto layers = v.layers ? v.layers : layerCount-v.firstLayer;
    if (levels > l.levels-v.firstLevel || relativeLevel >= levels ||
        layers > layerCount-v.firstLayer) return NX_MLN_BAD_ARGUMENT;
    const auto target = v.target.value_or(l.target);
    if (target != l.target && !(array && target == TextureTarget::TwoD && layers == 1))
        return NX_MLN_UNSUPPORTED;
    const auto fmt = v.format.value_or(l.format);
    if (fmt != l.format && !(rgba(fmt) && rgba(l.format))) return NX_MLN_UNSUPPORTED;
    out.order = v.swizzle.value_or(l.swizzle);
    if (!permutation(out.order) || (!rgba(fmt) && out.order != identitySwizzle))
        return NX_MLN_UNSUPPORTED;
    out.mip = chain.mip[v.firstLevel+relativeLevel];
    if (array) {
        // The full array was bounded in buildChain, including the last
        // slice of each level. This product is a subset of that size.
        out.mip.offset += v.firstLayer * out.mip.slice;
        out.mip.depth = layers;
    }
    return NX_MLN_OK;
}

struct Transfer {
    size_t offset{}, row{}, slice{}, bytes{};
    uint32_t rows{}, slices{};
    TextureSwizzle order{};
};
Status transferPlan(const TextureInfo& t, const TextureView& v, const TextureRegion& r,
                    Transfer& plan) {
    Selection selected{};
    auto rc = select(t.layout,t.chain,v,r.level,selected);
    if (rc != NX_MLN_OK) return rc;
    const auto& m = selected.mip;
    if (!detail::inside(m.width,r.x,r.width) || !detail::inside(m.height,r.y,r.height) ||
        !detail::inside(m.depth,r.z,r.depth)) return NX_MLN_BAD_ARGUMENT;
    // Every term is bounded by this mip's checked allocation, and the
    // final pool-relative offset is bounded by the texture's Address.
    const size_t offset = t.region.offset + m.offset + r.z*m.slice + r.y*m.row + r.x*t.chain.texel;
    plan = {offset,m.row,m.slice,r.width*t.chain.texel,r.height,r.depth,selected.order};
    return NX_MLN_OK;
}

Status maintain(const TextureInfo& t, const Transfer& p, CacheAction op) {
    const auto& pool = t.region.pool;
    if (pool->flags == PoolFlags::Coherent) return NX_MLN_OK;
    const auto sync = op == CacheAction::Flush ? nvnMemoryPoolFlushMappedRange :
                                                  nvnMemoryPoolInvalidateMappedRange;
    // Coalesce only physically adjacent touched rows/slices. In particular
    // never invalidate untouched mapped padding or adjacent array layers.
    if (p.row == p.bytes && p.row*p.rows == p.slice)
        return sync(pool,p.offset,p.slice*p.slices);
    for (uint32_t z = 0; z < p.slices; ++z) {
        const size_t base = p.offset + z*p.slice;
        if (p.row == p.bytes) {
            auto rc = sync(pool,base,p.bytes*p.rows);
            if (rc != NX_MLN_OK) return rc;
            continue;
        }
        for (uint32_t y = 0; y < p.rows; ++y) {
            auto rc = sync(pool,base+y*p.row,p.bytes);
            if (rc != NX_MLN_OK) return rc;
        }
    }
    return NX_MLN_OK;
}

Status syncRegion(Texture t, const TextureView& v, const TextureRegion& r, CacheAction op) {
    if (!t) return NX_MLN_BAD_STATE;
    Transfer plan{};
    auto rc = transferPlan(*t,v,r,plan);
    return rc == NX_MLN_OK ? maintain(*t,plan,op) : rc;
}

// A pitched buffer only needs bytes through its last texel. Unused row
// and slice tails need no storage. Validate everything before callbacks.
bool hostSpan(const Transfer& p, size_t& row, size_t& slice, size_t& needed) {
    if (row > maxSpan || slice > maxSpan) return false;
    if (!row) row = p.bytes;
    size_t image;
    if (row < p.bytes || !multiply(row,p.rows-1,image) || !add(image,p.bytes)) return false;
    if (!slice && p.slices > 1 && !multiply(row,p.rows,slice)) return false;
    if (!slice) slice = image;
    return slice >= image && multiply(slice,p.slices-1,needed) && add(needed,image);
}
bool overlap(const void* x, size_t nx, const void* y, size_t ny) {
    auto a = reinterpret_cast<uintptr_t>(x);
    auto b = reinterpret_cast<uintptr_t>(y);
    return a <= b ? b-a < nx : a-b < ny;
}

// Copy the strong reference and all view data before invoking any cache
// callback. A callback cannot finalize the object out from under us.
Status transfer(Texture t, const TextureView& v, const TextureRegion& r,
                const void* source, void* destination, size_t capacity,
                size_t rowPitch, size_t slicePitch) {
    if (!t) return NX_MLN_BAD_STATE;
    if (!source && !destination) return NX_MLN_BAD_ARGUMENT;
    if (source && t->layout.flags == TextureFlags::LinearReadOnly) return NX_MLN_BAD_STATE;
    Transfer p{};
    auto rc = transferPlan(*t,v,r,p);
    if (rc != NX_MLN_OK) return rc;
    size_t needed;
    const void* host = source ? source : destination;
    if (!hostSpan(p,rowPitch,slicePitch,needed) || needed > capacity || !spanFits(host,needed))
        return NX_MLN_BAD_ARGUMENT;
    auto* base = static_cast<uint8_t*>(t->region.pool->mapping.bytes);
    if (overlap(host,needed,base+t->region.offset,t->region.size)) return NX_MLN_BAD_ARGUMENT;
    if (destination) {
        rc = maintain(*t,p,CacheAction::Invalidate);
        if (rc != NX_MLN_OK) return rc;
    }
    for (uint32_t z = 0; z < p.slices; ++z) {
        for (uint32_t y = 0; y < p.rows; ++y) {
            auto* raw = base + p.offset + z*p.slice + y*p.row;
            const size_t hostOffset = z*slicePitch + y*rowPitch;
            const auto* src = source ? static_cast<const uint8_t*>(source)+hostOffset : raw;
            auto* dst = destination ? static_cast<uint8_t*>(destination)+hostOffset : raw;
            if (p.order == identitySwizzle) {
                std::memcpy(dst,src,p.bytes);
                continue;
            }
            for (size_t x = 0; x < p.bytes; x += 4) {
                for (unsigned k = 0; k < 4; ++k) {
                    const auto physical = static_cast<unsigned>(p.order[k]);
                    if (source) dst[x+physical] = src[x+k];
                    else dst[x+k] = src[x+physical];
                }
            }
        }
    }
    return source ? maintain(*t,p,CacheAction::Flush) : NX_MLN_OK;
}
} // namespace

Status nvnTextureBuilderSetDefaults(TextureBuilder& b) {
    b = {};
    return NX_MLN_OK;
}
Status nvnTextureBuilderSetDevice(TextureBuilder& b, const Device& d) {
    if (!d) return NX_MLN_BAD_ARGUMENT;
    b.device = d;
    return NX_MLN_OK;
}
Status nvnTextureBuilderSetStorage(TextureBuilder& b, const MemoryPool& pool, size_t offset) {
    if (!pool || offset >= pool->mapping.size) return NX_MLN_BAD_ARGUMENT;
    b.pool = pool;
    b.offset = offset;
    return NX_MLN_OK;
}
Status nvnTextureBuilderSetFlags(TextureBuilder& b, TextureFlags flags) {
    if (!validFlags(flags)) return NX_MLN_UNSUPPORTED;
    b.layout.flags = flags;
    return NX_MLN_OK;
}
Status nvnTextureBuilderSetTarget(TextureBuilder& b, TextureTarget target) {
    if (!validTarget(target)) return NX_MLN_UNSUPPORTED;
    b.layout.target = target;
    return NX_MLN_OK;
}
Status nvnTextureBuilderSetWidth(TextureBuilder& b, uint32_t value) {
    if (!value) return NX_MLN_BAD_ARGUMENT;
    b.layout.width = value;
    return NX_MLN_OK;
}
Status nvnTextureBuilderSetHeight(TextureBuilder& b, uint32_t value) {
    if (!value) return NX_MLN_BAD_ARGUMENT;
    b.layout.height = value;
    return NX_MLN_OK;
}
Status nvnTextureBuilderSetDepth(TextureBuilder& b, uint32_t value) {
    if (!value) return NX_MLN_BAD_ARGUMENT;
    b.layout.depth = value;
    return NX_MLN_OK;
}
Status nvnTextureBuilderSetLevels(TextureBuilder& b, uint32_t value) {
    if (!value || value > 32) return NX_MLN_BAD_ARGUMENT;
    b.layout.levels = value;
    return NX_MLN_OK;
}
Status nvnTextureBuilderSetFormat(TextureBuilder& b, TextureFormat format) {
    if (!texelBytes(format)) return NX_MLN_UNSUPPORTED;
    b.layout.format = format;
    return NX_MLN_OK;
}
Status nvnTextureBuilderSetSamples(TextureBuilder& b, uint32_t samples) {
    if (samples != 1) return NX_MLN_UNSUPPORTED;
    b.layout.samples = samples;
    return NX_MLN_OK;
}
Status nvnTextureBuilderSetSwizzle(TextureBuilder& b, TextureSwizzle order) {
    if (!permutation(order)) return NX_MLN_UNSUPPORTED;
    b.layout.swizzle = order;
    return NX_MLN_OK;
}
Status nvnTextureBuilderSetStride(TextureBuilder& b, size_t stride) {
    if (stride > maxSpan) return NX_MLN_BAD_ARGUMENT;
    b.layout.stride = stride;
    return NX_MLN_OK;
}
Status nvnTextureBuilderSetSize1D(TextureBuilder& b, uint32_t w) {
    return nvnTextureBuilderSetSize3D(b,w,1,1);
}
Status nvnTextureBuilderSetSize2D(TextureBuilder& b, uint32_t w, uint32_t h) {
    return nvnTextureBuilderSetSize3D(b,w,h,1);
}
Status nvnTextureBuilderSetSize3D(TextureBuilder& b, uint32_t w, uint32_t h, uint32_t d) {
    if (!w || !h || !d) return NX_MLN_BAD_ARGUMENT;
    b.layout.width = w;
    b.layout.height = h;
    b.layout.depth = d;
    return NX_MLN_OK;
}
Status nvnTextureBuilderGetDevice(const TextureBuilder& b, Device& out) {
    auto value = b.device.lock();
    if (!value) return NX_MLN_BAD_STATE;
    out = std::move(value);
    return NX_MLN_OK;
}
Status nvnTextureBuilderGetMemoryPool(const TextureBuilder& b, MemoryPool& out) {
    auto value = b.pool.lock();
    if (!value) return NX_MLN_BAD_STATE;
    out = std::move(value);
    return NX_MLN_OK;
}
Status nvnTextureBuilderGetMemoryOffset(const TextureBuilder& b, size_t& out) {
    out = b.offset;
    return NX_MLN_OK;
}
Status nvnTextureBuilderGetFlags(const TextureBuilder& b, TextureFlags& out) {
    out = b.layout.flags;
    return NX_MLN_OK;
}
Status nvnTextureBuilderGetTarget(const TextureBuilder& b, TextureTarget& out) {
    out = b.layout.target;
    return NX_MLN_OK;
}
Status nvnTextureBuilderGetWidth(const TextureBuilder& b, uint32_t& out) {
    out = b.layout.width;
    return NX_MLN_OK;
}
Status nvnTextureBuilderGetHeight(const TextureBuilder& b, uint32_t& out) {
    out = b.layout.height;
    return NX_MLN_OK;
}
Status nvnTextureBuilderGetDepth(const TextureBuilder& b, uint32_t& out) {
    out = b.layout.depth;
    return NX_MLN_OK;
}
Status nvnTextureBuilderGetLevels(const TextureBuilder& b, uint32_t& out) {
    out = b.layout.levels;
    return NX_MLN_OK;
}
Status nvnTextureBuilderGetFormat(const TextureBuilder& b, TextureFormat& out) {
    out = b.layout.format;
    return NX_MLN_OK;
}
Status nvnTextureBuilderGetSamples(const TextureBuilder& b, uint32_t& out) {
    out = b.layout.samples;
    return NX_MLN_OK;
}
Status nvnTextureBuilderGetSwizzle(const TextureBuilder& b, TextureSwizzle& out) {
    out = b.layout.swizzle;
    return NX_MLN_OK;
}
Status nvnTextureBuilderGetStride(const TextureBuilder& b, size_t& out) {
    out = b.layout.stride;
    return NX_MLN_OK;
}
Status nvnTextureBuilderGetStorageAlignment(const TextureBuilder& b, size_t& out) {
    if (!supported(b.layout)) return NX_MLN_UNSUPPORTED;
    out = texelBytes(b.layout.format);
    return NX_MLN_OK;
}
Status nvnTextureBuilderGetStorageSize(const TextureBuilder& b, size_t& out) {
    Chain chain{};
    auto rc = buildChain(b.layout,chain);
    if (rc == NX_MLN_OK) out = chain.size;
    return rc;
}
Status nvnTextureBuilderGetViewOffset(const TextureBuilder& b, const TextureView& view, size_t& out) {
    Chain chain{};
    auto rc = buildChain(b.layout,chain);
    if (rc != NX_MLN_OK) return rc;
    Selection choice{};
    rc = select(b.layout,chain,view,0,choice);
    if (rc == NX_MLN_OK) out = choice.mip.offset;
    return rc;
}

Status nvnTextureViewSetDefaults(TextureView& v) {
    v = {};
    return NX_MLN_OK;
}
Status nvnTextureViewSetLevels(TextureView& v, uint32_t first, uint32_t count) {
    if (!count || first >= 32 || count > 32-first) return NX_MLN_BAD_ARGUMENT;
    v.firstLevel = first;
    v.levels = count;
    return NX_MLN_OK;
}
Status nvnTextureViewSetLayers(TextureView& v, uint32_t first, uint32_t count) {
    if (!count || count > UINT32_MAX-first) return NX_MLN_BAD_ARGUMENT;
    v.firstLayer = first;
    v.layers = count;
    return NX_MLN_OK;
}
Status nvnTextureViewSetTarget(TextureView& v, TextureTarget target) {
    if (!validTarget(target)) return NX_MLN_UNSUPPORTED;
    v.target = target;
    return NX_MLN_OK;
}
Status nvnTextureViewSetFormat(TextureView& v, TextureFormat format) {
    if (!texelBytes(format)) return NX_MLN_UNSUPPORTED;
    v.format = format;
    return NX_MLN_OK;
}
Status nvnTextureViewSetSwizzle(TextureView& v, TextureSwizzle order) {
    if (!permutation(order)) return NX_MLN_UNSUPPORTED;
    v.swizzle = order;
    return NX_MLN_OK;
}
Status nvnTextureViewGetLevels(const TextureView& v, uint32_t& first, uint32_t& count) {
    first = v.firstLevel;
    count = v.levels;
    return NX_MLN_OK;
}
Status nvnTextureViewGetLayers(const TextureView& v, uint32_t& first, uint32_t& count) {
    first = v.firstLayer;
    count = v.layers;
    return NX_MLN_OK;
}
Status nvnTextureViewGetTarget(const TextureView& v, std::optional<TextureTarget>& out) {
    out = v.target;
    return NX_MLN_OK;
}
Status nvnTextureViewGetFormat(const TextureView& v, std::optional<TextureFormat>& out) {
    out = v.format;
    return NX_MLN_OK;
}
Status nvnTextureViewGetSwizzle(const TextureView& v, std::optional<TextureSwizzle>& out) {
    out = v.swizzle;
    return NX_MLN_OK;
}
Status nvnTextureViewCompare(const TextureView& a, const TextureView& b, bool& equal) {
    equal = a.firstLevel == b.firstLevel && a.levels == b.levels &&
            a.firstLayer == b.firstLayer && a.layers == b.layers &&
            a.target == b.target && a.format == b.format && a.swizzle == b.swizzle;
    return NX_MLN_OK;
}

Status nvnTextureInitialize(Texture& out, const TextureBuilder& b) {
    if (out) return NX_MLN_BAD_STATE;
    auto pool = b.pool.lock();
    if (!pool || !pool->device || pool->device != b.device.lock()) return NX_MLN_BAD_STATE;
    Chain chain{};
    auto rc = buildChain(b.layout,chain);
    if (rc != NX_MLN_OK) return rc;
    if (b.offset % chain.texel || !detail::inside(pool->mapping.size,b.offset,chain.size) ||
        !spanFits(pool->mapping.bytes,b.offset+chain.size)) return NX_MLN_BAD_ARGUMENT;
    static std::atomic<uint64_t> next{1};
    auto id = next.load(std::memory_order_relaxed);
    do {
        if (!id) return NX_MLN_NO_MEMORY;
    } while (!next.compare_exchange_weak(id,id+1,std::memory_order_relaxed));
    auto layout = b.layout;
    layout.stride = chain.mip[0].row;
    return detail::create(out,Address{std::move(pool),b.offset,chain.size},layout,chain,id);
}
Status nvnTextureFinalize(Texture& t) { return detail::release(t); }
Status nvnTextureSetDebugLabel(const Texture& t, std::string_view text) {
    return detail::label(t,text);
}
Status nvnTextureGetDebugID(const Texture& t, uint64_t& out) {
    if (!t) return NX_MLN_BAD_STATE;
    out = t->id;
    return NX_MLN_OK;
}
Status nvnTextureGetMemoryPool(const Texture& t, MemoryPool& out) {
    if (!t) return NX_MLN_BAD_STATE;
    out = t->region.pool;
    return NX_MLN_OK;
}
Status nvnTextureGetMemoryOffset(const Texture& t, size_t& out) {
    if (!t) return NX_MLN_BAD_STATE;
    out = t->region.offset;
    return NX_MLN_OK;
}
Status nvnTextureGetStorageSize(const Texture& t, size_t& out) {
    if (!t) return NX_MLN_BAD_STATE;
    out = t->region.size;
    return NX_MLN_OK;
}
Status nvnTextureGetTextureAddress(const Texture& t, Address& out) {
    if (!t) return NX_MLN_BAD_STATE;
    out = t->region;
    return NX_MLN_OK;
}
Status nvnTextureGetViewOffset(const Texture& t, const TextureView& view, size_t& out) {
    if (!t) return NX_MLN_BAD_STATE;
    Selection choice{};
    const auto rc = select(t->layout,t->chain,view,0,choice);
    if (rc == NX_MLN_OK) out = choice.mip.offset;
    return rc;
}
Status nvnTextureGetFlags(const Texture& t, TextureFlags& out) {
    if (!t) return NX_MLN_BAD_STATE;
    out = t->layout.flags;
    return NX_MLN_OK;
}
Status nvnTextureGetTarget(const Texture& t, TextureTarget& out) {
    if (!t) return NX_MLN_BAD_STATE;
    out = t->layout.target;
    return NX_MLN_OK;
}
Status nvnTextureGetWidth(const Texture& t, uint32_t& out) {
    if (!t) return NX_MLN_BAD_STATE;
    out = t->layout.width;
    return NX_MLN_OK;
}
Status nvnTextureGetHeight(const Texture& t, uint32_t& out) {
    if (!t) return NX_MLN_BAD_STATE;
    out = t->layout.height;
    return NX_MLN_OK;
}
Status nvnTextureGetDepth(const Texture& t, uint32_t& out) {
    if (!t) return NX_MLN_BAD_STATE;
    out = t->layout.depth;
    return NX_MLN_OK;
}
Status nvnTextureGetLevels(const Texture& t, uint32_t& out) {
    if (!t) return NX_MLN_BAD_STATE;
    out = t->layout.levels;
    return NX_MLN_OK;
}
Status nvnTextureGetFormat(const Texture& t, TextureFormat& out) {
    if (!t) return NX_MLN_BAD_STATE;
    out = t->layout.format;
    return NX_MLN_OK;
}
Status nvnTextureGetSamples(const Texture& t, uint32_t& out) {
    if (!t) return NX_MLN_BAD_STATE;
    out = t->layout.samples;
    return NX_MLN_OK;
}
Status nvnTextureGetSwizzle(const Texture& t, TextureSwizzle& out) {
    if (!t) return NX_MLN_BAD_STATE;
    out = t->layout.swizzle;
    return NX_MLN_OK;
}
Status nvnTextureGetStride(const Texture& t, size_t& out) {
    if (!t) return NX_MLN_BAD_STATE;
    out = t->layout.stride;
    return NX_MLN_OK;
}
Status nvnTextureCompare(const Texture& a, const Texture& b, bool& equal) {
    if (!a || !b) return NX_MLN_BAD_STATE;
    const auto& x = a->layout;
    const auto& y = b->layout;
    equal = a->region.pool == b->region.pool && a->region.offset == b->region.offset &&
            x.target == y.target && x.format == y.format && x.flags == y.flags &&
            x.width == y.width && x.height == y.height && x.depth == y.depth &&
            x.levels == y.levels && x.samples == y.samples && x.swizzle == y.swizzle &&
            x.stride == y.stride;
    return NX_MLN_OK;
}

Status nvnTextureWriteTexels(const Texture& t, const TextureView& v, const TextureRegion& r,
                             const void* src, size_t capacity) {
    return transfer(t,v,r,src,nullptr,capacity,0,0);
}
Status nvnTextureWriteTexelsStrided(const Texture& t, const TextureView& v, const TextureRegion& r,
                                    const void* src, size_t capacity, size_t rowPitch, size_t slicePitch) {
    return transfer(t,v,r,src,nullptr,capacity,rowPitch,slicePitch);
}
Status nvnTextureReadTexels(const Texture& t, const TextureView& v, const TextureRegion& r,
                            void* dst, size_t capacity) {
    return transfer(t,v,r,nullptr,dst,capacity,0,0);
}
Status nvnTextureReadTexelsStrided(const Texture& t, const TextureView& v, const TextureRegion& r,
                                   void* dst, size_t capacity, size_t rowPitch, size_t slicePitch) {
    return transfer(t,v,r,nullptr,dst,capacity,rowPitch,slicePitch);
}
Status nvnTextureFlushTexels(const Texture& t, const TextureView& v, const TextureRegion& r) {
    return syncRegion(t,v,r,CacheAction::Flush);
}
Status nvnTextureInvalidateTexels(const Texture& t, const TextureView& v, const TextureRegion& r) {
    return syncRegion(t,v,r,CacheAction::Invalidate);
}
} // namespace nvn2maleoon::api
