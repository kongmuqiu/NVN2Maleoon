// SPDX-License-Identifier: MIT
#include <nvn2maleoon/descriptors.hpp>
#include "api_check.hpp"
#include <algorithm>
#include <array>
#include <cstring>
#include <limits>
#include <iterator>
#include <vector>

namespace {
using namespace nvn2maleoon;
using namespace nvn2maleoon::api;
using Kind = DescriptorKind;
using Access = ImageAccess;
using Format = TextureFormat;
constexpr uint8_t guard = 0xb5;
constexpr DescriptorTableLayout textures{3,16,5,8};
constexpr DescriptorTableLayout samplers{3,8,8,8};

struct Cache {
    struct Call { CacheAction action; size_t offset, bytes; };
    std::vector<Call> log;
    size_t failAt{};
    static Status callback(void* user, CacheAction op, size_t offset, size_t size) {
        auto& c = *static_cast<Cache*>(user);
        c.log.push_back({op,offset,size});
        return c.log.size() == c.failAt ? NX_MLN_DRIVER_ERROR : NX_MLN_OK;
    }
    void expect(CacheAction op, size_t bytes, std::initializer_list<size_t> offsets) {
        CHECK(log.size() == offsets.size());
        size_t n = 0;
        for (auto offset : offsets) {
            auto e = log[n++];
            CHECK(e.action == op && e.offset == offset && e.bytes == bytes);
        }
        log.clear();
    }
};

struct Fixture {
    alignas(64) std::array<uint8_t,2048> bytes;
    Cache cache;
    NullBackend backend;
    Device d;
    MemoryPool memory;
    TexturePool tp;
    SamplerPool sp;

    MemoryPool mapped(size_t skip = 0) {
        MemoryPoolBuilder b;
        CHECK(nvnMemoryPoolBuilderSetDevice(b,d) == NX_MLN_OK);
        CHECK(nvnMemoryPoolBuilderSetStorage(b,{bytes.data()+skip,bytes.size()-skip,
                                                 Cache::callback,&cache}) == NX_MLN_OK);
        CHECK(nvnMemoryPoolBuilderSetFlags(b,PoolFlags::ExplicitCache) == NX_MLN_OK);
        MemoryPool pool;
        CHECK(nvnMemoryPoolInitialize(pool,b) == NX_MLN_OK);
        return pool;
    }
    Fixture() {
        bytes.fill(guard);
        CHECK(nvnDeviceInitialize(d,{},backend) == NX_MLN_OK);
        memory = mapped();
    }
    void tables() {
        OK(nvnTexturePoolInitialize(tp,memory,16,textures));
        OK(nvnSamplerPoolInitialize(sp,memory,64,samplers));
        CHECK(tp && sp);
    }
    Texture image(size_t offset, Format format = Format::RGBA8,
                  TextureFlags flags = TextureFlags::Linear) {
        TextureBuilder b;
        CHECK(nvnTextureBuilderSetDevice(b,d) == NX_MLN_OK);
        CHECK(nvnTextureBuilderSetStorage(b,memory,offset) == NX_MLN_OK);
        CHECK(nvnTextureBuilderSetFormat(b,format) == NX_MLN_OK);
        CHECK(nvnTextureBuilderSetFlags(b,flags) == NX_MLN_OK);
        CHECK(nvnTextureBuilderSetTarget(b,TextureTarget::TwoDArray) == NX_MLN_OK);
        CHECK(nvnTextureBuilderSetSize3D(b,8,4,2) == NX_MLN_OK);
        CHECK(nvnTextureBuilderSetLevels(b,3) == NX_MLN_OK);
        Texture t;
        CHECK(nvnTextureInitialize(t,b) == NX_MLN_OK);
        return t;
    }
    SamplerBuilder samplerBuilder(bool linear) {
        SamplerBuilder b;
        CHECK(nvnSamplerBuilderSetDevice(b,d) == NX_MLN_OK);
        if (linear) CHECK(nvnSamplerBuilderSetMinMagFilter(b,SamplerMinFilter::linear,
                                                        SamplerMagFilter::linear) == NX_MLN_OK);
        return b;
    }
    Sampler sampler(bool linear = false) {
        Sampler s;
        CHECK(nvnSamplerInitialize(s,samplerBuilder(linear)) == NX_MLN_OK);
        return s;
    }
    DescriptorSnapshot resolve(const DescriptorHandle& handle) {
        DescriptorSnapshot s;
        CHECK(resolveDescriptor(d,handle,s) == NX_MLN_OK && s);
        return s;
    }
    void expired(const DescriptorHandle& handle) {
        DescriptorSnapshot s;
        CHECK(resolveDescriptor(d,handle,s) == NX_MLN_BAD_STATE && !s);
    }
    ~Fixture() {
        if (tp) CHECK(nvnTexturePoolFinalize(tp) == NX_MLN_OK);
        if (sp) CHECK(nvnSamplerPoolFinalize(sp) == NX_MLN_OK);
        CHECK(nvnMemoryPoolFinalize(memory) == NX_MLN_OK);
        CHECK(nvnDeviceFinalize(d) == NX_MLN_OK);
    }
};

TextureView singleLayer() {
    TextureView v;
    CHECK(nvnTextureViewSetLayers(v,1,1) == NX_MLN_OK);
    CHECK(nvnTextureViewSetLevels(v,1,1) == NX_MLN_OK);
    CHECK(nvnTextureViewSetTarget(v,TextureTarget::TwoD) == NX_MLN_OK);
    return v;
}

void reservations() {
    Fixture f;
    TexturePool other;
    SamplerPool more;
    CHECK(nvnTexturePoolInitialize(other,{},16,textures) == NX_MLN_BAD_ARGUMENT);
    for (auto bad : {DescriptorTableLayout{0,16,8,8},DescriptorTableLayout{1,0,8,8},
                     DescriptorTableLayout{1,16,0,8},DescriptorTableLayout{1,16,17,8},
                     DescriptorTableLayout{1,16,8,0},DescriptorTableLayout{1,12,8,8},
                     DescriptorTableLayout{SIZE_MAX,16,8,8},DescriptorTableLayout{2,SIZE_MAX,1,1}}) {
        CHECK(nvnTexturePoolInitialize(other,f.memory,0,bad) == NX_MLN_BAD_ARGUMENT && !other);
    }
    CHECK(nvnSamplerPoolInitialize(more,f.memory,1,samplers) == NX_MLN_BAD_ARGUMENT);
    CHECK(nvnSamplerPoolInitialize(more,f.memory,2032,samplers) == NX_MLN_BAD_ARGUMENT);
    CHECK(nvnTexturePoolInitialize(other,f.memory,SIZE_MAX,textures) == NX_MLN_BAD_ARGUMENT);
    auto unaligned = f.mapped(1);
    CHECK(nvnTexturePoolInitialize(other,unaligned,0,textures) == NX_MLN_BAD_ARGUMENT);
    f.tables();
    CHECK(nvnTexturePoolInitialize(f.tp,f.memory,512,textures) == NX_MLN_BAD_STATE);
    CHECK(nvnTexturePoolInitialize(other,f.memory,56,textures) == NX_MLN_BUSY && !other);
    auto alias = f.mapped();
    CHECK(nvnSamplerPoolInitialize(more,alias,24,samplers) == NX_MLN_BUSY && !more);
    CHECK(nvnSamplerPoolInitialize(more,alias,2024,samplers) == NX_MLN_OK);
    CHECK(nvnSamplerPoolFinalize(more) == NX_MLN_OK);
    CHECK(nvnTexturePoolInitialize(other,alias,88,textures) == NX_MLN_OK);
    CHECK(nvnTexturePoolFinalize(other) == NX_MLN_OK);
    CHECK(nvnMemoryPoolFinalize(f.memory) == NX_MLN_BUSY);
    OK(nvnTexturePoolSetDebugLabel(f.tp,"host texture table"));
    OK(nvnSamplerPoolSetDebugLabel(f.sp,"host sampler table"));
    size_t number{};
    MemoryPool owner;
    OK(nvnTexturePoolGetMemoryPool(f.tp,owner));
    CHECK(owner == f.memory);
    owner.reset();
    OK(nvnTexturePoolGetMemoryOffset(f.tp,number));
    CHECK(number == 16);
    OK(nvnTexturePoolGetSize(f.tp,number));
    CHECK(number == 3);
    OK(nvnSamplerPoolGetMemoryPool(f.sp,owner));
    CHECK(owner == f.memory);
    OK(nvnSamplerPoolGetMemoryOffset(f.sp,number));
    CHECK(number == 64);
    OK(nvnSamplerPoolGetSize(f.sp,number));
    CHECK(number == 3);
    auto retained = f.tp;
    CHECK(nvnTexturePoolFinalize(f.tp) == NX_MLN_BUSY && retained == f.tp);
    retained.reset();
    OK(nvnTexturePoolFinalize(f.tp));
    CHECK(!f.tp && nvnTexturePoolFinalize(f.tp) == NX_MLN_BAD_STATE);
    OK(nvnSamplerPoolFinalize(f.sp));
    CHECK(!f.sp && nvnSamplerPoolFinalize(f.sp) == NX_MLN_BAD_STATE);
    CHECK(nvnTexturePoolSetDebugLabel(f.tp,"closed") == NX_MLN_BAD_STATE);
    CHECK(nvnSamplerPoolGetSize(f.sp,number) == NX_MLN_BAD_STATE && number == 3);
}

void keysAndSnapshots() {
    Fixture f;
    Fixture foreign;
    f.tables();
    foreign.tables();
    auto a = f.image(256);
    auto b = f.image(640);
    auto nearest = f.sampler();
    auto local = singleLayer();
    auto linear = f.samplerBuilder(true);
    OK(nvnTexturePoolRegisterTexture(f.tp,0,a,local));
    OK(nvnSamplerPoolRegisterSampler(f.sp,0,nearest));
    OK(nvnSamplerPoolRegisterSamplerBuilder(f.sp,1,linear));
    linear.descriptor.magFilter = SamplerMagFilter::nearest;
    local.firstLevel = 0;
    CHECK(nvnTextureFinalize(a) == NX_MLN_BUSY && nvnSamplerFinalize(nearest) == NX_MLN_BUSY);
    DescriptorHandle pair, tex, sam, fetch;
    OK(nvnDeviceGetTextureHandle(f.d,f.tp,0,f.sp,0,pair));
    OK(nvnDeviceGetSeparateTextureHandle(f.d,f.tp,0,tex));
    OK(nvnDeviceGetSeparateSamplerHandle(f.d,f.sp,1,sam));
    OK(nvnDeviceGetTexelFetchHandle(f.d,f.tp,0,fetch));
    auto held = f.resolve(pair);
    auto fetchBinding = f.resolve(fetch);
    CHECK(held->kind == Kind::Combined && held->texture == a && held->sampler == nearest);
    CHECK(held->view.firstLevel == 1 && held->view.levels == 1 && held->view.firstLayer == 1);
    CHECK(held->view.target == TextureTarget::TwoD && held->view.format == Format::RGBA8);
    CHECK(held->view.swizzle == identitySwizzle && held->view.layers == 1);
    CHECK(held->width == 4 && held->height == 2 && held->depth == 1 && held->viewOffset == 288);
    CHECK(f.resolve(tex)->kind == Kind::Texture && !f.resolve(tex)->sampler);
    CHECK(f.resolve(sam)->kind == Kind::Sampler && !f.resolve(sam)->texture);
    CHECK(f.resolve(sam)->sampler->descriptor.magFilter == SamplerMagFilter::linear);
    CHECK(fetchBinding->kind == Kind::TexelFetch && !fetchBinding->sampler);
    const uint8_t rgba[]{14,27,52,255};
    std::memcpy(f.bytes.data()+544,rgba,sizeof(rgba));
    uint8_t pixel[4]{};
    CHECK(readDescriptorTexel(fetchBinding,0,0,0,0,pixel,4) == NX_MLN_OK && !std::memcmp(pixel,rgba,4));
    f.cache.expect(CacheAction::Invalidate,4,{544});
    CHECK(readDescriptorTexel(held,0,0,0,0,pixel,4) == NX_MLN_BAD_STATE);
    CHECK(readDescriptorTexel(fetchBinding,4,0,0,0,pixel,4) == NX_MLN_BAD_ARGUMENT);
    CHECK(readDescriptorTexel(fetchBinding,0,0,0,1,pixel,4) == NX_MLN_BAD_ARGUMENT);

    DescriptorSnapshot none;
    CHECK(resolveDescriptor(foreign.d,pair,none) == NX_MLN_BAD_STATE && !none);
    CHECK(resolveDescriptor(f.d,tex,held) == NX_MLN_BAD_STATE && held->kind == Kind::Combined);
    CHECK(nvnDeviceGetTextureHandle(f.d,f.tp,0,foreign.sp,0,pair) == NX_MLN_BAD_STATE);
    CHECK(nvnDeviceGetTextureHandle(foreign.d,f.tp,0,f.sp,0,pair) == NX_MLN_BAD_STATE);
    CHECK(nvnDeviceGetImageHandle(f.d,f.tp,0,pair) == NX_MLN_BAD_STATE);
    CHECK(nvnDeviceGetSeparateTextureHandle(f.d,f.tp,2,pair) == NX_MLN_BAD_STATE);
    CHECK(nvnDeviceGetSeparateSamplerHandle(f.d,f.sp,3,pair) == NX_MLN_BAD_ARGUMENT);
    CHECK(nvnTexturePoolRegisterTexture(f.tp,0,foreign.image(256)) == NX_MLN_BAD_STATE);
    CHECK(nvnSamplerPoolRegisterSampler(f.sp,0,foreign.sampler()) == NX_MLN_BAD_STATE);
    CHECK(nvnSamplerPoolRegisterSamplerBuilder(f.sp,0,foreign.samplerBuilder(false)) == NX_MLN_BAD_STATE);
    CHECK(nvnTexturePoolRegisterTexture(f.tp,3,b) == NX_MLN_BAD_ARGUMENT);
    CHECK(nvnSamplerPoolRegisterSampler(f.sp,SIZE_MAX,nearest) == NX_MLN_BAD_ARGUMENT);
    CHECK(nvnTexturePoolRegisterTexture(f.tp,0,f.image(16)) == NX_MLN_BUSY);
    auto invalid = singleLayer();
    invalid.firstLevel = 3;
    CHECK(nvnTexturePoolRegisterTexture(f.tp,0,b,invalid) == NX_MLN_BAD_ARGUMENT);
    linear.descriptor.lodBias = std::numeric_limits<float>::infinity();
    CHECK(nvnSamplerPoolRegisterSamplerBuilder(f.sp,0,linear) == NX_MLN_BAD_ARGUMENT);
    CHECK(f.resolve(pair)->texture == a && f.resolve(pair)->sampler == nearest);

    // A successful re-registration changes identity even for equal values.
    OK(nvnSamplerPoolRegisterSampler(f.sp,0,nearest));
    f.expired(pair);
    CHECK(f.resolve(tex)->texture == a && f.resolve(sam)->sampler);
    OK(nvnDeviceGetTextureHandle(f.d,f.tp,0,f.sp,0,pair));
    OK(nvnTexturePoolRegisterTexture(f.tp,0,b));
    f.expired(pair);
    f.expired(tex);
    f.expired(fetch);
    CHECK(held->texture == a && held->sampler == nearest);
    OK(nvnDeviceGetSeparateTextureHandle(f.d,f.tp,0,tex));
    CHECK(f.resolve(tex)->texture == b && f.resolve(tex)->view.levels == 3 &&
          f.resolve(tex)->view.layers == 2 && f.resolve(tex)->depth == 2);
    OK(nvnTexturePoolFinalize(f.tp));
    OK(nvnSamplerPoolFinalize(f.sp));
    f.expired(sam);
    f.expired(tex);
    CHECK(nvnTextureFinalize(b) == NX_MLN_OK);
    CHECK(nvnTextureFinalize(a) == NX_MLN_BUSY && nvnSamplerFinalize(nearest) == NX_MLN_BUSY);
    CHECK(readDescriptorTexel(fetchBinding,0,0,0,0,pixel,4) == NX_MLN_OK && !std::memcmp(pixel,rgba,4));
    CHECK(nvnTexturePoolInitialize(f.tp,f.memory,256,textures) == NX_MLN_BUSY);
    held.reset();
    CHECK(nvnSamplerFinalize(nearest) == NX_MLN_OK);
    fetchBinding.reset();
    CHECK(nvnTextureFinalize(a) == NX_MLN_OK);
    OK(nvnTexturePoolInitialize(f.tp,f.memory,256,textures));
    f.expired(tex);
}

void storageAndDepth() {
    Fixture f;
    f.tables();
    auto color = f.image(256);
    auto readOnly = f.image(640,Format::RGBA8,TextureFlags::LinearReadOnly);
    auto depth = f.image(1024,Format::D32);
    auto compare = f.samplerBuilder(false);
    CHECK(nvnSamplerBuilderSetCompare(compare,SamplerCompareMode::reference,CompareFunc::lessEqual) == NX_MLN_OK);
    OK(nvnSamplerPoolRegisterSamplerBuilder(f.sp,0,compare));
    OK(nvnTexturePoolRegisterTexture(f.tp,0,color));
    DescriptorHandle combined;
    CHECK(nvnDeviceGetTextureHandle(f.d,f.tp,0,f.sp,0,combined) == NX_MLN_UNSUPPORTED);
    OK(nvnTexturePoolRegisterTexture(f.tp,0,depth,singleLayer()));
    OK(nvnDeviceGetTextureHandle(f.d,f.tp,0,f.sp,0,combined));
    auto pair = f.resolve(combined);
    CHECK(pair->view.format == Format::D32 && pair->sampler->descriptor.compareMode == SamplerCompareMode::reference);

    auto v = singleLayer();
    CHECK(nvnTexturePoolRegisterImage(f.tp,0,depth,v,Access::ReadOnly) == NX_MLN_UNSUPPORTED);
    CHECK(nvnTexturePoolRegisterImage(f.tp,0,color,{},Access::ReadWrite) == NX_MLN_UNSUPPORTED);
    CHECK(nvnTexturePoolRegisterImage(f.tp,0,color,v,static_cast<Access>(91)) == NX_MLN_UNSUPPORTED);
    CHECK(nvnTexturePoolRegisterImage(f.tp,0,readOnly,v,Access::WriteOnly) == NX_MLN_BAD_STATE);
    CHECK(f.resolve(combined)->texture == depth);
    OK(nvnTexturePoolRegisterImage(f.tp,0,color,v,Access::ReadWrite));
    OK(nvnTexturePoolRegisterImage(f.tp,1,readOnly,v,Access::ReadOnly));
    OK(nvnTexturePoolRegisterImage(f.tp,2,color,v,Access::WriteOnly));
    f.expired(combined);
    DescriptorHandle r, w, rw;
    OK(nvnDeviceGetImageHandle(f.d,f.tp,0,rw));
    OK(nvnDeviceGetImageHandle(f.d,f.tp,1,r));
    OK(nvnDeviceGetImageHandle(f.d,f.tp,2,w));
    auto image = f.resolve(rw);
    CHECK(image->kind == Kind::Image && image->access == Access::ReadWrite && image->texture == color);
    CHECK(nvnDeviceGetTexelFetchHandle(f.d,f.tp,0,rw) == NX_MLN_BAD_STATE);
    CHECK(nvnDeviceGetSeparateTextureHandle(f.d,f.tp,0,rw) == NX_MLN_BAD_STATE);
    CHECK(nvnDeviceGetTextureHandle(f.d,f.tp,0,f.sp,0,rw) == NX_MLN_BAD_STATE);
    CHECK(f.resolve(rw)->kind == Kind::Image);
    const TextureRegion row{1,1,0,2};
    const uint8_t src[]{1,2,3,4,5,6,7,8};
    uint8_t out[8]{};
    CHECK(writeDescriptorImage(f.resolve(r),row,src,8) == NX_MLN_BAD_STATE);
    CHECK(readDescriptorImage(f.resolve(w),row,out,8) == NX_MLN_BAD_STATE);
    CHECK(writeDescriptorImage(image,row,src,7) == NX_MLN_BAD_ARGUMENT);
    CHECK(writeDescriptorImage(pair,row,src,8) == NX_MLN_BAD_STATE);
    CHECK(f.cache.log.empty());
    CHECK(writeDescriptorImage(f.resolve(w),row,src,8) == NX_MLN_OK);
    f.cache.expect(CacheAction::Flush,8,{564});
    CHECK(!std::memcmp(f.bytes.data()+564,src,8) && f.bytes[563] == guard && f.bytes[572] == guard);
    CHECK(readDescriptorImage(image,row,out,8) == NX_MLN_OK && !std::memcmp(src,out,8));
    f.cache.expect(CacheAction::Invalidate,8,{564});
    CHECK(readDescriptorImage(f.resolve(r),row,out,8) == NX_MLN_OK);
    CHECK(std::all_of(std::begin(out),std::end(out),[](uint8_t x) { return x == guard; }));
    OK(nvnTexturePoolRegisterTexture(f.tp,0,readOnly));
    f.expired(rw);
    CHECK(writeDescriptorImage(image,row,src,8) == NX_MLN_OK);
}

// A deliberately application-specific summary record for this test.
// Every byte emitted here is selected by the host, independent of a GPU.
struct Encoder {
    TexturePool* textures{};
    SamplerPool* samplers{};
    size_t fail{SIZE_MAX}, calls{};
    static Status write(void* user, size_t slot, const DescriptorBinding& value,
                        void* target, size_t bytes) noexcept {
        auto& e = *static_cast<Encoder*>(user);
        ++e.calls;
        auto* p = static_cast<uint8_t*>(target);
        if (e.textures) {
            CHECK(bytes == 5 && value.texture && !value.sampler);
            CHECK(nvnTexturePoolRegisterTexture(*e.textures,slot,value.texture) == NX_MLN_BUSY);
            CHECK(nvnTexturePoolFinalize(*e.textures) == NX_MLN_BUSY);
            CHECK(nvnTexturePoolWriteDescriptorTableData(*e.textures,slot,1,{&e,write}) == NX_MLN_BUSY);
            p[0] = uint8_t(slot);
            p[1] = uint8_t(value.width);
            p[2] = uint8_t(value.height);
            p[3] = uint8_t(value.depth);
            p[4] = value.kind == Kind::Image ? 55 : 44;
        } else {
            CHECK(e.samplers && bytes == 8 && value.kind == Kind::Sampler && value.sampler);
            CHECK(nvnSamplerPoolRegisterSampler(*e.samplers,slot,value.sampler) == NX_MLN_BUSY);
            CHECK(nvnSamplerPoolFinalize(*e.samplers) == NX_MLN_BUSY);
            std::memset(p,value.sampler->descriptor.magFilter == SamplerMagFilter::linear ? 21 : 34,bytes);
        }
        return slot == e.fail ? NX_MLN_UNSUPPORTED : NX_MLN_OK;
    }
    DescriptorEncoder ops() { return {this,write}; }
};

void hostTable() {
    Fixture f;
    f.tables();
    auto a = f.image(256);
    auto s = f.sampler();
    OK(nvnTexturePoolRegisterTexture(f.tp,1,a));
    OK(nvnSamplerPoolRegisterSampler(f.sp,0,s));
    OK(nvnSamplerPoolRegisterSamplerBuilder(f.sp,1,f.samplerBuilder(true)));
    Encoder tex{&f.tp,nullptr}, sam{nullptr,&f.sp};
    const auto untouched = f.bytes;
    CHECK(nvnTexturePoolWriteDescriptorTableData(f.tp,1,1,{}) == NX_MLN_MISSING_API);
    CHECK(nvnTexturePoolWriteDescriptorTableData(f.tp,1,2,tex.ops()) == NX_MLN_BAD_STATE);
    CHECK(nvnSamplerPoolWriteDescriptorTableData(f.sp,0,0,sam.ops()) == NX_MLN_BAD_ARGUMENT);
    CHECK(nvnSamplerPoolWriteDescriptorTableData(f.sp,2,SIZE_MAX,sam.ops()) == NX_MLN_BAD_ARGUMENT);
    CHECK(nvnSamplerPoolWriteDescriptorTableData(f.sp,1,2,sam.ops()) == NX_MLN_BAD_STATE);
    CHECK(!sam.calls && !tex.calls && f.bytes == untouched);
    OK(nvnTexturePoolRegisterImage(f.tp,2,a,singleLayer(),Access::ReadOnly));
    tex.fail = 2;
    CHECK(nvnTexturePoolWriteDescriptorTableData(f.tp,1,2,tex.ops()) == NX_MLN_UNSUPPORTED);
    CHECK(tex.calls == 2 && f.bytes == untouched && f.cache.log.empty());
    tex.fail = SIZE_MAX;
    OK(nvnTexturePoolWriteDescriptorTableData(f.tp,1,2,tex.ops()));
    CHECK(tex.calls == 4);
    f.cache.expect(CacheAction::Flush,5,{32,48});
    const uint8_t first[]{1,8,4,2,44}, second[]{2,4,2,1,55};
    auto expected = untouched;
    std::memcpy(expected.data()+32,first,5);
    std::memcpy(expected.data()+48,second,5);
    CHECK(f.bytes == expected);
    OK(nvnSamplerPoolWriteDescriptorTableData(f.sp,0,2,sam.ops()));
    f.cache.expect(CacheAction::Flush,16,{64});
    std::memset(expected.data()+64,34,8);
    std::memset(expected.data()+72,21,8);
    CHECK(sam.calls == 2 && f.bytes == expected);
    OK(nvnTexturePoolRegisterTexture(f.tp,2,a));
    DescriptorHandle h;
    OK(nvnDeviceGetSeparateTextureHandle(f.d,f.tp,2,h));
    f.cache.failAt = 2;
    CHECK(nvnTexturePoolWriteDescriptorTableData(f.tp,1,2,tex.ops()) == NX_MLN_DRIVER_ERROR);
    f.cache.expect(CacheAction::Flush,5,{32,48});
    CHECK(f.bytes[52] == 44 && f.resolve(h)->kind == Kind::Texture);
    f.cache.failAt = 0;
    OK(nvnTexturePoolWriteDescriptorTableData(f.tp,1,2,tex.ops()));
    f.cache.expect(CacheAction::Flush,5,{32,48});
    CHECK(f.resolve(h)->texture == a);
}
} // namespace

int main(int argc, char** argv) {
    reservations();
    keysAndSnapshots();
    storageAndDepth();
    hostTable();
    CHECK(check_api::passed.size() == 23);
    return check_api::finish(argc,argv);
}
