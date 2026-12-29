// SPDX-License-Identifier: MIT
#include <nvn2maleoon/texture.hpp>
#include "api_check.hpp"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace {
void requireTexture(bool passed, const char* expression, int line) {
    check_api::check(passed,expression,line);
    const std::string_view text(expression);
    if (text.substr(0,10) == "nvnTexture" && text.find("== NX_MLN_OK") != std::string_view::npos)
        check_api::passed.insert(text.substr(0,text.find('(')));
}
} // namespace
#define REQUIRE(expr) requireTexture(bool(expr),#expr,__LINE__)

namespace {
using namespace nvn2maleoon;
using namespace nvn2maleoon::api;
using F = TextureFormat;
using Target = TextureTarget;
using C = TextureChannel;
using Mode = CacheAction;
constexpr TextureSwizzle bgra{C::Blue,C::Green,C::Red,C::Alpha};
constexpr TextureSwizzle gbra{C::Green,C::Blue,C::Red,C::Alpha};
constexpr uint8_t guard = 0xa9;

struct Cache {
    struct Entry { Mode op; size_t offset, bytes; };
    std::vector<Entry> calls;
    size_t fail{};
    Texture* held{};
    static Status operation(void* user, Mode op, size_t offset, size_t bytes) {
        auto& c = *static_cast<Cache*>(user);
        if (c.held) REQUIRE(nvnTextureFinalize(*c.held) == NX_MLN_BUSY && *c.held);
        c.calls.push_back({op,offset,bytes});
        return c.fail == c.calls.size() ? NX_MLN_DRIVER_ERROR : NX_MLN_OK;
    }
    void expect(Mode op, size_t size, std::initializer_list<size_t> offsets) {
        REQUIRE(calls.size() == offsets.size());
        size_t i = 0;
        for (size_t offset : offsets) {
            auto item = calls[i++];
            REQUIRE(item.op == op && item.offset == offset && item.bytes == size);
        }
        calls.clear();
    }
};
struct Fixture {
    NullBackend backend;
    Device device;
    MemoryPool pool;
    Cache cache;
    std::array<uint8_t,2048> bytes;
    explicit Fixture(PoolFlags flags = PoolFlags::ExplicitCache) {
        bytes.fill(guard);
        REQUIRE(nvnDeviceInitialize(device,{},backend) == NX_MLN_OK);
        MemoryPoolBuilder b;
        REQUIRE(nvnMemoryPoolBuilderSetDevice(b,device) == NX_MLN_OK);
        REQUIRE(nvnMemoryPoolBuilderSetStorage(b,{bytes.data(),bytes.size(),Cache::operation,&cache}) == NX_MLN_OK);
        REQUIRE(nvnMemoryPoolBuilderSetFlags(b,flags) == NX_MLN_OK);
        REQUIRE(nvnMemoryPoolInitialize(pool,b) == NX_MLN_OK);
    }
    TextureBuilder builder() {
        TextureBuilder b;
        REQUIRE(nvnTextureBuilderSetDefaults(b) == NX_MLN_OK);
        REQUIRE(nvnTextureBuilderSetDevice(b,device) == NX_MLN_OK);
        REQUIRE(nvnTextureBuilderSetStorage(b,pool,20) == NX_MLN_OK);
        return b;
    }
    TextureBuilder array() {
        auto b = builder();
        REQUIRE(nvnTextureBuilderSetTarget(b,Target::TwoDArray) == NX_MLN_OK);
        REQUIRE(nvnTextureBuilderSetSize3D(b,5,3,3) == NX_MLN_OK);
        REQUIRE(nvnTextureBuilderSetStride(b,24) == NX_MLN_OK);
        REQUIRE(nvnTextureBuilderSetLevels(b,3) == NX_MLN_OK);
        return b;
    }
    ~Fixture() {
        if (pool) REQUIRE(nvnMemoryPoolFinalize(pool) == NX_MLN_OK);
        if (device) REQUIRE(nvnDeviceFinalize(device) == NX_MLN_OK);
    }
};

void descriptors() {
    Fixture f;
    auto b = f.builder();
    REQUIRE(nvnTextureBuilderSetWidth(b,5) == NX_MLN_OK);
    REQUIRE(nvnTextureBuilderSetHeight(b,3) == NX_MLN_OK);
    REQUIRE(nvnTextureBuilderSetDepth(b,3) == NX_MLN_OK);
    REQUIRE(nvnTextureBuilderSetFlags(b,TextureFlags::Linear) == NX_MLN_OK);
    REQUIRE(nvnTextureBuilderSetTarget(b,Target::TwoDArray) == NX_MLN_OK);
    REQUIRE(nvnTextureBuilderSetFormat(b,F::RGBA8) == NX_MLN_OK);
    REQUIRE(nvnTextureBuilderSetLevels(b,3) == NX_MLN_OK);
    REQUIRE(nvnTextureBuilderSetSamples(b,1) == NX_MLN_OK);
    REQUIRE(nvnTextureBuilderSetSwizzle(b,bgra) == NX_MLN_OK);
    REQUIRE(nvnTextureBuilderSetStride(b,24) == NX_MLN_OK);
    Device d;
    MemoryPool p;
    uint32_t n{};
    size_t size{};
    TextureFlags flags{};
    Target target{};
    F format{};
    TextureSwizzle order{};
    REQUIRE(nvnTextureBuilderGetDevice(b,d) == NX_MLN_OK && d == f.device);
    REQUIRE(nvnTextureBuilderGetMemoryPool(b,p) == NX_MLN_OK && p == f.pool);
    REQUIRE(nvnTextureBuilderGetMemoryOffset(b,size) == NX_MLN_OK && size == 20);
    REQUIRE(nvnTextureBuilderGetWidth(b,n) == NX_MLN_OK && n == 5);
    REQUIRE(nvnTextureBuilderGetHeight(b,n) == NX_MLN_OK && n == 3);
    REQUIRE(nvnTextureBuilderGetDepth(b,n) == NX_MLN_OK && n == 3);
    REQUIRE(nvnTextureBuilderGetTarget(b,target) == NX_MLN_OK && target == Target::TwoDArray);
    REQUIRE(nvnTextureBuilderGetFlags(b,flags) == NX_MLN_OK && flags == TextureFlags::Linear);
    REQUIRE(nvnTextureBuilderGetFormat(b,format) == NX_MLN_OK && format == F::RGBA8);
    REQUIRE(nvnTextureBuilderGetLevels(b,n) == NX_MLN_OK && n == 3);
    REQUIRE(nvnTextureBuilderGetSamples(b,n) == NX_MLN_OK && n == 1);
    REQUIRE(nvnTextureBuilderGetSwizzle(b,order) == NX_MLN_OK && order == bgra);
    REQUIRE(nvnTextureBuilderGetStride(b,size) == NX_MLN_OK && size == 24);
    REQUIRE(nvnTextureBuilderGetStorageAlignment(b,size) == NX_MLN_OK && size == 4);
    REQUIRE(nvnTextureBuilderGetStorageSize(b,size) == NX_MLN_OK && size == 252);
    TextureView v;
    REQUIRE(nvnTextureViewSetDefaults(v) == NX_MLN_OK);
    REQUIRE(nvnTextureViewSetLevels(v,1,2) == NX_MLN_OK);
    REQUIRE(nvnTextureViewSetLayers(v,1,1) == NX_MLN_OK);
    REQUIRE(nvnTextureViewSetTarget(v,Target::TwoD) == NX_MLN_OK);
    REQUIRE(nvnTextureViewSetFormat(v,F::RGBA8Srgb) == NX_MLN_OK);
    REQUIRE(nvnTextureViewSetSwizzle(v,gbra) == NX_MLN_OK);
    std::optional<F> vf;
    std::optional<Target> vt;
    std::optional<TextureSwizzle> vo;
    uint32_t first{};
    REQUIRE(nvnTextureViewGetLevels(v,first,n) == NX_MLN_OK && first == 1 && n == 2);
    REQUIRE(nvnTextureViewGetLayers(v,first,n) == NX_MLN_OK && first == 1 && n == 1);
    REQUIRE(nvnTextureViewGetTarget(v,vt) == NX_MLN_OK && vt == Target::TwoD);
    REQUIRE(nvnTextureViewGetFormat(v,vf) == NX_MLN_OK && vf == F::RGBA8Srgb);
    REQUIRE(nvnTextureViewGetSwizzle(v,vo) == NX_MLN_OK && vo == gbra);
    bool equal{};
    auto copy = v;
    REQUIRE(nvnTextureViewCompare(v,copy,equal) == NX_MLN_OK && equal);
    REQUIRE(nvnTextureViewSetDefaults(copy) == NX_MLN_OK);
    REQUIRE(nvnTextureViewCompare(v,copy,equal) == NX_MLN_OK && !equal);
    REQUIRE(nvnTextureViewGetFormat(copy,vf) == NX_MLN_OK && !vf);
    REQUIRE(nvnTextureBuilderGetViewOffset(b,v,size) == NX_MLN_OK && size == 224);

    Texture t, second;
    REQUIRE(nvnTextureInitialize(t,b) == NX_MLN_OK && t);
    REQUIRE(nvnTextureInitialize(t,b) == NX_MLN_BAD_STATE);
    REQUIRE(nvnTextureInitialize(second,b) == NX_MLN_OK && second);
    REQUIRE(nvnTextureSetDebugLabel(t,"synthetic array") == NX_MLN_OK);
    uint64_t id{}, other{};
    REQUIRE(nvnTextureGetDebugID(t,id) == NX_MLN_OK && id);
    REQUIRE(nvnTextureGetDebugID(second,other) == NX_MLN_OK && other && id != other);
    REQUIRE(nvnTextureCompare(t,second,equal) == NX_MLN_OK && equal);
    REQUIRE(nvnTextureFinalize(second) == NX_MLN_OK && !second);
    REQUIRE(nvnTextureBuilderSetFlags(b,TextureFlags::LinearReadOnly) == NX_MLN_OK);
    REQUIRE(nvnTextureInitialize(second,b) == NX_MLN_OK);
    REQUIRE(nvnTextureCompare(t,second,equal) == NX_MLN_OK && !equal);
    REQUIRE(nvnTextureBuilderSetDefaults(b) == NX_MLN_OK);
    REQUIRE(nvnTextureBuilderGetDevice(b,d) == NX_MLN_BAD_STATE && d == f.device);
    REQUIRE(nvnTextureBuilderGetMemoryPool(b,p) == NX_MLN_BAD_STATE && p == f.pool);
    d.reset(); p.reset();
    REQUIRE(nvnTextureGetWidth(t,n) == NX_MLN_OK && n == 5);
    REQUIRE(nvnTextureGetHeight(t,n) == NX_MLN_OK && n == 3);
    REQUIRE(nvnTextureGetDepth(t,n) == NX_MLN_OK && n == 3);
    REQUIRE(nvnTextureGetLevels(t,n) == NX_MLN_OK && n == 3);
    REQUIRE(nvnTextureGetSamples(t,n) == NX_MLN_OK && n == 1);
    REQUIRE(nvnTextureGetFormat(t,format) == NX_MLN_OK && format == F::RGBA8);
    REQUIRE(nvnTextureGetTarget(t,target) == NX_MLN_OK && target == Target::TwoDArray);
    REQUIRE(nvnTextureGetFlags(t,flags) == NX_MLN_OK && flags == TextureFlags::Linear);
    REQUIRE(nvnTextureGetSwizzle(t,order) == NX_MLN_OK && order == bgra);
    REQUIRE(nvnTextureGetStride(t,size) == NX_MLN_OK && size == 24);
    REQUIRE(nvnTextureGetStorageSize(t,size) == NX_MLN_OK && size == 252);
    REQUIRE(nvnTextureGetViewOffset(t,v,size) == NX_MLN_OK && size == 224);
    REQUIRE(nvnTextureGetMemoryPool(t,p) == NX_MLN_OK && p == f.pool);
    REQUIRE(nvnTextureGetMemoryOffset(t,size) == NX_MLN_OK && size == 20);
    Address a;
    REQUIRE(nvnTextureGetTextureAddress(t,a) == NX_MLN_OK &&
            a.pool == p && a.offset == 20 && a.size == 252);
    p.reset();

    const uint8_t pixel[]{2,4,6,8};
    uint8_t result[4]{};
    const TextureRegion last{0,0,0,1,1,1,1};
    REQUIRE(nvnTextureWriteTexels(second,v,last,pixel,4) == NX_MLN_BAD_STATE);
    REQUIRE(nvnTextureWriteTexels(t,v,last,pixel,4) == NX_MLN_OK);
    const uint8_t physical[]{6,2,4,8};
    REQUIRE(!std::memcmp(&f.bytes[264],physical,4));
    REQUIRE(nvnTextureReadTexels(second,v,last,result,4) == NX_MLN_OK && !std::memcmp(result,pixel,4));
    REQUIRE(nvnTextureReadTexels(t,{},TextureRegion{0,0,1,1,1,1,2},result,4) == NX_MLN_OK);
    const uint8_t inherited[]{4,2,6,8};
    REQUIRE(!std::memcmp(result,inherited,4));

    REQUIRE(nvnTextureFinalize(second) == NX_MLN_OK);
    REQUIRE(nvnMemoryPoolFinalize(f.pool) == NX_MLN_BUSY);
    auto alias = t;
    REQUIRE(nvnTextureFinalize(t) == NX_MLN_BUSY && alias == t);
    alias.reset();
    REQUIRE(nvnTextureFinalize(t) == NX_MLN_OK && !t);
    REQUIRE(nvnTextureFinalize(t) == NX_MLN_BAD_STATE);
    REQUIRE(nvnTextureGetWidth(t,n) == NX_MLN_BAD_STATE);
    REQUIRE(nvnTextureSetDebugLabel(t,"released") == NX_MLN_BAD_STATE);
    REQUIRE(nvnMemoryPoolFinalize(f.pool) == NX_MLN_BUSY);
    a = {};
    REQUIRE(nvnMemoryPoolFinalize(f.pool) == NX_MLN_OK);
    REQUIRE(nvnDeviceFinalize(f.device) == NX_MLN_OK);
}

void pitchedTransfers() {
    Fixture f;
    Texture t;
    REQUIRE(nvnTextureInitialize(t,f.array()) == NX_MLN_OK);
    f.cache.held = &t;
    const TextureRegion box{1,1,1,2,2,2};
    std::array<uint8_t,52> src{};
    std::array<uint8_t,42> out{};
    std::array<uint8_t,32> packed{};
    auto expected = f.bytes;
    auto expectedHost = out;
    out.fill(guard);
    expectedHost.fill(guard);
    src.fill(0x35);
    for (unsigned z = 0; z < 2; ++z) {
        for (unsigned y = 0; y < 2; ++y) {
            for (unsigned k = 0; k < 8; ++k) {
                const auto value = uint8_t(1+16*z+8*y+k);
                src[z*31+y*13+k] = value;
                packed[z*16+y*8+k] = value;
                expected[z*72+y*24+120+k] = value;
                expectedHost[z*23+y*11+k] = value;
            }
        }
    }
    REQUIRE(nvnTextureWriteTexelsStrided(t,{},box,src.data(),src.size()-1,13,31) == NX_MLN_BAD_ARGUMENT);
    REQUIRE(nvnTextureWriteTexelsStrided(t,{},box,src.data(),src.size(),7,31) == NX_MLN_BAD_ARGUMENT);
    REQUIRE(nvnTextureWriteTexelsStrided(t,{},box,src.data(),src.size(),13,20) == NX_MLN_BAD_ARGUMENT);
    REQUIRE(nvnTextureWriteTexelsStrided(t,{},box,src.data(),src.size(),SIZE_MAX,0) == NX_MLN_BAD_ARGUMENT);
    REQUIRE(nvnTextureReadTexelsStrided(t,{},box,out.data(),out.size(),11,SIZE_MAX) == NX_MLN_BAD_ARGUMENT);
    REQUIRE(nvnTextureReadTexelsStrided(t,{},box,out.data(),out.size()-1,11,23) == NX_MLN_BAD_ARGUMENT);
    REQUIRE(nvnTextureWriteTexels(t,{},box,f.bytes.data()+64,128) == NX_MLN_BAD_ARGUMENT);
    REQUIRE(nvnTextureReadTexels(t,{},box,f.bytes.data()+120,32) == NX_MLN_BAD_ARGUMENT);
    REQUIRE(nvnTextureWriteTexels(t,{},box,nullptr,32) == NX_MLN_BAD_ARGUMENT);
    REQUIRE(nvnTextureReadTexels(t,{},box,nullptr,32) == NX_MLN_BAD_ARGUMENT);
    REQUIRE(f.cache.calls.empty());
    REQUIRE(std::all_of(f.bytes.begin(),f.bytes.end(),[](uint8_t x){return x == guard;}));
    REQUIRE(nvnTextureWriteTexelsStrided(t,{},box,src.data(),src.size(),13,31) == NX_MLN_OK);
    REQUIRE(f.bytes == expected);
    f.cache.expect(Mode::Flush,8,{120,144,192,216});
    REQUIRE(nvnTextureReadTexelsStrided(t,{},box,out.data(),out.size(),11,23) == NX_MLN_OK);
    REQUIRE(out == expectedHost);
    f.cache.expect(Mode::Invalidate,8,{120,144,192,216});
    REQUIRE(nvnTextureFlushTexels(t,{},box) == NX_MLN_OK);
    f.cache.expect(Mode::Flush,8,{120,144,192,216});
    REQUIRE(nvnTextureInvalidateTexels(t,{},box) == NX_MLN_OK);
    f.cache.expect(Mode::Invalidate,8,{120,144,192,216});
    REQUIRE(nvnTextureInvalidateTexels(t,{},TextureRegion{0,0,0,2,1,3,1}) == NX_MLN_OK);
    f.cache.expect(Mode::Invalidate,24,{236});

    std::array<uint8_t,32> tight{};
    REQUIRE(nvnTextureReadTexels(t,{},box,tight.data(),tight.size()) == NX_MLN_OK && tight == packed);
    f.cache.expect(Mode::Invalidate,8,{120,144,192,216});
    f.cache.fail = 2;
    tight.fill(0xf3);
    const auto before = tight;
    REQUIRE(nvnTextureReadTexels(t,{},box,tight.data(),tight.size()) == NX_MLN_DRIVER_ERROR);
    REQUIRE(tight == before);
    f.cache.expect(Mode::Invalidate,8,{120,144});
    REQUIRE(nvnTextureWriteTexels(t,{},box,tight.data(),tight.size()) == NX_MLN_DRIVER_ERROR);
    REQUIRE(f.bytes[120] == 0xf3 && f.bytes[223] == 0xf3 && f.bytes[224] == guard);
    f.cache.expect(Mode::Flush,8,{120,144});
    f.cache.fail = 0;
    REQUIRE(nvnTextureFlushTexels(t,{},box) == NX_MLN_OK);
    f.cache.expect(Mode::Flush,8,{120,144,192,216});
    REQUIRE(nvnTextureFinalize(t) == NX_MLN_OK);
}

// The embedding application selects a compatible native format token.
// The synthetic token is deliberately independent of any driver headers.
struct InitialPlane {
    Texture source;
    TextureView view;
    uint64_t serial;
    uint32_t format, width, height;
    static Status load(void* user, uint64_t serial, uint32_t format,
                       uint32_t width, uint32_t height, void* dst, size_t capacity) {
        auto& p = *static_cast<InitialPlane*>(user);
        if (p.serial != serial || p.format != format || p.width != width || p.height != height)
            return NX_MLN_UNSUPPORTED;
        return nvnTextureReadTexels(p.source,p.view,{0,0,0,width,height},dst,capacity);
    }
};

void formats() {
    Fixture f(PoolFlags::Coherent);
    auto b = f.builder();
    REQUIRE(nvnTextureBuilderSetSize2D(b,2,2) == NX_MLN_OK);
    REQUIRE(nvnTextureBuilderSetFormat(b,F::D32) == NX_MLN_OK);
    REQUIRE(nvnTextureBuilderSetStride(b,12) == NX_MLN_OK);
    REQUIRE(nvnTextureBuilderSetLevels(b,2) == NX_MLN_OK);
    Texture t;
    REQUIRE(nvnTextureInitialize(t,b) == NX_MLN_OK);
    size_t size{};
    REQUIRE(nvnTextureGetStorageSize(t,size) == NX_MLN_OK && size == 28);
    const std::array<float,4> depth = {0.f,0.25f,0.75f,1.f};
    std::array<float,4> copy{};
    REQUIRE(nvnTextureWriteTexels(t,{},TextureRegion{0,0,0,2,2},depth.data(),16) == NX_MLN_OK);
    REQUIRE(f.bytes[28] == guard && f.bytes[40] == guard);
    {
        InitialPlane plane{t,{},42,73,2,2};
        NxMlnTargetSource callback = InitialPlane::load;
        REQUIRE(nvnTextureFinalize(t) == NX_MLN_BUSY);
        REQUIRE(callback(&plane,42,74,2,2,copy.data(),16) == NX_MLN_UNSUPPORTED);
        REQUIRE(callback(&plane,42,73,2,2,copy.data(),15) == NX_MLN_BAD_ARGUMENT);
        REQUIRE(callback(&plane,42,73,2,2,copy.data(),16) == NX_MLN_OK && copy == depth);
    }
    TextureView v;
    REQUIRE(nvnTextureViewSetFormat(v,F::RGBA8) == NX_MLN_OK);
    REQUIRE(nvnTextureGetViewOffset(t,v,size) == NX_MLN_UNSUPPORTED);
    REQUIRE(nvnTextureViewSetDefaults(v) == NX_MLN_OK);
    REQUIRE(nvnTextureViewSetSwizzle(v,bgra) == NX_MLN_OK);
    REQUIRE(nvnTextureWriteTexels(t,v,TextureRegion{0,0,0,2,2},depth.data(),16) == NX_MLN_UNSUPPORTED);
    REQUIRE(nvnTextureFinalize(t) == NX_MLN_OK);

    b = f.builder();
    REQUIRE(nvnTextureBuilderSetSize1D(b,9) == NX_MLN_OK);
    REQUIRE(nvnTextureBuilderSetTarget(b,Target::OneD) == NX_MLN_OK);
    REQUIRE(nvnTextureBuilderSetFormat(b,F::R8) == NX_MLN_OK);
    REQUIRE(nvnTextureBuilderSetLevels(b,4) == NX_MLN_OK);
    REQUIRE(nvnTextureBuilderGetStorageAlignment(b,size) == NX_MLN_OK && size == 1);
    REQUIRE(nvnTextureBuilderGetStorageSize(b,size) == NX_MLN_OK && size == 16);
    REQUIRE(nvnTextureInitialize(t,b) == NX_MLN_OK);
    REQUIRE(nvnTextureGetStride(t,size) == NX_MLN_OK && size == 9);
    const uint8_t value = 0x58;
    REQUIRE(nvnTextureWriteTexels(t,{},TextureRegion{0,0,0,1,1,1,3},&value,1) == NX_MLN_OK);
    REQUIRE(f.bytes[35] == value);
    REQUIRE(nvnTextureFinalize(t) == NX_MLN_OK);

    b = f.builder();
    REQUIRE(nvnTextureBuilderSetSize3D(b,4,4,4) == NX_MLN_OK);
    REQUIRE(nvnTextureBuilderSetTarget(b,Target::ThreeD) == NX_MLN_OK);
    REQUIRE(nvnTextureBuilderSetFormat(b,F::RG8) == NX_MLN_OK);
    REQUIRE(nvnTextureBuilderSetLevels(b,3) == NX_MLN_OK);
    REQUIRE(nvnTextureBuilderGetStorageSize(b,size) == NX_MLN_OK && size == 146);
    REQUIRE(nvnTextureInitialize(t,b) == NX_MLN_OK);
    v = {};
    REQUIRE(nvnTextureViewSetLevels(v,1,2) == NX_MLN_OK);
    REQUIRE(nvnTextureGetViewOffset(t,v,size) == NX_MLN_OK && size == 128);
    const uint8_t pair[]{3,4};
    REQUIRE(nvnTextureWriteTexels(t,v,TextureRegion{1,1,1,1},pair,2) == NX_MLN_OK);
    REQUIRE(f.bytes[162] == 3 && f.bytes[163] == 4);
    REQUIRE(nvnTextureWriteTexels(t,v,TextureRegion{0,0,1,1,1,1,1},pair,2) == NX_MLN_BAD_ARGUMENT);
    REQUIRE(nvnTextureViewSetLayers(v,1,1) == NX_MLN_OK);
    REQUIRE(nvnTextureGetViewOffset(t,v,size) == NX_MLN_BAD_ARGUMENT);
    REQUIRE(nvnTextureFinalize(t) == NX_MLN_OK);
    REQUIRE(f.cache.calls.empty());
}

void rejected() {
    Fixture f;
    Texture t;
    TextureBuilder b;
    size_t size = 41;
    REQUIRE(nvnTextureInitialize(t,b) == NX_MLN_BAD_STATE && !t);
    REQUIRE(nvnTextureBuilderSetDevice(b,{}) == NX_MLN_BAD_ARGUMENT);
    REQUIRE(nvnTextureBuilderSetStorage(b,{},0) == NX_MLN_BAD_ARGUMENT);
    REQUIRE(nvnTextureBuilderSetStorage(b,f.pool,f.bytes.size()) == NX_MLN_BAD_ARGUMENT);
    REQUIRE(nvnTextureBuilderSetWidth(b,0) == NX_MLN_BAD_ARGUMENT);
    REQUIRE(nvnTextureBuilderSetHeight(b,0) == NX_MLN_BAD_ARGUMENT);
    REQUIRE(nvnTextureBuilderSetDepth(b,0) == NX_MLN_BAD_ARGUMENT);
    REQUIRE(nvnTextureBuilderSetSize2D(b,1,0) == NX_MLN_BAD_ARGUMENT);
    REQUIRE(nvnTextureBuilderSetSize3D(b,1,1,0) == NX_MLN_BAD_ARGUMENT);
    REQUIRE(nvnTextureBuilderSetLevels(b,0) == NX_MLN_BAD_ARGUMENT);
    REQUIRE(nvnTextureBuilderSetLevels(b,33) == NX_MLN_BAD_ARGUMENT);
    REQUIRE(nvnTextureBuilderSetSamples(b,4) == NX_MLN_UNSUPPORTED);
    REQUIRE(nvnTextureBuilderSetFormat(b,static_cast<F>(99)) == NX_MLN_UNSUPPORTED);
    REQUIRE(nvnTextureBuilderSetTarget(b,static_cast<Target>(99)) == NX_MLN_UNSUPPORTED);
    REQUIRE(nvnTextureBuilderSetFlags(b,static_cast<TextureFlags>(99)) == NX_MLN_UNSUPPORTED);
    REQUIRE(nvnTextureBuilderSetSwizzle(b,{C::Red,C::Red,C::Blue,C::Alpha}) == NX_MLN_UNSUPPORTED);
    REQUIRE(nvnTextureBuilderSetStride(b,SIZE_MAX) == NX_MLN_BAD_ARGUMENT);
    REQUIRE(nvnTextureBuilderGetStorageSize(b,size) == NX_MLN_BAD_ARGUMENT && size == 41);

    b = f.array();
    auto bad = b;
    bad.offset = 2;
    REQUIRE(nvnTextureInitialize(t,bad) == NX_MLN_BAD_ARGUMENT);
    bad.offset = 2048-248;
    REQUIRE(nvnTextureInitialize(t,bad) == NX_MLN_BAD_ARGUMENT);
    bad = b;
    bad.layout.stride = 21;
    REQUIRE(nvnTextureInitialize(t,bad) == NX_MLN_BAD_ARGUMENT);
    bad.layout.stride = 16;
    REQUIRE(nvnTextureInitialize(t,bad) == NX_MLN_BAD_ARGUMENT);
    bad = b;
    bad.layout.levels = 4;
    REQUIRE(nvnTextureInitialize(t,bad) == NX_MLN_BAD_ARGUMENT);
    bad = b;
    bad.layout.target = Target::OneD;
    REQUIRE(nvnTextureInitialize(t,bad) == NX_MLN_BAD_ARGUMENT);
    bad.layout.target = Target::TwoD;
    REQUIRE(nvnTextureInitialize(t,bad) == NX_MLN_BAD_ARGUMENT);
    bad = b;
    bad.layout.format = static_cast<F>(75);
    REQUIRE(nvnTextureInitialize(t,bad) == NX_MLN_UNSUPPORTED);
    bad = b;
    bad.layout.flags = static_cast<TextureFlags>(75);
    REQUIRE(nvnTextureInitialize(t,bad) == NX_MLN_UNSUPPORTED);
    bad = b;
    bad.layout.samples = 8;
    REQUIRE(nvnTextureInitialize(t,bad) == NX_MLN_UNSUPPORTED);
    bad = b;
    bad.layout.format = F::D32;
    bad.layout.swizzle = bgra;
    REQUIRE(nvnTextureBuilderGetStorageAlignment(bad,size) == NX_MLN_UNSUPPORTED && size == 41);
    REQUIRE(nvnTextureInitialize(t,bad) == NX_MLN_UNSUPPORTED);
    bad = f.builder();
    REQUIRE(nvnTextureBuilderSetSize2D(bad,UINT32_MAX,UINT32_MAX) == NX_MLN_OK);
    REQUIRE(nvnTextureBuilderGetStorageSize(bad,size) == NX_MLN_BAD_ARGUMENT && size == 41);
    REQUIRE(nvnTextureBuilderSetSize1D(bad,2) == NX_MLN_OK);
    REQUIRE(nvnTextureBuilderSetLevels(bad,2) == NX_MLN_OK);
    REQUIRE(nvnTextureBuilderSetFormat(bad,F::R8) == NX_MLN_OK);
    REQUIRE(nvnTextureBuilderSetStride(bad,PTRDIFF_MAX) == NX_MLN_OK);
    REQUIRE(nvnTextureBuilderGetStorageSize(bad,size) == NX_MLN_BAD_ARGUMENT && size == 41);
    Device foreign;
    REQUIRE(nvnDeviceInitialize(foreign,{},f.backend) == NX_MLN_OK);
    bad = b;
    REQUIRE(nvnTextureBuilderSetDevice(bad,foreign) == NX_MLN_OK);
    REQUIRE(nvnTextureInitialize(t,bad) == NX_MLN_BAD_STATE && !t);
    REQUIRE(nvnDeviceFinalize(foreign) == NX_MLN_OK);
    REQUIRE(nvnTextureInitialize(t,bad) == NX_MLN_BAD_STATE && !t);
    REQUIRE(nvnTextureInitialize(t,b) == NX_MLN_OK);
    TextureView view;
    REQUIRE(nvnTextureViewSetLevels(view,0,0) == NX_MLN_BAD_ARGUMENT);
    REQUIRE(nvnTextureViewSetLevels(view,31,2) == NX_MLN_BAD_ARGUMENT);
    REQUIRE(nvnTextureViewSetLayers(view,UINT32_MAX,1) == NX_MLN_BAD_ARGUMENT);
    REQUIRE(nvnTextureViewSetLayers(view,0,0) == NX_MLN_BAD_ARGUMENT);
    REQUIRE(nvnTextureViewSetSwizzle(view,{C::Red,C::Red,C::Green,C::Blue}) == NX_MLN_UNSUPPORTED);
    REQUIRE(nvnTextureViewSetTarget(view,static_cast<Target>(99)) == NX_MLN_UNSUPPORTED);
    REQUIRE(nvnTextureViewSetFormat(view,static_cast<F>(99)) == NX_MLN_UNSUPPORTED);
    REQUIRE(nvnTextureViewSetTarget(view,Target::TwoD) == NX_MLN_OK);
    REQUIRE(nvnTextureGetViewOffset(t,view,size) == NX_MLN_UNSUPPORTED && size == 41);
    REQUIRE(nvnTextureViewSetLayers(view,2,2) == NX_MLN_OK);
    REQUIRE(nvnTextureGetViewOffset(t,view,size) == NX_MLN_BAD_ARGUMENT && size == 41);
    REQUIRE(nvnTextureViewSetLayers(view,2,1) == NX_MLN_OK);
    REQUIRE(nvnTextureViewSetLevels(view,2,2) == NX_MLN_OK);
    REQUIRE(nvnTextureBuilderGetViewOffset(b,view,size) == NX_MLN_BAD_ARGUMENT && size == 41);
    REQUIRE(nvnTextureViewSetLevels(view,1,1) == NX_MLN_OK);
    REQUIRE(nvnTextureFlushTexels(t,view,{0,0,0,1,1,1,1}) == NX_MLN_BAD_ARGUMENT);
    REQUIRE(nvnTextureInvalidateTexels(t,view,{0,0,1,1}) == NX_MLN_BAD_ARGUMENT);
    REQUIRE(nvnTextureFlushTexels(t,{},TextureRegion{UINT32_MAX,0,0,1}) == NX_MLN_BAD_ARGUMENT);
    REQUIRE(nvnTextureFlushTexels(t,{},TextureRegion{1,0,0,UINT32_MAX}) == NX_MLN_BAD_ARGUMENT);
    REQUIRE(nvnTextureFlushTexels(t,{},TextureRegion{0,2,0,1,2}) == NX_MLN_BAD_ARGUMENT);
    REQUIRE(nvnTextureFlushTexels(t,{},TextureRegion{0,0,2,1,1,2}) == NX_MLN_BAD_ARGUMENT);
    REQUIRE(nvnTextureInvalidateTexels(t,{},{}) == NX_MLN_BAD_ARGUMENT);
    uint8_t pixel[4]{};
    REQUIRE(nvnTextureReadTexelsStrided(t,{},{0,0,0,1},pixel,4,SIZE_MAX,0) == NX_MLN_BAD_ARGUMENT);
    REQUIRE(nvnTextureWriteTexelsStrided(t,{},{0,0,0,1},pixel,4,4,SIZE_MAX) == NX_MLN_BAD_ARGUMENT);
    REQUIRE(f.cache.calls.empty());
    REQUIRE(nvnTextureFinalize(t) == NX_MLN_OK);
    REQUIRE(nvnMemoryPoolFinalize(f.pool) == NX_MLN_OK);
    REQUIRE(nvnTextureInitialize(t,b) == NX_MLN_BAD_STATE && !t);
    REQUIRE(nvnTextureBuilderGetMemoryPool(b,f.pool) == NX_MLN_BAD_STATE && !f.pool);
}
} // namespace

int main(int argc, char** argv) {
    descriptors();
    pitchedTransfers();
    formats();
    rejected();
    CHECK(check_api::passed.size() == 70);
    return check_api::finish(argc,argv);
}
