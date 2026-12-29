// SPDX-License-Identifier: MIT
#include <nvn2maleoon/sampler.hpp>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <string_view>

namespace {
using namespace nvn2maleoon::api;
using nvn2maleoon::Status;
using nvn2maleoon::NullBackend;

std::size_t checks{};
std::array<std::string_view, 64> calls{};
std::size_t callCount{};

void check(bool pass, const char* expression, int line) {
    ++checks;
    if (pass) return;
    std::fprintf(stderr, "sampler.cpp:%d check failed: %s\n", line, expression);
    std::exit(EXIT_FAILURE);
}
#define CHECK(expr) check((expr), #expr, __LINE__)

void expect(Status actual, Status expected, const char* expression, int line) {
    if (actual != expected) {
        std::fprintf(stderr, "got %d, expected %d\n", int(actual), int(expected));
        check(false, expression, line);
    }
    ++checks;
    const std::string_view text{expression};
    const auto name = text.substr(0, text.find('('));
    if (actual != NX_MLN_OK || name.substr(0, 10) != "nvnSampler") return;
    for (std::size_t i = 0; i < callCount; ++i) if (calls[i] == name) return;
    CHECK(callCount < calls.size());
    calls[callCount++] = name;
}
#define OK(call) expect((call), NX_MLN_OK, #call, __LINE__)
#define BAD(call) expect((call), NX_MLN_BAD_ARGUMENT, #call, __LINE__)
#define INVALID_STATE(call) expect((call), NX_MLN_BAD_STATE, #call, __LINE__)
#define BUSY(call) expect((call), NX_MLN_BUSY, #call, __LINE__)

template<class Enum> constexpr Enum invalid() { return static_cast<Enum>(UINT32_MAX); }
constexpr float infinity = std::numeric_limits<float>::infinity();
constexpr float notANumber = std::numeric_limits<float>::quiet_NaN();

void testDeviceLifetime() {
    NullBackend backend;
    Device device, output;
    SamplerBuilder b{};
    Sampler handle;
    INVALID_STATE(nvnSamplerBuilderGetDevice(b, output));
    INVALID_STATE(nvnSamplerInitialize(handle, b));
    CHECK(!handle && !output);
    BAD(nvnSamplerBuilderSetDevice(b, device));
    OK(nvnDeviceInitialize(device, {}, backend));
    OK(nvnSamplerBuilderSetDevice(b, device));
    BAD(nvnSamplerBuilderSetDevice(b, {}));
    OK(nvnSamplerBuilderGetDevice(b, output));
    CHECK(output == device);
    BUSY(nvnDeviceFinalize(device));
    output.reset();
    OK(nvnDeviceFinalize(device));
    CHECK(b.device.expired());
    INVALID_STATE(nvnSamplerInitialize(handle, b));
    OK(nvnDeviceInitialize(output, {}, backend));
    INVALID_STATE(nvnSamplerBuilderGetDevice(b, output));
    CHECK(output && !handle);
    OK(nvnSamplerBuilderSetDevice(b, output));
    OK(nvnSamplerInitialize(handle, b));
    CHECK(handle && handle->device == output);
    std::uint64_t id{};
    OK(nvnSamplerGetDebugID(handle, id));
    CHECK(id != 0);
    INVALID_STATE(nvnSamplerInitialize(handle, b));
    CHECK(id == handle->id);
    BUSY(nvnDeviceFinalize(output));
    auto alias = handle;
    BUSY(nvnSamplerFinalize(handle));
    CHECK(alias == handle);
    alias.reset();
    OK(nvnSamplerFinalize(handle));
    CHECK(!handle);
    INVALID_STATE(nvnSamplerFinalize(handle));
    OK(nvnDeviceFinalize(output));
}

void testBuilderAndSnapshot() {
    NullBackend backend;
    Device device;
    OK(nvnDeviceInitialize(device, {}, backend));
    SamplerBuilder b{};
    OK(nvnSamplerBuilderSetDefaults(b));
    OK(nvnSamplerBuilderSetDevice(b, device));
    SamplerMinFilter min{};
    SamplerMagFilter mag{};
    SamplerWrapMode s{}, t{}, r{};
    SamplerCompareMode mode{};
    SamplerReductionFilter reduction{};
    CompareFunc func{};
    float low{}, high{}, value{};
    SamplerColor color{};

    OK(nvnSamplerBuilderSetMinMagFilter(b, SamplerMinFilter::linearMipmapLinear, SamplerMagFilter::linear));
    BAD(nvnSamplerBuilderSetMinMagFilter(b, SamplerMinFilter::nearest, invalid<SamplerMagFilter>()));
    BAD(nvnSamplerBuilderSetMinMagFilter(b, invalid<SamplerMinFilter>(), SamplerMagFilter::nearest));
    OK(nvnSamplerBuilderGetMinMagFilter(b, min, mag));
    CHECK(min == SamplerMinFilter::linearMipmapLinear && mag == SamplerMagFilter::linear);
    OK(nvnSamplerBuilderSetWrapMode(b, SamplerWrapMode::clampToBorder, SamplerWrapMode::mirroredRepeat,
                                    SamplerWrapMode::mirrorClampToEdge));
    BAD(nvnSamplerBuilderSetWrapMode(b, SamplerWrapMode::repeat, SamplerWrapMode::repeat,
                                     invalid<SamplerWrapMode>()));
    OK(nvnSamplerBuilderGetWrapMode(b, s, t, r));
    CHECK(s == SamplerWrapMode::clampToBorder && t == SamplerWrapMode::mirroredRepeat);
    CHECK(r == SamplerWrapMode::mirrorClampToEdge);

    OK(nvnSamplerBuilderSetLodClamp(b, -2, 5.5f));
    BAD(nvnSamplerBuilderSetLodClamp(b, 2, 1));
    BAD(nvnSamplerBuilderSetLodClamp(b, -infinity, 1));
    BAD(nvnSamplerBuilderSetLodClamp(b, 0, notANumber));
    OK(nvnSamplerBuilderGetLodClamp(b, low, high));
    CHECK(low == -2 && high == 5.5f);
    OK(nvnSamplerBuilderSetLodBias(b, -0.5f));
    BAD(nvnSamplerBuilderSetLodBias(b, infinity));
    BAD(nvnSamplerBuilderSetLodBias(b, notANumber));
    OK(nvnSamplerBuilderGetLodBias(b, value));
    CHECK(value == -0.5f);
    OK(nvnSamplerBuilderSetCompare(b, SamplerCompareMode::reference, CompareFunc::greaterEqual));
    BAD(nvnSamplerBuilderSetCompare(b, SamplerCompareMode::disabled, invalid<CompareFunc>()));
    BAD(nvnSamplerBuilderSetCompare(b, invalid<SamplerCompareMode>(), CompareFunc::always));
    OK(nvnSamplerBuilderGetCompare(b, mode, func));
    CHECK(mode == SamplerCompareMode::reference && func == CompareFunc::greaterEqual);
    SamplerColor input{0.125f, -0.25f, 1, 2};
    OK(nvnSamplerBuilderSetBorderColor(b, input));
    input[2] = notANumber;
    BAD(nvnSamplerBuilderSetBorderColor(b, input));
    input[2] = infinity;
    BAD(nvnSamplerBuilderSetBorderColor(b, input));
    input[2] = 1;
    OK(nvnSamplerBuilderGetBorderColor(b, color));
    CHECK(color == input);
    OK(nvnSamplerBuilderSetMaxAnisotropy(b, 8));
    BAD(nvnSamplerBuilderSetMaxAnisotropy(b, 0.5f));
    BAD(nvnSamplerBuilderSetMaxAnisotropy(b, notANumber));
    BAD(nvnSamplerBuilderSetMaxAnisotropy(b, infinity));
    OK(nvnSamplerBuilderGetMaxAnisotropy(b, value));
    CHECK(value == 8);
    OK(nvnSamplerBuilderSetReductionFilter(b, SamplerReductionFilter::minimum));
    BAD(nvnSamplerBuilderSetReductionFilter(b, invalid<SamplerReductionFilter>()));
    OK(nvnSamplerBuilderGetReductionFilter(b, reduction));
    CHECK(reduction == SamplerReductionFilter::minimum);
    OK(nvnSamplerBuilderSetLodSnap(b, 0.25f));
    BAD(nvnSamplerBuilderSetLodSnap(b, -0.125f));
    BAD(nvnSamplerBuilderSetLodSnap(b, infinity));
    BAD(nvnSamplerBuilderSetLodSnap(b, notANumber));
    OK(nvnSamplerBuilderGetLodSnap(b, value));
    CHECK(value == 0.25f);

    Sampler handle;
    OK(nvnSamplerInitialize(handle, b));
    OK(nvnSamplerBuilderSetDefaults(b));
    CHECK(b.device.expired());
    OK(nvnSamplerBuilderGetMinMagFilter(b, min, mag));
    CHECK(min == SamplerMinFilter::nearest && mag == SamplerMagFilter::nearest);
    OK(nvnSamplerBuilderGetWrapMode(b, s, t, r));
    CHECK(s == SamplerWrapMode::repeat && t == SamplerWrapMode::repeat && r == SamplerWrapMode::repeat);
    OK(nvnSamplerBuilderGetLodClamp(b, low, high));
    CHECK(low == 0 && high == 1000);
    OK(nvnSamplerBuilderGetCompare(b, mode, func));
    CHECK(mode == SamplerCompareMode::disabled && func == CompareFunc::lessEqual);
    OK(nvnSamplerBuilderGetBorderColor(b, color));
    CHECK(color == SamplerColor{});
    OK(nvnSamplerBuilderGetReductionFilter(b, reduction));
    CHECK(reduction == SamplerReductionFilter::weightedAverage);
    OK(nvnSamplerBuilderGetMaxAnisotropy(b, value));
    CHECK(value == 1);
    OK(nvnSamplerBuilderGetLodSnap(b, value));
    CHECK(value == 0);
    OK(nvnSamplerBuilderGetLodBias(b, value));
    CHECK(value == 0);

    OK(nvnSamplerGetMinMagFilter(handle, min, mag));
    CHECK(min == SamplerMinFilter::linearMipmapLinear && mag == SamplerMagFilter::linear);
    OK(nvnSamplerGetWrapMode(handle, s, t, r));
    CHECK(s == SamplerWrapMode::clampToBorder && t == SamplerWrapMode::mirroredRepeat);
    CHECK(r == SamplerWrapMode::mirrorClampToEdge);
    OK(nvnSamplerGetLodClamp(handle, low, high));
    CHECK(low == -2 && high == 5.5f);
    OK(nvnSamplerGetLodBias(handle, value));
    CHECK(value == -0.5f);
    OK(nvnSamplerGetCompare(handle, mode, func));
    CHECK(mode == SamplerCompareMode::reference && func == CompareFunc::greaterEqual);
    OK(nvnSamplerGetBorderColor(handle, color));
    CHECK(color == input);
    OK(nvnSamplerGetMaxAnisotropy(handle, value));
    CHECK(value == 8);
    OK(nvnSamplerGetReductionFilter(handle, reduction));
    CHECK(reduction == SamplerReductionFilter::minimum);
    CHECK(handle->descriptor.lodSnap == 0.25f);
    OK(nvnSamplerFinalize(handle));
    OK(nvnDeviceFinalize(device));
}
void testBorderTypes() {
    NullBackend backend;
    Device device;
    OK(nvnDeviceInitialize(device, {}, backend));
    SamplerBuilder b{};
    OK(nvnSamplerBuilderSetDevice(b, device));
    Sampler signedSampler, unsignedSampler;
    const SamplerColori signedColor{INT32_MIN, -1, 2, INT32_MAX};
    const SamplerColorui unsignedColor{0, 1, 0x80000000u, UINT32_MAX};
    SamplerColori signedOut{};
    SamplerColorui unsignedOut{11, 12, 13, 14};
    SamplerColor floatOut{1, 2, 3, 4};
    OK(nvnSamplerBuilderSetBorderColori(b, signedColor));
    OK(nvnSamplerBuilderGetBorderColori(b, signedOut));
    CHECK(signedOut == signedColor);
    INVALID_STATE(nvnSamplerBuilderGetBorderColorui(b, unsignedOut));
    INVALID_STATE(nvnSamplerBuilderGetBorderColor(b, floatOut));
    CHECK(unsignedOut[0] == 11 && unsignedOut[3] == 14 && floatOut[2] == 3);
    OK(nvnSamplerInitialize(signedSampler, b));
    OK(nvnSamplerBuilderSetBorderColorui(b, unsignedColor));
    OK(nvnSamplerBuilderGetBorderColorui(b, unsignedOut));
    CHECK(unsignedOut == unsignedColor);
    INVALID_STATE(nvnSamplerBuilderGetBorderColori(b, signedOut));
    CHECK(signedOut == signedColor);
    OK(nvnSamplerInitialize(unsignedSampler, b));
    OK(nvnSamplerBuilderSetBorderColor(b, {}));
    signedOut = {};
    unsignedOut = {};
    OK(nvnSamplerGetBorderColori(signedSampler, signedOut));
    OK(nvnSamplerGetBorderColorui(unsignedSampler, unsignedOut));
    CHECK(signedOut == signedColor && unsignedOut == unsignedColor);
    INVALID_STATE(nvnSamplerGetBorderColorui(signedSampler, unsignedOut));
    INVALID_STATE(nvnSamplerGetBorderColori(unsignedSampler, signedOut));
    INVALID_STATE(nvnSamplerGetBorderColor(signedSampler, floatOut));
    CHECK(signedOut == signedColor && unsignedOut == unsignedColor && floatOut[3] == 4);
    OK(nvnSamplerFinalize(signedSampler));
    OK(nvnSamplerFinalize(unsignedSampler));
    OK(nvnDeviceFinalize(device));
}

void testEquality() {
    NullBackend backend;
    Device device, other;
    OK(nvnDeviceInitialize(device, {}, backend));
    OK(nvnDeviceInitialize(other, {}, backend));
    SamplerBuilder b{};
    OK(nvnSamplerBuilderSetDevice(b, device));
    Sampler a, copy;
    OK(nvnSamplerInitialize(a, b));
    OK(nvnSamplerInitialize(copy, b));
    std::uint64_t first{}, second{};
    OK(nvnSamplerGetDebugID(a, first));
    OK(nvnSamplerGetDebugID(copy, second));
    CHECK(first && second && first != second);
    std::string label = "Sampler A";
    OK(nvnSamplerSetDebugLabel(a, label));
    label[0] = 'X';
    CHECK(a->label == "Sampler A" && copy->label.empty());
    OK(nvnSamplerSetDebugLabel(copy, "Sampler B"));
    bool equal{};
    OK(nvnSamplerCompare(a, copy, equal));
    CHECK(equal);
    OK(nvnSamplerCompare(copy, a, equal));
    CHECK(equal);
    OK(nvnSamplerCompare(a, a, equal));
    CHECK(equal);
    OK(nvnSamplerSetDebugLabel(a, {}));
    CHECK(a->label.empty());
    OK(nvnSamplerFinalize(copy));
    OK(nvnSamplerBuilderSetDevice(b, other));
    OK(nvnSamplerInitialize(copy, b));
    OK(nvnSamplerCompare(a, copy, equal));
    CHECK(!equal);
    OK(nvnSamplerFinalize(copy));
    OK(nvnSamplerBuilderSetDevice(b, device));

    auto differs = [&](auto change) {
        SamplerBuilder edited = b;
        change(edited.descriptor);
        Sampler changed;
        OK(nvnSamplerInitialize(changed, edited));
        equal = true;
        OK(nvnSamplerCompare(a, changed, equal));
        CHECK(!equal);
        OK(nvnSamplerFinalize(changed));
    };
    differs([](auto& d) { d.minFilter = SamplerMinFilter::linear; });
    differs([](auto& d) { d.magFilter = SamplerMagFilter::linear; });
    differs([](auto& d) { d.wrapS = SamplerWrapMode::clampToBorder; });
    differs([](auto& d) { d.wrapT = SamplerWrapMode::clampToEdge; });
    differs([](auto& d) { d.wrapR = SamplerWrapMode::mirroredRepeat; });
    differs([](auto& d) { d.minLod = -1; });
    differs([](auto& d) { d.maxLod = 0; });
    differs([](auto& d) { d.lodBias = -0.125f; });
    differs([](auto& d) { d.compareMode = SamplerCompareMode::reference; });
    differs([](auto& d) { d.compareFunc = CompareFunc::never; });
    differs([](auto& d) { d.border = SamplerColor{0, 0, 0, 1}; });
    differs([](auto& d) { d.border = SamplerColori{}; });
    differs([](auto& d) { d.border = SamplerColorui{}; });
    differs([](auto& d) { d.maxAnisotropy = 2; });
    differs([](auto& d) { d.reduction = SamplerReductionFilter::maximum; });
    differs([](auto& d) { d.lodSnap = 0.5f; });
    OK(nvnSamplerFinalize(a));
    OK(nvnDeviceFinalize(device));
    OK(nvnDeviceFinalize(other));
}

void testInvalidDescriptorsAndHandles() {
    NullBackend backend;
    Device device;
    OK(nvnDeviceInitialize(device, {}, backend));
    SamplerBuilder b{};
    OK(nvnSamplerBuilderSetDevice(b, device));
    Sampler empty;
    auto reject = [&](auto change) {
        SamplerBuilder edited = b;
        change(edited.descriptor);
        BAD(nvnSamplerInitialize(empty, edited));
        CHECK(!empty);
        float unchanged = 5;
        BAD(nvnSamplerBuilderGetLodBias(edited, unchanged));
        CHECK(unchanged == 5);
    };
    reject([](auto& d) { d.minFilter = invalid<SamplerMinFilter>(); });
    reject([](auto& d) { d.magFilter = invalid<SamplerMagFilter>(); });
    reject([](auto& d) { d.wrapT = invalid<SamplerWrapMode>(); });
    reject([](auto& d) { d.minLod = 1001; });
    reject([](auto& d) { d.maxLod = infinity; });
    reject([](auto& d) { d.lodBias = notANumber; });
    reject([](auto& d) { d.lodSnap = -1; });
    reject([](auto& d) { d.compareFunc = invalid<CompareFunc>(); });
    reject([](auto& d) { d.compareMode = invalid<SamplerCompareMode>(); });
    reject([](auto& d) { d.maxAnisotropy = 0; });
    reject([](auto& d) { d.reduction = invalid<SamplerReductionFilter>(); });
    reject([](auto& d) { d.border = SamplerColor{1, 0, 0, infinity}; });

    SamplerMinFilter min{SamplerMinFilter::linear};
    SamplerMagFilter mag{SamplerMagFilter::linear};
    SamplerWrapMode s{}, t{}, r{};
    SamplerCompareMode mode{SamplerCompareMode::reference};
    SamplerReductionFilter reduction{SamplerReductionFilter::minimum};
    CompareFunc func{CompareFunc::notEqual};
    SamplerColor f{1, 1, 1, 1};
    SamplerColori i{2, 2, 2, 2};
    SamplerColorui u{3, 3, 3, 3};
    float low = 1, high = 2, value = 3;
    bool equal = true;
    std::uint64_t id = 999;
    INVALID_STATE(nvnSamplerSetDebugLabel(empty, "no handle"));
    INVALID_STATE(nvnSamplerGetDebugID(empty, id));
    INVALID_STATE(nvnSamplerGetMinMagFilter(empty, min, mag));
    INVALID_STATE(nvnSamplerGetWrapMode(empty, s, t, r));
    INVALID_STATE(nvnSamplerGetLodClamp(empty, low, high));
    INVALID_STATE(nvnSamplerGetLodBias(empty, value));
    INVALID_STATE(nvnSamplerGetCompare(empty, mode, func));
    INVALID_STATE(nvnSamplerGetBorderColor(empty, f));
    INVALID_STATE(nvnSamplerGetBorderColori(empty, i));
    INVALID_STATE(nvnSamplerGetBorderColorui(empty, u));
    INVALID_STATE(nvnSamplerGetMaxAnisotropy(empty, value));
    INVALID_STATE(nvnSamplerGetReductionFilter(empty, reduction));
    INVALID_STATE(nvnSamplerCompare(empty, empty, equal));
    CHECK(id == 999 && equal && low == 1 && high == 2 && value == 3);
    CHECK(min == SamplerMinFilter::linear && mag == SamplerMagFilter::linear);
    CHECK(s == SamplerWrapMode::repeat && t == SamplerWrapMode::repeat && r == SamplerWrapMode::repeat);
    CHECK(mode == SamplerCompareMode::reference && func == CompareFunc::notEqual);
    CHECK(reduction == SamplerReductionFilter::minimum);
    CHECK(f[0] == 1 && i[0] == 2 && u[0] == 3);
    OK(nvnDeviceFinalize(device));
}
} // namespace

int main(int argc, char** argv) {
    testDeviceLifetime();
    testBuilderAndSnapshot();
    testBorderTypes();
    testEquality();
    testInvalidDescriptorsAndHandles();
    CHECK(callCount == 40);
    if (argc > 1 && std::string_view(argv[1]) == "--list") {
        for (std::size_t i = 0; i < callCount; ++i)
            std::printf("%.*s\n", static_cast<int>(calls[i].size()), calls[i].data());
    } else {
        std::printf("sampler: %zu checks passed, %zu distinct nvn functions succeeded\n", checks, callCount);
    }
    return EXIT_SUCCESS;
}
